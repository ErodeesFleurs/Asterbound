local columnWidth, border = 236, 24
local buttonTop, checkboxHeight = 15, 11
local sliderHeight, zoomTop = 28, 98
local columnHeight = 177
local width, height = columnWidth * 2, columnHeight + sliderHeight

local function crop(image, left, bottom, right, top)
  return image:process(string.format("?crop=%d;%d;%d;%d", left, bottom, right, top))
end

local function canvas(image, w, h)
  return image:process(string.format("?crop=0;0;1;1?scalenearest=%d;%d", w, h))
end

function patch(original)
  local image = canvas(original, columnWidth, columnHeight)
  image:copyInto({ 0, sliderHeight + checkboxHeight }, original)
  image:copyInto({ 0, 0 }, crop(original, 0, 0, columnWidth, buttonTop))

  local secondRow = buttonTop + checkboxHeight
  local thirdRow = secondRow + checkboxHeight
  local checkboxArea = crop(original, 0, buttonTop, columnWidth, secondRow)
  image:copyInto({ 0, secondRow }, checkboxArea)
  image:copyInto({ 0, buttonTop }, checkboxArea)
  image:copyInto({ 0, thirdRow }, crop(original, 0, secondRow, columnWidth, 96))
  local checkbox = crop(image, 19, thirdRow, 117, thirdRow + 9)
  image:copyInto({ 119, thirdRow }, checkbox) -- Anti-Aliasing
  image:copyInto({ 19, secondRow }, checkbox) -- New Lighting
  image:copyInto({ 119, secondRow }, checkbox) -- Hardware Cursor
  image:copyInto({ 19, buttonTop }, checkbox) -- Float scene buffer
  image:copyInto({ 119, buttonTop }, checkbox) -- VSync

  image:copyInto({ 119, 79 }, crop(image, 19, 79, 117, zoomTop)) -- Camera Pan Speed

  -- Insert one slider row above zoom without moving any checkbox/button rows.
  local expanded = canvas(image, columnWidth, height)
  expanded:copyInto({ 0, 0 }, image)
  expanded:copyInto({ 0, zoomTop + sliderHeight }, crop(image, 0, zoomTop, columnWidth, columnHeight))
  expanded:copyInto({ 0, zoomTop }, crop(image, 0, zoomTop - sliderHeight, columnWidth, zoomTop))
  -- The FPS slider spans both columns, with its value on the right.
  expanded:copyInto({ 19, 107 }, crop(original, 55, 108, 181, 126))

  -- Extend the backdrop without stretching pixels or retaining a center border.
  local wide = canvas(expanded, width, height)
  wide:copyInto({ 0, 0 }, expanded)
  local edge = original:size()[1] - border
  local panel = expanded:process(string.format("?crop=100;50;101;51?scalenearest=%d;%d", width - border - edge, height))
  wide:copyInto({ edge, 0 }, panel)
  wide:copyInto({ width - border, 0 }, crop(expanded, edge, 0, edge + border, height))
  return wide
end
