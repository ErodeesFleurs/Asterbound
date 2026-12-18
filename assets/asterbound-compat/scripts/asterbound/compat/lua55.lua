-- Expand only authored fragments, never patterns over a mod's Lua source.
-- Callers verify the full provider bytes, preserve CRLF and count literal sites.
global AsterCompat, error

local function loop(before, iterator, step, init)
  -- Keep any trailing newline or extra context in the literal match. Only the
  -- first control is read-only; leave other variables and the iterator intact.
  local indent, name, clause, tail = before:match("^([ \t]*)for ([%w_]+)([^\n]* do)(.*)$")
  iterator = iterator or name
  local body = "\n" .. indent .. (indent:sub(1, 1) == "\t" and "\t" or (" "):rep(step or 2))
  local value = iterator
  if init then
    -- A first assignment can initialize the copy directly. Match complete
    -- names so e.g. range never rewrites minRange or maxRange.
    before = before .. body .. name .. " = " .. init
    value = init:gsub("%f[%w_]" .. name .. "%f[^%w_]", iterator)
  end
  return before, indent .. "for " .. iterator .. clause .. body .. "local " .. name .. " = " .. value .. tail
end

function AsterCompat.lua55Edit(edit)
  local kind, before = edit.lua55, edit.before
  if kind == "dump" then
    local header = (" "):rep(edit.indent or 6) .. "for k,v in pairs(o) do\n"
    return loop(header, edit.iterator or "originalKey", edit.step or 3)
  elseif kind == "loop" then
    return loop(before, edit.iterator, edit.step, edit.init)
  elseif kind == "local" then
    local indent, name, rest = before:match("^([ \t]*)([%w_]+)(.*)$")
    -- A multi-assignment may have non-local destinations after the control.
    if rest:sub(1, 1) == "," then return before, indent .. "local " .. name .. "\n" .. before end
    return before, indent .. "local " .. name .. rest
  elseif kind == "global" then
    -- Keep the serialized key; only a reserved local needs a new name.
    before = before or ".global"
    return before, (before:gsub("%.?%f[%w_]global%f[^%w_]", edit.rename or '["global"]'))
  end
  error("Unknown Lua 5.5 edit: " .. kind)
end
