---@meta

--- input API
---@class input
input = {}

--- If this bind was pressed this frame, returns how many times it has been pressed. Returns `nil` otherwise. ---
---@param categoryId string
---@param bindId string
---@return unsigned?
function input.bindDown(categoryId, bindId) end

--- Returns `true` if this bind is currently held. ---
---@param categoryId string
---@param bindId string
---@return boolean
function input.bindHeld(categoryId, bindId) end

--- Alias of input.bindHeld. ---
---@param categoryId string
---@param bindId string
---@return boolean
function input.bind(categoryId, bindId) end

--- If this bind was released this frame, returns how many times it has been released. Returns `nil` otherwise. ---
---@param categoryId string
---@param bindId string
---@return unsigned?
function input.bindUp(categoryId, bindId) end

--- If this key was pressed this frame, returns how many times it has been pressed. Returns `nil` otherwise or if the specified modifier keys are not held. ---
---@param keyName string
---@param modNames? StringList
---@return unsigned?
function input.keyDown(keyName, modNames) end

--- Returns true if the specified key is held. ---
---@param keyName string
---@return boolean
function input.keyHeld(keyName) end

--- Same as `input.keyHeld`. ---
---@param keyName string
---@return boolean
function input.key(keyName) end

--- If this key was released this frame, returns how many times it has been released. Returns `nil` otherwise. ---
---@param keyName string
---@return unsigned?
function input.keyUp(keyName) end

--- If this mouse button was pressed this frame, returns the positions of the presses. Returns `nil` otherwise. ---
---@param buttonName string
---@return Vec2F[]?
function input.mouseDown(buttonName) end

--- Returns true if the specified mouse button is held. ---
---@param buttonName string
---@return boolean
function input.mouseHeld(buttonName) end

--- Same as `input.mouseHeld`. ---
---@param buttonName string
---@return boolean
function input.mouse(buttonName) end

--- If this mouse button was released this frame, returns the positions of the releases. Returns `nil` otherwise. ---
---@param buttonName string
---@return Vec2F[]?
function input.mouseUp(buttonName) end

--- Resets this bind to its default keys. ---
---@param categoryId string
---@param bindId string
function input.resetBinds(categoryId, bindId) end

--- Sets this bind to the specified keys. ---
---@param categoryId string
---@param bindId string
---@param binds Json
function input.setBinds(categoryId, bindId, binds) end

--- Returns the default keys for this bind. ---
---@param categoryId string
---@param bindId string
---@return JsonArray
function input.getDefaultBinds(categoryId, bindId) end

--- Returns the keys for this bind. ---
---@param categoryId string
---@param bindId string
---@return JsonArray
function input.getBinds(categoryId, bindId) end

--- Returns all input events for this frame. ---
---@return {type: string, data: JsonObject, processed: boolean}[]
function input.events() end

--- Returns the mouse position in pixels relative to the bottom left of the screen. ---
---@return Vec2F
function input.mousePosition() end

--- Returns the amount of binds currently held with the given tag.
---@param tagName string
---@return unsigned
function input.getTag(tagName) end
