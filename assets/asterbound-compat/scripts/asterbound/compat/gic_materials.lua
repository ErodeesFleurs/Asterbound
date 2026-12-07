-- Galaxy in Conflict 2754886445 v4.3.2a declares the material bridge, but
-- the item definitions come from optional GiC: Otherworlds 3731148374.
local source
local unknownOtherworlds
for _, path in ipairs(assets.sourcePaths()) do
  local metadata = assets.sourceMetadata(path)
  if metadata then
    if metadata.name == "Galaxy_in_Conflict" and metadata.version == "v4.3.2a"
        and metadata.steamContentId == "2754886445" then
      source = path
    elseif metadata.name == "GiC_Otherworlds" and metadata.version ~= "1.0.2" then
      -- A different release may have moved definitions. Do not infer absence.
      unknownOtherworlds = true
    end
  end
end
if not source or unknownOtherworlds then return end

-- Complete normalized byte count and FNV-1a/64 for each authored .recipe.
-- Material rows list the core GIC material, then the reverse and forward hashes.
local materials = {
  {"arcanedust",        "gensidiumshard", 302, 0x17dd60cca0e44bb0, 0x347cababcc31d907},
  {"bullet_casing",     "scrapmetal",     301, 0xe7ba4220c4ecce07, 0x5f465d286f9d4958},
  {"gemstone",         "dullgemstone",   298, 0x1096e6e2cb20db08, 0xc08fb16c36f22e13},
  {"glass_vial",       "sandmaterials",  301, 0x7412b1d96a19399f, 0xd630a4dd9024bdf2},
  {"herb",             "moonlightherb",  295, 0x8583214f78315320, 0x6b14ce46abb3e85b},
  {"ink",              "pileofmeds",     291, 0x0c919be3798727d7, 0x2944a8e4e30fd47c},
  {"lead",             "smithymetals",   294, 0x9fc6a2635fa22ad1, 0xb04687c192cc3ce4},
  {"lumber",           "woodmaterials",  297, 0x6c08105a21b4c8fb, 0x7f2b3adf307e66b6},
  {"mushroom",         "pileofmeds",     296, 0x85490bcf94deb65d, 0x1fe9cb21d7ea24a8},
  {"smokeless_powder", "gunpowder",      303, 0x19e2a3cb136a9f3a, 0xe2e4289eab132d61},
  {"spellbook",        "spellbookpage",  300, 0xf6d7444d351577b4, 0xed01f776dc8a67dd},
  {"steel",            "smithymetals",   295, 0xff4674be9e93f63a, 0xa9418dbc9a994ef1},
}
local stations = {
  {"gico_alchemytable", 446, 0xaacb3ceb4e4c1124, "gico_gemstone", "gico_herb"},
  {"gico_ammobench",    440, 0x884191496087798d, "gico_steel", "gico_lead"},
  {"gico_magilocktable", 375, 0xc613eaec8ce765ca, "gico_gemstone"},
}

local pending, checked, uncertain = {}, {}, {}
local function checkDefinition(path, id, isObject)
  if checked[path] then return end
  checked[path] = true
  local ok, config = pcall(assets.json, path)
  if not ok or type(config) ~= "table" then
    uncertain[id] = true
  elseif (isObject and config.objectName == id and config.hasObjectItem ~= false)
      or (not isObject and config.itemName == id) then
    pending[id] = nil
  end
end

local function checkOtherworldsPath(dir, id, extension)
  pending[id] = true
  local path = dir .. id .. "/" .. id .. extension
  if assets.exists(path) then checkDefinition(path, id, extension == ".object") end
end

for _, row in ipairs(materials) do
  checkOtherworldsPath("/items/COMMODITIES/CRAFTING/", "gico_" .. row[1], ".item")
end
for _, row in ipairs(stations) do
  checkOtherworldsPath("/objects/CRAFTING/", row[1], ".object")
end
if not next(pending) then return end

-- Also accept definitions supplied at different paths under the same ID's
-- filename. Read only those candidates, not every JSON asset in the item DB.
for _, extension in ipairs({"item", "object", "liqitem", "matitem", "miningtool", "flashlight", "wiretool",
    "beamaxe", "tillingtool", "painttool", "harvestingtool", "head", "chest", "legs", "back", "currency",
    "consumable", "blueprint", "inspectiontool", "instrument", "thrownitem", "unlock", "activeitem", "augment"}) do
  for _, path in ipairs(assets.byExtension(extension)) do
    local id = path:match("/(gico_[%w_]+)%.[^/.]+$")
    if pending[id] then checkDefinition(path, id, extension == "object") end
  end
  if not next(pending) then return end
end

local function missing(id)
  return id and pending[id] and not uncertain[id]
end

local function known(path, size, expected)
  if assets.origin(path) ~= source then return end
  local bytes = assets.sourceBytes(source, path):gsub("\r\n", "\n")
  if #bytes ~= size then return end
  local fingerprint = 0xcbf29ce484222325
  for i = 1, #bytes do
    fingerprint = (fingerprint ~ bytes:byte(i)) * 0x100000001b3
  end
  if fingerprint == expected then return bytes end
end

local disabled = 0
local function disableRecipe(path, size, hash)
  local bytes = known(path, size, hash)
  if not bytes then return end
  local ok, effective = pcall(assets.json, path)
  -- A later provider may have fixed the recipe with a JSON patch instead of
  -- overriding the whole file. Don't erase any semantically modified recipe.
  if ok and sb.jsonEqual(effective, sb.parseJson(bytes)) and assets.erase(path) then
    disabled = disabled + 1
  end
end

local conversion = "/recipes/WORKSTATION/MOD_MATERIAL_CONVERSION/"
for _, row in ipairs(materials) do
  local material, base, size, reverseHash, forwardHash = table.unpack(row)
  if missing("gico_" .. material) then
    disableRecipe(conversion .. "TO_BASE/gic_" .. base .. "_" .. material .. "_modconvert.recipe", size, reverseHash)
    disableRecipe(conversion .. "TO_OTHERWORLD/gico_" .. material .. "_modconvert.recipe", size, forwardHash)
  end
end
for _, row in ipairs(stations) do
  local id, size, hash, input1, input2 = table.unpack(row)
  if missing(id) or missing(input1) or missing(input2) then
    disableRecipe("/recipes/WORKSTATION/CENTRAL_PLANNING/PRODUCTION/" .. id .. ".recipe", size, hash)
  end
end
if disabled > 0 then
  sb.logInfo("[Asterbound Compatibility] Disabled %s GIC recipes whose optional Otherworlds items are missing", disabled)
end

-- Keep the conversion station and its recipe. Otherworlds declares the
-- normal unlock in its own player.config.patch. Only prune the unavailable
-- original pickup blueprints, preserving other mods' entries and order.
local station = "/objects/CRAFTING/WORKBENCH/gic_modmaterialconversion_workstation/gic_modmaterialconversion_workstation.object"
if not known(station, 1662, 0xced89edb4077081e) then return end
local ok, effective = pcall(assets.json, station)
if not ok or type(effective) ~= "table" or effective.objectName ~= "gic_modmaterialconversion_workstation"
    or type(effective.learnBlueprintsOnPickup) ~= "table" then return end
local blueprints = effective.learnBlueprintsOnPickup
local operations = {}
for i = #blueprints, 1, -1 do
  local entry = blueprints[i]
  for _, row in ipairs(stations) do
    if entry == row[1] and missing(entry) then
      local path = "/learnBlueprintsOnPickup/" .. (i - 1)
      operations[#operations + 1] = {op = "test", path = path, value = entry}
      operations[#operations + 1] = {op = "remove", path = path}
      break
    end
  end
end
if #operations > 0 then
  local patch = "/scripts/asterbound/compat/gic_material_blueprints.patch"
  assets.add(patch, operations)
  assert(assets.patch(station, patch))
end
