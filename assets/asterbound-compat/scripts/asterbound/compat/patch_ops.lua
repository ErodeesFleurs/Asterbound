-- Operate on the provider's verified patch, never a snapshot of the target.
-- Returning nil abandons the entire transaction, including earlier operations.
global AsterCompat, ipairs, pcall, sb, type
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

function Patch.rename(op, from, to)
  if op.path ~= from then return false end
  op.path = to
  return true
end

function Patch.append(op, from)
  if op.op ~= from then return false end
  local path, count = op.path:gsub("/%d+$", "/-")
  if count ~= 1 then return false end
  op.op, op.path = "add", path
  return true
end

local function apply(ops, spec)
  local changed = 0
  for _, op in ipairs(ops) do
    if type(op) == "table" then
      if op[1] then
        changed = changed + apply(op, spec)
      elseif type(op.path) == "string" then
        local hit
        if spec.optional and spec.optional[op.path] then
          hit = Patch.optional(op)
        elseif spec.rename and spec.rename[op.path] then
          hit = Patch.rename(op, op.path, spec.rename[op.path])
        elseif spec.append and spec.append[op.path] then
          hit = Patch.append(op, spec.append[op.path])
        elseif spec.search then
          hit = Patch.mergeBy(op, spec.path, spec.search)
        end
        if hit then changed = changed + 1 end
      end
    end
  end
  return changed
end

function Patch.rewrite(bytes, spec)
  local ok, ops = pcall(sb.parseJson, (bytes:gsub("^\239\187\191", "")))
  if ok and type(ops) == "table" and apply(ops, spec) == spec.count then return ops end
end
