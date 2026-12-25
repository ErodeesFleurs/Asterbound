-- WidgetParser stores label sizes as unsigned; text boxes reserve two pixels
-- of signed headroom. Labels and buttons can suppress glyphs with zero.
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
    -- WidgetParser truncates at construction. Leave numeric assets intact for scripts.
    local number = tonumber(size)
    local minimum = widget.type == "textbox" and 1 or 0
    if number and number >= minimum and number < limit + 1 then
      if type(size) == "number" then return false end
      widget.fontSize = number
      return true
    end
  end
  jremove(widget, "fontSize")
  return true
end

-- Native crafting and merchant panes both populate this pair of labels in
-- itemList. A zero here historically hid the text; an explicit visibility
-- still wins. Remove the zero so explicitly visible or re-shown rows use
-- their normal font instead of silently suppressing the glyphs.
local function repairRowLabel(label)
  local size = tonumber(label.fontSize)
  if not (size and size >= 0 and size < 1) then return false end
  if label.visible == nil and not isNull(label, "visible") then label.visible = false end
  jremove(label, "fontSize")
  return true
end

local function hideRowLabels(schema)
  local row = type(schema) == "table" and schema.listTemplate
  if type(row) ~= "table" then return end
  local price, name = row.priceLabel, row.itemName
  if type(price) ~= "table" or price.type ~= "label" or type(name) ~= "table" or name.type ~= "label" then
    return
  end
  local changed = repairRowLabel(price)
  return repairRowLabel(name) or changed
end

local function repair(node, key)
  local limit = maximum[node.type]
  local changed = limit and repairSize(node, limit)
  if key == "itemList" and node.type == "list" then changed = hideRowLabels(node.schema) end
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
