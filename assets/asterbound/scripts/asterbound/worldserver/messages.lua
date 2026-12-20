global message, modules, tonumber, world

local function keepAlive(_, _, time)
  return world.setExpiryTime(tonumber(time) or 0)
end

modules.messages = {
  init = function()
    message.setHandler("keepAlive", keepAlive)
  end,
}
