global assert, ipairs, math, require, setmetatable, table, type
global interface, pane, player, root, storage, UiGeometry, widget, world
global targetHealthPresentation, init, update, render

require "/interface/asterbound/ui/geometry.lua"

---@class MonsterHealthConfig
---@field container string
---@field progressEmpty string
---@field progressFilled string
---@field showTime number
---@field portraitScale number
---@field portraitOffset number[]
---@field portraitScissorRect number[]
---@field portraitMaxSize number[]
---@field offset number[]
---@field nameTextOffset number[]
---@field progressBarOffset number[]
---@field [string] any

local canvas, sizes, textStyle, state
---@type MonsterHealthConfig
local config
local screen, scale, layout, dirty, fallbackTime
local portraitRevision, portrait, portraitBounds
local previousId, previousName, previousBlocks, previousRevision

local float <const>, trunc <const> = UiGeometry.float32, UiGeometry.trunc
local add <const>, multiply <const> = UiGeometry.add, UiGeometry.multiply
local cursorRect <const> = { 0, 0, 0, 0 }
local blockPosition <const>, translation <const> = { 0, 0 }, { 0, 0 }
local portraitClip <const> = setmetatable({}, { __close = function() canvas:popClipRect() end })

local function hostile(view)
  return view and view.type == "Default" and (view.team.type == "enemy" or view.team.type == "pvp")
end

targetHealthPresentation = {}

function targetHealthPresentation.blocks(health, maximum, chunks)
  local value = float(float(health / maximum) * chunks)
  return value < 0 and math.ceil(value - 0.5) or math.floor(value + 0.5)
end

function targetHealthPresentation.fit(bounds, maximum)
  local width, height = float(bounds[3] - bounds[1]), float(bounds[4] - bounds[2])
  return math.max(1, math.ceil(math.max(float(width / maximum[1]), float(height / maximum[2]))))
end

function targetHealthPresentation.scissor(rect, position, interfaceScale)
  local inverse = float(1 / interfaceScale)
  local result = table.create(4)
  for index = 1, 4 do
    local physical = float(float(rect[index] * interfaceScale) + position[index % 2 == 1 and 1 or 2])
    -- Legacy: RectI(physicalRect / scale), followed by the GUI's second
    -- RectI(interfaceRect * scale). Both conversions truncate toward zero.
    result[index] = trunc(float(trunc(float(physical * inverse)) * interfaceScale))
  end
  return result
end

local function refreshLayout()
  local size, nextScale = UiGeometry.refreshViewport("targetHealth", screen, scale)
  if size then
    screen, scale, layout, dirty = size, nextScale, nil, true
  end
end

local function makeLayout()
  local center = { float(screen[1] / 2), screen[2] }
  local background = add(center, multiply(config.offset, scale))
  -- Vec2U truncates its scalar before multiplying, unlike the float offsets.
  local containerSize = multiply(sizes.container, trunc(scale))
  local bottom =
    { float(background[1] - float(containerSize[1] * 0.5)), float(background[2] - float(containerSize[2] * 0.5)) }
  local bar = add(center, multiply(config.progressBarOffset, scale))
  -- The native empty background intentionally adds the screen center twice.
  local empty = add(center, bar)
  local position = add(center, multiply(config.portraitOffset, scale))
  return {
    containerSource = { 0, 0, sizes.container[1], sizes.container[2] },
    container = UiGeometry.rect(bottom, containerSize),
    name = {
      position = add(center, multiply(config.nameTextOffset, scale)),
      horizontalAnchor = "left",
      verticalAnchor = "bottom",
    },
    paintStyle = UiGeometry.scaledTextStyle(textStyle, scale),
    emptySource = { 0, 0, sizes.empty[1], sizes.empty[2] },
    empty = UiGeometry.rect(empty, multiply(sizes.empty, scale)),
    bar = bar,
    step = float(sizes.filled[1] * scale),
    portrait = position,
    clip = targetHealthPresentation.scissor(config.portraitScissorRect, position, scale),
    portraitScale = float(config.portraitScale * scale),
  }
end

function init()
  canvas = widget.bindCanvas("targetHealth")
  pane.setScissoringEnabled(false)
  widget.setScissoringEnabled("targetHealth", false)
  local healthConfig = assert(root.assetJson("/interface.config:monsterHealth"))
  ---@cast healthConfig MonsterHealthConfig
  config = healthConfig
  for _, key in ipairs({ "offset", "nameTextOffset", "progressBarOffset", "portraitOffset", "portraitScissorRect" }) do
    for index, value in ipairs(config[key]) do
      config[key][index] = float(value)
    end
  end
  config.showTime, config.portraitScale = float(config.showTime), float(config.portraitScale)
  fallbackTime = float(config.showTime / 2)
  textStyle = root.assetJson("/interface.config:textStyle")
  if type(textStyle) == "string" then textStyle = { font = textStyle } end
  textStyle = textStyle or {}
  sizes = {
    container = root.imageSize(config.container),
    empty = root.imageSize(config.progressEmpty),
    filled = root.imageSize(config.progressFilled),
  }
  storage.targetHealth = storage.targetHealth or { remaining = config.showTime, portraitScale = 0 }
  state = storage.targetHealth
  screen, portraitRevision, portrait, portraitBounds = nil, nil, nil, nil
  previousId, previousName, previousBlocks, previousRevision = nil, nil, nil, nil
  refreshLayout()
end

function update(dt)
  refreshLayout()
  dt = float(dt)
  if state.remaining > 0 then
    state.remaining = math.max(float(state.remaining - dt), 0)
  elseif state.remaining < 0 then
    state.remaining = math.min(float(state.remaining + dt), 0)
  end
  if not interface.session().inWorld then
    if state.remaining == 0 then state.id = nil end
    return
  end
  local cursor = interface.cursorWorldPosition()
  cursorRect[1], cursorRect[2] = float(cursor[1] - 0.5), float(cursor[2] - 0.5)
  cursorRect[3], cursorRect[4] = float(cursor[1] + 0.5), float(cursor[2] + 0.5)
  local candidates = world.damageBarEntities(cursorRect, "Default")
  local nextId, nearest
  local playerId = #candidates > 0 and world.mainPlayer()
  for _, candidate in ipairs(candidates) do
    if candidate.id ~= playerId and hostile(candidate) and world.lightLevel(candidate.position) > 0 then
      if #candidates == 1 then
        nextId = candidate.id
        break
      end
      local difference = world.distance(candidate.position, cursor)
      local distance =
        float(math.sqrt(float(float(difference[1] * difference[1]) + float(difference[2] * difference[2]))))
      if not nearest or distance < nearest then
        nextId, nearest = candidate.id, distance
      end
    end
  end
  -- This fallback intentionally does not repeat the light query and cannot
  -- replace an already sticky target. Hovering the same ID does not reset time.
  if not nextId and not state.id then
    local damaged = player.lastDamagedTarget()
    if damaged and player.timeSinceLastGaveDamage() < fallbackTime then
      if hostile(world.entityDamageBar(damaged)) then nextId = damaged end
    end
  end
  if nextId and nextId ~= state.id then
    state.id, state.portraitScale, state.remaining = nextId, 0, config.showTime
    portraitRevision, portrait, portraitBounds = nil, nil, nil
    dirty = true
  end
  if state.remaining == 0 then state.id = nil end
end

function render()
  refreshLayout()
  local view = state.id and state.remaining ~= 0 and interface.session().inWorld and world.entityDamageBar(state.id)
  if not view then
    state.id = nil
    if previousId or dirty then canvas:clear() end
    previousId, dirty = nil, false
    return
  end
  local nextPortrait = world.entityPortraitView(state.id, "Full", portraitRevision)
  if not nextPortrait then
    portraitRevision, portrait, portraitBounds = nil, nil, nil
  elseif nextPortrait.drawables then
    -- A revision-only reply keeps the previous frame. Empty or uncropped
    -- portraits have no usable bounds and must clear the old image.
    portraitRevision = nextPortrait.revision
    portrait, portraitBounds = nextPortrait.drawables, nextPortrait.bounds
    if portraitBounds and #portrait > 0 then
      local width = float(portraitBounds[3] - portraitBounds[1])
      translation[1] = float(-portraitBounds[1] - float(width * 0.5))
      translation[2] = -portraitBounds[2]
    end
  end
  local blocks = targetHealthPresentation.blocks(view.health, view.maxHealth, config.progressChunks)
  if
    not dirty
    and previousId == state.id
    and previousName == view.name
    and previousBlocks == blocks
    and previousRevision == portraitRevision
  then
    return
  end
  layout = layout or makeLayout()
  canvas:clear()
  canvas:drawImageRect(config.container, layout.containerSource, layout.container)
  canvas:drawText(view.name, layout.name, layout.paintStyle)
  canvas:drawImageRect(config.progressEmpty, layout.emptySource, layout.empty)
  blockPosition[2] = layout.bar[2]
  for index = 0, blocks - 1 do
    blockPosition[1] = float(layout.bar[1] + float(layout.step * index))
    canvas:drawImage(config.progressFilled, blockPosition, scale)
  end
  if portrait and portraitBounds and #portrait > 0 then
    if state.portraitScale == 0 then
      state.portraitScale = targetHealthPresentation.fit(portraitBounds, config.portraitMaxSize)
    end
    canvas:pushClipRect(layout.clip)
    local _ <close> = portraitClip
    canvas:drawDrawables(portrait, layout.portrait, float(1 / state.portraitScale), translation, layout.portraitScale)
  end
  previousId, previousName, previousBlocks, previousRevision = state.id, view.name, blocks, portraitRevision
  dirty = false
end
