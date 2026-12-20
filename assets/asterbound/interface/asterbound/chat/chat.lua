-- Chat is an ordinary Lua-managed Pane using Canvas and the native text editor.
-- Messages stay raw; wrapping/portrait layout is cached independently of storage.
global assert, ipairs, pairs, math, table, utf8
global root, config, widget, pane, client, storage, jarray, player, chat, sb
global init, uninit, inputChanged, hasFocus, currentChat, setCurrentChat
global startChat, startCommand, clearCurrentChat, stopChat, sendMode
global addHistory, incrementIndex, decrementIndex, addMessages, receiveMessages, clear
global visible, layoutHeight, scrollUp, scrollDown, scrollBottom
global onAction, onPointerCancel, onPointer, onInput, update, render

local state, chrome, log, inputPaint, layouts, images
---@type JsonObject
local appearance
---@type TextStyle
local style
---@type TextStyle
local inputStyle
---@type table
local tabs
local elapsed, lastAlpha, lastCursor, editor, restoring, party, dragging, hover, clientStorage
local chromeDirty, logDirty, inputDirty
local scale, totalHeight, messageLimit, messageStyle, paintStyle, colors
local widths, measuredBytes, selectionLeft, selectionRight
local origin <const> = { position = { 0, 0 } }
local tint <const> = { 255, 255, 255, 255 }
local inactive <const> = { 128, 128, 128, 255 }
local disabled <const> = { 50, 50, 50, 255 }
local inputPosition <const> = { position = { 0, 1 }, horizontalAnchor = "left", verticalAnchor = "bottom" }
local labelPosition <const> = { position = { 24, 13 }, horizontalAnchor = "left", verticalAnchor = "bottom" }

local function copy(t)
  local result = {}
  for k, v in pairs(t) do
    result[k] = v
  end
  return result
end

local function prefix(text, count)
  return text:sub(1, (utf8.offset(text, count + 1) or (#text + 1)) - 1)
end

function hasFocus()
  return widget.hasFocus("input") == true
end

local function syncEditor(focused)
  local nextEditor = assert(widget.getTextEditorState("input"))
  if not editor or editor.displayText ~= nextEditor.displayText then
    widths = nil
    selectionLeft, selectionRight = nil, nil
    inputDirty = true
  elseif editor.cursor ~= nextEditor.cursor or editor.anchor ~= nextEditor.anchor then
    if editor.selectionStart ~= nextEditor.selectionStart then selectionLeft = nil end
    if editor.selectionEnd ~= nextEditor.selectionEnd then selectionRight = nil end
    inputDirty = true
  elseif editor.cursorOffset ~= nextEditor.cursorOffset then
    inputDirty = true
  elseif editor.text == nextEditor.text and state.focused == focused then
    return
  end
  editor = nextEditor
  state.input, state.cursor, state.anchor = editor.text, editor.cursor, editor.anchor
  state.focused = focused
end

local function wake()
  state.age = 0
end

local function inParty()
  local members = player and player.teamMembers()
  return members and #members > 0 or false
end

local function bodyHeight()
  return state.expanded and appearance.expandedBodyHeight or appearance.bodyHeight
end

local function resize()
  widget.setSize("log", { 262, bodyHeight() + 2 })
  widget.setSize("chrome", { 290, bodyHeight() + 28 })
  pane.setSize({ 290, bodyHeight() + 28 })
  chromeDirty, logDirty = true, true
end

function init()
  local original = assert(root.assetJson("/interface/chat/chat.config"))
  ---@cast original JsonObject
  appearance = original.config
  ---@cast appearance JsonObject
  style = copy(appearance.textStyle or {})
  ---@cast style TextStyle
  style.fontSize = style.fontSize or 8
  style.lineSpacing = appearance.lineHeight or 1
  messageStyle = copy(style)
  messageStyle.color = tint
  messageLimit = math.max(0, math.floor(appearance.chatHistoryLimit))
  colors = assert(config.getParameter("chatColors"))
  ---@cast colors table
  local styleValue = assert(root.assetJson("/interface.config:textBoxTextStyle"))
  ---@cast styleValue TextStyle
  inputStyle = styleValue
  inputStyle.fontSize = 8
  local nativeColor = config.getParameter("gui.input.color")
  ---@cast nativeColor Color
  inputStyle.color = nativeColor
  paintStyle = copy(inputStyle)
  paintStyle.color = colors.input
  tabs = original.gui.filterGroup.buttons
  ---@cast tabs table
  for _, tab in ipairs(tabs) do
    tab.labelPosition =
      { position = { tab.position[1] + 20, tab.position[2] + 4 }, horizontalAnchor = "mid", verticalAnchor = "mid" }
  end
  local imageNames <const> =
    { "header", "body", "footer", "chat", "up", "upOver", "down", "downOver", "bottom", "bottomOver", "atbottom" }
  images = table.create(0, #imageNames)
  for _, name in ipairs(imageNames) do
    local path = "/interface/chat/" .. name .. ".png"
    images[name] = { path = path, size = root.imageSize(path) }
  end
  clientStorage = client.storage("chatHistory")
  state = storage
  state.messages = state.messages or jarray()
  -- Unversioned pane checkpoints stored the newest received message first.
  -- Input history is separate PlayerStorage metadata and keeps its old order.
  if not state.messageOrderVersion then
    local messages = state.messages
    for first = 1, #messages // 2 do
      local last = #messages - first + 1
      messages[first], messages[last] = messages[last], messages[first]
    end
    state.messageOrderVersion = 1
  end
  state.history = state.history or clientStorage.get(jarray())
  state.tab = state.tab or 1
  state.scroll = state.scroll or 0
  state.historyIndex = state.historyIndex or 0
  state.draft = state.draft or ""
  state.age = state.age or 0
  state.expanded = state.expanded or false
  layouts, totalHeight, scale = {}, nil, pane.scale()
  chrome = widget.bindCanvas("chrome")
  log = widget.bindCanvas("log")
  inputPaint = widget.bindCanvas("inputPaint")
  restoring = true
  widget.setTextEditorRendering("input", false)
  widget.setTextStyle("input", inputStyle)
  widget.setText("input", state.input or "")
  widget.setTextSelection("input", state.anchor or 0, state.cursor or 0)
  if state.focused then
    widget.focus("input")
  else
    widget.blur("input")
  end
  restoring = false
  elapsed, lastAlpha, lastCursor = 0, -1, false
  editor, dragging, hover = nil, nil, nil
  syncEditor(hasFocus())
  party = inParty()
  resize()
end

function uninit()
  if state and not restoring then syncEditor(hasFocus()) end
end

function inputChanged()
  if restoring or not state then return end
  wake()
  syncEditor(hasFocus())
end

function currentChat()
  return widget.getText("input")
end

function setCurrentChat(text, moveCursor)
  local cursor = not moveCursor and widget.getCursorPosition("input")
  restoring = true
  widget.setText("input", text)
  -- The native editor clamps to the accepted text, including rejected writes.
  widget.setCursorPosition("input", cursor or assert(utf8.len(widget.getText("input"))))
  restoring = false
  syncEditor(hasFocus())
  return editor.text == text
end

function startChat()
  pane.show()
  widget.focus("input")
  wake()
  syncEditor(hasFocus())
end

function startCommand()
  setCurrentChat("/", true)
  startChat()
end

function clearCurrentChat()
  state.historyIndex = 0
  state.draft = ""
  return setCurrentChat("", true)
end

function stopChat()
  widget.blur("input")
  clearCurrentChat()
  wake()
end

function sendMode()
  return tabs[state.tab].data.sendMode or "Broadcast"
end

function addHistory(text)
  if text == "" then return end
  local history = state.history
  ---@cast history any[]
  if history[1] ~= text then
    table.insert(history, 1, text)
    while #history > appearance.chatHistoryLimit do
      table.remove(history)
    end
    clientStorage.set(history)
  end
  state.historyIndex = 0
  wake()
end

function incrementIndex()
  if #state.history == 0 then return end
  if state.historyIndex == 0 then state.draft = currentChat() end
  state.historyIndex = math.min(#state.history, state.historyIndex + 1)
  setCurrentChat(state.history[state.historyIndex], true)
  wake()
end

function decrementIndex()
  state.historyIndex = math.max(0, state.historyIndex - 1)
  setCurrentChat(state.historyIndex == 0 and state.draft or state.history[state.historyIndex], true)
  wake()
end

function addMessages(messages, showPane)
  local received = state.messages
  local size, incoming = #received, #messages
  local append = math.min(incoming, messageLimit)
  local keep = math.min(size, messageLimit - append)
  if keep < size then
    for i = 1, size - keep do
      layouts[received[i]] = nil
    end
    table.move(received, size - keep + 1, size, 1)
  end
  -- Compact once per batch; an oversized batch never enters the log in full.
  table.move(messages, incoming - append + 1, incoming, keep + 1, received)
  for i = keep + append + 1, size do
    received[i] = nil
  end
  if showPane ~= false then wake() end
  if append > 0 or keep < size then
    totalHeight, logDirty = nil, true
  end
end

function receiveMessages(event)
  addMessages(event.messages, event.showPane)
end

local function setScroll(value)
  if state.scroll == value then return end
  if state.scroll == 0 or value == 0 then chromeDirty = true end
  state.scroll, logDirty = value, true
end

local function selectTab(index)
  if state.tab ~= index then
    state.tab, totalHeight = index, nil
    chromeDirty, logDirty = true, true
  end
  setScroll(0)
end

function clear(count)
  count = math.min(count or #state.messages, #state.messages)
  for i = #state.messages, #state.messages - count + 1, -1 do
    layouts[state.messages[i]] = nil
    state.messages[i] = nil
  end
  setScroll(0)
  if count > 0 then
    totalHeight, logDirty = nil, true
  end
end

local function opacity(focused)
  if focused or state.age <= appearance.visTime then return 1 end
  return math.max(0, math.min(1, 1 - (state.age - appearance.visTime) / appearance.fadeRate))
end

function visible()
  if state.age <= appearance.visTime then return 1 end
  return opacity(hasFocus())
end

function layoutHeight()
  return visible() > 0.1 and (bodyHeight() + 28) or 0
end

local function filtered(message)
  local filter = tabs[state.tab].data.filter
  if #filter == 0 then return true end
  for _, mode in ipairs(filter) do
    if mode == message.context.mode then return true end
  end
  return false
end

local function messageLayout(message)
  if layouts[message] then return layouts[message] end
  local text = message.text
  if message.fromNick and not message.portrait then
    text = sb.formatTags(appearance.chatFormatString, { fromNick = message.fromNick, text = text })
  end
  local mode = message.context.mode
  local colorKey = mode:sub(1, 1):lower() .. mode:sub(2)
  text = (appearance.colors[colorKey] or "^reset;") .. "^set;" .. text
  local x = message.portrait and appearance.portraitTextOffset[1] or 0
  local bounds = log:measureText(
    text,
    { position = { x, 0 }, horizontalAnchor = "left", verticalAnchor = "bottom", wrapWidth = 260 - x },
    style
  )
  local height = bounds[4] - bounds[2] + (style.lineSpacing - 1) * style.fontSize
  local portraitSize
  if message.portrait then
    portraitSize = root.imageSize(appearance.portraitBackground)
    height = math.max(height, portraitSize[2] + appearance.portraitVerticalMargin)
  end
  local layout = { text = text, height = math.ceil(height), x = x, portraitSize = portraitSize }
  layouts[message] = layout
  return layout
end

local function scrollBy(amount)
  if not totalHeight then
    local total = 0
    for _, message in ipairs(state.messages) do
      if filtered(message) then total = total + messageLayout(message).height end
    end
    totalHeight = total
  end
  setScroll(math.max(0, math.min(math.max(0, totalHeight - style.fontSize), state.scroll + amount)))
  wake()
end

function scrollUp() scrollBy(style.fontSize * style.lineSpacing) end
function scrollDown() scrollBy(-style.fontSize * style.lineSpacing) end
function scrollBottom()
  setScroll(0)
  wake()
end

function onAction(action, pressed, event)
  if not pressed then return false end
  if not hasFocus() then
    if event and event.keyboardCaptured then return false end
    if action == "begin" then
      startChat()
      return true
    end
    if action == "command" then
      startCommand()
      return true
    end
    return false
  end
  if action == "send" then
    local text = currentChat()
    if text ~= "" then
      if text:sub(1, 1) == "/" then
        for _, result in ipairs(chat.command(text)) do
          chat.addMessage(result)
        end
      else
        chat.send(text, sendMode())
      end
      addHistory(text)
    end
    stopChat()
  elseif action == "stop" then
    stopChat()
  elseif action == "previous" then
    incrementIndex()
  elseif action == "next" then
    decrementIndex()
  elseif action == "pageUp" then
    scrollUp()
  elseif action == "pageDown" then
    scrollDown()
  else
    return false
  end
  return true
end

local function cursorAt(x)
  local target = x - 44 + math.max(0, editor.cursorOffset - 241)
  local text = editor.displayText
  if not widths then
    widths, measuredBytes = {}, 0
  end
  -- A completed rich-text command can shrink the prefix. Keep the first
  -- increase in distance as the stopping point, accepting every equal tie.
  local best, distance = 0, math.abs(target)
  while true do
    local i = best + 1
    local width = widths[i]
    if not width then
      if measuredBytes == #text then break end
      measuredBytes = (utf8.offset(text, 2, measuredBytes + 1) or (#text + 1)) - 1
      local bounds = chrome:measureText(text:sub(1, measuredBytes), origin, inputStyle)
      width = bounds[3] - bounds[1]
      widths[i] = width
    end
    local nextDistance = math.abs(width - target)
    if nextDistance > distance then break end
    best, distance = i, nextDistance
  end
  return best
end

local function hoveredButton(x, y)
  if x < 4 or x >= 20 then return end
  local top = bodyHeight() + 25
  if y >= top - images.up.size[2] and y < top then return "up" end
  if y >= 22 and y < 22 + images.down.size[2] then return "down" end
  if y >= 1 and y < 1 + images.bottom.size[2] then return "bottom" end
end

function onPointerCancel()
  dragging = nil
  if hover then
    hover, chromeDirty = nil, true
  end
end

function onPointer(event)
  local p = event.position
  if not p then return false end
  if event.type == "buttonUp" then
    local wasDragging = dragging ~= nil
    dragging = nil
    return wasDragging
  end
  if dragging and event.type == "move" then
    widget.setTextSelection("input", dragging, cursorAt(p[1]))
    syncEditor(hasFocus())
    return true
  end
  local x, y = p[1], p[2]
  local inChat = x >= 0 and x < 290 and y >= 0 and y < bodyHeight() + 28
  if not inChat or visible() == 0 then
    if hover then
      hover, chromeDirty = nil, true
    end
    return false
  end
  local button = hoveredButton(x, y)
  if hover ~= button then
    hover, chromeDirty = button, true
  end
  wake()
  if event.type == "wheel" then
    scrollBy(event.direction * style.fontSize * style.lineSpacing)
    return true
  end
  if event.type ~= "buttonDown" or event.button ~= 0 then return false end
  if x >= 20 and y >= 10 and y < 24 then
    startChat()
    local cursor = cursorAt(x)
    dragging = cursor
    widget.setTextSelection("input", cursor, cursor)
    syncEditor(state.focused)
  elseif y < 10 and x >= 20 then
    for index, tab in ipairs(tabs) do
      if x >= tab.position[1] and x < tab.position[1] + 40 then
        if tab.data.sendMode ~= "Party" or party then selectTab(index) end
        break
      end
    end
  elseif x < 20 then
    if y < 22 then
      scrollBottom()
    elseif y >= bodyHeight() + 20 then
      scrollUp()
    else
      scrollDown()
    end
  elseif y >= 25 then
    state.expanded = not state.expanded
    resize()
  else
    return false
  end
  return true
end

function onInput(event)
  return onPointer(event)
end

function update(dt)
  elapsed = elapsed + dt
  local focused = hasFocus()
  state.age = focused and 0 or state.age + dt
  local nextParty = inParty()
  if nextParty ~= party then
    party, chromeDirty = nextParty, true
    if not party and sendMode() == "Party" then selectTab(1) end
  end
  local nextScale = pane.scale()
  if nextScale ~= scale then
    scale, layouts, totalHeight = nextScale, {}, nil
    widths, selectionLeft, selectionRight = nil, nil, nil
    logDirty, inputDirty = true, true
  end
  -- Native key repeat and selection changes do not always call inputChanged.
  -- An unfocused, empty editor has no movable selection; writes notify us.
  if focused or state.focused or editor.text ~= "" then syncEditor(focused) end
end

local function image(name, position, color)
  chrome:drawImage(images[name].path, position, 1, color)
end

local function drawChrome(alpha)
  chrome:clear()
  local h = bodyHeight() + 28
  image("footer", { 0, 0 }, tint)
  chrome:drawTiledImage(
    images.body.path,
    { 0, 0 },
    { 0, images.footer.size[2], 290, h - images.header.size[2] },
    1,
    tint
  )
  image("header", { 0, h - images.header.size[2] }, tint)
  image("chat", { 20, 10 }, tint)
  local upY = bodyHeight() + 25 - images.up.size[2]
  image(hover == "up" and "upOver" or "up", { 4, upY }, tint)
  image(hover == "down" and "downOver" or "down", { 4, 22 }, tint)
  local bottomImage = state.scroll == 0 and "bottom" or "atbottom"
  image(hover == "bottom" and "bottomOver" or bottomImage, { 4, 1 }, tint)
  inactive[4], disabled[4], colors.label[4] = alpha, alpha, alpha
  for index, tab in ipairs(tabs) do
    chrome:drawImage(index == state.tab and tab.baseImageChecked or tab.baseImage, tab.position, 1, tint)
    local color = index == state.tab and tint or inactive
    if tab.data.sendMode == "Party" and not party then color = disabled end
    chrome:drawText(tab.text, tab.labelPosition, 8, color)
  end
  chrome:drawText("Say:", labelPosition, 8, colors.label)
end

local function drawInput(alpha, cursor)
  inputPaint:clear()
  local x = -math.max(0, editor.cursorOffset - 241)
  if editor.selectionStart ~= editor.selectionEnd then
    selectionLeft = selectionLeft
      or chrome:measureText(prefix(editor.displayText, editor.selectionStart), origin, inputStyle)[3]
    selectionRight = selectionRight
      or chrome:measureText(prefix(editor.displayText, editor.selectionEnd), origin, inputStyle)[3]
    local left, right = math.max(0, x + selectionLeft), math.min(242, x + selectionRight)
    if right > left then inputPaint:drawRect({ left, 0, right, 10 }, { 70, 100, 140, math.floor(alpha * 0.7) }) end
  end
  colors.input[4], inputPosition.position[1] = alpha, x
  inputPaint:drawText(editor.displayText, inputPosition, paintStyle)
  if cursor then
    local caret = math.min(241, editor.cursorOffset)
    colors.cursor[4] = alpha
    inputPaint:drawRect({ caret, 0, caret + 1, 9 }, colors.cursor)
  end
end

local function drawLog()
  log:clear()
  local y = 1 - state.scroll
  for i = #state.messages, 1, -1 do
    local message = state.messages[i]
    if filtered(message) then
      local layout = messageLayout(message)
      if y + layout.height > 0 then
        if y > bodyHeight() + 2 then break end
        local position = { layout.x + 1, y }
        local anchor = "bottom"
        if message.portrait then
          local imageY = y + math.floor(layout.height / 2) - math.floor(layout.portraitSize[2] / 2)
          log:drawImage(appearance.portraitBackground, { 1, imageY }, 1, tint)
          log:drawImage(
            message.portrait,
            { 1 + appearance.portraitImageOffset[1], imageY + appearance.portraitImageOffset[2] },
            appearance.portraitScale,
            tint
          )
          position[2] = y + math.floor(layout.height / 2) + appearance.portraitTextOffset[2]
          anchor = "mid"
        end
        log:drawText(
          layout.text,
          { position = position, horizontalAnchor = "left", verticalAnchor = anchor, wrapWidth = 260 - layout.x },
          messageStyle
        )
      end
      y = y + layout.height
    end
  end
end

function render()
  local focused = hasFocus()
  local alpha = math.floor(opacity(focused) * 255)
  local cursor = focused and elapsed % 1 < 0.5
  local faded = alpha ~= lastAlpha
  if alpha == 0 then
    if faded then
      chrome:clear()
      log:clear()
      inputPaint:clear()
    end
  else
    if faded then tint[4] = alpha end
    if faded or chromeDirty then drawChrome(alpha) end
    if faded or logDirty then drawLog() end
    if faded or inputDirty or cursor ~= lastCursor then drawInput(alpha, cursor) end
  end
  chromeDirty, logDirty, inputDirty = false, false, false
  lastAlpha, lastCursor = alpha, cursor
end
