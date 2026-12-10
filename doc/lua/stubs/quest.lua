---@meta

--- quest API
---@class quest
quest = {}

--- Returns the current state of the quest. Possible states: * "New" * "Offer" * "Active" * "Complete" * "Failed" ---
---@return string
function quest.state() end

--- Immediately completes the quest. ---
function quest.complete() end

--- Immediately fails the quest. ---
function quest.fail() end

--- Abandons the quest without showing the failure dialog. ---
function quest.abandon() end

--- Declines the current quest offer and invokes the `questDecline` hook. ---
function quest.decline() end

--- Cancels the current quest offer and invokes the `questCancel` hook. ---
function quest.cancel() end

--- Returns whether this quest is the player's current quest. ---
---@return boolean
function quest.isCurrent() end

--- Returns no values; the script environment is already available as `_ENV`. ---
function quest.context() end

--- Sets whether the quest can be turned in. ---
---@param turnIn boolean
function quest.setCanTurnIn(turnIn) end

--- Returns the quest id. ---
---@return string
function quest.questId() end

--- Returns the ID of the template used to make this quest. ---
---@return string
function quest.templateId() end

--- Returns the seed used to generate the quest. ---
---@return uint64_t
function quest.seed() end

--- Returns the quest descriptor including parameters. ---
---@return Json
function quest.questDescriptor() end

--- Returns the quest arc descriptor. ---
---@return Json
function quest.questArcDescriptor() end

--- Returns the quest arc position. (?) ---
---@return Vec2F
function quest.questArcPosition() end

--- Returns the world id for the quest arc. ---
---@return string
function quest.worldId() end

--- Sets or clears the world id for the quest arc. ---
---@param worldId? string
function quest.setWorldId(worldId) end

--- Returns the server uuid for the quest. ---
---@return string
function quest.serverUuid() end

--- Sets the server uuid for the quest. ---
---@param serverUuid string
function quest.setServerUuid(serverUuid) end

--- Returns the quest arc's system location, or `nil` when none is set. ---
---@return Json?
function quest.location() end

--- Sets or clears the quest arc's system location. ---
---@param location? Json
function quest.setLocation(location) end

--- Returns all quest parameters. ---
---@return QuestParameters
function quest.parameters() end

--- Sets a quest parameter. ---
---@param name string
---@param value Json
function quest.setParameter(name, value) end

--- Set a list of quest parameters to use as custom indicators. Example: ``` -- define indicators local entityIndicator = { type = "entity", uniqueId = "techscientist" } local itemIndicator = { type = "item", item = "perfectlygenericitem" } local itemTagIndicator = { type = "itemTag", tag = "weapon" } local itemListIndicator = { type = "itemList", items = [ "perfectlygenericitem", "standingturret" ] } local monsterTypeIndicator = { type = "monsterType", typeName = "peblit" } -- set quest parameters for the indicators quest.setParameter("entity", entityIndicator) quest.setParameter("item", itemIndicator) quest.setParameter("itemTag", itemTagIndicator) quest.setParameter("itemList", itemListIndicator) quest.setParameter("monsterType", monsterTypeIndicator) -- add the set quest parameters to the indicators list quest.setIndicators({"entity", "item", "itemTag", "itemList", "monsterType"}) ``` ---
---@param indicators String[]
function quest.setIndicators(indicators) end

--- Set the objectives for the quest tracker. Objectives are in the format {text, completed} Example: ```lua quest.setObjectiveList({ {"Gather 4 cotton", true}, {"Eat 2 cotton", false} }) ``` ---
---@param objectives JsonArray
function quest.setObjectiveList(objectives) end

--- Sets the progress amount of the quest tracker progress bar. Set nil to hide. Progress is from 0.0 to 1.0. ---
---@param progress number
function quest.setProgress(progress) end

--- Set the angle of the quest tracker compass. Setting nil hides the compass. ---
---@param angle number
function quest.setCompassDirection(angle) end

--- Sets the title of the quest in the quest log. ---
---@param title string
function quest.setTitle(title) end

--- Set the text for the quest in the quest log. ---
---@param text string
function quest.setText(text) end

--- Sets the text shown in the completion window when the quest is completed. ---
---@param completionText string
function quest.setCompletionText(completionText) end

--- Sets the text shown in the completion window when the quest is failed. ---
---@param failureText string
function quest.setFailureText(failureText) end

--- Sets a portrait to a list of drawables. ---
---@param portraitName string
---@param portrait JsonArray
function quest.setPortrait(portraitName, portrait) end

--- Sets a portrait title. ---
---@param portraitName string
---@param title string
function quest.setPortraitTitle(portraitName, title) end

--- Add an item to the reward pool.
---@param reward ItemDescriptorInput
function quest.addReward(reward) end
