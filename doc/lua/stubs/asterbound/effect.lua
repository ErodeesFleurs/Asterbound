---@meta

--- effect API

--- Returns the effect asset name associated with the unique effect instance. ---
---@return string
function effect.name() end

--- Sets the remaining duration of the effect to **duration** seconds when the duration is tracked. ---
--- Overflow is bounded to a finite timer; NaN leaves the timer unchanged.
---@param duration number
function effect.setDuration(duration) end

--- Toggles whether this effect suppresses tool usage for the entity it is applied to. ---
---@param suppressed boolean
function effect.setToolUsageSuppressed(suppressed) end
