function patch(object, _path)
  if object.lightType ~= nil or object.pointLight == true then return end
  if not (object.lightColor or object.lightColors) then return end
  object.lightType = "PointAsSpread"
  return object
end
