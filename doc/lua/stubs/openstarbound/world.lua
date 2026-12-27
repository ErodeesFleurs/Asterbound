---@meta

--- world API

--- Returns whether the script is running on the server or client. ---
---@return boolean
function world.isServer() end

--- Returns whether the script is running on the server or client. ---
---@return boolean
function world.isClient() end

--- Called in world server scripts before remote player creation. False vetoes this creation.
---@param clientId ConnectionId
---@param entityId EntityId
---@param storeBytes integer
---@param stateBytes integer
---@return boolean?
function allowPlayerSync(clientId, entityId, storeBytes, stateBytes) end

---@class PlayerSyncSize
---@field clientId ConnectionId
---@field storeBytes integer
---@field stateBytes integer
---@field identityBytes integer
---@field inventoryBytes integer
---@field armorBytes integer
---@field toolsBytes integer
---@field statusBytes integer
---@field otherBytes integer

--- Server only. Full uncompressed replica with inventory; not a save file.
---@param id EntityId
---@return PlayerSyncSize?
function world.playerSyncSize(id) end

--- Asterbound server only. Read a saved page without replicating it on entry.
---@param key string
---@param defaultValue? Json
---@return Json
function world.getModData(key, defaultValue) end

--- Asterbound server only. Requires Build permission; nil deletes the page.
---@param key string
---@param value Json|nil
---@return boolean accepted
function world.setModData(key, value) end

---@alias WorldPermission "Build"|"Container"|"Containers"|"Interact"

--- Effective permission for this operation, not the script host. Expired server origins are denied.
--- Build grants all; otherwise Container (alias Containers) also needs Interact.
--- Clients see protocol 20+ updates or default to allowed; the server decides.
---@param permission? WorldPermission Defaults to Build.
---@return boolean
function world.havePermission(permission) end

--- Local world connection on clients; initiating connection on servers, 0 for autonomous work.
--- IDs can be reused. Authorize the operation with world.havePermission() instead.
---@return ConnectionId
function world.permissionConnection() end

--- Server-only: effective permission for the current admission. False for absent clients.
---@param connectionId ConnectionId
---@param permission? WorldPermission Defaults to Build.
---@return boolean
function world.connectionHasPermission(connectionId, permission) end

--- Server-only: client-initiated requests are ignored. Administrators always have all permissions.
--- Same-world main and subworld connections share settings; fresh admissions default to all allowed.
---@param connectionId ConnectionId
---@param permission WorldPermission
---@param hasPermission boolean
function world.setConnectionHasPermission(connectionId, permission, hasPermission) end

--- Actual client/server WorldTemplate name; nil without a template, possibly empty for unnamed worlds.
---@return string?
function world.name() end

--- Checks for a clear body and at least one supporting tile below it.
---@param bounds RectF
---@param liquidLimit? number Reject a liquid level at or above this threshold.
---@return boolean
function world.rectTileSupported(bounds, liquidLimit) end

--- Test a local footprint for support and a clear line from each position to the target.
---@param bounds RectF
---@param positions Vec2F[] Maximum 4096 positions.
---@param target Vec2F
---@param liquidLimit? number
---@return boolean[]
function world.supportedTilePositions(bounds, positions, target, liquidLimit) end

--- Counts world.entityQuery matches without building the ID list. Same option writes and ordering effects.
--- Runs all eligible callScript callbacks before testing each candidate's final geometry.
---@param position Vec2F
---@param positionOrRadius Vec2F|number
---@param options? table
---@return integer
function world.entityQueryCount(position, positionOrRadius, options) end

--- Call notify in query order with the same table. Counts matches, not deliveries.
---@param position Vec2F
---@param radius number
---@param includedTypes string[]|nil
---@param notification table
---@return integer
function world.notifyEntities(position, radius, includedTypes, notification) end

--- Local copies in input order; false for missing entities. Maximum 4096 IDs.
---@param ids EntityId[]
---@return (Vec2F|false)[]
function world.entityPositions(ids) end

--- Gravity in input order. Maximum 4096 positions.
---@param positions Vec2F[]
---@return number[]
function world.gravitySamples(positions) end

---@class DamageBarDiscovery
---@field id EntityId
---@field type string
---@field position Vec2F
---@field team DamageTeam

---@class DamageBarView: DamageBarDiscovery
---@field health number
---@field maxHealth number
---@field name string

--- Unsorted native fuzzy-region query or complete known interest set; no UI filtering/ordering policy.
---@param region? RectF
---@param typeName? "Default"|"Special"|"None"
---@return DamageBarDiscovery[]
function world.damageBarEntities(region, typeName) end

--- Nil for absent/non-DamageBarEntity; domain errors propagate.
---@param id EntityId
---@return DamageBarView?
function world.entityDamageBar(id) end

---@class EntityPortraitView
---@field revision integer Callback-local; reset known token on init/rebind.
---@field drawables? Drawable[] Omitted when unchanged; empty array explicitly clears.
---@field bounds? RectF Cropped native bounds, omitted when unchanged.

--- Nil only if missing/nonportrait; unchanged returns revision-only table, with live native animation.
---@param id EntityId
---@param mode string
---@param knownRevision? integer
---@return EntityPortraitView?
function world.entityPortraitView(id, mode, knownRevision) end

---@class EntitySnapshot
---@field schema "asterbound.entitySnapshot"
---@field schemaVersion integer
---@field type string Native entity type.
---@field entityId EntityId Transient observation ID, not an import identity.
---@field position Vec2F
---@field authority "master"|"replica"
---@field complete boolean Authoritative single-entity persistence only; never promises a full remote player save.
---@field format "disk"|"net"
---@field data Json
---@field warnings? string[]

--- Synchronous local-world snapshot; absent entity returns nil, serialization failures error.
--- Other players are allowed, but replicas may lack inventory/quests/scripts and report incomplete.
--- Projectiles/plant drops use engine-version-specific network data, not a portable disk save.
---@param id EntityId
---@return EntitySnapshot?
function world.entitySnapshot(id) end

--- Attempts a wire connection between the two objects positioned at `outputPosition` and `inputPosition`. The `outputIndex` and `inputIndex` parameters specify which output and input nodes to connect. --- The following additional world bindings are available only for scripts running on the client. ---
---@param outputPosition Vec2I
---@param outputIndex number
---@param inputPosition Vec2I
---@param inputIndex number
function world.wire(outputPosition, outputIndex, inputPosition, inputIndex) end

--- Returns the entity ID of the player hosting the world. ---
---@return EntityId
function world.mainPlayer() end

--- Returns the current cursor aim position of the specified entity. ---
---@param entityId EntityId
---@return Vec2F
function world.entityAimPosition(entityId) end

--- Client-only: whether the client world is started, not whether a player entity is attached.
---@return boolean
function world.inWorld() end

--- Sets the amount of time to persist a ephemeral world when it is inactive. ---
---@param expiryTime number
function world.setExpiryTime(expiryTime) end

--- Returns a `String` representation of the world's id. ---
---@return string
function world.id() end

--- Calls a function in the specified world script context. ---
---@param contextName string
---@param functionName string
---@param ... LuaValue
---@return LuaValue
function world.callScriptContext(contextName, functionName, ...) end

--- Sends a raw network packet to a client connected to this world. `packetType` is a case-insensitive packet name (for example `"EntityInteractResult"` or `"EntityUpdate"`). `packetData` must contain the JSON representation expected by `Star::createPacket` for that packet. Returns `true` when the packet is queued successfully. ---
---@param clientId ConnectionId
---@param packetType string
---@param packetData Json
---@return boolean
function world.sendPacket(clientId, packetType, packetData) end

--- Attempts to replace existing materials with the specified material in the specified positions and layer. Positions with no preexisting material will be skipped. Returns `true` if the placement succeeds and `false` otherwise. ---
---@param positions Vec2I[]
---@param layerName string
---@param materialName string
---@param hueShift? number
---@param enableDrops boolean
---@return boolean
function world.replaceMaterials(positions, layerName, materialName, hueShift, enableDrops) end

--- Identical to world.replaceMaterials but applies to tiles in a circular radius around the specified center point.
---@param center Vec2F
---@param radius number
---@param layerName string
---@param materialName string
---@param hueShift? number
---@param enableDrops boolean
---@return boolean
function world.replaceMaterialArea(center, radius, layerName, materialName, hueShift, enableDrops) end

--- Returns the current world template as JSON. ---
---@return Json
function world.template() end

--- Replaces the current world template from JSON. ---
---@param template Json
function world.setTemplate(template) end

--- Returns every entity on a server world or every loaded/known entity on a client world. ---
---@param options? Json
---@return EntityId[]
function world.entities(options) end

--- Returns the world entity with the given id, or `nil` if absent. ---
---@param id EntityId
---@return Entity?
function world.entity(id) end

--- Returns the weather status effects at a position. ---
---@param position Vec2F
---@return string[]
function world.weatherStatusEffects(position) end

--- Returns whether the position is exposed to weather. ---
---@param position Vec2F
---@return boolean
function world.exposedToWeather(position) end

--- Returns the selected weather name, or `nil` when none is selected. ---
---@param position Vec2F
---@return string?
function world.activeWeather(position) end

--- Client-only: returns every player loaded on the client world. ---
---@return EntityId[]
function world.players() end

--- Client-only: measured round-trip latency in milliseconds. ---
---@return integer
function world.latency() end

--- Client-only: requests the entity's creation update again. ---
---@param entityId EntityId
function world.resendEntity(entityId) end

--- Client-only: returns the loaded tile rectangle in world coordinates. ---
---@return RectI
function world.clientWindow() end

--- Client-only: whether the client world is a subworld. ---
---@return boolean
function world.headless() end

--- Client-only: returns the current subworld id, or 0 when not a subworld. ---
---@return ClientSubWorldId
function world.subWorldId() end

--- Client-only: requests unload of the current subworld. ---
function world.unload() end

--- Server-only: returns the time an inactive ephemeral world persists. ---
---@return number
function world.expiryTime() end

--- Returns config values for the biome generated at the position. ---
---@param position Vec2I
---@return Json
function world.biomeAt(position) end

--- Returns template information at the position. ---
---@param position Vec2I
---@return Json
function world.blockInfoAt(position) end

--- Server-only: places a dungeon honoring anchoring rules and returns whether it was placed. ---
---@param dungeonName string
---@param position Vec2I
---@param dungeonId? DungeonId
---@return boolean
function world.tryPlaceDungeon(dungeonName, position, dungeonId) end
