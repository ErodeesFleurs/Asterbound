global chat, modules, player, root, sb, string, type

local commands <const> = modules.commands
local savedPath <const> = "savedHumanoids."
modules.identity = {}

local function display(value)
  if type(value) == "string" then return value end
  return sb.printJson(value, 1)
end

local function setResult(name, value)
  return string.format("Set %s to %s", name, display(value))
end

local function getIdentity(name)
  local identity = player.humanoidIdentity()
  if not name then return sb.printJson(identity, 1) end
  if identity[name] == nil and name ~= "imagePath" then
    return string.format("%s is not a part of the identity", name)
  end
  return display(identity[name])
end

local function setIdentity(name, value)
  if type(name) == "table" then
    player.setHumanoidIdentity(name)
    return getIdentity()
  end

  local identity = player.humanoidIdentity()
  local previous = identity[name]
  if name == "imagePath" then
    if value ~= nil and type(value) ~= "string" then
      return "imagePath must be null or a string"
    end
  elseif previous == nil then
    return string.format("%s is not a part of the identity", name)
  elseif type(previous) ~= type(value) then
    return string.format("%s must be a %s", name, type(previous))
  end
  identity[name] = value
  player.setHumanoidIdentity(identity)
  return setResult(name, value)
end

local function applyIdentity(identity, parameters)
  player.setHumanoidParameters(parameters)
  player.setHumanoidIdentity(identity)
  player.refreshHumanoidParameters()
end

local function saveIdentity(name)
  if type(name) ~= "string" then return "You must provide a name for this identity" end
  if name:find(".", 1, true) then return "Name cannot contain '.'" end
  if not root.getConfigurationPath("savedHumanoids") then
    root.setConfigurationPath("savedHumanoids", {})
  end
  local path = savedPath .. name
  root.setConfigurationPath(path, {
    identity = player.humanoidIdentity(),
    parameters = player.getHumanoidParameters(),
  })
  return "Saved identity to starbound.config:" .. path
end

local function loadIdentity(name)
  if type(name) ~= "string" then return "You must provide a name to load from" end
  local path = savedPath .. name
  local humanoid = root.getConfigurationPath(path)
  if not humanoid then return "No saved identity named " .. name end
  applyIdentity(humanoid.identity, humanoid.parameters)
  return "Loaded identity from starbound.config:" .. path
end

commands.register("identity", function(args)
  local method, name, value = chat.parseArguments(args)
  if not method or method == "get" or method == "" then
    return getIdentity(name)
  elseif method == "set" and name then
    return setIdentity(name, value)
  elseif method == "randomize" then
    ---@cast name string?
    local identity, parameters = root.generateHumanoidIdentity(name or player.species(), nil, player.gender())
    applyIdentity(identity, parameters)
    return "Randomized identity"
  elseif method == "save" then
    return saveIdentity(name)
  elseif method == "load" then
    return loadIdentity(name)
  end
  return "Usage: /identity <get|set> [path] [value]\n/identity randomize [species]\n/identity <save|load> [name]"
end)

commands.register("humanoidParameters", function(args)
  local method, name, value = chat.parseArguments(args)
  if not method or method == "get" or method == "" then
    if not name then return sb.printJson(player.getHumanoidParameters(), 1) end
    ---@cast name string
    return sb.printJson(player.getHumanoidParameter(name))
  elseif method == "set" and name then
    if type(name) == "table" then
      player.setHumanoidParameters(name)
      return sb.printJson(player.getHumanoidParameters(), 1)
    end
    ---@cast name string
    player.setHumanoidParameter(name, value)
    return setResult(name, value)
  end
  return "Usage: /humanoidParameters <get|set> [path] [value]"
end)

commands.register("description", function(args)
  if not args or args == "" then return player.description() end
  player.setDescription(args)
  return "Description set to " .. args .. ". Warp or rejoin for it to take effect."
end)
