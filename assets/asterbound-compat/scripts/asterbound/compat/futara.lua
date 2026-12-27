-- Dragon Engine releases often change unrelated parts of this script. Match
-- the follower calculation, not a release number or the entire file.
local path = "/scripts/customrender/customrender.lua"
local owner = AsterCompat.provider(path, "Futara's Dragon Engine")
if not owner or assets.origin("/interface/DECanvasRender/DECanvasRender.lua") ~= owner then return end

local script = assets.bytes(path)
local draw = script:match("function%s+CanvasDraw%s*%(%s*RenderHook%s*%)(.-)\nend")
if not draw or draw:find("camera.renderInterpolation", 1, true) then return end
local hook = draw:find("if RenderHook == true then", 1, true)
if not hook then return end
local estimate = "(os.clock() - UICanvasRenderDelay - UICanvasUpdateClock) / UICanvasUpdateTime"
local assignment = "local UpdatePercent = " .. estimate
local _, last = draw:find(assignment, hook, true)
if not last then return end
local delay = draw:match("^%s*([^\r\n]+)", last + 1)
if delay ~= "local DelayPercent = 1 - math.max(0, math.min(1, UpdatePercent))" then return end

-- Keep the original estimator available for clients without frame sampling.
local patched = AsterCompat.replaceExact(
  script,
  assignment,
  "local UpdatePercent = camera.renderInterpolation and camera.renderInterpolation() or " .. estimate,
  1
)
if patched then assets.add(path, patched) end
