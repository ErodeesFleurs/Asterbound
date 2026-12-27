-- Source-owned repairs for the published patches listed below. Do not read the
-- patched target during onLoad: other mods may inspect it in their postLoad.
-- Replacing the registered slot preserves both earlier and later overlays.
local installed = 0
local provider = AsterCompat.provider
local Patch = AsterCompat.patchOps

-- Match each registered source once, even if both raw and normalized pins fit.
local function legacyPatch(length, hash, change)
  return { { size = length, hash = hash, mode = "fnv32", change = change } }
end

local function repair(name, path, length, hash, change, variants)
  local sources = AsterCompat.sources[name]
  if not sources then return end
  local target = path:sub(1, -7)
  if not assets.exists(target) then return end
  -- Numeric legacy pins cover raw bytes. New hex strings use normalized FNV64.
  local mode = type(hash) == "number" and "fnv32" or nil
  for index, source in ipairs(sources) do
    local patch, apply
    if hash then
      local bytes, _, variant = AsterCompat.verified(source, path, length, hash, mode, variants)
      if bytes then patch = AsterCompat.parseJson(bytes) end
      apply = variant and variant.change or change
    else
      patch, apply = AsterCompat.sourceJson(source, path), change
    end
    if patch then
      local replacement, replacementTarget = apply(patch, target)
      if replacement then
        local prefix = "/scripts/asterbound/compat/translation/" .. name:gsub("[^%w_]", "_")
        if #sources > 1 then prefix = prefix .. "/" .. index end
        local replacementPath = prefix .. path
        if type(replacement) == "string" then replacementPath = replacementPath .. ".lua" end
        assets.add(replacementPath, replacement)
        if assets.patchReplace(target, path, source, replacementPath, replacementTarget) then
          installed = installed + 1
        end
      end
    end
  end
end

local function optionalFields(patch, first, last)
  for i = first, last or first do
    if not Patch.optional(patch[i]) then return end
  end
  return patch
end

-- Inspect the provider's unpatched JSON only. Unpinned layouts must still
-- contain the structure addressed by the translated operations.
local function providerJson(path, name, length, hash)
  local source = provider(path, name)
  if not source then return end
  if not hash then return AsterCompat.sourceJson(source, path) end
  local bytes = AsterCompat.verified(source, path, length, hash, "fnv32")
  if bytes then return AsterCompat.parseJson(bytes) end
end

local function hasTable(path, name, query)
  local data = providerJson(path, name)
  return data and type(sb.jsonQuery(data, query, false)) == "table"
end

-- Keep the original provider's registration slot. A redirect is valid only
-- for the intended effective destination, not merely a file at the same path.
local function redirect(patch, target, name, length, hash)
  if hash then
    if not AsterCompat.known(target, name, length, hash, "fnv32") then return end
  else
    local data = providerJson(target, name)
    if not data or data[1] ~= nil then return end
    for _, operation in ipairs(patch) do
      local key = operation.path and operation.path:match("^/([^/]+)/")
      if key and data[key] == nil then return end
    end
  end
  return patch, target
end

-- Official SChinese V108_241106_09 / UTC-241105-1953. The regex is an optional
-- textbox property, not a required pre-existing field. Keep all 18 labels and
-- the intended Unicode-capable 32-character constraint when a UI omits regex.
-- https://github.com/sffxzzp/Starbound-Chinese/releases/tag/UTC-241105-1953
repair(
  "SChinese",
  "/interface/windowconfig/charcreation.config.patch",
  1714,
  3687157494,
  function(patch)
    return optionalFields(patch, 17)
  end
)

-- Starforge V.1.2 builds tooltipFields afresh and then merges
-- tooltipFieldsOverride. Translate the latter instead of the discarded old
-- tooltipFields; all descriptions, names, abilities and other overrides remain.
-- Workshop 2431875552 + 2957520130, items/buildscripts/starforge-builduniqueweapon.lua:151.
local function starforgeTooltip(patch)
  for _, operation in ipairs(patch) do
    if operation.path == "/tooltipFields/subtitle" then operation.path = "/tooltipFieldsOverride/subtitle" end
  end
  return patch
end

-- 1.1 reserialized the patches but still targets the old fields. Each row
-- pins the 1.0 patch, the 1.1 patch and the latter's V.1.2 target, in order.
local function repairStarforge(entry, change)
  if not AsterCompat.sources.StarforgeSchinese then return end
  repair("StarforgeSchinese", entry[1], entry[4], entry[5], function(patch, target)
    if AsterCompat.known(target, "The Starforge v1.0", entry[6], entry[7]) then return change(patch) end
  end, legacyPatch(entry[2], entry[3], function(patch, target)
    if provider(target, "The Starforge v1.0") then return change(patch) end
  end))
end

for _, entry in ipairs({
  {
    "/items/active/weapons/ranged/unique/behemoth/starforge-behemoth.activeitem.patch",
    365,
    3994709025,
    352,
    "59b33b026b02bab8",
    2682,
    "8ec0ac2674ec07ae",
  },
  {
    "/items/active/weapons/ranged/legendary/frenzy/starforge-frenzy.activeitem.patch",
    319,
    2750621681,
    306,
    "f77116860ed28dac",
    3113,
    "f2b8f4a104c6d777",
  },
  {
    "/items/active/weapons/ranged/unique/tidewalker/starforge-tidewalker.activeitem.patch",
    289,
    3449553169,
    276,
    "3428e3694de6a728",
    3363,
    "001923bb430d8f13",
  },
  {
    "/items/active/weapons/ranged/unique/lightofsorrow/starforge-lightofsorrow.activeitem.patch",
    334,
    1576409617,
    321,
    "79c7f7b139375ee0",
    3281,
    "0c8535517eea6d6d",
  },
  {
    "/items/active/weapons/ranged/unbound/unboundburstshotgun/unboundburstshotgun.activeitem.patch",
    422,
    419022840,
    409,
    "f8893ddefc904b53",
    4290,
    "8d5090ea448a2cab",
  },
  {
    "/items/active/weapons/ranged/unbound/raventoxin/starforge-raventoxin.activeitem.patch",
    352,
    3332459597,
    339,
    "797ba25d24f12d42",
    4677,
    "fceda994a8e55d1e",
  },
  {
    "/items/active/weapons/ranged/unique/bloodveil/bloodveil.activeitem.patch",
    334,
    839366318,
    321,
    "c8148233f5fa13c5",
    5470,
    "dcbd77a4fcd50326",
  },
  {
    "/items/active/weapons/ranged/legendary/fever/starforge-fever.activeitem.patch",
    319,
    2496212815,
    306,
    "6ec8ebafd5862a60",
    3078,
    "382584d30166c1b3",
  },
  {
    "/items/active/weapons/melee/broadsword/thalasso/gravediggershovel/gravediggershovel.activeitem.patch",
    325,
    2566325906,
    312,
    "74af561367cf23a5",
    1033,
    "207268d28e6aa2c8",
  },
  {
    "/items/active/weapons/ranged/legendary/ferment/starforge-ferment.activeitem.patch",
    310,
    136676372,
    297,
    "f7605ceff6c2995f",
    3905,
    "37ab2cb438953ce2",
  },
  {
    "/items/active/weapons/ranged/unique/tearoftheguidinglight/starforge-tearoftheguidinglight.activeitem.patch",
    497,
    1722336138,
    479,
    "175283707247cfb0",
    5497,
    "86c3ad4b7be91e41",
  },
}) do
  repairStarforge(entry, starforgeTooltip)
end

-- These object descriptions are optional inspection overrides. Add the actual
-- published translations even when the English object relies on /description.
repairStarforge({
  "/objects/dungeons/katahelruins/katahelthrone/katahelthrone.object.patch",
  406,
  1274783404,
  393,
  "55357d81427989a9",
  568,
  "b3bd3f9cc6809225",
}, function(patch)
  return optionalFields(patch, 3)
end)

repairStarforge({
  "/objects/yukai/other/yukaitidetuner/effigies/cephaloworm/cephalowormeffigy.object.patch",
  1310,
  3530218408,
  1267,
  "3c093f0c52fe7f83",
  1749,
  "88ceb7a0bc4f548d",
}, function(patch)
  return optionalFields(patch, 3, 9)
end)

-- The forgemaster hut is no longer advertised by Starforge's cockpit patch.
-- Guard only that obsolete entry, retaining the two translations after it.
local cockpitPatch = "/interface/cockpit/cockpit.config.patch"
local function starforgeCockpit(patch)
  patch[4] = Patch.whenExists(patch[4], "/displayDungeons/starforge-yukaiforgemasterhut")
  return patch
end
repair("StarforgeSchinese", cockpitPatch, 1126, "5a635fb54d1d84d8", function(patch)
  -- Starforge itself adds the dungeon records only with More Planet Info.
  -- Check its own patch slot, not the globally visible Chinese patch.
  local sources = AsterCompat.sources["The Starforge v1.0"]
  if not sources then return end
  for _, source in ipairs(sources) do
    if AsterCompat.verified(source, cockpitPatch, 6237, "f47672af4e85fac2") then
      return Patch.guardGroup(starforgeCockpit(patch), "/displayDungeons")
    end
  end
end, legacyPatch(1154, 2043294281, starforgeCockpit))

-- Spardan 1.2.4a supplies the ability definition through altAbilityType; the
-- item's empty altAbility object is the supported override location.
for _, entry in ipairs({
  { "/items/active/weapons/melee/hammer/sp-onihammer2/sp-onihammer2.activeitem.patch", 296, 130183989 },
  { "/items/active/weapons/bow/sp-sagittarius/sp-sagittarius.activeitem.patch", 290, 1247424541 },
}) do
  repair("Spardan ItemsCN", entry[1], entry[2], entry[3], function(patch, target)
    if not hasTable(target, "Spardan", "altAbility") then return end
    return optionalFields(patch, 3)
  end)
end

-- Vanilla Fenerox has no effectDirectives field. Adding the published directive
-- enables the intended beam tint rather than creating any species content.
repair(
  "TaehlTeleportBeams",
  "/species/fenerox.species.patch",
  108,
  4114255077,
  function(patch)
    return optionalFields(patch, 1)
  end
)

-- RacEx88 uses vanilla's labelRandomise, not Xbawks' kawaRandomize.
repair(
  "xbawks_Zh_CN",
  "/interface/windowconfig/charcreation.config.patch",
  2226,
  3593419016,
  function(patch, target)
    if not hasTable(target, "UI CharaCreate RacEx 88 arcana", "paneLayout.labelRandomise") then return end
    patch[1].path = "/paneLayout/labelRandomise/value"
    return patch
  end
)

-- Voided 0.7.2 adds this action by identity, not by a stable array index. '-'
-- can append an action but cannot address the last action's label.
repair("voidedCN", "/interface/windowconfig/keybindingsmenu.config.patch", nil, nil, function(patch)
  local actions, label = "/keyActions/player", "/keyActions/player/-/label"
  local indices = Patch.replacements(patch, { [actions] = false, [label] = true })
  if not indices then return end
  local op = patch[indices[label]]
  if op.value == "Special 2" and Patch.mergeBy(op, actions, { action = "PlayerTechAction2" }) then return patch end
end)

-- bk3k inventory 1.26 has no inventory heading. Deepwell's final operation only
-- hides that heading off-screen; do not invent a widget or discard its other
-- 47 grid, portrait, equipment, stats and companion style operations.
repair("deepwellhud", "/interface/windowconfig/playerinventory.config.patch", 4910, 2351658595, function(patch)
  local last = #patch
  patch[last] = Patch.whenExists(patch[last], "/paneLayout/labelinventory")
  return patch
end)

-- Garden's object placements move when another biome mod inserts/removes a
-- placement. Tag the actual object sets, never a fixed array index (which can
-- now identify a tree). The biome reader consumes object parameters.
repair(
  "GalacticAlmanach",
  "/biomes/surface/garden.biome.patch",
  1812,
  4245741007,
  function()
    return assets.bytes("/scripts/asterbound/compat/translation_garden.lua")
  end
)

-- Project45 v1.8.7b moved all six spawn/drop pool families out of the gacha
-- asset. Relocate the entire published Disable Loot patch, including dev kit
-- weights, to the real asset. Do not disable it or manufacture missing pools.
repair(
  "project45disableloot",
  "/treasure/project45/project45gacha.treasurepools.patch",
  3810,
  3327710443,
  function(patch)
    return redirect(patch, "/treasure/project45/project45spawns.treasurepools", "aikiro42-project45")
  end
)

-- Mkio 1.71 intentionally omits kitsune inspection overrides, and the lamp
-- omits all racial inspection overrides. Add the published text at these
-- supported object fields; retain titles, descriptions and every other op.
for _, entry in ipairs({
  { "/objects/crafting/mkioworkshopcrafting/mkioworkshopcraftingmini.object.patch", 947, 4212401464 },
  { "/objects/generic/bluoplasmalamp/bluoplasmalampA.object.patch", 1035, 1939111734 },
  { "/objects/crafting/mk_furnituredyestation/mk_furnituredyestation.object.patch", 1095, 3105924534 },
  { "/objects/crafting/mkioworkshopcrafting/mkioworkshopcrafting.object.patch", 938, 1554793985 },
}) do
  repair("mkiotntworkshop_cn", entry[1], entry[2], entry[3], function(patch, target)
    if not provider(target, "mkiotntworkshop") then return end
    for _, operation in ipairs(patch) do
      if operation.path:match("^/%a+Description$") then Patch.optional(operation) end
    end
    return patch
  end)
end

-- TerraLib 1.12 moved the biome registry from the stagehand configuration to
-- terra_biomes.json (terra_biomespread.lua:init reads it directly). Move all
-- three real Terraria biome definitions intact to that registry.
repair("terrariamod", "/stagehands/terra_biomespread.stagehand.patch", 12228, 4096373927, function(patch)
  for _, operation in ipairs(patch) do
    operation.path = operation.path:sub(#"/biomes" + 1)
  end
  return redirect(patch, "/terra_biomes.json", "terralib")
end)

-- The old 107-line dialog survives in epshadowtenantv, already translated by
-- this package's separate, identical legacy patch. The current tenant selects
-- a 77-line subset. Match original English identities, not obsolete numeric
-- positions; the removed lines remain translated in their actual legacy NPC.
repair(
  "EP's Shadow Expansion_SChinese_Patch",
  "/npcs/tenants/epshadowtenant.npctype.patch",
  5284,
  1766244405,
  function(patch, target)
    local name = "EP's Expansion of Shadows"
    if not AsterCompat.known(target, name, 4043, 2038598330, "fnv32") then return end
    local legacyTarget = "/npcs/tenants/epshadowtenantv.npctype"
    local legacy = providerJson(legacyTarget, name, 5198, 745584430)
    if not legacy then return end
    local lines = legacy.scriptConfig.dialog.converse.default.default
    local translations = {}
    for _, operation in ipairs(patch) do
      local index = tonumber(operation.path:match("/(%d+)$"))
      translations[lines[index + 1]] = operation.value
    end
    -- This retained line received an apostrophe in the current subset.
    translations["It's calling..."] = translations["Its calling..."]
    local script = "local translatedByOriginal = sb.parseJson("
      .. string.format("%q", sb.printJson(translations))
      .. ")\n"
      .. assets.bytes("/scripts/asterbound/compat/translation_shadow_tenant.lua")
    return script
  end
)

-- Diverse Weather NPW 1.0 removes projectile slots 1..4 in both monsoons.
-- OptimizedWeather 0.0.1 also supplies whole weather files, so the actual
-- provider need not be Diverse Weather. Recognize only its published bytes.
-- Retain all particle optimizations and the surviving projectile rate, and
-- condition just the four obsolete rate edits on their projectile existing.
for _, entry in ipairs({
  { "/weather/isn_toxic_monsoon.weather.patch", 3043, 2510925974 },
  { "/weather/isn_monsoon.weather.patch", 2962, 3471921223 },
}) do
  local path = entry[1]
  repair("Optimized Weather - Diverse Weather", path, 980, 172114326, function(patch, target)
    if
      not provider(target, "Diverse Weather")
      and not AsterCompat.known(target, "OptimizedWeather", entry[2], entry[3], "fnv32")
    then
      return
    end
    local reduced = false
    for _, source in ipairs(AsterCompat.sources["Diverse Weather NPW"] or {}) do
      if AsterCompat.verified(source, path, 191, 903916092, "fnv32") then
        reduced = true
        break
      end
    end
    if not reduced then return end
    for i = 8, 11 do
      local operation = patch[i]
      patch[i] = Patch.whenExists(operation, operation.path)
    end
    return patch
  end)
end

local function replaceBook(patch, title, description, pages)
  patch[1].value = title
  patch[2].value = description
  local result = { patch[1], patch[2] }
  for index, text in ipairs(pages) do
    result[#result + 1] = { op = "replace", path = "/contentPages/" .. (index - 1), value = text }
  end
  return result
end

-- Shadow 0.9.1.9 rewrote these books (four and three pages respectively).
-- The old translations' fourth/fifth pages no longer describe the live books.
-- Translate the current published English text instead of appending obsolete
-- lore merely to make the old numeric patch succeed. Only the book's own text
-- fields change; item configuration, icons and any extra overlay pages remain.
repair(
  "EP's Shadow Expansion_SChinese_Patch",
  "/codex/epshadow/techofshadows.codex.patch",
  2083,
  2237147851,
  function(patch, target)
    if not AsterCompat.known(target, "EP's Expansion of Shadows", 1515, 4259546434, "fnv32") then
      return
    end
    local pages = {
      "默影拥有着实令人好奇的科技。我的扫描未能识别它们，却能找到与其他种族科技的相似之处！虽然设计和构造大多不同，但仍有一些共同特征。我依然不明白它们如何运作，又以什么作为能源，不过我做了一些笔记。",
      "我先看了他们的飞船。和他们设计的一切一样，飞船的模样令人不安，与其说是机器，不如说更像活物。然而，它们使用人工智能，甚至与熟悉的SAIL有着相似的功能和数据库。其中似乎也包含了一些SAIL代码。不过，引擎看来并不使用厄尔吉斯燃料。",
      "他们的陆地载具也有些像悬浮车。较小、较快的那种在他们的语言里叫作“奔影”（由于他们说话的方式，写下来的读音完全不同，不过我已经另写了一篇关于这件事的笔记）；另一种能升到高空的则叫作“救世主”。两者都使用零重力引擎，并以某种晶体作为燃料。",
      "这些载具虽然令人惊叹，甚至有些吓人，却都没有武器。“救世主”的控制器似乎还有某种反复出现的故障，连默影自己也无法修好。",
    }
    return replaceBook(patch, "默影的科技", "一位旅行者的部分笔记。", pages)
  end
)

repair(
  "EP's Shadow Expansion_SChinese_Patch",
  "/codex/epshadow/silencesermon2alt.codex.patch",
  1883,
  3930369116,
  function(patch, target)
    if not AsterCompat.known(target, "EP's Expansion of Shadows", 1248, 3883253991, "fnv32") then
      return
    end
    local pages = {
      "我发现了他们现身的规律。他们会被情感意义重大的地方吸引。凡是曾发生巨大苦痛的地方，他们就会出现。他们也带来了自己的科技产物：那些奇怪的机器，以及为其供能的晶体。我设法……嗯，收集了一些样本。科璃正在把这些东西送往空间站。",
      "我留在他们的一座前哨附近观察。那是一大片平地上的大型工地，建造方式十分奇特：清晨，他们的飞船进入轨道，向下发射了几根金属柱，径直砸入地下。大地震动了数个小时。震动停止后，更多默影出现在地表，带着类似物质操纵器的工具。",
      "他们挖去了一层土地，接着开始为将来的建筑打地基。他们运来了足够建起一座小镇的货箱和材料，但这里其实是一座矿场，并不是定居点。我需要靠近调查，并尽可能避免与默影接触。",
    }
    return replaceBook(patch, "创始人的日记3", "列夫·托拉普所有。", pages)
  end
)

-- Multi-turrets 2.1 moved quest descriptions into scriptConfig and converted
-- conditionConfig to an array. Preserve all seven published Chinese strings.
repair(
  "New Weapon Type-Siplified_Chinese",
  "/quests/turretguns/celestialanchor/tg_celestialanchor.questtemplate.patch",
  807,
  3511406613,
  function(patch, target)
    if not hasTable(target, "Turret_Guns", "scriptConfig.conditionConfig[0]") then return end
    for i = 4, 6 do
      patch[i].path = "/scriptConfig" .. patch[i].path
    end
    patch[7].path = "/scriptConfig/conditionConfig/0/description"
    return patch
  end
)

-- Project Redemption 12.5's first marine loadout has no backpack. Wardrobe's
-- published add addresses its name as if the container already existed.
-- Initialize only that supported equipment container when missing, retaining
-- existing backpack parameters/alternatives and every other Wardrobe group.
repair("IWUniWardrobe", "/npcs/marine.npctype.patch", 8759, 2259821656, function(patch, target)
  if not hasTable(target, "Project Redemption", "items.override[0][1][0]") then return end
  local operation = patch[3][1]
  local back = "/items/override/0/1/0/back"
  patch[3] = {
    Patch.whenMissing({ op = "add", path = back, value = { { name = operation.value } } }, back),
    Patch.whenMissing({ op = "add", path = back .. "/-", value = { name = operation.value } }, back .. "/0"),
    operation,
  }
  return patch
end)

-- Wardrobe 0.2.2 fixed the marine but the rebel chest group starts with
-- a valueless add. Test the existing choices like the head and legs groups
-- before appending the published ambusher chest, rather than replacing them.
repair(
  "IWUniWardrobe",
  "/npcs/threats/r-outlawrebel.npctype.patch",
  2324,
  "afe11e344b1fc01d",
  function(patch, target)
    if not AsterCompat.known(target, "Project Redemption", 2521, "f08982e7fa137ed9") then return end
    patch[3][1].op = "test"
    return patch
  end
)

-- Halloween swaps vanilla's part names: lights -> chassis (fullbright), and
-- chassis -> chassislit (ordinary body). Put Project45's existing images on
-- their corresponding real parts, preserving both mods' complete animation.
repair(
  "aikiro42-project45",
  "/objects/crafting/upgradeablecraftingobjects/craftinganvil/craftinganvil.animation.patch",
  2092,
  712403486,
  function(patch, target)
    if not AsterCompat.known(target, "Halloween", 5584, 3382471348, "fnv32") then return end
    patch[2].path = "/animatedParts/parts/chassislit/partStates/stage/project45replicator"
    patch[3].path = "/animatedParts/parts/chassis/partStates/stage/project45replicator"
    local lightsOff = patch[8].value.properties.lightsOff
    lightsOff[#lightsOff + 1] = "halloweenglow"
    patch[#patch + 1] = {
      op = "add",
      path = "/animatedParts/stateTypes/stage/states/halloween/properties/lightsOff/-",
      value = "project45replicatorglow",
    }
    return patch
  end
)

-- Stardust Core Lite / Quickbar Mini repurposes mmupgradegui.config as the
-- quickbar and moves the real upgrade pane to mmupgradegui.original.config.
-- quickbar/icons.json:starbound:mattermanipulator opens that real pane.
-- Move all 21 SChinese operations intact; never add fake title widgets to the
-- quickbar or throw away the upgrade descriptions to suppress the exception.
repair(
  "SChinese",
  "/interface/scripted/mmupgrade/mmupgradegui.config.patch",
  2130,
  1423650660,
  function(patch)
    return redirect(
      patch,
      "/interface/scripted/mmupgrade/mmupgradegui.original.config",
      "QuickbarMini",
      13269,
      2784593246
    )
  end
)

-- Black Armory 4.2.5 replaced the old eight-line default conversation with
-- racial conversations. Its human/black_felin lists retain the greeting,
-- combat, cat-employer and gun lines; preserve their published translations.
-- The outing now refers to a base/FOB, and the Felin employer line now says
-- "like me": translate those revised source lines faithfully. The removed
-- generic pay/AI/ultraviolet chatter is not restored as a fabricated fallback.
local function blackArmoryDialog(patch, target)
  if not AsterCompat.known(target, "The Black Armory", 5606, 2839322470, "fnv32") then return end
  local human = {
    patch[1].value,
    "偶尔能离开前线基地走走也挺好的。",
    patch[3].value,
    patch[7].value,
    patch[8].value,
  }
  local felin = {
    patch[1].value,
    "偶尔能离开基地走走也挺好的。",
    patch[3].value,
    "我的老板和我一样也是猫人，这感觉挺不错的。",
    patch[8].value,
  }
  local result = {}
  for _, entry in ipairs({ { "human", human }, { "black_felin", felin } }) do
    for index, text in ipairs(entry[2]) do
      result[#result + 1] = {
        op = "replace",
        path = "/scriptConfig/dialog/converse/" .. entry[1] .. "/default/" .. (index - 1),
        value = text,
      }
    end
  end
  return result
end

local infantryPatch = "/npcs/tenants/black_lightinfantry.npctype.patch"
repair("The_Black_Armory_SChinese", infantryPatch, 1411, "2d61df54731c4e42", blackArmoryDialog, legacyPatch(1411, 2911619682))

if installed > 0 then
  sb.logInfo("[Asterbound Compatibility] Repaired %s source-owned translation/UI patches", installed)
end
