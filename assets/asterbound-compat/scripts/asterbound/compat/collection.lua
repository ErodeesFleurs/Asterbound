-- Repairs are data, not a general Lua migration pass. Every entry identifies
-- an exact provider/version and complete original source fingerprint. Unknown
-- content is left intact; all edits for one asset must match before publishing.
global AsterCompat, assets, sb, assert, ipairs, next, pairs, table, type
local metadata, sources = AsterCompat.metadata, AsterCompat.sources
local empty <const> = {}
local unlocks = {}
local loaded, inspected, installed = 0, 0, 0

local function version_allowed(singular, plural, version)
  -- Rules accept one exact version string or an explicit list of exact
  -- versions. Both forms keep version matching strict; never compare arbitrary
  -- mod version strings numerically or by prefix.
  if singular == nil and plural == nil then return version == nil end
  if singular ~= nil and version == singular then return true end
  if type(plural) == "table" then
    for _, allowed in ipairs(plural) do
      if version == allowed then return true end
    end
  end
  return false
end

local function matches(source, rule)
  local meta = metadata[source]
  if not meta or meta.name ~= rule.name then return false end
  -- First-party guards describe the exact input to an adapter, not a
  -- product release. An absent version on an external mod still means nil.
  if rule.name == "asterbound_base" and rule.size and rule.hash
      and not rule.version and not rule.versions then return true end
  return version_allowed(rule.version, rule.versions, meta.version)
end

local function held(rule)
  return rule.kind == "patch" or rule.kind == "loadscript" or rule.kind == "recipes"
end

local function verified(source, rule)
  return AsterCompat.verified(source, rule.path, rule.size, rule.hash, rule.binary and "raw" or nil, rule.variants)
end

local function matchesGuard(source, rule)
  return matches(source, rule) and (not rule.hash or verified(source, rule) ~= nil)
end

local function effectiveGuard(rule)
  if not held(rule) then return matchesGuard(assets.origin(rule.path), rule) end
  for _, source in ipairs(sources[rule.name] or empty) do
    if matchesGuard(source, rule) then return true end
  end
  return false
end

local function repair(rule, id, source)
  if not matches(source, rule) then return end
  if rule.targetName then
    local targetSource = assets.origin(rule.target)
    local target = metadata[targetSource]
    if not target or target.name ~= rule.targetName or
        not version_allowed(rule.targetVersion, rule.targetVersions, target.version) then
      return
    end
  end
  for _, guard in ipairs(rule.guards or empty) do
    if not effectiveGuard(guard) then return end
  end
  if rule.anyGuards then
    local matched = false
    for _, guard in ipairs(rule.anyGuards) do
      if effectiveGuard(guard) then matched = true; break end
    end
    if not matched then return end
  end
  local normalized, original, variant = verified(source, rule)
  if not normalized then return end

  if rule.kind == "orphanPatch" then
    -- No slot exists to redirect when a legacy target is absent. Register the
    -- fingerprinted effective patch itself so diagnostics retain its provider.
    if assets.exists(rule.target) or not assets.patch(rule.replacementTarget, rule.path) then return end
  elseif rule.kind == "erase" then
    local canonical = assets.origin(rule.canonical)
    if not canonical then return end
    if canonical ~= source then
      local guarded = false
      for _, guard in ipairs(rule.guards or empty) do
        if guard.path == rule.canonical and guard.hash and guard.size and guard.kind ~= "patch" then
          guarded = true
          break
        end
      end
      if not guarded then return end
    end
    local other = assets.sourceBytes(canonical, rule.canonical):gsub("\r\n", "\n")
    if other ~= normalized or not assets.erase(rule.path) then return end
  else
    -- Apply all edits on the original bytes, keeping unrelated line endings
    -- and binary pins intact. Do not publish a partially matched repair.
    local bytes = original
    local crlf = normalized ~= original
    for _, edit in ipairs((variant or rule).edits) do
      local before, after = edit.before, edit.after
      if crlf then
        before = before:gsub("\n", "\r\n")
        after = after:gsub("\n", "\r\n")
      end
      bytes = AsterCompat.replaceExact(bytes, before, after, edit.count)
      if not bytes then
        sb.logWarn("[Asterbound Compatibility] Collection repair site changed; left intact: %s", rule.path)
        return
      end
    end
    if rule.kind == "fontSizes" and bytes:find('"fontSize" : %d+%..') then
      sb.logWarn("[Asterbound Compatibility] Unmapped fractional font size; left intact: %s", rule.path)
      return
    end
    local patch = rule.kind == "patch" or rule.kind == "recipes"
    if patch or rule.kind == "loadscript" then
      local suffix = patch and rule.path:sub(-4) ~= ".lua" and ".patch" or ".lua"
      local replacement = "/scripts/asterbound/compat/collection/" .. id .. suffix
      assets.add(replacement, bytes)
      if patch then
        if not assets.patchReplace(rule.target, rule.path, source, replacement, rule.replacementTarget) then return end
        -- Old inline recipes become real database entries with their authored
        -- inputs, output parameters and matching crafting filter groups.
        for i, recipe in ipairs(rule.recipes or empty) do
          -- Reuse guarded canonical recipes: native identity excludes groups.
          if not recipe.existing then
            assets.add("/recipes/asterbound-compat/collection/" .. id .. "-" .. i .. ".recipe", recipe)
          end
          if rule.unlockRecipes then unlocks[recipe.output.item] = true end
        end
      else
        if not assets.loadScriptReplace(source, rule.path, replacement) then return end
      end
    else
      assets.add(rule.path, bytes)
    end
  end
  installed = installed + 1
  sb.logInfo("[Asterbound Compatibility] Repaired collection asset %s (%s)", rule.path, rule.name)
end

local function loadGroup(group)
  local rules = assets.json("/scripts/asterbound/compat/collection_" .. group .. ".config")
  ---@cast rules any[]
  loaded = loaded + 1
  inspected = inspected + #rules
  for i, rule in ipairs(rules) do
    local candidates = sources[rule.name]
    if candidates then
      local id = group .. "-" .. i
      if held(rule) then
        -- Each registered slot keeps its own provider, even if shadowed.
        for index, source in ipairs(candidates) do
          repair(rule, index == 1 and id or id .. "-" .. index, source)
        end
      else
        repair(rule, id, assets.origin(rule.path))
      end
    end
  end
end

local groups = assets.json("/scripts/asterbound/compat/collection.config")
---@cast groups any[]
for _, entry in ipairs(groups) do
  for _, name in ipairs(entry.providers) do
    if sources[name] then
      loadGroup(entry.group)
      break
    end
  end
end

sb.logInfo("[Asterbound Compatibility] Collection: %s/%s groups, %s rules, %s repairs",
    loaded, #groups, inspected, installed)

if next(unlocks) then
  local items = {}
  for item in pairs(unlocks) do items[#items + 1] = item end
  table.sort(items)
  assets.add("/scripts/asterbound/compat/collection_blueprints.config", items)
  assert(assets.patch("/player.config", "/scripts/asterbound/compat/collection_blueprints.patch.lua"))
end
