-- WidgetParser stores label sizes as unsigned; text boxes reserve two pixels
-- of signed headroom. Only buttons allow an explicit zero.
local maximum <const> = {label = 0xffffffff, textbox = 0x7fffffff - 2, button = 0x7fffffff}

local function repairSize(widget, limit)
  local size = widget.fontSize
  if size == nil then
    -- JSON null and an absent field both read as nil, but only null needs removal.
    local meta = getmetatable(widget)
    if not (meta and meta.__nils and meta.__nils.fontSize) then return false end
  else
    local number = tonumber(size)
    local minimum = widget.type == "button" and 0 or 1
    if number and number >= minimum and number < limit + 1 then
      if math.type(size) == "integer" then return false end
      widget.fontSize = math.floor(number)
      return true
    end
  end
  jremove(widget, "fontSize")
  return true
end

local function repair(node)
  local limit = maximum[node.type]
  local changed = limit and repairSize(node, limit)
  for key, child in pairs(node) do
    -- Widget data is an opaque payload for scripts, not part of the layout.
    if type(child) == "table" and key ~= "data" and repair(child) then changed = true end
  end
  return changed
end

function patch(data, path)
  if type(data) ~= "table" or not repair(data) then return end
  sb.logInfo("[Asterbound Compatibility] Normalized widget fontSize in %s", path)
  return data
end
