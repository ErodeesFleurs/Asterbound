global require, assert, ipairs, root, storage, interface
global UiManager, UiLayout, ActionBarLayout, QuestDialogs, CodexUnread
global init, enqueue, dispatch, open, toggle, input, flush, pauseRequested
global cursorOverride, update, suspend, shutdown

require "/interface/asterbound/ui/manager.lua"
require "/interface/asterbound/codex/unread.lua"
require "/interface/asterbound/questdialogs/pending.lua"
require "/interface/asterbound/ui/layout.lua"
require "/interface/asterbound/actionbar/layout.lua"

local manager

function init()
  local definitions = assert(root.assetJson("/interface.config:panes"))
  ---@cast definitions table<string, any>
  for _, id in ipairs({ "EscapeDialog", "TeamInvite", "TeamInvitation", "TeamMemberMenu" }) do
    local definition = definitions[id]
    if definition then definition.config = UiLayout.withBackgroundSize(definition.config) end
  end
  if definitions.ActionBar then
    definitions.ActionBar.config = ActionBarLayout.config(definitions.ActionBar.config)
  end
  manager = UiManager.new(storage, definitions, interface.session())
  manager:restore()
end

function enqueue(id, event, payload)
  manager:enqueue(id, event, payload)
end

function dispatch(id, method, arguments)
  return manager:dispatch(id, method, arguments)
end

function open(id)
  manager:flush()
  return manager:open(id)
end

function toggle(id)
  manager:flush()
  return manager:toggle(id)
end

function input(event)
  return manager:input(event)
end

function flush()
  manager:flush()
end

function pauseRequested()
  return interface.paneDisplayed("EscapeDialog") or interface.paneDisplayed("Options")
end

function cursorOverride(screenPosition)
  if interface.paneDisplayed("ActionBar") then
    return interface.callPane("ActionBar", "cursorOverride", { screenPosition })
  end
end

function update(_dt)
  manager:update()
  QuestDialogs.update(manager)
  CodexUnread.update(manager)
end

function suspend(session)
  manager:suspend(session)
end

function shutdown()
  if manager then manager:shutdown() end
end
