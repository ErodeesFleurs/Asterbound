-- WidgetParser stores label sizes as unsigned; text boxes reserve two pixels
-- of signed headroom. Only buttons allow an explicit zero.
local maximum <const> = { label = 0xffffffff, textbox = 0x7fffffff - 2, button = 0x7fffffff }

local function isNull(widget, key)
  local meta = getmetatable(widget)
  return meta and meta.__nils and meta.__nils[key]
end

local function repairSize(widget, limit)
  local size = widget.fontSize
  if size == nil then
    -- JSON null and an absent field both read as nil, but only null needs removal.
    if not isNull(widget, "fontSize") then return false end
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

-- Native crafting and merchant panes both populate this pair of labels in
-- itemList. A zero here historically hid the text; an explicit visibility
-- still wins. The normal size pass below removes the invalid fontSize.
local function hideRowLabels(schema)
  local row = type(schema) == "table" and schema.listTemplate
  if type(row) ~= "table" then return end
  local price, name = row.priceLabel, row.itemName
  if type(price) ~= "table" or price.type ~= "label" or type(name) ~= "table" or name.type ~= "label" then
    return
  end
  if price.visible == nil and tonumber(price.fontSize) == 0 and not isNull(price, "visible") then
    price.visible = false
  end
  if name.visible == nil and tonumber(name.fontSize) == 0 and not isNull(name, "visible") then name.visible = false end
end

local function repair(node, key)
  if key == "itemList" and node.type == "list" then hideRowLabels(node.schema) end
  local limit = maximum[node.type]
  local changed = limit and repairSize(node, limit)
  for name, child in pairs(node) do
    -- Widget data is an opaque payload for scripts, not part of the layout.
    if type(child) == "table" and name ~= "data" and repair(child, name) then changed = true end
  end
  return changed
end

function patch(data, path)
  if type(data) ~= "table" then return end
  local lower = path:lower()
  -- Outside dedicated UI directories only descend into actual pane roots.
  if
    lower:sub(-7) == ".config"
    and not (
      lower:find("/interface/", 1, true)
      or lower:find("/ui/", 1, true)
      or lower:find("/gui/", 1, true)
      or lower:find("/quests/", 1, true)
    )
  then
    local changed = type(data.paneLayout) == "table" and repair(data.paneLayout)
    if type(data.gui) == "table" and repair(data.gui) then changed = true end
    if not changed then return end
  elseif not repair(data) then
    return
  end
  sb.logInfo("[Asterbound Compatibility] Normalized widget fontSize in %s", path)
  return data
end
