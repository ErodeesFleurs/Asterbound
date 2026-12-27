# Root

[Lua API](../README.md#asterbound-extensions) · [Base API](../root.md) · [Modding guide](../../modding.md)

The `root` table now contains extra asset bindings and bindings to return the tile variant that is used for material and matmods at any position.

---

#### `unsigned` root.materialVariant(`Vec2U` tilePosition, `String` layer, `unsigned` variants)

Returns the variant index starting from 0 for the material variant used at the specified **tilePosition**. **layer** must be either `"foreground"`, `"background"` or `"platform"`, and **variants** must be the amount of variants the material has, which you can use the vanilla `root.materialConfig` function to fetch.

#### `unsigned` root.modVariant(`Vec2U` tilePosition, `String` layer, `unsigned` variants)

Works like `root.materialVariant` but for matmods.

---

#### `String[]` root.assetsByExtension(`String` extension)

Returns an array containing all assets with the specified file extension.

---

#### `String[]` root.assetsScan([`String` prefix], [`String` suffix])

Scans assets and returns matching asset paths. With one argument, `prefix` is treated as a suffix and all assets ending in it are returned. With two arguments, returns assets matching both `prefix` (for example a directory) and `suffix`. Both arguments are optional; an empty string matches everything.

---

By the way, here's a list of every file extension the game does Special Things™ for when loading assets.

<details><summary><b>File Extensions</b></summary>

- Items: `item`, `liqitem`, `matitem`, `miningtool`, `flashlight`, `wiretool`, `beamaxe`, `tillingtool`, `painttool`, `harvestingtool`, `head`, `chest`, `legs`, `back`, `currency`, `consumable`, `blueprint`, `inspectiontool`, `instrument`, `thrownitem`, `unlock`, `activeitem`, `augment`
- Materials: `material`, `matmod`
- Liquids: `liquid`
- NPCs: `npctype`
- Tenants: `tenant`
- Objects: `object`
- Vehicles: `vehicle`
- Monsters: `monstertype`, `monsterpart`, `monsterskill`, `monstercolors`
- Plants: `modularstem`, `modularfoliage`, `grass`, `bush`
- Projectiles: `projectile`
- Particles: `particle`
- Name Gen: `namesource`
- AI Missions: `aimission`
- Quests: `questtemplate`
- Radio Messages: `radiomessages`
- Spawn Types: `spawntypes`
- Species: `species`
- Stagehand: `stagehand`
- Behaviors: `nodes`, `behavior`
- Biomes: `biome`, `weather`
- Terrain: `terrain`
- Treasure: `treasurepools`, `treasurechests`
- Codex Entries: `codex`
- Collections: `collection`
- Statistics: `event`, `achievement`
- Status Effects: `statuseffect`
- Functions: `functions`, `2functions`, `configfunctions`
- Tech: `tech`
- Damage: `damage`
- Dances: `dance`
- Effect Sources: `effectsource`
- Command Macros: `macros`
- Recipes: `recipe`
</details>

---

#### `String` root.assetData(`String` path, [`bool` allowRemote])

Returns raw asset bytes as a binary-safe Lua string. `allowRemote` defaults to
`false`: embedded paths require an explicit `true`, including on cache hits.
This opt-in does not override `safe.allowRemoteAssets = false`.
Do not execute untrusted returned data with `loadstring`. "Remote" here includes
inline embedded data; it does not imply network downloading.

---

#### `String, Maybe<LuaTable>` root.assetOrigin(`String` path, [`bool` getPatches])

Returns the asset source path of an asset, or nil if the asset doesn't exist. If you specify getPatches as true then also returns the patches for the asset as an array, each element containing the source path and patch path in indexes 1 and 2 respectively.

---

#### `LuaTable` root.assetSourcePaths([`bool` withMetadata])

Without metadata: Returns an array with all the asset source paths.
With metadata: Returns a table, key/value being source path/metadata.

---

#### `Json` root.assetSourceMetadata(`String` path)

Returns the metadata of an asset source.

---

#### `Image` root.assetImage(`String` image)

Returns an image.

##### `String` Image:toDataURI()

Returns the current pixels as a `data:image/png;base64,` URI using standard
Base64 with `=` padding as needed. This does not modify the image. Use
`Image:embed` instead for an in-game asset path.

##### `String` Image:embed(`String` compression, [`String|Json` frames], [`String` framesCompression])

Encodes this Image's current pixels as PNG without changing the Image.
Compression names are ASCII case-insensitive `none`, `zlib`, `zstd`;
`gzip` is decode-only. With omitted or `nil` frames, returns a binary PNG
path usable by image consumers. A string frames argument references an existing
frames asset, or supplies an embedded JSON asset path. Ordinary frames paths
must be nonempty and cannot contain raw `;`, `:` or `?`; embedded paths cannot
contain a subpath or directives.
A JSON frames argument embeds frames data: omitted `framesCompression` inherits
the PNG compression, `text` selects escaped JSON text, and `none`, `zlib` or
`zstd` independently compress binary JSON frames. The last argument is ignored
when frames is absent or a string.

Append `:frameName` to select a subframe and `?directives` to process the image,
after all embedded fields. For example:

```lua
local image = root.assetImage("/example.png")
local path = image:embed("zstd", {frameGrid = {size = {8, 8},
  dimensions = {1, 1}, names = {{"idle"}}}}, "text")
local frame = root.assetImage(path .. ":idle?flipx")
```

Embedded loading follows `safe.allowRemoteAssets` (default `true`).
Decoded payloads and PNG expanded RGBA pixels each have a 64 MiB safety limit;
embedded JSON parsing has depth limit 256. These paths are not compatible with
vanilla or older clients and are not disk storage or network downloads.

---

#### `Json` root.assetFrames(`String` imagePath)

Returns an array containing a `file` (the frames file used for the image) and `frames` (the frame data of the image).

---

#### `JsonArray` root.assetPatches(`String` asset)

Returns a list of asset sources which patch the specified asset and the paths to those patches.

---

#### `JsonArray` root.recentFaults([`int` limit])

Returns a detached snapshot of the local [fault history](../../modding.md#summaries-full-details-and-failure-limits),
most recently observed first. The default limit is 10. Non-positive limits
return an empty array; at most 128 records are retained. Reading does not
consume reports, query a remote server or require the debug overlay.
Poll occasionally, not on every draw.

- `id` is the **notification number**, not an entity ID. A new record or a
  circuit opening can advance it; ordinary repeats can change `count` without
  changing `id`. `trips` counts suspensions. `level` is `Warn` or `Error`.
- `reason` is a short plain-text diagnostic. `operation` identifies the
  failing operation (for example `replace`), falling back to the log context.
- `asset`, `referrer`, `patch` and `frames` are virtual paths without image
  directives. Their `Provider` suffix fields contain package labels, **not**
  a determination of blame. `locations` lists up to eight Lua sites (`source`
  basename, `line`, `provider`); `imageCall` can also include `api`.
- `render` describes the draw request: `id`, `type`, `mode`, `layer`,
  `layerName`, `part`, `slot`, `item`. A replica can have `mode = "Slave"`.
- `entity` describes the gameplay context, which may differ from `render`:
  `id`, `type`, `mode`, `name`, `stage`, `position` at capture,
  `configPath`, `configProvider`, `imagePath`, `imageProvider`.

Missing context is omitted. Text can be shortened; no full stacks, package
directories or entity UUID fields are returned. IDs can be negative, disappear
or be reused across worlds. Resolve the current position only for a matching
live instance and never substitute the notification number for a missing ID.

```lua
for _, fault in ipairs(root.recentFaults(16)) do
  local target = fault.render or fault.entity
  if target and target.id and target.type and world.entityType(target.id) == target.type then
    local pos = world.entityPosition(target.id)
    if pos then world.debugText("%s", fault.reason, pos, {255, 125, 98}) end
  end
end
```

---

#### `Json` root.getConfiguration(`String` key)

Gets a value from the active runtime configuration.

---

#### `Json` root.getConfigurationPath(`String` path)

Gets a value from the active runtime configuration by path.

*Both getters will error if you try to get `title`, as that can contain the player's saved server login.*

---

#### `Json` root.setConfiguration(`String` key, `Json` value)

Sets a value in the active runtime configuration.

---

#### `Json` root.setConfigurationPath(`String` path,  `Json` value)

Sets a value in the active runtime configuration by path.

An empty path cannot replace or erase the configuration document. The
`configurationVersion` key and its descendants are read-only. A JSON null
requests deletion; `false` and `0` are stored as values.

`humanoidHeadRotation` is the boolean used by the **Head Rotation** checkbox
in Options. Changes made by either Lua setter apply to subsequent pose updates
and appear in the menu when it is reopened. Missing or null enables head
rotation; non-boolean values are invalid.

*Both setters will error if you try to set `safeScripts`, as that can break Starbound's sandbox.*

---

### Mod storage

Persistent JSON key/value storage, available with `safeScripts` enabled. This is **not a sandbox between mods**.

- **Source:** without `mod`, access uses the asset provider of the directly calling script, including shared helpers and overridden scripts. Code created by `loadstring` has no default namespace. An explicit `mod` selects the first loaded source in the current asset generation whose `_metadata.name` matches exactly; unknown names error. Both forms resolve the same source identity.
- **Identity:** the namespace uses metadata `name`, or the source basename as fallback. If loaded sources resolve to the same natural namespace (for example duplicate unnamed basenames), the first keeps it and others receive a disambiguated identity. Once assigned, a source path keeps that identity for the lifetime of the Root, even if a full asset reload changes the explicit metadata name that selects it. This does not bypass asset loading's duplicate-mod-name filtering.
- **Scope:** all scripts, characters, worlds and threads in one Root share the store, including its built-in server. Independent installations/processes must use separate `storageDirectory` paths; sharing a directory is not supported. For character/world data, prefix keys with an appropriate stable ID, for example `player.uniqueId() .. ".settings"`.
- **Values:** normal Lua-to-JSON conversion applies; functions and other unsupported values error. `nil` deletes a key. Tables are copied into/out of storage; mutating a returned table does not save it. Use `jarray()` for an empty array. Non-finite numbers are rejected; file integers must fit signed 64-bit range. Stored values may nest at most 255 containers (256 including the namespace object).
- **Limit:** each mod's complete serialized UTF-8 JSON object, including escaped keys, punctuation and nested values, may occupy at most **4 MiB (4,194,304 bytes)**. A rejected set leaves the stored data unchanged.
- **Equal writes:** setting a JSON-equivalent value does not replace the existing value or schedule a write. For example, setting `1.0` over a stored integer `1` retains the integer, including inside an array or object.
- **Persistence:** changes are batched about two seconds after the first pending change and flushed at orderly shutdown. A crash can lose pending changes. Explicit flush waits for all mods' pending writes, including in-flight writes; failure raises an error and retains pending changes for retry. Background write failures are logged.
- **Files:** `<storageDirectory>/modstorage/mod-<lowercase SHA256 of namespace UTF-8>.json`, plain JSON. Read/edit only while the application is closed. Unreadable, oversized or malformed files error rather than becoming empty stores; they are not automatically overwritten. Mod-storage files from other engines are **not imported automatically**.

#### `Json` root.getModStorage(`String` key, [`String` mod])

Returns a copy of the stored value, or `nil` if absent.

#### `void` root.setModStorage(`String` key, `Json` value, [`String` mod])

Stores a value, or removes the key for `nil`. An unchanged value does not schedule another write.

#### `JsonArray` root.modStorageKeys([`String` mod])

Returns the stored keys in no particular order.

#### `void` root.clearModStorage([`String` mod])

Removes all keys in the selected mod's store.

#### `void` root.flushModStorage()

A global write barrier for **all mods**, not just the caller; takes no mod argument. Returns only after pending writes complete, or errors on failure. Source resolution, initialization, file access and JSON errors are propagated by the storage APIs.

---

#### `JsonArray` root.allRecipes(`Maybe<StringSet>` filter)

Returns all recipes.

Optionally apply a filter for recipe groups.

---

#### `String` root.itemFile(`String` itemName)

Returns the asset file path for the specified item.

---

#### `JsonObject` root.speciesConfig(`String` species)

Returns the species config for the specified species.

---

#### `Json` root.systemObjectTypeConfig(`String` typeName)

Returns the `/system_objects.config` entry for the specified system object type.

---

#### `LuaTupleReturn<Json, JsonObject, JsonObject>` root.generateHumanoidIdentity(`String` species, `Maybe<uint64_t>` seed, `Maybe<String>` gender)

Generates a random humanoid identity for the species. `root.generateHumanoid` is an alias.
An explicit seed, including zero, does not advance the global random source. If the seed
is omitted, the call draws one. The optional gender does not change the local draw order.

The other two return values are humanoid parameters and clothing. Native generation
stores the selected option indices in `humanoidParameters.choices`.

---

#### `LuaTupleReturn<Json, JsonObject, JsonObject>` root.createHumanoid(`String` name, `String` speciesChoice, `size_t` genderChoice, `size_t` bodyColorChoice, `size_t` alty, `size_t` hairChoice, `size_t` heady, `size_t` shirtChoice, `size_t` shirtColor, `size_t` pantsChoice, `size_t` pantsColor, `size_t` personality, `LuaVariadic<LuaValue>` ext)

Creates an identity from character creation choices and returns the identity, humanoid
parameters, and clothing. Native creation records the indices in `humanoidParameters.choices`.

Custom creation scripts receive additional arguments in order. When the caller and the
creation script run in different Lua engines, `nil`, booleans and numbers can cross;
engine-owned references such as tables cannot.

---

#### `JsonObject` root.effectConfig(`String` effect)

Returns the config for the status effect.

---

#### `Json` root.materialConfig(`MaterialId` materialId)

Returns a JSON object containing the `path` and base `config` for the specified material by its ID if it is a real material, or `nil` if it is a metamaterial or invalid.

---

#### `Json` root.modConfig(`ModId` modId)

Returns a JSON object containing the `path` and base `config` for the specified mod by its ID if it is a real mod, or `nil` if it is a metamod or invalid.

---

#### `Json` root.monsterConfig(`String` typeName)

Returns the base config for the monsterType.

---

#### `Json` root.biomeConfig(`String` typeName)

Returns a json object of the config, name, and path of the given biome.

---

#### `Json` root.treeFoliageConfig(`String` typeName)

Returns a json object of the config, and path for the given foliage.

---

#### `Json` root.treeStemConfig(`String` typeName)

Returns a json object of the config, and path for the given stem.
