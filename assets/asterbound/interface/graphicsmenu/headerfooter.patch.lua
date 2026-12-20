local width, border = 472, 24

function patch(original)
  local size = original:size()
  local x = math.floor(size[1] / 2)
  local image = original:process(string.format("?crop=%d;0;%d;%d?scalenearest=%d;1", x, x + 1, size[2], width))
  image:copyInto({ 0, 0 }, original:process(string.format("?crop=0;0;%d;%d", border, size[2])))
  image:copyInto(
    { width - border, 0 },
    original:process(string.format("?crop=%d;0;%d;%d", size[1] - border, size[1], size[2]))
  )
  return image
end
