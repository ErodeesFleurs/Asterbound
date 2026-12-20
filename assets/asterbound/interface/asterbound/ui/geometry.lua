global math, string
global camera, interface, pane, sb, widget
global UiGeometry

UiGeometry = {}

local pack <const>, unpack <const> = string.pack, string.unpack

function UiGeometry.float32(value)
  return (unpack("f", pack("f", value)))
end

local float <const> = UiGeometry.float32

function UiGeometry.trunc(value)
  return (math.modf(value))
end

function UiGeometry.add(a, b)
  return { float(a[1] + b[1]), float(a[2] + b[2]) }
end

function UiGeometry.multiply(vector, scale)
  return { float(vector[1] * scale), float(vector[2] * scale) }
end

function UiGeometry.rect(position, size)
  return { position[1], position[2], float(position[1] + size[1]), float(position[2] + size[2]) }
end

function UiGeometry.scaledTextStyle(style, scale)
  return sb.jsonMerge(style, { fontSize = UiGeometry.trunc(float((style.fontSize or 8) * scale)) })
end

function UiGeometry.bounds(screen, scale)
  return { math.ceil(float(screen[1] / scale)), math.ceil(float(screen[2] / scale)) }
end

-- Clip in interface pixels, but keep physical screen dimensions for drawing.
-- Centering on the rounded bounds would shift odd windows at fractional scales.
function UiGeometry.refreshViewport(name, screen, scale)
  local size, nextScale = camera.screenSize(), interface.scale()
  if screen and size[1] == screen[1] and size[2] == screen[2] and nextScale == scale then return end
  local bounds = UiGeometry.bounds(size, nextScale)
  pane.setSize(bounds)
  widget.setSize(name, bounds)
  return size, nextScale
end
