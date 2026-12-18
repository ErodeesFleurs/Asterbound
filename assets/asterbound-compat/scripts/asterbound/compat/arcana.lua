-- Arcana release v1.4.2.10 (its GitHub metadata still says 1.4.2.9):
-- https://github.com/sleepySva/sva_arcana/commit/2b7bc3a0b1e32bd0dcb73e2e4042ff8f04f9c409
-- Official Workshop 2359135864 metadata is 1.4.2.10; its target script is
-- identical to that commit after CRLF-to-LF normalization.
-- dump quotes nonnumeric keys by assigning to the first generic-for variable,
-- which is read-only in Lua 5.5. Keep iteration keys separate from display keys.
local path = "/scripts/arcana_playereffects.lua"
local source = assets.origin(path)
if not source then return end

local metadata = AsterCompat.metadata[source]
if not metadata or metadata.name ~= "Arcana" then return end
if metadata.version ~= "1.4.2.9" and metadata.version ~= "1.4.2.10" then
  sb.logWarn("[Asterbound Compatibility] Arcana playereffects has an unsupported version; left unchanged")
  return
end

local normalized, script = AsterCompat.verified(source, path, 3112, 0x572143e963e8c4ad)
if not script then return end
local before, after = AsterCompat.lua55Edit{lua55 = "dump"}
if normalized ~= script then
  before = before:gsub("\n", "\r\n")
  after = after:gsub("\n", "\r\n")
end
local migrated = AsterCompat.replaceExact(script, before, after, 1)
if not migrated then
  sb.logWarn("[Asterbound Compatibility] Arcana playereffects has an unrecognized dump loop; left unchanged")
  return
end
assets.add(path, migrated)
sb.logInfo("[Asterbound Compatibility] Migrated Arcana dump display keys to a local working variable for Lua 5.5")
