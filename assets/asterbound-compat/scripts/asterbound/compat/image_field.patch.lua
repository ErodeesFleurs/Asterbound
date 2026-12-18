-- These aliases are unambiguous only on an otherwise missing image field.
-- A numeric frame count, a deliberately null field or a missing file is not one.
function patch(data, path)
  if type(data) ~= "table" then return end
  local old, key
  if path:sub(-8):lower() == ".matitem" then
    old, key = "inventoryIcom", "inventoryIcon"
  else
    old, key = "frames", "image"
  end
  local image = data[old]
  if type(image) ~= "string" or data[key] ~= nil then return end
  local file = image:match("^([^:?]+)")
  if not file or file:sub(-4):lower() ~= ".png" then return end
  if file:sub(1, 1) ~= "/" then file = path:match("^.*/") .. file end
  local meta = getmetatable(data)
  if meta and meta.__nils and meta.__nils[key] then return end
  if not assets.exists(file) then return end
  data[key] = image
  jremove(data, old)
  sb.logInfo("[Asterbound Compatibility] Migrated %s to %s on %s", old, key, path)
  return data
end
