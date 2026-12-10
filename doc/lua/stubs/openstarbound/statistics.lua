---@meta

--- statistics API
---@class statistics
statistics = {}

--- Sets the named statistic to `value` and records `type` as its classification.
--- Achievements registered for the stat are queued for checking.
---@param name string
---@param type string
---@param value Json
function statistics.setStat(name, type, value) end

--- Returns the stored value for `name`, or `default` when the stat does not exist.
---@param name string
---@param default Json
---@return Json
function statistics.stat(name, default) end

--- Returns the classification string stored with the stat, or `nil` when it does not exist.
---@param name string
---@return string?
function statistics.statType(name) end

--- Returns whether the named achievement has already been unlocked.
---@param name string
---@return boolean
function statistics.achievementUnlocked(name) end

--- Runs the achievement's scripts and returns whether it is unlocked.
--- Unknown names and a recursive check of the same achievement raise or return false.
---@param name string
---@return boolean
function statistics.checkAchievement(name) end

--- Unlocks the named achievement and queues the platform unlock when available.
---@param name string
function statistics.unlockAchievement(name) end
