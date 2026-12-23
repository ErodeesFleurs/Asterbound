-- Workshop 3208917628 builds its pane in a Lua patch of the vanilla layout.
-- Keep that builder (including third-party plugins) as the sole layout owner.
global AsterCompat, assets, jarray, sb, table
local name <const> = "starcustomchat"
if not AsterCompat.sources[name] then return end

local opener <const> = "/scripts/starcustomchat/chatopener.lua"
local source <const> = assets.origin(opener)
local meta <const> = AsterCompat.metadata[source]
if not meta or meta.name ~= name then return end

local guiSize, guiHash
if meta.version == "2.3.0" then
  guiSize, guiHash = 46440, "4b61c98de1cd745d"
elseif meta.version == "2.3.1" then
  guiSize, guiHash = 47146, "dd90fd85079d6b8c"
else
  return
end
local text = AsterCompat.verified(source, opener, 1319, "9e75a582474acd21")
local config <const> = "/interface/chat/chat.config"
local hideVanilla <const> = AsterCompat.verified(source, config .. ".patch", 326, "7f74be2a8f91af5e")
local base <const> = "/interface/scripted/starcustomchat/base/"
local script <const> = base .. "starcustomchatgui.lua"
local managed <const> = "/interface/asterbound/chat/chat.config"
if
  not text
  or not hideVanilla
  or not AsterCompat.verified(source, config .. ".patch.lua", 363, "32fb3f9739bcaf79")
  or assets.origin(script) ~= source
  or not AsterCompat.verified(source, script, guiSize, guiHash)
  or assets.origin(base .. "chat_class.lua") ~= source
  or not AsterCompat.verified(source, base .. "chat_class.lua", 32397, "060bbd007625201e")
  or not AsterCompat.known(managed, "asterbound_base", nil, 780, "f323ebd4adf21dd3")
then
  return
end

-- A later pane replacement wins. The marker is private to this opener, not
-- a global /opensb/ alias that would misidentify the engine for other mods.
local panes = assets.json("/interface.config").panes
local registration = panes and panes.chat
if
  not registration
  or registration.config ~= managed
  or registration.scope ~= "session"
  or registration.hiddenActions
then
  return
end
local scripts = assets.json(managed).scripts
if not scripts or #scripts ~= 1 or scripts[1] ~= "/interface/asterbound/chat/chat.lua" then return end
text = AsterCompat.replaceExact(text, "/opensb/coconut.png", "/asterbound/coconut.png", 1)
if not text then return end

-- The Workshop pack can run the layout builder first. Keep the entire
-- off-screen move and hide transaction exclusive to the vanilla editor.
local prefix <const> = "/scripts/asterbound/compat/"
local hidePatch <const> = prefix .. "scc-hide-vanilla.patch"
local ops = sb.parseJson(hideVanilla)
table.insert(ops, 1, { op = "test", path = "/gui/textBox" })
table.insert(ops, 2, { op = "test", path = "/gui/imgTextbox", inverse = true })
assets.add(hidePatch, ops)
if not assets.patchReplace(config, config .. ".patch", source, hidePatch) then return end

local layout = assets.json(config)
if not layout.scripts or layout.scripts[1] ~= script or not layout.gui or not layout.gui.imgTextbox then return end
local panePatch <const> = prefix .. "scc-pane.patch"
assets.add(
  panePatch,
  jarray {
    { op = "test", path = "/scripts/0", value = script },
    { op = "add", path = "/scripts/-", value = prefix .. "scc_pane.lua" },
  }
)
local registrationPatch <const> = prefix .. "scc-registration.patch"
assets.add(
  registrationPatch,
  jarray {
    { op = "test", path = "/panes/chat/config", value = managed },
    { op = "replace", path = "/panes/chat/config", value = config },
    -- SCC polls world.entityPosition on its first update. Recreate it with
    -- the world callbacks, not while connecting or between worlds.
    { op = "replace", path = "/panes/chat/scope", value = "world" },
    { op = "add", path = "/panes/chat/hiddenActions", value = { ChatBegin = "begin", ChatBeginCommand = "command" } },
  }
)
if assets.patch(config, panePatch) and assets.patch("/interface.config", registrationPatch) then
  assets.add(opener, text)
  sb.logInfo("[Asterbound Compatibility] Registered Star Custom Chat for the managed pane")
end
