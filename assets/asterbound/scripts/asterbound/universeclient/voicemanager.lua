-- Manages the voice HUD indicators and click-to-mute/unmute.
global input, interface, math, modules, string, table, tostring, voice

local INDICATOR_PATH <const> = "/interface/asterbound/voicechat/indicator/"
local BACK <const> = INDICATOR_PATH .. "back.png"
local FRONT <const> = INDICATOR_PATH .. "front.png"
local FRONT_MUTED <const> = INDICATOR_PATH .. "front_muted.png"
local WIDTH <const> = 300
local HEIGHT <const> = 48
local ROW_STEP <const> = HEIGHT + 4
local MARGIN <const> = 50
local LINE_PADDING <const> = 12
local LINE_WIDTH <const> = WIDTH - 4
local LINE_END <const> = LINE_WIDTH - LINE_PADDING
local FONT_DIRECTIVES <const> = "?border=1;333;3337?border=1;333;3330"
local NAME_PREFIX <const> = "^noshadow,white,set;"

local canvas
local visible = false
local hoveredSpeaker, hoveredIndex
local hoveredPosition <const> = { 0, 0 }

-- Canvas takes the drawable, position and text settings by value.
local position <const> = { 0, 0 }
local image <const> = { image = BACK, centered = false }
local text <const> = { position = { 0, 0 }, horizontalAnchor = "left", verticalAnchor = "mid" }
local color <const> = { 50, 210, 255, 255 }
local padding <const> = { image = BACK, position = { 0, 0 }, color = color, centered = false }
local bar <const> = {
  line = { { LINE_PADDING, HEIGHT / 2 }, { LINE_END, HEIGHT / 2 } },
  width = HEIGHT,
  color = color,
}

local function paddingImage(left, right)
  return string.format("%s?crop=%i;0;%i;%i?fade=fff;1", BACK, left, right, HEIGHT)
end

local LEFT_CAP <const> = paddingImage(0, LINE_PADDING)

local function drawLevel(db)
  local width = math.floor(LINE_WIDTH * math.exp(db * 0.05) + 0.5)
  if width <= 0 then return end
  color[4] = 255 * math.min(1, math.sqrt(width / 350))
  padding.image = width >= LINE_PADDING and LEFT_CAP or paddingImage(0, width)
  padding.position[1] = 0
  canvas:drawDrawable(padding, position)
  if width <= LINE_PADDING then return end
  bar.line[2][1] = math.min(width, LINE_END)
  canvas:drawDrawable(bar, position)
  if width > LINE_END then
    padding.image = paddingImage(LINE_END, width)
    padding.position[1] = LINE_END
    canvas:drawDrawable(padding, position)
  end
end

local function mouseOverSpeaker(mouse, pos, expand)
  return mouse[1] > pos[1] - expand
    and mouse[1] < pos[1] + WIDTH + expand
    and mouse[2] > pos[2] - expand
    and mouse[2] < pos[2] + HEIGHT + expand
end

local function drawSpeaker(mouse, speaker, index)
  position[2] = MARGIN + (index - 1) * ROW_STEP
  image.image = BACK
  canvas:drawDrawable(image, position)
  drawLevel(speaker.smoothDecibels)

  local hovering = not speaker.isLocal and mouseOverSpeaker(mouse, position, 0)
  local action = hovering and (speaker.muted and "^#31d2f7;Unmute^reset; " or "^#f43030;Mute^reset; ") or ""
  text.position[1], text.position[2] = position[1] + 49, position[2] + HEIGHT / 2
  text.horizontalAnchor = "left"
  canvas:drawText(NAME_PREFIX .. action .. speaker.name, text, 16, nil, nil, nil, FONT_DIRECTIVES)
  image.image = speaker.muted and FRONT_MUTED or FRONT
  canvas:drawDrawable(image, position)

  if not hovering then return end
  hoveredSpeaker, hoveredIndex = speaker, index
  hoveredPosition[1], hoveredPosition[2] = position[1], position[2]
  if input.keyHeld("LShift") then
    text.position[1] = position[1] + WIDTH - LINE_PADDING
    text.horizontalAnchor = "right"
    canvas:drawText(
      "^#fff7,font=iosevka-semibold;" .. tostring(speaker.speakerId),
      text,
      16,
      nil,
      nil,
      nil,
      FONT_DIRECTIVES
    )
  end

  if input.mouseDown("MouseLeft") then
    local muted = not voice.speakerMuted(speaker.speakerId)
    interface.queueMessage((muted and "^#f43030;Muted^reset; " or "^#31d2f7;Unmuted^reset; ") .. speaker.name, 4, 0.5)
    voice.setSpeakerMuted(speaker.speakerId, muted)
    speaker.muted = muted
  end
end

-- Reuse the ordered snapshot. A speaker that stopped talking stays pinned even
-- if there are no longer enough active rows to fill the gap below it.
local function pinSpeaker(speakers)
  for i = 1, #speakers do
    if speakers[i].speakerId == hoveredSpeaker.speakerId then
      hoveredSpeaker = speakers[i]
      if i == hoveredIndex then return #speakers end
      table.remove(speakers, i)
      break
    end
  end
  if hoveredIndex > #speakers then
    speakers[hoveredIndex] = hoveredSpeaker
    return hoveredIndex
  end
  table.insert(speakers, hoveredIndex, hoveredSpeaker)
  return #speakers
end

local function drawIndicators()
  local speakers = voice.speakers()
  local count = #speakers
  local mouse
  if hoveredSpeaker then
    mouse = canvas:mousePosition()
    if mouseOverSpeaker(mouse, hoveredPosition, 16) then
      count = pinSpeaker(speakers)
    else
      hoveredSpeaker, hoveredIndex = nil, nil
    end
  end

  if count == 0 then
    if visible then
      canvas:clear()
      visible = false
    end
    return
  end

  canvas:clear()
  visible = true
  mouse = mouse or canvas:mousePosition()
  position[1] = canvas:size()[1] - WIDTH - MARGIN
  for i = 1, count do
    if speakers[i] then drawSpeaker(mouse, speakers[i], i) end
  end
end

local function initVoice()
  canvas = interface.bindCanvas("voice", true)
  canvas:clear()
  visible = false
  hoveredSpeaker, hoveredIndex = nil, nil
end

local function uninitVoice()
  if visible then canvas:clear() end
  visible = false
  hoveredSpeaker, hoveredIndex = nil, nil
  canvas = nil
end

modules.voice_manager = { init = initVoice, update = drawIndicators, uninit = uninitVoice }
