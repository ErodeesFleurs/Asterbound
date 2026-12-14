-- Multiplayer guns alpha 25. Check the effective include loader and both ends
-- of each cycle after all ordinary overrides, not just the installed package.
local main = "/mpguns_core/main.lua"
local source = assets.origin(main)
local metadata = source and assets.sourceMetadata(source)
if not metadata or metadata.name ~= "mpguns" or metadata.version ~= "alpha 25"
    or metadata.steamContentId ~= "1931428350" then return end

local function known(path, size, expected)
  if assets.origin(path) ~= source then return end
  local bytes = assets.sourceBytes(source, path)
  local text = bytes:gsub("\r\n", "\n")
  if #text ~= size then return end
  local hash = 0xcbf29ce484222325
  for i = 1, #text do hash = (hash ~ text:byte(i)) * 0x100000001b3 end
  if hash == expected then return bytes end
end

if not known(main, 2261, 0x521493213b758826) then return end
local scripts = "/mpguns_core/scripts/"

-- directory() needs only the native config.getParameter, which config.lua
-- forwards unchanged. Keep the real config:getAnimation -> directory edge.
local directory = known(scripts .. "directory.lua", 394, 0x4846e818d4571c00)
if directory and known(scripts .. "config.lua", 1183, 0x550d37964eb62d7e) then
  local repaired = directory:gsub('^include "config"\r?\n', '')
  assets.add(scripts .. "directory.lua", repaired)
  sb.logInfo("[Asterbound Compatibility] Removed Multiplayer guns directory -> config import cycle")
end

-- gunv2 loads rails -> rail. The reverse dependency is real, but is used
-- only when applying stats, after the modules have finished loading.
local rail = known(scripts .. "rail.lua", 1601, 0x7903a13cbcc4cc94)
if rail and known(scripts .. "rails.lua", 2309, 0x2dd0d184866dcc90) then
  local repaired = rail:gsub('include "rails"\r?\n', '')
  repaired = repaired:gsub('function rail:applyStats%(stats%)(\r?\n)', '%0    include "rails"%1')
  assets.add(scripts .. "rail.lua", repaired)
  sb.logInfo("[Asterbound Compatibility] Deferred Multiplayer guns rail -> rails import until applyStats")
end
