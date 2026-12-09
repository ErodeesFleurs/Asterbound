-- Upstream Starbound read damageTeam through Json::getUInt: a numeric value was
-- truncated toward zero and narrowed to the stored unsigned byte (mod 256),
-- and the default team was used when the field was absent. Asterbound's strict
-- reader rejects non-integral, negative, oversized and non-numeric values, and
-- one rejected spawn aborts the whole world update. Reproduce the upstream
-- coercion here so the monster type keeps spawning. The field may sit at the
-- type root or inside baseParameters; non-numeric values fall back to the
-- engine default.
local function truncate(value)
  if value >= 0 then return math.floor(value) end
  return math.ceil(value)
end

local function coercedTeam(value)
  if type(value) ~= "number" then return 2 end
  if value ~= value or value == math.huge or value == -math.huge then return 2 end
  local team = truncate(value) % 256
  if team == value then return nil end
  return team
end

local function repair(node)
  local changed = false
  for key, value in pairs(node) do
    if key == "damageTeam" then
      local team = coercedTeam(value)
      if team ~= nil then
        node[key] = team
        changed = true
      end
    elseif type(value) == "table" then
      changed = repair(value) or changed
    end
  end
  return changed
end

function patch(data, path)
  if type(data) ~= "table" or not repair(data) then return end
  sb.logInfo("Asterbound compatibility: normalized damageTeam on " .. path)
  return data
end
