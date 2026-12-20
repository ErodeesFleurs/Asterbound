global assert, ipairs, math, next, pairs, string, table, tonumber, tostring
global config, jobject, renderer, root, widget
global init, resetOption, selectGroup, selectOptionPressed, sliderOptionModified, toggleGroupEnabled

local PATH <const> = "/interface/asterbound/shaders/"
local GROUP_LIST <const> = "groups.list"
local OPTIONS <const> = "options"
local CONFIG <const> = "postProcessGroups"
local ROW_HEIGHT <const> = 15
local ROW_GAP <const> = 5
local CHOICES_PER_LINE <const> = 3
local CHOICE_X <const> = 119
local CHOICE_PITCH_X <const> = 35
local CHOICE_PITCH_Y <const> = 16

local optionBackground

local groupsByMember = {}
local activeGroup
local options
local shaderConfig

local function byName(a, b)
  return a.name < b.name
end

local function makeRow(caption, children, height)
  local y = height - ROW_HEIGHT
  children.background = { type = "image", file = optionBackground, position = { 0, y }, zlevel = -1 }
  children.label = {
    type = "label",
    value = caption,
    fontSize = 8,
    wrapWidth = 114,
    hAnchor = "mid",
    vAnchor = "mid",
    position = { 58, y + 7 },
  }
  return { type = "widget", size = { 240, height }, position = { 0, -height }, children = children }
end

local function enabledRow(group)
  return makeRow("Enabled", {
    switch = {
      type = "button",
      callback = "toggleGroupEnabled",
      position = { 192, 2 },
      pressedOffset = { 0, 0 },
      base = PATH .. "switch_off.png",
      hover = PATH .. "switch_off_stay.png",
      baseImageChecked = PATH .. "switch_on.png",
      hoverImageChecked = PATH .. "switch_on_stay.png",
      checkable = true,
      checked = renderer.postProcessGroupEnabled(group.id),
    },
  }, ROW_HEIGHT)
end

local function arrow(image, x, index)
  return {
    type = "button",
    callback = "sliderOptionModified",
    data = index,
    position = { x, 3 },
    base = PATH .. image .. "_off.png",
    hover = PATH .. image .. "_stay.png",
    pressed = PATH .. image .. "_on.png",
    pressedOffset = { 0, 0 },
  }
end

local function decimalPlaces(number)
  local decimal, exponent = tostring(number):match("^([^eE]+)[eE]?([+-]?%d*)$")
  local fraction = decimal:match("%.(%d+)")
  return math.max(0, (fraction and #fraction or 0) - (tonumber(exponent) or 0))
end

local function sliderTick(slider, value)
  return math.floor((value - slider.minimum) / slider.delta + 0.5)
end

local function sliderControls(option, index, value)
  local range = option.range or { 0, 1 }
  local delta = option.delta or 0.01
  local ticks = math.floor((range[2] - range[1]) / delta + 1e-9)
  local places = math.max(decimalPlaces(range[1]), decimalPlaces(delta))
  local slider = { minimum = range[1], ticks = ticks, delta = delta, format = string.format("%%.%df", places) }
  option.slider = slider

  return {
    slider = {
      type = "slider",
      callback = "sliderOptionModified",
      data = index,
      position = { 145, 2 },
      -- The spinner uses global art. Keep native dragging, with separate arrows and a vertically padded track.
      showSpinner = false,
      gridImage = PATH .. "bar.png?border=1;00000000?crop=1;0;52;11",
      jogImages = { baseImage = PATH .. "pointer.png" },
      range = { 0, ticks, 1 },
    },
    decrement = arrow("left", 135, index),
    increment = arrow("right", 198, index),
    value = {
      type = "label",
      value = string.format(slider.format, value),
      fontSize = 7,
      position = { 222, 7 },
      hAnchor = "right",
      vAnchor = "mid",
    },
    reset = {
      type = "button",
      callback = "resetOption",
      data = index,
      position = { 225, 0 },
      pressedOffset = { 0, 0 },
      base = PATH .. "reset_off.png",
      hover = PATH .. "reset_off_stay.png",
      pressed = PATH .. "reset_on.png",
    },
  }
end

local function choiceControls(values, index, value)
  local wrapHeight = ((#values - 1) // CHOICES_PER_LINE) * CHOICE_PITCH_Y
  local buttons = table.create(#values)
  for i, caption in ipairs(values) do
    local id = i - 1
    local line = id // CHOICES_PER_LINE
    local column = id % CHOICES_PER_LINE
    local lineCount = math.min(CHOICES_PER_LINE, #values - line * CHOICES_PER_LINE)
    buttons[i] = {
      id = id,
      data = index,
      selected = value == id,
      text = tostring(caption),
      fontSize = 8,
      position = {
        CHOICE_X + (column + CHOICES_PER_LINE - lineCount) * CHOICE_PITCH_X,
        wrapHeight - line * CHOICE_PITCH_Y,
      },
      pressedOffset = { 0, 0 },
    }
  end
  return {
    choices = {
      type = "radioGroup",
      callback = "selectOptionPressed",
      buttons = buttons,
      baseImage = PATH .. "smalltab_off.png",
      hoverImage = PATH .. "smalltab_off_stay.png",
      baseImageChecked = PATH .. "smalltab_on.png",
      hoverImageChecked = PATH .. "smalltab_on_stay.png",
    },
  },
    ROW_HEIGHT + wrapHeight
end

local function applyValue(option, value)
  if option.isPasses then
    for _, layer in ipairs(option.layers) do
      renderer.setPostProcessLayerPasses(layer, value)
    end
  else
    for _, effect in ipairs(option.effects) do
      renderer.setEffectParameter(effect, option.name, value)
    end
  end
end

local function saveValue(option, value)
  local group = shaderConfig[activeGroup.id]
  if not group then
    group = { enabled = renderer.postProcessGroupEnabled(activeGroup.id) }
    shaderConfig[activeGroup.id] = group
  end
  group.parameters = group.parameters or jobject()
  group.parameters[option.name] = value
  root.setConfiguration(CONFIG, shaderConfig)
end

local function rowPath(index)
  return OPTIONS .. ".rows.row" .. index
end

function sliderOptionModified(action, index)
  local option = options[index]
  local slider = option.slider
  local path = rowPath(index)
  local tick = widget.getSliderValue(path .. ".slider")
  if action ~= "slider" then
    local step = action == "decrement" and -1 or 1
    local nextTick = math.max(0, math.min(slider.ticks, tick + step))
    if nextTick == tick then return end
    tick = nextTick
    widget.setSliderValue(path .. ".slider", tick)
  end
  local value = slider.minimum + tick * slider.delta
  widget.setText(path .. ".value", string.format(slider.format, value))
  applyValue(option, value)
  saveValue(option, value)
end

function resetOption(_, index)
  local option = options[index]
  local value = option.default or 0
  local path = rowPath(index)
  widget.setSliderValue(path .. ".slider", sliderTick(option.slider, value))
  widget.setText(path .. ".value", string.format(option.slider.format, value))
  applyValue(option, value)
  local group = shaderConfig[activeGroup.id]
  if group and group.parameters and group.parameters[option.name] ~= nil then
    group.parameters[option.name] = nil
    if not next(group.parameters) then group.parameters = nil end
    root.setConfiguration(CONFIG, shaderConfig)
  end
end

function selectOptionPressed(button, index)
  local option = options[index]
  local value = assert(tonumber(button))
  applyValue(option, value)
  saveValue(option, value)
end

function toggleGroupEnabled()
  local checked = widget.getChecked(OPTIONS .. ".rows.enabled.switch")
  renderer.setPostProcessGroupEnabled(activeGroup.id, checked, true)
  if activeGroup.enabledParameter then
    for _, effect in ipairs(activeGroup.enabledParameterEffects) do
      renderer.setEffectParameter(effect, activeGroup.enabledParameter, checked)
    end
  end
  shaderConfig = root.getConfiguration(CONFIG)
end

function selectGroup()
  local group = groupsByMember[widget.getListSelected(GROUP_LIST)]
  if not group then return end

  if activeGroup then
    -- The scroll area preserves its distance from the top when its content resizes.
    widget.setScrollOffset(OPTIONS, widget.getMaxScrollPosition(OPTIONS))
    widget.removeChild(OPTIONS, "rows")
  end
  activeGroup = group
  options = {}
  for name, option in pairs(group.parameters or {}) do
    option.name = name
    options[#options + 1] = option
  end
  table.sort(options, byName)

  local saved = shaderConfig[group.id]
  local values = saved and saved.parameters or {}
  local rows = table.create(0, #options + 2)
  rows.enabled = enabledRow(group)
  local height = ROW_HEIGHT
  for index, option in ipairs(options) do
    local value = values[option.name] or option.default or 0
    local children, rowHeight = {}, ROW_HEIGHT
    if option.type == "slider" then
      children = sliderControls(option, index, value)
    elseif option.type == "select" and #option.values > 0 then
      children, rowHeight = choiceControls(option.values, index, value)
    end
    height = height + ROW_GAP + rowHeight
    local row = makeRow(option.label or option.name, children, rowHeight)
    row.position[2] = -height
    rows["row" .. index] = row
  end
  for _, row in pairs(rows) do
    row.position[2] = row.position[2] + height
  end
  rows.banner = {
    type = "image",
    file = optionBackground,
    position = { 0, height + 3 },
    children = {
      title = {
        type = "label",
        value = tostring(group.bannerName or group.name),
        fontSize = 8,
        position = { 112, 7 },
        hAnchor = "mid",
        vAnchor = "mid",
      },
    },
  }
  height = height + 19
  widget.addChild(OPTIONS, { type = "widget", size = { 240, height }, children = rows }, "rows")
  for index, option in ipairs(options) do
    if option.slider then
      local value = values[option.name] or option.default or 0
      widget.setSliderValue(rowPath(index) .. ".slider", sliderTick(option.slider, value))
    end
  end
end

function init()
  optionBackground = config.getParameter("optionBackground", PATH .. "tab.png")
  local saved = root.getConfiguration(CONFIG)
  ---@cast saved JsonObject?
  shaderConfig = saved or {}
  local definitions = renderer.postProcessGroups()
  ---@cast definitions JsonObject
  local groups = {}
  for id, group in pairs(definitions) do
    if not group.hidden then
      group.id = id
      group.name = group.friendlyName or id
      groups[#groups + 1] = group
    end
  end
  table.sort(groups, byName)

  -- The pane keeps its widgets across Lua sessions.
  widget.removeChild(OPTIONS, "rows")
  widget.clearListItems(GROUP_LIST)
  local first
  for _, group in ipairs(groups) do
    local member = widget.addListItem(GROUP_LIST)
    groupsByMember[member] = group
    widget.setText(GROUP_LIST .. "." .. member .. ".label", group.name)
    first = first or member
  end
  widget.setVisible("noShadersMessage", first == nil)
  if first then widget.setListSelected(GROUP_LIST, first) end
end
