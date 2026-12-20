global assert, ipairs, math, pairs, root, type
global UiLayout
UiLayout = { parts = { "fileHeader", "fileBody", "fileFooter" } }

function UiLayout.resolve(source)
  if type(source) == "string" then return assert(root.assetJson(source)) end
  return source
end

function UiLayout.measureBackground(member)
  local width, height, body = 0, 0, nil
  for _, field in ipairs(UiLayout.parts) do
    local image = member[field]
    if image and image ~= "" then
      local size = root.imageSize(image)
      width, height = math.max(width, size[1]), height + size[2]
      if field == "fileBody" then body = size[2] end
    end
  end
  return width, height, body
end

-- Legacy panes center and hit-test against the background alone. Authored
-- controls may deliberately extend beyond it, even far outside the pane.
function UiLayout.backgroundSize(layout)
  local width, height = 0, 0
  for _, member in pairs(layout) do
    if member.type == "background" then
      width, height = UiLayout.measureBackground(member)
    end
  end
  return { width, height }
end

function UiLayout.withBackgroundSize(source)
  local config = UiLayout.resolve(source)
  if not config.size then
    config.size = UiLayout.backgroundSize(UiLayout.resolve(config.gui))
  end
  return config
end
