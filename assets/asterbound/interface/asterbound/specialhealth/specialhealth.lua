global assert, ipairs, math, require, table, type
global interface, pane, player, root, storage, UiGeometry, widget, world
global specialHealthPresentation, init, update, render

require "/interface/asterbound/ui/geometry.lua"

---@class SpecialHealthConfig
---@field background string
---@field fill string
---@field fillWidth number
---@field fillTime number
---@field nameStyle? TextStyle
---@field nameSize? integer
---@field nameColor? Color
---@field maxCount? integer
---@field multibarSpacing? number
---@field multibarScreenEdgeOffset? number
---@field backgroundOffset number[]
---@field fillOffset number[]
---@field nameOffset number[]
---@field [string] any

---@class SpecialCandidate: DamageBarDiscovery
---@field difference? Vec2F
---@field order? integer

local canvas, config, entries, textStyle, fillSpeed
local backgroundSize, backgroundSource, fillSource
local screen, scale, slotScale, paintStyle, layoutDirty, previousCount
local live, slots
---@type SpecialCandidate[]
local incoming

local float <const> = UiGeometry.float32
local add <const>, multiply <const> = UiGeometry.add, UiGeometry.multiply

specialHealthPresentation = {}

local function advanceFill(current, health, maximum, step)
  local target = float(health / maximum)
  if current == target and step > 0 then return target end
  local difference = float(target - current)
  if math.abs(difference) < step then return target end
  -- Copy only the direction, preserving negative zero and nonpositive steps.
  return float(current + step * math.copysign(1, difference))
end

function specialHealthPresentation.interpolate(current, health, maximum, fillTime, dt)
  local speed = float(1 / float(fillTime))
  return advanceFill(current, health, maximum, float(speed * float(dt)))
end

---@param barConfig JsonObject
function specialHealthPresentation.layout(width, interfaceScale, count, barConfig)
  local spacing = float(barConfig.multibarSpacing or float(barConfig.backgroundOffset[1] * -2))
  local hSpacing = float(spacing * interfaceScale)
  local totalWidth = float(hSpacing * count)
  local edge = float((barConfig.multibarScreenEdgeOffset or 20) * interfaceScale)
  local maximum = math.min(totalWidth, float(width - edge))
  local hScale = float(maximum / totalWidth)
  local backgroundOffset = multiply(barConfig.backgroundOffset, interfaceScale)
  backgroundOffset[1] = float(backgroundOffset[1] * hScale)
  local fillOffset = multiply(barConfig.fillOffset, interfaceScale)
  fillOffset[1] = float(fillOffset[1] * hScale)
  local nameOffset = multiply(barConfig.nameOffset, interfaceScale)
  nameOffset[1] = float(nameOffset[1] * hScale)
  return {
    spacing = hSpacing,
    hScale = hScale,
    allOffset = float(float(-hSpacing * 0.5) * (count - 1)),
    center = float(width / 2),
    backgroundOffset = backgroundOffset,
    fillOffset = fillOffset,
    nameOffset = nameOffset,
  }
end

local function refreshLayout()
  local size, nextScale = UiGeometry.refreshViewport("specialHealth", screen, scale)
  if not size then return end
  screen, scale, layoutDirty = size, nextScale, true
  paintStyle = UiGeometry.scaledTextStyle(textStyle, scale)
end

local function layoutSlots(count)
  local layout = specialHealthPresentation.layout(screen[1], scale, count, config)
  slotScale = layout.hScale
  local size = multiply(backgroundSize, scale)
  size[1] = float(size[1] * slotScale)
  local fillHeight = float(fillSource[4] * scale)
  for index = 1, count do
    local slot = slots[index] or {}
    slots[index] = slot
    local x = float(layout.center + float(float(layout.allOffset + float(layout.spacing * (index - 1))) * slotScale))
    local bottom = { x, 0 }
    slot.background = UiGeometry.rect(add(bottom, layout.backgroundOffset), size)
    local fill = add(bottom, layout.fillOffset)
    slot.fillRect = { fill[1], fill[2], 0, float(fill[2] + fillHeight) }
    slot.text = { position = add(bottom, layout.nameOffset), horizontalAnchor = "mid", verticalAnchor = "bottom" }
  end
end

function init()
  canvas = widget.bindCanvas("specialHealth")
  pane.setScissoringEnabled(false)
  widget.setScissoringEnabled("specialHealth", false)
  config = assert(root.assetJson("/interface.config:specialDamageBar"))
  ---@cast config SpecialHealthConfig
  for _, key in ipairs({ "backgroundOffset", "fillOffset", "nameOffset" }) do
    for index, value in ipairs(config[key]) do
      config[key][index] = float(value)
    end
  end
  fillSpeed = float(1 / float(config.fillTime))
  if config.multibarSpacing then config.multibarSpacing = float(config.multibarSpacing) end
  if config.multibarScreenEdgeOffset then config.multibarScreenEdgeOffset = float(config.multibarScreenEdgeOffset) end
  backgroundSize = root.imageSize(config.background)
  local fillSize = root.imageSize(config.fill)
  backgroundSource = { 0, 0, backgroundSize[1], backgroundSize[2] }
  fillSource = { 0, 0, fillSize[1], fillSize[2] }
  -- A present TextStyle replaces the earlier legacy nameColor/nameSize setters,
  -- including their defaults. It is not a partial merge with those setters.
  textStyle = config.nameStyle or { fontSize = config.nameSize, color = config.nameColor }
  if type(textStyle) == "string" then textStyle = { font = textStyle } end
  storage.specialHealth = storage.specialHealth or {}
  entries = storage.specialHealth
  screen = nil
  live, incoming, slots, previousCount = {}, {}, {}, 0
  for _, entry in ipairs(entries) do
    live[entry.id] = true
  end
  refreshLayout()
end

-- Native Vec2F order is lexicographic, NOT distance. Break ties by discovery order.
local function candidateBefore(a, b)
  local x, y = a.difference, b.difference
  if x[1] ~= y[1] then return x[1] < y[1] end
  if x[2] ~= y[2] then return x[2] < y[2] end
  return a.order < b.order
end

local function discover(count, maximum)
  local total = 0
  for _, candidate in ipairs(world.damageBarEntities(nil, "Special")) do
    if not live[candidate.id] then
      total = total + 1
      ---@cast candidate SpecialCandidate
      incoming[total] = candidate
    end
  end
  if total > 1 then
    local position = player.position()
    for index = 1, total do
      local candidate = incoming[index]
      candidate.difference = world.distance(candidate.position, position)
      candidate.order = index
    end
    table.sort(incoming, candidateBefore)
  end
  for index = 1, total do
    local id = incoming[index].id
    incoming[index] = nil
    if count < maximum and not live[id] then
      count = count + 1
      entries[count] = { id = id, fill = 0 }
      live[id] = true
    end
  end
end

function update(dt)
  refreshLayout()
  local size = #entries
  if not interface.session().inWorld then
    for index = size, 1, -1 do
      live[entries[index].id] = nil
      entries[index] = nil
    end
    return
  end
  local count = 0
  local step = size > 0 and float(fillSpeed * float(dt))
  for index = 1, size do
    local entry = entries[index]
    local view = world.entityDamageBar(entry.id)
    if view and view.type == "Special" then
      entry.fill = advanceFill(entry.fill, view.health, view.maxHealth, step)
      count = count + 1
      if count ~= index then entries[count] = entry end
    else
      live[entry.id] = nil
    end
  end
  for index = count + 1, size do
    entries[index] = nil
  end
  local maximum = config.maxCount or 10
  if count < maximum and player.inWorld() then discover(count, maximum) end
end

function render()
  refreshLayout()
  local count = #entries
  if count > 0 and not interface.session().inWorld then count = 0 end
  local resized = layoutDirty or count ~= previousCount
  if resized and count > 0 then layoutSlots(count) end
  local dirty = resized
  for index = 1, count do
    -- Recheck presence at render time: a missing entity leaves its slot empty
    -- until the next update. Neither lighting nor offscreen position filters it.
    local entry, slot = entries[index], slots[index]
    local view = world.entityDamageBar(entry.id)
    local name, present = view and view.name, not not view
    if resized or slot.fill ~= entry.fill then
      local width = float(float(config.fillWidth * entry.fill) * slotScale)
      slot.fillRect[3] = float(slot.fillRect[1] + float(width * scale))
      slot.fill = entry.fill
      dirty = true
    end
    if slot.id ~= entry.id or slot.name ~= name or slot.present ~= present then
      slot.id, slot.name, slot.present = entry.id, name, present
      dirty = true
    end
  end
  if not dirty then return end
  for index = count + 1, previousCount do
    slots[index].name = nil
  end
  previousCount, layoutDirty = count, false
  canvas:clear()
  for index = 1, count do
    local slot = slots[index]
    if slot.present then
      canvas:drawImageRect(config.background, backgroundSource, slot.background)
      canvas:drawImageRect(config.fill, fillSource, slot.fillRect)
      canvas:drawText(slot.name, slot.text, paintStyle)
    end
  end
end
