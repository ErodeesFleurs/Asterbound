-- Literal asset references belong to collection_references.config. These
-- repairs instead inspect frame grids or extend the effective ability map.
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
