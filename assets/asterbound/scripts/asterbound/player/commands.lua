global loadstring, message, modules, pairs, pcall, sb, status, tostring, type

local commands <const> = {}
local function register(name, func)
  commands[name] = func
end

local function initCommands()
  for name, func in pairs(commands) do
    message.setHandler({ name = "/" .. name, localOnly = true }, func)
  end
end

modules.commands = { init = initCommands, register = register }

register("run", function(src)
  local compiled, chunk = pcall(loadstring, src, "/run")
  if not compiled then return "^#f00;compile error: " .. tostring(chunk) end

  ---@cast chunk function
  local ran, result = pcall(chunk)
  if not ran then return "^#f00;error: " .. tostring(result) end
  if result == nil or type(result) == "string" then return result end

  local ok, printed = pcall(sb.printJson, result)
  if not ok then
    ok, printed = pcall(sb.print, result)
  end
  if not ok then return "^#f00;could not print return value: " .. tostring(printed) end
  return printed
end)

register("headrotation", function()
  local key <const> = "disableHeadRotation"
  if status.statusProperty(key) == true then
    status.setStatusProperty(key, nil)
    return "Head rotation is now enabled for this character"
  end
  status.setStatusProperty(key, true)
  return "Head rotation is now disabled for this character"
end)
