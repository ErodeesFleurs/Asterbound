global AsterCompat, assets, ipairs
AsterCompat.postLoad = true
assets.patch("/help.config", "/scripts/asterbound/compat/help.patch.lua")

-- Only mod definitions can need the legacy image-key migration. Leave the
-- base databases on the native JSON path, with no Lua conversion on read.
for _, extension in ipairs({"matitem", "projectile"}) do
  for _, path in ipairs(assets.byExtension(extension)) do
    local source = AsterCompat.metadata[assets.origin(path)]
    if source and source.name ~= "base" and source.name ~= "asterbound_base" then
      assets.patch(path, "/scripts/asterbound/compat/image_field.patch.lua")
    end
  end
end
