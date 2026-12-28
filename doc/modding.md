# Mod compatibility and diagnostics

[Project overview](../README.md) · [Lua API index](lua/README.md) · [JSON reference](json/README.md) · [Editor setup](lua/stubs/README.md)

- **Porting a mod:** check [compatibility](#asterbound-compatibility-identity),
  [Lua migration](#lua-551-migration) and [resource paths](#bundled-mod-compatibility).
  StarExtensions itself is deprecated; many mods written for it still work.
- **Writing scripts:** see [embedded assets](#embedded-assets), [persistent storage](#persistent-mod-storage)
  and [render-hook timing](architecture.md#presentation-and-tick-owned-effects).
- **Troubleshooting:** check [dependencies](#required-third-party-dependencies),
  [guarded repairs](#guarded-repairs), [diagnostics](#mod-error-diagnostics)
  and [failure isolation](#script-failure-isolation).

## Asterbound compatibility identity

Asterbound is the current product; OpenStarbound is the upstream and compatibility API/protocol source. Branding, network compatibility, matching assets and save compatibility are separate concerns.

| Boundary              | Current contract                                                                                                |
| --------------------- | --------------------------------------------------------------------------------------------------------------- |
| Network versions      | Starbound protocol `747`, OpenStarbound extension and stream version up to `21`                                 |
| Handshake             | `brand = "Asterbound"`; `openProtocolVersion`, compression negotiation and optional capabilities                |
| Mod/resource identity | `asterbound_base`, `asterbound_compat`; owned virtual paths use `asterbound`, while entity IDs remain unchanged |
| Script/input identity | `Asterbound` script contexts and the `asterbound` input group                                                  |
| Public protocol APIs  | `clientOpenProtocolVersion` / `serverOpenProtocolVersion`                                                       |
| Save identifiers      | `SBVJ01` save header and `World4` world identifier                                                              |

The server advertises its maximum extension version. The client replies with
the lower of the two versions. Neither endpoint selects layouts above its own
maximum. Forced vanilla connections use version `0`; `requireLatestVersion`
rejects downgraded sessions, including explicit legacy requests. A matching
version does not guarantee identical assets or save compatibility.

| Extension | Wire changes since 18                                                                                                              |
| --------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| 19        | Status effect animators carry `includeBack` after the animation config.                                                            |
| 20        | `WorldStart` carries build, interaction and container permissions. `WorldPermissionsUpdate` changes one permission for that world. |
| 21        | Same field layout as 20 in OpenStarbound v0.1.16; no string transcoding.                                                           |

Asterbound-only features such as status-effect names, subworld retirement and
main-world batching still require separate capability agreement. Changing the
extension number alone does not enable them.

The server enforces [world permissions](lua/asterbound/world.md) even for
legacy peers. Before extension 20, a client cannot display all restrictions:
the server marks common terrain IDs (0–9 and the reserved dungeon IDs) as
protected for a non-builder. This affects only that client's view, not the
world's dungeon protection. Other areas may still appear editable. Older
clients can predict actions the server rejects; object placement has no
acknowledgement, so an item spent locally cannot always be recovered.

Save migration versions (including mod sub-versions) are unsigned 32-bit
integers, from `0` through `4294967295`. Out-of-range script filename components
and fractional or out-of-range JSON versions are errors, not aliases for another
version. A standalone record stores its sub-versions after its body; older records
without that trailer remain readable. Installed migrations run at each reached
main version, including the final one. Removed mods' sub-versions are preserved.

The extension version selects the packet and nested entity field layouts; it is an unsigned 32-bit value. It does not grant access to another player's inventory. Cached entity deltas must also distinguish the recipient's inventory visibility, even for two clients using the same extension version.

Status properties use a full property object for extension versions 0 and 1, including when a delta is needed. Later versions use map change records. A relay encodes newly added dynamic elements for the receiving peer; it does not forward opaque bytes from the sending peer.

Status-effect names replicate only when the server offers `asterboundStatusEffectNames` and the client echoes it. The numeric version alone never enables the extra field. Older peers still exchange effect timings, but unnamed replica entries do not satisfy name-based queries.

Brand artwork and scripts change the asset digest. A server requiring identical assets can reject an otherwise wire-compatible client. Do not disable this policy globally or advertise digest equality; deploy matching assets, or explicitly allow the difference on both endpoints when appropriate.

### Scope of interoperability evidence

Linux TCP checks with OpenStarbound `90296aed875c749bdc465eb8b0ce1d74faa511a9`
predated the asset identity reset and explicitly allowed differing extension
assets. They do not establish current metadata compatibility, full gameplay,
other upstream versions, native Windows/macOS or Steam/Discord interoperability.

## Lua 5.5.1 migration

Compound assignment, safe navigation, `math.round` and `math.copysign` remain available. They are runtime extensions, not a guarantee of support in other engines or a system Lua interpreter.

| Migration point               | Action or behavior                                                                                                                     |
| ----------------------------- | -------------------------------------------------------------------------------------------------------------------------------------- |
| `global`                      | Asterbound accepts both legacy names (`local global`, `data.global`) and Lua 5.5 declarations (`global foo`, `global function foo()`). |
| Loop variables                | Asterbound accepts legacy writes to loop controls. For unmodified Lua 5.5, declare a local copy at the start of the loop body.          |
| Lua 5.3 bytecode              | Rebuild it for the target runtime; do not reuse old bytecode.                                                                          |
| Finalizers and random numbers | Finalizer errors become warnings; `math.random` sequences may change.                                                                  |
| Text templates                | Use `<name>` and `<<` for a literal `<`, not brace-format placeholders.                                                                |

In `for i = 1, n do` or `for i, value in ipairs(items) do`, assigning to `i`
changes the value seen by the body and its closures, not the next iteration.
This works for arbitrary mod sources, including `require` and `loadstring`,
without rewriting files. The second and later generic variables are already
writable. Explicit `<const>` declarations remain read-only.

To check a script against Lua 5.5's loop restrictions without executing it,
use `local ok, chunkOrError = pcall(loadstring, source, name, nil, true)`.
This option applies only to the supplied source, not its dependencies.

Legacy scripts can use `unpack` (the same function as `table.unpack`) and
`math.atan2`, `math.pow`, `math.log10`, `math.cosh`, `math.sinh` and `math.tanh`.

In game script contexts, `_SBLOADED[path]` reads `true` for a loaded module
and `nil` otherwise. Set a key to `nil` or `false` to run that entry again
on the next `require(path)`, or `true` to skip it. This affects only the
current context, not dependencies or compiled code. Use indexed access:
replacing the proxy table does not reset the loader. Cycles remain errors.

Use the [Lua API index](lua/README.md) to find the script host and related tables, and the [stub setup guide](lua/stubs/README.md) for LuaLS. Editor completion is not proof that an API exists in a particular runtime context.

## Embedded assets

[`sb.embedData`, `sb.embedJson`, `sb.embedText`](lua/asterbound/utility.md#embedded-asset-generation)
and [`Image:embed`](lua/asterbound/root.md#image-rootassetimagestring-image)
generate inline `/opensb_data;` asset paths. This is not new disk storage and
does not perform network downloads. Generation is independent of configuration;
loading requires `safe.allowRemoteAssets`, which defaults to `true`. Set it to
`false` to reject all such loads. Raw script byte reads remain disabled by
default even when loading is enabled: use `root.assetData(path, true)` only for
trusted data, never as an unchecked `loadstring` source.

Typed JSON, image, audio and font consumers can use compatible embedded data.
Images are encoded as PNG; optional frames may reference a frames asset or
embed JSON frames, and subframe/directive suffixes follow the complete path.
Generated compression modes are ASCII case-insensitive `none`, `zlib`, `zstd`;
`gzip` is decoding-only. Decoded/decompressed payloads and PNG expanded RGBA
pixels each have a 64 MiB limit; embedded JSON parsing is bounded to depth 256.
Use matching capable clients and servers: vanilla and older clients cannot
consume these paths.

## Image directive limits

Asterbound limits the images a directive chain actually builds, not the length
of its text. Each intermediate image can be up to 16,384 pixels on either axis
and 64 MiB (16,777,216 RGBA pixels). The chain has a shared processing budget
of 134,217,728 pixel samples. Interpolation, border searches and multiple mask
or blend inputs cost more than a plain pixel pass. A `?replace` palette is one
pass regardless of its number of colors. When a nearest or bilinear scale and
crop are fused, only the resulting window counts.

Over-budget assets follow the normal missing-image policy. `image:process()`
raises a Lua error and leaves its source intact. Text glyphs retain the last
safe result under smaller limits (512 pixels per axis, 256 KiB, 4,194,304
samples and an eight-pixel border radius). These limits do not apply to
loading an unmodified sprite sheet.

## Planet terrain sampling

New planets use adaptive sampling for smooth terrain density. Sharp displacement
can still move the sampling point one tile at a time. Discrete terrain such as
islands, worm caves and karst, dungeon terrain overrides, ores and biome
materials keep their individual tile rules. No `.terrain` changes are required.
Smooth Perlin cave fields can use four- and two-tile spacing. Near tunnel edges,
in blended regions and where caves fade out near the surface, the engine uses
tile-resolution samples instead. Foreground and background retain separate seeds.

The planet template records `terrainSamplingVersion` (2 for new worlds).
Version 1 keeps adaptive terrain with tile-resolution caves. Templates with
version 0 or no field keep their original sampling rules, including in
unexplored regions. Do not remove or change this field when editing a save:
adjacent sectors could otherwise use different contours.

## Exploration and terrain generation

`worldGenerationBudgetUs` in `/worldserver.config` sets the per-world soft
limit for queued terrain work in a tick (default `6000` microseconds). The
server shortens the slice on busy ticks, gives visible sectors first service,
then prepares terrain in the direction of travel. Viewers take turns within
each priority class. Extra turns between normal generation ticks use spare CPU
and stop under shared memory or storage pressure. When multiple players are
waiting and the local prefetch allowance is exhausted, asynchronous generation
can still advance one foreground step without prefetching. The fidelity level cap applies to
each turn. `0` restores fixed-cadence generation without terrain prediction.

This is not a hard frame-time limit. A scheduled turn can finish one generation
step even when out of time. Natural microdungeon searches can pause after a
rejected site, but a building being painted is never split between ticks.
Changing direction or leaving drops unneeded camera requests, not explicit
script requests or completed terrain. Synchronous region generation does not
use this budget. Dungeon residents have their own budget below.

For a cold warp the player stays in the source world while the destination
prepares its landing region, even if nobody is there yet. Once ready, transfer
can proceed immediately. After 100 ms the server finishes outstanding landing
work synchronously; that time is not a cap on the entire warp.

`asyncSectorGeneration` (default `true`) prepares terrain, caves, biome
decorations and microdungeon placement candidates between ticks when spare CPU
is available. The server checks the current terrain and existing construction
before applying a sector. Placement, entity creation and script callbacks stay
on the world thread. Set it to `false` to keep predictive scheduling but compute
the sectors synchronously. Fixed cadence (`worldGenerationBudgetUs: 0`), replay
and direct synchronous generation do not depend on background completion.

In asynchronous mode the budget is a ceiling. A world that exceeds its tick
interval reduces the terrain share (down to one quarter) and restores it
gradually when updates finish early. Players share the same background work
for overlapping views. The server shortens the prediction distance when
recent plans often go unused; this does not change the visible window.

At high speed, asynchronous generation also narrows the side and rear margins
for natural monster spawning. This starts when half a second of travel exceeds
`windowActivationBorder` in `/spawning.config`. Each player still activates
their whole view and the border ahead of them. Slowing down restores the full
margin. Existing monsters keep their normal lifetime; dungeon residents and
scripted spawns are unaffected.

## Dungeon inhabitants

On newly generated terrestrial planets, ordinary persistent dungeon NPCs and
monsters can start their scripts when their sector first finishes generating,
rather than when the planet is created. Their variants are selected during
placement. Buildings, wired objects, containers and stagehands are still placed
immediately. Mission worlds, microdungeons and scripted `world.placeDungeon`
calls keep immediate spawning.

During exploration the server prepares nearby residents ahead of the camera.
`dungeonActorBudgetUs` in `/worldserver.config` is a shared per-world budget
in microseconds per tick (default `2000`; `0` disables preheating and batching).
In asynchronous mode, time spent on entities, weather and terrain reduces
the time left for additional residents. At least one ready resident can start.
Each resident finishes initialization before the budget is checked, so a single
expensive script can exceed it. Residents can start on different ticks. A sector
is not reported active until all its residents are ready. Synchronous generation
and player arrival still finish the requested region immediately.

If a dungeon needs to find a resident before anyone visits it (for example, a
quest looks up an ID assigned by `init`), set `"deferDungeonActors": false`
in its `.dungeon` **metadata**. In addition to `persistent`, NPC brushes may
tune these `scriptConfig` fields without forcing immediate spawning:
`noticePlayersRadius`, `guard.patrolDistance`, `merchant` (`storeRadius`,
`categories`, `priceVarianceRange`, `numItems`), `sit` (`searchRadius`,
`moveTimeLimit`), `sleep` (`searchRadius`, `moveToBedTimeLimit`) and
`work.searchDistance`. Other overrides, explicit identities and NPCs configured
with `keepAlive` still use immediate spawning. The flag
affects new placements only. Back up worlds before opening them in older
engines: they do not know about residents still waiting in world metadata.

## Persistent mod storage

Use [`root.getModStorage`, `setModStorage`, `modStorageKeys`, `clearModStorage` and `flushModStorage`](lua/asterbound/root.md#mod-storage) with `safeScripts` enabled. Default access follows the directly calling asset script's provider, not its Lua context; shared helpers and overrides therefore matter. Dynamically generated `loadstring` code has no default namespace. An optional mod name selects the first loaded `_metadata.name` match and errors if unknown. This is not a mod-to-mod sandbox.

Data is shared per Root and `storageDirectory`, across characters, worlds, threads and the built-in server. Use character/world ID key prefixes for narrower scope, and separate storage directories for independent installations/processes. Values are JSON copies; `nil` deletes. Each mod's complete serialized UTF-8 JSON object is limited to exactly 4 MiB (4,194,304 bytes), including escaped keys, nested values and punctuation, with oversized sets rejected unchanged. Values may nest at most 255 containers (256 including the namespace object); non-finite numbers and file integers outside signed 64-bit range are rejected.

Pending writes are batched about two seconds after the first change and at orderly shutdown. `flushModStorage()` waits globally for all mods' pending/in-flight writes; failures error and retain pending changes for retry, while background failures are logged. Crashes may lose unflushed data. Files are plain JSON at `<storageDirectory>/modstorage/mod-<lowercase SHA256 of namespace UTF-8>.json`; edit only while closed. Bad files error rather than being silently emptied or overwritten. OpenStarbound's old mod-storage files are not automatically imported.

## Bundled mod compatibility

### Loading the bundled sources

Physical names and metadata dependency names serve different purposes:

| Repository source          | Distribution pack       | Metadata `name`     |
| -------------------------- | ----------------------- | ------------------- |
| `assets/asterbound`        | `asterbound.pak`        | `asterbound_base`   |
| `assets/asterbound-compat` | `asterbound-compat.pak` | `asterbound_compat` |
| `assets/asterbound-legacy` | `asterbound-legacy.pak` | `opensb_base`       |

Normal scanning loads the bundled sources together; Nix installs sibling
directories. Explicit `assetSources` must include the desired packs by their
physical names. Load matching [engine and asset versions](releasing.md#packaging-and-version-metadata).
`asterbound_base` requires `base` and loads early so that negative-priority mods
cannot pull patches ahead of their targets.

- Migrate owned `opensb` path segments to `asterbound` in imports, patches and
  resource references, including `/asterbound/modicon.png` and
  `/binds/asterbound.binds`. There are **no old-path aliases**. Keep entity IDs unchanged.
- Target `Asterbound` instead of `OpenStarbound` in `genericScriptContexts`,
  `universeScriptContexts` and `scriptContexts`. Update binding patches and
  `input` calls to use `asterbound` instead of `opensb`. On startup, saved bundled
  actions move to `modBindings.asterbound`; existing new entries (including
  explicit unbinds) win. Other mods' entries stay in their original group.
- The metadata-only `opensb_base` marker preserves dependency ordering, not
  assets or source lookups. Remove old packs and duplicate markers. Change
  `opensb_compat` dependencies to `asterbound_compat`.
- On immutable installations with the current identities, a later-scanned
  `mods/asterbound-compat.pak` replaces the bundled source by name. Restart
  after changes. Remove temporary overrides once the distribution catches up;
  otherwise an old local pack can mask updates. This is not an upstream
  OpenStarbound drop-in.
- Style the [chat pane](lua/asterbound/chat.md#presentation-and-storage)
  through `chatColors`. Set `optionBackground` in `/interface/asterbound/shaders/shaders.config`
  for the shader editor's option rows and banner.

### Legacy material sort keys

At `postLoad`, effective negative signed 32-bit `zLevel` values on `.material`
and `.matmod` become unsigned sort keys (`-1` becomes `4294967295`). Local
overrides win; shared templates are unchanged. Later edits are not rescanned.
Check the log for `asterbound_compat` and `Normalized legacy zLevel`.

### Widget font sizes

Labels, buttons (including radio buttons) and text boxes truncate nonnegative numeric
`fontSize` values **before** interface scaling, including widgets created from Lua.
For example, `8.5` at 1.5× renders at 12 pixels. Values below 1 suppress label and
button text; text boxes require at least 1. Numeric strings need the asset compatibility
pass below and are not accepted directly by widget constructors.

### Compatibility by asset format

These rules affect loaded assets, not installed files. They can apply to new versions.

| Format        | Behavior and limits                                                                                                                                                                                                                                                                                                                                 |
| ------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| UI            | In recognized layouts, numeric strings become numbers and invalid sizes use widget defaults. Valid fractional `fontSize` values stay intact until widget creation. In paired item-list price/name rows, sizes truncating to zero hide the label unless visibility is explicit. Script `data` is untouched. |
| Help          | A heading can use a single legacy `%s` for `<commands>`, not multiple or escaped placeholders.                                                                                                                                                                                                                                                      |
| Damage teams  | Legacy numbers in supported monster, NPC and unambiguous Tiled parameters truncate and wrap into `0–255`. This does not rewrite arbitrary script data.                                                                                                                                                                                              |
| Images        | Projectile PNG `frames` and material-item `inventoryIcom` can supply missing `image` and `inventoryIcon` respectively. The PNG must exist.                                                                                                                                                                                                          |
| Object lights | Non-positive `flickerPeriod` disables flicker, not light. Negative variances become zero for positive periods. Explicit `lightType` wins; `PointAsSpread` affects only legacy emitters without it and without `pointLight: true`.                                                                                                                   |

### Guarded repairs

Targeted fixes check the provider and the relevant content, not the release
number. The versions below are examples of reviewed releases. Lua repairs can
survive unrelated changes when the same edit sites still match. Selected
translations, missing resource references, palette typos and reversed debris
velocities are checked against the affected fields, not the entire file.
An ambiguous or incomplete match is skipped. Layout migrations, binary artwork
and destructive operations still require verified content. No Workshop packages
or saves are rewritten.

Some Workshop mods check for `genericScriptContexts.OpenStarbound` before
enabling their features. The compatibility pack redirects those checks to
`Asterbound` for Save Inventory Position, inventory scrambler, Persona Roleplay
Suite, Animis Avatar Suite, Show Item Names!, Lagless Pixel Printer!, Quick
Commands!, Dynamic Proximity Chat, Infinite Inventory and Spawnable Item Pack.
It does not register a second player script or advertise OpenStarbound to
other mods. For new mods, check for the API you need instead of an engine name.

Examples, not a guarantee for an entire mod or collection:

| Mod and known versions                                                                                          | Repair                                                  | Boundary                                                                                                                        |
| --------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------- |
| [Multipass](https://steamcommunity.com/sharedfiles/filedetails/?id=3526809885) 2.15.1                              | Check optional addon panes before loading them           | Targets Arcana 1.4.2.10. |
| [Frackin' Universe](https://steamcommunity.com/sharedfiles/filedetails/?id=729480149) 6.5.8                     | Lua, SAIL, item network, palette, timed effects and Ice Ball animation | Ice Ball requires the original four-frame sheet and layout. Standalone Frackin' Races fixes are separate. |
| [Galaxy in Conflict](https://steamcommunity.com/sharedfiles/filedetails/?id=2754886445) v4.3.2a                 | NPCs, helicopter, loot and optional integration recipes | CN United Front GIC 3.1.1 has separate rules. Missing `gic_cain_teleporterbomb` is not supplied.                                |
| [Halloween](https://steamcommunity.com/sharedfiles/filedetails/?id=787822075) 1.5.6 | Pumpkin bombs use vanilla shrapnel physics for their fragments if the custom preset is missing. | Only the verified redundant copy is removed. Existing physics presets take precedence. |
| Futara's Dragon Engine 1.547 / 2.012 | Loader cycle and music lookup | Does not supply music or shaders. Use a release with native Vulkan support. |
| Futara's Dragon Engine (tested on 2.106) | Keep player-following Canvas graphics aligned with the displayed character, including after a stall | Uses the displayed player position when the Canvas anchor is recognized. Other matching hooks use frame timing. Clients without `camera.renderInterpolation()` keep the mod's timing. |
| [Stardust Core Lite](https://steamcommunity.com/sharedfiles/filedetails/?id=2512589532) Beta v0.1.5h-aa94060 | Restore mouse wheel scrolling in Quickbar and other metaGUI panes | Requires the matching builder, core and widgets. The mod's scroll mode, animation and drag controls still apply. |
| [Classic Quickbar](https://steamcommunity.com/sharedfiles/filedetails/?id=2957136802) 1.3.1 / Quickbar Plus 2.3 | Repeatable script loading                               | Install a listed prerequisite such as Stardust Core Lite. The original keybind starts unassigned.                               |
| [RPG Growth](https://steamcommunity.com/sharedfiles/filedetails/?id=1115920474) 2.01HF                          | Finite effect renewal                                   | RPG Growth AI 1.1 separately allows projectile discovery to lag one tick.                                                       |
| OpenUI 1.1.2 / 1.1.3, Cyberpunk 77 UI and HUD 1.1                                                               | Settings and theme adapters                             | Changed layouts are not assumed compatible.                                                                                     |
| [Star Custom Chat](https://steamcommunity.com/sharedfiles/filedetails/?id=3208917628) 2.3.0 / 2.3.1             | Managed pane uses the mod's layout, plugins and editor  | No old upstream pack or server installation needed.                                                                             |
| The Forge: Blade Dance 0.7.1                                                                                    | Absolute image paths for crafted weapons                | Does not migrate previously saved descriptors.                                                                                  |

**Keep GIC and FU characters and universes separate.** The repairs do not make
the overhauls compatible; see [FU's incompatibility list](https://frackinuniverse.miraheze.org/wiki/Incompatible).
GIC does not require [Otherworlds](https://steamcommunity.com/sharedfiles/filedetails/?id=3731148374).
Known integration recipes are skipped when prerequisites are absent; existing
workstations are not removed and missing items are not invented.

### Checking the active rules

Check the [compatibility sources](../assets/asterbound-compat/scripts/asterbound/compat/)
and [collection index](../assets/asterbound-compat/scripts/asterbound/compat/collection.config)
for exact editions, providers and affected assets. Only groups with an installed
provider are read. Startup reports each mod and phase. To see individual paths,
set `verbose` to `true` in `/scripts/asterbound/compat/diagnostics.config`
before loading the source, then restart.

| Log status     | What to check                                  |
| -------------- | ---------------------------------------------- |
| `registered`   | Reference checked when the asset is read       |
| `unsupported`  | Workshop ID mismatch                           |
| `overridden`   | Another source owns the effective file         |
| `unverified`   | Missing source or unmatched content or structure |
| `dependency`   | Missing or changed prerequisite                |
| `missing-slot` | Patch not registered on this target            |
| `divergent`    | Registrations not proven equivalent; both kept |

Rebuild the engine and compatibility source together when changing the
[asset APIs](lua/asterbound/assets.md). Run the [compatibility checks](testing.md#compatibility-rules)
before distributing custom rules. Clearing caches alone does not retry a
retained asset error; hot reload permits a repaired asset to load.

## Required third-party dependencies

The compatibility pack does **not** download, install or fabricate dependencies.

| Affected mods                          | Required base mod                                                                                                                                                  | Asset source to check in the log |
| -------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------- |
| Voyage addons                          | [Voyage](https://steamcommunity.com/sharedfiles/filedetails/?id=2957477338)                                                                                        | `MWHArcanaAddon`                 |
| Neia harpoons                          | [Elithian Races Mod](https://steamcommunity.com/sharedfiles/filedetails/?id=850109963)                                                                             | `Elithian_Races_Mod`             |
| Metal and Figurines custom collections | [Custom Collections UI](https://steamcommunity.com/sharedfiles/filedetails/?id=760881689) ([upstream source](https://github.com/NotMrFlibble/CustomCollectionsUI)) | `CustomCollectionsUI`            |

Voyage's missing items, builders and NPC scripts are not fabricated. Neia's harpoon physics preset and return sound are absent from Neia itself; the compatibility source does not redistribute the missing audio or substitute unrelated sounds. Installing Elithian also installs its gameplay content.

After installing dependencies, restart and check the actual asset-source names. A translation or addon with a similar name is not the base mod. Alternatively, disable the addons requiring the missing base rather than manufacturing its items or scripts.

## Mod error diagnostics

### Reproducing and collecting logs

Use [separate storage, mods and logs](building.md#runtime-paths-and-data-import).
Start `asterbound -loglevel debug` or `asterbound_server -loglevel debug`
**before** reproducing. `-verbose` enables stdout, not Debug; `-quiet` disables
stdout, not the log file. If console output fails, logging continues in the
file. Keep the first failure, its full traceback and the
loaded asset-source list. Later errors may be consequences.

### Identifying a failing entity

For errors returned by entity creation, initialization, updates, removal or rendering,
look for `Entity` and `Stage`. The report includes the runtime ID, authority and
position when available. A failed network create may identify the incoming ID
before it has a position. `ClientSubWorld` identifies a local client world slot,
not a celestial address. Player UUIDs are omitted from the entity fields.

`Origin connection` and, when known, `Origin player ID` identify the client
operation that created the entity in this world. These are historical runtime
IDs, not the current owner or a persistent player identity. A later message can
come from a different player. Replicas need not know the original creator.

The entity is the innermost one reporting the failure, not necessarily the source
of damage or the mod responsible. For example, if one NPC calls a second NPC's
script and that script fails, look for the second NPC. Entity-owned scripts
include this information in `Lua session failure` even when the game recovers.
`Stage` distinguishes message handlers (`lua.message`), function calls
(`lua.invoke`), updates (`lua.update`) and completion callbacks (`lua.callback`).
For equipment and status scripts the entity is the wearer, not the item or effect.
World and interface scripts have no implicit entity owner.

`Name` is the internal type or item identifier, not a player's display name.
`Config` and `Config provider` identify the base definition selected by the
catalog, independently of the failing Lua script or nested asset. An override
can change the reported type without changing the file that was used. These
fields do not identify which patch changed a particular value. Inline or
restored data without a known definition omits that attribution. For plants,
`Image provider` identifies the currently indexed sprite, not the plant's author.

Depending on the entity, the report can include species, level and variant
seed, equipment names, stack size, tile and orientation, projectile source ID,
occupied vehicle seats or stagehand scripts. Seat names are defined by the
vehicle; a passenger is not necessarily the driver. The snapshot excludes
player names, item parameters and script storage.

`Trigger chain` lists the events leading to the failure, oldest first. Read it
separately from `Entity`: a projectile can be spawned by another projectile,
have a different shooter and damage a third entity. Damage, status effects,
script calls, messages, timers, promise callbacks and worker threads retain
their local origins even if a caller has since disappeared. A numeric ID alone
does not identify the current occupant of that ID. Repeated steps are folded;
the log marks cycles and omissions beyond the last 12 steps. The chain does
not include message arguments, travel in network packets or persist in saves.

`Status effect duration` warnings identify an ignored or clamped timer, the
effect name, requested duration, maximum and source ID. The `.statuseffect`
provider defines the effect; another mod may have supplied the timer. Check
the trigger chain before attributing the request to that provider.

### Troubleshooting an entity failure

1. Start at the first error after reproducing the problem. Note the reason,
   `Entity`, `Stage`, world and position. Match the runtime ID **in that world
   at that time**; IDs can be reused after removal or travel.
2. Check `Script` and the line number first. Compare its provider with `Config
provider`. A mod can supply the definition, a different mod the failing
   script, and a third the caller. For JSON failures, check the JSON path and
   actual value before investigating candidate patches.
3. Read `Trigger chain` from the bottom up to find the last caller you control.
   For example, `message "arm"` followed by `onCompletion` and `lua "callback"`
   means the callback failed later. Check the reply and whether its target
   still exists, not just the update loop that delivered it. For projectile
   damage, distinguish the shooter, the projectile and the affected entity.
4. Reproduce with a separate storage directory and the smallest set of mods
   that still fails. Do not remove content mods from a live save. Compare
   the first failure with and without the suspected override.

Include the game and mod versions, steps and first diagnostic. Review paths and
script-provided text for personal information before sharing.

### What provider information means

| Field                  | Identifies                                                                                                                               |
| ---------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `Lua source providers` | Sources of the loaded stack frames, including coroutine errors. Generated code may have no provider.                                     |
| `Asset provider`       | Effective file, not necessarily the patch that changed a field. For duplicate materials or liquids compare `first declaration provider`. |
| Patch provider         | The executing JSON or image patch, even when another source overrides the same path.                                                     |
| `Config provider`      | The selected base definition, which can differ from the script, nested asset and caller.                                                 |

Image and audio errors report the effective asset provider even when a
placeholder is used. For frame errors, `Frames` and `Frames provider` identify
the selected layout, which may be a shared `default.frames` from another mod.
`Candidate patch` and `Candidate frames patch` list registered patches, not
proof that they ran or caused the error. In particular, the PNG provider does
not identify who supplied a bad image directive or requested a missing frame.

`Referenced by` identifies the definition that requested the image or sound,
and `Referrer provider` identifies the source of that definition. For example,
a missing frame can name an animation, its sprite sheet and a separate frame
layout. Check the animation's frame count before blaming the sheet provider.
A definition may use merged, patched or dynamically supplied values. This is
not proof of which patch wrote the value or which player displayed it.
Requests without a known local definition omit these fields.

A failed image or sound has a local `media #` number. Look for `Additional
requester` with that number to find other consumers, including requests
that shared a background load or reused a cached placeholder. The first
error gives the cause and, for a failing image directive, its operation.
Long directive chains (over 256 bytes) are shown as a count and fingerprint.
Enable Debug **before reproducing** to see the first full locator in the
details. The fingerprint describes that example, not every later request.

Changing a valid prefix can produce many distinct images with the same
decoder error. For ordinary media failures the game remembers up to 128
recent causes per asset generation, distinguishing files, frames, operations
and error messages. New callers share the report number; after eight known
callers there is one omission notice. At 64 failed loads and each doubling
thereafter, a short count replaces another copy of the error. Drawing a
cached placeholder is not a new failed load. Reloading assets starts fresh.

For images and sounds requested while rendering, `Render entity` identifies
the runtime entity ID and its `Master` or `Slave` role, not a player name or
UUID. `Render layer` shows the packed world layer number and its group when
known. Portraits and requests made before a layer is chosen may have no layer.
`Render part` identifies the sprite or animator part. `Equipment slot` gives
the visible slot and internal item ID when known, including cosmetics and
held items. Two slots can display the same image. These fields describe the
consumer, not who authored a directive, sent a packet or created the entity.
They are local diagnostics and do not travel with serialized images.

`Lua image call` gives the local API, script path and line that submitted an
image or directive, even if drawing happened later. `Lua image provider` names
the package that supplied the script when known. For example, a bad color
reported at `addDrawable` may have come from an item parameter or a network
message. Check what that line passed to the engine; it need not be the line
that assembled the string. A native request, generated Lua chunk or remote
appearance may have no local call site. These fields are not sent over the wire.

A provider identifies the source, not necessarily the cause. Check the most
specific nested path first. For animation failures inspect the named state and
its [frame count and cycle](json/asterbound/animation.md#state-timing).

### Summaries, full details and failure limits

Ordinary entity messages are capped at 8 KiB before the prefix. Debug includes
original exception chains, Lua tracebacks and native stacks, not discarded
trigger history. Bootstrap failures can precede log settings. See [log rotation](building.md#configuration-and-logs).

Use `/faults` in game to review the two most recent warnings or errors;
`/faults 2` shows the next page. The count is the number of occurrences,
and `trips` counts how often an operation was suspended. New alerts share
a five-second HUD notice, at most once every 15 seconds. The history is
local to this client, not a query to
the multiplayer server. Look for the operation, reason and available sources.
A package supplying an asset is not necessarily responsible for the request
that failed. Keep the log for the full report.
Lua overlays can use [`root.recentFaults()`](lua/asterbound/root.md#jsonarray-rootrecentfaultsint-limit)
to read structured records, including the rendering entity ID when known,
instead of parsing chat text.

Structured warnings and errors from native content, Lua and patches share
a history of up to 128 distinct faults. Matching repeats are counted; the
next match after five seconds reports the additional count. A different
provider, script line or trigger chain gets a separate report. Moving an
entity does not by itself create another report. Reload, Lua restart or
enabling Debug can produce a fresh first report. Ordinary `sb.log*` messages,
plain I/O failures and errors combined with cleanup failures are not folded.

After three consecutive matching failures, a repeatedly failing visual
operation can pause for five seconds. A failed retry extends the pause.
Recreating the component, changing equipment on the affected character
or reloading content can allow an earlier retry. Counts reflect reported
failures, not skipped frames. This does not pause gameplay, retry consumed
events or change `pcall`.

## Script failure isolation

Ordinary load, initialization, update, message and shutdown-hook errors disable
the affected gameplay script session until reinitialization. `eval` failures
leave a usable context. Hosts can continue native work; a failed message can
return unhandled without disconnecting the sender. Scripts sharing the same
component can fail together, including a main AI script and a mod extension.

A registered callback belongs to its issuer, not the target pane. Retirement
revokes it; failure disables the issuer. Asset acquisition, host setup, storage,
cleanup, thread and logging failures still propagate. If script and cleanup both
fail, both diagnostics survive and the infrastructure failure takes precedence.

Bad optional sounds, cursors and cinematics need not end a session. Invalid
`playCinematic`, `playAltMusic` or `stopAltMusic` requests reject the promise.
Invalid preferences keep the last usable value. Device loss, mixer failure and
failed frame submission are not preference errors. A rejected login permits
retrying the connection, not continuing a disconnected world.

## Content failure isolation

A rejected throw (unknown projectile or invalid projectile data) cancels that
attempt. A failed insertion must refund the reserved stack before play can
continue. Release the button before trying again. A successful insertion is
not undone if a later callback fails. Malformed consumable effect lists are
rejected before applying effects or consuming the item.

A bad entity sprite can show an error marker even on the local player. Invalid
lights and inspection highlights can be omitted independently. A malformed
interaction window can be rejected without leaving the world. Check the log
for the failed operation and its asset or entity context.

These are local recovery points, not a general option to ignore errors.
Failed rollback, loss of the graphics device and invalid world state still
propagate. An error after gameplay changes have been committed is not a
request to repeat the action.

Each `player.config` `genericScriptContexts` entry has its own session. A Lua
error in one entry retires its handlers and buffered movement controls, not
the player or other entries. A missing teleport animation does not cancel the
warp. A status effect can remain active without its animation. Unknown effect
sources are skipped until removed and requested again; a missing mount can
start emitting when its position becomes available.

Natural spawning and dungeon population can skip a bad monster or NPC before
it enters the world. Other candidates still run. Skipped residents are not
queued again when the sector is saved and reopened. Check the log for the
rejected type and location. Entity registration, world storage and terrain
generation failures are not treated as bad spawn definitions.

A bad particle, light or sound in a group of effects can be skipped without
cancelling the other events or the action that triggered them. For example,
a projectile can still spawn its children, a chest can still open and an
instrument can play the next note. Repairing an asset does not replay skipped
events. Check the warning for the rejected effect. A failure to deliver a
valid event is not treated as a bad asset.

In multiplayer a bad remote replica can be skipped or removed without a
death effect. Later updates cannot restore it: the sender must provide a
new full creation. If a player cannot be admitted or a replacement would
mix two different baselines, the affected connection can be closed. Large
updates may be replaced by a fresh snapshot instead of being forwarded to
every observer. A rejected entity message can fail its own promise without
cancelling other requests.

If a world stops, visitors can return to their own ships. A failed ship
load is not permission to replace the ship with an empty one. If no safe
destination is available, the affected player can be disconnected.
