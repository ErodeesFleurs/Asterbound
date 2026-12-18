-- Workshop 3536001327 (1.1). Retain themed art while restoring presentation
-- that the old native chat and the shorter stock Options layout used to own.
local name, version = "Cyberpunk 77 UI and HUD", "1.1"
if not AsterCompat.sources[name] then return end

local function known(path, owner, release, size, expected, mode)
  local source = assets.origin(path)
  local meta = AsterCompat.metadata[source]
  if not meta or meta.name ~= owner or (owner ~= "asterbound_base" and meta.version ~= release) then return end
  return AsterCompat.verified(source, path, size, expected, mode)
end

local function adaptChat()
  local legacyPatch = "/interface/chat/chat.config.patch"
  if not known(legacyPatch, name, version, 288, 0x3441becdbdcdc669) then return end
  local config = "/interface/asterbound/chat/chat.config"
  local script = "/interface/asterbound/chat/chat.lua"
  if not known(config, "asterbound_base", nil, 675, 0x451718c42cf4a8ad) then return end
  local data = known(script, "asterbound_base", nil, 17846, 0x1341a261fdd6c116)
  if not data then return end
  for _, edit in ipairs({
    {'inputStyle.color = "green"', 'inputStyle.color = "#fbe12a"'},
    {'local green = {0, 255, 0, alpha}', 'local editorColor = {251, 225, 42, alpha}'},
    {'}, 8, green)', '}, 8, {210, 67, 63, alpha})'},
    {'textStyle.color = green', 'textStyle.color = editorColor'},
    {', 9}, green)', ', 9}, editorColor)'}
  }) do
    data = AsterCompat.replaceExact(data, edit[1], edit[2], 1)
    if not data then return end
  end

  -- Install the script and geometry together, never recolor a different pane.
  local private = "/scripts/asterbound/compat/cyberpunk_chat"
  local patch = private .. ".config.patch"
  assets.add(private .. ".lua", data)
  assets.add(patch, jarray{
    {op="test", path="/scripts/0", value=script},
    {op="test", path="/gui/panefeature/offset", value={0,5}},
    {op="test", path="/gui/input/color", value="green"},
    {op="replace", path="/scripts/0", value=private .. ".lua"},
    {op="replace", path="/gui/panefeature/offset", value={20,5}},
    {op="replace", path="/gui/input/color", value="#fbe12a"}
  })
  if not assets.patch(config, patch) then return end
  sb.logInfo("[Asterbound Compatibility] Adapted Cyberpunk chat appearance to the managed pane")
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
