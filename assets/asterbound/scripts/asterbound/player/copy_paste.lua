global clipboard, entity, input, interface, modules, pcall, player, root, sb, string, tonumber, world

local commands <const> = modules.commands

local function getItemName(item)
  if item.parameters and item.parameters.shortdescription then
    return item.parameters.shortdescription
  end
  local config = root.itemConfig(item.name)
  return config and config.config.shortdescription or item.name
end

local function popupError(prefix, msg)
  sb.logError("%s: %s", prefix, msg)
  msg = #msg > 80 and msg:sub(1, 80) .. "..." or msg
  local findNewLine = msg:find("\n", 1, true)
  interface.queueMessage("^#f00;error:^reset; " .. (findNewLine and msg:sub(1, findNewLine - 1) or msg), 7)
end

local function getClipboardText()
  local text = clipboard.hasText() and clipboard.getText()
  if text and text:sub(1, 1) == "{" then return text end
end

local function copyItem()
  local item = player.swapSlotItem() or player.primaryHandItem() or player.altHandItem()
  if not item then return end

  local message = "^#f00;Failed to write to clipboard^reset;"
  if clipboard.setText(sb.printJson(item, 2)) then
    message = string.format("Copied ^cyan;%s^reset; to clipboard", getItemName(item))
  end
  interface.queueMessage(message, 4, 0.5)
end

local function pasteItem()
  if not clipboard.available() then
    return interface.queueMessage("^#f00;Clipboard unavailable^reset;", 4, 0.5)
  end
  local data = getClipboardText()
  if not data then return end

  local success, result = pcall(sb.parseJson, data)
  if not success then return popupError("Error parsing clipboard item", result) end

  ---@cast result JsonObject
  local swap = player.swapSlotItem()
  if swap then
    if swap.name ~= result.name or not sb.jsonEqual(swap.parameters, result.parameters) then
      return interface.queueMessage("^#f00;Cursor is occupied^reset;", 4, 0.5)
    end
    result.count = (tonumber(result.count) or 1) + (tonumber(swap.count) or 1)
  end

  local loaded, err = pcall(player.setSwapSlotItem, result)
  if not loaded then return popupError("Error loading clipboard item", err) end
  interface.queueMessage(string.format("Pasted ^cyan;%s^reset; from clipboard", getItemName(result)), 4, 0.5)
end

local function updateClipboard()
  if entity.id() ~= world.mainPlayer() then return end
  if input.bindDown("asterbound", "editingCopyItemJson") then
    copyItem()
  end

  if input.bindDown("asterbound", "editingPasteItemJson") then
    pasteItem()
  end
end

modules.copy_paste = { update = updateClipboard }

commands.register("exportplayer", function()
  if not clipboard.available() then
    return "Clipboard unavailable"
  end
  local success, text = pcall(sb.printJson, player.save(), 2)
  if not success then return text end
  clipboard.setText(text)
  return "Exported player to clipboard"
end)

commands.register("importplayer", function()
  local data = getClipboardText()
  if not data then return "Clipboard does not contain JSON" end

  local success, result = pcall(sb.parseJson, data)
  if not success then return "Error parsing player: " .. result end

  local loaded, err = pcall(player.load, result)
  if not loaded then return "Error loading player: " .. err end
  return "Loaded player from clipboard"
end)
