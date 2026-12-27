-- Only decoded, complete references count. Never infer the field from a
-- filename in a comment, description, or another widget's configuration.
global assets, ipairs, pairs, pcall, type, patch

local function countReferences(node, remaining)
  for _, value in pairs(node) do
    if type(value) == "table" then
      countReferences(value, remaining)
    elseif remaining[value] then
      remaining[value] = remaining[value] - 1
    end
  end
end

local function fixEgg(data, edit, source)
  if data.objectName ~= "raptorpeteggs" or data.shipPetType ~= "dragonpet" then return end
  if type(data.scripts) ~= "table" then return end
  if assets.exists(edit.before) or assets.origin(edit.after) ~= source then return end
  for i, script in ipairs(data.scripts) do
    if script == edit.before then
      data.scripts[i] = edit.after
      return data
    end
  end
end

local function fixClose(data, edits)
  local close = type(data.gui) == "table" and data.gui.close
  if type(close) ~= "table" or close.type ~= "button" then return end
  for i, field in ipairs({ "base", "hover", "press" }) do
    local edit = edits[i]
    if close[field] ~= edit.before or assets.exists(edit.before) or not assets.exists(edit.after) then return end
  end
  close.base, close.hover, close.press = edits[1].after, edits[2].after, edits[3].after
  return data
end

local function hatchFrames(rule, source, count)
  local frames = rule.guards[1].path
  local dir, edit = rule.path:match("^.*/"), rule.edits[1]
  local image = dir .. edit.after:match("^[^:]+")
  if assets.origin(frames) ~= source or assets.origin(image) ~= source then return end
  local spec = assets.json(frames)
  local grid = spec.frameGrid
  if grid.dimensions[1] ~= count or grid.dimensions[2] ~= 1 or grid.begin then return end
  if type(grid.size[1]) ~= "number" or type(grid.size[2]) ~= "number" then return end
  local names = grid.names[1]
  if #names ~= count then return end
  local oldPrefix = dir .. edit.before:match("^(.*)<frame>$")
  for i = 1, count do
    -- A separately shipped image for any old frame makes this ambiguous.
    if assets.exists(oldPrefix .. (i - 1)) then return end
    local name = "default." .. (i - 1)
    if names[i] ~= name then return end
    if (spec.aliases and spec.aliases[name]) or (spec.frameList and spec.frameList[name]) then return end
  end
  local size = assets.image(image):size()
  return size[1] == grid.size[1] * count and size[2] == grid.size[2]
end

local function fixHatch(data, rule, source)
  if data.objectName ~= "brokentsaiqirfuelhatch" or type(data.orientations) ~= "table" then return end
  local edit = rule.edits[1]
  for _, orientation in ipairs(data.orientations) do
    if type(orientation) == "table" and type(orientation.imageLayers) == "table" then
      for _, layer in ipairs(orientation.imageLayers) do
        if type(layer) == "table" and layer.image == edit.before then
          local ok, image = pcall(hatchFrames, rule, source, orientation.frames)
          if not ok or not image then return end
          layer.image = edit.after
          return data
        end
      end
    end
  end
end

function patch(data, path)
  if type(data) ~= "table" then return end
  local rule = assets.json("/scripts/asterbound/compat/refs" .. path .. ".config")
  local source = assets.origin(path)
  local meta = source and assets.sourceMetadata(source)
  if not meta or meta.name ~= rule.name then return end
  local edit = rule.edits[1]
  local remaining = {}
  for _, ref in ipairs(rule.edits) do
    remaining[ref.before], remaining[ref.after] = ref.count, 0
  end
  countReferences(data, remaining)
  for _, count in pairs(remaining) do
    if count ~= 0 then return end
  end

  local key = path:lower()
  if key == "/interface/wfstation/wfstation.config" then return fixClose(data, rule.edits) end
  if key == "/objects/generic/raptoregg/dragonpetspawner.object" then return fixEgg(data, edit, source) end
  if key == "/objects/ship/brokentsaiqirfuelhatch/brokentsaiqirfuelhatch.object" then
    rule.path = path
    return fixHatch(data, rule, source)
  end
end
