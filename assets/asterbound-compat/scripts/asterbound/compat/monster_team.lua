-- The [FFS] "Dae Victims" patch copies FFS cultist vehicles into *_dae monster
-- types and writes a damageTeam value the strict monster parameter reader
-- rejects. The provider is a local mods package, not a Workshop source, so
-- identify it by metadata or file name and repair only matching monster types
-- after every source has been indexed. Other providers and already-valid
-- values stay untouched, and no installed files are rewritten.
local NAME = "Titillating Tentacle Porn Pack FFS Dae Victims Patch"
local VERSION = "1.0"
local SUFFIX = "ffs_dae victims.pak"
local SCRIPT = "/scripts/asterbound/compat/monster_team.patch.lua"

local function targetSource(source)
  if not source then return false end
  local metadata = assets.sourceMetadata(source)
  if metadata and metadata.name == NAME and metadata.version == VERSION then return true end
  local lower = source:lower()
  return lower:find(SUFFIX, 1, true) ~= nil
end

local daeSources = {}
for _, source in ipairs(assets.sourcePaths()) do
  if targetSource(source) then daeSources[source] = true end
end
local installed = next(daeSources) ~= nil
if not installed then return end

for _, path in ipairs(assets.scan(nil, ".monstertype")) do
  local lower = path:lower()
  -- A later source may override the same virtual path, so match the FFS cultist
  -- family by name as well as the package's own files.
  local named = lower:find("ffs_cultist_", 1, true) and lower:find("_dae%.monstertype$")
  if named or daeSources[assets.origin(path)] then
    assets.patch(path, SCRIPT)
  end
end
