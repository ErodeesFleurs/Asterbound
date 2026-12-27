-- Stardust Core Lite measures wheel movement with nested, disabled scroll areas.
-- Replace the probe and its reader together; don't change native scrolling for other UIs.
global AsterCompat, assets, ipairs, sb, table
local root <const> = "/sys/metagui/"
local build, core, widgets = root .. "build.lua", root .. "core.lua", root .. "widgets.lua"
local source = AsterCompat.provider(core, "QuickbarMini")
if not source or assets.origin(build) ~= source or assets.origin(widgets) ~= source then return end
local builder = AsterCompat.verified(source, build, 4811, "56cd56905adc591c")
local script = AsterCompat.verified(source, core, 23940, "22f7176d4c205e0a")
if not builder or not script or not AsterCompat.verified(source, widgets, 54586, "d38ca9c88c58e41a") then return end

-- Use the same hit test for hover and wheel, but not the previous tick's hover target.
local hitTest <const> = [[
local function mouseTarget(position)
  local path = widget.getChildAt(position)
  path = path and path:sub(2)
  while path and not mouseMap[path] do path = path:match('^(.*)%..-$') end
  local w = mouseMap[path]
  while w and not w:isMouseInteractable() do w = w.parent end
  return w
end
]]

-- Install after the pane's own scripts. Keep capture, scroll mode, nested bubbling
-- and the mod's animated onMouseWheelEvent handlers (some return nil after scrolling).
local input <const> = [[
  local previousInput = onInput
  function onInput(event)
    if previousInput and previousInput(event) then return true end
    if event.type ~= "wheel" or not widget.inMember("_tracker", event.screenPosition) then return false end
    local w = mouseCaptor or mouseTarget(event.screenPosition)
    local handled = false
    while w do
      if w:isWheelInteractable() then
        handled = true
        if w:onMouseWheelEvent(-event.direction) then break end
      end
      w = w.parent
    end
    return handled
  end
]]

-- The fingerprints above pin the complete blocks. Keep the end marker of each
-- range and copy the intervening original code only once.
local function splice(text, ranges)
  local parts, cursor = {}, 1
  for _, range in ipairs(ranges) do
    local first, last = text:find(range[1], cursor, true)
    if not first then return end
    parts[#parts + 1] = text:sub(cursor, first - 1)
    parts[#parts + 1] = range[3] or ""
    cursor = text:find(range[2], last + 1, true)
    if not cursor then return end
  end
  parts[#parts + 1] = text:sub(cursor)
  return table.concat(parts)
end

builder = splice(builder, {
  { "-- assembly aids for scroll area", 'player.interact("ScriptPane"' },
  { "    _wheel = ", "\n" },
})
script = splice(script, {
  { "local wheel = { }", "local worldId", hitTest },
  { "  do -- set up scrollwheel test assembly", "  mg.theme.decorate()" },
  { "  update, uninit = sysUpdate, sysUninit", "  frame:updateGeometry()", "  update, uninit = sysUpdate, sysUninit\n" .. input },
  { "local function recreateWheelChild()", "function uninit()" },
  { "  wheel.block()", "\n" },
  { "  local wheelDir", "  local lmp = mg.mousePosition" },
  { "  setWheelActive(false)", "  if mw ~= lastMouseOver then", "  local mw = mouseCaptor or mouseTarget(vec2.add(mg.windowPosition, mg.mousePosition))\n" },
  { "  if wheelDir then -- send mouse wheel event", "  if keyFocus or mw then" },
})
if not builder or not script then return end
assets.add(build, builder)
assets.add(core, script)
sb.logInfo("[Asterbound Compatibility] Enabled native wheel input for Stardust Core Lite metaGUI")
