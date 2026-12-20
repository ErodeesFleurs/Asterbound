-- Loaded last, only for the fingerprinted Alpha 0.4.0 / Enhancements 1.4.1 pair.
-- A work unit is a terrain candidate or one terrain-widget mutation. Leave two
-- units for hiding/showing the terrain layer when a generation is invalidated.
local WORK_BUDGET = 62
local VIEWPORT_SHARE = 32
local originalInit = init
local originalUninit = uninit
local tiles, byKey, request
local entering, leaving = {}, {}
local sweep, purge, hidden, suspended
local closed = true
local emptyBatch = jarray()
local refreshBatch, refreshIndex, refreshSeen
local refreshEnabled, idleTicks

local function hideTerrain()
  if tileList and not hidden then
    widget.setVisible(tileList, false)
    hidden = true
  end
end

local function invalidate()
  purge = true
  sweep = 1
  leaving.index, leaving.total = 0, 0
  if request then request.firstY = nil end
  hideTerrain()
end

local function contains(view, x, y)
  return y >= view.firstY and y <= view.lastY and (x - view.firstX) % view.worldXChunk < view.countX
end

local function resetNotifications()
  refreshBatch, refreshSeen, refreshEnabled = nil, nil, nil
  idleTicks = 0
  player.setProperty("MM_bigMap_refreshList", emptyBatch)
end

local function setRefresh(enabled)
  if enabled ~= refreshEnabled then
    refreshEnabled = enabled
    idleTicks = 0
    player.setProperty("MM_bigMap_refresh", enabled)
  end
end

local function syncRequest()
  local sourceWorld, sourceServer = player.worldId(), player.serverUuid()
  local live = worldId == sourceWorld and serverUuid == sourceServer
  if request then
    if request.sourceWorld ~= sourceWorld or request.sourceServer ~= sourceServer then
      -- Untagged notifications cannot cross worlds. Read the new world's
      -- authoritative properties, even for chunks completed during the switch.
      resetNotifications()
      osbMMChunkStoreWorld = nil
    elseif
      request.worldId == worldId
      and request.serverUuid == serverUuid
      and request.width == worldSize[1]
      and request.height == worldSize[2]
      and request.zoom == zoomLevel
      and request.chunkWidth == chunkSize[1]
      and request.chunkHeight == chunkSize[2]
      and request.worldXChunk == worldXChunk
    then
      return live
    end
  end

  invalidate()
  local radiusX, radiusY = math.ceil(14 * zoomLevel), math.ceil(12 * zoomLevel)
  request = {
    sourceWorld = sourceWorld,
    sourceServer = sourceServer,
    worldId = worldId,
    serverUuid = serverUuid,
    width = worldSize[1],
    height = worldSize[2],
    zoom = zoomLevel,
    chunkWidth = chunkSize[1],
    chunkHeight = chunkSize[2],
    worldXChunk = worldXChunk,
    radiusX = radiusX,
    radiusY = radiusY,
    countX = math.min(2 * radiusX + 1, worldXChunk),
    countY = 2 * radiusY + 1,
  }
  return live
end

-- Cursor over one viewport minus another of the same size: whole rows
-- followed by the exposed columns in the shared rows. In local X coordinates
-- the other span starts at dx and may also cover a prefix across the seam.
local function plan(cursor, x, y, otherX, otherY)
  local w, h, wrap = request.countX, request.countY, request.worldXChunk
  local rows = otherY and math.min(math.abs(y - otherY), h) or h
  cursor.index = 0
  cursor.x, cursor.y, cursor.rows = x, y, rows
  cursor.cut = rows * w
  cursor.total = cursor.cut
  if rows == h then return end
  if y > otherY then cursor.y = y + h - rows end
  local dx = (otherX - x) % wrap
  local prefix = math.max(0, dx + w - wrap)
  cursor.stripX = x + prefix
  cursor.stripY = math.max(y, otherY)
  cursor.stripHeight = h - rows
  cursor.total = cursor.cut + (math.min(w, dx) - prefix) * cursor.stripHeight
end

local function nextPosition(cursor)
  local i = cursor.index
  cursor.index = i + 1
  if i < cursor.cut then
    return (cursor.x + i // cursor.rows) % request.worldXChunk, cursor.y + i % cursor.rows
  end
  i = i - cursor.cut
  return (cursor.stripX + i // cursor.stripHeight) % request.worldXChunk, cursor.stripY + i % cursor.stripHeight
end

function updateTile(_xd, _yd)
  if closed or suspended or not request then return end
  local x = (math.floor(dragOffset[1] / request.chunkWidth * request.zoom) - request.radiusX) % request.worldXChunk
  local y = math.floor(dragOffset[2] / request.chunkHeight * request.zoom) - request.radiusY
  if request.firstY == y and (request.firstX == x or request.countX == request.worldXChunk) then return end

  if not sweep and leaving.index == leaving.total and entering.index == entering.total then
    plan(entering, x, y, request.firstX, request.firstY)
    plan(leaving, request.firstX, request.firstY, x, y)
    if leaving.total > #tiles then
      -- Sparse terrain: visiting the actual widgets costs less than the strip.
      leaving.index = leaving.total
      sweep = 1
    end
  else
    -- A superseded partial scan is not proof of coverage, even for empty
    -- chunks. Reconcile the actual widgets and scan the latest view once.
    sweep = 1
    leaving.index = leaving.total
    plan(entering, x, y)
  end
  request.firstX, request.firstY, request.lastY = x, y, y + request.countY - 1
end

local function removeTile(index)
  local tile = tiles[index]
  widget.removeChild(tileList, tile.a)
  widget.removeChild(tileList, tile.b)
  local last = #tiles
  if index ~= last then
    tiles[index] = tiles[last]
    byKey[tiles[index].key] = index
  end
  byKey[tile.key] = nil
  tiles[last] = nil
end

local function showTile(key, x, y, image, index)
  if index then
    local tile = tiles[index]
    if tile.image == image then return 0 end
    if not tile.pathA then
      tile.pathA = tileList .. "." .. tile.a
      tile.pathB = tileList .. "." .. tile.b
    end
    widget.setImage(tile.pathA, image)
    widget.setImage(tile.pathB, image)
    tile.image = image
    return 2
  end

  local name = x .. "_" .. y
  local a, b = name .. "a", name .. "b"
  local px = math.floor(x * request.chunkWidth / request.zoom)
  local py = math.floor(y * request.chunkHeight / request.zoom)
  widget.addChild(tileList, {
    type = "image",
    zlevel = 12,
    position = { px, py },
    file = image,
    scale = 1 / request.zoom,
  }, a)
  widget.addChild(tileList, {
    type = "image",
    zlevel = 12,
    position = { px + request.width / request.zoom, py },
    file = image,
    scale = 1 / request.zoom,
  }, b)
  tiles[#tiles + 1] = { x = x, y = y, key = key, image = image, a = a, b = b }
  byKey[key] = #tiles
  return 2
end

local function advanceViewport(budget)
  while budget >= 3 do
    if sweep and sweep <= #tiles then
      local tile = tiles[sweep]
      budget = budget - 1
      if purge or not contains(request, tile.x, tile.y) then
        removeTile(sweep)
        budget = budget - 2
      else
        sweep = sweep + 1
      end
    elseif leaving.index < leaving.total then
      local x, y = nextPosition(leaving)
      local index = byKey[y * request.worldXChunk + x]
      budget = budget - 1
      if index then
        removeTile(index)
        budget = budget - 2
      end
    elseif suspended then
      break
    else
      sweep, purge = nil, false
      if hidden then
        widget.setVisible(tileList, true)
        hidden = false
      end
      if entering.index == entering.total then break end
      local x, y = nextPosition(entering)
      local key = y * request.worldXChunk + x
      budget = budget - 1
      if not byKey[key] then
        local image = osbMMReadChunkImage(x, y)
        if image and image ~= "" then budget = budget - showTile(key, x, y, image) end
      end
    end
  end
  return budget
end

local function takeRefreshBatch()
  if refreshBatch then return end
  if idleTicks > 0 then
    idleTicks = idleTicks - 1
    return
  end
  local batch = player.getProperty("MM_bigMap_refreshList")
  if not batch or #batch == 0 then
    -- The scanner appends to a persistent queue; poll every fourth idle tick.
    idleTicks = 3
    return
  end
  -- Transfer once, not a full property copy on every tick of a large batch.
  -- New scanner notifications accumulate separately while this batch drains.
  player.setProperty("MM_bigMap_refreshList", emptyBatch)
  refreshBatch = batch
  refreshIndex = #batch
  if refreshIndex > 1 then refreshSeen = {} end
end

local function advanceRefresh(budget)
  -- Keep images in the transferred batch until they can be displayed; the
  -- enhancement's bounded cache alone need not retain a full large viewport.
  while refreshBatch and budget >= 3 do
    local item = refreshBatch[refreshIndex]
    refreshBatch[refreshIndex] = nil
    refreshIndex = refreshIndex - 1
    budget = budget - 1
    local position = type(item) == "table" and item[1] or nil
    if type(position) == "table" then
      local x = math.floor(tonumber(position[1]) or 0) % request.worldXChunk
      local y = math.floor(tonumber(position[2]) or 0)
      local key = y * request.worldXChunk + x
      -- The scanner appends completions. Walk newest first, and suppress
      -- older duplicates only after obtaining a usable image for this batch.
      if not refreshSeen or not refreshSeen[key] then
        local image = osbMMSafeChunkImage(item[2])
        if not image or image == "" then
          image = osbMMSafeChunkImage(osbMMReadChunkImageFresh(x, y))
        end
        if image and image ~= "" then
          if refreshSeen then refreshSeen[key] = true end
          osbMMCacheChunkImage(x, y, image)
          if contains(request, x, y) then
            budget = budget - showTile(key, x, y, image, byKey[key])
          end
        end
      end
    end
    if refreshIndex == 0 then
      refreshBatch, refreshSeen = nil, nil
    end
  end
end

function init()
  closed, hidden, suspended = false, false, false
  tiles, byKey, request = {}, {}, nil
  -- The viewport reads authoritative terrain, so reopening need not replay
  -- notifications retained from a dismissed pane or a previously visited world.
  resetNotifications()
  originalInit()
end

function rebuildMapLayers()
  if closed then return end
  invalidate()
  dragChunk = chunkPosition(dragOffset)
  dragChunkDif = dragChunk
end

function clearList()
  widget.removeAllChildren(entityList)
  if osbMMWaypointClearWidgets then osbMMWaypointClearWidgets() end
  if osbMMResetMapRenderer then osbMMResetMapRenderer() end
  dragChunkDif = { 10000, 10000 }
  entityTable = {}
  invalidate()
end

function selectWorld(_widgetName, selected)
  worldId = selected.worldId
  serverUuid = selected.serverUuid
  worldSize = selected.worldSize
  dragOffset = vec2.div(selected.position, zoomLevel)
  widget.setChecked("fixedCamera", false)
  widget.setVisible("worldListFrame", false)
  worldXChunk = math.floor((worldSize[1] - 0.5) / 16) + 1
  rebuildMapLayers()
end

function refreshTile()
  if closed then return end
  if not playerExists then
    setRefresh(false)
    if not suspended then
      suspended = true
      invalidate()
    end
    advanceViewport(WORK_BUDGET)
    return
  end
  suspended = false
  local live = syncRequest()
  updateTile()
  setRefresh(live)
  if live then takeRefreshBatch() end
  -- Finish retirement before accepting new widgets. Then give both scan
  -- cursors a share so neither a large viewport nor live notices can starve.
  local draining = live and refreshBatch and not sweep and leaving.index == leaving.total
  local share = draining and VIEWPORT_SHARE or WORK_BUDGET
  local remaining = advanceViewport(share)
  if live and not sweep and leaving.index == leaving.total then
    advanceRefresh(WORK_BUDGET - share + remaining)
  end
end

function uninit()
  closed = true
  refreshBatch, refreshSeen, request = nil, nil, nil
  tiles, byKey = nil, nil
  hideTerrain()
  -- The dismissed pane owns its remaining children. Do not synchronously walk
  -- thousands of widgets here, and never resume a retired viewport afterward.
  originalUninit()
end
