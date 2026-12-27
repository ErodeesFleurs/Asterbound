# World

[Lua API](../README.md#openstarbound-compatible-extensions) · [Base API](../world.md) · [Modding guide](../../modding.md)

The `world` table now contains extra bindings.

---

#### `bool` world.isServer()

Returns whether the script is running on the server or client.

---

#### `bool` world.isClient()

Returns whether the script is running on the server or client.

---

#### `Json` world.getModData(`String` key, [`Json` defaultValue])
#### `bool` world.setModData(`String` key, `Json` value)

Asterbound server scripts only. Read a page from the current world's save on
demand, or write it with Build permission (`false` if denied). A missing page
returns the default or `nil`; writing `nil` deletes it. Writes persist with
the world save. These pages are not world properties and are never included
in world entry or property updates. Whole-save transfers such as ship backups
still include them. Existing properties are not migrated automatically.

Use mod-prefixed keys (1–512 UTF-8 bytes) and split large caches by region.
Reads and writes are synchronous. Keep each page well below the 8 MiB encoded
bucket limit; colliding keys share a bucket but retain separate values.
Keys are shared by all server mods, not a security boundary.

```lua
-- In a server-side entity script:
function init()
  message.setHandler("myRadar.page", function(_, _, x, y)
    if type(x) ~= "number" or type(y) ~= "number" then return nil end
    return world.getModData("myRadar:" .. math.floor(x) .. ":" .. math.floor(y))
  end)
end
-- Save a page: world.setModData("myRadar:4:7", {cells = {1, 3}})
-- Client: world.sendEntityMessage(entityId, "myRadar.page", 4, 7)
```

Only expose pages intended for clients. Validate requests and keep replies
within ordinary network limits.

---

#### `bool` world.havePermission([`String` permission = `"Build"`])

Checks the **current operation** in this world. On the server, a script handling
a client request uses the initiating client's permissions, not the script host's.
This also applies to nested calls and deferred work that retains the request.
Autonomous server operations and administrators have all permissions. An expired
origin is denied, even if a new connection has taken the same numeric ID.

New connections start with all three permissions enabled. Names are case-sensitive;
unknown names raise a Lua error.

- `"Build"` allows world edits such as placing blocks and objects, changing
  liquids or wiring, and setting world properties. It also grants both other
  permissions, regardless of their individual settings.
- `"Interact"` allows interaction when Build is off. The server can still allow
  interaction with entities created by a live client that also lacks Interact.
- `"Container"` (also `"Containers"`) allows container access when Build is off
  **only if** Interact is also enabled.
  Without access, reads behave as if the container were unavailable,
  `world.entitySnapshot` returns `nil` for that container, and attempted item
  deposits return the original item. `world.burnContainerContents` also requires
  Build because it changes the ship's fuel.

Check before consuming items or starting an edit. Denied edits have no effect;
boolean placement calls return `false` and `world.enqueuePlacement` returns a
failed promise. On a client the result reflects the latest permissions received
from the server. OpenStarbound protocol 20 and later carry these updates. Older
connections default to allowed on the client; the server still decides whether
an operation succeeds.

#### `ConnectionId` world.permissionConnection()

Returns the local world connection on a client. On the server, returns the
initiating connection, or `0` for autonomous server work. This is not a player
entity ID. It identifies the origin even after it has left; **do not** use a
numeric ID lookup in place of `world.havePermission()` to authorize a request.

---

#### `Maybe<String>` world.name()

Returns the actual current WorldTemplate name on client and server worlds,
or `nil` if no template is available. A template can legitimately return an
empty name, for example an instance without a display name. This is not a
celestial-coordinate approximation or an arbitrary world property.

---
#### `JsonArray` world.damageBarEntities([`RectF` region], [`String` typeName])

Returns an unsorted compact array of `{id, type, position, team}` for actual
DamageBarEntity instances. Optional type names are `Default`, `Special`, `None`;
invalid names raise errors. A region uses the native fuzzy meta-bound-box query.
Without a region, traverses known world entities (the client interest set on a
client), not every server entity. No health/portrait serialization, visibility,
light, hostility, distance or ordering policy is hidden in this discovery API.

#### `Maybe<Json>` world.entityDamageBar(`EntityId` id)

Returns nil for a missing/non-DamageBarEntity; otherwise
`{id, type, health, maxHealth, name, position, team}`. Native name/max-health
domain errors propagate.

#### `Maybe<LuaTable>` world.entityPortraitView(`EntityId` id, `String` mode, [`uint64` knownRevision])

Returns nil for a missing/nonportrait entity. Otherwise always returns
`{revision}` and, when the supplied token differs or is omitted, also returns
`drawables` and cropped `bounds` (`RectF`). Thus unchanged means a revision-only
table, **not nil**; empty drawable arrays explicitly clear the portrait.
Mode uses actual native PortraitMode names, including `Full`.

Each request obtains the real current animated portrait. A bounded single-entry
cache compares the exact entity allocation, mode and Drawable list; unchanged
geometry does not cross Lua or recompute cropped bounds. Tokens belong to this
world callback group: reset a cached known token on script init/service rebind.
The service does not choose fitting, translation, clipping or health-bar state.

---

#### `bool` world.rectTileSupported(`RectF` bounds, [`float` liquidLimit])

Checks a possible standing footprint against the current tiles. The nonempty
body must be clear of `Null` and `Block`, and the one-tile strip below its
bottom edge must touch `Null`, `Block`, `Dynamic` or `Platform`. Both tests use
`world.rectTileCollision` rounding. If `liquidLimit` is supplied, a liquid
level at or above that threshold in the original fractional body rejects the
position. Omit it to ignore liquids. This does not test sight or a path.

---

#### `List<bool>` world.supportedTilePositions(`RectF` bounds, `List<Vec2F>` positions, `Vec2F` target, [`float` liquidLimit])

Translates the local footprint `bounds` by each position. Returns `true` for
a position if `world.rectTileSupported` accepts the translated footprint and
`world.lineTileCollision(position, target)` finds no obstruction. Results keep
input order, including duplicates. Maximum 4096 positions.

---

#### `int` world.entityQueryCount(`Vec2F` position, `Vec2F | float` positionOrRadius, [`LuaTable` options])

Returns the number of matches (zero if none) without building the ID list.
Accepts the same circle or rectangle and options as
[`world.entityQuery`](../world.md). The query writes `center` and `radius`
or `rect` into supplied options before reading the filters.

This counts matches, **not** `callScript` invocations. The query calls every
eligible candidate in encounter order, even after a match. A candidate can
still fail the final geometry check after its script runs. `order = "random"`
advances the world random stream just as the ID query does.

---

#### `int` world.notifyEntities(`Vec2F` position, `float` radius, `List<string> | nil` includedTypes, `LuaTable` notification)

Equivalent to `world.entityQueryCount` with `includedTypes`, `callScript = "notify"`
and `callScriptArgs = {notification}`. Pass `nil` for all types. Receivers run in
query order with the same notification table. The return value counts matches,
not deliveries: a receiver may run before being excluded by the circle test.

---

#### `List<Vec2F | false>` world.entityPositions(`List<EntityId>` ids)

Samples local positions in input order. Missing entities yield `false` rather
than holes. Repeated IDs get independent position copies. For example, pass
the result of `world.entityQuery` to avoid a Lua call per entity.

#### `List<float>` world.gravitySamples(`List<Vec2F>` positions)

Returns `world.gravity` for each position, in order. Both batch APIs accept
a dense array of up to 4096 inputs (raw array length and indexing). They
return detached values, not live views: editing the array cannot change the
world, and later updates do not refresh it. A conversion or world error
fails the call without returning a partial array.

---

### Player sync size

#### `Maybe<Json>` world.playerSyncSize(`EntityId` id)

Server worlds only. Returns `nil` for missing entities, local players and
non-players. For a remote player, `clientId` is the owning world connection,
not necessarily the one currently controlling the camera. `storeBytes` and
`stateBytes` measure a new full replication of the **current** replica using
the owner's protocol and including inventory as seen by an admin. The latter
is split into `identityBytes`, `inventoryBytes`, `armorBytes`, `toolsBytes`,
`statusBytes` and `otherBytes`. No item data is returned.

This is a synchronous measurement. Sample periodically rather than every
tick. The sum of `storeBytes` and `stateBytes` excludes packet headers and
compression; it can differ from the original upload, a non-admin observer's
copy, and the character save on disk. Use `allowPlayerSync` in a world server
script for the actual incoming lengths before the replica exists.

---

#### `Maybe<Json>` world.entitySnapshot(`EntityId` id)

Synchronously serializes an entity currently present in this world. Returns
`nil` when absent; serialization failures raise errors. Available on client
and server worlds, including for other players. It does not request data
from another process, save a file, remove the entity or restore a snapshot.

The envelope contains `schema = "asterbound.entitySnapshot"`,
`schemaVersion = 1`, native `type`, `entityId`, `position`, `authority`
(`"master"` or `"replica"`), `complete`, `format` and `data`.
`entityId` is a transient observation identifier, not an import identity.

Persistent types use the engine's existing entity-factory disk serialization.
For `format = "disk"`, `data` is the existing `VersionedJson` object:
`{id, version, content, subVersions}`.

For `format = "net"`, `data` contains `encoding = "base64"`,
`compatibilityVersion`, `netStore`, `netState` and `netStateVersion`.
The two byte strings use base64; `netState` is a full state record suitable
for the native `read_net_state` path. Snapshotting does not advance
the source entity's replication version or consume pending updates.

`complete` describes an authoritative single-entity persistence snapshot,
not a self-contained world backup: assets, linked entities, wiring and other
external state are not bundled. Other players are not rejected, but a
replica's serialized inventory, quests or script storage may be unsynchronized
or initialized defaults; it is explicitly **not their complete remote save**.
Only the owning instance can supply that data.

Projectiles and falling plant pieces use a network snapshot rather than a
persistent save and report `complete = false`. Network snapshots are tied to
the engine/network version, not a portable disk-save format. Never execute
exported script text or treat arbitrary snapshot JSON as trusted input.
Snapshots can be retained through the existing mod-storage API:

```lua
local snapshot = world.entitySnapshot(targetId)
if snapshot then
  root.setModStorage("entitySnapshot", snapshot)
end
```

The entire mod namespace shares a 4 MiB limit, so large snapshots can be
rejected without replacing the previous value. Writes follow mod storage's
normal batching and shutdown policy; `root.flushModStorage()` is an explicit
global write barrier, not something to call every update.



---


#### `void` world.wire(`Vec2I` outputPosition, `int` outputIndex, `Vec2I` inputPosition, `int` inputIndex)

Attempts a wire connection between the two objects positioned at `outputPosition` and `inputPosition`. The `outputIndex` and `inputIndex` parameters specify which output and input nodes to connect.

---

#### `Maybe<LuaValue>` world.callScriptContext(`String` contextName, `String` functionName, [`LuaValue` args ...])

Calls a function in the specified world script context.

---

#### `List<EntityId>` world.entities([`Json` options])

Queries the entire world for entities. Takes the same options as entity queries, but should be more efficient especially on very large worlds.
For server worlds, this returns every entity on the world with the given criteria, or every entity if none are provided.
For client worlds, this returns every entity that is loaded and known to the client.

---

#### `Entity` world.entity(`EntityId` id)

Returns the entity with the given id as a userdata. 
This has some additional methods that can be used to acquire data from the entity that cannot be obtained otherwise.

Clean this up properly when the entity no longer exists or is no longer being used.
Besides the client main player, Entity instances are not reused.
Holding an Entity instance in Lua will keep the entity present in memory even after its destruction.

---

#### `List<String>` world.weatherStatusEffects(`Vec2F` position)

Returns a list of the weather status effects at the specified position.

---

#### `bool` world.exposedToWeather(`Vec2F` position)

Returns whether the given position is considered exposed to weather.

---

#### `Maybe<String>` world.activeWeather(`Vec2F` position)

Returns the selected weather name, or `nil` when no weather is selected. `"clear"` is a named weather type, not `nil`. A failed attempt to select a new weather type leaves the previous selection active.

The server resolves the domain at `position`. A client receives only the domain at the center of its current view, not a separate weather state for each position it queries. The selected name does not imply that particles or status effects are active underground.

---

#### `Json` world.template()

Returns the current world template as a JSON object on client and server worlds. This is the stored `WorldTemplate`, not live tile or entity state.

---

#### `void` world.setTemplate(`Json` template)

Replaces the current world template. On the server the JSON is validated as a `WorldTemplate` and applied, re-adding all connected clients; on the client the new template is sent to the server as an update packet. Invalid template data raises an error on the server.

---

The following additional world bindings are available only for scripts running on the client.

---

#### List<EntityId> world.players()

A client version of the server binding. Returns every player loaded on the client world.

---

#### `entityId` world.mainPlayer()

Returns the entity ID of the client world's main player. Returns `nil` if this is a subworld.

---

#### `Vec2F` world.entityAimPosition(`entityId` entityId)

Returns the current cursor aim position of the specified entity.

---

#### `bool` world.inWorld()

Returns if the client world is actually in a world.

---

#### `int` world.latency()

Returns the client world's measured round-trip latency in milliseconds, or `0` before a measurement is available.

---

#### `void` world.resendEntity(`EntityId` entityId)

Requests that the server resend the entity's creation update. Does nothing unless the entity is a master entity with a known network version. Useful after a script changes data that only appears in the creation packet.

---

#### `RectI` world.clientWindow()

Returns the tile rectangle the client currently has loaded, in world coordinates.

---

#### `bool` world.headless()

Returns true if the client world is a subworld.

---

#### `ClientSubWorldId` world.subWorldId()

Returns the current world's subworld id. If the world is not a subworld, this is 0.
This is the same number visible in the `/debug` log map.

---

#### `void` world.unload()

If this is a subworld, requests to unload it.

---

The following additional world bindings are available only for scripts running on the server.

---

#### `bool` world.connectionHasPermission(`ConnectionId` connectionId, [`String` permission = `"Build"`])

Returns the effective permission of the connection **currently** in this world.
The server (`0`) always has permission. An absent client returns `false`.
Connection IDs must be integral numbers in the world connection ID range.

#### `void` world.setConnectionHasPermission(`ConnectionId` connectionId, `String` permission, `bool` hasPermission)

Changes one setting for this world only. Only autonomous server work can change
permissions. Calls made on behalf of clients are ignored, even if the client
has Build or administrator privileges. The main connection and its subworld
connection share permissions in the same world. Settings are not saved with
the world or character; a fresh admission starts with the defaults.

For example, to permit interaction but not editing or container access:

```lua
world.setConnectionHasPermission(id, "Container", false)
world.setConnectionHasPermission(id, "Interact", true)
world.setConnectionHasPermission(id, "Build", false)
```

---

#### `void` world.setExpiryTime(`float` expiryTime)

Sets the amount of time to persist an ephemeral world when it is inactive.

---

#### `float` world.expiryTime()

Returns the amount of time an ephemeral world persists when it is inactive.

---

#### `String` world.id()

Returns a `String` representation of the world's id.

---

#### `bool` world.sendPacket(`ConnectionId` clientId, `String` packetType, `Json` packetData)

Sends a raw network packet to a client connected to this world. `packetType` is a case-insensitive packet name
(for example `"EntityInteractResult"` or `"EntityUpdate"`). `packetData` must contain the JSON representation
expected by `Star::createPacket` for that packet. Returns `true` when the packet is queued successfully.

---

#### `bool` world.replaceMaterials(`List<Vec2I>` positions, `String` layerName, `String` materialName, [`int` hueShift], [`bool` enableDrops])

Attempts to replace existing materials with the specified material in the specified positions and layer. Positions with no preexisting material will be skipped. Returns `true` if the placement succeeds and `false` otherwise.

---

#### `bool` world.replaceMaterialArea(`Vec2F` center, `float` radius, `String` layerName, `String` materialName, [`int` hueShift], [`bool` enableDrops])

Identical to world.replaceMaterials but applies to tiles in a circular radius around the specified center point.

---

#### `Json` world.biomeAt(`Vec2I` position)

Returns a json object containing configuation values for the biome generated at the given position.

---

#### `Json` world.blockInfoAt(`Vec2I` position)

Returns a json object containing information about the position in the world's template.

---

#### `bool` world.tryPlaceDungeon(`String` dungeonName, `Vec2I` position, [`DungeonId` dungeonId])

Generates the dungeon at `position` while honoring normal dungeon anchoring rules and returns whether it was placed. Unlike `world.placeDungeon`, a site that cannot fit is not force-placed. An optional dungeon id is assigned to the placed dungeon.
