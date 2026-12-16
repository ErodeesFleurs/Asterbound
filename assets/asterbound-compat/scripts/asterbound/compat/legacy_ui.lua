-- Russian translation patches hide price labels with "fontSize": 0, and
-- RPG_Growth used fractional label sizes. Asterbound requires positive integer
-- label font sizes. Repair only the exact published providers after verifying
-- their complete source bytes; leave unknown or later content untouched.

local sources = {}
for _, source in ipairs(assets.sourcePaths()) do
  local metadata = assets.sourceMetadata(source)
  if metadata then sources[#sources + 1] = {source = source, metadata = metadata} end
end

local function fingerprint(bytes)
  local hash = 0xcbf29ce484222325
  for i = 1, #bytes do
    hash = (hash ~ bytes:byte(i)) * 0x100000001b3
  end
  return string.format("%016x", hash)
end

local function replaceOnce(bytes, before, after)
  local first = bytes:find(before, 1, true)
  if not first then return end
  if bytes:find(before, first + #before, true) then return end
  return bytes:sub(1, first - 1) .. after .. bytes:sub(first + #before)
end

local function verified(source, path, size, expected)
  local ok, bytes = pcall(assets.sourceBytes, source, path)
  if not ok then return end
  local crlf = bytes:find("\r\n", 1, true) ~= nil
  local normalized = bytes:gsub("\r\n", "\n")
  if #normalized ~= size or fingerprint(normalized) ~= expected then
    sb.logWarn("[Asterbound Compatibility] Legacy UI source changed; left intact: %s", path)
    return
  end
  return normalized, crlf
end

local installed = 0
local replacementIndex = 0

local function publishPatch(source, path, target, bytes, crlf)
  if crlf then bytes = bytes:gsub("\n", "\r\n") end
  if not assets.exists(target) then return end
  replacementIndex = replacementIndex + 1
  local replacement =
      "/scripts/asterbound/compat/legacy_ui/repair-" .. replacementIndex .. ".patch"
  assets.add(replacement, bytes)
  if assets.patchReplace(target, path, source, replacement) then
    installed = installed + 1
  end
end

local function repairPricePatches(name, version, files)
  for _, entry in ipairs(sources) do
    local metadata = entry.metadata
    if metadata.name == name and metadata.version == version then
      local source = entry.source
      for _, row in ipairs(files) do
        local path = row[1]
        local bytes, crlf = verified(source, path, row[2], row[3])
        if bytes then
          local repaired = replaceOnce(bytes, '"value": 0', '"value": false')
          repaired = repaired and replaceOnce(repaired, "priceLabel/fontSize",
                                             "priceLabel/visible")
          if path == "/interface/windowconfig/skathcodex.config.patch" then
            -- The shipped operation also lacks the separator before the next
            -- object; restore it so the repaired patch can be parsed.
            repaired = repaired and replaceOnce(repaired, '"op": "add"\n  }\n  {',
                                               '"op": "add"\n  },\n  {')
          end
          if repaired then
            publishPatch(source, path, path:sub(1, -7), repaired, crlf)
          else
            sb.logWarn(
                "[Asterbound Compatibility] Legacy UI repair site changed; left intact: %s",
                path)
          end
        end
      end
    end
  end
end

local ruStarboundPrice = {
  {"/interface/objectcrafting/fossilstation.config.patch", 2737, "e9b9e5d922791558"},
  {"/interface/windowconfig/crafting.config.patch", 1938, "5f8348ca764dae50"},
  {"/interface/windowconfig/crafting3dprinter.config.patch", 2775, "06195e657db1723e"},
  {"/interface/windowconfig/craftinganvil.config.patch", 1895, "1758847033092745"},
  {"/interface/windowconfig/craftingcampfire.config.patch", 2683, "deae8cb9427b2070"},
  {"/interface/windowconfig/craftingfarming.config.patch", 1956, "69e9419cad7e67b2"},
  {"/interface/windowconfig/craftingfood.config.patch", 2753, "74053b5895be1d68"},
  {"/interface/windowconfig/craftingfurnace.config.patch", 2667, "a6abfb3603f9e9e6"},
  {"/interface/windowconfig/craftingfurniture.config.patch", 2712, "862141705ce88eca"},
  {"/interface/windowconfig/craftingfurniturestore.config.patch", 2151, "fcc11b360f5cd796"},
  {"/interface/windowconfig/craftingmech.config.patch", 1938, "a481f4823c050c9c"},
  {"/interface/windowconfig/craftingmedical.config.patch", 2692, "70b5f212aa17a556"},
  {"/interface/windowconfig/craftingmerchant.config.patch", 1640, "21beac63a97a1cde"},
  {"/interface/windowconfig/craftingnocategories.config.patch", 2531, "eaa76aa1600d82fa"},
  {"/interface/windowconfig/craftingterraforge.config.patch", 2643, "21ab9f237126c013"},
  {"/interface/windowconfig/craftingwheel.config.patch", 2655, "47538ec3e0ae246d"},
  {"/interface/windowconfig/inventorstable.config.patch", 2739, "591f6ef6dc849a48"},
  {"/interface/windowconfig/pixelcompressor.config.patch", 2793, "094a2809e7d56190"},
  {"/interface/windowconfig/wiringstation.config.patch", 2797, "ac2cba640c0805fe"}
}
repairPricePatches("RUS_Starbound_MrHimera", "1.3.7.4.5", ruStarboundPrice)

local ruFuPrice = {
  {"/interface/objectcrafting/colonystation.config.patch", 4549, "e9b54d0906b13611"},
  {"/interface/windowconfig/armory.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/beerefuge.config.patch", 1771, "8796c3cd8b8252d0"},
  {"/interface/windowconfig/beestation.config.patch", 2629, "2b2f770e7632a512"},
  {"/interface/windowconfig/boozekit.config.patch", 2745, "60aef64c2135a639"},
  {"/interface/windowconfig/chemlab.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/clothingfabricator.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/coffee.config.patch", 2585, "621baf851334237d"},
  {"/interface/windowconfig/craftingcrewshop.config.patch", 2241, "8dd00f81f577dc15"},
  {"/interface/windowconfig/craftingeasel.config.patch", 4234, "99081d0749f27035"},
  {"/interface/windowconfig/craftingesoteric.config.patch", 4350, "79c8352ae06d3b1c"},
  {"/interface/windowconfig/craftingold.config.patch", 4240, "6a17bbe17eae9e1e"},
  {"/interface/windowconfig/craftingslimecentrifuge.config.patch", 5059,
   "02cda972e17406ea"},
  {"/interface/windowconfig/crystalloom.config.patch", 2749, "35d5206c5185eda5"},
  {"/interface/windowconfig/designlab.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/distill.config.patch", 2583, "4bc1408e3e79f697"},
  {"/interface/windowconfig/ferment.config.patch", 2539, "eb5fdf22c58e7bc5"},
  {"/interface/windowconfig/fissionfurnace.config.patch", 4729, "bbc229f79c406b32"},
  {"/interface/windowconfig/fruitpressnew.config.patch", 2550, "225937504fbd07c7"},
  {"/interface/windowconfig/fu_anvil.config.patch", 2314, "4f5c3cf631da82c8"},
  {"/interface/windowconfig/fu_shipcraftingtable.config.patch", 2628, "5d1780dedfe9a92b"},
  {"/interface/windowconfig/fuburgerfool.config.patch", 1791, "5b1fc6299e86044b"},
  {"/interface/windowconfig/fucorpsewagon.config.patch", 1806, "9d9e981a5d1b3ccc"},
  {"/interface/windowconfig/fuempty.config.patch", 1873, "8bb7b62f225ab652"},
  {"/interface/windowconfig/fufoodshopfloran.config.patch", 1788, "6176e9e77cb983b2"},
  {"/interface/windowconfig/fufoodstore.config.patch", 1774, "c432aa97841d9248"},
  {"/interface/windowconfig/fugemshop.config.patch", 1766, "c65b6d8a7e7cb68f"},
  {"/interface/windowconfig/fupeglacicraftingsnowpeoplegenerator.config.patch", 2610,
   "db565718988c2104"},
  {"/interface/windowconfig/fupetshop.config.patch", 1793, "05eac0ff96d7767a"},
  {"/interface/windowconfig/furniturestation.config.patch", 5597, "588a7c1e4cca153b"},
  {"/interface/windowconfig/fushadowstore.config.patch", 1737, "f2070a2490ca3bde"},
  {"/interface/windowconfig/fustarbucks.config.patch", 1778, "d00dfba2ae024846"},
  {"/interface/windowconfig/gemstation.config.patch", 1820, "865ea12b255bbca4"},
  {"/interface/windowconfig/genesequencer.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/hypercompressor.config.patch", 4643, "4492efa08f47d050"},
  {"/interface/windowconfig/kirhosshop.config.patch", 1793, "a13012c3c9fce753"},
  {"/interface/windowconfig/lavalampstation.config.patch", 4724, "1b1d64e63db55fc1"},
  {"/interface/windowconfig/mash.config.patch", 2562, "1677ffeccc86b421"},
  {"/interface/windowconfig/medievalworkstation.config.patch", 4930, "a81dbba047ad4f9a"},
  {"/interface/windowconfig/nanofabricator.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/platingfood.config.patch", 5008, "e46bf79c457742f2"},
  {"/interface/windowconfig/powerstation.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/ppshop.config.patch", 9336, "32c61beff331135d"},
  {"/interface/windowconfig/prototyper.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/psionicbench.config.patch", 1534, "d78595e477c05592"},
  {"/interface/windowconfig/radien.config.patch", 1549, "a584b93983a2611e"},
  {"/interface/windowconfig/radienshop.config.patch", 1764, "2163076072916698"},
  {"/interface/windowconfig/radienshopdrug.config.patch", 1869, "db67fc9e331b55ee"},
  {"/interface/windowconfig/skathcodex.config.patch", 4443, "a526137875cd4c13"},
  {"/interface/windowconfig/skathforgecrafting.config.patch", 5358, "2ba0120572a42822"},
  {"/interface/windowconfig/skathworktablecrafting.config.patch", 5384, "29c10aa66df60c24"},
  {"/interface/windowconfig/tomedais.config.patch", 2590, "99309e62cc74d7f2"}
}
repairPricePatches("RUS_FU", "1.4.5", ruFuPrice)

local ruRpgPrice = {
  {"/objects/mastery/shop/ivrpgmasteryshop.config.patch", 2311, "38d8ac9894816008"},
  {"/professions/alchemist/ivrpgalchemiststation.config.patch", 2774, "e0875ff89f12cde3"},
  {"/professions/engineer/ivrpgengineerstation.config.patch", 2774, "9f649416803b6bcb"},
  {"/professions/jeweler/ivrpgjewelerstation.config.patch", 2766, "4e0f8d9f5985053b"},
  {"/professions/medic/ivrpgmedicstation.config.patch", 2758, "cdf5e097b3439c13"},
  {"/professions/miner/ivrpgminerstation.config.patch", 2766, "0cce41193c4fa89b"},
  {"/professions/tamer/ivrpgtamerstation.config.patch", 2790, "48446107d66f1f67"}
}
repairPricePatches("RUS_RPG_Growth", "1.5.6", ruRpgPrice)

for _, entry in ipairs(sources) do
  local metadata = entry.metadata
  if metadata.name == "RUS_Starbound_MrHimera" and metadata.version == "1.3.7.4.5" then
    local path = "/interface/windowconfig/editbookmark.config.patch"
    local bytes, crlf = verified(entry.source, path, 1041, "b7f012f598403b74")
    if bytes then
      local repaired = replaceOnce(bytes, '"value": 0', '"value": false')
      repaired = repaired and replaceOnce(repaired,
        '"path": "/paneLayout/lblTitle/fontSize",\n    "op": "replace"',
        '"path": "/paneLayout/lblTitle/visible",\n    "op": "add"')
      if repaired then
        publishPatch(entry.source, path, path:sub(1, -7), repaired, crlf)
      else
        sb.logWarn(
            "[Asterbound Compatibility] Legacy UI repair site changed; left intact: %s",
            path)
      end
    end
  end
end

local function repairConfig(path, name, version, size, expected, before, after)
  local source = assets.origin(path)
  local metadata = source and assets.sourceMetadata(source)
  if not metadata or metadata.name ~= name or metadata.version ~= version then return end
  local bytes, crlf = verified(source, path, size, expected)
  if not bytes then return end
  local repaired = replaceOnce(bytes, before, after)
  if not repaired then
    sb.logWarn(
        "[Asterbound Compatibility] Legacy UI repair site changed; left intact: %s", path)
    return
  end
  if crlf then repaired = repaired:gsub("\n", "\r\n") end
  assets.add(path, repaired)
  installed = installed + 1
end

local rpgGrowth = "RPG_Growth"
local rpgVersion = "2.01HF"
repairConfig("/interface/RPGskillbook/RPGskillbook.config", rpgGrowth, rpgVersion,
             116919, "8ad22b588f1e516b", '"fontSize" : 6.9', '"fontSize" : 6')
repairConfig("/interface/itemdescriptions/ivrpg_weapon.itemdescription", rpgGrowth, rpgVersion,
             1345, "f90aa4fec1c5ad10", '"fontSize" : 4.5', '"fontSize" : 4')
repairConfig("/interface/itemdescriptions/ivrpgjewelry.itemdescription", rpgGrowth, rpgVersion,
             1206, "720d252c48432935", '"fontSize" : 6.5', '"fontSize" : 6')
repairConfig("/interface/itemdescriptions/ivrpgweapon.itemdescription", rpgGrowth, rpgVersion,
             1206, "720d252c48432935", '"fontSize" : 6.5', '"fontSize" : 6')

if installed > 0 then
  sb.logInfo("[Asterbound Compatibility] Repaired %s legacy UI sources", installed)
end
