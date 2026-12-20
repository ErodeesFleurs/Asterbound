-- Expand only the selected edit of a fingerprinted script. The collection
-- loader still checks the exact spelling and count of every lifecycle site.
global AsterCompat, string
local held <const> = 'require "/scripts/asterbound/compat/held_effects.lua"\n'
local finite <const> = 'require "/scripts/asterbound/compat/finite_effects.lua"\n'
local bindHeld <const> = held .. "local held = asterboundHeldEffects()\n"
local deferred <const> = held .. "local held\n"
local init <const> = "function init()\n"
local resume <const> = finite .. "\n" .. init .. "  if asterboundResumeOwnEffect() then return end\n"
local tech <const> = "function update(args)"
local monster <const> = "\t\tfu_monsters_update(dt)\n\tend\n"
local expire <const> = "    effect.expire()\n  end"

function AsterCompat.effectEdit(edit)
  local mode = edit.effect
  if mode == "bindHeld" or mode == "bindFinite" then
    local binding = mode == "bindFinite" and finite or (edit.deferred and deferred or bindHeld)
    if edit.afterRequire then return edit.afterRequire, edit.afterRequire .. binding end
    local before = edit.before or "function init()"
    return before, binding .. (edit.adjacent and "" or "\n") .. before
  elseif mode == "tickTech" then
    return tech, tech .. "\n  held.update(args.dt)"
  elseif mode == "tickMonster" then
    return monster .. "end", monster .. "\theld.update(dt)\nend"
  elseif mode == "tickHeld" then
    local before = edit.before or "function update(dt)\n"
    return before, before .. (edit.indent or "\t") .. "held.update(dt)\n"
  elseif mode == "resumeOwn" then
    return init, resume
  elseif mode == "renewAfterExpiry" then
    return expire, expire .. "\n  asterboundRenewOwnEffect(" .. edit.below .. ")"
  end

  -- Dynamic names, sources and timers are literal Lua expressions from the
  -- rule, never captured from the script or evaluated while loading assets.
  local arg = edit.expression or (edit.name and string.format("%q", edit.name))
  if not arg then return end
  local prefix = edit.indent or ""
  if mode == "resumeSaved" then
    -- Bind only in init, after the engine restores the producer's storage.
    local names = "storage." .. edit.storage
    return init,
      init
        .. "\t"
        .. names
        .. " = "
        .. names
        .. " or {}\n"
        .. "\theld = asterboundHeldEffects("
        .. names
        .. ")\n\theld.resumeLegacy("
        .. arg
        .. ")\n"
  elseif mode == "stop" then
    return prefix .. "status.removeEphemeralEffect(" .. arg .. ")", prefix .. "held.stop(" .. arg .. ")"
  end
  if mode ~= "renew" and (edit.source or edit.duration) then return end
  local source = edit.source and ", " .. edit.source or ""
  local separator = edit.compact and "," or ", "
  local add = prefix .. "status.addEphemeralEffect(" .. arg
  local before = add .. separator .. "math.huge" .. source .. ")"
  if mode == "start" then
    return before, prefix .. "held.start(" .. arg .. ")"
  elseif mode == "default" then
    return before, add .. ")"
  elseif mode == "renew" then
    if edit.duration then source = (edit.source and source or ", nil") .. ", " .. edit.duration end
    return before, prefix .. "asterboundRenewEffect(" .. arg .. source .. ")"
  end
end
