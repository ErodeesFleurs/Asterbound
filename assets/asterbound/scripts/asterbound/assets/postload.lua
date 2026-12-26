-- Only patch known vanilla sources. Normalize line endings for the fingerprint
-- but edit the original bytes.
local function patchVanilla(path, size, expected, pattern, replacement, expectedCount, extra)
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
  if count ~= (expectedCount or 1) then return end
  if extra then
    repaired = extra(repaired)
    if not repaired then return end
  end
  assets.add(path, repaired)
end

-- Host callbacks are installed after loading the entry scripts. Capture them
-- before any setup hooks, and leave a Mod-wrapped init on the ordinary path.
local function bindAtInit(setup)
  return "local vanillaInit\n%0\n  if init == vanillaInit then\n" .. setup .. "\n  end"
end

local function rememberInit(script)
  return script .. "\nvanillaInit = init\n"
end

-- Spread a spawn wave over its first AI period without changing update(dt).
patchVanilla(
  "/npcs/bmain.lua",
  9027,
  0xc8777bb8221d7550,
  "function init%(%)",
  bindAtInit([[    if npc and entity.targetSight then
      __asterboundNpc = {
        exists = world.entityExists, position = world.entityPosition, magnitude = world.magnitude,
        origin = entity.position, sight = entity.entityInSight, track = entity.targetSight,
        query = world.entityQuery, queryCount = world.entityQueryCount
      }
    end]]),
  1,
  function(script)
    local result, count = script:gsub("script%.setUpdateDelta%(10%)",
      "%0; script.setUpdatePhase(entity.id() %% 10)")
    if count == 1 then return rememberInit(result) end
  end
)

-- Entry scripts load before host callbacks exist. Collect function identities
-- during require, then bind the live callbacks before constructing the tree.
local function monsterBindings(script)
  local result, count = script:gsub("function init%(%)", [[%0
  local fast = __asterboundBehavior
  local scripts = config.getParameter("scripts")
  if scripts and #scripts == 1 and scripts[1] == "/monsters/monster.lua" then
    fast.valid, fast.sight = entity.isValidTarget, entity.entityInSight
    fast.exists, fast.position = world.entityExists, world.entityPosition
    fast.magnitude, fast.query = world.magnitude, world.entityQuery
    fast.id, fast.queryCount = entity.id, world.entityQueryCount
  else
    __asterboundBehavior = nil
  end]])
  if count == 1 then return "__asterboundBehavior = {}\n" .. result end
end

-- Keep custom cadences and multi-script hosts on their original schedule.
patchVanilla(
  "/monsters/monster.lua",
  8811,
  0x17e9c97bfcb0c61a,
  'script%.setUpdateDelta%(config%.getParameter%("initialScriptDelta", 5%)%)',
  [[local delta = config.getParameter("initialScriptDelta", 5)
  script.setUpdateDelta(delta)
  if delta == 5 then
    if __asterboundBehavior then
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
  end]],
  1,
  monsterBindings
)

-- These decorators only gate a child or transform its terminal status.
-- The engine keeps a running child and does not resample the gate on resume.
patchVanilla("/scripts/behavior.lua", 4847, 0x79a5bbfcfe344efa, "$", [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then
  fast[inverter], fast[optional] = "invert", "optional"
  fast[succeeder], fast[failer] = "succeed", "fail"
end
]])

-- Return nil before invoking a replaced dependency: the ordinary coroutine
-- must handle any yield, results or blackboard access in that case.
patchVanilla("/scripts/actions/world.lua", 10177, 0x487b50a45ef5e061, "$", [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then
  local exists, inRange = entityExists, entityInRange
  fast[exists] = function(args)
    if __asterboundTargetConfig and world.entityExists == fast.exists then
      return exists(args)
    end
  end
  fast[inRange] = function(args)
    if __asterboundTargetConfig and args.range and world.entityExists == fast.exists
       and world.entityPosition == fast.position and world.magnitude == fast.magnitude then
      if args.entity == nil or args.position == nil then return false end
      local position = world.entityPosition(args.entity)
      return position ~= nil and world.magnitude(position, args.position) <= args.range
    end
  end
end
]])

patchVanilla("/scripts/actions/pets.lua", 878, 0x64847570ecc74368, "$", [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then
  fast[hasOwner] = function(args)
    local cached = __asterboundTargetConfig
    if cached and args.owner == nil and fast.owner and capturable.ownerUuid == fast.owner
       and cached.get == config.getParameter then
      return cached.owner ~= nil
    end
  end
end
]])

-- Keep the two passes: a notification or a faction change can intervene
-- between the initial nearest query and validation of the merged target list.
patchVanilla("/scripts/actions/npc.lua", 10414, 0x90853cdeeab314ba,
  "local filterActive = function%(entityId%).-or contains%(targets, entityId%) then",
  [[local fast = rawget(_ENV, "__asterboundNpc")
  local function trackingSight(id, active)
    if fast and world.entityExists == fast.exists and entity.position == fast.origin
       and world.entityPosition == fast.position and world.magnitude == fast.magnitude
       and entity.entityInSight == fast.sight and entity.targetSight == fast.track
       and type(args) == "table" and type(rawget(args, "trackingRange")) == "number" then
      return entity.targetSight(id, args.trackingRange)
    end
    if active and not world.entityExists(id) then return nil end
    if world.magnitude(entity.position(), world.entityPosition(id)) > args.trackingRange then
      return nil
    end
    return not not entity.entityInSight(id)
  end

  local filterActive = function(entityId)
    local visible = trackingSight(entityId, true)
    if visible == false then outOfSight[entityId] = args.losTime end
    return visible == true
  end

  local filterNew = function(entityId)
    if not trackingSight(entityId, false) or contains(targets, entityId) then]],
  1,
  function(script)
    local result, count = script:gsub(
      "world%.entityQuery%(entity%.position%(%), args%.trackingRange,",
      [[local query = world.entityQuery
    if fast and query == fast.query and world.entityQueryCount == fast.queryCount then
      query = fast.queryCount
    end
    query(entity.position(), args.trackingRange,]])
    if count == 1 then return result end
  end
)

-- notify has side effects on every candidate, including those outside the
-- final circle. Count accepted results without manufacturing the ID array.
patchVanilla("/scripts/actions/notification.lua", 1301, 0x9c79381dd813cf01,
  'local notified = world%.entityQuery%(args%.position, args%.range, (%b{})%)%s+if #notified > 0 then',
  [[local options = %1
  local fast = __asterboundTargetConfig and __asterboundBehavior or __asterboundNpc
  if fast and world.entityQuery == fast.query and world.entityQueryCount == fast.queryCount then
    return world.entityQueryCount(args.position, args.range, options) > 0
  end
  if #world.entityQuery(args.position, args.range, options) > 0 then]],
  1,
  function(script)
    return script .. [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then
  local broadcast = broadcastNotification
  fast[broadcast] = function(args)
    if __asterboundTargetConfig and entity.id == fast.id and world.entityQuery == fast.query
       and world.entityQueryCount == fast.queryCount then
      return broadcast(args)
    end
  end
end
]]
  end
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
  %0]],
  1,
  function(script)
    return script .. [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then fast.owner = capturable.ownerUuid end
]]
  end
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
  if not throughLiquid then]],
  1,
  function(script)
    return script .. [[

local fast = rawget(_ENV, "__asterboundBehavior")
if fast then
  local valid, sight = isValidTarget, entityInSight
  fast[valid] = function(args)
    if __asterboundTargetConfig and entity.isValidTarget == fast.valid then
      return valid(args)
    end
  end
  fast[sight] = function(args)
    local cached = __asterboundTargetConfig
    if cached and cached.liquid and cached.get == config.getParameter
       and world.entityExists == fast.exists and entity.entityInSight == fast.sight then
      -- entityInSight already rejects entities removed during this tick.
      return args.entity ~= nil and entity.entityInSight(args.entity)
    end
  end
end
]]
  end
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
patchVanilla("/stagehands/coordinator.lua", 4881, 0xf0bb59cd95dc99e2, "function init%(%)",
  bindAtInit([[    local scripts = config.getParameter("scripts")
    if scripts and #scripts == 2 and scripts[1] == "/stagehands/coordinator.lua"
       and scripts[2] == "/scripts/behavior.lua" then
      __asterboundCoordinator = {
        sort = table.sort, magnitude = world.magnitude, position = world.entityPosition,
        debugPoint = world.debugPoint, line = world.lineTileCollision
      }
    end]]),
  1,
  rememberInit
)

patchVanilla(
  "/stagehands/coordinator/npccombat.lua",
  9214,
  0xecffb7696e759933,
  "(for range = math%.floor%(minRange%), math%.ceil%(maxRange%) do%s+)range = math%.max%(minRange, math%.min%(maxRange, range%)%)",
  "%1local range = math.max(minRange, math.min(maxRange, range))",
  1,
  function(script)
    -- Preserve the order and duplicate points on each ring. Project the
    -- footprint once instead of exporting two masks and a floor per point.
    local scan, count = script:gsub("for _,([xy]Dir) in ipairs%(%{1, %-1%}%) do", "for %1 = 1, -1, -2 do")
    if count ~= 2 then return end
    local result, matches = scan:gsub("function validAttackPosition%(position, bounds, avoidLiquid%).-\nend",
      [[function validAttackPosition(position, bounds, avoidLiquid)
  return world.rectTileSupported(rect.translate(bounds, position), avoidLiquid and 0.1 or nil)
end]])
    if matches ~= 1 then return end

    -- npcCombat is called through runFunction. Keep Lua's exact sort and
    -- tie order, but sample each wrapped key once per member, not per comparison.
    local sorted, sorts = result:gsub("table%.sort%(rangedPositions, function%(a,b%).-end%)",
      [[local fast = rawget(_ENV, "__asterboundCoordinator")
        if fast and table.sort == fast.sort and world.magnitude == fast.magnitude
           and world.entityPosition == fast.position and world.debugPoint == fast.debugPoint
           and world.lineTileCollision == fast.line and attackPositionsInRange == vanillaScan
           and validAttackPosition == vanillaPoint then
          if #rangedPositions > 1 then
            local distance = {}
            for i = 1, #rangedPositions do
              local p = rangedPositions[i]
              distance[p] = world.magnitude(p, npcPosition)
            end
            table.sort(rangedPositions, function(a,b) return distance[a] < distance[b] end)
          end
        else
          %0
        end]])
    if sorts == 1 then
      return "local vanillaScan, vanillaPoint\n" .. sorted ..
        "\nvanillaScan, vanillaPoint = attackPositionsInRange, validAttackPosition\n"
    end
  end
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
