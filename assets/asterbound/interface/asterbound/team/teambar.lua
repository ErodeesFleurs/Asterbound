global assert, error, ipairs, math, require, tostring
global camera, interface, pane, player, root, sb, status, team, widget, world
global ui, UiGeometry
global init, update, inviteButton, showSelfMenu, showMemberMenu

require "/interface/asterbound/ui/api.lua"
require "/interface/asterbound/ui/geometry.lua"

---@class TeamBarStyle
---@field foodBarFlashTime number
---@field [string] any

---@type TeamBarStyle
local style
local cache, progress, visibility
local rows, activeRows, portraitScale

local function add(a, b)
  return { a[1] + b[1], a[2] + b[2] }
end

local float <const> = UiGeometry.float32
local halfPi <const> = math.pi / 2
local noMembers <const> = {}

local function setVisible(path, visible)
  if visibility[path] ~= visible then
    widget.setVisible(path, visible)
    visibility[path] = visible
  end
end

local function setProgress(path, value)
  if progress[path] ~= value then
    widget.setProgress(path, value)
    progress[path] = value
  end
end

local function resource(name)
  local value = status.resourcePercentage(name)
  if not value then error("Missing required player resource '" .. name .. "'") end
  return value
end

local function memberRow(index)
  local path = "list." .. index
  local y = (index == 0 and 0 or rows[index - 1].bottom) - style.memberSize
  if not widget.getPosition(path) then
    widget.addChild("list", { type = "container", children = style.entry }, tostring(index))
  end
  widget.setPosition(path, { 0, y })
  local row = {
    path = path,
    bottom = y - style.memberSpacing,
    menu = path .. ".showMemberMenu",
    leader = path .. ".leader",
    portrait = path .. ".portrait",
    compass = path .. ".compass",
    offWorld = path .. ".compassoffworld",
    health = path .. ".healthBar",
    energy = path .. ".energyBar",
  }
  rows[index] = row
  return row
end

local function updateMember(row, index, member)
  if row.uuid ~= member.uuid then
    widget.setData(row.path, member.uuid)
    widget.setData(row.menu, { uuid = member.uuid, row = index })
    row.uuid, row.portraitRevision = member.uuid, nil
  end
  if row.portraitRevision ~= member.portraitRevision then
    local portrait = assert(team.memberPortrait(member.uuid), "Missing team member portrait")
    widget.setImageDrawables(row.portrait, portrait.portrait, portraitScale)
    row.portraitRevision = portrait.revision
  end
  setVisible(row.leader, member.leader)
  setProgress(row.health, member.healthPercentage)
  setProgress(row.energy, member.energyPercentage)
end

local function updateCompass(row, member, origin, generation)
  local position = world.entityPosition(member.entity) or member.position
  if
    row.x == position[1]
    and row.y == position[2]
    and row.originX == origin[1]
    and row.originY == origin[2]
    and row.worldGeneration == generation
  then
    return
  end
  local direction = world.distance(position, origin)
  local rotation = float(math.atan(direction[2], direction[1])) - halfPi
  if row.rotation ~= rotation then
    widget.setImageRotation(row.compass, rotation)
    row.rotation = rotation
  end
  row.x, row.y, row.originX, row.originY = position[1], position[2], origin[1], origin[2]
  row.worldGeneration = generation
end

local function updateRows(members, session)
  local origin
  local index = 0
  for _, member in ipairs(members) do
    if not member.self then
      local row = rows[index] or memberRow(index)
      updateMember(row, index, member)
      local onWorld = member.onWorld and session.inWorld
      setVisible(row.compass, onWorld)
      setVisible(row.offWorld, not onWorld)
      if onWorld then
        origin = origin or player.position()
        updateCompass(row, member, origin, session.worldGeneration)
      end
      if not activeRows or index >= activeRows then setVisible(row.path, true) end
      index = index + 1
    end
  end
  if activeRows == index then return end
  if activeRows then
    for i = index, activeRows - 1 do
      setVisible(rows[i].path, false)
    end
  else
    -- On reload the native list may still contain a longer previous roster.
    local i = index
    while widget.getPosition("list." .. i) do
      setVisible("list." .. i, false)
      i = i + 1
    end
  end
  activeRows = index
  local list = widget.getPosition("list")
  local bottom = list[2] + (index == 0 and 0 or rows[index - 1].bottom)
  widget.setPosition("inviteButton", { list[1], bottom - widget.getSize("inviteButton")[2] })
  widget.setPosition("noInviteImage", { list[1], bottom - widget.getSize("noInviteImage")[2] })
end

function init()
  local teamStyle = assert(root.assetJson("/interface/windowconfig/teambar.config"))
  ---@cast teamStyle TeamBarStyle
  style = teamStyle
  style.foodBarFlashTime = float(style.foodBarFlashTime)
  cache, progress, visibility = {}, {}, {}
  rows, activeRows = {}, nil
  portraitScale = { style.memberPortraitScale, style.memberPortraitScale }
  pane.setScissoringEnabled(false)
  update(0)
end

function update(_dt)
  local session = interface.session()
  if cache.hasPlayer ~= session.hasPlayer then
    if session.hasPlayer then
      pane.show()
    else
      pane.hide()
    end
    cache.hasPlayer = session.hasPlayer
  end
  if not session.hasPlayer then return end
  -- The real PortraitWidget holds the live actor, including its animation and
  -- equipment. No player diskStore/portrait reconstruction enters the HUD loop.
  if cache.playerGeneration ~= session.playerGeneration or cache.worldGeneration ~= session.worldGeneration then
    widget.setPortraitEntity("portrait", interface.portraitEntity())
    cache.playerGeneration, cache.worldGeneration = session.playerGeneration, session.worldGeneration
  end
  setProgress("healthBar", resource("health"))
  setProgress("energyBar", resource("energy"))
  local name = player.name()
  if cache.name ~= name then
    widget.setText("name", name)
    cache.name = name
  end
  local hunger = player.hungerEnabled()
  setVisible("foodBar", hunger)
  if hunger then
    local food = resource("food")
    setProgress("foodBar", food)
    if not cache.foodLowThreshold then
      cache.foodLowThreshold = float(root.assetJson("/player.config:foodLowThreshold"))
    end
    local overlay = ""
    if
      food <= cache.foodLowThreshold and sb.monotonicTime() % (style.foodBarFlashTime * 2) < style.foodBarFlashTime
    then
      overlay = style.foodBarFlashOverlay
    end
    if cache.foodOverlay ~= overlay then
      widget.setProgressOverlay("foodBar", overlay)
      cache.foodOverlay = overlay
    end
  end
  local locked = status.resourceLocked("energy")
  local regen = locked and 0 or resource("energyRegenBlock")
  if cache.locked ~= locked or cache.regen ~= regen then
    cache.locked, cache.regen = locked, regen
    if locked then
      widget.setProgressColor("energyBar", style.energyBarUnusableColor)
    else
      widget.setProgressColor("energyBar", style.energyBarColor, style.energyBarRegenMixColor, regen)
    end
  end

  local invitationActive = interface.paneDisplayed("TeamInvitation")
  if not invitationActive and team.hasInvitationPending() then ui.open("TeamInvitation") end
  local inTeam = team.isMemberOfTeam()
  local leader = inTeam and team.isTeamLeader()
  setVisible("leader", leader)
  local mayInvite = leader or not inTeam
  if not mayInvite and interface.paneDisplayed("TeamInvite") then ui.close("TeamInvite") end

  local members = inTeam and team.members() or noMembers
  if inTeam or activeRows ~= 0 then updateRows(members, session) end
  local couldInvite = mayInvite and #members < root.getConfiguration("maxTeamSize")
  setVisible("inviteButton", couldInvite)
  setVisible("noInviteImage", not couldInvite)
  if cache.invitationActive ~= invitationActive then
    widget.setButtonEnabled("inviteButton", not invitationActive)
    cache.invitationActive = invitationActive
  end
end

function inviteButton()
  if not interface.paneDisplayed("TeamInvite") then ui.open("TeamInvite") end
end

function showSelfMenu()
  if team.isMemberOfTeam() and not interface.paneDisplayed("TeamMemberMenu") then
    local height = camera.screenSize()[2] / interface.scale()
    ui.send(
      "TeamMemberMenu",
      "open",
      { uuid = player.uniqueId(), position = add(style.selfMenuOffset, { 0, math.floor(height) }) }
    )
  end
end

function showMemberMenu(_name, data)
  if interface.paneDisplayed("TeamMemberMenu") then return end
  local row = "list." .. data.row
  local position = add(pane.getScreenPosition(), widget.getPosition("list"))
  position = add(position, widget.getPosition(row))
  position = add(position, widget.getPosition(row .. ".showMemberMenu"))
  ui.send("TeamMemberMenu", "open", { uuid = data.uuid, position = add(position, style.memberMenuOffset) })
end
