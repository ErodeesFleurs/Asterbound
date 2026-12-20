-- Acknowledgment belongs to the native quest; presentation and modal priority
-- belong to Lua. The request/config survive controller and pane script reloads.
global require, interface, player, root, assert, UiLayout
global QuestDialogs
QuestDialogs = {}

require "/interface/asterbound/ui/layout.lua"

local dialogPriority <const> = { "preview", "failed", "complete", "offer" }

function QuestDialogs.update(manager)
  if
    not manager.state.session.hasPlayer
    or not manager.state.session.inWorld
    or interface.paneLayerOccupied("ModalWindow")
  then
    return
  end
  local request = player.nextQuestDialog(dialogPriority)
  if not request then return end
  local defaults = assert(root.assetJson("/quests/quests.config:defaultGuiConfigs"))
  ---@cast defaults JsonObject
  local key = request.kind == "offer" and (#request.objectivePortrait > 0 and "newQuestPortrait" or "newQuest")
    or (request.kind == "complete" and "questComplete" or "questFailed")
  local source = assert(root.assetJson(request.guiConfig or defaults[key]))
  ---@cast source JsonObject
  local config = {
    scripts = { "/interface/asterbound/questdialogs/questdialog.lua" },
    scriptWidgetCallbacks = { "close", "btnDecline", "btnAccept" },
    gui = source.paneLayout,
    size = UiLayout.backgroundSize(source.paneLayout),
    onShowSound = source.onShowSound,
    questDialog = request,
  }
  manager:register("QuestDialog", { config = config, layer = "ModalWindow", scope = "world" })
  if manager:open("QuestDialog") then
    if not player.acknowledgeQuestDialog(request.token) then
      manager:close("QuestDialog")
    end
  end
end
