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
local first, last = draw:find(assignment, hook, true)
if not first then return end
local delay, follow, stop = draw:match("^%s*([^\r\n]+)%s+([^\r\n]+)()", last + 1)
if delay ~= "local DelayPercent = 1 - math.max(0, math.min(1, UpdatePercent))" then return end

local before = assignment
local after = "local UpdatePercent = camera.renderInterpolation and camera.renderInterpolation() or " .. estimate
-- Dropped ticks can snap the player to the current endpoint while the frame
-- still has a fractional phase. Use the same origin that built CanvasPosition.
if follow == "FollowX, FollowY = MomentumUpdate[1] * DelayPercent, MomentumUpdate[2] * DelayPercent"
    and script:find("RenderUI.Render.position[1] + PlayerPositionNow[1]", 1, true)
    and script:find("RenderUI.Render.position[2] + PlayerPositionNow[2]", 1, true)
    and script:find("DEWorldDistance(CustomRenderStack,", 1, true) then
  before = draw:sub(first, stop - 1)
  after = [[local owner = camera.renderInterpolation and DEEntityId and DEEntityId()
local displayed = owner and world.entityPosition(owner)
if displayed then
  DEWorldDistance(CustomRenderStack, "CanvasFollow", displayed, PlayerPositionNow)
  FollowX, FollowY = CustomRenderStack.CanvasFollow[1], CustomRenderStack.CanvasFollow[2]
else
  ]] .. after .. before:sub(#assignment + 1) .. "\nend"
end
local patched = AsterCompat.replaceExact(script, before, after, 1)
if patched then assets.add(path, patched) end
