-- Only patch known vanilla sources. Normalize line endings for the fingerprint
-- but edit the original bytes.
local function patchVanilla(path, size, expected, pattern, replacement, expectedCount)
  local source = assets.origin(path)
  if not source then return end
  local metadata = assets.sourceMetadata(source)
  if not metadata or metadata.name ~= "base" then return end

  local bytes = assets.sourceBytes(source, path)
  local normalized = bytes:gsub("\r\n", "\n")
  if #normalized ~= size then return end
  local hash = 0xcbf29ce484222325
  for i = 1, #normalized do
    hash = (hash ~ normalized:byte(i)) * 0x100000001b3
  end
  if hash ~= expected then return end

  local repaired, count = bytes:gsub(pattern, replacement)
  if count == (expectedCount or 1) then assets.add(path, repaired) end
end

-- Spread a spawn wave over its first AI period without changing update(dt).
patchVanilla(
  "/npcs/bmain.lua",
  9027,
  0xc8777bb8221d7550,
  "script%.setUpdateDelta%(10%)",
  "%0; script.setUpdatePhase(entity.id() %% 10)"
)

-- Keep custom cadences and multi-script hosts on their original schedule.
patchVanilla(
  "/monsters/monster.lua",
  8811,
  0x17e9c97bfcb0c61a,
  'script%.setUpdateDelta%(config%.getParameter%("initialScriptDelta", 5%)%)',
  [[local delta = config.getParameter("initialScriptDelta", 5)
  script.setUpdateDelta(delta)
  if delta == 5 then
    local scripts = config.getParameter("scripts")
    if scripts and #scripts == 1 and scripts[1] == "/monsters/monster.lua" then
      script.setUpdatePhase(entity.id() %% 5)
      -- Monster variant parameters are fixed for this controller lifetime.
      -- Never share mutable JSON tables or cache a replacement Lua getter.
      if type(config.getParameter) == "function" then
        local owner = config.getParameter("ownerUuid")
        local liquid = config.getParameter("seeThroughLiquid", true)
        if (owner == nil or type(owner) == "string") and type(liquid) == "boolean" then
          __asterboundTargetConfig = {get = config.getParameter, owner = owner, liquid = liquid}
        end
      end
    end
  end]]
)

-- Vertical and zero impulses never use the gravity-dependent diagonal.
-- Avoid exporting the entire movement configuration for those hits.
local function patchKnockback(path, size, hash)
  patchVanilla(path, size, hash,
    "mcontroller%.baseParameters%(%)%.gravityEnabled and math%.abs%(momentum%[1%]%) > 0",
    "math.abs(momentum[1]) > 0 and mcontroller.baseParameters().gravityEnabled")
end
patchKnockback("/stats/monster_primary.lua", 4327, 0xb1cda0dfdfac24bf)
patchKnockback("/stats/npc_primary.lua", 6052, 0x26009de97bdc9264)
patchKnockback("/stats/spacemonster_primary.lua", 5424, 0xf31081e77deb3bf)

-- Shared helpers also run outside monsters. Only the guarded host above
-- provides these values; other hosts retain the original callbacks.
patchVanilla(
  "/scripts/companions/capturable.lua",
  8714,
  0xaaf432e1c0ca6b8c,
  'return config%.getParameter%("ownerUuid"%)',
  [[local cached = __asterboundTargetConfig
  if cached and cached.get == config.getParameter then return cached.owner end
  %0]]
)

patchVanilla(
  "/scripts/actions/entity.lua",
  2104,
  0x1c386f8aaffbd92c,
  'if not config%.getParameter%("seeThroughLiquid", true%) then',
  [[local cached = __asterboundTargetConfig
  local throughLiquid
  if cached and cached.get == config.getParameter then
    throughLiquid = cached.liquid
  else
    throughLiquid = config.getParameter("seeThroughLiquid", true)
  end
  if not throughLiquid then]]
)

-- Select just the requested section, still returning fresh tables from the
-- effective (possibly mod-patched) document on every call.
patchVanilla(
  "/scripts/actions/reaction.lua",
  8714,
  0x7cccf9c95d03f2c4,
  'root%.assetJson%("/npcs/default_reactions%.config"%)%.(%a+Reactions)',
  'root.assetJson("/npcs/default_reactions.config:%1")',
  2
)

-- Lua 5.5 makes loop controls read-only. Keep the fractional scan bounds
-- and round or clamp only the sample.
patchVanilla(
  "/scripts/actions/flying.lua",
  9203,
  0xf43a23f81add7511,
  "(for y=groundLine%[1%]%[2%], groundPoint%[2%], %-1 do%s+)y = math%.floor%(y%)",
  "%1local y = math.floor(y)"
)
patchVanilla(
  "/stagehands/coordinator/npccombat.lua",
  9214,
  0xecffb7696e759933,
  "(for range = math%.floor%(minRange%), math%.ceil%(maxRange%) do%s+)range = math%.max%(minRange, math%.min%(maxRange, range%)%)",
  "%1local range = math.max(minRange, math.min(maxRange, range))"
)

-- The fossil minigame uses a zero-based working index with a one-based iterator.
patchVanilla(
  "/interface/games/fossilgame/tileset.lua",
  7167,
  0x843c2874f21549c2,
  "for i,value in ipairs%(self%.tiles%) do(%s+)i = i %- 1",
  "for originalIndex,value in ipairs(self.tiles) do%1local i = originalIndex - 1"
)

-- Restore vanilla frame geometry when an SD cursor pack replaces our atlas.
local cursorAtlas = "/cursors/cursors.png"
local cursorWidth = assets.image(cursorAtlas):size()[1]
if cursorWidth == 64 then
  local path = "/cursors/asterbound/revert.frames.patch"
  assets.add(path, '{"frameGrid":{"size":[16,16]}}')
  assets.patch("/cursors/cursors.frames", path)
elseif cursorWidth == 128 and assets.sourceMetadata(assert(assets.origin(cursorAtlas))).name == "asterbound_base" then
  for _, name in ipairs({ "pointer", "inspect", "link" }) do
    assets.patch("/cursors/" .. name .. ".cursor", "/cursors/asterbound/hdcursor.patch.lua")
  end
end

-- Add object patches
local objects = assets.byExtension("object")
local objectPatchPath = "/objects/asterbound/object.patch.lua"
for i = 1, #objects do
  assets.patch(objects[i], objectPatchPath)
end

assets.patch("/interface/windowconfig/songbook.config", "/interface/windowconfig/songbook_search_patch.lua")

assets.patch("/interface/windowconfig/playerinventory.config", "/interface/windowconfig/inventory_cosmetics_patch.lua")

-- Relocate songs to the /songs/ folder

local songs = assets.byExtension("abc")
local count = 0

for i = 1, #songs do
  local song = songs[i]
  if song:sub(1, 7) ~= "/songs/" then
    local data = assets.bytes(song)
    assets.erase(song)
    assets.add("/songs" .. song, data)
    count = count + 1
  end
end

if count > 0 then
  sb.logInfo("Moved %s misplaced songs to /songs/", count)
end

-- Generate each cosmetic slot once. Append digits rather than converting to
-- numbers so custom templates keep their exact precision, including -0.0.
local chestLegsSortOrder = { 14, 8, 2, 0, 15, 9, 3, 1, 4, 5, 6, 7, 10, 11, 12, 13, 16, 17, 18, 19 }
local slotCount = #chestLegsSortOrder
local suffix = {}
for i = 0, slotCount do
  suffix[i] = string.format("%04d", i)
end

for _, path in ipairs(assets.scan("/humanoid/", "cosmetic.animation")) do
  local template = assets.bytes(path)
  for slot = 1, slotCount do
    local animation = template
      :gsub("<slot>", tostring(slot))
      :gsub('"([fz]%a*)"%s*:%s*((%-?)%d+%.%d+)', function(key, value, sign)
        local order = slot
        if key == "zLevelChestLegs" then
          key, order = "zLevel", chestLegsSortOrder[slot]
        elseif key == "flippedZLevelChestLegs" then
          key, order = "flippedZLevel", chestLegsSortOrder[slot]
        elseif key ~= "zLevel" and key ~= "flippedZLevel" then
          return nil -- leave unrelated decimal fields untouched
        end
        if sign == "-" then order = slotCount - order end
        return '"' .. key .. '":' .. value .. suffix[order]
      end)
    assets.add(path .. "." .. slot, animation)
  end
end
