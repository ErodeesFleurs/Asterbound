if AsterCompat.bundledOnly then return end

-- Register on the merged assets in postLoad. Tiled maps and their external
-- tilesets must stay lazy: most of them are never loaded in a given world.
local script <const> = "/scripts/asterbound/compat/monster_team.patch.lua"
for _, suffix in ipairs({ ".monstertype", ".npctype" }) do
  for _, path in ipairs(assets.scan(suffix)) do
    assets.patch(path, script)
  end
end
for _, path in ipairs(assets.scan("/dungeons/", ".json")) do
  assets.patch(path, script)
end
