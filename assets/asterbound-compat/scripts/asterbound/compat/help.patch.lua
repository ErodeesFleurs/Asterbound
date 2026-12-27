local headings <const> = {
  "basicHelpText",
  "adminHelpText",
  "debugHelpText",
  "asterboundHelpText",
  "asterboundDebugHelpText",
}

function patch(data)
  if type(data) ~= "table" then return end
  local changed = false
  for _, key in ipairs(headings) do
    local text = data[key]
    if type(text) == "string" and not text:find("<commands>", 1, true) then
      local pos = text:find("%s", 1, true)
      -- Do not reinterpret escaped percent signs or multi-argument formats.
      if pos and (pos == 1 or text:sub(pos - 1, pos - 1) ~= "%") and not text:find("%s", pos + 2, true) then
        data[key] = text:sub(1, pos - 1) .. "<commands>" .. text:sub(pos + 2)
        changed = true
      end
    end
  end
  if changed then return data end
end
