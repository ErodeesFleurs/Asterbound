-- Operate on the provider's verified patch, never a snapshot of the target.
-- Returning nil abandons the entire transaction, including earlier operations.
global AsterCompat, ipairs, pairs, pcall, sb, table, type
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
  local ok, ops = pcall(sb.parseJson, (bytes:gsub("^\239\187\191", "")))
  if not ok or type(ops) ~= "table" or not ops[1] then return end
  if type(spec.whenExists) == "string" or type(spec.whenMissing) == "string" then
    if spec.count == 1 then
      return Patch.guardGroup(ops, spec.whenExists or spec.whenMissing, spec.whenMissing ~= nil)
    end
  elseif apply(ops, spec) == spec.count then
    return ops
  end
end
