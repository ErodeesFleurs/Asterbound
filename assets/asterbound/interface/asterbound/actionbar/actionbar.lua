global assert, ipairs, math, pairs, table, tonumber, type
global config, interface, pane, player, root, storage, widget
global init, update, customClick, customRight, essentialClick, pickupToActionBar, swapCustomBar
global onInput, cursorOverride, tooltipItem

local essentialNames <const> = { "beamaxe", "wiretool", "painttool", "inspectiontool" }
local empty <const> = {}
local normal <const> = { durability = true, count = true, secondaryIcon = false, highlight = false }
local vacant <const> = { durability = true, count = true, secondaryIcon = false, highlight = true }
local preview <const> = { durability = false, count = false, secondaryIcon = false, highlight = false }
local secondaryIcon <const> = { durability = false, count = false, secondaryIcon = true, highlight = false }

---@class ActionBarStyle
---@field countMidAnchor Vec2F
---@field actionBarSelectOffset Vec2F
---@field sounds table<string, string[]>
---@field [string] any

-- Unbound until the first update with a player; nil revision requests a full view.
local view
---@type ActionBarStyle
local style
local custom, essentials, hover, pickupChecked

local function within(slot, x, y)
  return x >= slot.x and x <= slot.right and y >= slot.y and y <= slot.top
end

local function hitSlot(screenPosition, tooltip)
  local origin = pane.getScreenPosition()
  local x, y = screenPosition[1] - origin[1], screenPosition[2] - origin[2]
  -- Higher indexes win overlaps. Tooltips prefer essentials, then right
  -- hands; link previews ignore essentials and prefer left hands.
  if tooltip then
    for i = #essentialNames, 1, -1 do
      local slot = essentials[i]
      if within(slot, x, y) then return slot end
    end
  end
  for i = view.indexes * 2, 2, -2 do
    local first, second = custom[i - 1], custom[i]
    if tooltip then
      first, second = second, first
    end
    if within(first, x, y) then return first end
    if within(second, x, y) then return second end
  end
end

local function setSlot(slot, item, display, overlay)
  if not slot.bound or slot.handle ~= item.handle then
    widget.setItemSlotHandle(slot.name, item.handle)
    slot.handle, slot.bound = item.handle, true
  end
  -- Essential tools have no display override; keep their authored flags.
  if slot.display ~= display then
    widget.setItemSlotDisplay(slot.name, display)
    slot.display = display
  end
  if slot.overlayVisible ~= overlay then
    widget.setVisible(slot.overlay, overlay)
    slot.overlayVisible = overlay
  end
end

local function refreshPair(i, swap)
  local left, right = custom[i * 2 - 1], custom[i * 2]
  local primary, secondary = view.items[i * 2 - 1], view.items[i * 2]
  local primaryPreview, secondaryPreview = false, false
  if swap.handle and hover and hover.index == i then
    if hover == left or swap.twoHanded then
      if not primary.handle and swap.identity == secondary.identity then secondary = empty end
      primary, primaryPreview = swap, true
    else
      if primary.twoHanded or (not secondary.handle and swap.identity == primary.identity) then primary = empty end
      secondary, secondaryPreview = swap, true
    end
  end
  local emptyDisplay = swap.handle and vacant or normal
  setSlot(left, primary, primaryPreview and preview or primary.handle and normal or emptyDisplay, primaryPreview)
  if primary.twoHanded then
    setSlot(right, primary, secondaryIcon, not primary.secondaryDrawables)
  else
    setSlot(
      right,
      secondary,
      secondaryPreview and preview or secondary.handle and normal or emptyDisplay,
      secondaryPreview
    )
  end
end

local function refreshSelection(selected)
  local isCustom = type(selected) == "number"
  widget.setVisible("customSelect", isCustom)
  widget.setVisible("essentialSelect", type(selected) == "string")
  local slot
  if isCustom then
    slot = custom[selected * 2 - 1]
  else
    for i, name in ipairs(essentialNames) do
      if name == selected then
        slot = essentials[i]
        break
      end
    end
  end
  if slot then
    local offset = style.actionBarSelectOffset
    widget.setPosition(isCustom and "customSelect" or "essentialSelect", { slot.x + offset[1], slot.y + offset[2] })
  end
end

local function refresh(screenPosition)
  local previous, oldHover = view, hover
  local changed = player.actionBarView(view and view.revision)
  if changed then view = changed end
  if screenPosition then hover = hitSlot(screenPosition, false) end
  if not changed and hover == oldHover then return end
  local swap = view.items[#view.items]
  if not changed then
    if swap.handle then
      if oldHover then refreshPair(oldHover.index, swap) end
      if hover and (not oldHover or oldHover.index ~= hover.index) then refreshPair(hover.index, swap) end
    end
    return
  end
  if not previous or previous.selected ~= view.selected then refreshSelection(view.selected) end
  for i = 1, view.indexes do
    refreshPair(i, swap)
  end
  for i = 1, #essentialNames do
    setSlot(essentials[i], view.items[view.indexes * 2 + i])
  end
  if not previous or previous.group ~= view.group then widget.setChecked("swapCustomBar", view.group ~= 1) end
end

function init()
  local styleValue = config.getParameter("actionBar")
  ---@cast styleValue ActionBarStyle
  style = styleValue
  view, hover, pickupChecked = nil, nil, nil
  custom, essentials = {}, table.create(#essentialNames)
  local layout = config.getParameter("gui")
  ---@cast layout table
  local bottom = config.getParameter("bottomActionBar", false)
  local height = bottom and config.getParameter("actionBarBodyHeight")
  local countDisplay =
    { countPosition = { position = style.countMidAnchor, horizontalAnchor = "mid", verticalAnchor = "bottom" } }
  for name, member in pairs(layout) do
    local size
    if bottom and member.type ~= "background" and member.type ~= "panefeature" then
      local p = member.position or { 0, 0 }
      size = widget.getSize(name)
      widget.setPosition(name, { p[1], height - p[2] - size[2] + 1 })
    end
    local index, hand = name:match("^customBar(%d+)([LR])$")
    local essential = name:match("^essentialBar(%d+)$")
    if index or essential then
      -- The layout is fixed in pane coordinates after the optional flip.
      -- Rebuild on every init, including when native widgets are retained.
      local p = widget.getPosition(name)
      size = size or widget.getSize(name)
      local slot = { name = name, x = p[1], y = p[2], right = p[1] + size[1], top = p[2] + size[2] }
      if index then
        slot.index, slot.overlay = tonumber(index), name .. "Overlay"
        custom[slot.index * 2 - (hand == "L" and 1 or 0)] = slot
        widget.setItemSlotDisplay(name, countDisplay)
      else
        essentials[tonumber(essential)] = slot
      end
    end
  end
  update()
end

function update()
  if interface.session().hasPlayer then refresh() end
  local pickup = root.getConfigurationPath("inventory.pickupToActionBar") == true
  if pickup ~= pickupChecked then
    widget.setChecked("pickupToActionBar", pickup)
    pickupChecked = pickup
  end
end

function customClick(name)
  local index, hand = name:match("^customBar(%d+)([LR])$")
  local slot = assert(tonumber(index))
  ---@cast slot integer
  player.linkActionBarSwap(slot, hand == "L")
  refresh()
end

function customRight(name)
  if not interface.paneDisplayed("Inventory") then return end
  local index, hand = name:match("^customBar(%d+)([LR])$")
  local slot = assert(tonumber(index))
  ---@cast slot integer
  player.clearActionBarLink(slot, hand == "L")
  refresh()
end

function essentialClick(name)
  player.setSelectedActionBarSlot(essentialNames[tonumber(name:match("(%d+)$"))])
  refresh()
end

function pickupToActionBar()
  root.setConfigurationPath("inventory.pickupToActionBar", widget.getChecked("pickupToActionBar"))
end

local function changeGroup()
  local group, groups = player.actionBarGroup()
  player.setActionBarGroup(group % groups + 1)
end

function swapCustomBar()
  changeGroup()
  refresh()
end

function onInput(event)
  if not interface.session().hasPlayer then return false end
  refresh(event.type == "move" and event.screenPosition)
  if event.type == "wheel" then
    local count, half = view.indexes + #essentialNames, view.indexes // 2
    local index
    if view.selected == nil then
      index = event.direction < 0 and 0 or count - 1
    else
      if type(view.selected) == "number" then
        index = view.selected - 1
        if index >= half then index = index + #essentialNames end
      else
        for i, name in ipairs(essentialNames) do
          if name == view.selected then index = half + i - 1 end
        end
      end
      index = (index - event.direction) % count
    end
    if index < half then
      player.setSelectedActionBarSlot(index + 1)
    elseif index < half + #essentialNames then
      player.setSelectedActionBarSlot(essentialNames[index - half + 1])
    else
      player.setSelectedActionBarSlot(index - #essentialNames + 1)
    end
    pane.playSound(style.sounds.switch[math.random(#style.sounds.switch)])
    refresh()
    return true
  elseif event.type == "keyDown" then
    for _, action in ipairs(event.actions) do
      local barIndex = tonumber(action:match("^InterfaceBar(%d+)$"))
      local essential = tonumber(action:match("^EssentialBar(%d+)$"))
      if barIndex and barIndex <= view.indexes then
        player.setSelectedActionBarSlot(barIndex)
      elseif essential then
        player.setSelectedActionBarSlot(essentialNames[essential])
      elseif action == "InterfaceDeselectHands" then
        local selected = player.selectedActionBarSlot()
        if selected ~= nil then
          storage.emptyHandsPrevious = selected
          player.setSelectedActionBarSlot(nil)
        else
          player.setSelectedActionBarSlot(storage.emptyHandsPrevious)
          storage.emptyHandsPrevious = nil
        end
      elseif action == "InterfaceChangeBarGroup" then
        changeGroup()
      end
    end
    refresh()
  end
  -- Native slots/buttons still own click hit-testing and capture. Keyboard
  -- actions intentionally do not consume the event, matching the original bar.
  return false
end

function cursorOverride()
  if hover and view.items[#view.items].handle then return style.linkCursor end
end

function tooltipItem(screenPosition)
  if not view then return end
  local slot = hitSlot(screenPosition, true)
  return slot and slot.handle
end
