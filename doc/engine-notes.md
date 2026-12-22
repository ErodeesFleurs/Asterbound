# Engine behavior and implementation notes

[Project overview](../README.md) · [Development guide](development.md) · [Tests and benchmarks](testing.md) · [Mod compatibility and diagnostics](modding.md)

Use this page to understand observable engine behavior and runtime ownership.
For implementation rules, see the [development guide](development.md); for test
commands and measurement limits, see [tests and benchmarks](testing.md).

- [Parametric table thresholds](#parametric-table-thresholds)
- [Subsystem behavior and upstream sources](#selected-upstream-optimizations-and-fixes)
  - [Image processing](#image-processing)
  - [Asset and texture caches](#asset-and-texture-caches)
  - [Gameplay catalogs and physics](#gameplay-catalogs-and-physics)
  - [Text layout](#text-layout)
- [Audio playback](#audio-playback)
- [Network and frame preparation](#network-and-frame-preparation)
- [Steam game info](#steam-game-info)
- [Independent simulation and rendering](#independent-simulation-and-rendering)
  - [Thread ownership](#thread-ownership)
  - [Display rate and scheduling](#display-rate-and-scheduling)
  - [Presentation and tick-owned effects](#presentation-and-tick-owned-effects)
  - [Command transport and GPU resources](#command-transport-and-gpu-resources)
  - [Shutdown order](#shutdown-order)

## Steam game info

Steam-enabled clients publish the current menu or the configured
`discord.activityDetails` text (by default, character and world name) to Steam's
`status` field, even when Discord is not running. When a player count is available,
the text ends with `(current/max)`. This field is for **View Game Info**, not the
inline friends-list status. Publishing it does not enable joining a game.

## Parametric table thresholds

`ParametricTable::get` selects the value **strictly below** the query, clamping
to the first value if there is no lower index. For thresholds `1, 5, 10`, a
query of `5` still selects the value at `1`. Bulk `create` rejects duplicate
indexes; incremental `insert` places a duplicate after earlier entries at the
same index. Just above that threshold, the last duplicate supplies the value.

`index`, `value` and `get` borrow from an lvalue table. Do not retain their
results across mutation or destruction. In-place inversion requires matching
index and value types and strictly increasing values; failure leaves the table
unchanged. For a different specialization use `Target::convert(source)`, which
reports invalid conversions and preserves interpolation and bound modes for
functions.

Stored `.configfunctions` truncate fractional thresholds and queries toward
zero, then apply the strict-predecessor rule above. The resulting integer must
fit `int`; a non-finite query is invalid. `.2functions` axes and samples use
the same JSON `to_float` conversion path as before. Exact intermediate
rounding can depend on the build's floating-point settings.

One-dimensional inverse lookup searches between the sampled endpoints, not
through extrapolated or repeated periods. Samples must not change direction.
A target outside the endpoint range uses the corresponding endpoint; `found`
indicates whether its value is within tolerance. Cubic roots need not be unique,
and a half-step curve may have no value within tolerance.

## Selected upstream optimizations and fixes

These notes are grouped by subsystem, not by patch date. Linked OpenStarbound
commits identify upstream sources; they are not cross-platform validation reports.

### Image processing

- Image directives cache repeated hue/saturation/brightness conversions, skip exact neutral parameters, restrict blends to overlapping pixels, and prefilter large color replacements. Neutral HSV directives preserve input bytes after any required RGB/BGR-to-alpha conversion. Non-neutral operations can correct a legacy pixel at a quantization boundary. See upstream [color caching](https://github.com/OpenStarbound/OpenStarbound/commit/0cfbeb5f), [regional processing](https://github.com/OpenStarbound/OpenStarbound/commit/c4e5b17a) and [repeated replacements](https://github.com/OpenStarbound/OpenStarbound/commit/e1d575cd).
- Image directive hex colors accept one trailing NUL byte from generated equipment strings. Embedded NULs remain invalid; this compatibility rule does not change asset paths or the general color parser.
- Sprite `?scale` directives retain legacy floating-point sampling and extent rounding at ordinary sprite sizes. Generated inventory icons and clothing use the resulting RGBA bytes (including RGB under zero alpha) as exact `?replace` keys. Cropped execution and size prediction use the same extent rule; native image scaling and large-coordinate sampling keep their precise arithmetic.
- Generated frame selectors from [sbgen](https://github.com/OpenStarbound/sbgen) also depend on binary32 border interpolation, blend and saturation results. Text directives retain the legacy intermediate rounding; directly constructed native operations retain their precise arithmetic.
- [Nearest-neighbor scaling](https://github.com/OpenStarbound/OpenStarbound/commit/334ad9fb) precomputes source-column offsets and selects the source row once per output row for byte images. Sampling still divides before rounding and clamps to the source edges; channel order, transparent RGB and the existing float-image behavior are preserved.
- [Scale/crop fusion](https://github.com/OpenStarbound/OpenStarbound/commit/c4e5b17a) computes only the retained window for eligible nearest/bilinear scales, including across directive groups. Invalid windows, negative scales, bicubic scales and float-image pipeline operations retain sequential execution.
- [Color-operation scheduling](https://github.com/OpenStarbound/OpenStarbound/commit/549af71b), including the [empty-image fix](https://github.com/OpenStarbound/OpenStarbound/commit/f097a32d), moves eligible pixel-local operations before an enlarging nearest scale or after a shrinking crop. Both directive execution entrypoints preserve output pixels, earlier execution errors and successfully applied prefixes before later errors.
- [Dirty-region replacement](https://github.com/OpenStarbound/OpenStarbound/commit/6fe1c895) restricts a replacement after consecutive blends to their affected union only when a preceding replacement removed its keys and the new key set is a qualifying subset. Other operations invalidate this shortcut.

### Asset and texture caches

- Changing mod directories without a reload stages the next asset build; it does not replace an already published catalog. A full reload publishes the new directories and invalidates the old catalogs together. Existing owners keep their previous sources and embedded-asset policy. Reload listeners run after invalidation, outside the publication locks.
- [Texture cleanup](https://github.com/OpenStarbound/OpenStarbound/commit/21e584d2) spaces full scans by one tenth of the timeout, capped at one second. Expired textures can remain until the next scan; Root reloads still clear the group immediately.
- [Referenced-image caching](https://github.com/OpenStarbound/OpenStarbound/commit/3f33581f) keeps recently used blend/mask images longer. Boot `assetsSettings.referenceImageTimeToLive` defaults to 300 seconds and `referenceImagePixelBudget` to 16777216 logical pixels (64 MiB for RGBA32, not a total-cache memory cap). Actual reference cache hits refresh recency; newest references fitting the budget receive the extended lifetime. A zero budget or reference TTL no greater than `assetTimeToLive` disables the extension. [Byte budgets](building.md) can reclaim unheld entries earlier. `Assets::clear_cache` drops unheld references; a Root reload can reuse unchanged immutable images and JSON. A change to a patch or one of its inputs also invalidates the affected result.
- [Vanished loose patches](https://github.com/OpenStarbound/OpenStarbound/commit/8852bada) are skipped with a warning only after a failed read confirms that their directory entry is absent. This applies to JSON and Lua image patches; unreadable or replaced files, dangling symlinks, packed-source read failures and JSON/Lua errors still fail the asset load.
- Unix file opens inspect the acquired descriptor and reject directories with a recoverable I/O error. A patch replaced by a directory fails asset loading instead of treating a directory seek position as a buffer size; only confirmed vanished patches are skipped.
- WOFF2 font sources decode to shared, immutable SFNT bytes once. Text painters retain independent FreeType faces and pixel sizes without repeating WOFF2 decompression. The asset cache retains a source while clones share its backing bytes; after the last clone is released, normal cache expiry applies.

### Gameplay catalogs and physics

A negative stat can still modify other stats. When used as a resource maximum,
however, it means a cap of zero: both the resource and its percentage are zero.
A missing cap still has no percentage. Restoring a positive cap does not refill
an empty resource.

Environmental status effects are withdrawn on the next sampling tick when
environment effects are disabled or the actor is immune. Disabling environment
effects does not cancel temporary weather effects. Invalid status save fields
are rejected before existing effects are removed; this does not roll back Lua
side effects if applying a valid save later fails.

Status effect names on replicas require both peers to advertise
`asterboundStatusEffectNames`. Legacy peers still exchange durations without
names. A temporary effect with a zero peak duration reports zero progress until
its normal expiration tick.

In `.statuseffect` files, `scriptDelta` defaults to 1 and must fit an unsigned
tick count. An omitted `scripts` field means no scripts; an explicit `null` is
invalid. An omitted `effectConfig` is an empty object, whereas an explicit
`null` remains `null` in `root.effectConfig`. Script, animation, and icon paths
are resolved relative to the defining asset.

When native Lua bindings read an ephemeral effect from a table, `duration`
takes precedence, including zero. Only a missing or `nil` duration permits
the legacy `duratino` spelling; a malformed `duration` is not replaced by
the legacy field or the effect's default. JSON descriptors, including those
passed to `status.addEphemeralEffects`, use `duration` only.

Stagehand type names are case-sensitive. Omitting `scripts` creates a
non-scripted entity; an explicit `scripts: []` still selects the scripted
lifecycle. `scriptDelta` defaults to 5 and must fit an unsigned tick count.
Zero disables periodic Lua `update`, not message handling.

The catalog uses the requested type to select a base configuration, then
merges spawn overrides before validating the entity. Overriding `type`
changes the instance's reported type; it does not select a second catalog
entry. Creation errors identify the requested type, not an assumed asset
source for the overrides.

Stagehand saves capture the current position, unique ID and, for scripted
entities, live `storage`. On the wire the creation configuration is separate
from the first entity state: that state supplies the authoritative identity
and position before the replica enters the world.

Server wiring snapshots each object's outputs before evaluating inputs. A
failed pass discards those snapshots; it does not undo earlier disconnect
notifications. Loading a connected sector can reveal a separate network that
must also be processed in the same pass. Endpoints in already loaded sectors
contribute their TTL even if the endpoint is missing or was visited before.

The wiring overlay draws each directed connection once, even when only the
output is visible. The reverse connection is a separate wire. Endpoint
lookups follow occupied tile spaces, not just object anchors. A successful
connection keeps the selected source for consecutive links; the preview and
update both discard it when no object at its position has that node.

Client packets and server-side `world.wire` use the same edit order: register
the input first, then the output, with the usual object notifications between
them. These edits are not transactions. In contrast, a truncated connection
or disconnection packet leaves its decoded destination unchanged.

The server records a replica as known to a client only after its creation
packet is ready. Failed serialization leaves creation eligible for retry,
not for a delta. If a client receives a duplicate entity ID, it decodes the
replacement's creation data and initial state before removing the old replica.

Ambient monster spawning checks the padded footprint for dungeons and player
construction in solid material and liquid as well as in air. A spawn type that
allows both surface and ceiling tries the ceiling when no supporting surface
is found. Platforms count as a surface, not a ceiling.

An interrupted group resumes at its first unconfirmed member while the cell
remains active; members already added to the world are not spawned again.
Leaving the cell until its lease expires, or marking it empty (for example at
player entry), discards unfinished work. Despawning and shutdown remove only
the original entities, not later occupants of reused IDs.

Spawn type files assign automatic `seedMix` values in scan order. Explicit
values, including zero, do not consume the next automatic seed. Group sizes
must be ordered, nonnegative integers that fit in an `int`; `[0, 0]` is
valid. Level adjustments must be ordered finite float ranges, and concrete
monster pools must contain a selectable, named monster.

Biome spawn profiles parse named pools only when referenced. Every group,
including a zero selection, advances the profile seed once. Duplicate names
remain distinct weighted entries until selection, then collapse into the
profile's set. Missing generated `monsterParameters` is an empty object;
older stored profiles without the field still read back JSON null.

Species lookups fold ASCII case: `.species` files whose `kind` differs only
in case are duplicates, not overrides. Native identities keep the spelling
from the asset. In `root.generateHumanoid`, an explicit seed (including
zero) does not advance the global random source. Generation still consumes
its local gender draw even when a gender is supplied.

Native species may list `female` and `male` in either order or provide just
one option. The selected option determines both appearance and name rules.
Custom `createScripts` still receive the caller's species spelling and
numeric option rather than a normalized name or a reordered index.

- Bag and custom action-bar indices are zero-based bytes: a 256-slot bag ends at index 255. JSON and Lua reject an out-of-range index rather than wrapping to another item. Bag names cannot be the JSON slot discriminators `equipment`, `swap`, or `trash`. Equipment names such as `headCosmetic` and essential-tool save keys such as `beamAxe` retain their original spelling.
- Splitting an overfilled item removes only what the new stack can hold. A partially collected drop stays available with its remaining count. Merchant quantities are packs: three packs of five with a stack limit of ten grant ten plus five, and `onBuy` reports fifteen items.
- Ground drops merge only when the whole source stack fits. The combine radius uses wrapped world distance, including across the horizontal seam. The receiver replicates its new count.
- When a drop's item ages into a different item, its Lua `item` callbacks read the replacement and rendering discards the previous item's image and layer. A failed replica replacement leaves the previous item visible and can retry without another copy of the same delta.
- Native entity implementations override `meta_bound_box()`. Lua userdata still exposes `entity:metaBoundBox()`, and asset definitions still use the JSON field `metaBoundBox`.
- Bags fill compatible existing stacks in ascending slot order before placing the remainder in the first vacancy. Overfilled destinations have no spare capacity. Reading an incomplete container snapshot leaves the previous slots and item identities intact.
- Player crafting and descriptor-based withdrawals count a physical stack once even when several manageable slots reference it. Failed withdrawals do not debit earlier stacks or currency. Currency items use the same capped wallet credit through pickup, direct slot assignment and the cursor.
- Material pickup includes spare capacity in the selected hand without counting the same bag stack twice. Sorting follows linked stacks and clears links whose original stack was exhausted. Loading malformed inventory data leaves the previous inventory and its pending overflow available.
- Item descriptors keep distinct parameter variants as separate recipe and blueprint keys. A truncated descriptor on the wire leaves the previous item intact. A nameless descriptor is `null` in ordinary JSON but still carries its count and parameters in a versioned `Item` save.
- The Lua callbacks `player.consumeTaggedItem` and `player.consumeItemWithParameter` remove units from the stacks that matched, not from an earlier stack of the same name. Liquid collection rejects an overflowing item payout before draining or notifying clients.
- Each `.liquid` asset needs a unique name and ID (1–255); ID 0 and the name `empty` are built in. Interaction IDs must fit a byte but may reference a later asset. `tickDelta: 0` disables scheduling. Native callers borrow settings from their database generation; enumeration returns only registered liquids, in ascending ID order. Lua `root.liquidConfig` still returns `{path, config}` for a registered liquid, nil for `empty`, and an error for an unknown name.
- Liquid placement predicts an increment; a completed bucket predicts the remaining amount at each participating position. An incomplete bucket does not drain tiles.
- Liquid collection and placement require a finite, positive `liquidItems.bucketSize`. Material and mod reactions accept finite, nonnegative `consumeLiquid`; zero transforms without draining. Within-byte liquid level changes and pressure changes still update server physics without scheduling a liquid delta. Liquid bytes, full tile snapshots, and server tile saves retain their existing encodings.
- Material and matmod interaction IDs, transformation targets and harvest levels must fit their stored widths; forward references and sentinel targets remain valid. `root.materialConfig` and `root.modConfig` return `{path, config}` for real assets, nil for meta IDs, and an error for an unregistered real ID. Native render profiles and damage parameters are borrowed from the catalog; retain its owning generation while using them.
- Material render profiles accept up to 1,048,576 atlas rectangles across all pieces, including the default and extra color rows. A zero-variant piece draws nothing. Named `subMatches` bind to the previously compiled list, even if a later declaration reuses its name. Whole textures are cached by the selected `colorDirectives` slot; atlas crops alone can share the texture.
- Material item and structure IDs must fit 16 bits; stored color variants and hue bytes must fit 8 bits. Whole-valued JSON numbers remain valid; fractional or out-of-range values are not rounded or wrapped. Item `materialHueShift` is in finite degrees (`-45` encodes as byte `225`); Lua tile placement takes a raw hue byte instead. An explicit item hue of zero overrides the biome; an absent hue is resolved at each placement position.
- Dungeon surface variant `0` (or omitted) selects the biome's main block. Variants `1`–`5` select successive sub-blocks, cycling when needed and using the main block if there are none. An out-of-range brush variant is a resource error, not an alias for variant `5`.
- Grouped crafting containers ignore vacant input slots. Among craftable recipes that use every supplied material type, they select the largest total ingredient count, then the lexicographically first recipe asset path. A missing or zero-count output is not craftable.
- A recipe's currency requirements are unordered; its item inputs are ordered. Lua and assets keep the keys `currencyInputs` and `matchInputParameters`. An omitted or null `duration` uses `defaultCraftDuration`; an explicit duration, including zero, does not need that default.
- Containers reserve the last slot for output and cannot spend player currency. Each completed batch checks all input slots together, using exact parameters when requested. A missing ingredient leaves every stack unchanged, including earlier ingredients in the same recipe. Scripted containers still call `craftingRecipe` each crafting tick.
- One crafting-pane refresh uses the same inventory and currency snapshot for the material filter, rows, quantity limits, and buttons. Crafting itself checks the live inventory again before consuming anything.
- Shared item construction distinguishes a requested seed from a seed generated by the Lua builder. A generated seed does not claim the cache entry for a later explicit request. A malformed replicated cosmetic save does not clear the slot or acknowledge its revision; a corrected value can retry that revision.
- Entity interaction scripts return an action name or `[name, data]`; additional array entries are ignored. An object without a script result uses its configured action. A vehicle without a script action chooses the nearest enabled lounge position, retaining the first enabled seat on a tie. A vehicle with no enabled seats returns no action.
- Player interaction results are delivered in enqueue order among ready actions. A pending action does not block later ready actions. If observing an action fails, the batch remains queued for retry.
- Scanned objects and named cinematics use membership queries, not copies of the player's history. The printer takes an owned list of scan names before resolving items, so changes made by a builder apply on the next refresh. A named cinematic is recorded when pulled, not when queued.
- Player log loading validates all seven legacy fields before publishing any of them. `deathCount` accepts exact nonnegative integers, including integral floats in range, and saturates at `INT64_MAX` on death. `playTime` still accumulates simulation time on the master player.
- Local player storage follows the save's physical basename for character, ship and backups, even when the file was renamed. Failed deletion can be retried. Damaged saves are left on disk; a failed load of an older snapshot cannot hide a newly saved revision.
- Player tech saves preserve the recorded slot, even if a mod later changes the module's type. Unknown equipped modules are skipped; unknown unlocks and enabled names are retained. A rejected override configuration leaves the previous equipment or override active. Once a script has been unloaded, its side effects cannot be rolled back; a failed switch at that stage must allow the next equipment sync to recover.
- Switching player mode publishes the mode name and its rules together. A failed lookup or malformed mode leaves the previous pair active. A death-drop list containing an unknown item type still reports the error only on a death where drops are enabled.
- Ship upgrades preserve fractional `shipSpeed` through JSON saves. `shipLevel`, `crewSize` and `maxFuel` accept nonnegative integral numbers (including `2.0`) within their native range; invalid patches do not partially apply. The six network fields retain their original encoding and order.
- A connected system world keeps writing to the active player's map after an online character change or recovery from a failed change. Disconnecting clears the active server UUID, not the exploration saved under it. Removing a missing orbit bookmark does not discover its system; an explicitly visited empty system is still mapped.
- System-world updates resolve each connected ship's warp once, after queued destinations. The universe reads an owned snapshot of active instances; disconnecting a ship clears its published warp before the connection ID can be reused.
- If a ship rejoins with the same UUID before its deferred removal runs, peers receive the replacement ship and its full network state, not a destroy for the previous ship. An ordinary departure still sends the final update before the destroy packet.
- A queued ship-speed change belongs to the system registration that requested it. Reusing the connection ID or ship UUID cannot transfer that speed to the replacement. Single-player pause stops system simulation but still lets the system thread process queues and publish state.
- A running system checkpoints after its first successful update, when dirty, and every five minutes of monotonic time. Closing joins the worker before the final save. A worker error does not skip the save, and a failed final save can be retried without repeating a successful one.
- The client loads system objects before remote ships and the local ship, so docked positions can resolve against the new system. A create packet with an existing UUID replaces its replica. `celestial.systemObjects()` and `celestial.playerShips()` return independent UUID lists; the latter excludes the local ship.
- The character selector reuses unchanged previews within its pane. Selecting a character still constructs a separate player. Name matching strips text directives and ignores ASCII case. The list returns substring matches in character order. Single-result lookup retains the legacy rule: the **last** occurrence of the query must start at offset zero. The shortest matching name wins, with character order breaking ties.
- [Known blueprint relearning](https://github.com/OpenStarbound/OpenStarbound/commit/9814f594) without a failure notification no longer constructs an Item or loads notification assets. New unlocks still validate Item construction before changing blueprint state.
- [Damage kind names](https://github.com/OpenStarbound/OpenStarbound/commit/b37ef403) are case-insensitive at insertion and lookup, including duplicate detection. Elemental type names remain case-sensitive and are validated against their own catalog.
- Damage numbers belong to the current world. Only numbers whose rounded amount fits a positive `int` are displayed. This limit does not change entity damage or material feedback.
- A new world does not inherit the previous world's lighting. Moving or removing a mining preview updates its light without waiting for the next lighting calculation. Terrain texture variants at a wrap seam follow the current world's width.
- A material hit effect uses the requested hit type, then `Hit` if the material has no exact match. Damage-number particles require an exact hit type. A presentation error in one notification is reported without replaying its previously emitted sound or dropping the following notifications.
- A source-tracking projectile follows its original entity across the horizontal world seam. Reusing the numeric entity ID does not transfer tracking to the replacement. The source translation still follows the movement step; it is not added to that step's swept damage line.
- A projectile's `config` action may reuse a file in different branches, but referring back to an active file reports the reference chain. An `option` evaluates only its selected branch. Animated projectiles require valid signed frame indices and a finite, positive frame duration. A single static frame with no windup or winddown also accepts a zero cycle, as used by the stock hive bomb.
- A network projectile's non-repeating `periodicActions` still run when due. If interpolation hides its spawn, the client delivers their sound, particle and light effects when the projectile appears. Repeating effects from hidden ticks are not replayed.
- A quest keeps its offered descriptor separate from its mutable script parameters. `quest.questDescriptor()` and `quest.questArcDescriptor()` export the original offer; `quest.parameters()` includes later changes. Plain quest JSON and versioned saves retain their distinct item encodings. Loading an object-form descriptor consumes one default-seed draw even when it supplies an explicit `seed`.
- [Legacy humanoid back sleeves](https://github.com/OpenStarbound/OpenStarbound/commit/75eb1c9d) retain the armor's fullbright setting while holding items.
- `ArmorWearer` maps extra cosmetic slots `0–11` to physical slots `8–19`; invalid indices never overwrite functional armor. A facing change updates only visible garments with flip directives. Appearance caching does not suppress per-tick effect emission. Missing armor save keys leave existing slots unchanged.
- Behavior modules may appear in separate branches; a module referencing one already on its expansion path is a load error. `Dynamic` and `Randomize` require at least one child. Lua actions and decorators receive an opaque numeric node ID, not an address. Shared blackboards publish parameter subscriptions only after a successful bind; a behavior borrowing a board does not expire its owner's temporary outputs.
- An empty biome distribution places nothing. Periodic placement preserves the original float rounding and truncation toward zero; coordinates outside the representable integer range return an error. Tree candidates retain their configured order and duplicates (including leafless entries) so the same seed selects the same pair. Biome saves retain both distribution payloads, even the inactive one; material IDs, mod IDs, and hue bytes must fit their stored widths.
- Terraforming uses the same horizontal position on every turn around a planet. An edit exactly at a layer's start belongs to that layer. A layout with zero blending uses hard biome boundaries. Changing the environment biome updates already queried positions, not just newly generated terrain.
- New layout saves record when the two ends of a layer belong to the same region, so expanding it across the seam also works after a reload. Older saves do not distinguish shared ends from independent regions with equal properties; the loader keeps their ends independent.
- Each secondary terrestrial region needs a matching subregion. Older parameter records with extra subregions retain those entries; a missing partner is an error. Stored liquid IDs must fit in one byte. An invalid beam-up or edge-force rule in a world-parameter update is rejected without replacing the client's current parameters.
- Floating dungeon biomes with sky-faded parallax layers use their selected biome sky color.
- Cave liquid seed density `0` disables seeding. Positive densities must yield a representable integer spacing of at least one tile (`100 / density`). A seeded sector needs a biome at its center. Generated plants adjust nearby root tiles relative to their planting position, not relative to the world origin.
- Microdungeon trials keep ordinary biome candidates in the priority sort, even though only dungeons are drawn at this stage. An authored or stored microdungeon candidate must have a nonempty set of nonempty names. Lua `world.enqueuePlacement` rejects requests with no selectable microdungeon; a valid request waits if the current sector offers no site. Its promise reports the winning position only after biome placeholders and the requested dungeon ID have been applied to the modified tiles.
- A repeated MicroDungeons stage on the same live generator resumes at the first unfinished tile, without rerolling the dungeon. This cursor is not serialized: `WorldStorage` still rolls back and closes the world database on a fatal generation error. It is not a crash-recovery mechanism.
- Celestial IDs round-trip for systems, planets, and moons. Navigation requests keep their in-flight timeout when the same system is queried again; checking whether a region is loaded still requests every missing chunk. Chunk persistence is published to the master's cache only after storage accepts the write. Orbit generation draws occupied orbits before generating any bodies, preserving existing universe seeds.
- The chat router reserves `server` and resolves nickname collisions before updating either index. Invalid whispers produce neither a sender echo nor a command side effect; valid self-whispers retain both deliveries. Queued client input and command replies belong to the originating session, not the numeric ID that a later connection might reuse.
- A client context takes its main connection ID from `ConnectSuccess`, not from the first `WorldStart`. Its six replicated fields retain their original wire order; only protocol 15 and newer carry custom-world chunks. A rejected context frame does not publish partial chunks or fields.
- A server context retains its encoded update until the local connection queue accepts it. A retry sends that frame before later changes; queue acceptance is not a remote delivery acknowledgment. On the client, ship and custom-world changes stay pending until their respective writes succeed. A failed disconnect save retains the updates for retry without exposing the retired session as active.
- The server tracks pending custom-world deltas separately from full world snapshots. Unchanged cached worlds are not visited during frame encoding; inactive worlds with unstaged deltas survive cleanup. A deleted chunk and a present zero-byte chunk remain distinct on the wire.
- Known codices retain the edition learned by the player across catalog reloads. The reader polls the player library identity and revision; it fetches list summaries only when the library changes and loads the selected book's pages separately. The save format remains an object mapping codex IDs to read flags.
- Reusing a known codex item marks the book unread. A missing codex does not produce an “already known” message, and a malformed notification does not change the library.
- A collection unlock validates the entry and prepares its notification before recording progress. A failed unlock can be retried; a duplicate does not notify again. Item and monster entries resolve on demand, outside the collection cache lock. A relative inventory icon belongs to the resolved item, so looking it up never reruns its Lua builder.
- A monster animation damage part with a line shape only emits damage segments when `checkLineCollision` is `true`; omitting it does not emit an unclipped line. `bounces` counts additional reflected segments. Monster generation also consumes a random part selection before applying each explicit `selectedParts` override, so overriding one part does not shift the later selections for a saved seed.
- A monster instance's final `scale` controls its animator zoom and movement polygons even when it overrides the generated variant. `damageTeam` must fit an unsigned byte and `initialScriptDelta` an unsigned integer; whole-valued JSON numbers are accepted, but fractional and out-of-range values are rejected rather than truncated.
- [Physics-object force bounds](https://github.com/OpenStarbound/OpenStarbound/commit/b66ad015) remain in object-local coordinates for spatial indexing, including at large world positions. Returned force regions still use world coordinates.
- A rider keeps the previous deck's motion when it launches or lands on another deck; ground friction and the next tick's relative position use only the current deck. Both authoritative and replica controllers sample the containing tile for a zero-area collision body, and the occupied bounds for a body with area.
- Movement parameter patches preserve explicit `false` and zero. Applying a patch restores the configured collision polygon even if a caller temporarily changed the live shape. Lua and JSON continue to use names such as `collisionPoly` and `maxMovementPerStep`.
- An entity's immediate JSON `null` is a handled reply, not a request to run the next handler. World contexts stop at the first reply; status effects and quests still broadcast and retain the first reply. Deferred replies keep their original request and sender; disconnecting the destination fails the outstanding route without changing entity-message packet formats or Lua callback names.

### Text layout

- [Chat bubbles](https://github.com/OpenStarbound/OpenStarbound/commit/9f412531) measure text with the final per-message style and the same scaled wrap positioning used for drawing, keeping custom font sizes inside their backgrounds.
- Interface text measures and draws with the same wrap width in screen pixels: a 160-unit codex column at 1.25× wraps at 200 pixels, not 160.
- A trailing space or tab that crosses the wrap width ends the current line without adding an empty line to the text bounds. Explicit blank lines are preserved.
- The bundled chat pane stores received messages oldest first, but still draws the newest message at the bottom. Unversioned pane checkpoints are converted when opened. The separately persisted input history keeps its original order.
- Chat packet field order and mode ordinals are unchanged. A truncated v4/v5 message leaves the destination unchanged; reading v4 into a reused message clears v5 metadata. A supplied JSON `fromConnection` must be an exact integer in `0–65535`, not a value to truncate or wrap.
- Native [right-aligned TextBox overflow](https://github.com/OpenStarbound/OpenStarbound/commit/be262918) scrolls toward the cursor correctly. The existing cursor-offset calculation and Lua-managed chat input are unchanged.

## Audio playback

Instance volume is a linear amplitude applied once, alongside global/group and
positional gains. This corrects the former squared instance gain: values between
zero and one can therefore sound louder than before. Pitch ramps now advance
across callback buffers rather than restarting from the same value.

Global speed zero pauses Effects/Instruments cursors without finishing them;
Music/Cinematic remain speed-independent. Volume/pitch ramps and wall-clock
start/stop scheduling continue during this pause. Empty infinitely-looping clips
finish instead of blocking the audio callback.

Uncompressing a Vorbis clip preserves its complete duration and current frame,
including an EOF cursor. Failure retains the original decoder and position.
The moving-average low-pass now uses exact integer sums; its quantization can
differ from the former float-normalized filter by one int16 LSB. Echo retains
its processed-output feedback. Mixer voice order and per-voice clipping remain
unchanged.

An instrument's `songbook.play()` selects a score immediately; its next client
tick compiles it. `songbook.stop()` also cancels a selection that has not yet
compiled, and silences voices already handed to the mixer. Closing the song
picker is not a stop. An unavailable sample can be retried until the note is
more than one second late. Retrying render delivery does not submit an
already accepted chord prefix again.

Band members share a start time. A named band can resume that timeline within
five seconds of its last heartbeat; an authoritative new start does not move
players still on the old timeline. The existing five network fields and Lua
names are unchanged. ABC `(p:q:r)` applies the `q/p` duration factor to `r`
events. Equal-time notes keep the previous scheduler's submission order.

## Network and frame preparation

When a returning player joins, the server requests the star chart summary for
the chunk containing the saved ship position and the orbital details for the
original system. No save conversion is needed. If a celestial request fails,
the server logs it and still delivers the other completed responses; it does
not substitute an empty chunk for unreadable data.

### Entity network clock

`entityUpdateDelta`, `stepLead`, and `stepMaxDistance` are in legacy 60 Hz steps, regardless of simulation or display rate. Disabling interpolation disables clock tracking and extrapolation, not entity update transmission. A new tracker returns zero lead until its first heartbeat has been followed by a logic update. Once synchronized, a heartbeat changes the lead used by subsequent packets immediately; smoothing and distance limiting run on the next logic update.

### Joining a world

The server prepares the world-start and central-structure packets before
registering a joining connection. A preparation failure leaves the connection
ID free and sends neither packet. The world script's `addClient` hook still
sees the registered client; effects already performed by a script are not
rolled back.

### Client monitoring regions

`worldClientStateUpdateDelta` is a positive interval in simulation ticks,
checked when an active world first prepares its outgoing state. Changing the
main player sends state without waiting for the interval. The periodic packet
is sent even when its delta is empty: the server resolves the player and
presence entities again so a moving entity can bring new tile sectors into
view without a camera or entity-ID change.

An incomplete state update keeps the last successfully received window, player
and presence list together. Switching worlds clears those entity IDs but
retains the camera window and negotiated protocol for the next full state.

### Stopping a server world

Stopping a world worker interrupts its tick wait without starting another
simulation step. The stopped world retains its clients and storage so the
universe can migrate players, deliver their final packets, and export chunks
before closing it. World messages left in the worker's inbox at exit, or
delivered to that inbox after it shuts, fail instead of running on restart.

### Headless client subworlds

A subworld uses one timing snapshot for its simulation step and tick cadence.
Pause or zero time scale stops simulation, not packet and message handling.
Stopping wakes the worker without advancing a tick. On natural retirement the
owner sends the last completed packet groups before requesting detach; a peer
stop or a disconnected session does not flush stale groups. ID reuse still
waits for the negotiated retirement fence.

A faulted worker discards groups it has not handed to the connection; it
cannot retract packets already handed off. The owner reports the original
error with the subworld ID after join. If the world was safely closed, that
failure does not disconnect the main client. A teardown failure remains an
error for the owner.

### Buffer and snapshot ownership

Entity creation encoders transfer completed buffers instead of copying them. Read-only RPC and monster/NPC variant decoders borrow their input only during decoding; decoded fields remain owned. Network formats and compatibility versions are unchanged. Frame data owns reusable entity collections and particle snapshots; painters borrow them only during submission. Typed spatial queries collect a single owned result list without changing traversal order, wrapping, deduplication or insertion-safe candidate snapshots.

Subworld packet groups inherit the enclosing stream's compatibility version. Reading a complete group replaces its world ID and children together, including when the new group is empty. A failed read does not publish any children from the incomplete group.

Entity delta readers borrow the payload only for the synchronous read. A missing delta still delivers an empty update to each entity owned by that connection; it is not equivalent to skipping the update or suppressing an empty forwarding packet.

### Team status frequency

Team updates share one configuration snapshot within each update, without caching it across updates. Health, energy, position and travel state retain the configured status frequency. Names and portraits are included on the next eligible status update after ten seconds, or immediately on the next eligible update after first joining, changing teams or `forceUpdate`. Appearance changes can therefore reach other teammates later than dynamic status. The full-update timer advances only after successful local submission; encoding or enqueue failures do not consume it. Legacy RPC still maps remote failures to `null`, so submission is not a remote-delivery acknowledgment.

## Independent simulation and rendering

### Thread ownership

SDL event polling, window operations and both native graphics backends stay on the main thread. `ClientLogic` exclusively owns client-world updates, client Lua, UI and CPU draw preparation. Main consumes an owned command frame while the worker can run subsequent fixed ticks; the next draw preparation waits for presentation acknowledgment so ImGui is never mutated concurrently. This is backend/logic parallelism, not concurrent access to the live world or parallel Lua execution. Command capture and handoff add CPU and memory costs; higher uncapped FPS is not guaranteed.

For CPU accounting, A/A controls and limits on performance claims, see
[runtime performance evidence](testing.md#runtime-performance-evidence).

### Display rate and scheduling

`renderFpsLimit` defaults to `0` (unlimited). A finite positive value caps display submissions, including fractional limits such as `117.5`; negative, non-finite and out-of-range values are rejected. The graphics menu stages the FPS limit and VSync until **Apply**. **Back** discards them, and the fullscreen shortcut does not commit pending settings. Existing custom limits are preserved without rounding to a slider preset. VSync can impose a lower effective display rate; unlimited does not override the display driver.

Each scheduler pass performs at most `maxFrameSkip + 1` due simulation ticks. Backward clock changes or more than 250 ms of accumulated debt resynchronize deadlines with one immediately due tick, avoiding unbounded catch-up. While a frame is in flight, the worker waits for logic deadlines independently of presentation; completion also wakes it. Native window/clipboard/SDK operations and ordered renderer queries or configuration changes remain synchronous main-thread barriers and can delay their caller.

Changing the display cap preserves motion history and the last displayed input
camera. Changing the simulation rate resets the interpolation endpoints without
issuing an extra display slot. Input collected before a presentation uses the
old camera even if it is delivered after that frame completes. Later events use
the newly displayed camera; skipped presentations do not switch it.
Returning to windowed mode restores the viewport and HUD even when the
window system sends no separate resize event.

The debug display retains the last completed submission across logic-only
passes. Its update count includes every tick since the preceding submission.
`queue` measures the CPU interval from sealing commands to main-thread
consumption, not GPU execution or scanout. Totals for adjacent frames can
overlap and are not display intervals.

### Presentation and tick-owned effects

World presentation samples the previous and current fixed-tick states, normally adding one simulation tick of visual latency without extrapolating gameplay. Entity positions, supported native animation transforms, particles and the camera share the display sample. Pausing displays the current state. World/player replacement, reloads, native teleports and large corrections invalidate presentation history; authored small teleports can call [`mcontroller.resetPresentation()`](lua/movementcontroller.md). Continuous movement must not reset it each tick.

Headless client subworlds simulate and replicate entities, but do not build the
per-entity display history used by the main world's renderer and UI. Client
timers belong to the active world: closing or replacing it discards its queued
actions, including unexecuted actions from a batch already due. A delayed
replica death applies only to the instance for which it was scheduled, not a
replacement with the same entity ID.

Animator includes may share a common file across branches. A repeated file on the active include chain is a cycle, not a request to silently omit the file. Likewise, `anchorPart` is resolved for the active pose: a shared parent is valid, but a cyclic chain is an error. Image alignment follows the active part's `centered` property even when two states use the same sprite. A literal `processingDirectives` string does not require a tag to take effect.

A non-positive animation state `cycle` holds frame 0 instead of failing to load; a non-positive `transition` still advances to its target on the next update, matching the authored zero-duration transition. Upstream accepted these states and sometimes computed non-finite progress for them; Asterbound never divides by the cycle and never runs `fmod` on a zero modulus. Frame counts still require a positive `int`, and cycles outside the finite `float` range remain errors. Animation state errors name the state type and state; monster and humanoid animation errors also name the owning monster type or species.

Object orientation `animationCycle` follows the same finite rule: a non-positive value holds the first frame and keeps the timer at zero, so static objects no longer need a positive-cycle substitute.

Projectile `animationCycle` can also be zero or negative in a `.projectile` file or in spawn parameters, including those received from another player. The projectile holds frame 0 with no timed windup or winddown. Set `timeToLive` explicitly for a static non-looping projectile: without it, the default lifetime is the animation duration (zero).

Presentation alpha is sampled after the synchronous main-thread ImGui backend
handshake and renderer frame setup, immediately before application draw
preparation. Waiting for that setup does not freeze the sample at the earlier
render deadline. Fixed-update deadlines, the render cap and single-frame
backpressure are unchanged; subsequent preparation, backend work and presentation
can still add latency.

World and title-screen sky motion use the display alpha for epoch-based drift,
orbital motion, star/world offsets and wrapped rotations. Only displaying clients
retain the compact motion endpoints; headless simulation does not capture them.
Clock corrections, sky replacement, flight-phase changes and explicit world
presentation resets discard that history instead of sweeping across a jump.
Sky colors, altitude, flashes, sun rays and time-dependent parallax follow
the sampled sky. Fractional cloud orbits continue across day boundaries.
Gameplay lighting queries, audio and flight events remain tick-owned.
Wind-driven parallax integrals also advance only on ticks, but their
direction, magnitude and signed-time endpoints use the same display sample.
Clock corrections and presentation resets do not blend unrelated wind histories.

Projectiles and falling plants retain their preceding orientation even when a
network update arrives before the next simulation tick. Corrections follow
the short arc; a falling tree's own rotation keeps its direction of travel.
Large particle batches can sample motion on workers. The client finishes
animation and appearance in the original draw order before publishing the frame.

Dense runs of ember particles can update their screen-space instances with
Vulkan compute. The simulation still owns motion, lifetime, trails, collision
and light emission. Other particle types and layer changes break a run so that
transparent effects keep their original order.

A published world frame pairs the simulation step and presentation sample with
the camera transform, tile and light maps, entity layers and particles. Drawing
a retained frame uses its own projection, not the live player's camera. Input
adopts that transform only when presentation succeeds. Terrain and liquid chunk
hashes can be prepared in parallel from the sealed tile data; cache changes and
draw submission remain ordered on the client owner.

Visibility is evaluated in the displayed camera's coordinates, including at
the world seam. A sprite, highlight or particle trail can enter the view while
its anchor is still outside. Hidden effects keep simulation time and lighting;
when they reappear they show the current frame rather than resuming a paused
animation. At night, only silhouettes within reach of a local light need to
cast shadows for the built-in terrain effects.

World surface passes are scheduled from their inputs and outputs. Cached
lighting does not require a new shadow or bounce draw. Water captures the
scene before liquid geometry changes it, and the reflection pass can be
omitted when no active effect needs it. Transparent layers, custom post-process
repetitions, UI and cinematics retain their authored order. See
[render graph diagnostics](testing.md) for inspecting the dependencies.

Terrain bounce lighting uses compute on Vulkan queues that support the
floating-point storage target. The built-in shader shares wall-light samples
within each workgroup and updates only the patches belonging to changed
emitters. Replacing the effect without opting into that contract keeps the
raster path. Neither path reads light back from the GPU for gameplay queries.

The client can reuse the spread field while point lights move. Moving or
removing a lamp updates both its former and current footprint. Overlapping
lights retain source order, including in monochrome mode. Changes to tiles or
lighting settings can require fresh propagation. A retained GPU light map
only needs the rectangle that differs from its own last upload.

A sky frame retains the definition it sampled. Changing the world's sky cannot
replace the moons, horizon images, or star atlas of a frame already in flight.
Stars and debris prepare their caches independently: daylight can hide stars
without hiding debris, and resizing changes the visible area, not the seeded
field. Orbital cloud templates are first read in orbit, not while drawing a sun.

Flight paths are selected by stage and by space/ground origin. An empty path
ends the stage immediately. A keyframe with `time: 0` changes position and
rotation without adding travel time. The next timed segment starts from the
last such pose. Other durations must be finite and advance the flight clock.
A rejected destination or network update does not publish
its configuration. The legacy network field order and the version-3 boundary
for binary `SkyParameters.settings` are unchanged.

A missing, zero, or negative `skyParameters.dayLength` keeps the day counter
and time of day at zero. Sky motion uses the default day length of 1,000
seconds. Non-finite day lengths are rejected.

A system ship publishes its location and sky together after resolving the
destination. A failed lookup leaves both at the last accepted location.
Re-deriving a sky for an asteroid, floating dungeon, or absent world drops
the terrestrial day length and atmosphere heights; its seed, celestial
layers, and custom settings remain those of the original sky.

Parallax composition orders equal-depth, equal-origin layers stably: current
biome, incoming biome, then weather. A weather overlay's cache key is published
with its prepared layers so a failed replacement can be retried. Animated
tiling uses frame zero for dimensions and the selected frame for drawing;
quads retain row, column, then texture order for transparent overlays.

Nameplates and speech bubbles sample both their entity anchors and separation
offsets. Separation solving and offset tweening run only on ticks; render visits
are read-only. Newly created or replaced entities/bubbles start without stale
offset history. Camera presentation still aligns the tile grid to screen pixels;
higher sampling does not remove that spatial quantization. A resize affects the
next logic tick's streaming window, even for a fixed camera. Until a new frame
is presented, input still uses the displayed viewport, wrap geometry, aligned
center and zoom. Restoring that transform does not rewind the logic samples.
Terrain and liquid layers in a world draw share one tile-to-screen matrix.

Timers, one-shot audio/particle collection and beam transitions belong to ticks, including offscreen entities. Resource-cache jitter and native cosmetic noise use a separate presentation random service rather than consuming gameplay randomness. Display sampling does not write interpolated coordinates back to movement controllers. Camera conversions and overlay anchors use the displayed transform; input between frames retains the last displayed camera.

Particle kinds are matched case-insensitively at both registration and lookup.
Creating one instance and invoking a retained particle factory use the same
variance draws, including fields with zero variance. A tick publishes each
new trail immediately before its surviving source particle; rendering samples
those identities without advancing either the animation or the random stream.

Lua pane `render()` may run several times without an intervening `update(dt)`, or less often than updates. Keep gameplay changes, timers, effect drains and unseeded gameplay-backed random draws out of render hooks. Rebuild ImGui widgets in the render hook only; the engine owns ImGui frame begin/end. See the [script pane lifecycle](lua/openstarbound/scriptpane.md#shared-script-pane-runtime) and [camera API](lua/openstarbound/camera.md). Arbitrary mod render hooks are not made read-only automatically.

### Command transport and GPU resources

Only one sealed command frame is in flight. Command storage owns copied pixels and vertices and uses numeric resource IDs; worker-side intrusive texture references never cross to main. Real graphics resources and platform SDK callbacks remain main-owned, including ImGui's clipboard and IME callbacks. Audio retains its existing callback-thread contract.

Main packs detached geometry directly into owned, typed GPU vertices; legacy primitives use the same packing kernel. Immediate segments remain batched until a real renderer flush, even across ordered queries and transport-slot reuse. Texture pins protect atlas coordinates while batches are pending, and reusable GPU buffers retain their allocated capacity. Command headers are separate from names, shader/configuration payloads and images: creation uploads are released after consumption, while recurring effect-image storage is reused and cleared at configuration reload.

Quad staging packs the four original vertices once, then copies the two repeated
packed vertices into the existing six-vertex triangle order. Rounding flags still
use each original outside neighbor; polygons retain their triangle-fan rules.
This changes neither upload layout nor draw ordering.

Detached views borrow spans and a required typed reference to main's texture table, not an opaque context or lookup callback; the backend consumes them synchronously without retaining those references. Command builders return checked references. Synchronous main-thread requests remain stack-owned, linked through optional references and executed through a typed interface without queue heap allocations. GPU staging exposes data pointers only at native graphics C ABI boundaries.

### Native backend lifetimes

GUI clients use Vulkan. `NativeRenderer` supplies the main-owned frame, resize
and detached-geometry interface consumed by `ThreadedRenderer`. See
[graphics requirements](building.md#graphics-requirements) for the driver and shader contract.

The single sealed CPU command frame is independent of Vulkan's two GPU slots.
A queue timeline tracks completed submissions, with per-slot fences on devices
without timeline support. Acquire and present still use binary semaphores.
Only completed slots release texture, atlas, geometry and effect generations,
reset descriptor pools or reclaim slices of the shared 8 MiB upload ring.
Bursts exceeding its available space use temporary buffers rather than waiting
mid-frame. Descriptor reuse is local to a slot and draw-specific uniform offsets
remain independent. The presentation graph orders the final transfer, optional
window overlay and release using the acquired image's previous layout.

Vulkan can instance axis-aligned sprites with rectangular UVs, one tint and
one lighting value. The vertex stage must guard its standard inputs with
`#ifndef STAR_QUAD_INSTANCE` and the fragment stage must opt in with
`// @asterbound:quad-instance-v1`. This promises the standard screen transform,
texture slots and no dependence on primitive or instance IDs. Unmarked shader
pairs, mixed geometry and emission MRT draws retain the triangle path.
Within one material, matching texture batches can join across a disjoint
batch under the identity transform. Overlapping transparent layers, effect
changes and scissor changes remain ordered.

Vulkan keeps game coordinates and framebuffer sampling in the existing
bottom-left convention, then flips once when copying to the presentation image.
ImGui renders afterward in native window coordinates. Normal out-of-date or
zero-sized presentations retire CPU commands without acknowledging a displayed
camera or changing input capture. Hidden/minimized Vulkan windows suspend draw
preparation, not simulation; restoration wakes the owner.

Vulkan requires the 1.3 dynamic-rendering API, while runtime shaders target the
Vulkan 1.2 / SPIR-V 1.5 baseline so ordinary `discard` does not require optional
1.3 shader-demote features. MSAA sample counts and sample-rate shading, float
image filtering and attachment formats are checked against device capabilities.
The legacy `hdr` setting controls floating-point intermediate targets, not monitor
HDR. `renderOutput` separately selects legacy-compatible output, linear-scene SDR
tone mapping, or Vulkan HDR10; see [output settings](building.md#output-color-and-hdr10).

Linear output keeps scene and postprocess buffers floating-point. Byte sprite
textures use sRGB sampling views so decoding precedes hardware filtering; vertex
colors are decoded before interpolation, while float lighting textures remain
linear. Lighting values above one reach the final scene-to-interface boundary
without the legacy light-map shoulder. Scene exposure and a luminance-preserving
highlight shoulder are applied once there, with highlight desaturation only when
needed to fit the output gamut.

SDR encodes that scene to sRGB before the existing SDR UI. HDR10 instead composes
ordinary UI and ImGui in linear paper-white-relative space, then converts BT.709
to BT.2020 and encodes ST2084 PQ into an advertised 10-bit HDR10 swapchain. HDR
metadata is submitted when the driver supports it; MaxFALL remains unspecified,
not an invented measurement. Mode changes replace resources transactionally
between frames; rejected requests preserve the old output and configuration.
Exposure and luminance-only changes do not recreate the swapchain.


### Visual lighting buffers

Client lighting collection and propagation remain CPU-owned. Pending, completed
and displayed float maps exchange owned storage rather than allocating and zeroing
a new output every calculation. Capacity is retained for reuse; the calculator
overwrites every channel before publishing. A separate ready bit distinguishes a
fresh result from recycled storage, and a completed result is consumed only once.
World reset discards pending inputs and completed maps. An in-flight calculation
can finish using its own storage but must not publish into the next world.

The world owner gathers tile, sky, entity and particle lighting inputs before
handoff. The asynchronous worker propagates an owned grid; it never traverses
live sectors or entities. One pending calculation can be replaced by a newer
one. Publishing a request wakes the worker even if no subsequent frame is
submitted. Display takes the latest completed map and its matching origin; it
does not wait for this frame's calculation. Switching to synchronous calculation
fences asynchronous publication.

Actor and tool lights append in their original order, followed by particle lights.
Flashlight offsets are authored in pixels; inspection-tool offsets are already
in tiles.

Render-side borrowing ends before the displayed map is exchanged; the threaded
renderer owns its image copy before returning. Buffer reuse does not change the
spread/point algorithms, liquid correction, or independent CPU `world.lightLevel`
queries used by gameplay and headless servers.

Gameplay light queries apply skylight separately to each transparent tile above the
underground boundary, including repeated terrain when the light window spans a small
world. Regional liquid samples weight each covered tile by its area in the original
query, even when the rectangle covers a full horizontal period or more. Interaction
rays to a non-tile entity's bounds try the nearest point across the world seam
before the corners.

### NPC variants and contact damage

NPC type inheritance applies instance overrides to the child first, then merges
that result into each parent. Do not flatten the parent chain before applying
overrides: alternating object and scalar values can produce a different result.
Network variants before version 11 read humanoid parameters and description
from configuration rather than from the packet.

Contact damage configuration is parsed on demand. A source with no explicit
shape uses the current movement collision polygon; rotation, damage multiplier
and team are runtime values, not part of the cached configuration.

### Object placement and presentation

Placement tests must use the item's effective orientations, including
`customOrientations`, not just the object catalog defaults. The world's
occupancy and anchor tiles can change between preview and placement; a
successful preview is not authorization to skip the placement check.

When checking render event retries, compare particle positions, audio instance
identity, delivery order and the next RNG value against uninterrupted delivery.
Equal event counts alone do not rule out rerolled particles or restarted loops.

### Plant geometry and felling

Plant occupation always includes the local origin. Roots are derived from the
current occupied cells at local Y zero, one tile below a ground plant or above
a ceiling plant. Replacing pieces must replace those roots, not append to them.

Cut segments are published in reverse order of their first appearance in the
piece list. Piece order within a segment is significant for rendering and
drops. Tree generation uses both the supplied seed and the world's random
source for sway; reproducing only the seed does not reproduce all piece data.

### Platform path expansion

The search radius limits an edge's source, not its destination. Walk, jump,
arc, drop, swim and fly edges start at the expanded node; a land edge starts at
the simulated contact. It must be checked separately even when emitted with
its incoming arc. Distances wrap across the horizontal world seam.

The incremental node budget is not a physics substep budget. A simulated arc
that reaches an exact fixed point has no successor. An arc that still changes
without leaving its rounded node after 4,096 substeps reports a search error,
rather than treating the unfinished trajectory as an impassable route.

Lua `finder:result()` is repeatable. Each call builds a fresh path table;
editing one edge or its nested nodes must not mutate another edge, a later
result, or the native path. A node without velocity is distinct from one
with velocity `{0, 0}`.

### Player interfaces and quest highlights

The bundled 2× cursor atlas uses the same logical size and click point as the
stock pointer at every interface scale. In `.cursor` files, `pixelDensity`
(a positive integer, default `1`) divides the interface scale; `offset`
remains in source-image pixels. An explicit nonzero `scale` remains absolute.

Native C++ calls use `Player::set_render_layer`; Lua mods continue to call
`player.setRenderLayer`. Native symbol names are not serialized field names.

The master player asks quests for `interestingObjects` each update. The quest
list is snapshotted before the first script runs: changing the active quests
inside a handler does not invalidate that traversal. Object names from all
responses are merged into a new set. A malformed response leaves the last
published highlights intact; a successful empty result clears them.

Quest offers are visible during script initialization so a quest can find
itself. If native preparation fails, the manager restores the previous entry
only if the failed instance still owns the ID. It does not replay a dispatched
`questStart` or `questOffer`. Retiring a quest likewise removes the exact
instance, not a replacement its shutdown callback published under the same ID.
Stable ticks and message dispatches share a read-only snapshot of task
membership. Replacing or removing a task invalidates it for the next pass;
an in-flight pass keeps its own snapshot and still reads live quest state.

Loading the quest manager publishes the quest table and saved tracking choice
together. A rejected save leaves existing dialog tokens live. Automatic
world tracking and a user's saved tracking choice remain distinct; the Lua
`currentQuestId()` continues to report the saved choice.

Quest templates are read-only after registration. A synchronous lookup may
borrow from its catalog; an owning lookup keeps that template alive across
a Root reload. Quest Lua `config.getParameter` uses the current catalog on
each call, while `root.questConfig` returns the full, unmodified template JSON.
`requiredShipLevel` and `updateDelta` must fit their native unsigned fields;
out-of-range values are asset errors, not wrapped levels or update intervals.

Quests in one arc share its original descriptors, but Lua parameter changes
belong to the current quest. A follow-up starts with its own descriptor's
parameters, not the previous quest's overrides.

Completing a quest a second time does not grant its rewards again. If delivery
stops, the save records confirmed rewards, any remaining pickup spill, and the
original follow-up choice. Retrying continues from that point. If a callback
may already have applied an effect before reporting an error, the quest keeps
the error instead of replaying that effect. Saving from inside an in-flight
delivery callback is rejected.

A blueprint's identity for learning and crafting is its item name and complete
parameters, not its stack count. A failed unlock notification leaves an unknown
blueprint unknown and the blueprint item unconsumed. Silently relearning a
known blueprint does not instantiate the item or read the notification assets.

`Player::disk_load` keeps the current codex library until the replacement has
loaded both saved read flags and species defaults and the load succeeds. A
failed retry therefore does not invalidate an open reader's library or pages.
This guarantee applies to the codex library, not to every field of `Player`.
The reader lists unread books first, then orders each group by title and ID.
Automatic opening follows a different order: the first unread entry in the
library's hash traversal. Pre-sizing the save object can change that choice
after a binary save/load, even when every saved ID and read flag is identical.

Player companion categories keep their script-defined order and unknown JSON
fields. Reading an absent category from Lua returns an empty list without
creating a save key; explicitly writing an empty category does create one.
If a companion or portrait cannot be decoded during load, both the current
roster and its script storage remain unchanged.

The player factory decodes creation settings once per factory generation.
Players retain that immutable snapshot; mutable timers and script overrides
such as interaction radius remain local to each player. A freshly acquired
factory sees reloaded settings. Operation-specific assets such as blueprint
notifications are still read when the operation runs.

Each changed save returned by a player error handler is loaded into a fresh
player. The next handler receives the latest load error. Returning the same
save stops repair; an error in the handler itself is reported separately.

Deployment tracks the request for the next arrival separately from the current
world's deployed state. The deployment script sees the arrival state in `init`;
a native initialization failure leaves the request available for retry. Each
world starts with the configured script period, even if Lua changed it in the
previous world.

Deployment drawables and lights last for the script context; particle and
audio events do not cross context shutdown either. On a failed render-event
submission, a rejected particle is retryable. An attempted audio submission
is not replayed: the sink may already have started playback. Unattempted
events are retained in both cases.

### Status resources

Changing a base stat or modifier immediately updates dependent resource caps
and regeneration rates. Master ticks apply regeneration, even to locked
resources; replica values and locks come from the network. An unbounded
resource has no percentage (`nil` in Lua). A resource with a zero cap has
percentage `0`, including player health and energy.

Reset unlocks the resource. An `initialValue` is an absolute amount clamped
against the cap **at reset time**; `initialPercentage` is a fraction of that
cap. Neither configured default is replaced by the current saved or network value.

### Statistics delivery

Event and achievement registration freezes the winning asset's JSON and indexes
its triggers. Resolving a name validates `scripts` on first use, against that
same JSON. Hot reload does not mix new fields into an existing catalog. A full
Root reload publishes a new catalog; old owners keep their definitions and
diagnostics still identify the original asset provider.

Player statistics are local counters, not status resources. Events are processed
in FIFO order. A failure before entering an event's Lua session can be retried;
once `init`, `event`, or `uninit` could have changed a counter, the event is not
replayed. Checks scheduled by another achievement check run on the next update.
A nested `statistics.checkAchievement` returns false on a cycle; independent
checks still get fresh Lua globals and their own `init`/`uninit` lifecycle.

Local counters are authoritative. The platform contributes unlocked achievements,
not counter values. Unsupported counters stay local; accepted requests are not
resent merely because a flush failed. Acceptance does not imply remote storage.
Achievements absent from Steam's complete, nonempty catalog stay unlocked
locally without being submitted. An unavailable or incomplete catalog does
not rule out any name. Temporary unlock failures are retried, with one warning
per achievement until the request succeeds or progress is reset.
A successful reset discards work queued before it. Shutdown settles outstanding
local events and checks before replacing the `statistics` file, even offline.
If scripted checks keep scheduling new waves, shutdown reports the failure
and saves the progress already made rather than looping forever.

### Shutdown order

Shutdown stops audio callbacks and client services first, releases SDK and Vulkan resources
while the Root logger is alive, destroys the application on its worker, then joins
and tears down ImGui/SDL on main. For worker cancellation and borrowed-state
lifetime rules, see [threading and cancellation](development.md#threading-and-cancellation).
