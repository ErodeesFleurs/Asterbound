-- ui_fonts.patch.lua handles zero-size rows in the merged layout. These
-- overlays must instead hide at their original slot: a preceding fontSize
-- must survive, and later patches can test or replace the new visible field.
local replace <const> = AsterCompat.replaceExact
local installed, replacements = 0, 0

local function translation(bytes, name, newline)
  local text = replace(bytes, '"value": 0', '"value": false', 1)
  if not text then return end
  if name == "editbookmark" then
    return replace(
      text,
      '"path": "/paneLayout/lblTitle/fontSize",' .. newline .. '    "op": "replace"',
      '"path": "/paneLayout/lblTitle/visible",' .. newline .. '    "op": "add"',
      1
    )
  end
  text = replace(text, "priceLabel/fontSize", "priceLabel/visible", 1)
  if text and name == "skathcodex" then
    -- The original is not parseable: restore the missing operation separator.
    return replace(
      text,
      '"op": "add"' .. newline .. "  }" .. newline .. "  {",
      '"op": "add"' .. newline .. "  }," .. newline .. "  {",
      1
    )
  end
  return text
end

local function compact(bytes)
  -- Move both the inverse test and its guarded add. This preserves an
  -- explicitly chosen visibility even when the row already has a font size.
  local text = replace(bytes, '/itemName/fontSize"', '/itemName/visible"', 2)
  text = text and replace(text, '/priceLabel/fontSize"', '/priceLabel/visible"', 2)
  text = text and replace(text, '"value" : 0', '"value" : false', 2)
  if text and not text:find("fontSize", 1, true) then return text end
end

-- Groups pin normalized size, FNV64 and each target. Relative names live in
-- windowconfig. Share the replacement asset only for byte-identical inputs
-- (including line endings); registrations still belong to individual slots.
local function repairSlot(source, rewrite, group, name, cache)
  local prefix = name:sub(1, 1) == "/" and "" or "/interface/windowconfig/"
  local target = prefix .. name .. ".config"
  if not assets.exists(target) then return end
  local path = target .. ".patch"
  local normalized, raw = AsterCompat.verified(source, path, group[1], group[2])
  if not normalized then return end

  local replacement = cache and cache[raw]
  if not replacement then
    local repaired = rewrite(raw, name, normalized == raw and "\n" or "\r\n")
    if not repaired then
      sb.logWarn("[Asterbound Compatibility] Legacy UI repair site changed; left intact: %s", path)
      return
    end
    replacements = replacements + 1
    replacement = "/scripts/asterbound/compat/legacy_ui/repair-" .. replacements .. ".patch"
    assets.add(replacement, repaired)
    if cache then cache[raw] = replacement end
  end
  if assets.patchReplace(target, path, source, replacement) then installed = installed + 1 end
end

local function apply(source, rewrite, groups)
  for _, group in ipairs(groups) do
    local cache = #group > 3 and {}
    for i = 3, #group do
      repairSlot(source, rewrite, group, group[i], cache)
    end
  end
end

for _, source in ipairs(AsterCompat.sources.RUS_Starbound_MrHimera or {}) do
  if AsterCompat.metadata[source].version == "1.3.7.4.5" then
    apply(source, translation, {
      { 2737, "e9b9e5d922791558", "/interface/objectcrafting/fossilstation" },
      { 1938, "5f8348ca764dae50", "crafting" },
      { 2775, "06195e657db1723e", "crafting3dprinter" },
      { 1895, "1758847033092745", "craftinganvil" },
      { 2683, "deae8cb9427b2070", "craftingcampfire" },
      { 1956, "69e9419cad7e67b2", "craftingfarming" },
      { 2753, "74053b5895be1d68", "craftingfood" },
      { 2667, "a6abfb3603f9e9e6", "craftingfurnace" },
      { 2712, "862141705ce88eca", "craftingfurniture" },
      { 2151, "fcc11b360f5cd796", "craftingfurniturestore" },
      { 1938, "a481f4823c050c9c", "craftingmech" },
      { 2692, "70b5f212aa17a556", "craftingmedical" },
      { 1640, "21beac63a97a1cde", "craftingmerchant" },
      { 2531, "eaa76aa1600d82fa", "craftingnocategories" },
      { 2643, "21ab9f237126c013", "craftingterraforge" },
      { 2655, "47538ec3e0ae246d", "craftingwheel" },
      { 1041, "b7f012f598403b74", "editbookmark" },
      { 2739, "591f6ef6dc849a48", "inventorstable" },
      { 2793, "094a2809e7d56190", "pixelcompressor" },
      { 2797, "ac2cba640c0805fe", "wiringstation" },
    })
  end
end

for _, source in ipairs(AsterCompat.sources.RUS_FU or {}) do
  if AsterCompat.metadata[source].version == "1.4.5" then
    apply(source, translation, {
      { 4549, "e9b54d0906b13611", "/interface/objectcrafting/colonystation" },
      {
        1549,
        "a584b93983a2611e",
        "armory",
        "chemlab",
        "clothingfabricator",
        "designlab",
        "genesequencer",
        "nanofabricator",
        "powerstation",
        "prototyper",
        "radien",
      },
      { 1771, "8796c3cd8b8252d0", "beerefuge" },
      { 2629, "2b2f770e7632a512", "beestation" },
      { 2745, "60aef64c2135a639", "boozekit" },
      { 2585, "621baf851334237d", "coffee" },
      { 2241, "8dd00f81f577dc15", "craftingcrewshop" },
      { 4234, "99081d0749f27035", "craftingeasel" },
      { 4350, "79c8352ae06d3b1c", "craftingesoteric" },
      { 4240, "6a17bbe17eae9e1e", "craftingold" },
      { 5059, "02cda972e17406ea", "craftingslimecentrifuge" },
      { 2749, "35d5206c5185eda5", "crystalloom" },
      { 2583, "4bc1408e3e79f697", "distill" },
      { 2539, "eb5fdf22c58e7bc5", "ferment" },
      { 4729, "bbc229f79c406b32", "fissionfurnace" },
      { 2550, "225937504fbd07c7", "fruitpressnew" },
      { 2314, "4f5c3cf631da82c8", "fu_anvil" },
      { 2628, "5d1780dedfe9a92b", "fu_shipcraftingtable" },
      { 1791, "5b1fc6299e86044b", "fuburgerfool" },
      { 1806, "9d9e981a5d1b3ccc", "fucorpsewagon" },
      { 1873, "8bb7b62f225ab652", "fuempty" },
      { 1788, "6176e9e77cb983b2", "fufoodshopfloran" },
      { 1774, "c432aa97841d9248", "fufoodstore" },
      { 1766, "c65b6d8a7e7cb68f", "fugemshop" },
      { 2610, "db565718988c2104", "fupeglacicraftingsnowpeoplegenerator" },
      { 1793, "05eac0ff96d7767a", "fupetshop" },
      { 5597, "588a7c1e4cca153b", "furniturestation" },
      { 1737, "f2070a2490ca3bde", "fushadowstore" },
      { 1778, "d00dfba2ae024846", "fustarbucks" },
      { 1820, "865ea12b255bbca4", "gemstation" },
      { 4643, "4492efa08f47d050", "hypercompressor" },
      { 1793, "a13012c3c9fce753", "kirhosshop" },
      { 4724, "1b1d64e63db55fc1", "lavalampstation" },
      { 2562, "1677ffeccc86b421", "mash" },
      { 4930, "a81dbba047ad4f9a", "medievalworkstation" },
      { 5008, "e46bf79c457742f2", "platingfood" },
      { 9336, "32c61beff331135d", "ppshop" },
      { 1534, "d78595e477c05592", "psionicbench" },
      { 1764, "2163076072916698", "radienshop" },
      { 1869, "db67fc9e331b55ee", "radienshopdrug" },
      { 4443, "a526137875cd4c13", "skathcodex" },
      { 5358, "2ba0120572a42822", "skathforgecrafting" },
      { 5384, "29c10aa66df60c24", "skathworktablecrafting" },
      { 2590, "99309e62cc74d7f2", "tomedais" },
    })
  end
end

for _, source in ipairs(AsterCompat.sources.RUS_RPG_Growth or {}) do
  if AsterCompat.metadata[source].version == "1.5.6" then
    apply(source, translation, {
      { 2311, "38d8ac9894816008", "/objects/mastery/shop/ivrpgmasteryshop" },
      { 2774, "e0875ff89f12cde3", "/professions/alchemist/ivrpgalchemiststation" },
      { 2774, "9f649416803b6bcb", "/professions/engineer/ivrpgengineerstation" },
      { 2766, "4e0f8d9f5985053b", "/professions/jeweler/ivrpgjewelerstation" },
      { 2758, "cdf5e097b3439c13", "/professions/medic/ivrpgmedicstation" },
      { 2766, "0cce41193c4fa89b", "/professions/miner/ivrpgminerstation" },
      { 2790, "48446107d66f1f67", "/professions/tamer/ivrpgtamerstation" },
    })
  end
end

for _, source in ipairs(AsterCompat.sources.XRC_COMPACTCRAFTING or {}) do
  if AsterCompat.metadata[source].version == "5" then
    apply(source, compact, {
      {
        3136,
        "bd815c4e2c3d74c9",
        "/interface/objectcrafting/fossilstation",
        "alliancecrafting",
        "alliancefurnacecrafting",
        "allianceinventorcrafting",
        "arcana_crafting_cosmicAltar_1",
        "arcana_crafting_vendor_6",
        "armory",
        "avikanbonecrafting",
        "avikanfurnacecrafting",
        "avikaninventorcrafting",
        "avikanleathercrafting",
        "avikanmetalcrafting",
        "beerefuge",
        "beestation",
        "boozekit",
        "chemlab",
        "clothingfabricator",
        "cn_cheatersrecipebook",
        "cn_craftingkitchen",
        "cn_seedtableMFM",
        "coffee",
        "cornstuff/craftinganvilcorn",
        "crafting",
        "crafting3dprinter",
        "craftinganvil",
        "craftingcampfire",
        "craftingcrewshop",
        "craftingeasel",
        "craftingesoteric",
        "craftingfarming",
        "craftingfood",
        "craftingfurnace",
        "craftingfurniture",
        "craftingfurniturestore",
        "craftingmech",
        "craftingmedical",
        "craftingmerchant",
        "craftingnocategories",
        "craftingold",
        "craftingscslab",
        "craftingslimecentrifuge",
        "craftingterraforge",
        "craftingwheel",
        "crystalloom",
        "designlab",
        "distill",
        "drodenframecrafting",
        "elemental_crafting_1",
        "extractionlab",
        "ferment",
        "fissionfurnace",
        "fruitpress",
        "fruitpressnew",
        "fu_anvil",
        "fu_shipcraftingtable",
        "fuburgerfool",
        "fucorpsewagon",
        "fuempty",
        "fufoodshopfloran",
        "fufoodstore",
        "fugemshop",
        "fupetshop",
        "furniturestation",
        "fushadowstore",
        "fustarbucks",
        "gemstation",
        "genesequencer",
        "hypercompressor",
        "inventorstable",
        "jumpgateuplinkstationcrafting",
        "kirhosshop",
        "kitchen",
        "lavalampstation",
        "mash",
        "medievalworkstation",
        "nanofabricator",
        "pixelcompressor",
        "platingfood",
        "powerpress",
        "powerstation",
        "ppshop",
        "prototyper",
        "psionicbench",
        "radien",
        "radienshop",
        "radienshopdrug",
        "samplingarray2",
        "sb_advancedanvil",
        "sb_anvil",
        "sb_crafting",
        "sb_craftingfood",
        "sb_craftingfood2",
        "sb_craftingfurnace",
        "sb_craftingnocategories",
        "sb_craftingtechconsole",
        "sb_metalworkstation",
        "sb_portable3dprinter",
        "sb_scifianvil",
        "sb_skyrailcrafting",
        "skathcodex",
        "skathforgecrafting",
        "skathworktablecrafting",
        "theacraftingstation",
        "tomedais",
        "trinkcrafting",
        "wiringstation",
        "xenostation",
      },
      {
        3136,
        "9a100fb4597b2a87",
        "arcana_crafting_anvil_1",
        "arcana_crafting_anvil_2",
        "arcana_crafting_anvil_3",
        "arcana_crafting_essenceExtractor_1",
        "arcana_crafting_essenceExtractor_2",
        "arcana_crafting_essenceExtractor_3",
        "arcana_crafting_furnace_2",
        "arcana_crafting_furnace_3",
        "arcana_crafting_main_1",
        "arcana_crafting_main_2",
        "arcana_crafting_main_3",
        "arcana_crafting_vendor_5",
        "arcana_crafting_workbench_2",
        "arcana_crafting_workbench_3",
        "arcana_luye_crafting_1",
      },
      { 3138, "4cf208dcddbb56c9", "craftingscsequipment", "craftingscsprefab" },
    })
  end
end

if installed > 0 then
  sb.logInfo("[Asterbound Compatibility] Repaired %s legacy UI slots with %s patches", installed, replacements)
end
