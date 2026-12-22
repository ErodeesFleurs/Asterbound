---@meta

--- script API
---@class script
script = {}

--- Sets the script's update delta. ---
---@param dt unsigned
function script.setUpdateDelta(dt) end

--- Skip phase modulo the current nonzero update delta before the next periodic update.
--- Does not change the delta or enable disabled updates.
---@param phase unsigned
function script.setUpdatePhase(phase) end

--- Returns the duration in seconds between periodic updates to the script.
---@return number
function script.updateDt() end

--- Calls callback once on an owner update after success, failure or cancellation.
--- Retiring the script discards pending registrations.
---@param promise RpcPromise<Json>
---@param callback fun(completed: RpcPromise<Json>)
function script.onCompletion(promise, callback) end
