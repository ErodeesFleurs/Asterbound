-- Only visit actual operation lists, never the values of unrelated patches.
-- In particular, Starforge ships optional debris additions inside comments.
local function orderVelocities(ops)
  local changed = false
  for _, op in ipairs(ops) do
    if type(op) ~= "table" then return nil end
    if op[1] then
      local nested = orderVelocities(op)
      if nested == nil then return nil end
      changed = changed or nested
    elseif op.op == "add" and op.path == "/spaceDebrisFields/-" and type(op.value) == "table" then
      local range = op.value.velocityRange
      if type(range) == "table" and #range == 2
        and type(range[1]) == "number" and type(range[2]) == "number"
        and range[1] < 0 and range[2] < range[1] then
        range[1], range[2] = range[2], range[1]
        changed = true
      end
    end
  end
  return changed
end

local function shadowPalette(ops)
  local seen, count = {}, 0
  for _, op in ipairs(ops) do
    if type(op) ~= "table" or type(op.path) ~= "string" then return end
    local index, key = op.path:match("^/bodyColor/(%d+)/([^/]+)$")
    if key == "0db100" then return end
    if key == "odb100" then
      if op.op ~= "add" or #index ~= 1 or seen[index] or type(op.value) ~= "string"
        or not op.value:match("^%x%x%x%x%x%x$") then return end
      seen[index], count = true, count + 1
      op.path = "/bodyColor/" .. index .. "/0db100"
    end
  end
  return count == 10
end

function AsterCompat.repairValue(mode, original)
  local data = AsterCompat.parseJson(original)
  if not data then return end
  if mode == "debrisVelocity" then
    if orderVelocities(data) then return data end
  elseif mode == "shadowPalette" then
    if shadowPalette(data) then return data end
  elseif mode == "battlePackDye" and data.itemName == "battlepack" and type(data.colorOptions) == "table" then
    local default = data.colorOptions[1]
    if type(default) == "table" and default.a85636 == "bob3b6" then
      default.a85636 = "b0b3b6"
      return data
    end
  end
end

-- A malformed projectile cannot reach a Lua patch. Escape the exact string
-- just for parsing, then verify that it belongs to the explosion action.
function AsterCompat.repairExplosion(original, edit)
  if not assets.exists(edit.after) then return end
  local escaped = edit.before:gsub("\\", "\\\\")
  local quoted = AsterCompat.replaceExact(original, '"' .. edit.before .. '"', '"' .. escaped .. '"', edit.count)
  if not quoted or AsterCompat.parseJson(original) then return end
  local data = AsterCompat.parseJson(quoted)
  if not data or data.projectileName ~= "pumpbomb" or type(data.actionOnReap) ~= "table" then return end
  local match
  for _, action in ipairs(data.actionOnReap) do
    if type(action) == "table" and action.action == "config" then
      if action.file == edit.after then return end
      if action.file == edit.before then
        if match then return end
        match = action
      end
    end
  end
  if match then
    match.file = edit.after
    return data
  end
end

local provider <const> = AsterCompat.provider
if provider("/items/active/weapons/melee/abilities/spear/spearthrow/spearthrow.weaponability", "Neia Race") then
  assets.patch("/items/buildscripts/weaponabilities.config", "/scripts/asterbound/compat/neia-abilities.patch.lua")
end

-- The cauldron animates default.0..7; the docking bay has default.1..3.
-- Supply only their missing preview aliases, retaining the real animation grid.
local function addPreviewAlias(path, source, alias, first)
  local ok, data = pcall(sb.parseJson, assets.sourceBytes(source, path))
  if not ok or type(data) ~= "table" or type(data.frameGrid) ~= "table" then return end
  local names = data.frameGrid.names
  if type(names) ~= "table" or type(names[1]) ~= "table" or names[1][1] ~= first then return end
  if data.aliases ~= nil and (type(data.aliases) ~= "table" or data.aliases[alias] ~= nil) then return end
  for _, row in pairs(names) do
    if type(row) ~= "table" then return end
    for _, name in pairs(row) do
      if name == alias then return end
    end
  end
  data.aliases = data.aliases or {}
  data.aliases[alias] = first
  assets.add(path, data)
end

for _, entry in ipairs({
  {
    "/objects/misc/brewology_wizardryCauldron/cauldronDeco.frames",
    "mwh_brewology",
    "default.default",
    "default.0",
  },
  { "/objects/landableships/landableships_dockingbay/default.frames", "landableships", "default", "default.1" },
}) do
  local source = provider(entry[1], entry[2])
  if source then addPreviewAlias(entry[1], source, entry[3], entry[4]) end
end
