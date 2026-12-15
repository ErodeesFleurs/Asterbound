---@meta

--- pane API
---@class pane
pane = {}

--- Returns the entity id of the pane's source entity. ---
---@return EntityId
function pane.sourceEntity() end

--- Closes the pane. ---
function pane.dismiss() end

--- Plays the specified sound asset, optionally looping the specified number of times or at the specified volume. ---
---@param sound string
---@param loops? number
---@param volume? number
function pane.playSound(sound, loops, volume) end

--- Stops matching pane sounds (all if omitted). Returns whether any unfinished sound was stopped.
---@param sound? string
---@return boolean
function pane.stopAllSounds(sound) end

--- Sets the window title and subtitle. ---
---@param title string
---@param subtitle string
function pane.setTitle(title, subtitle) end

--- Sets the window icon. ---
---@param image string
function pane.setTitleIcon(image) end
