global ipairs, next, require, script, setmetatable, table, type
global modules, init, update, uninit

-- Registration order matters, and a script's filename need not match its module key.
local registry <const> = {}
local order <const> = {}
local updates

local function hooks(field)
  local list = {}
  for i = 1, #order do
    local module = registry[order[i]]
    if type(module[field]) == "function" then
      list[#list + 1] = module
    end
  end
  return list
end

local dispatch
local function prepareUpdates()
  updates = hooks("update")
  -- Other scripts in this context can wrap or replace the global callback.
  if #updates == 0 and update == dispatch then
    script.setUpdateDelta(0)
  end
end

function dispatch(...)
  -- A late registration can precede the definitions of its methods.
  if not updates then prepareUpdates() end
  local list = updates
  for i = 1, #list do
    local hook = list[i].update
    if hook then hook(...) end
  end
end

modules = setmetatable({}, {
  __call = function(_, path, names)
    for _, name in ipairs(names) do
      require(path .. name .. ".lua")
    end
  end,
  __index = registry,
  __pairs = function() return next, registry, nil end,
  __newindex = function(_, name, module)
    if module == nil then
      for i = 1, #order do
        if order[i] == name then
          table.remove(order, i)
          break
        end
      end
    elseif registry[name] == nil then
      order[#order + 1] = name
    end
    registry[name] = module
    if updates and #updates == 0 and update == dispatch then
      script.setUpdateDelta(1)
    end
    updates = nil
  end,
})

function init(...)
  script.setUpdateDelta(1)
  for _, module in ipairs(hooks("init")) do
    module.init(...)
  end
  prepareUpdates()
end

update = dispatch

function uninit(...)
  updates = nil
  for _, module in ipairs(hooks("uninit")) do
    module.uninit(...)
  end
end
