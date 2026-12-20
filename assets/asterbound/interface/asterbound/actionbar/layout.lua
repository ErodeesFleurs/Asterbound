global assert, ipairs, math, pairs, require, root, sb, UiLayout
global ActionBarLayout
ActionBarLayout = {}

require "/interface/asterbound/ui/layout.lua"

function ActionBarLayout.config(source)
  local wrapper = UiLayout.resolve(source)
  local original = assert(root.assetJson("/interface/windowconfig/actionbar.config"))
  ---@cast original JsonObject
  local bottom = root.getConfigurationPath("inventory.bottomActionBar") or false
  if bottom then
    local merged = sb.jsonMerge(original, root.assetJson("/interface/windowconfig/actionbarbottom.config"))
    ---@cast merged JsonObject
    original = merged
  end
  local layout = assert(original.paneLayout)
  ---@cast layout table
  wrapper.actionBar = original
  wrapper.bottomActionBar = bottom
  wrapper.gui = layout
  wrapper.scriptWidgetCallbacks =
    { "customClick", "customRight", "essentialClick", "pickupToActionBar", "swapCustomBar" }
  local size = { 0, 0 }
  local bodyHeight = 0
  for name, member in pairs(layout) do
    if member.type == "background" then
      local width, height, body = UiLayout.measureBackground(member)
      size[1], size[2] = math.max(size[1], width), size[2] + height
      bodyHeight = body or bodyHeight
      if bottom then
        for _, field in ipairs(UiLayout.parts) do
          local image = member[field]
          if image and image ~= "" then member[field] = image .. "?flipy" end
        end
        member.fileHeader, member.fileFooter = member.fileFooter, member.fileHeader
      end
    elseif member.type == "panefeature" and bottom then
      member.anchor = "CenterBottom"
      local offset = member.offset or { 0, 0 }
      member.offset = { offset[1], -offset[2] }
    elseif name:match("^customBar%d+[LR]$") then
      member.callback = "customClick"
      member.rightClickCallback = "customRight"
    elseif name:match("^essentialBar%d+$") then
      member.callback = "essentialClick"
    end
  end
  -- Original Pane bounds came from the background, not the child union.
  wrapper.size = wrapper.size or size
  wrapper.actionBarBodyHeight = bodyHeight
  return wrapper
end
