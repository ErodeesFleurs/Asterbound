-- These OpenUI layouts predate the owned-path migration and the unified control editor.
-- Their old patches have no registered slots on these panes. Attach to the actual
-- controls, using the installed mod's art; never publish an old engine namespace.
local old, live = "/interface/opensb/", "/interface/asterbound/"
local private = "/scripts/asterbound/compat/openui/"
local options = "/interface/optionsmenu/"
local source = AsterCompat.provider(old .. "bindings/bindings.config.patch", "open_ui")
if not source then return end
local base = AsterCompat.provider(live .. "bindings/bindings.config", "asterbound_base")
if not base then return end

-- The bindings patch is shared, but its script identifies which set of
-- scripts and artwork belongs together. Never mix the two layouts.
local bindingsScript = old .. "bindings/bindings.lua"
if assets.origin(bindingsScript) ~= source then return end
local scriptBytes, _, compact = AsterCompat.verified(source, bindingsScript, 10281, "5b0a8704b5a8af5d", nil, {
  { size = 10400, hash = "3d228bb6e917c6b9" },
})
if not scriptBytes then return end

local function bytes(owner, path, size, expected, held)
  if not held and assets.origin(path) ~= owner then return end
  return AsterCompat.verified(owner, path, size, expected, path:sub(-4) == ".png" and "raw" or nil)
end

local function themeBytes(path, size, hash, compactSize, compactHash, held)
  if compact and compactSize then
    size, hash = compactSize, compactHash
  end
  return bytes(source, path, size, hash, held)
end

local function images(dir, manifest)
  for _, entry in ipairs(manifest) do
    if not themeBytes(dir .. entry[1] .. ".png", entry[2], entry[3], entry[4], entry[5]) then return false end
  end
  return true
end
if
  not images(options, {
    { "bigbuttonlong", 349, "816bb3710f9e7d45" },
    { "bigbuttonlonghover", 352, "ec104fb349154499" },
    { "bigbuttonshort", 313, "519a101f344e3673" },
    { "bigbuttonshorthover", 315, "fd4308e8cd134c3e" },
  })
then
  return
end

local function add(ops, path, value)
  ops[#ops + 1] = { op = "add", path = path, value = value }
end

-- Test only the paths we style. An earlier overlay on an unrelated widget is
-- kept; a conflicting layout is left entirely intact (one patch transaction).
local function attach(name, path, baseline, ops, script)
  local checks, seen = jarray(), {}
  if script then checks[1] = { op = "test", path = "/scripts/0", value = script } end
  for _, op in ipairs(ops) do
    if not seen[op.path] then
      seen[op.path] = true
      local v = baseline
      for key in op.path:gmatch("[^/]+") do
        if type(v) ~= "table" then
          v = nil
          break
        end
        local index = tonumber(key)
        v = v[index and index + 1 or key]
      end
      checks[#checks + 1] = { op = "test", path = op.path, value = v, inverse = v == nil }
    end
  end
  for _, op in ipairs(ops) do
    checks[#checks + 1] = op
  end
  local patch = private .. name .. ".patch"
  assets.add(patch, checks)
  assert(assets.patch(path, patch))
end

local function chrome(ops, dir)
  for field, file in pairs({ fileHeader = "header", fileBody = "body", fileFooter = "footer" }) do
    add(ops, "/gui/background/" .. field, dir .. file .. ".png")
  end
end

local function categoryList(ops, name, image)
  local schema = "/gui/" .. name .. "/children/list/schema/"
  add(ops, schema .. "selectedBG", image .. "?multiply=0f0")
  add(ops, schema .. "unselectedBG", image .. "?multiply=888")
  add(ops, schema .. "hoverBG", image .. "?brightness=35")
  add(ops, schema .. "listTemplate/background/file", image .. "?multiply=888")
  add(ops, schema .. "memberSize", { 130, 16 })
  add(ops, schema .. "listTemplate/label/position", { 65, 8 })
end

local resetIcon = old .. "bindings/reset.png"
local hasResetIcon = themeBytes(resetIcon, 157, "f8942e192b8bb2c4", 144, "6a1c287be2564219") ~= nil

local function iconButton(ops, path, image)
  add(ops, path .. "base", image)
  add(ops, path .. "hover", image .. "?multiply=faa")
  add(ops, path .. "pressed", image .. "?multiply=f00")
end

local function bindings()
  local dir, target = old .. "bindings/", live .. "bindings/bindings.config"
  local layout = bytes(base, target, 8773, "6cd62f728b78566d")
  local original = bytes(source, dir .. "bindings.config.patch", 1941, "09cafc31ae86ef51")
  if
    not layout
    or not original
    or not hasResetIcon
    or (compact and not bytes(source, dir .. "bind.png", 140, "09d532f6817a6028"))
    or not bytes(base, live .. "bindings/bindings.lua", 11627, "10bb49dbe6baa438")
    or not images(dir, {
      { "header", 475, "d05973f856d6e33e" },
      { "body", 2861, "12f3c942479d0adb" },
      { "footer", 525, "b612e8c398263d0f" },
      { "bindname", 201, "d973dab9eca4a030" },
      { "categoryback", 201, "6f64a5872c0b9a40", 155, "3e8bec1af3bd34d1" },
      { "groupname", 209, "60b40a1c0988f23e", 138, "c2f69a5fcadb110a" },
    })
  then
    return
  end
  local ops = jarray()
  local parsed = sb.parseJson(original)
  ---@cast parsed any[]
  for _, op in ipairs(parsed) do
    if op.path == "/gui/title" then op.value.value = "CONTROL SETTINGS" end
    -- Asterbound's banner is a label, not a canvas. Its live source label
    -- distinguishes game/mod categories instead of the old static 'Mods' label.
    if op.path ~= "/gui/banner/rect" and op.path ~= "/gui/modsLabel" then ops[#ops + 1] = op end
  end
  chrome(ops, dir)
  add(ops, "/gui/banner/position", { 286, 228 })
  add(ops, "/gui/banner/fontSize", 8)
  add(ops, "/gui/source/position", { 88, 228 })
  add(ops, "/gui/close/position", { 225, 27 })
  add(ops, "/gui/close/pressed", options .. "bigbuttonlonghover.png")
  for i, button in ipairs({ "cancelGame", "resetGame" }) do
    local key = "/gui/" .. button .. "/"
    add(ops, key .. "position", { 24 + (i - 1) * 94, 27 })
    for _, state in ipairs({ "base", "hover", "pressed" }) do
      add(ops, key .. state, options .. (state == "base" and "bigbuttonshort.png" or "bigbuttonshorthover.png"))
    end
  end
  add(ops, "/gui/gameActionsLabel/position", { 24, 17 })
  add(ops, "/gui/savePolicy/position", { 217, 17 })
  categoryList(ops, "categories", dir .. "categoryback.png")
  add(ops, "/groupRow/file", dir .. "groupname.png")
  if compact then add(ops, "/groupRow/children/label/color", "gray") end
  add(ops, "/actionRow/children/background/file", dir .. "bindname.png")
  local bind = compact and dir .. "bind.png" or live .. "bindings/bind.png"
  local hover = compact and "?fade=fff;0.025" or "?brightness=35"
  local pressed = compact and "?fade=fff;0.05?multiply=0f0" or "?brightness=35"
  add(ops, "/actionRow/children/apply/base", bind)
  add(ops, "/actionRow/children/apply/hover", bind .. hover)
  add(ops, "/actionRow/children/apply/pressed", bind .. pressed)
  iconButton(ops, "/actionRow/children/reset/", resetIcon)
  iconButton(ops, "/actionRow/children/erase/", live .. "bindings/garbage.png")
  for name, x in pairs({ apply = 109, erase = 210, reset = 226 }) do
    add(ops, "/actionRow/children/" .. name .. "/position", { x, 3 })
  end
  attach("bindings", target, sb.parseJson(layout), ops)
end

local function shaders()
  local dir, target = old .. "shaders/", live .. "shaders/shaders.config"
  local layout = bytes(base, target, 5905, "d5f6a084d328dc94")
  local script = live .. "shaders/shaders.lua"
  local original = themeBytes(dir .. "shaders.config.patch", 1915, "1e139e999fb1bc6c", 2233, "fdc35eefc14a70da")
  if
    not layout
    or not original
    or not themeBytes(dir .. "shaders.lua", 10389, "7f63d39437ba6328", 10966, "10b43dc8e12588f8")
    or not bytes(base, script, 10132, "1c280bb9d49bc153")
    or not images(dir, {
      { "header", 475, "d05973f856d6e33e" },
      { "body", 2861, "12f3c942479d0adb" },
      { "footer", 525, "b612e8c398263d0f" },
      { "groupback", 201, "6f64a5872c0b9a40" },
      { "optionname", 201, "d973dab9eca4a030" },
      { "select", 156, "0a584134133ea219", 135, "cbbcdaf39af08054" },
    })
  then
    return
  end
  local ops = jarray()
  local title = { type = "label", hAnchor = "mid", fontSize = 16 }
  local parsed = sb.parseJson(original)
  ---@cast parsed any[]
  for _, op in ipairs(parsed) do
    if op.path == "/gui/title/position" then
      title.position = op.value
    elseif op.path == "/gui/title/value" then
      title.value = op.value
    elseif op.path ~= "/gui/banner/rect" then
      ops[#ops + 1] = op
    end
  end
  add(ops, "/gui/title", title)
  chrome(ops, dir)
  add(ops, "/gui/close/pressed", options .. "bigbuttonlonghover.png")
  add(ops, "/gui/noShadersMessage/position", { 88, 136 })
  categoryList(ops, "groups", dir .. "groupback.png")
  add(ops, "/optionBackground", dir .. "optionname.png")
  attach("shaders", target, sb.parseJson(layout), ops, script)
end

local function voice()
  local dir, dest = old .. "voicechat/", live .. "voicechat/"
  local layout = bytes(base, dest .. "voicechat.config", 7430, "a375628e9fe3b480")
  local current = bytes(base, dest .. "voicechat.lua", 8686, "126bc26a2b8ed76b")
  local locale = bytes(base, dest .. "locale.json", 341, "ed47bbbd5ecf94f1")
  local original = bytes(source, dir .. "voicechat.config.patch", 5411, "e59ba790f3c974ee")
  local words = bytes(source, dir .. "locale.json.patch", 790, "f5675bb5dfa7015b")
  local script = themeBytes(dir .. "voicechat.lua", 8175, "1983e0c2c05fdce7", 8175, "2e56c1ffa800a049")
  if
    not layout
    or not current
    or not locale
    or not original
    or not words
    or not script
    or (compact and not hasResetIcon)
    or not images(dir, {
      { "header", 366, "4b63adb4676dde85" },
      { "body", 886, "947ef2197ac086d4" },
      { "footer", 333, "92abb2e48d029919" },
      { "device", 153, "6b4ebeb373f8c8f7" },
      { "deviceback", 160, "1c79ec33ba7b71f1" },
    })
  then
    return
  end
  -- Keep the theme's 125px meters and the live editor's reset controls.
  local reset = current:match("\n(function resetVoiceControl%(name%).-\nend)\n")
  if not reset then return end
  for _, edit in ipairs({
    { 'local PATH = "' .. dir .. '"', 'local PATH = "' .. dest .. '"' },
    { 'fmt("^shadow;%s%%",', 'fmt("^shadow;%.1f%%",' },
    { 'fmt("^shadow;%s dB",', 'fmt("^shadow;%.1f dB",' },
  }) do
    script = AsterCompat.replaceExact(script, edit[1], edit[2], 1)
    if not script then return end
  end
  local removed = {}
  for _, widget in ipairs({ "enableVoiceToggleBack", "pushToTalkBack", "voiceActivityBack" }) do
    local n
    script, n = script:gsub('\twidget%.setImage%("' .. widget .. '",[^\n]*\n', "")
    if n ~= 1 then return end
    removed["/gui/" .. widget] = true
  end
  script = script .. "\n" .. reset .. "\n"
  local ops = jarray()
  local schema = "/gui/devices/children/list/schema/"
  local parsed = sb.parseJson(original)
  ---@cast parsed any[]
  for _, op in ipairs(parsed) do
    if not removed[op.path] then
      op.path = op.path:gsub("/press$", "/pressed")
      if op.path == schema .. "selectedBG" or op.path == "/gui/close/caption" then op.op = "add" end
      ops[#ops + 1] = op
    end
  end
  chrome(ops, dir)
  add(ops, "/gui/close/pressed", options .. "bigbuttonlonghover.png")
  -- The meters end at the painted edge. Fit the compact 9px reset icons
  -- inside the label cells instead of extending outside the panel.
  local labels = { "inputVolumeLabel", "voiceVolumeLabel", "thresholdLevel" }
  for i, name in ipairs({ "resetInput", "resetOutput", "resetThreshold" }) do
    local key = "/gui/" .. name .. "/"
    if compact then
      local y = 155 - (i - 1) * 14
      local label = "/gui/" .. labels[i] .. "/"
      add(ops, label .. "fontSize", 7)
      add(ops, label .. "position", { 25, y })
      add(ops, key .. "position", { 71, y - 4 })
      iconButton(ops, key, resetIcon)
    else
      add(ops, key .. "position", { 211, 148 - (i - 1) * 15 })
    end
  end
  local background = dir .. "deviceback.png?multiply=222"
  add(ops, schema .. "unselectedBG", background)
  add(ops, schema .. "listTemplate/background", { type = "image", file = background, position = { 0, 0 }, zlevel = -1 })
  for _, state in ipairs({ "base", "hover", "pressed" }) do
    add(ops, schema .. "listTemplate/button/" .. state, dir .. "device.png")
  end
  ops[#ops + 1] = { op = "replace", path = "/scripts/0", value = private .. "voice.lua" }
  assets.add(private .. "voice.lua", script)
  attach("voice", dest .. "voicechat.config", sb.parseJson(layout), ops)
  attach("voice-locale", dest .. "locale.json", sb.parseJson(locale), sb.parseJson(words))
end

local function category()
  local target = "/binds/asterbound.binds"
  local config = bytes(base, target, 1826, "a718a588f08d7372")
  if not config or not bytes(source, "/binds/opensb.binds.patch", 262, "b7160bfe3b168bcf") then return end
  -- Use OpenUI's category styling without
  -- renaming this client or replacing the user's action bindings.
  attach(
    "category",
    target,
    sb.parseJson(config),
    { { op = "replace", path = "/asterbound/name", value = "^0;^orange;Asterbound" } }
  )
end

local function vanilla(path, size, hash)
  return AsterCompat.known(path, "base", size, hash)
end

local function replaceMenu(target, name, ops)
  local path = private .. name .. ".patch"
  assets.add(path, ops)
  assets.patchReplace(target, target .. ".patch", assert(source), path)
end

local function optionsMenu()
  local target = options .. "optionsmenu.config"
  local original = themeBytes(target .. ".patch", 8141, "b76180c5e960c14f", 8139, "7f271f716740ccd2", true)
  if
    not original
    or not vanilla(target, 4854, "ca72b750ee033b9c")
    or not bytes(base, target .. ".patch", 3011, "aca8b1b5022b739c", true)
  then
    return
  end
  local ops, retired, widened = jarray(), 0, 0
  local parsed = sb.parseJson(original)
  ---@cast parsed any[]
  for _, op in ipairs(parsed) do
    if op.path:find("/paneLayout/showModBindings/", 1, true) == 1 then
      retired = retired + 1
    else
      if op.path == "/paneLayout/showKeybindings/base" or op.path == "/paneLayout/showKeybindings/hover" then
        op.value = op.value:gsub("bigbuttonshort", "bigbuttonlong")
        widened = widened + 1
      end
      ops[#ops + 1] = op
    end
  end
  -- The skin puts Network directly below the sliders. Use its spare Other row.
  add(ops, "/paneLayout/muteWhenUnfocusedCheckbox/position", { 22, 48 })
  add(ops, "/paneLayout/muteWhenUnfocusedLabel/position", { 34, 48 })
  add(ops, "/paneLayout/muteWhenUnfocusedLabel/value", "Background Mute")
  -- One full-width Controls button now opens *both* game and mod bindings.
  if retired == 4 and widened == 2 then replaceMenu(target, "options", ops) end
end

local function graphicsMenu()
  local target = "/interface/windowconfig/graphicsmenu.config"
  local original = themeBytes(target .. ".patch", 8402, "0c342d67b125951e", 8414, "541d847dce697c23", true)
  if
    not original
    or not vanilla(target, 6730, "2d2955a2eed5bf53")
    or not bytes(base, target .. ".patch.lua", 4925, "31b0f5ce433ef244", true)
    or not images("/interface/graphicsmenu/", {
      { "body_improved_ui", 1246, "95596d84f55a2fcf" },
      { "header", 366, "4b63adb4676dde85" },
      { "footer", 333, "92abb2e48d029919" },
    })
  then
    return
  end
  -- The native output column has no equivalent in the old skin. Keep the
  -- author's left pixel panel, extend its flat interior, and move only its
  -- right border/gutter. The bundled header/footer are already 472px wide.
  local image = AsterCompat.sizedImage("/interface/graphicsmenu/body_improved_ui.png", 236, 214)
  if not image then return end
  local wide = image:process("?crop=20;0;21;214?scalenearest=472;1")
  wide:copyInto({ 0, 0 }, image:process("?crop=0;0;217;214"))
  wide:copyInto({ 453, 0 }, image:process("?crop=217;0;236;214"))
  local ops = sb.parseJson(original)
  ---@cast ops any[]
  local body, hdr = 0, 0
  for _, op in ipairs(ops) do
    if op.path == "/paneLayout/background/fileBody" then
      op.value = private .. "graphics-body.png"
      body = body + 1
    elseif op.path == "/paneLayout/hdrLabel/value" then
      op.value = "Float Scene Buffer"
      hdr = hdr + 1
    end
  end
  if body ~= 1 or hdr ~= 1 then return end
  for i, row in ipairs({ "renderFps", "renderOutput", "renderExposure", "hdrPaperWhite", "hdrPeak" }) do
    local y = 207 - (i - 1) * 29
    add(ops, "/paneLayout/" .. row .. "Label/position", { 354, y + 9 })
    add(ops, "/paneLayout/" .. row .. "Slider/position", { 266, y - 4 })
    add(ops, "/paneLayout/" .. row .. "ValueLabel/position", { 420, y - 4 })
  end
  -- Use the free cell beside Hardware Cursor for VSync. Keep the surface
  -- controls between the lowest output slider and its status.
  add(ops, "/paneLayout/vsyncCheckbox/position", { 119, 68 })
  add(ops, "/paneLayout/vsyncLabel/position", { 131, 68 })
  for i, toggle in ipairs({
    "enhancedLighting",
    "waterEffects",
    "terrainShadows",
    "terrainBounce",
    "materialReflection",
  }) do
    local x = 262 + ((i - 1) % 2) * 98
    local y = 67 - ((i - 1) // 2) * 11
    add(ops, "/paneLayout/" .. toggle .. "Checkbox/position", { x, y })
    add(ops, "/paneLayout/" .. toggle .. "Label/position", { x + 12, y })
  end
  add(ops, "/paneLayout/terrainShadowQuality/position", { 360, 44 })
  add(ops, "/paneLayout/terrainShadowQualityLabel/position", { 403, 45 })
  add(ops, "/paneLayout/renderOutputStatusLabel/position", { 354, 41 })
  if compact then add(ops, "/paneLayout/renderOutputStatusLabel/wrapWidth", 188) end
  assets.add(private .. "graphics-body.png", wide)
  replaceMenu(target, "graphics", ops)
end

optionsMenu()
graphicsMenu()
bindings()
shaders()
voice()
category()
