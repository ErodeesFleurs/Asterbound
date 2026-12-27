-- Edit the provider's patch, never a snapshot of the target.
-- Returning nil abandons the entire transaction, including earlier operations.
global AsterCompat, assets, ipairs, next, pairs, table, type
local Patch = {}
AsterCompat.patchOps = Patch

function Patch.optional(op)
  if op.op ~= "replace" then return false end
  op.op = "add"
  return true
end

function Patch.mergeBy(op, path, search)
  if op.op ~= "replace" or op.search or op.value == nil or type(op.path) ~= "string" then return false end
  local prefix = path .. "/-/"
  if op.path:sub(1, #prefix) ~= prefix then return false end
  local field = op.path:sub(#prefix + 1)
  -- Only nested object keys, not numeric indices or JSON Pointer escapes.
  local value = {}
  local node, start = value, 1
  while true do
    local slash = field:find("/", start, true)
    local key = field:sub(start, slash and slash - 1 or -1)
    if not key:match("^[%a_][%w_]*$") then return false end
    if not slash then
      node[key] = op.value
      break
    end
    node[key] = {}
    node, start = node[key], slash + 1
  end
  op.op, op.path, op.search, op.value = "merge", path, search, value
  return true
end

function Patch.whenExists(op, path)
  return { { op = "test", path = path }, op }
end

function Patch.whenMissing(op, path)
  return { { op = "test", path = path, inverse = true }, op }
end

function Patch.guardGroup(ops, path, missing)
  table.insert(ops, 1, { op = "test", path = path, inverse = missing or nil })
  return { ops }
end

function Patch.append(op, from)
  if op.op ~= from then return false end
  local path, count = op.path:gsub("/%d+$", "/-")
  if count ~= 1 then return false end
  op.op, op.path = "add", path
  return true
end

local function remapIndex(path, indices)
  for parent, map in pairs(indices) do
    if path:sub(1, #parent) == parent and path:sub(#parent + 1, #parent + 1) == "/" then
      local start = #parent + 2
      local stop = path:find("/", start, true) or #path + 1
      local index = map[path:sub(start, stop - 1)]
      if index then return parent .. "/" .. index .. path:sub(stop) end
    end
  end
end

-- All selectors address the original path, even when an operation is both
-- moved and retranslated. Never feed a new index back into the same map.
local function transform(op, spec)
  local path = op.path
  if spec.removeOperation and spec.removeOperation[path] then
    if op.op == spec.removeOperation[path] then return nil, true end
    return op, false
  end
  if spec.search then return op, Patch.mergeBy(op, spec.path, spec.search) end

  local changed = false
  if spec.optional and spec.optional[path] then
    if not Patch.optional(op) then return op, false end
    changed = true
  elseif spec.append and spec.append[path] then
    return op, Patch.append(op, spec.append[path])
  end
  local to = spec.remapPath and spec.remapPath[path] or spec.remapIndex and remapIndex(path, spec.remapIndex)
  if to then
    op.path, changed = to, true
  end
  if spec.setValue and spec.setValue[path] ~= nil then
    op.value, changed = spec.setValue[path], true
  end
  local merge = spec.mergeValue and spec.mergeValue[path]
  if merge and type(op.value) == "table" then
    local fields = merge.values[op.value[merge.by]]
    if fields then
      for key, value in pairs(fields) do
        op.value[key] = value
      end
      changed = true
    end
  end
  if spec.whenExists and spec.whenExists[path] then
    return Patch.whenExists(op, spec.whenExists[path]), true
  elseif spec.whenMissing and spec.whenMissing[path] then
    return Patch.whenMissing(op, spec.whenMissing[path]), true
  end
  return op, changed
end

-- Compact in place, discarding only groups emptied by a removal. Keep the
-- parsed array metatable even when every operation in the patch is removed.
local function apply(ops, spec)
  local changed, kept = 0, 0
  for i, op in ipairs(ops) do
    local result = op
    if type(op) == "table" then
      if op[1] then
        changed = changed + apply(op, spec)
        if not op[1] then result = nil end
      elseif type(op.path) == "string" then
        local hit
        result, hit = transform(op, spec)
        if hit then changed = changed + 1 end
      end
    end
    if result then
      kept = kept + 1
      if kept ~= i or result ~= op then ops[kept] = result end
    end
  end
  for i = kept + 1, #ops do
    ops[i] = nil
  end
  return changed
end

function Patch.rewrite(bytes, spec)
  local ops = AsterCompat.parseJson(bytes)
  if not ops or not ops[1] then return end
  if type(spec.whenExists) == "string" or type(spec.whenMissing) == "string" then
    if spec.count == 1 then
      return Patch.guardGroup(ops, spec.whenExists or spec.whenMissing, spec.whenMissing ~= nil)
    end
  elseif apply(ops, spec) == spec.count then
    return ops
  end
end

local function below(path, parent)
  return path:byte(#parent + 1) == 47 and path:find(parent, 1, true) == 1
end

local function overlaps(path, sites)
  if type(path) ~= "string" or path:sub(1, 1) ~= "/" then return true end
  for site in pairs(sites) do
    if path == site or below(path, site) or below(site, path) then return true end
  end
end

-- Only unconditional, top-level replacements qualify. Nested transactions
-- and unrelated operations survive intact unless they touch a protected site.
local function collect(ops, sites, indices)
  for i, op in ipairs(ops) do
    if type(op) ~= "table" then return end
    if op[1] then
      if not collect(op, sites) then return end
    elseif type(op.op) ~= "string" or (op.from ~= nil and overlaps(op.from, sites)) then
      return
    elseif sites[op.path] then
      if not indices or indices[op.path] or op.op ~= "replace" then return end
      -- 'raw' is the translator's original text, not a patch condition.
      for key in pairs(op) do
        if key ~= "op" and key ~= "path" and key ~= "value" and key ~= "raw" then return end
      end
      indices[op.path] = i
    elseif overlaps(op.path, sites) then
      return
    end
  end
  return true
end

-- true requires exactly one match; false reserves a destination or parent.
function Patch.replacements(ops, sites)
  local indices = {}
  if not collect(ops, sites, indices) then return end
  for path, required in pairs(sites) do
    if required and not indices[path] then return end
  end
  return indices
end

local function harvestPool(value)
  if type(value) ~= "table" or not value[1] then return false end
  for _, tier in ipairs(value) do
    if type(tier) ~= "table" or #tier ~= 2 or type(tier[1]) ~= "number" then return false end
    local pool = tier[2]
    if type(pool) ~= "table" or (type(pool.pool) ~= "table" and type(pool.fill) ~= "table") then return false end
  end
  return true
end

local function translationSites(spec, data)
  local mode, paths
  for key, value in pairs(spec) do
    if key ~= "count" then
      if mode or type(value) ~= "table" then return end
      mode, paths = key, value
    end
  end
  if not paths then return end

  local sites, count, needed = {}, 0, false
  for path, destination in pairs(paths) do
    local key = path:sub(2)
    if mode == "optional" then
      if destination ~= true or data[key] ~= nil then return end
      if path == "/label" then
        if type(data.name) ~= "string" then return end
      elseif not path:match("^/%l+Description$") or type(data.objectName) ~= "string" then
        return
      end
      needed = true
    elseif mode == "remapPath" then
      local race = path:match("^/(%l+)description$")
      if not race or destination ~= "/" .. race .. "Description" then return end
      if data[key] ~= nil or type(data[destination:sub(2)]) ~= "string" then return end
      sites[destination], needed = false, true
    elseif mode == "whenExists" then
      local parent = data[destination:sub(2)]
      if destination == path then
        if not path:match("^/flower%l+Harvest$") or (parent ~= nil and not harvestPool(parent)) then return end
      else
        local message, field = path:match("^(/[^/]+)/([^/]+)$")
        if message ~= destination or (field ~= "senderName" and field ~= "text") then return end
        if parent ~= nil and (type(parent) ~= "table" or type(parent[field]) ~= "string") then return end
        sites[destination] = false
      end
      needed = needed or parent == nil
    else
      return
    end
    sites[path], count = true, count + 1
  end
  if needed and count == spec.count then return sites end
end

-- The dispatcher checks the effective owner. Read only that provider's raw
-- schema here; existence tests still run in the original patch's load slot.
function Patch.translation(original, spec, target)
  local ops = AsterCompat.parseJson(original)
  if not ops or not ops[1] then return end
  local data = AsterCompat.sourceJson(assets.origin(target), target)
  if not data or type(next(data)) ~= "string" then return end
  local sites = translationSites(spec, data)
  if not sites then return end
  local indices = Patch.replacements(ops, sites)
  if not indices then return end
  for path, i in pairs(indices) do
    local op = ops[i]
    if spec.whenExists and spec.whenExists[path] == path then
      if not harvestPool(op.value) then return end
    elseif type(op.value) ~= "string" then
      return
    end
    ops[i] = transform(op, spec)
  end
  return ops
end
