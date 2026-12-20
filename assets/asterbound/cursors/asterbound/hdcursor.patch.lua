function patch(cursor, path)
  local name = path:match("^/cursors/(.+)%.cursor$")
  if not name or cursor.image ~= "/cursors/cursors.png:" .. name then return end
  if cursor.pixelDensity or (cursor.scale and cursor.scale ~= 0) then return end

  cursor.pixelDensity = 2
  cursor.offset = { 2 * cursor.offset[1], 2 * cursor.offset[2] }
  return cursor
end
