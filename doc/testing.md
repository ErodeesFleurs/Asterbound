# Tests and benchmarks

[Project overview](../README.md) · [Build](building.md) · [Development](development.md) · [Architecture](architecture.md)

Run from the repository root. Substitute your configured build directory for
`build/linux-release`. Start with [native CTest](#native-ctest-suites) or the
[Nix runner](#nix-asset-backed-tests). For performance work, see
[benchmarks](#benchmarks) and [runtime measurements](#runtime-performance-evidence).

## Native CTest suites

Use `ctest -N` to list registrations, `-L` for a label, `-R` for an executable
and `GTEST_FILTER` for cases within it. Anchor labels: `Assets` alone also
matches `NoAssets`. Labels overlap and select whole executables.

```sh
ctest --test-dir build/linux-release -N
ctest --test-dir build/linux-release -L '^Fast$' --output-on-failure
./dist/game_logic_tests --gtest_list_tests
GTEST_FILTER='SimulationDifferential.*' \
  ctest --test-dir build/linux-release -R '^game_logic_tests$' --output-on-failure
```

| Label               | Select it for                                                             |
| ------------------- | ------------------------------------------------------------------------- |
| `Fast`              | Asset-free checks without a display or loopback server                    |
| `Unit` / `Contract` | Standalone scheduler and simulation boundaries / core and logic contracts |
| `Toolchain`         | GoogleTest UTF-8 printer compatibility                                    |
| `Logic`             | Game logic, scheduler and (in GUI builds) frontend logic without a window |
| `Network`           | Real loopback sockets and connection workers in `tcp_loopback_tests`      |
| `Integration`       | Cross-system, platform, I/O, network, asset and renderer checks           |
| `Frontend`          | Both frontend logic and asset-backed frontend tests                       |
| `IsolatedDisplay`   | Tests requiring the [private display launcher](#graphics-and-startup)     |
| `NoAssets`          | All asset-free registrations, including display tests where built         |
| `Assets`            | `game_tests` and, in GUI builds, `frontend_tests`                         |

The [native presets](../source/CMakePresets.json) select `NoAssets`. To reproduce
the Linux CI split, run `-L '^Fast$'`, then `-L '^Integration$' -LE '^(Assets|IsolatedDisplay)$'`,
then `-L '^IsolatedDisplay$'` under the display launcher. A suite can span
executables; check the [manifest](../source/test/CMakeLists.txt) and the case
list before treating a filtered run as coverage.

### Native exception traces

Full Unix diagnostics report the call site address, captured module path and
`+0x` offset even when a function name isn't exported. For source lines use
the **same build** with its debug information, not a rebuild of the same tag.
For a Linux PIE or shared library, pass the offset (without `+`) to
`llvm-symbolizer --obj=/path/to/module 0xOFFSET`. For a non-PIE executable use
the absolute address. On macOS use `atos -o /path/to/module -l 0xBASE 0xADDRESS`,
where `BASE` is the address minus the offset. The address already points inside
the call instruction; don't subtract another byte.

### Owned assets

Set `ASTERBOUND_ASSETS` to the directory containing your `packed.pak`.
A configured `-DSTAR_TEST_ASSETS=/absolute/path/to/Starbound/assets` takes
precedence. Missing configuration **skips** these tests; an invalid directory
fails. `-DSTAR_BUILD_ASSET_TESTS=OFF` omits them from CTest and the default build.
`RootTest.LuaHttpCancellation` in `game_tests` requires a GUI build for the client
HTTP module, but runs against loopback without a display.

```sh
export ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets
ctest --test-dir build/linux-release -L '^Assets$' --output-on-failure
GTEST_FILTER='EntitySnapshot.*' \
  ctest --test-dir build/linux-release -R '^game_tests$' --output-on-failure
```

The [asset runner](../source/test/run_asset_tests.cmake) runs one process per
executable with vanilla assets and the three bundled sources, not normal saves
or Workshop subscriptions. Find the private boot configuration, storage, logs
and `results.json` under `<build>/test/runtime/<executable>/<run-id>/`.
For full frontend surface coverage use the display launcher below.

### Compatibility rules

Run `python3 scripts/ci/check-compat.py` without game assets. For the loader's
batch isolation, raw versus normalized guards, duplicate registrations and
later overrides, use an asset-enabled test build and an owned base pack:

```sh
python3 scripts/ci/smoke-compat.py ./dist/game_tests /path/to/assets/packed.pak
```

This runs in temporary storage without Workshop subscriptions. A successful
process exit without the fixture's completion marker does not count as a pass.

### Graphics and startup

The no-assets bootstrap check exercises the graphical client's `-version`
path with redirected or missing output handles. It does not load a world.

```sh
python3 scripts/ci/smoke-client-startup.py dist/asterbound
```

On Windows use `python` and `dist/asterbound.exe`. For Linux GUI tests install
Xvfb, a Vulkan driver and the Khronos validation layer. The frontend tests also
need Openbox to acknowledge real fullscreen and window restore requests:

```sh
python3 scripts/ci/linux/with-test-display.py \
  ctest --test-dir build/linux-release -L '^IsolatedDisplay$' --output-on-failure
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets \
  python3 scripts/ci/linux/with-test-display.py --openbox \
  ctest --test-dir build/linux-release -L '^Frontend$' --output-on-failure
```

The launcher creates private HOME/XDG directories and an authenticated Xvfb
lease. Do not set `ASTERBOUND_RENDER_TEST_DISPLAY` yourself. Without a requested
display, surface cases skip; a mismatched lease fails. The Nix shell supplies
software Vulkan and validation layers. Outside Nix, put driver overrides in
`env` **after** the launcher, not in the global desktop environment.

To exercise content failure isolation through the Linux client, install
`xdotool` and ImageMagick (`import`) and choose a new evidence directory:

```sh
python3 scripts/ci/linux/with-test-display.py \
  python3 scripts/ci/linux/smoke-fault-isolation.py \
  dist/asterbound /path/to/assets/packed.pak build/fault-evidence
```

This creates a temporary character using the bundled 1000×680 UI. It rejects
a missing projectile and a failed insertion, then throws a valid item after
script, animation, pane and particle errors. The second client reads the
saved character and stacks without granting items. Check the `/faults` and
inventory screenshots alongside the two logs. No normal save or Workshop
directory is needed.

For a rendered session, isolate HOME, XDG, D-Bus and writable storage. Use an
actual presentation surface, check synchronization validation through teardown
and inspect native pixels, not just the render graph. Exercise resizing, VSync,
output mode changes and recovery after failed changes. Software SDR rendering
cannot establish physical HDR presentation or another platform's behavior.

## Nix asset-backed tests

These apps run `game_tests` only. The Nix build checks `NoAssets` separately:

```sh
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets nix run .#game-tests
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets nix run .#asserts-tests
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets ASTERBOUND_TEST_JOBS=4 nix run .#sanitized-tests
```

Choose the [runner](../nix/run-game-tests.py) isolation level independently
of the filter. `--mode` overrides `ASTERBOUND_TEST_MODE`.

| Mode       | One process and private runtime per | Use                                              |
| ---------- | ----------------------------------- | ------------------------------------------------ |
| `fast`     | executable, streamed output         | Local iteration; no discovery pass               |
| `grouped`  | selected GoogleTest suite           | Regular and assertion builds (default)           |
| `isolated` | selected case                       | Diagnosing order dependencies; sanitizer default |

```sh
export ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets
nix run .#game-tests -- --mode fast --gtest_filter='SongbookTest.*'
nix run .#game-tests -- --mode grouped --gtest_filter='RootTest.*:SongbookTest.*'
GTEST_FILTER='SongbookTest.*' nix run .#game-tests -- --mode isolated
```

Grouped and isolated runs discover the matching names once using GoogleTest.
A filter selecting no enabled cases fails. Use `--gtest_list_tests` to list
without running. Each invocation writes a fresh `run-*` below the report root
with `summary.txt`, per-process `results.json`, `output.log` and private
storage. Multi-process runs also record `cases.list` and `cases.txt`.

| Setting                   | Meaning                                                                                                                             |
| ------------------------- | ----------------------------------------------------------------------------------------------------------------------------------- |
| `ASTERBOUND_TEST_JOBS`    | Concurrent groups or cases; default `1`. Increase only with sufficient memory.                                                      |
| `ASTERBOUND_TEST_OUT`     | Report root; default `./game-tests-report`.                                                                                         |
| `ASTERBOUND_TEST_TIMEOUT` | Timeout per process, not per case within a group; default 300 seconds, or 900 for assertion/sanitized apps. Use `0` for no timeout. |

Modes repeat asset initialization differently; their durations are not
comparable engine-speed measurements. Sanitized builds enable mimalloc
`MI_TRACK=ASAN` and `MI_DEBUG=ON`: small overruns may be detected on free, not at the
write. LSan checks intercepted system allocations, **not individual mimalloc
allocations**, so a pass does not prove engine/Lua allocations leak-free.

### Targeted ASan and UBSan review

After a full [native review queue](development.md#unified-review-queue), run on Linux:

```sh
nix build .#sanitized -o result-sanitized
python3 -B scripts/ide/sanitizer_triage.py --bin-dir result-sanitized/libexec --no-assets
python3 -B scripts/ide/sanitizer_triage.py --bin-dir result-sanitized/libexec --assets /path/to/Starbound/assets
```

Use a build from the same source revision. The runner needs `nm`, and Xvfb for
frontend cases. It records binary hashes and checks runtime symbols, not build
provenance. The asset run includes the asset-free cases. Each selected binary
runs once with exact GoogleTest names, private storage and a 900-second timeout
(`--timeout` overrides it). See `build/sanitizer-triage.*/summary.json` and the
per-binary logs. Unmapped P0 signals, missing or skipped cases, process failures
and sanitizer reports fail the run. A sanitizer report belongs to the process,
not automatically to every mapped site. Passing related tests does not prove
line coverage, moved-from semantics, or that fast-math retained a validity check.

### ThreadSanitizer

```sh
nix build .#tsan -L -o result-tsan
TSAN_OPTIONS=halt_on_error=1 ./result-tsan/bin/tcp_loopback_tests
```

This independent Linux headless build checks core concurrency and cross-thread
allocation transfers, the fixed scheduler and main-thread dispatcher, and the
full TCP loopback suite. It instruments the engine, Lua and static mimalloc
together, including libc++ synchronization for `call_once` and smart pointer
control blocks. TSan owns global C++ allocation operators, so this is not a check of
the production out-of-memory policy. Do not mix it with ASan objects or reuse
a normal mimalloc archive: address reuse can look like a race across threads.

With a full native review queue, select related concurrency cases separately:

```sh
python3 -B scripts/ide/sanitizer_triage.py --tsan --bin-dir result-tsan/libexec --no-assets
python3 -B scripts/ide/sanitizer_triage.py --tsan --bin-dir result-tsan/libexec --assets /path/to/Starbound/assets
```

The headless asset run adds content reload, resource cancellation and world
generation. Add `--with-http` only for a TSan build with `guiSupport = true`;
its Lua HTTP cancellation test uses loopback. `build/tsan-triage.*/summary.json`
separates scheduling and allocator controls from related production captures.
`not-selected` means the build or asset mode excludes a case; `manual-review`
means no concurrent consumer was mapped. Neither is a pass. A clean run only
describes the observed interleavings, not the lifetime safety of every closure.

### CopyProf

On x86_64 Linux, the first build compiles a pinned LLVM snapshot from source.
It uses the usual xclang libc++ SDK but builds its own C++26 modules. Keep the
build tree separate from release, ASan and TSan. No proprietary assets are
needed for the compiler or allocator checks.

```sh
nix build .#copyprof-compiler -o result-copyprof-compiler
nix build .#copyprof -L -o result-copyprof
export COPYPROF_OPTIONS="external_symbolizer_path=$PWD/result-copyprof/bin/llvm-symbolizer:must_allocate=true:obj_size_threshold=4095"
./result-copyprof/bin/copyprof_test bytes readonly
./result-copyprof/bin/copyprof_test bytes modified
```

CopyProf reports the destruction stack of a copy that remained unmodified.
The example requests copies with heap allocations and more than 4095 total
bytes, including owned allocations. Only `readonly` should report. Substitute
`vector` for `bytes` to check global C++ allocation instead of `ByteArray`.
Lower the threshold for smaller objects.
For asset-backed tests use `result-copyprof/bin/run-game-tests` with the same
environment and inspect the per-run `output.log` files.

Only this diagnostic build routes global C++ allocation, engine buffers and
Lua storage through the profiler instead of mimalloc. It does not measure
production allocator performance or test its out-of-memory policy. External
libraries are not instrumented. A report is a lead, not a failed test: review
ownership, thread handoffs and snapshot lifetimes before removing a copy.

After a full native diagnostic run, collect symbolized logs from successful
tests built from the same sources, with the same CopyProf options. Keep the
readonly/modified controls separate from workload totals.

```sh
python3 -B scripts/ide/copyprof_triage.py build/my-run/*/output.log > build/copyprof.json
```

Hotspots group reports by top symbol and ordered project file/line stack,
ranked by cumulative transitive bytes then report count. `samples` gives
per-log totals and the first report line. `same_line` matches a production
diagnostic somewhere on the destruction stack; `same_file_only` is navigation
context, not evidence of a hit. Neither identifies the copy constructor call.
Check `no_project_frame` before interpreting empty matches. Counts describe
reported copies only, not allocation traffic, saved memory or execution time.

## Regression coverage and test design

Group [test sources](../source/test/) by subject; put cross-system scenarios
in `integration/` and shared fixtures in `support/`. Register sources in the
[manifest](../source/test/CMakeLists.txt). Keep `Suite.Case` names stable across
moves and choose the least expensive fixture that exercises the real behavior.

- Prefer bounded, deterministic cases and independent expected results. Check
  ordering, ownership, committed state and recovery after failure, not just a
  return code. Assert exact wording only when it is part of the interface.
- Use real assets for catalog, script and persistence behavior. Never point
  tests at a production player or universe. Keep mutable roots and storage
  private to the test; use ephemeral ports for loopback.
- Test wire and save compatibility with known bytes and failed reads, not just
  round trips. For snapshots distinguish authoritative state from replica
  defaults; see [world extensions](lua/asterbound/world.md).
- For concurrency, synchronize on observable progress with a deadline. Cover
  cancellation, reentry and teardown. Do not replace a live network handshake
  or a renderer acknowledgment with a fixed sleep.

## Benchmarks

### Build and run

Build the headless executables, or use a separate result link for GUI targets:

```sh
nix build .#benchmarks
./result/bin/core_benchmarks --benchmark_repetitions=7 --benchmark_out=core.json --benchmark_out_format=json
nix build .#benchmarks-gui -o result-benchmarks-gui
```

Native builds require `STAR_BUILD_BENCHMARKS=ON` and
`VCPKG_MANIFEST_FEATURES=benchmarks`; executables land in `dist/`
instead of `./result/bin/`. See the [build guide](building.md) and
[benchmark targets](../source/benchmark/CMakeLists.txt).
Asset-backed cases require owned assets and explicit private
`-bootconfig /absolute/path/to/sbinit.config`, with separate storage/logs:
**never use your saves**. See [runtime paths](building.md#runtime-paths-and-data-import).
GUI cases require a real display.
Use the [benchmark sources](../source/benchmark/) for case definitions and
timing boundaries. List cases before selecting a filter:

```sh
./result/bin/core_benchmarks --benchmark_list_tests
./result/bin/core_benchmarks --benchmark_filter='^Core/AStar/' \
  --benchmark_repetitions=7 --benchmark_out=astar.json --benchmark_out_format=json
```

For asset-backed commands below, put the built tools on `PATH`, set `BOOT`
to a private absolute `sbinit.config` path and `TMP` to a fresh private
directory. Start with one workload, not the entire stress suite:

```sh
game_benchmarks -bootconfig "$BOOT" --benchmark_filter='^Game/AStar/'
stress_benchmarks -bootconfig "$BOOT" \
  --benchmark_filter='^Stress/(Save/ConcurrentWorlds/1|Network/Clients/4|Liquid/Cells/4096)/'
```

### Planet generation

Build `generation_benchmark` with `STAR_BUILD_BENCHMARKS=ON`. Run each case in a
fresh process with a private boot configuration and identical assets:

```sh
generation_benchmark -bootconfig "$BOOT" -planet garden -seed 1234 -regions 16
generation_benchmark -bootconfig "$BOOT" -planet ocean -seed 1234 -route random -regions 8
generation_benchmark -bootconfig "$BOOT" -planet forest -seed 1234 -terraincheck 1
generation_benchmark -bootconfig "$BOOT" -planet forest -seed 1234 -cavecheck 1
```

The small terrestrial fixture uses an ephemeral world. `-coordinate` replaces
both planet and seed with a visitable celestial body. `creation_ms` covers
parameter lookup, template construction and server creation, not asset startup,
travel, client loading or shutdown. `-regions 0` measures creation alone.
The surface route starts at x=0 at the nominal surface height, advancing one
request width (default 32 tiles) horizontally with wrap. Random requests use
seeded centers across the world. Requests can overlap already generated terrain;
compare stage counts as well as latencies. `stage` rows give phase, name, calls,
inclusive ms and self ms. Only self times plus `other_ms` sum to phase time;
nested sector generation also appears inside the spawn and dungeon timings.
Exploration times include only synchronous generation calls, not progress output.
`footprint` rows separate full-sector base tile evaluations from newly sampled
border tiles for placement probes and floating dungeon surfaces. A border tile
may later be evaluated by a full pass; these are work counts, not unique area.
`base_runs` counts prepared vertical runs, including singletons, after resolving
materials and ores. Compare it to `base_tiles`, excluding border probes.
`liquid_sources` and `liquid_skipped` count neighboring source candidates with
and without a seed after excluding sealed sectors and unreachable directions.
Compare these counts alongside first-entry and exploration timings. Expect
different layouts on newly explored terrain; check whole structures, supports,
loot and liquid seams in both activation orders rather than matching old maps.

Add `-detail 1` for a separate diagnostic run. `cave_liquid` counts seed points,
neighbor probes (including repeats), candidate cells, cells lost to leaks,
surviving pools and filled cells. Cells are counted in search coordinates, not
deduplicated across wrapped aliases. A surviving pool can drain down to its
lowest opening. Source hits and misses include both dependency planning and
the fill itself; change the layout to invalidate cached source settings.

`detail` rows give phase, parent
stage, operation, calls, inclusive ms and self ms. Omitted operations have zero
calls. Sum self times and `detail_other` to recover the parent stage's **self**
time. `lookup` can include a cold definition header (`read`, `parse`).
`dungeon_json`, `tmx`, `tileset`, `brush` and `part_scan` separate asset reads,
map decoding, tileset construction, brush/rule parsing and placement compilation.
Parts are compiled on demand, so their cost may occur after `lookup`. `prefetch`
includes the join for independent headers; worker time is not owner self time.
`dungeon_load` counts parts declared and compiled during this phase (including
parts declared in earlier phases when compiled here), shared layout hits/builds,
layer cells and retained GID payload bytes (compare with four bytes per cell),
skipped foreground tile parses and parallel header groups. `work_ms` sums
overlapping header tasks. Do not add it to elapsed time. `foreground` includes
collision updates; `blend` measures terrain
registration, not later terrain sampling. `objects` and `actors` are batches,
not entity counts. `register` includes entity initialization, `lua` measures
Lua component initialization, and `sample` includes worker joins. `micro_trials`
counts sorted microdungeon candidates, trials entering the factory and successful
draws. `micro_outcome` groups whole trials by their final result, including cold
definition lookup. The reason describes the last rejection, not every offset.
Its elapsed ms overlap `detail` and include any nested generation. `micro_sites`
counts vertical offsets excluded by requirements shared by all anchors before
choosing a piece, offsets admitted after bounds and neighbor checks, those rejected
by the selected piece's sparse probes, survivors, and merged rectangles prepared
for exact validation. `micro_shifts` counts offsets entering the exact bitmap
filter, those rejected there, and offsets reaching full anchor validation.
A winner can leave later offsets untested.

Compare `micro_placement` records as a multiset per planet, seed, route and phase.
Each successful draw reports its dungeon, unshifted trial position, block biome
index, bounding box count, modified tile count, seam and owner-sector crossings,
and an order-independent digest of unwrapped modified coordinates. The digest
does not cover materials, objects or loot. Check `MicroDungeonPlacement.*` for
overlap, supports, player construction, opposite activation orders and looted
chests after reload. `decoration_candidates` counts ordinary items queued for
sector finalization, not successful entity spawns. Compare generated sector counts
and successful draws before comparing timings; older candidate totals also
included ordinary decorations.

`generation_waves` reports multi-sector base joins only. `stage,base` calls
still count sectors. Base time now includes speculative natural building and
decoration sampling; compare the whole route, not the base stage alone.
`-lanes 1`, `2`, `4` or `8` limits shared world computation including the owner
by reserving spare helper capacity, not by resizing asset or IO pools. Compare
identical seeds, routes, placement records and stage counts. The benchmark
disables periodic random reseeding so a slower run crossing a maintenance tick
keeps the same input. This does not change live worlds. `tasks` counts
logical strips, `peak_lanes` the maximum number of participating threads per
wave. `join_ms` includes dispatch and waiting. `busy_ms` sums overlapping
task wall times, `busiest_ms` sums the busiest thread per wave; their ratio
estimates effective load distribution, not CPU utilization. `micro_hits` and
`decoration_hits` count sectors reusing natural candidates; live occupancy,
queue requests, template edits and reloads can change reuse.

`base_work` covers single sectors as well as waves. `serial_batches` counts
batches sent directly to the owner, not pool admission failures. `warm_sectors`
estimates warm pages, not cache hits. `reused_buffers` counts
strips whose previous run capacity sufficed. `run_bytes` is the logical size
of the emitted runs, not memory bandwidth. `commit_ms` includes publishing the
natural candidate lists. Use `-detail 1` for attribution, not route timings.

`terrain_cache` counts full block requests with a layout, ready-cell hits,
shared page lookups, allocations and contended lookups (failed try-lock).
`wait_ms` sums time waiting after those failures. Resident and capacity bytes
cover the cell arrays in the LRU at phase end, not its index, worker scratch,
temporarily pinned evictions or process RSS. `terrain_samples` sums worker time
on misses for biome weighting and noise, terrain, caves and materials (including
liquids and ore). These times overlap across workers; do **not** add them to
stage wall time. Weighting calls and hits cover batch windows only: a hit reuses
both the row and every contributing column. Vertical and horizontal hits count
axis noise evaluations avoided. Keep `-detail` off for latency comparisons.

`terrain_density` reports eligible terrain contributions at spacings 8, 4, 2
and 1 (`exact`), continuous node evaluations, homogeneous air and rock decisions,
and exact rechecks near a blended surface or cave attenuation band. Counts are
not unique tiles: several regions can contribute to one block, and an evicted
sample can be recomputed. Exact-only selector graphs are outside these counters.

`cave_samples` reports foreground and background selector contributions, shared
work, worm and karst evaluations, sector hits and builds. `noise` counts actual
2D Perlin sample points for interpolation, displacement and karst; `batches`
counts four-point groups, not additional points. Compare `nodes`, `coarse`,
`refined` and `exact` to see how much cave sampling used the sparse grid versus
finer or full-resolution evaluation. These are work counts, not cave areas.

`-terraincheck 1` runs a separate quality comparison instead of starting the
server. It reloads the same layout with the legacy and current terrain versions
and scans eight evenly spaced bands, including the horizontal seam, up to 32
columns wide and 128 tiles on either side of nominal surface height. Compare
terrain occupancy, biome/transition and material changes, maximum change in the
highest terrain tile within each column, foreground cave flags and ore-bearing
layers. `cave_changes` and `ore_changes` compare both layers at each coordinate;
`sparse_contributions` and `nodes` distinguish adaptive work from a fully exact
layout. These are sampled bands before structures, not a whole-planet census.

`-cavecheck 1` instead compares sampling versions 1 (`old`, G1) and 2 (`new`,
G1X) from the same serialized planet. It cannot be combined with `-terraincheck 1`.
Both options accept only 0 (default) or 1. `cave_check` covers four evenly spaced
vertical bands up to 96 tiles wide, extending continuously from 768 tiles below
nominal surface to 128 above it, clipped to the world. The first band straddles
the horizontal wrap seam, so the last and first world columns are neighbors.
The outer edges of each band are cuts; different bands are never connected.

- `caves` counts foreground cave flags, including enclosed ocean space where
  flagged. `components` counts four-connected groups and `largest` gives the
  largest group's area in tiles. Both include groups cut by the sample boundary.
  `small` counts only groups of at most four tiles that touch no edge. `thin`
  counts interior cave tiles with exactly two opposite cave neighbors among
  the four cardinal neighbors, not the number of passages.
- `ores` counts foreground ore-bearing tiles. `exposed` counts each such tile
  once if any cardinal neighbor **in the band** is a foreground cave. Exposure
  outside the sample is unknown. `ore_changes` compares foreground ore IDs.
- `terrain_changes`, `foreground_changes` and `background_changes` count tiles
  with changed terrain occupancy, foreground cave flags and background cave
  flags respectively. `cave_samples,check` reports version 2 work without needing
  `-detail 1`. These are template samples before structures or liquid placement,
  not measurements of walkability, loot or whole-world connectivity.

`lua_detail` rows use the same columns as `detail`. Their self times plus
`lua_other` (lifecycle and dispatch overhead) partition `detail,...,lua` **self**
time. Do not add this breakdown to the stage totals again. `world_bindings`
is a separate stage detail: preparing the world's callback groups before the
component starts, not installing them in Lua.

- `context` covers environment creation, the module loader and lifetime setup.
  `scripts` covers entry scripts and their top-level `require` calls, including
  chunk execution. `cache` counts bytecode requests, not already-loaded modules
  in the same context. `cache_miss` includes asset reads, compilation and cache
  insertion. A `require` inside `init` stays in `init`.
- `inherited` installs groups supplied by the Lua root. `world` and `explicit`
  install the component's world and other pre-registered groups; `sb`, `root`
  and `threads` build and install missing built-ins. `setup` covers the remaining
  component setup, including storage, update and message support.
- `init` measures hook calls (including failures); `absent` measures dispatch
  with no hook. Component initialization requests can stop before either step.
  Calls count component requests, script lists, cache operations or individual
  callback groups as appropriate, not unique entities.

For large dungeons, compare `building` rows by name and position. Each records
part bounds count, distinct modified positions, matching dungeon IDs, real
foreground/background counts and a digest of wrapped positions, materials,
mods, mod hues, collisions and dungeon IDs immediately after placement.
`audit` is diagnostic overhead, not part of a normal run. `layout` selects
world sites. `part_scan` includes the join for independent geometry, connector
and paint plans. `building_layout` reports multi-part batches, parts in them,
parts processed off the calling thread and summed scan work (overlaps wall
time). `tuned_residents` counts deferred NPCs with local script settings.
`clear`, `wiring`, `drops` and `liquids` separate the corresponding writes.
`variant` chooses residents; `resident_save` queues them without starting scripts.
Use runs without `-detail` for comparisons of elapsed time.

`dungeon_actors` counts inhabitants deferred and activated during each phase,
not the number still pending. Each `population` call restores one resident after
terrain finalization. `dungeon_actor_peaks` reports independent per-resident
maxima for total self time, construction and Lua initialization. Do not sum them:
the latter two are parts of the first and can peak on different residents.

For exploration, compare actual `WorldServer::update` calls with the same camera
trace in fresh processes:

```sh
generation_activation_benchmark -bootconfig "$BOOT" -route walk -budget 0
generation_activation_benchmark -bootconfig "$BOOT" -route walk -budget 2000
generation_activation_benchmark -bootconfig "$BOOT" -route multi -terrain 0
generation_activation_benchmark -bootconfig "$BOOT" -route multi -terrain 6000
```

`walk` approaches three rooms with 24 seeded villagers. `teleport` jumps the
player and camera rather than joining at the target. Both verify live identities, duplicates
and readiness versus first visibility. `forest` traverses a small terrestrial
world at four tiles per tick. Each route sends player and camera state packets
and waits 60–900 ticks at the destination. Compare tick tails and consecutive unready views
as well as population self time. The timers include server simulation and packet
production, not a client renderer, network latency or wall-clock pacing.

`-terrain` controls queued terrain work in microseconds (`0` for fixed cadence);
`-budget` controls residents independently. `multi` uses five player replicas on
one forest planet. Four travel in opposite directions, reverse at tick 48,
and jump to four separate destinations at tick 72. A fifth changes underground
interest every eight ticks and disconnects at tick 76. Success requires all four
remaining 112×64 views to be active together within 900 ticks of the jump.
`viewer` reports absolute first-ready ticks after the jump and cumulative server
time until that view is ready (`catchup_ms`, not network latency). The tick masks
use bit `slot`; a ready center does not imply a ready window. Compare full-view
waits, peak tick time and total work, not only the center tile.

Use `-async 0` and `-async 1` with the same terrain budget and seed to compare
synchronous and asynchronous preparation. `-route stress` starts eight player
replicas, repeatedly jumps between cold regions and disconnects four players.
Check `complete`, `reload,verified_tiles,4` and the four surviving viewers.
`async_pending_peak` includes cancelled tasks awaiting retirement (limit 12).
`async_committed` counts applied base sectors, `async_repaired_cells` counts
non-pristine cells within them, and `async_yielded` counts deferred turns, not
blocked worker time. `async_reused` counts late candidate lists retained after
synchronous base demand. `async_shared` counts duplicate ring requests avoided
within a planning turn, not unique sectors. `async_splits` counts turns stopped
before a microdungeon stage or between rejected natural trials.

`async_pending_last` is measured before an untimed final drain. After the drain,
`async_classified` must equal `async_submitted`. Cancelled work is grouped by
first reason: `abandoned` (interest, unload or shutdown), `stale` (template or
content changed), `evicted` (window, expiry or pressure), `bypassed` (demand
already covered it), `denied` (no lane or unusable result). `async_cpu_ns` sums
worker thread CPU over `async_timed` sampled jobs. `async_lost_cpu_ns` is the
cancelled subset, an upper bound on waste because some pages may have been
reused. Neither value is elapsed time. Tick rows include owner stage self times,
terrain allowance and slot target. Summary ranges exclude zero (inactive) turns.

### Choosing a workload

| Question                               | Measure                                                                                                                                                                                                                                                                                                               | Do not infer                                                                                                                                                                                                                                                                                                           |
| -------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Media diagnostics?                     | `performance_benchmarks` → `Assets/Media/`: 64 valid hits, placeholder hits, or distinct long directives with one bad color. Compare CPU per batch, `records` and `error_bytes`.                                                                                                                                      | Preparsed locators, private 2×2 PNG, counting sink; reload is untimed. Not file I/O latency or frame time.                                                                                                                                                                                                             |
| Storage or simulation?                 | `Game/Components/`, `Game/Motion/` vs `Stress/World/LongEntityTick/10000/`                                                                                                                                                                                                                                            | Projection cost is not server tick or rendered frame time.                                                                                                                                                                                                                                                             |
| Parallel flight?                       | `Stress/World/FlightWave/10000/{1,4}`                                                                                                                                                                                                                                                                                 | Accelerated projectiles, same plan with one or four budget lanes. Compare final `positions` and accepted plan counts before timing; `EntityTickScalar` disables planning instead.                                                                                                                                      |
| Shared world budget?                   | `Stress/Network/WorldBatches` admits the client-facing world and background projectile worlds on the same budget. Check `slowest_world_updates` as well as foreground latency.                                                                                                                                        | Includes admission waits. Older runs without world admission are not comparable. For deterministic sustained load, `SimulationDifferential.SharedWorldTurnsRetainSeparateResultsUnderSustainedLoad` checks four worlds over 1024 turns each against serial results.                                                    |
| Dense scripted worlds?                 | `Stress/World/Villagers/64`, `City`, `Factory/{64,128}`                                                                                                                                                                                                                                                               | 32 startup ticks excluded, then 240 server updates. No player, TCP, or rendering. Use the dedicated scene settings below.                                                                                                                                                                                              |
| Static, changing or drop-heavy worlds? | `Stress/World/{Building,BuildingChurn,Drops}/{256,1024}`                                                                                                                                                                                                                                                              | Same warmup and tick count. Churn includes replacements before each timed update; the simulation trace starts after replacement. Check live populations and replacement counts.                                                                                                                                        |
| Native projectile execution?           | `Game/ProjectileTick/{Callback,Native}/{0,8}`                                                                                                                                                                                                                                                                         | 512 scriptless masters at initial speed 0 or 8, 64 ordered updates through expiry selection. Includes movement and spatial publication, not damage resolution, destruction or rendering.                                                                                                                               |
| Entity activity filtering?             | `Game/Activity/Exhaustive` vs `Indexed` at the same entity and queued death counts. Compare ordered digests, damage and event counts first.                                                                                                                                                                           | Synthetic mixed capabilities, including index construction; not a full world tick.                                                                                                                                                                                                                                     |
| Actor perception?                      | `Game/ActorPerception/{Exhaustive,Indexed}/{8,64}`                                                                                                                                                                                                                                                                    | Repeated spatial window over 128 monsters and projectiles; compare ordered actor IDs before timing. The smaller actor set fits the neighborhood cache. Excludes Lua selectors and pathfinding.                                                                                                                         |
| Cross-system scheduling?               | `Game/SystemWave/{Serial,Shared}/{2048,8192}`                                                                                                                                                                                                                                                                         | Wall time for a type-ordered entity refresh and four ordered scans after one membership change. Both modes rebuild the same actor and damage views; `Shared` keeps the smaller workload inline. Exhaustive checks and reinsertion are untimed. Synthetic registrations, not AI, physics or a full tick.                |
| Damage density?                        | `Game/DamageDensity/Exhaustive` vs `Filtered` at 0, 1, 10 and 50 percent active emitters among 1,000 registrations. Compare source calls, queries and accepted hits.                                                                                                                                                  | Same damage manager and shared cooldowns in both runs. Synthetic polygon sources, no scripts, networking or world update.                                                                                                                                                                                              |
| Swept and impact damage?               | `Game/DamageDensity/Paired` at 10 and 50 percent. Each emitter submits a line and a polygon with equal enclosing bounds.                                                                                                                                                                                              | Both queries must reach the receiver, but the shared cooldown admits only one hit per cell every other tick.                                                                                                                                                                                                           |
| Regional damage invalidation?          | `Game/DamageRegion/Churn/50` repeats the paired workload with an extra registration removed and restored on every query.                                                                                                                                                                                              | Includes registration cost. Check that unrelated spatial edits preserve query and hit counts.                                                                                                                                                                                                                          |
| Long damage cooldowns?                 | `Game/DamageCooldown/Idle/90` advances 500 attacker pairs and 100 shared groups for 512 ticks with sleeping emitters.                                                                                                                                                                                                 | Hits are checked before and at expiry after waking the emitters, outside the timed interval.                                                                                                                                                                                                                           |
| Sustained damage delivery?             | `Game/DamageBattle/Exhaustive` vs `Filtered` at 10% and 90% in 800 cells of ten entities. Sweeps and polygons share a cooldown.                                                                                                                                                                                       | Includes notification validation over 64 ticks; checks health, source callbacks and one event per victim every other tick. Synthetic server entities, no transport or Lua.                                                                                                                                             |
| Combat work?                           | Trace `Game/ActorTick/GuardBattle/64`. Compare `combat_candidates` after line culling, `combat_eligible` after team and permission checks, native `combat_bodies` per prepared polygon (`combat_batches`), and other `combat_queries`. Compare hits, cooldown rejections, admissions and applied requests separately. | `combat_lookups` and `combat_allocations` include callbacks during damage updates. `request_allocations` and `request_recomputes` cover status requests including direct hits outside those updates. `stat_recomputes` covers the whole tick. These are inclusive counts, not additive costs.                          |
| Actor updates?                         | Compare `Game/ActorTick/Mixed` across builds at 32, 64, 128 and 256 villagers and poptops, 60 WorldServer ticks. Compare `state` labels at equal counts.                                                                                                                                                              | Positions and health in spawn order; AI scripts and gravity disabled. All actors retain their registered movement bindings.                                                                                                                                                                                            |
| Actor motion and pursuit?              | Check `MovementController.*`, `PathController.*` and `PlatformerAStar.*`. Compare `Game/AStar/MixedWave` at the same node budget and round count. In a separate `GuardBattle` trace, compare `motion_us`, `query_us`, `solve_us`, `search_us` and `refresh_us` against their work counts.                             | Collision queries and solves are inside motion. A fight on flat ground can reuse routes without exploring nodes. It does not replace a pursuit through obstacles.                                                                                                                                                      |
| Actor status work?                     | Compare `Game/Status/{Regenerate,EditRate}` with 1 or 128 active balances. Check `StatTest.*`, `StatBoundaryTest.*`, `ActorRegistration.*` and `StatusControllerTest.*`. In `actor_tick`, divide `status_awake` by `status_rows` for activity and `status_batched` by `status_awake` for batch coverage.              | Timers and scripts can overlap on the same effect. `status_sleeping_effects` counts skipped schedules, not idle animators. `status_sources` counts area candidates before intersection, not granted effects. Environment, primary and effect allocation calls are subsets of `status_allocations`, not retained bytes. |
| Tile sight rays?                       | In `performance_benchmarks`, compare `GridRay/Sight/Direct` and `Sector` at 1, 8, 32 and 221 cells. Each ray hits only its final cell.                                                                                                                                                                                | Loaded horizontal rays, not polygon collision or whole AI ticks. Sector reuse ends with the query; no visibility result persists.                                                                                                                                                                                      |
| Interaction lookup?                    | Run `Game/Interaction/Near` without tracing. Each iteration queries eight positions across a stationary mixed wave. Compare time per eight lookups, `hits` and items/second at 32 and 256 actors.                                                                                                                     | No world updates or interaction execution. Check `InteractionEntities` and client highlighting for immediate `setInteractive` changes without moving or ticking.                                                                                                                                                       |
| Perception costs?                      | Trace `Game/ActorTick/Scripted` and `Combat` separately. Sum `actor_tick` columns `entity_queries`, `candidates`, `results`, `tile_rays`, `line_rays` and their timing columns over 120 ticks.                                                                                                                        | Candidates count visits reaching the Lua query after any actor type and excluded-ID pruning, not raw index entries. Results count IDs before table creation. Ray columns cover `lineTileCollision` and `lineCollision`, not every line-of-sight check. Timings are inclusive; do not add to Lua or AI time.            |
| Target selection?                      | Compare `geometry_us` (deferred matching, distance keys and compaction), `sort_us` (nearest sort only), and `table_us` (Lua ID table) within `entity_query_us`.                                                                                                                                                       | Actor snapshot capture during traversal and inline script selectors are outside `geometry_us`. These columns do not sum to total query time.                                                                                                                                                                           |
| Scripted actor latency?                | `Game/ActorTick/Scripted/32` keeps villager and poptop scripts enabled for 120 ticks.                                                                                                                                                                                                                                 | `p50_us` and `p99_us` measure wall time including startup. Gravity remains disabled; script decisions can vary.                                                                                                                                                                                                        |
| Actor spikes?                          | Run `Game/ActorTick/Scripted/32` separately with `ASTERBOUND_TRACE` set to a private output path. Filter stderr for `actor_tick,` CSV rows.                                                                                                                                                                           | Owner-thread inclusive durations may overlap, especially Lua and AI. Compare phases within a run, not traced against untraced timings.                                                                                                                                                                                 |
| Monster AI phases?                     | Check `monster_calls` across each five-tick window of the scripted wave. All 16 poptops should run once per period, distributed across the five ticks.                                                                                                                                                                | Only the fingerprinted base `/monsters/monster.lua` running alone with delta 5 opts in. Other sources, extra scripts and custom cadences retain their original schedule.                                                                                                                                               |
| Mixed combat phases?                   | `Game/ActorTick/Combat/64` spawns two waves three ticks apart, each with 16 villagers, eight poptops and eight gleaps. All 32 monsters must lose health on a direct hit at measured tick 12.                                                                                                                          | 120 timed ticks after both waves arrive. Extra health keeps contact attacks from shrinking the wave. Includes damage callbacks, not projectile delivery. Check five-tick `monster_calls` totals separately with tracing enabled.                                                                                       |
| Concentrated damage?                   | Run `Game/ActorTick/Combat/64` once in a fresh process for first use. Compare `CombatWarm/64` with the damage catalog loaded before timing. `burst_us` covers the 32 direct hits; `hit_tick_us` also includes the following world update.                                                                             | Traced `actor_tick` rows cover all requests in the tick. `damage_catalog_us` can be nested in `damage_status_us`; `damage_hook_us` includes NPC and monster hook dispatch even if no Lua handler is defined. Do not sum inclusive timings.                                                                             |
| Sustained actor combat?                | `Game/ActorTick/GuardBattle/{32,64,128,256}`: human guards against poptops and gleaps, two waves three ticks apart on a dry floor with gravity. After 60 warmup ticks, time 120 server ticks.                                                                                                                         | No forced damage. `guards_hit` and `monsters_hit` count actors with net health loss during measurement; both must be positive. Seeds and initial positions are fixed, not AI decisions.                                                                                                                                |
| Static object collision?               | `Game/TileFootprint/Rescan` vs `Tracked`, with 0 or 1 of 100 objects moving. Both check final collision at both positions.                                                                                                                                                                                            | Only footprint reconciliation, not object scripts, neighbor checks, or a whole tick.                                                                                                                                                                                                                                   |
| Client pose history?                   | `Game/PresentationIdle/Untracked` vs `Tracked` at 0, 1 and 100 percent moving tiles. Compare position reads and sampled travel for 1,000 entities.                                                                                                                                                                    | One history update and two fractional display samples in ID order. Excludes scripts, drawing and GPU work.                                                                                                                                                                                                             |
| Entity diagnostics overhead?           | `Game/EntityDiagnostic/` on the same projectile; compare median CPU time for `Receive` and `Dispatch`                                                                                                                                                                                                                 | `Snapshot` times a retained trigger chain, not an ordinary update.                                                                                                                                                                                                                                                     |
| Entity subscriptions?                  | `Network/Visibility/Fresh` vs `Regional` in `performance_benchmarks`: eight overlapping window pairs, 64 projectiles, one moving outside (`0`) or crossing (`1`). Compare visible counts and reused unions.                                                                                                           | Index refresh and membership only. Fresh drops prior subscriptions; neither mode measures network delivery.                                                                                                                                                                                                            |
| Network under contention?              | `Stress/Network/` with active background worlds; check delivery and slowest-world progress                                                                                                                                                                                                                            | A final drain outside timing is not sustained throughput.                                                                                                                                                                                                                                                              |
| Save latency?                          | `Stress/Save/Autosave/` with unchanged and sparse edits; reopen the committed file                                                                                                                                                                                                                                    | Request time is not disk completion or durability.                                                                                                                                                                                                                                                                     |
| Lua or native work?                    | Compare equivalent scalar and batch calls with matching ordered results                                                                                                                                                                                                                                               | Allocation growth is not retained heap size.                                                                                                                                                                                                                                                                           |

For scripted actor benchmarks, set `ASTERBOUND_TRACE` to a private trace path
and capture `actor_tick,` rows on stderr. `actor_masters` counts NPC and monster
master turns. At entry, each is classified as a due decision (`actor_decisions`),
non-due script work (`actor_services`), quiet replay (`actor_sleeps`) or knockout
countdown (`actor_knockouts`). A message can reschedule a service turn before
Lua runs. `actor_replicas` counts non-authoritative turns; `actor_animations`
counts animation advances, not frames rendered. Compare node visits,
board accesses, coroutine starts and resumes, target validations, navigation
requests and expansions, collision work, Lua allocations and GC with the slow
ticks. `validations` counts `entity.isValidTarget`, `entity.entityInSight`,
`entity.targetSight` and `world.entityCanDamage` calls, including out-of-range
checks that do not cast a ray. GC times cover explicit collections, not automatic
work inside Lua. `timers_us` through `finish_us` are successive world phases; AI, action,
coroutine, movement and query times are nested, not additional phases.
For a separate per-action breakdown set `ASTERBOUND_BEHAVIOR_HOTSPOTS` to a
fresh CSV path; exit normally to flush the inclusive times. Group by `tree`,
`action`, `script` and `func`. The last two are the raw string arguments of
`runFunction` at entry, not inferred function identities. Suspended actions
retain their original labels on resume. Blank fields do not exclude dispatch
through a metatable. Keep this diagnostic out of timing comparisons.

For a single isolated server world, `ASTERBOUND_WORLD_TIMINGS=1` prints
`world_tick,step,elapsed_us,entities` on stderr after each successful update.
Keep tracing and action profiling off for latency comparisons. Multiple worlds
may interleave and reuse the same steps; client UPS is not a server measurement.

For a sustained session, use a private copy of one save. Check the population
and health of both teams throughout the sample, not just at spawn. Record
world steps, resident and anonymous memory, thread counts and open descriptors
at a fixed interval. Compare equal windows after warmup and verify a clean
shutdown. A short benchmark or a flat resident set alone cannot rule out leaks.

Keep compatibility checks separate from timing. Use a loopback-only server,
verify the negotiated protocol for each client, and exchange messages in a
shared world. Retire the host while a guest is present and check that the guest
can still play. For Workshop coverage record exact package versions and
exercise the modified behavior, not just discovery in the asset log.

`Villagers` runs 64 human villagers with their AI scripts. For `City`, set
`ASTERBOUND_STRESS_SCENE=city` and add Arcana to a separate private boot
configuration. For `Factory`, use `ASTERBOUND_STRESS_SCENE=factory` with
Ascension Protocol 3.0.0. Select only the named case. Check the live entity
counts and verified city objects or production batches; a missing workload
is an error, not an empty-world measurement.

For cases marked `process_time/real_time`, divide `cpu_time` by `real_time`
to estimate busy logical cores across the process. Use `warm_ticks` and
`warm_p50_ms`, `warm_p95_ms`, `warm_p99_ms` for server tick latency.
`owner_allocations_per_tick` is available only in a separate `ASTERBOUND_TRACE`
run. It counts owner-thread allocation calls over all timed updates (including
the two startup ticks for projectile workloads), independently of ring retention.

Repeat simulation differentials with the [optional stdexec backend](building.md#optional-nvidiastdexec-execution-backend)
when changing scheduling. Validate ordering and cancellation before timing.
For a real session, use [runtime measurements](#runtime-performance-evidence).

### Simulation traces and offline replay

Each world tick emits owner-thread work counters with a `step` field, including
partial work on failure. Group by thread and tick boundary, not step alone.
`entity.visited` counts live update entries, `entity.updated` object callbacks,
and `entity.native_updates` native flights (`entity.native` remains a duration).
`entity.fallback` is the subset of server projectile callbacks outside native runs.
`tile.object_updates` and `tile.plant_updates` count native master tile ticks
inside `entity.updated`, not additional visits. Simple objects and seats still
advance Lua scheduling even if their initial script list was empty.
`drop.native_updates` counts unscripted master drops outside `entity.updated`.
`drop.full_stack_skips` counts successful combine rolls that needed no spatial
query because the stack was full and no scripted master drop could run `canTake`.
`spatial.checked` counts geometry checks after skipping unchanged tracked bounds
(identity-only updates do not count) and `spatial.changed` successful primary
index moves, excluding births and removals. `activity.woken` counts registered
zero-to-nonzero velocity transitions, not unique actors or script wakeups.
`view.rebuild` counts live membership view rebuilds, including worker results.
`component.lookups` counts registry `get` attempts including misses, not dense joins.
`replication.candidates` counts server visits per recipient or client master visits
across deferred creation and delta scans, not packets. Replica churn alone does
not trigger a creation scan. Nested ticks have their own counters.
Use separate trace and untraced runs; long traces may retain only a suffix.

`damage.candidates` and `events.candidates` count eligible registrations at
the start of each pass. The corresponding `.skipped` counters count exclusions
by capability. `damage.active` counts actual damage dispatches, including
self-notification-only entities. A callback can wake or disable later entries
in the same pass; earlier entries wait for the next pass. Projectiles in
intangible windup or winddown remain damage candidates but do not dispatch.
`events.deferred` counts queued deaths left for the final event drain.
A candidate can retire before its turn or be skipped after an error.

Set `ASTERBOUND_TRACE` to a fresh writable JSON path for one process. On normal
exit, open the trace in Perfetto. The `summary` object reports nearest-rank
P50/P95/P99 and maxima over the retained samples, not the full run. Check
`overwritten` and `dropped_threads` before interpreting a trace: only the last
8,192 events per thread and the first 256 threads are retained. Allocation
counts cover the tick thread, and scratch bytes include the inline buffer and
retained spill blocks. Leave tracing off for comparative benchmarks.

Build the `world_replay` target with benchmarks enabled. Use a private boot
configuration and trusted recordings only: replay runs world scripts. To record
a new isolated world and verify it in another process:

```sh
world_replay -bootconfig "$BOOT" -record "$TMP/run.replay" -steps 60
ASTERBOUND_TRACE="$TMP/run.json" world_replay -bootconfig "$BOOT" -replay "$TMP/run.replay"
```

Add `-world /path/to/offline-copy.world` when recording to start from a saved
world instead. The input is read into memory. Use the same build, assets and
configuration for both commands. This is an offline simulation check, not a
capture of an already running multiplayer session.

### Comparable measurements

Freeze the original production implementation and benchmark consumer before
rebuilding. Compare the same consumer with identical inputs, compiler, flags
(including ThinLTO), dependencies and filters. Adapt only API spellings and
module/namespace isolation; do not substitute reimplemented algorithms.

Match labels and complete-result fingerprints, pin CPUs and use repeated,
balanced original/current runs (for example, A/B/B/A). Retain raw JSON, every
regression and identical-binary A/A controls. Use four CPUs for concurrent
logging and one for single-caller cases; do not overlap timing with other work
or impose shared-CI timing thresholds. Image comparisons also check serialized
outputs and real Assets/metadata/Lua bindings in private storage.

Allocation/copy/hash counters explain work, not latency. Report allocation bytes
separately; microbenchmark results alone do not establish frame-rate gains.

Check complete results outside the timed region, not just checksums. Normalize
batches by the labeled work unit, not by internal loop iterations. State whether
setup, destruction, warmup and I/O completion are timed. Separate wall time from
CPU time. A corrected result is not an equivalent speedup over a wrong baseline.

## Runtime performance evidence

Use a continuous steady-state segment, excluding startup, loading, minimization
and resolution changes. Collect diagnostics in separate runs:

| Setting                                      | How to interpret it                                                                                                                                                                                               |
| -------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `ASTERBOUND_FRAME_STATS=1`                   | Redirect stderr to `capture.log`; run `python3 scripts/ci/frame-stats.py capture.log`. FPS uses present-return intervals; 1% low needs at least 100 intervals. Input latency ends at present return, not scanout. |
| `ASTERBOUND_VK_STATS=1`                      | Completed GPU slots are reported on reuse. Do not match GPU submissions to CPU frames by log line number.                                                                                                         |
| `ASTERBOUND_DUMP_RENDER_GRAPH=1`             | Graphviz DOT describes dependencies, including inactive variants, not actual draws.                                                                                                                               |
| `ASTERBOUND_TRACE=/absolute/path/trace.json` | Inspect per-thread work, waits and dropped samples. Nested intervals and parallel partitions overlap.                                                                                                             |

For automated input after a resolution change, move the window fully onto the
test display and verify its client geometry. A window capture can be clipped
at the desktop edge. Use window-relative coordinates, not the dimensions of
a cropped screenshot, and confirm the resulting pane or world transition.

Use the [simulation/rendering architecture](architecture.md#independent-simulation-and-rendering)
for runtime design. Measure main-thread and `ClientLogic` CPU time at fixed and
uncapped rates; compare instruction counts at the same simulation/render cadence.
Uncapped per-frame counts also vary with fixed ticks amortized into each frame.
Use identical-binary A/A controls: affinity does not remove clock/cache/system
noise, and overlapping work does not guarantee higher FPS.

Measure uncapped rendering with VSync, capped with VSync and the same cap without
VSync separately; record the actual presentation mode, not just the requested setting.
Keep synthetic waits out of performance runs. Delayed frame-setup handshakes and
slow swaps are separate checks; compare presentation alpha with the scheduler's
post-handshake sample.

Record uploaded bytes, buffer reuse, fence waits and API CPU time before choosing
a streaming scheme. Fewer allocations do not prove less driver work.
Validate packed upload bytes and native pixels for both legacy and detached
geometry, including atlas offsets, mixed primitives and multi-texture boundaries.

Keep GPU-query diagnostics separate from throughput runs. Timestamp pairs around
individual draw/upload calls measure those command spans, not utilization or the
whole frame; report skipped and unresolved queries rather than extrapolating.
They can materially perturb small draws. Record the selected Vulkan physical
device and driver; an environment variable alone does not establish which GPU ran.

Rendered-session evidence needs bounded readiness, not a fixed frame delay, and
real native scene layers rather than HUD imitations. Preserve same-tick display
sampling and lifecycle/reset checks without advancing simulation or repeating
integration. For cold entry, distinguish application-cache misses from kernel
page-cache coldness; correlate resource spans with the same native frame and
preceding updates without adding nested spans twice.

Private instrumentation, offscreen swaps and finer sampled coordinates do not
prove physical-display pacing. Startup smoke, same-build unit tests and Linux
measurements do not establish native GUI behavior elsewhere, cross-platform
interoperability or compatibility with historical/future protocol versions.
