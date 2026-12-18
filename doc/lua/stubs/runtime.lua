---@meta

--- Asterbound math extensions. With no sign argument, returns the magnitude.
---@param magnitude number
---@param sign? number
---@return number
function math.copysign(magnitude, sign) end

--- Rounds halfway cases away from zero.
---@param value number
---@return number
function math.round(value) end

-- Engine globals (LuaEngine::create) and persistent script context tables.
---@type table
shared = {}
---@type table
storage = {}
---@type table
self = {}

--- Creates a JSON array or attaches the array metatable to an existing table.
---@generic T: table
---@param values? T
---@return T
function jarray(values) end

--- Creates a JSON object or attaches the object metatable to an existing table.
---@generic T: table
---@param values? T
---@return T
function jobject(values) end

---@param container table
---@param key any
function jremove(container, key) end

---@param container table
---@return integer
function jsize(container) end

---@param container table
---@param size integer
function jresize(container, size) end

-- TitleScreen installs widget callbacks under this name.
---@type widget
background = {}

-- /scripts/vec2.lua lives in the player's commercial packed.pak, not this repo.
---@class vec2
vec2 = {}
---@param a Vec2F
---@param b Vec2F|number
---@return Vec2F
function vec2.add(a, b) end
---@param a Vec2F
---@param b Vec2F|number
---@return Vec2F
function vec2.sub(a, b) end
---@param a Vec2F
---@param b Vec2F|number
---@return Vec2F
function vec2.mul(a, b) end
---@param a Vec2F
---@param b Vec2F|number
---@return Vec2F
function vec2.div(a, b) end
