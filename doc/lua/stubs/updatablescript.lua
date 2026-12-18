---@meta

--- script API
---@class script
script = {}

--- Sets the script's update delta. ---
---@param dt unsigned
function script.setUpdateDelta(dt) end

--- Returns the duration in seconds between periodic updates to the script.
---@return number
function script.updateDt() end

--- Calls callback once on an owner update after success, failure or cancellation.
--- Retiring the script discards pending registrations.
---@param promise RpcPromise<Json>
---@param callback fun(completed: RpcPromise<Json>)
function script.onCompletion(promise, callback) end
