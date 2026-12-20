-- The mod's textbox owns Enter (including Shift+Enter), Escape and history.
-- Its old startCommand cleared the separate native editor via chat.setInput;
-- on Asterbound that would clear the slash from this same editor.
global self, pane, addMessages
global onAction, receiveMessages, currentChat, setCurrentChat, clear, layoutHeight

function onAction(action, pressed, event)
  if not pressed or event.keyboardCaptured or (action ~= "begin" and action ~= "command") then return false end
  pane.show()
  if action == "command" then self.customChat:setText("/") end
  self.customChat:focusInput()
  return true
end

function receiveMessages(event)
  local keepHidden = not event.showPane and not pane.isVisible()
  addMessages(event.messages, event.showPane)
  -- SCC's auto-hide plugin may show the pane while processing the batch.
  if keepHidden then pane.hide() end
end

function currentChat()
  return self.customChat:getText()
end

function setCurrentChat(text, moveCursor)
  local editor = self.customChat.textBox
  local cursor = not moveCursor and editor:getCursorPos()
  editor:setText(text)
  if cursor then editor:setCursorPos(cursor) end
  return editor:getText() == text
end

function clear(count)
  local chat = self.customChat
  local messages = chat:getMessages()
  if not count or count >= #messages then
    chat.lineOffset = 0
    chat:clearHistory()
  elseif count > 0 then
    for i = #messages, #messages - count + 1, -1 do
      messages[i] = nil
    end
    chat:resetCanvasOffset()
  end
end

function layoutHeight()
  return pane.getSize()[2]
end
