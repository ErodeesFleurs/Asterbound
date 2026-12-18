-- Workshop 3536001327 (1.1). Retain themed art while restoring presentation
-- that the old native chat and the shorter stock Options layout used to own.
global AsterCompat, assets, jarray, sb

local name <const>, version <const> = "Cyberpunk 77 UI and HUD", "1.1"
if not AsterCompat.sources[name] then return end

local function known(path, owner, release, size, expected, mode)
  local source = assets.origin(path)
  local meta = AsterCompat.metadata[source]
  if not meta or meta.name ~= owner or (owner ~= "asterbound_base" and meta.version ~= release) then return end
  return AsterCompat.verified(source, path, size, expected, mode)
end

local function adaptChat()
  local config <const> = "/interface/asterbound/chat/chat.config"
  local script <const> = "/interface/asterbound/chat/chat.lua"
  if not known("/interface/chat/chat.config.patch", name, version, 288, 0x3441becdbdcdc669)
      or not known(config, "asterbound_base", nil, 780, 0xf323ebd4adf21dd3)
      or not known(script, "asterbound_base", nil, 20049, 0x421f2a49810e8034) then return end

  -- Check the effective pane too. Another patch may replace or append scripts,
  -- move the pane or supply its own colors. Keep the whole theme atomic.
  local patch <const> = "/scripts/asterbound/compat/cyberpunk_chat.config.patch"
  assets.add(patch, jarray{
    {op="test", path="/scripts", value=jarray{script}},
    {op="test", path="/gui/panefeature/anchor", value="BottomLeft"},
    {op="test", path="/gui/panefeature/offset", value={0,5}},
    {op="test", path="/gui/input/color", value="green"},
    {op="test", path="/chatColors", value={input={0,255,0}, label={0,255,0}, cursor={0,255,0}}},
    {op="replace", path="/gui/panefeature/offset", value={20,5}},
    {op="replace", path="/gui/input/color", value="#fbe12a"},
    {op="replace", path="/chatColors", value={input={251,225,42}, label={210,67,63}, cursor={251,225,42}}}
  })
  if not assets.patch(config, patch) then return end
  sb.logInfo("[Asterbound Compatibility] Registered Cyberpunk chat theme for the managed pane")
end

local function adaptOptions()
  local prefix = "/interface/optionsmenu/"
  local body = prefix .. "body_blank.png"
  if not known(prefix .. "optionsmenu.config", "base", nil, 4854, 0xca72b750ee033b9c)
      or not known(prefix .. "optionsmenu.config.patch", "asterbound_base", nil, 2447, 0x9ccd60e0a68514a0)
      or not known(prefix .. "header.png", name, version, 4434, 0xe5ec59df2b9b38c8, "raw")
      or not known(prefix .. "footer.png", name, version, 3889, 0x4ac4eed662faa447, "raw")
      or not known(body, name, version, 17140, 0x82d57a96d81067f6, "raw") then return end
  local original = assets.image(body)
  local size = original:size()
  if size[1] ~= 236 or size[2] ~= 142 then return end
  -- The original 142-pixel body ends below the volume heading. Extend up to
  -- the Voice section without moving native controls or replacing the header.
  local taller = original:process("?crop=0;140;236;141?scalenearest=1;188")
  taller:copyInto({0, 0}, original)
  assets.add(body, taller)
  sb.logInfo("[Asterbound Compatibility] Extended Cyberpunk Options artwork for the Voice controls")
end

adaptChat()
adaptOptions()
