function patch(cursor, path)
  local name = path:match("^/cursors/(.+)%.cursor$")
  if cursor.image == "/cursors/cursors.png:" .. name and not cursor.pixelDensity and (not cursor.scale or cursor.scale == 0) then
    cursor.pixelDensity = 2
    cursor.offset = {2 * cursor.offset[1], 2 * cursor.offset[2]}
  end
  return cursor
end
