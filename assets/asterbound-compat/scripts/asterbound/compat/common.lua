-- One context per provider and load phase. onLoad can see future paths but
-- not their metadata; take a fresh ordered snapshot again in postLoad.
global assets, ipairs, pcall, sb, string, table, type, AsterCompat
local paths <const> = assets.sourcePaths()
local metadata = table.create(0, #paths)
local sources = table.create(0, #paths)
for _, source in ipairs(paths) do
  local meta = assets.sourceMetadata(source)
  if meta then
    metadata[source] = meta
    if meta.name then
      local entries = sources[meta.name]
      if not entries then
        entries = {}
        sources[meta.name] = entries
      end
      entries[#entries + 1] = source
    end
  end
end

AsterCompat = {metadata = metadata, sources = sources}

-- Only use this for ordinary assets. A registered patch or load script holds
-- its own provider even when a later file shadows the virtual path.
function AsterCompat.provider(path, name, version)
  local source = assets.origin(path)
  local meta = metadata[source]
  if meta and meta.name == name and meta.version == version then return source end
end

local function matches(bytes, size, expected, mode)
  if #bytes ~= size then return false end
  if mode == "fnv32" then
    -- Legacy translation pins describe raw bytes, including BOM and CRLF.
    local hash = 2166136261
    for i = 1, size do hash = ((hash ~ bytes:byte(i)) * 16777619) & 0xffffffff end
    return hash == expected
  end
  local hash = 0xcbf29ce484222325
  for i = 1, size do hash = (hash ~ bytes:byte(i)) * 0x100000001b3 end
  if type(expected) == "string" then return string.format("%016x", hash) == expected end
  return hash == expected
end

function AsterCompat.verified(source, path, size, expected, mode, variants)
  local ok, raw = pcall(assets.sourceBytes, source, path)
  if not ok then return end
  local bytes = raw
  if not mode and raw:find("\r\n", 1, true) then bytes = raw:gsub("\r\n", "\n") end
  if matches(bytes, size, expected, mode) then return bytes, raw end
  -- Some Workshop and collection builds share a metadata version. Never mix
  -- one build's replacement counts with another build's fingerprint.
  if variants then
    for _, variant in ipairs(variants) do
      if matches(bytes, variant.size, variant.hash, mode) then return bytes, raw, variant end
    end
  end
  sb.logWarn("[Asterbound Compatibility] Source changed; left intact: %s (%s)", path, source)
end

-- Match literals in the input, never in the replacement. The common single
-- edit needs neither a pattern nor a fragment array.
function AsterCompat.replaceExact(text, before, after, expected)
  if before == "" then return end
  local first, last = text:find(before, 1, true)
  if not first then
    if expected == 0 then return text end
    return
  end
  if expected == 1 then
    if text:find(before, last + 1, true) then return end
    return text:sub(1, first - 1) .. after .. text:sub(last + 1)
  end
  if expected <= 0 or expected > #text // #before then return end
  local chunks, start, count = table.create(2 * expected + 1), 1, 0
  repeat
    count = count + 1
    if count > expected then return end
    chunks[#chunks + 1] = text:sub(start, first - 1)
    chunks[#chunks + 1] = after
    start = last + 1
    first, last = text:find(before, start, true)
  until not first
  if count ~= expected then return end
  chunks[#chunks + 1] = text:sub(start)
  return table.concat(chunks)
end
