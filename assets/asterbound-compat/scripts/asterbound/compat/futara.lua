-- Even a disabled post-process group must compile during client startup.
local target = "/rendering/effects/DECustomRenderEffect.config"
local source = AsterCompat.provider(target, "Futara's Dragon Engine", "2.012")
if not source then return end
local bytes = AsterCompat.verified(source, target, 29645, "063ba3efc4d5785b")
if not bytes then return end
local config = assert(sb.parseJson(bytes))
local stages = config.effectShaders
if assets.origin(stages.vertex) ~= source or assets.origin(stages.fragment) ~= source then return end
local vertex = AsterCompat.verified(source, stages.vertex, 261, "f33f44ed8b7eb9df")
local fragment = AsterCompat.verified(source, stages.fragment, 1705, "e5bd02f4b06a0305")
if not vertex or not fragment then return end

-- Vulkan injects individual UBO members, not GL array locations. Select the
-- original pair per active slot without materializing two arrays per pixel.
local uniforms, cases = {}, table.create(100)
for i = 1, 100 do
  local data, shape = "WaveData" .. i, "WaveShape" .. i
  uniforms[data] = { uniform = data }
  uniforms[shape] = { uniform = shape }
  cases[i] = ("case %d: data = %s; shape = %s; break;"):format(i - 1, data, shape)
end
local body = fragment:match("vec2 WaveOffset%(.*")
local main = vertex:match("void main%(.*")
if not body or not main then return end
body = AsterCompat.replaceExact(
  body,
  "PixelOffset += WaveOffset(PixelPosition, WaveData[F], WaveShape[F]);",
  "vec4 data, shape;\nswitch (F) {\n"
    .. table.concat(cases, "\n")
    .. "\n}\nPixelOffset += WaveOffset(PixelPosition, data, shape);",
  1
)
if not body then return end
local shaders = {
  vertex = [[#version 450
layout(location = 0) in vec2 vertexPosition;
layout(location = 0) out vec2 ScreenPoint;
]] .. main,
  fragment = [[#version 450
layout(location = 0) in vec2 ScreenPoint;
layout(location = 0) out vec4 PixelColor;
]] .. body,
}

-- An existing adapter or a change to either side of the ABI takes precedence.
local patch = "/scripts/asterbound/compat/futara-vulkan.patch"
assets.add(patch, {
  {
    { op = "test", path = "", value = config },
    { op = "merge", path = "/effectParameters", value = uniforms },
    { op = "add", path = "/effectShadersVulkan", value = shaders },
  },
})
assets.patch(target, patch)
