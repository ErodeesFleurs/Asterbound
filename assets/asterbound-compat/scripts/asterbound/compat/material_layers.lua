if AsterCompat.bundledOnly then return end

-- MaterialDatabase queues both catalogs in parallel. Inspect the merged
-- consumers here so only actual repairs need a patch, and none need the Lua
-- lock during the database load. Never rewrite a shared render template.
local templateLayers, patches = {}, {}
local arrayType <const> = getmetatable(jarray()).__typehint

local function unsignedLayer(value)
  if type(value) ~= "number" or value >= 0 or value < -2147483648 then return end
  local n = math.tointeger(value)
  if n then return n + 4294967296 end
end

local function inheritedLayer(template, path, material)
  if type(template) == "table" then return unsignedLayer(template.zLevel) end
  if type(template) ~= "string" then return end
  if template:sub(1, 1) ~= "/" then
    -- Material templates resolve beside the material; matmods use the root.
    template = (material and path:match("^.*/") or "/") .. template
  end
  if templateLayers[template] == nil then
    local ok, data = pcall(assets.json, template)
    templateLayers[template] = ok and type(data) == "table" and unsignedLayer(data.zLevel) or false
  end
  return templateLayers[template]
end

local function repair(path, material)
  local ok, data = pcall(assets.json, path)
  if not ok or type(data) ~= "table" or not data.renderTemplate then return end
  local params = data.renderParameters
  local layer
  if type(params) == "table" and params.zLevel ~= nil then
    layer = unsignedLayer(params.zLevel)
  else
    -- JSON merge inherits through null (including an explicit null zLevel).
    -- Missing parameters, arrays and scalars retain their native diagnostics.
    if params == nil then
      if not getmetatable(data).__nils.renderParameters then return end
    elseif type(params) ~= "table" or getmetatable(params).__typehint == arrayType then
      return
    end
    layer = inheritedLayer(data.renderTemplate, path, material)
  end
  if not layer then return end

  local patch = patches[layer]
  if not patch then
    patch = "/scripts/asterbound/compat/material_layers/" .. layer .. ".patch"
    assets.add(patch, { renderParameters = { zLevel = layer } })
    patches[layer] = patch
  end
  assert(assets.patch(path, patch))
  sb.logInfo("[Asterbound Compatibility] Normalized legacy zLevel on %s to %s", path, layer)
end

for _, path in ipairs(assets.scan(".material")) do
  repair(path, true)
end
for _, path in ipairs(assets.scan(".matmod")) do
  repair(path, false)
end
