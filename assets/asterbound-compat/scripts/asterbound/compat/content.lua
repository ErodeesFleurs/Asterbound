-- Literal asset references belong to collection_references.config. These
-- repairs instead inspect frame grids or extend the effective ability map.
local provider <const> = AsterCompat.provider
if
  provider("/items/active/weapons/melee/abilities/spear/spearthrow/spearthrow.weaponability", "Neia Race", "1.1.1")
then
  assets.patch("/items/buildscripts/weaponabilities.config", "/scripts/asterbound/compat/neia-abilities.patch.lua")
end

-- The cauldron animates default.0..7; the docking bay has default.1..3.
-- Supply only their missing preview aliases, retaining the real animation grid.
local function addPreviewAlias(path, source, alias, first)
  local data = sb.parseJson(assets.sourceBytes(source, path))
  local names = data.frameGrid and data.frameGrid.names
  if not names or not names[1] or names[1][1] ~= first then return end
  if data.aliases and data.aliases[alias] ~= nil then return end
  for _, row in pairs(names) do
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
    "1.0.0.1",
    "default.default",
    "default.0",
  },
  { "/objects/landableships/landableships_dockingbay/default.frames", "landableships", "1.1", "default", "default.1" },
}) do
  local source = provider(entry[1], entry[2], entry[3])
  if source then addPreviewAlias(entry[1], source, entry[4], entry[5]) end
end
