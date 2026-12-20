-- Only the reviewed registration pairs are candidates. Never pick a winner by
-- load order, filename, or a global scan of the object/projectile databases.
global AsterCompat, assets, sb, pairs, pcall, type

local function divergent(path, canonical, reason)
  sb.logWarn("[Asterbound Compatibility] Kept divergent duplicate %s / %s: %s", path, canonical, reason)
end

if not AsterCompat.postLoad then
  -- Neither malformed tenant can be parsed before the independent, pinned
  -- syntax repair to the canonical file in collection_locales.config.
  local path = "/tenants/villager_emlos.tenant"
  local canonical = "/tenants/villager_ethereos.tenant"
  local source = AsterCompat.provider(path, "Dreamers race - Updated 2026", "3.5 - Young  Dreamer.")
  if not source or assets.origin(canonical) ~= source then return end
  local bytes = AsterCompat.verified(source, path, 388, "e5462ad816ccf20f")
  if not bytes or bytes ~= AsterCompat.verified(source, canonical, 388, "e5462ad816ccf20f") then return end
  local function patched(target)
    if assets.exists(target .. ".patch") or assets.exists(target .. ".patch.lua") then return true end
    for i = 0, 9 do
      if assets.exists(target .. ".patch" .. i) then return true end
    end
  end
  if patched(path) or patched(canonical) then
    divergent(path, canonical, "unverified tenant patch")
  elseif assets.erase(path) then
    sb.logInfo("[Asterbound Compatibility] Removed redundant ethereos_v tenant: %s", path)
  end
  return
end

-- Patch slots keep their original provider even if a later source shadows the
-- .patch path. Pin both authored translations, then compare the merged records.
local function translatedPair(rule, effectiveGuard)
  local pin = rule.translation
  local guard = { kind = pin.kind, name = pin.name, version = pin.version, size = pin.size, hash = pin.hash }
  guard.path = rule.canonical .. ".patch"
  if not effectiveGuard(guard) then return false end
  guard.path = rule.path .. ".patch"
  return effectiveGuard(guard)
end

local function parseSource(bytes)
  if bytes:sub(1, 3) == "\239\187\191" then bytes = bytes:sub(4) end
  return pcall(sb.parseJson, bytes)
end

local function matchingFrames(path, expected)
  local ok, spec = pcall(assets.frames, path)
  return ok and (spec and spec.file:lower()) == (expected and expected:lower())
end

local function effectiveImage(path)
  -- Includes Lua image patches attached indirectly by patchlist or assets.patch.
  return assets.image(path):embed("none")
end

local function imageMatches(left, right, bytes)
  local loaded, pixels = pcall(effectiveImage, right)
  if not loaded then return false end
  local read, other = pcall(effectiveImage, left or sb.embedData(bytes, "none"))
  return read and pixels == other
end

local function equivalentResource(file, pin, rule, source, canonical, dir, keepDir)
  local left, right = dir .. file, keepDir .. file
  -- An explicitly absent local reference (e.g. Titancorp's icon.png) must
  -- stay absent. A new file at either location changes relative resolution.
  if not pin then return not assets.exists(left) and not assets.exists(right) end
  if assets.origin(right) ~= canonical then return false end
  local image = file:sub(-4) == ".png"
  local frameFile = file:sub(-7) == ".frames"
  local mode = image and "raw" or nil
  local bytes = AsterCompat.verified(canonical, right, pin.size, pin.hash, mode)
  if not bytes then return false end
  if rule.missingCopyArt then
    -- Some misfiled copies never shipped their own art. Retain only the
    -- complete, same-owner registration, not a subsequently populated copy.
    if not (image or frameFile) or canonical ~= source or assets.exists(left) then return false end
    left = nil
  elseif assets.origin(left) ~= source or AsterCompat.verified(source, left, pin.size, pin.hash, mode) ~= bytes then
    return false
  end
  if image then
    local frames = file:sub(1, -5) .. ".frames"
    if not rule.relative[frames] then frames = "default.frames" end
    if not rule.relative[frames] then frames = nil end
    return matchingFrames(right, frames and keepDir .. frames)
      and (not left or matchingFrames(left, frames and dir .. frames))
      and imageMatches(left, right, bytes)
  elseif frameFile then
    local parsed, original = parseSource(bytes)
    if not parsed then return false end
    local ok, effective = pcall(assets.json, right)
    if not ok or not sb.jsonEqual(original, effective) then return false end
    if left then
      ok, effective = pcall(assets.json, left)
      if not ok or not sb.jsonEqual(original, effective) then return false end
    end
  end
  return true
end

-- A previously missing dependency can appear without changing either JSON
-- file. Do not infer equivalence for unpinned local files, even on both sides.
local resourceTypes <const> = { png = true, lua = true, animation = true, config = true, ogg = true, wav = true }
local function unguardedReference(data, pins, dir, keepDir)
  for _, value in pairs(data) do
    if type(value) == "table" then
      local missing = unguardedReference(value, pins, dir, keepDir)
      if missing then return missing end
    elseif type(value) == "string" and value:sub(1, 1) ~= "/" then
      local file = value:match("^[^:?]+")
      if
        file
        and pins[file] == nil
        and resourceTypes[file:match("%.([%a]+)$")]
        and (assets.exists(dir .. file) or assets.exists(keepDir .. file))
      then
        return file
      end
    end
  end
end

local idFields <const> = { projectile = "projectileName", object = "objectName" }

function AsterCompat.removeDuplicate(rule, source, normalized, effectiveGuard)
  local path, keep = rule.path, rule.canonical
  local extension = path:match("%.([^./]+)$")
  local field = idFields[extension]
  if not field or not rule.id or path:lower() == keep:lower() or keep:match("%.([^./]+)$") ~= extension then return end
  local canonical = assets.origin(keep)
  if not canonical then return end
  if rule.canonicalName then
    if not effectiveGuard({ path = keep, name = rule.canonicalName, version = rule.canonicalVersion }) then
      return divergent(path, keep, "canonical provider changed")
    end
  elseif canonical ~= source then
    return divergent(path, keep, "canonical provider changed")
  end
  local other, raw = AsterCompat.verified(canonical, keep, rule.size, rule.hash)
  if other ~= normalized or (rule.rawPair and raw ~= assets.sourceBytes(source, path)) then
    return divergent(path, keep, "source differs")
  end
  if rule.translation and not translatedPair(rule, effectiveGuard) then
    return divergent(path, keep, "unverified translation")
  end

  local ok, original = parseSource(normalized)
  local read, copy = pcall(assets.json, path)
  local loaded, retained = pcall(assets.json, keep)
  if
    not ok
    or not read
    or not loaded
    or type(original) ~= "table"
    or type(copy) ~= "table"
    or original[field] ~= rule.id
    or copy[field] ~= rule.id
    or not sb.jsonEqual(copy, retained)
  then
    return divergent(path, keep, "registration or effective contents differ")
  end
  local dir, keepDir = path:match("^(.*/)"), keep:match("^(.*/)")
  if dir ~= keepDir then
    -- Even identical overlays can introduce a new relative sprite or script
    -- that resolves differently. Only text can vary outside the reviewed pins.
    for key, value in pairs(copy) do
      if type(value) == "string" and key:lower():sub(-11) == "description" then original[key] = value end
    end
    if not rule.relative or not sb.jsonEqual(copy, original) then
      return divergent(path, keep, "unverified relative references")
    end
    local unguarded = unguardedReference(original, rule.relative, dir, keepDir)
    if unguarded then return divergent(path, keep, unguarded) end
    for file, pin in pairs(rule.relative) do
      if not equivalentResource(file, pin, rule, source, canonical, dir, keepDir) then
        return divergent(path, keep, file)
      end
    end
  end
  if assets.erase(path) then return true end
end
