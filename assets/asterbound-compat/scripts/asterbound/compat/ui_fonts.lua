-- Register after the layout and translation patches. Do not parse every mod's
-- configs during startup or replace a provider's raw asset.
local script <const> = "/scripts/asterbound/compat/ui_fonts.patch.lua"
for _, extension in ipairs({"tooltip", "itemdescription"}) do
  for _, path in ipairs(assets.byExtension(extension)) do
    assets.patch(path, script)
  end
end

-- Include standalone station/shop configs, not the .object assets themselves.
-- The patch restricts these mixed-use directories to explicit UI subtrees.
for _, path in ipairs(assets.byExtension("config")) do
  local lower = path:lower()
  if lower:find("/interface/", 1, true) or lower:find("/ui/", 1, true)
      or lower:find("/gui/", 1, true) or lower:find("/quests/", 1, true)
      or lower:find("/objects/", 1, true) or lower:find("/professions/", 1, true) then
    assets.patch(path, script)
  end
end
