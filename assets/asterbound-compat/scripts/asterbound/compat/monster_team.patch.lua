-- Both variant types store a byte. Reproduce the old numeric conversion only
-- at the actual team slots, not in scripts, equipment or arbitrary JSON.
local function numeric(value)
  return type(value) == "number" and value == value and math.abs(value) ~= math.huge
end

local function narrow(value, default)
  if value == nil then return end
  if not numeric(value) then return default end
  if math.type(value) == "integer" and value >= 0 and value <= 255 then return end
  return math.tointeger((value < 0 and math.ceil(value) or math.floor(value)) % 256)
end

-- Only the local Dae Victims compatibility policy also covers the type root
-- and substitutes the monster default for non-numeric values. A later source
-- can replace one of the cultist types while the package is still installed.
local function daeSource(source)
  local meta = assets.sourceMetadata(source)
  return (meta and meta.name == "Titillating Tentacle Porn Pack FFS Dae Victims Patch" and meta.version == "1.0")
    or source:lower():match("ffs_dae victims%.pak$")
end

-- The installed source list is shared by all reads in this patch context.
local hasDae
local function daeType(path)
  if hasDae == false then return false end
  if daeSource(assets.origin(path)) then
    hasDae = true
    return true
  end
  if not path:lower():match("ffs_cultist_.*_dae%.monstertype$") then return false end
  if hasDae == nil then
    hasDae = false
    for _, source in ipairs(assets.sourcePaths()) do
      if daeSource(source) then
        hasDae = true
        break
      end
    end
  end
  return hasDae
end

local function repairMonster(data, path)
  local base = data.baseParameters
  local value
  if type(base) == "table" then value = base.damageTeam end
  local default, root
  if (data.damageTeam ~= nil or (value ~= nil and not numeric(value))) and daeType(path) then
    default = 2
    root = narrow(data.damageTeam, default)
  end
  local team = narrow(value, default)
  if team then base.damageTeam = team end
  if root then data.damageTeam = root end
  return team or root
end

-- Tiled supports a property dictionary and an array of {name, value} entries.
-- Retain the original parameters slot; never rewrite a shared group default.
local function parameterSlot(fields)
  if type(fields) ~= "table" then return end
  if #fields == 0 then return fields, "parameters" end
  local slot
  for _, field in ipairs(fields) do
    if type(field) ~= "table" then return end
    if field.name == "parameters" then
      if slot then return end
      slot = field
    end
  end
  return slot, "value"
end

-- Different brush keys coexist after inheritance and consume the same JSON.
-- Only an override of the same key is unambiguous.
local function brush(fields, kind, name)
  if type(fields) ~= "table" then return false end
  local current
  for index, field in pairs(fields) do
    local key, value = index, field
    if type(index) == "number" then
      if type(field) ~= "table" or type(field.name) ~= "string" then return false end
      key, value = field.name, field.value
    end
    if key == "stagehand" or key == "vehicle" or key == "item" then return false end
    if key == "monster" or key == "npc" or key == "object" then
      if current or (kind and kind ~= key) or type(value) ~= "string" or value == "" then return false end
      current, name = key, value
    end
  end
  return current or kind, name
end

-- TmxTilesets uses the last covering external definition, not a globally
-- fixed GID. Read only candidate tilesets, including other mods' patches.
local function tileBrush(map, cache, gid, kind, name)
  if math.type(gid) ~= "integer" or gid < 0 or gid > 0xffffffff or gid & 0x60000000 ~= 0 then
    return false
  end
  gid = gid & 0x1fffffff
  for i = #map.tilesets, 1, -1 do
    local ref = map.tilesets[i]
    if
      type(ref) ~= "table"
      or math.type(ref.firstgid) ~= "integer"
      or ref.firstgid < 0
      or ref.firstgid > 0x1fffffff
    then
      return false
    end
    local index = gid - ref.firstgid
    if index >= 0 then
      local set = cache[i]
      if not set then
        if type(ref.source) ~= "string" then return false end
        local path = ref.source:lower():match("^.*(/tilesets/[^:?]+%.json)$")
        if not path or path:find("..", 1, true) then return false end
        local ok, data = pcall(assets.json, path)
        if not ok or type(data) ~= "table" or math.type(data.tilecount) ~= "integer" then return false end
        set = data
        cache[i] = set
      end
      if index < set.tilecount then
        -- Tileset::create only populates entries of the tileproperties map.
        if set.tileproperties == nil then return kind, name end
        if type(set.tileproperties) ~= "table" then return false end
        local tile = set.tileproperties[tostring(index)]
        if tile == nil then return kind, name end
        if set.properties ~= nil then
          kind, name = brush(set.properties, kind, name)
          if kind == false then return false end
        end
        return brush(tile, kind, name)
      end
    end
  end
  return false
end

local spawners <const> = {
  invisiblemonsterspawner = true,
  monsterspawner = true,
  ffs_invisiblemonsterspawner = true,
}

local function repairObject(map, cache, object, kind, name)
  local slot, key = parameterSlot(object.properties)
  if not slot then return end
  local text = slot[key]
  if type(text) ~= "string" then return end
  local first, last, start = text:find('"damageTeam"%s*:%s*()[-+.%deE]+')
  if not first then return end
  local team = narrow(tonumber(text:sub(start, last)))
  if not team then return end

  if object.gid ~= nil then
    kind, name = tileBrush(map, cache, object.gid, kind, name)
    if kind == false then return end
  end
  kind, name = brush(object.properties, kind, name)
  if not kind or (kind == "object" and not spawners[name]) then return end

  local ok, data = pcall(sb.parseJson, text)
  if not ok or type(data) ~= "table" then return end
  local params = data
  if kind == "object" then
    local spawner = data.spawner
    if
      type(spawner) ~= "table"
      or type(spawner.monsterTypes) ~= "table"
      or type(spawner.monsterTypes[1]) ~= "string"
    then
      return
    end
    params = spawner.monsterParams
  end
  if type(params) ~= "table" or narrow(params.damageTeam) ~= team then return end

  -- Preserve the rest of the string verbatim. Reject lookalikes in comments,
  -- nested objects and strings instead of trusting a textual match alone.
  local updated = text:sub(1, start - 1) .. team .. text:sub(last + 1)
  params.damageTeam = team
  local parsed, result = pcall(sb.parseJson, updated)
  if not parsed or not sb.jsonEqual(data, result) then return end
  slot[key] = updated
  return true
end

local function repairMap(map)
  if map.tilewidth ~= 8 or map.tileheight ~= 8 or type(map.layers) ~= "table" or type(map.tilesets) ~= "table" then
    return
  end
  local changed, cache
  for _, layer in ipairs(map.layers) do
    if type(layer) == "table" and layer.type == "objectgroup" and type(layer.objects) == "table" then
      local kind, name
      if layer.properties ~= nil then
        kind, name = brush(layer.properties)
      end
      if kind ~= false then
        cache = cache or {}
        for _, object in ipairs(layer.objects) do
          if type(object) == "table" and repairObject(map, cache, object, kind, name) then changed = true end
        end
      end
    end
  end
  return changed
end

function patch(data, path)
  if type(data) ~= "table" then return end
  local extension = path:match("%.([^.]*)$"):lower()
  if extension == "json" then
    if not repairMap(data) then return end
  elseif extension == "npctype" then
    local team = narrow(data.damageTeam)
    if not team then return end
    data.damageTeam = team
  elseif extension ~= "monstertype" or not repairMonster(data, path) then
    return
  end
  sb.logInfo("[Asterbound Compatibility] Normalized damageTeam in %s", path)
  return data
end
