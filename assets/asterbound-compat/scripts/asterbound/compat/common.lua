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

AsterCompat = { metadata = metadata, sources = sources }

-- Only share scans whose membership is stable between postLoad consumers.
local extensions = {}
function AsterCompat.byExtension(extension)
  local paths = extensions[extension]
  if not paths then
    -- A single dotted suffix uses the extension index without rebuilding a set.
    paths = assets.scan("." .. extension)
    extensions[extension] = paths
  end
  return paths
end

-- Only use this for ordinary assets. A registered patch or load script holds
-- its own provider even when a later file shadows the virtual path.
function AsterCompat.provider(path, name)
  local source = assets.origin(path)
  local meta = metadata[source]
  if meta and meta.name == name then return source end
end

local function digest(bytes, mode)
  local size = #bytes
  if mode == "fnv32" then
    -- Legacy translation pins describe raw bytes, including BOM and CRLF.
    local hash = 2166136261
    for i = 1, size do
      hash = ((hash ~ bytes:byte(i)) * 16777619) & 0xffffffff
    end
    return hash
  end
  local hash = 0xcbf29ce484222325
  for i = 1, size do
    hash = (hash ~ bytes:byte(i)) * 0x100000001b3
  end
  return hash
end

local function matches(hash, expected)
  if type(expected) == "string" then return string.format("%016x", hash) == expected end
  return hash == expected
end

-- Read the registered provider, not a higher priority file or the target's
-- merged result. Missing paths and malformed updates are not matches.
function AsterCompat.sourceBytes(source, path)
  local ok, raw = pcall(assets.sourceBytes, source, path)
  if ok then return raw end
end

function AsterCompat.parseJson(bytes)
  if not bytes then return end
  if bytes:sub(1, 3) == "\239\187\191" then bytes = bytes:sub(4) end
  local ok, data = pcall(sb.parseJson, bytes)
  if ok and type(data) == "table" then return data end
end

function AsterCompat.sourceJson(source, path)
  return AsterCompat.parseJson(AsterCompat.sourceBytes(source, path))
end

-- A probe can inspect a changed script for exact repair sites. Only the
-- second result carries unverified bytes; the first always requires a pin.
function AsterCompat.verified(source, path, size, expected, mode, variants, probe)
  local raw = AsterCompat.sourceBytes(source, path)
  if not raw then return end
  local bytes = raw
  if not mode and raw:find("\r\n", 1, true) then bytes = raw:gsub("\r\n", "\n") end
  local hash
  if #bytes == size then
    hash = digest(bytes, mode)
    if matches(hash, expected) then return bytes, raw end
  end
  -- Never mix one build's replacement counts with another build's fingerprint.
  if variants then
    for _, variant in ipairs(variants) do
      if variant.mode == "fnv32" then
        if #raw == variant.size and matches(digest(raw, "fnv32"), variant.hash) then
          return raw, raw, variant
        end
      elseif #bytes == variant.size then
        hash = hash or digest(bytes, mode)
        if matches(hash, variant.hash) then return bytes, raw, variant end
      end
    end
  end
  if probe then return nil, raw end
  sb.logWarn("[Asterbound Compatibility] Source changed; left intact: %s (%s)", path, source)
end

-- Successful dependency pins only. Resolve the effective source before every
-- lookup; never reuse bytes to edit an asset or carry pins across phases.
local checked = {}
function AsterCompat.checkGuard(source, guard)
  local pins = checked[source]
  local pin = pins and pins[guard.path]
  if pin and pin.binary == guard.binary and pin.size == guard.size and pin.hash == guard.hash then
    return true
  end
  if not AsterCompat.verified(source, guard.path, guard.size, guard.hash, guard.binary and "raw" or nil) then
    return false
  end
  if not pins then
    pins = {}
    checked[source] = pins
  end
  pins[guard.path] = guard
  return true
end

-- Themes depend on both the pinned source and the final, patched dimensions.
function AsterCompat.known(path, owner, size, hash, mode)
  local source = AsterCompat.provider(path, owner)
  if not source then return end
  return AsterCompat.verified(source, path, size, hash, mode)
end

function AsterCompat.sizedImage(path, width, height)
  local image = assets.image(path)
  local size = image:size()
  if size[1] == width and size[2] == height then return image end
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
