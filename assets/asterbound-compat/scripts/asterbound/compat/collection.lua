-- A rule owns the policy. Each file retains its own source, matching criteria,
-- guards and publication boundary, even in a batch or a shadowed patch slot.
global AsterCompat, assets, sb, assert, ipairs, next, pairs, table
local metadata, sources = AsterCompat.metadata, AsterCompat.sources
local root <const> = "/scripts/asterbound/compat/"
local empty <const> = {}
local unlocks, reports = {}, {}
local settings = root .. "diagnostics.config"
local verbose = assets.exists(settings) and assets.json(settings).verbose
local loaded, inspected, installed = 0, 0, 0

-- Version labels record reviewed releases, not compatibility boundaries.
local function matches(source, rule)
  local meta = metadata[source]
  return meta and meta.name == rule.name and (not rule.steamContentId or meta.steamContentId == rule.steamContentId)
end

local function held(rule)
  return rule.kind == "patch" or rule.kind == "loadscript" or rule.kind == "recipes"
end

local function matchesGuard(source, guard)
  return matches(source, guard) and (not guard.hash or AsterCompat.checkGuard(source, guard))
end

local function effectiveGuard(guard)
  if not held(guard) then return matchesGuard(assets.origin(guard.path), guard) end
  for _, source in ipairs(sources[guard.name] or empty) do
    if matchesGuard(source, guard) then return true end
  end
  return false
end

local function failedGuard(guards)
  for _, guard in ipairs(guards) do
    if not effectiveGuard(guard) then return guard.path end
  end
end

local function checkDependencies(rule, file, source, shared)
  for _, path in ipairs(rule.sameSource or empty) do
    if assets.origin(path) ~= source then return path end
  end
  if rule.anyGuards then
    local matched = false
    for _, guard in ipairs(rule.anyGuards) do
      if effectiveGuard(guard) then
        matched = true
        break
      end
    end
    if not matched then return rule.anyGuards[1].path end
  end
  return failedGuard(rule.guardSet and assert(shared[rule.guardSet]) or empty)
    or failedGuard(rule.guards or empty)
    or (file ~= rule and failedGuard(file.guards or empty))
end

-- Resolve templates only after a match. Preserve the source line endings;
-- never publish the prefix of a multi-edit repair.
local templates
local function editText(bytes, edits, crlf, rejectPatched)
  for _, edit in ipairs(edits) do
    local before, after = edit.before, edit.after
    if edit.template then
      templates = templates or assets.json(root .. "edit_templates.config")
      local template = templates[edit.template]
      if not template then return end
      before, after = template.before, template.after
    end
    if not before or not after then return end
    if crlf then
      before = before:gsub("\n", "\r\n")
      after = after:gsub("\n", "\r\n")
    end
    if rejectPatched and after ~= "" and bytes:find(after, 1, true) then return nil, "already-patched" end
    bytes = AsterCompat.replaceExact(bytes, before, after, edit.count)
    if not bytes then return end
  end
  return bytes
end

local function publishRecipes(rule, recipes, suffix)
  local prefix = "/recipes/asterbound-compat/collection/" .. rule.recipePrefix .. suffix .. "-"
  for i, recipe in ipairs(recipes) do
    if not recipe.existing then assets.add(prefix .. i .. ".recipe", recipe) end
    if rule.unlockRecipes then unlocks[recipe.output.item] = true end
  end
end

local function repair(rule, file, source, group, index, suffix)
  local path, target = file.path, file.target or rule.target
  if not matches(source, rule) then
    local meta = metadata[source]
    if not source then return "missing" end
    if not meta or meta.name ~= rule.name then return "overridden" end
    return "unsupported"
  end
  if rule.targetName then
    local meta = metadata[assets.origin(target)]
    if not meta or meta.name ~= rule.targetName then return "target", target end
  end
  if rule.kind == "orphanPatch" and assets.exists(target) then return "already-patched" end
  if (rule.kind == "patch" or rule.kind == "recipes") and not assets.exists(target) then
    return "missing-target", target
  end
  -- Explicit structural rules must prove the defect even on a reviewed
  -- release. All other non-Lua changes still require an exact fingerprint.
  local normalized, original, variant, bySite
  if rule.semantic == "reference" then
    -- A later mod can provide the old path or replace the destination.
    -- Resolve both when the asset is read, preserving all other patch slots.
    local failed = checkDependencies(rule, file, source, group.guardSets)
    if failed then return "dependency", failed end
    assets.add(root .. "refs" .. path .. ".config", {name = rule.name, edits = rule.edits, guards = rule.guards})
    assert(assets.patch(path, root .. "resource_refs.patch.lua"))
    return "registered"
  elseif rule.semantic then
    original = AsterCompat.sourceBytes(source, path)
    if not original then return "unverified" end
  else
    normalized, original, variant =
      AsterCompat.verified(source, path, file.size, file.hash, rule.binary and "raw" or nil, file.variants, true)
  end
  if not normalized and not rule.semantic then
    if
      not original
      or rule.binary
      or not rule.edits
      or path:sub(-4) ~= ".lua"
      or (rule.kind ~= "asset" and rule.kind ~= "loadscript")
    then
      return "unverified"
    end
    for _, alternative in ipairs(file.variants or empty) do
      if alternative.edits then return "unverified" end
    end
    -- An upstream fix is normal. Don't check dependencies of obsolete
    -- repairs or report them as changed when their edit sites no longer exist.
    local reason
    bySite, reason = editText(original, rule.edits, original:find("\r\n", 1, true) ~= nil, true)
    if not bySite then return reason or "unverified" end
  end
  local failed = checkDependencies(rule, file, source, group.guardSets)
  if failed then return "dependency", failed end

  if rule.kind == "orphanPatch" then
    if not assets.patch(rule.replacementTarget, path) then return "missing-target", rule.replacementTarget end
  elseif rule.kind == "erase" then
    if not AsterCompat.removeDuplicate(rule, source, normalized, effectiveGuard) then return "divergent" end
  else
    local bytes, recipes, reason
    if rule.semantic then
      if rule.semantic == "translation" then
        bytes = AsterCompat.patchOps.translation(original, rule.operations, target)
      elseif rule.semantic == "invalidEscape" then
        bytes = AsterCompat.repairExplosion(original, rule.edits[1])
      else
        bytes = AsterCompat.repairValue(rule.semantic, original)
      end
      if not bytes then return "unverified" end
    elseif rule.kind == "recipes" then
      recipes = AsterCompat.inlineRecipes(rule, normalized)
      if recipes then bytes = "[]" end
    elseif rule.suppressDuplicatePatch then
      -- Require the same normalized bytes, pin and actual owner for both
      -- registrations. Leave the other target and all foreign slots intact.
      local other = rule.suppressDuplicatePatch
      if other == path or AsterCompat.verified(source, other, file.size, file.hash) ~= normalized then
        return "divergent", other
      end
      bytes = "[]"
    elseif rule.operations then
      bytes = AsterCompat.patchOps.rewrite(normalized, rule.operations)
    elseif bySite then
      bytes = bySite
    else
      local edits = variant and variant.edits or rule.edits
      bytes, reason = editText(original, edits, normalized ~= original, rule.rejectPatched)
    end
    if not bytes then return reason or "site-changed" end
    if held(rule) then
      local script = rule.kind == "loadscript"
      local extension = (script or path:sub(-4) == ".lua") and ".lua" or ".patch"
      local replacement = root .. "collection/" .. group.group .. "-" .. index .. suffix .. extension
      assets.add(replacement, bytes)
      if script then
        if not assets.loadScriptReplace(source, path, replacement) then return "missing-script" end
      elseif not assets.patchReplace(target, path, source, replacement, rule.replacementTarget) then
        return "missing-slot", target
      elseif recipes then
        publishRecipes(rule, recipes, suffix)
      end
    else
      assets.add(path, bytes)
    end
  end
  installed = installed + 1
  return "repaired"
end

local function attempt(rule, file, source, group, index, suffix)
  local status, detail = repair(rule, file, source, group, index, suffix)
  local counts = reports[rule.name]
  if not counts then
    counts = {}
    reports[rule.name] = counts
  end
  counts[status] = (counts[status] or 0) + 1
  if status == "site-changed" then
    sb.logWarn("[Asterbound Compatibility] Collection repair site changed; left intact: %s", file.path)
  elseif verbose then
    sb.logInfo(
      "[Asterbound Compatibility] %s: %s %s (%s)%s",
      rule.name,
      status,
      file.path,
      source or "no provider",
      detail and " -> " .. detail or ""
    )
  end
end

local function loadGroup(group)
  local rules = assets.json(root .. "collection_" .. group.group .. ".config")
  local index = 0
  loaded = loaded + 1
  for _, rule in ipairs(rules) do
    local candidates = sources[rule.name]
    local count = rule.files and #rule.files or 1
    if candidates then
      for i = 1, count do
        local file = rule.files and rule.files[i] or rule
        if held(rule) then
          for n, source in ipairs(candidates) do
            attempt(rule, file, source, group, index + i, n == 1 and "" or "-" .. n)
          end
        else
          attempt(rule, file, assets.origin(file.path), group, index + i)
        end
      end
    end
    index = index + count
  end
  inspected = inspected + index
end

local groups = assets.json(root .. "collection.config")
for _, entry in ipairs(groups) do
  if entry.postLoad == AsterCompat.postLoad then
    for _, name in ipairs(entry.providers) do
      if sources[name] then
        loadGroup(entry)
        break
      end
    end
  end
end

local names = {}
for name in pairs(reports) do
  names[#names + 1] = name
end
table.sort(names)
for _, name in ipairs(names) do
  local totals = {}
  for status, count in pairs(reports[name]) do
    totals[#totals + 1] = status .. "=" .. count
  end
  table.sort(totals)
  sb.logInfo("[Asterbound Compatibility] %s: %s", name, table.concat(totals, ", "))
end
sb.logInfo(
  "[Asterbound Compatibility] %s: %s groups, %s rules, %s repairs",
  AsterCompat.postLoad and "postLoad" or "onLoad",
  loaded,
  inspected,
  installed
)

if next(unlocks) then
  local items = {}
  for item in pairs(unlocks) do
    items[#items + 1] = item
  end
  table.sort(items)
  assets.add(root .. "collection_blueprints.config", items)
  assert(assets.patch("/player.config", root .. "collection_blueprints.patch.lua"))
end
