global AsterCompat, assets, ipairs, pairs
AsterCompat.postLoad = true
assets.patch("/help.config", "/scripts/asterbound/compat/help.patch.lua")

-- A patch can target a vanilla asset without changing its origin. Only omit
-- the general migration passes when the entire source list is first-party.
local bundled <const> = {
  base = "Base Game Assets",
  asterbound_base = "Asterbound Assets",
  asterbound_compat = "Asterbound Mod Compatibility",
  opensb_base = "Asterbound Legacy Dependency Marker",
}
AsterCompat.bundledOnly = true
for _, metadata in pairs(AsterCompat.metadata) do
  local expected = bundled[metadata.name]
  if
    not expected
    or expected ~= metadata.friendlyName
    or (metadata.scripts and (metadata.name == "base" or metadata.name == "opensb_base"))
  then
    AsterCompat.bundledOnly = false
    break
  end
end
if AsterCompat.bundledOnly then return end

-- A mod can introduce flicker through a patch on a stock object.
for _, path in ipairs(assets.scan(".object")) do
  assets.patch(path, "/scripts/asterbound/compat/object_flicker.patch.lua")
end

-- Image aliases are a mod-only convention, unlike the general migrations.
local function patchImages(paths)
  for _, path in ipairs(paths) do
    local source = AsterCompat.metadata[assets.origin(path)]
    if source and source.name ~= "base" and source.name ~= "asterbound_base" then
      assets.patch(path, "/scripts/asterbound/compat/image_field.patch.lua")
    end
  end
end
patchImages(AsterCompat.byExtension("matitem"))
patchImages(assets.scan(".projectile"))
