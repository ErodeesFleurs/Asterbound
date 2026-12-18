-- These two authored panes put the vanilla-relative extra cosmetic slots over
-- real equipment or bag cells. Register after the base slot generator, using
-- each installed theme's own footer. No original widget ID is remapped.
local config = "/interface/windowconfig/playerinventory.config"
local trays = "/scripts/asterbound/compat/inventory_trays/"
local redone, arcana = "Inventory Interface Redone", "ArcanaXBk3k"
local sources = AsterCompat.sources
if not sources[redone] and not (sources[arcana] and sources.bk3k_inventory) then return end

local generator = "/interface/windowconfig/inventory_cosmetics_patch.lua"
local base = assets.origin(generator)
local meta = AsterCompat.metadata[base]
if not meta or meta.name ~= "asterbound_base" or not AsterCompat.verified(base, generator, 1713, 0x3471f075cd13e4d7) then return end

local function known(path, name, version, size, expected, mode)
  local source = AsterCompat.provider(path, name, version)
  return source and AsterCompat.verified(source, path, size, expected, mode)
end

local function knownPatch(name, version, size, expected)
  for _, source in ipairs(sources[name]) do
    if AsterCompat.metadata[source].version == version then
      return AsterCompat.verified(source, config .. ".patch", size, expected)
    end
  end
end

local function extend(prefix, id, name, version, width, height, size, hash, backingSize, backingHash)
  local footer = prefix .. "inventoryfooter.png"
  if not known(footer, name, version, size, hash, "raw")
      or not known(prefix .. "backingimagesocial.png", name, version, backingSize, backingHash, "raw") then return end
  local original = assets.image(footer)
  local dimensions = original:size()
  if dimensions[1] ~= width or dimensions[2] ~= height then return end
  local expanded = original:process(("?crop=0;10;%d;11?scalenearest=1;%d"):format(width, height + 24))
  expanded:copyInto({0, 0}, original:process(("?crop=0;0;%d;2"):format(width)))
  expanded:copyInto({0, 24}, original)
  assets.add(trays .. id .. ".png", expanded)
  return true
end

local attached
if known(config, redone, "1.2", 11759, 0x3dffafd1907d6aeb) then
  attached = extend("/interface/inventory/", "redone", redone, "1.2", 306, 23,
    336, 0xf009a2b88f67d579, 245, 0xeab62e3c1257d1ba)
end
if sources[arcana] and sources.bk3k_inventory
    and knownPatch(arcana, "1.0.1", 18314, 0xa64ac356c0d979fb)
    and knownPatch("bk3k_inventory", "1.26", 19385, 0x77a17760bd52c6f3) then
  if extend("/interface/mwh_arcanaBk3kInventory/", "arcana", arcana, "1.0.1", 260, 20,
      437, 0x93ea6a67e73ed205, 134, 0x48b155eb4dde8f6f) then attached = true end
end
if attached then assert(assets.patch(config, trays .. "layout.patch.lua")) end
