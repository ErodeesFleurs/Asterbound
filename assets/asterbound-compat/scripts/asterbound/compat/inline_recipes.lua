-- Only consume pinned, append-only station patches. A different operation must
-- not be dropped when the entire old patch slot is replaced with an empty list.
global AsterCompat, ipairs, pcall, sb, type

local function descriptor(item)
  if type(item) ~= "table" or type(item.name) ~= "string" or item.item ~= nil then return false end
  item.item, item.name = item.name, nil
  return true
end

local function addGroup(groups, name)
  for _, group in ipairs(groups) do
    if group == name then return end
  end
  groups[#groups + 1] = name
end

function AsterCompat.inlineRecipes(rule, bytes)
  local ok, entries = pcall(sb.parseJson, bytes)
  if not ok or type(entries) ~= "table" or #entries ~= rule.recipeCount then return end
  for i, entry in ipairs(entries) do
    if type(entry) ~= "table" then return end
    local recipe = entry.value
    if
      entry.op ~= "add"
      or entry.path ~= "/interactData/recipes/-"
      or type(recipe) ~= "table"
      or type(recipe.input) ~= "table"
      or type(recipe.groups) ~= "table"
      or not descriptor(recipe.output)
    then
      return
    end
    for _, input in ipairs(recipe.input) do
      if not descriptor(input) then return end
    end
    for _, name in ipairs(rule.addGroups) do
      addGroup(recipe.groups, name)
    end
    -- Native recipe identity excludes groups. The guarded canonical asset
    -- already provides this recipe and has its own category migration.
    local canonical = rule.reuse and rule.reuse[recipe.output.item]
    if canonical then
      for _, guard in ipairs(rule.guards) do
        if guard.path == canonical then
          recipe.existing = true
          break
        end
      end
      if not recipe.existing then return end
    end
    entries[i] = recipe
  end
  return entries
end
