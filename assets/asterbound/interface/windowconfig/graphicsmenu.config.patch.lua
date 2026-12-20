local function clone(layout, source, name)
  local copy = sb.jsonMerge(layout[source], {})
  layout[name] = copy
  return copy
end

local function shift(widget, x, y)
  local position = widget.position
  position[1] = position[1] + x
  position[2] = position[2] + (y or 0)
  return widget
end

local function moveto(thing, otherthing)
  thing.position[1] = otherthing.position[1]
  thing.position[2] = otherthing.position[2]
  return thing
end

-- Offsets from the shifted multiTexture row: label X, checkbox X, shared Y.
local toggles = {
  { "antiAliasing", "SUPER-SAMPLED AA", 98, 99, 0 },
  { "newLighting", "NEW LIGHTING", 0, 0, -11 },
  { "hardwareCursor", "HARDWARE CURSOR", 98, 99, -11 },
  { "hdr", "FLOAT SCENE BUFFER", 0, 0, -22 },
  { "vsync", "VSYNC", 98, 99, -22 },
  { "enhancedLighting", "MATERIAL OPTICS", 236, 236, 22 },
  { "waterEffects", "WATER EFFECTS", 334, 335, 22 },
  { "terrainShadows", "DYNAMIC SHADOWS", 236, 236, 11 },
  { "terrainBounce", "INDIRECT LIGHT", 334, 335, 11 },
  { "materialReflection", "MATERIAL REFLECTION", 236, 236, 0 },
}

function patch(config)
  local layout = config.paneLayout
  layout.panefeature.positionLocked = false
  layout.panefeature.anchor = "center"
  if layout.bgShine then
    layout.bgShine.zlevel = -10
  end

  -- upshift from bottom, so we can add new checkbox rows
  local upshift = 11

  shift(layout.zoomLabel, 0, upshift)
  shift(layout.zoomSlider, 0, upshift)
  shift(layout.zoomValueLabel, 0, upshift)
  for i = 1, 32 do
    config.zoomList[i] = i
  end
  -- Create the camera pan speed widgets
  shift(clone(layout, "zoomLabel", "cameraSpeedLabel"), 100).value = "CAMERA PAN SPEED"
  shift(clone(layout, "zoomSlider", "cameraSpeedSlider"), 100)
  shift(clone(layout, "zoomValueLabel", "cameraSpeedValueLabel"), 100)
  config.cameraSpeedList = jarray()
  for i = 1, 50 do
    config.cameraSpeedList[i] = i / 10
  end

  -- Create the interface scale widgets
  shift(clone(layout, "zoomLabel", "interfaceScaleLabel"), 0, 56).value = "INTERFACE SCALE"
  shift(clone(layout, "zoomSlider", "interfaceScaleSlider"), 0, 56)
  shift(clone(layout, "zoomValueLabel", "interfaceScaleValueLabel"), 0, 56)
  config.interfaceScaleList = { 0 } -- 0 = AUTO!
  for i = 1, 17 do
    config.interfaceScaleList[i + 1] = 0.75 + i / 4
  end

  -- One native slider row for presentation-only FPS limits.
  local fpsLabel = shift(clone(layout, "zoomLabel", "renderFpsLabel"), 49, 28)
  fpsLabel.value = "RENDER FPS LIMIT"
  local fpsSlider = shift(clone(layout, "zoomSlider", "renderFpsSlider"), 0, 28)
  fpsSlider.gridImage = layout.resSlider.gridImage
  shift(clone(layout, "zoomValueLabel", "renderFpsValueLabel"), 82, 28)
  config.renderFpsList = { 0, 30, 60, 75, 90, 120, 144, 165, 180, 240, 360 }

  -- shift up all checkboxes
  for _, key in ipairs({
    "fullscreen",
    "borderless",
    "monochrome",
    "interactiveHighlight",
    "speechBubble",
    "textureLimit",
    "multiTexture",
  }) do
    shift(layout[key .. "Label"], 0, upshift)
    shift(layout[key .. "Checkbox"], 0, upshift)
  end

  for _, row in ipairs(toggles) do
    local name, text, labelX, checkboxX, y = table.unpack(row)
    shift(clone(layout, "multiTextureLabel", name .. "Label"), labelX, y).value = text
    shift(clone(layout, "multiTextureCheckbox", name .. "Checkbox"), checkboxX, y)
  end

  -- Leave room for the longer reflection label before the quality selector.
  layout.materialReflectionLabel.hAnchor = "left"
  local row = layout.materialReflectionCheckbox.position
  row[1] = 262
  layout.materialReflectionLabel.position[1] = row[1] + 12
  local arrow = "/interface/asterbound/shaders/right_"
  layout.terrainShadowQuality = {
    type = "button",
    position = { row[1] + 108, row[2] },
    base = arrow .. "off.png",
    hover = arrow .. "stay.png",
    pressed = arrow .. "on.png",
  }
  layout.terrainShadowQualityLabel = {
    type = "label",
    position = { row[1] + 120, row[2] },
    hAnchor = "left",
    fontSize = 7,
    value = "SHADOW: MED",
  }

  -- Create shader menu button
  shift(moveto(clone(layout, "accept", "showShadersMenu"), layout.interfaceScaleSlider), 112, -2).caption = "Shaders"

  -- A second column keeps every output control visible at the existing height.
  for _, row in ipairs({
    { "renderOutput", "OUTPUT MODE", 56 },
    { "renderExposure", "SCENE EXPOSURE", 28 },
    { "hdrPaperWhite", "HDR PAPER WHITE", 0 },
    { "hdrPeak", "HDR PEAK LUMINANCE", -28 },
  }) do
    shift(clone(layout, "renderFpsLabel", row[1] .. "Label"), 236, row[3]).value = row[2]
    shift(clone(layout, "renderFpsSlider", row[1] .. "Slider"), 236, row[3])
    shift(clone(layout, "renderFpsValueLabel", row[1] .. "ValueLabel"), 236, row[3])
  end
  layout.renderOutputStatusLabel = {
    type = "label",
    position = { 354, layout.materialReflectionCheckbox.position[2] - 4 },
    hAnchor = "mid",
    vAnchor = "top",
    wrapWidth = 212,
    fontSize = 7,
    mouseTransparent = true,
    value = "",
  }

  shift(layout.title, 0, 52 + upshift)
  layout.title.position[1] = 236
  shift(layout.resLabel, 0, 56 + upshift)
  shift(layout.resSlider, 0, 56 + upshift)
  shift(layout.resValueLabel, 0, 56 + upshift)
  return config
end
