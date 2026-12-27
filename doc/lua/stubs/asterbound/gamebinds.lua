---@meta

--- gameBinds API, available only to the key-bindings interface script.
---@class gameBinds
gameBinds = {}

--- Returns the configured bindings object.
---@return JsonObject
function gameBinds.get() end

--- Returns the default bindings object.
---@return JsonObject
function gameBinds.defaults() end

--- Validates and stores a complete bindings object, then refreshes key bindings.
--- Unknown actions or malformed descriptors raise and leave configuration unchanged.
---@param bindings Json
function gameBinds.set(bindings) end
