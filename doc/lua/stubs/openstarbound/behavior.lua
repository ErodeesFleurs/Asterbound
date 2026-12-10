---@meta

--- behavior API
---@class behavior
behavior = {}

--- Builds a behavior tree and returns its state userdata.
--- `config` is a tree name or an inline tree configuration; `parameters` overrides its parameters;
--- `context` is the environment behavior scripts run in, usually `_ENV`.
---@param config Json
---@param parameters JsonObject
---@param context LuaTable
---@param blackboard? Blackboard
---@return BehaviorState
function behavior.behavior(config, parameters, context, blackboard) end
