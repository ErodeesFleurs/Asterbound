-- The session pane calls back into the player's status script during UI render.
-- Its cached CanvasPosition already includes PlayerPositionNow. Replace only
-- the follower delta; world spots and delayed commands keep their own origins.
local function syncCanvas()
  local path = "/scripts/customrender/customrender.lua"
  local source = AsterCompat.provider(path, "Futara's Dragon Engine", "2.106")
  if not source then return end
  local hook = "/interface/DECanvasRender/DECanvasRender.lua"
  if assets.origin(hook) ~= source or not AsterCompat.verified(source, hook, 206, "22b9b632f3323001") then
    return
  end
  local text, raw = AsterCompat.verified(source, path, 53494, "3fb70e7b0822ab19")
  if not text then return end

  -- Remove the CPU-clock estimator on both sides of the hook. entity.position()
  -- uses the same presentation sample as the player, even on zero-update frames.
  local declarations, draw, update
  text, declarations = text:gsub("local UICanvasUpdateClock =.-\nlocal UICanvasRenderDelay = [^\n]+\n", "")
  text, draw = text:gsub(
    "\t\tif %(MomentumUpdate%[1%].-\n\t\tend\n",
    "\t\tlocal origin = entity.position()\n"
      .. "\t\tFollowX = origin[1] - PlayerPositionNow[1]\n"
      .. "\t\tFollowY = origin[2] - PlayerPositionNow[2]\n"
  )
  text, update = text:gsub("\tlocal ClockNow = os%.clock%(%)\n\tUICanvasUpdateTime =.-\n\tend\n", "")
  if declarations ~= 1 or draw ~= 1 or update ~= 1 then return end
  if raw:find("\r\n", 1, true) then text = text:gsub("\n", "\r\n") end
  assets.add(path, text)
  sb.logInfo("[Asterbound Compatibility] Synchronized Dragon Engine Canvas with player presentation")
end

syncCanvas()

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
