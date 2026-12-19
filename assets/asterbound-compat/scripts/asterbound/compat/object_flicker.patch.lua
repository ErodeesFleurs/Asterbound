local function repairVariance(object, path, key)
  local value = object[key]
  if type(value) ~= "number" or value >= 0 then return false end
  object[key] = 0
  sb.logWarn("[Asterbound Compatibility] Clamped %s=%s to 0 on %s", key, value, path)
  return true
end

function patch(object, path)
  if type(object) ~= "table" or type(object.flickerPeriod) ~= "number" then return end
  -- Presence of the period enables flicker. Leave the steady light and all
  -- inactive parameters alone rather than inventing a replacement period.
  if object.flickerPeriod <= 0 then
    sb.logWarn("[Asterbound Compatibility] Disabled flickerPeriod=%s on %s", object.flickerPeriod, path)
    jremove(object, "flickerPeriod")
    return object
  end

  local periodChanged = repairVariance(object, path, "flickerPeriodVariance")
  local intensityChanged = repairVariance(object, path, "flickerIntensityVariance")
  if periodChanged or intensityChanged then return object end
end
