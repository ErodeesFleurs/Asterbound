# Mod compatibility and diagnostics

[Project overview](../README.md) · [Lua API index](lua/README.md) · [JSON reference](json/README.md) · [Editor setup](lua/stubs/README.md)

Many StarExtensions mods remain compatible; StarExtensions itself is deprecated. Start with the compatibility boundary for your target engine, migrate affected Lua scripts, then check bundled repairs and real mod dependencies. For render-hook timing and presentation behavior, see [independent simulation and rendering](engine-notes.md#independent-simulation-and-rendering).

- [Compatibility identity and limits](#asterbound-compatibility-identity)
- [Lua 5.5.1 migration](#lua-551-migration)
- [Persistent mod storage](#persistent-mod-storage)
- [Bundled compatibility repairs](#bundled-mod-compatibility)
- [Required third-party dependencies](#required-third-party-dependencies)
- [Error diagnostics](#mod-error-diagnostics)
- [Script failure isolation](#script-failure-isolation)

## Asterbound compatibility identity

Asterbound is the current product; OpenStarbound is the upstream and compatibility API/protocol source. Branding, network compatibility, matching assets and save compatibility are separate concerns.

| Boundary | Current contract |
| --- | --- |
| Network versions | Starbound protocol `747`, OpenStarbound extension protocol `18`, stream version `18` |
| Handshake | `brand = "Asterbound"`; existing `openProtocolVersion`, compression negotiation and packet IDs; optional status-effect name capability |
| Mod/resource identity | `asterbound_base`, `asterbound_compat`; owned virtual paths use `asterbound`, while entity IDs remain unchanged |
| Script/input identity | Existing `OpenStarbound` script-context names and the `opensb` input group |
| Public protocol APIs | `clientOpenProtocolVersion` / `serverOpenProtocolVersion` |
| Save identifiers | `SBVJ01` save header and `World4` world identifier |

The existing handshake does not negotiate a common minimum version. Accepting a version number is not proof of compatibility with a future implementation. The owned asset namespace has moved to `asterbound`; this does not rename entity IDs, script contexts or public APIs. The `doc/lua/openstarbound/` and `doc/json/openstarbound/` reference paths also remain stable.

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

Before the bundled asset identity/version reset, the rebrand was smoke-tested on Linux with preserved local OpenStarbound binaries from source `90296aed875c749bdc465eb8b0ce1d74faa511a9`: real TCP in both directions, None and Zstd stream modes, world entry, reconnection and chat round trips. Both brands also connected concurrently to Asterbound. These checks used owned base assets and explicitly allowed differing extension assets. They do not prove compatibility with old metadata dependencies, a full extended-world/gameplay matrix, every upstream release, native Windows/macOS, or Steam/Discord interoperability.

## Lua 5.5.1 migration

Compound assignment, safe navigation, `math.round` and `math.copysign` remain available. They are runtime extensions, not a guarantee of support in other engines or a system Lua interpreter.

| Migration point | Action or behavior |
| --- | --- |
| Reserved `global` | Rename the identifier or access the global field with `_ENV["global"]`. |
| Read-only loop variables | Numeric loop variables and the first generic-loop variable cannot be assigned. Use a local copy when the body needs to change a value. |
| Lua 5.3 bytecode | Rebuild it for the target runtime; do not reuse old bytecode. |
| Finalizers and random numbers | Finalizer errors become warnings; `math.random` sequences may change. |
| Text templates | Use `<name>` and `<<` for a literal `<`, not brace-format placeholders. |

Asterbound repairs vanilla `/scripts/actions/flying.lua`, `/stagehands/coordinator/npccombat.lua` and the fossil game's tile helpers in memory, using writable local loop variables. The flying/combat repairs preserve fractional sample bounds. Mod scripts still need migration; the vanilla repairs do not migrate arbitrary scripts.

Use the [Lua API index](lua/README.md) to find the script host and related tables, and the [stub setup guide](lua/stubs/README.md) for LuaLS. Editor completion is not proof that an API exists in a particular runtime context.

## Embedded assets

[`sb.embedData`, `sb.embedJson`, `sb.embedText`](lua/openstarbound/utility.md#embedded-asset-generation)
and [`Image:embed`](lua/openstarbound/root.md#image-rootassetimagestring-image)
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

## Persistent mod storage

Use [`root.getModStorage`, `setModStorage`, `modStorageKeys`, `clearModStorage` and `flushModStorage`](lua/openstarbound/root.md#mod-storage) with `safeScripts` enabled. Default access follows the directly calling asset script's provider, not its Lua context; shared helpers and overrides therefore matter. Dynamically generated `loadstring` code has no default namespace. An optional mod name selects the first loaded `_metadata.name` match and errors if unknown. This is not a mod-to-mod sandbox.

Data is shared per Root and `storageDirectory`, across characters, worlds, threads and the built-in server. Use character/world ID key prefixes for narrower scope, and separate storage directories for independent installations/processes. Values are JSON copies; `nil` deletes. Each mod's complete serialized UTF-8 JSON object is limited to exactly 4 MiB (4,194,304 bytes), including escaped keys, nested values and punctuation, with oversized sets rejected unchanged. Values may nest at most 255 containers (256 including the namespace object); non-finite numbers and file integers outside signed 64-bit range are rejected.

Pending writes are batched about two seconds after the first change and at orderly shutdown. `flushModStorage()` waits globally for all mods' pending/in-flight writes; failures error and retain pending changes for retry, while background failures are logged. Crashes may lose unflushed data. Files are plain JSON at `<storageDirectory>/modstorage/mod-<lowercase SHA256 of namespace UTF-8>.json`; edit only while closed. Bad files error rather than being silently emptied or overwritten. OpenStarbound's old mod-storage files are not automatically imported.

## Bundled mod compatibility

### Loading the bundled sources

Physical names and metadata dependency names serve different purposes:

| Repository source | Distribution pack | Metadata `name` |
| --- | --- | --- |
| `assets/asterbound` | `asterbound.pak` | `asterbound_base` |
| `assets/asterbound-compat` | `asterbound-compat.pak` | `asterbound_compat` |
| `assets/asterbound-legacy` | `asterbound-legacy.pak` | `opensb_base` |

The compatibility source contains optional fixes and does not require any third-party mod to be installed. Distributions ship it beside the main pack; Nix packages install it as a sibling directory. Normal asset-directory scanning loads it automatically. Custom boot configurations using explicit `assetSources` must include it and use the current physical names. Do not keep duplicate old/new bundles in the same scanned directory.
`asterbound_base` uses a priority lower than user sources and requires `base`, so `base` is loaded before any source that can be pulled in by another mod's `includes`. This prevents negative-priority translation sources such as `ErSchinese` (which includes `Elithian_Races_Mod`) from loading Elithian before `base` and silently dropping its patches to base assets.

Owned virtual paths move from `/scripts/opensb/`, `/interface/opensb/`, `/humanoid/opensb/`, `/objects/opensb/`, `/projectiles/opensb/` and `/opensb/` to the corresponding `asterbound` segments. Root artwork is now `/asterbound/modicon.png`, and `/binds/opensb.binds` becomes `/binds/asterbound.binds`; the public input group remains `opensb`. External Mods must migrate imports, resource references and patches targeting these owned paths. No old-path aliases are shipped. Projectile/entity IDs, protocol fields, save identifiers and OpenStarbound Lua context names are unchanged.

The main and compatibility bundles share `version.json`'s `assetVersion`, reset to `0.1.0.0` for Asterbound; see [version synchronization](building.md#packaging-and-version-metadata). Their former upstream version series are not continued. The metadata-only legacy marker has its own `1.0.0` version and is not an engine asset-version check target.

A metadata-only legacy dependency marker is bundled alongside the real Asterbound sources. Its `name` is `opensb_base` and it requires `asterbound_base`, so external Mods' existing `requires` / `includes` retain their dependency ordering without engine changes. It contains no scripts, patches or artwork and does not restore old resource paths, source-name lookup behavior, APIs or `opensb_compat`. Remove any separately installed fake `opensb_base` marker when using this bundled source. Do not install actual old upstream bundles alongside Asterbound: they can override the marker and apply old assets or patches again. Migrate remaining old imports, patches and `opensb_compat` dependencies to the current names. Rebuild the engine and install its matching Asterbound bundles together.

Object lighting honors an explicit `lightType`. The bundled `PointAsSpread` conversion applies only to light-emitting legacy objects without a `lightType` whose `pointLight` is not `true`.

To style the managed [chat pane](lua/openstarbound/chat.md#presentation-and-storage), patch its `chatColors` instead of copying the script. For the shader editor, set `optionBackground` in `/interface/asterbound/shaders/shaders.config` to an image path to change both the option rows and the banner. The default is `/interface/asterbound/shaders/tab.png`.

The compatibility pack connects Star Custom Chat 2.3.0 (Workshop 3208917628)
to the managed chat pane. It uses the mod's layout, plugins and text editor;
no old OpenStarbound asset pack or server-side installation is needed.

### Legacy material sort keys

During `postLoad` the compatibility pack checks indexed `.material` and `.matmod` assets, including their inline or referenced render templates. If the effective `zLevel` is a negative signed 32-bit integer, it sets only that consumer's `renderParameters.zLevel` to its unsigned equivalent. For example, Extended Story's `supervoidblock` keeps the old sort order of `-1` as `4294967295`. A local override wins over the template. Shared templates, unrelated negative fields, fractional values and out-of-range integers are left alone. Assets introduced or changed by a later `postLoad` script are not rescanned.

Project Ancient Cosmos 2.1's Black Matter (`/tiles/materials/blackholematerial.material`) uses `-5000`; the normalized key is `4294962296`. If startup instead reports `18446744073709546616`, check the log for the loaded `asterbound_compat` source and the `Normalized legacy zLevel` line for this material. See the local pack override instructions below.

### Compatibility by asset format

These rules apply to matching formats, including new mod versions. They change loaded assets, not the installed files.

- **UI:** In `.tooltip`, `.itemdescription` and interface, UI, GUI or quest `.config` files, labels, text boxes and buttons accept decimal `fontSize` values and numeric strings. Sizes truncate toward zero (`7.2 → 7`, `6.8 → 6`); unusable values fall back to the widget default. Button size zero remains valid. In an `itemList` row with both `priceLabel` and `itemName`, zero hides the corresponding label unless visibility is explicit. In object and profession configs only `paneLayout` and `gui` are inspected. Script `data` is left alone.
- **Help:** `/help` headings accept a single legacy `%s` instead of `<commands>`. Escaped, multiple or already migrated placeholders and individual command descriptions are left alone.
- **Damage teams:** Monster `baseParameters.damageTeam`, NPC `damageTeam` and unambiguous monster, NPC and supported monster-spawner parameters in Tiled dungeon maps accept legacy numbers. Values truncate toward zero, then wrap into `0–255` (`666 → 154`). Script payloads, unrelated objects and shared map defaults are not rewritten.
- **Images:** Mod projectiles can use a PNG path in `frames` when `image` is absent. Material items can use the misspelling `inventoryIcom` when `inventoryIcon` is absent. The referenced PNG must exist; frame counts and explicit destination fields are preserved.
- **Object lights:** In `.object` files, a zero or negative `flickerPeriod` disables flicker without removing the light. With a positive period, negative `flickerPeriodVariance` and `flickerIntensityVariance` values become zero. Reversed intensity endpoints and positive variances larger than the period are valid and remain unchanged.

### Guarded repairs

These are provider/version/content-guarded compatibility fixes, not global suppression of invalid patches or Lua errors. Unknown versions, changed content and foreign providers are not blindly patched. No installed mod files or saves are rewritten; restart the game after installing the compatibility source.

For [StarCore Simplified Chinese](https://steamcommunity.com/sharedfiles/filedetails/?id=807695810) (`SChinese`, version `V108_241106_09`), the compatibility source removes four unused `require` calls from `/scripts/replaceTags.lua` during `onLoad`. Later sources and `postLoad` scripts can load `util.lua` without re-entering it through the tag helper. The rule checks the effective provider and the fingerprint of the entire Workshop script (LF or CRLF), so a modified helper with the same header is left alone. The tag replacement function, its callers and the engine's cycle detection are unchanged.

Additional guarded repairs cover:

| Mod or area | Repair and limits |
| --- | --- |
| Arcana 1.4.2.9 / 1.4.2.10 | Its `dump` helper uses a local display key instead of assigning to Lua 5.5's read-only loop variable. Deployment and relic behavior are retained. |
| [Multipass: Arcana Addon](https://steamcommunity.com/sharedfiles/filedetails/?id=3526809885) 2.15.1 / Arcana 1.4.2.10 | Restore the Multipass menu, Arcana update notice, Titancorp Credit Shop, crafting ingredient tooltips, Seeker Level, Guidebook and Relics panes. Also covers Voyage 3.4.2.2's relic, guide and collection pages and Titancorp Expansion 2.4.5's Digital Bank. Missing addons keep their normal hints or fallback without asset-load errors. |
| Geode Cracker 3 | Restore both frames of the geode's `firing/fire` animation without slowing down cracking. |
| K'Rakoth 1.5.5 | Use one blank frame for `blade/extend` and `blade/retract` on the Chthonic Spear, keeping both 0.15-second transitions. |
| [Multiplayer guns](https://steamcommunity.com/sharedfiles/filedetails/?id=1931428350) alpha 25 | Break the `config` ↔ `directory` and `rails` ↔ `rail` import cycles during item initialization. The engine still rejects unrelated Lua cycles. |
| Known translation/UI and weather patches | Preserve translated fields and registered patch order while adapting changed schemas. SChinese's complete matter-manipulator translation follows QuickbarMini's active `.original.config` pane; Project45 loot changes follow the relocated treasure pools. |
| StarforgeSchinese 1.1 / IWUniWardrobe 0.2.2 / The Black Armory Chinese 1.4 | Keep weapon subtitles and object descriptions, apply Starforge dungeon labels when More Planet Info supplies them, preserve rebel chest equipment and restore the translated tenant dialogue. |
| OpenUI 1.1.2 / 1.1.3 | Adapt the theme to the unified controls, graphics, shader and voice settings. The 1.1.3 layout keeps the voice reset buttons and video status text inside their panels. |
| Neia | Register its bundled spear-throw ability. Existing spear-throw mappings supplied by another mod are preserved. See the real dependency below. |
| Draconis | Repair staff emitters and the pet-spawner path. |
| PropPack | Repair the bundled upper-bed callback and empty drop pool. |
| Halloween | Repair malformed path/art references; the absent `pumpkinfrag` physics definition is not guessed. Its two unresolved projectile references remain an upstream defect. |
| Brewology / docking bay | Repair legacy frame aliases. With a cockpit that lists dungeons, the Brewology Chinese patch 1.0.0 displays abandoned hut labels for Brewology 1.0.0.2 or 1.0.0.3. Leave the vanilla cockpit unchanged. |
| Titancorp 2.4.4 / 2.4.5 | Repair the byte-identical duplicate projectile and powered food-maker integration. Verified object, recipe and implementation fingerprints guard the repair; authored recipes and power behavior are retained. |
| The Forge: Blade Dance 0.7.1 | Make the five custom-weapon recipes' global carrier-image paths absolute without replacing or changing their encoded artwork. Already-saved custom item descriptors are not migrated. |
| Advanced Teleporter Interface 1.1.1 / 1.2.0 | Missing optional scripts produce concise warnings, including during 1.2.0's deferred object inspection. Other inspection failures log the full diagnostic separately at Info level. |
| [FFS Dungeon Tweaks](https://steamcommunity.com/sharedfiles/filedetails/?id=2834081743) 4.18 / 4.21 | Restore the fourth hardcore cave portal's exit. With FFSSchinese beta2.2, translate the five log pages and skip retired Whitecrow messages. With RPG Growth 2.01HF, keep experience drops on existing monsters and bosses without recreating a removed boss pool. |
| Cyberpunk 77 UI and HUD 1.1 | Hide the graphics and team-invite titles without invalid zero-sized labels. The chat and Options adapters retain the theme's colors and artwork on supported layouts. |
| Galaxy in Conflict v4.3.2a | Preserve NPC range sampling, bomb-tile drawing and the live Sika helicopter script; use GIC's own silent skeleton hurt sound. NPC and container loot tables use the vanilla empty pool for no-drop rolls, without redistributing their weights. Known grenade animations with a zero-duration firing-to-armed transition retain their frames and advance to `armed` on the next normal animation update through the animator's non-positive-cycle handling. |
| FrackinUniverse 6.5.8 | Repair read-only loop assignments in player deployment, SAIL, the Item Transference Device and Item Network Terminal. Correct all ten `odb100` Shadow palette keys to hexadecimal `0db100`. FRHelper tracks its own successfully loaded scripts instead of the removed engine-internal `_SBLOADED` global; callback caching and failed-load retries remain intact. |
| [FFS] "Dae Victims" patch 1.0 (local `ttp2 ffs_dae victims.pak`) | For this package's monsters and its `ffs_cultist_*_dae` family, also normalize a root `damageTeam` and use the monster default team `2` for nonnumeric values. Other mods do not inherit this fallback. |

Rebuild the engine and compatibility source together when building from source: source-owned patch/load-script replacement uses the [current Assets APIs](lua/openstarbound/assets.md).

The GIC/FU repairs (originally released as upstream compatibility assets **1.1.2**) require the exact effective provider, metadata version and full source fingerprint (accepting LF/CRLF differences only). They do not rewrite Workshop packages or saves. The current compatibility pack requires the renamed `asterbound_base` source; do not install it as a drop-in update to an upstream OpenStarbound installation.

For an immutable Asterbound installation already using the new identities but bundling an older compatibility source, a newly packed `asterbound-compat.pak` in its later-scanned `mods` directory replaces that source by its `asterbound_compat` identity; it is not a second set of patches. Restart the client to use it. Remove that temporary override once the installed distribution ships these repairs, so an old local pack cannot mask future bundled updates. Do not numerically compare the former standalone compatibility versions with Asterbound's reset asset release numbers.

Linux isolation checks used the official GIC v4.3.2a and FU 6.5.8 Workshop packages separately: GIC character/world entry and live helicopter initialization; FU player initialization, real-source SAIL navigation and racial-bonus toggling; real wired storage bridges, an ITD and a terminal transferring 37 items, then withdrawing 5 with 32 remaining. All eight repaired Lua scripts compile in the target engine. Guard checks cover absent/foreign providers, unknown versions/content, LF/CRLF and repeat application; FRHelper's callback cache, multiple helpers/contexts, callback-free loads and failed-load retry were also exercised.

GIC can be played without [Otherworlds](https://steamcommunity.com/sharedfiles/filedetails/?id=3731148374). The compatibility pack skips known GIC integration recipes whose Otherworlds materials or workbenches are unavailable and avoids teaching missing workbench blueprints on pickup. It does not create substitutes for `gico_*` items or remove the conversion workstation from existing saves. With Otherworlds installed, its materials, recipes and normal workstation unlock remain available.

This is not a complete campaign, multiplayer or native Windows/macOS acceptance test. Missing upstream artwork/music is not fabricated and dormant broken scripts are not blanket-migrated. The bomb-tile script is repaired, but its complete minigame was not played: this package lacks the referenced `gic_cain_teleporterbomb` object definition. These fixes do **not** make the two overhauls compatible with each other: [GIC's author](https://steamcommunity.com/sharedfiles/filedetails/?id=2754886445) recommends separate play, and [FU's incompatibility list](https://frackinuniverse.miraheze.org/wiki/Incompatible) explicitly lists GIC. Keep separate characters and universes.

### Large collection repairs

The startup log summarizes collection repairs per mod and load phase. `unsupported` indicates a version or Workshop ID mismatch, `overridden` a different file owner, `unverified` unavailable or changed source bytes, and `dependency` a missing or changed prerequisite. `missing-slot` means that the provider's patch was not registered on that target. `divergent` means that two registrations were not proven equivalent, so both were kept. To see individual paths, set `verbose` to `true` in `/scripts/asterbound/compat/diagnostics.config` before loading the compatibility source, then restart.

Only groups with an installed provider are read. Files sharing a rule still pass or fail independently. Bundled UI adapters check the relevant Asterbound assets rather than requiring an old product version; a changed layout is not automatically trusted. Before distributing custom rules, run `python3 scripts/ci/check-compat.py` from the repository root.

The bundled `collection.lua` rules cover the inspected 840-PAK collection, including its **CN United Front GIC 3.1.1**, not just the separate official GIC release above. Each replacement requires its exact provider, exact metadata version (`version` or an explicit `versions` list of exact strings), complete source fingerprint and any declared dependency fingerprints. Text fingerprints accept CRLF/LF differences only; binary artwork guards use the original bytes. Patch and metadata-script replacements retain their owning source and registered order. A rule with an unmatched edit is not partially applied.

| Area | Repair and boundary |
| --- | --- |
| Lua migration | Repair known mod scripts, including Arcana automation and live GIC/expansion scripts; unreferenced drafts and ambiguous broken gameplay code are not blanket-rewritten. |
| HLib, Classic Quickbar, Stardust and Terra | Preserve shared/cyclic table keys in deepcopy. Repeatable UI/loader entries execute through private cached chunks in their original environment; ordinary `require` caching and cycle rejection remain strict. No fake `_SBLOADED` global is installed. |
| [Classic Quickbar (Workshop 2957136802)](https://steamcommunity.com/sharedfiles/filedetails/?id=2957136802) | The `exec` and legacy `scriptAction` repair covers both the original `pat_QuickbarClassic` 1.3.1 and the separately named `zzQuickbarPlus` 2.3 fork. It only applies to the known action script. Install one of the mod's listed prerequisites (e.g. Stardust Core Lite); the compatibility pack does not supply one. The original's Open Quickbar keybind is unassigned by default. |
| Futara's Dragon Engine 1.547 / 2.012 | Defer the network manager's utility import until `init`, breaking its mutual `require` cycle while retaining utility-first and direct network-context entry points, socket bindings and lifecycle chaining. Both original scripts are fingerprint-guarded; no global cycle detection is relaxed. Characters whose skill system is disabled still opt in through the authored Skill Menu item. This repair does not supply the package's absent optional music-list assets or the separate Dragon Race mod. |
| Futara's Dragon Engine 2.012 rendering and music | Run the original screen shake and wave distortion on Vulkan, preserving all 100 wave slots. Music lists stop at the first missing marker without reporting a load error; existing tracks and the author's fallback playlists are preserved. |
| Futara's Dragon Race 1.545 / 2.012 | Fix the malformed numeric cutoff that prevented the Grand Cross Zana weapon effect from loading. |
| The Escalate Expansion 2.03 | Preserve no-drop chances in both the Workshop and collection editions. Although their version labels match, the editions have different loot tables. |
| GIC 3.1.1 expansion crafting | Convert 70 authored inline recipes to native recipe registration and preserve their former ungated availability. Add an `EXP` category to the three real crafting panes. Register 67 new assets and reuse three guarded canonical recipes: native recipe identity ignores groups, so duplicating those recipes would lose the expansion category. Ingredients, yields and other groups are retained. |
| Returning-player initialization | BLShield seeds its RNG with integral world-clock seconds. RPG Growth 2.01HF renews its continuously-owned player, class, profession, all 39 known specialization abilities and unique-NPC tank shield using fingerprinted authored three-/five-second defaults. On the first renewal of each owned effect, only a nonfinite duration fraction is removed to recover a previously saved infinite timer; valid effects, source entities, removal paths and native range checks remain intact. |
| [Refraction: An Arcana Addon](https://steamcommunity.com/sharedfiles/filedetails/?id=3675902406) 2.978 / 2.9867 | Replace infinite `resioff`, `G_Tibia0` and Tibia upgrade effect durations with finite renewal or the authored default durations; also replace the obsolete `status.isAffected` queries in the LWD and TTX combo scripts. The 2.9867 package is byte-identical to 2.978 after CRLF/LF normalization for these fingerprinted assets, so one exact-version-set rule covers both releases. |
| [RPG Growth](https://steamcommunity.com/sharedfiles/filedetails/?id=1115920474) 2.01HF techs | Nineteen tech scripts no longer pass infinity as an effect duration. Ninja Assassinate uses its configured vanish timer. Toggles, stances and movement abilities renew an ephemeral effect only while it is still active; their original stop, switch and unequip paths still remove it. |
| [Frackin' Universe](https://steamcommunity.com/sharedfiles/filedetails/?id=729480149) 6.5.8 | The Ghost Lantern buffs, Shoggoth shield and four attached monster traits stay ephemeral: immunity can reject an application and a dispel does not itself restart it. Shoggoth keeps its shield ownership across unload. Racial liquid effects cover the next primary update and retain immediate dry removal. |
| Standalone [Frackin' Races](https://steamcommunity.com/sharedfiles/filedetails/?id=763259329) 5.3666 | Racial specials, the NPC handler and configured liquid effects use finite durations. The racial script loader caches successful loads without the obsolete `_SBLOADED` table. This is a separate repair, not a recommendation to install Frackin' Races alongside FU. |
| Last Expedition bow hits | For `GBHGKrArcanaAddon` **1.0.0.0**, runic-arrow hits and obsidian-arrow critical hits use the fingerprinted effects' authored **2400-second** defaults instead of `math.huge`. Preserve resistance stacks and their existing caps; changed effect definitions, scripts or providers remain untouched. This does not claim support for the separately named `GBA_arcane2_shortbow` revision without its original package. |
| RPG Growth AI 1.1 | Reuse radius-30 projectile discovery for one extra logic update, while preserving native CollisionArea selection and per-tick movement, prediction and cooldowns. New arrivals and departures can differ by one logic tick; owner changes or movement of at least two tiles refresh immediately. Dead IDs are rejected before position queries, and departed live histories are pruned on discovery. |
| Minimap Alpha 0.4.0 + Enhancements / Portrait Studio 1.4.1 | Install the big-map terrain scheduler after the enhancement's successful source replacements. Limit terrain candidate/widget work to 64 units per update, including generation retirement; rapid zoom/pan coalesces to the latest viewport and zoom/world changes hide stale terrain until retirement completes. Preserve terrain images, wrapped pairs, live refreshes, waypoints and controls. The already-budgeted small minimap is unchanged; this does not cap unrelated entity overlays or eliminate all possible gameplay stalls. |
| Resource and patch schemas | Repair the Raptorkin recipe comma, Tsaiqir hatch frame reference, known translation/schema conflicts and a monitor's actual icon path. Vanta's codex script addition preserves the base codex defaults. MoreMM's full upgrade/reset patch stays on QuickbarMini's real original pane; only its redundant wrapper registration is removed. |
| Duplicate identifiers | Only reviewed pairs are eligible. Keep both registrations if their identifiers, merged definitions or referenced local resources disagree. The malformed Dreamers tenant pair requires identical known files and no detected direct patch before parsing. This is not a global duplicate remover. |
| Custom collections | Use the real Custom Collections UI dependency below. Preserve selection by collection ID instead of a hard-coded radio index, and separate its entry from Elithian's unique-weapons tab in the known nine-slot layout. Paper Mario 1.0.5.7's two orphan custom-collection declarations have neither definitions nor collectable grants; remove those declarations, retaining its real cooking collection additions and badge gameplay. Missing collections are not fabricated. |
| Stardust Core / StarTech Ultimate Upgrade 1.0.0 | Repair the shared status damage-type key and both effective providers of `playerext.lua`. Support full Stardust's Beta quickbar and Quickbar Mini Alpha v0.36 as well as the previously covered Lite provider; repeated entries use private compiled chunks, not a fake engine cache. |
| Tougher Mobs with Better Loot! 1.11.5 | Repair diagnostic key formatting in NPC, monster and player-companion scripts without removing their lifecycle wrappers. Its NPC and 1269 monster registrations share the actors' main Lua context: a compile failure disables the main AI component, not merely the added loot or stat logic. |
| Meteora Train System 1.4 / Belter Dungeons 2.2.0 | Access the existing `"global"` save and dynamic-hazard keys through bracket syntax, preserving serialized names and train/controller interoperability. |
| Forgemaster's Inventory 1.3 / 1.4 and Mech Detallist 1.3 / 1.4 | Restore the favorites and mech paint scripts under Lua 5.5 without changing the sort order or paint-button positions. Mech Detallist 1.4 adds its NPC hook only if an NPC mech script list is present. |
| StarTech Beta v0.1.5d-9084925 | Repair eight weapon/tool/render/terminal scripts using writable body locals, preserving raw tween samples, interpolation curves and zero-based light coordinates. |
| My Enternia 2.4.0 / 2.4.0e | Format object light tooltips with `%02x` instead of the invalid nested `%02s` conversion; retain authored channel values and two-digit hexadecimal output. |
| Armour Implants 2.0.1 / Weapon Fusion Station 2.2 | Repair ordered stat-row iteration and the fusion script's `0then` token. The fusion pane uses existing native close-button artwork instead of removed inventory-pane paths. Armour Implants still requires its real utility-library dependency. |
| BL2 Tediore turret / DSBots 1.1 | Seed with integral world-clock seconds or the floored, single sampled `os.time() * math.random()` product. Preserve turret direction sampling, sapling-only reseeding and hue choices. Raw non-UTF-8 comment bytes are fingerprinted without replacement decoding. |
| Betabound 18.0.7 / Starforge V.1.2 sky | Order negative debris velocity endpoints without changing direction or disabling Betabound's opt-out tests. The archived and current official Starforge packages inspected here are byte-identical and put their `[-10,-15]` segment inside a block comment; this repair preserves that comment and does not claim to resolve an unprovided active-sky variant. |

The additional repairs were validated with 32 source-backed native replacement cases (including two already-covered providers), 28 target-engine Lua compilations and 288 guard checks covering LF/CRLF, foreign/absent/future/changed sources, repeat application and rejected edit sites. Two shared loader/patch-order regression tests pass. Focused Lua behavior checks cover damage-type accumulation, repeated quickbar execution, hexadecimal light formatting and both seed conversions.

An isolated Linux Asterbound 0.1.2.2 client consumed the final packed compatibility source with real Stardust, StarTech, Ultimate Upgrade, Tougher Mobs, Enternia and both interface packages. Human NPC and poptop main-script updates ran and primary damage reduced health; player damage was checked only after disabling the **private test ship's** authored invincibility. Native item construction and light tooltips passed for 135 light-bearing object definitions in Enternia 2.4.0 and 145 in the inspected 2.4.0e package. Armour implant installation displayed real stat rows; the fusion pane consumed two real broadswords and produced one fused broadsword, then closed and reopened. Earlier fixture failures are not product acceptance failures: ship invincibility, out-of-reach containers and direct client-side container insertion were corrected or avoided before the final UI run.

These checks do not establish complete train routes, every weapon animation, autonomous bot operation, all 1269 monster variants, multiplayer or native Windows/macOS behavior. Unknown active Starforge sky source bytes remain unverified; do not replace their guard with a generic global range sanitizer.

Failed assets are not requeued after cache clearing while their cached error remains. Other queued work can finish; hot reload clears the failure and permits a repaired asset to load. This requires the updated engine as well as matching current asset bundles.

The collection still contains genuinely missing items, divergent identifier collisions and unfinished scripts. These repairs do not supply absent FU content, invent missing artwork/physics or make GIC and FU safe to combine. Test with isolated characters/universes; successful startup is not complete campaign or multiplayer acceptance.

### Workshop compatibility

These bundled repairs address confirmed issues from a 400-item Workshop audit:

- **Lua and APIs:** Fix scripts rejected by Lua 5.5, repeatable pane loaders that relied on the old `require` cache, and invalid RNG seeds.
- **Gameplay:** Replace infinite effect durations with finite timers while retaining the intended renewal, removal and progression behavior.
- **Interfaces and assets:** Restore localized `/help` output, keybinds, and themes such as OpenUI and Cyberpunk. Inventory Interface Redone and the Arcana-style bk3k skin keep all twelve extra cosmetic slots in a separate tray.

Targeted Linux checks used the packed compatibility component and exercised real UI controls, inventory persistence and effect lifecycles. These fixes do not cover unused test scripts, unrelated upstream defects, every gameplay path or arbitrary mod combinations.

## Required third-party dependencies

The compatibility pack does **not** download, install or fabricate dependencies.

| Affected mods | Required base mod | Asset source to check in the log |
| --- | --- | --- |
| Voyage addons | [Voyage](https://steamcommunity.com/sharedfiles/filedetails/?id=2957477338) | `MWHArcanaAddon` |
| Neia harpoons | [Elithian Races Mod](https://steamcommunity.com/sharedfiles/filedetails/?id=850109963) | `Elithian_Races_Mod` |
| Metal and Figurines custom collections | [Custom Collections UI](https://steamcommunity.com/sharedfiles/filedetails/?id=760881689) ([upstream source](https://github.com/NotMrFlibble/CustomCollectionsUI)) | `CustomCollectionsUI` |

Voyage's missing items, builders and NPC scripts are not fabricated. Neia's harpoon physics preset and return sound are absent from Neia itself; the compatibility source does not redistribute the missing audio or substitute unrelated sounds. Installing Elithian also installs its gameplay content.

After installing dependencies, restart and check the actual asset-source names. A translation or addon with a similar name is not the base mod. Alternatively, disable the addons requiring the missing base rather than manufacturing its items or scripts.

## Mod error diagnostics

### Reproducing and collecting logs

1. Reproduce with separate test storage, mods and logs, not a production character or universe. Follow the [runtime setup instructions](../README.md) for your distribution and confirm which asset sources were loaded.
2. Check the first diagnostic and its target, patch and script providers before removing mods. A provider identifies the executing code or resource, not necessarily the cause of a conflict.
3. Enable Debug logging when the concise summary is insufficient. For installed commands on `PATH`:

   ```sh
   asterbound -loglevel debug
   # Or run the dedicated server:
   asterbound_server -loglevel debug
   ```

   For a local build, use the executable path from the [build guide](building.md) and append the same option. Use your isolated runtime configuration with either command.
4. Keep the complete relevant diagnostic, including Debug details and the loaded asset-source list. Do not report only the last cascading error.

| Option | Effect |
| --- | --- |
| `-loglevel debug` | Includes complete original exception chains, Lua tracebacks and native stacks in Debug records. |
| `-verbose` | Enables stdout logging; does **not** enable Debug. |
| `-quiet` | Disables stdout logging, not the configured log file. |

### Identifying a failing entity

For errors returned by entity creation, initialization, updates, removal or rendering,
look for `Entity` and `Stage`. The report includes the runtime ID, authority and
position when available. A failed network create may identify the incoming ID
before it has a position. `ClientSubWorld` identifies a local client world slot,
not a celestial address. Player UUIDs are omitted from the entity fields.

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

Ordinary entity log messages are capped at 8 KiB before the log prefix. Long
fields, script lists and caller lists can be abbreviated. Enable `-loglevel debug`
**before** reproducing to capture the full diagnostic. That does not restore
discarded trigger history. Identical script errors can be counted together;
a different trigger chain gets its own first report. When reporting a bug,
include the game and mod versions, reproduction steps and the first diagnostic.
Review paths and script-provided text for personal information before sharing.

### What provider information means

Lua runtime errors retain their original traceback and append a deduplicated `Lua source providers` summary for scripts on the failed stack, including coroutine failures. Engine-loaded scripts use their actual loaded provider: the mod's `friendlyName`, internal `name`, and directory or `.pak` path. Syntax and indexed-script read failures also include provider context. Missing or invalid optional metadata falls back to the source path. Chunk names remain unchanged; provider snapshots are recorded during loading, not by scanning mods every frame.

JSON and image Lua patch errors identify the target asset, patch path and exact executing patch provider, even when another mod overrides the same virtual patch path. Asset `onLoad`/`postLoad` failures also include provider metadata. Diagnostics do not track configuration changes field by field. Dynamically generated code without a registered provider retains its original error information.

Database per-file validation adds the concrete asset path and provider where available, including valid JSON with missing or invalid fields. More specific nested asset and patch attribution takes precedence. Recoverable entries still log and skip or use their existing fallback; diagnostic context does not make them fatal. An invalid animation state names the state type and state; a monster or humanoid animation error names the owning monster type or species, and a file-backed animation also carries its asset path and provider.

For duplicate material, material modifier or liquid IDs and names, the normal error summary names both declaration files. `first declaration provider` identifies the source of the already registered file; `Asset provider` identifies the source of the file being registered. Both may be the same mod. These are the providers of the effective files, not necessarily the authors of patches that changed their IDs.

### Summaries, full details and failure limits

Error and warning logs use concise, reason-first summaries. Lua syntax/runtime failures, Lua patch syntax/runtime failures and resource failures have separate categories, with execution phase, live script locations and providers where available. Typed causes survive native callbacks and ordinary Lua rethrows. Repeated wrapper contexts and identical provider labels do not obscure the original reason; distinct call sites remain visible.

Full diagnostic rendering is deferred until a Debug sink is enabled; ordinary errors and warnings do not resolve native stacks. Final fatal dialogs and stderr summaries stay concise when the owning logger has reported the error. Failures before a logger is available, or while writing the log itself, retain full emergency diagnostics on stderr. Bootstrap failures before log settings are applied cannot be controlled by `-loglevel`. Error objects and programmatic full diagnostics are unchanged.

Repeated structured Lua runtime/syntax and Lua patch diagnostics are aggregated per logger. The first occurrence keeps its summary and, when enabled, complete Debug details. Matching subsequent occurrences are counted without rendering or writing those details again; the next matching occurrence after five seconds reports the additional count. Identity includes severity, operation, reason, script locations/providers and asset/patch attribution, so different failures remain distinct. The retained identity set is bounded; eviction permits a fresh first report. Asset reload and Lua engine restart start a new diagnostic epoch, as does enabling Debug for an identity previously seen without Debug.

Aggregation changes output only: cyclic `require` still fails, failed modules remain retryable, and typed errors, script isolation and logging I/O failures keep their existing behavior. Native-origin cycle errors are explicitly classified as script runtime diagnostics; unrelated native API failures retain their native classification. Arbitrary `sb.logInfo`/`sb.logWarn`/`sb.logError` messages are not deduplicated. File logs independently use [bounded size-based rotation](building.md#runtime-paths-and-data-import), including for Debug and non-exception messages.

Native errors capture stack locations at their origin but defer symbol resolution until full details are requested. Copies share immutable diagnostic payloads; short and full renderings are cached independently and support concurrent readers. Captured addresses and module-relative locations remain in full details when symbols or a loaded module are no longer available. Related cleanup failures retain both diagnostics without changing the primary error's classification.

Native callback errors keep their string-valued Lua representation; built-in `error`/`pcall` behavior is unchanged. Summary transport is identity-bound and bounded. Deliberately rewritten errors are treated as new errors unless a complete known payload with a verified live Lua location prefix is preserved. This avoids guessing a mod or reusing a previous failure's attribution.

## Script failure isolation

Ordinary Lua load, initialization, update, message-handler and shutdown-hook errors stay local to gameplay script hosts: techs, active items, companions, deployment, entities, scripted windows and world/universe contexts. The failed session still logs its diagnostic and is disabled until reinitialization; `eval` failures retain their usable context. Hosts continue their existing empty-result fallback and remaining native work instead of escalating a script error into a lost game session. An NPC with a failed script can be removed normally, and a failed entity message can receive an unhandled-message response without disconnecting its sender.

This is **not** a main-loop catch-all. Asset acquisition, host setup, script-storage persistence, callback cleanup, thread reclamation and logging failures still propagate. If script execution and cleanup both fail, both diagnostics are retained and the infrastructure failure takes precedence for recovery decisions. Explicit host failures preserve their non-recoverable identity through native callbacks and unchanged Lua error rethrows; ordinary game-API and argument errors keep their normal Lua behavior. Built-in `pcall` and `error` are not replaced.

Native member callbacks registered from a script run inside the issuing component's execution boundary, even when the callback targets a different pane. Registration only borrows the issuer; it does not extend the component's lifetime. Session retirement revokes callbacks before the issuer's storage is released. Retired session callbacks remain inert, and a callback failure disables its issuer rather than the target pane.

**Optional presentation is not a session failure.** A bad button sound does not cancel the click. An invalid cursor override keeps the last usable cursor; a malformed `ShowPopup` is skipped without dropping the next interaction. Missing or malformed cinematic content stops the overlay and releases its input/audio restrictions. Renderer or mixer failures are not treated as bad media.

`playCinematic`, `playAltMusic`, and `stopAltMusic` reject invalid arguments on the requesting promise without applying a partial request or disconnecting the recipient. This does not relax transport, ownership or world-state checks. If a warp target disappears between validation and admission, the original warp fails and recovery uses the return position or the player's ship; fallback attempts are bounded.

Invalid display and camera preferences keep the last valid value for that field (built-in defaults at startup). Rejecting an unsupported output mode is recoverable only if the renderer still has a usable output. Device loss and frame-submission failures are not preference errors.

An unreadable character name excludes that entry from selection without rewriting its save. If a selected entry disappears, the list refreshes rather than selecting a different character. Missing title music, a bad flight sound or a missing player death particle burst does not interrupt gameplay; death drops and entity removal still run. Invalid tooltip layouts and teleport destinations do not replace a working pane.

Invalid multiplayer ports, unresolvable addresses, refused connections and rejected logins leave the connection form editable with the selected character and entered details intact. This is a retry for **joining**, not a way to keep playing a disconnected world. Invalid join preferences do not open a server to connections. Optional desktop icons, controller/audio devices, microphone capture, and Discord launch registration are not prerequisites for entering a world. Invalid activity text, invites or invite delivery failures do not end the current session.
