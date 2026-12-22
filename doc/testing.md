# Tests and benchmarks

[Project overview](../README.md) · [Build guide](building.md) · [Development guide](development.md) · [Engine notes](engine-notes.md)

Run commands from the repository root. The [build guide](building.md) covers
configuration and dependencies; this page covers selection, isolation and evidence.

- [Native CTest suites](#native-ctest-suites)
- [Nix asset-backed tests](#nix-asset-backed-tests)
- [Regression coverage and test design](#regression-coverage-and-test-design)
- [Benchmarks](#benchmarks)
- [Runtime performance evidence](#runtime-performance-evidence)

## Native CTest suites

[Test sources](../source/test/) are grouped by subject, not by executable:
`core/`, `assets/`, `game/`, `scripting/`, `network/`, `frontend/` and `rendering/`.
Cross-system scenarios live in `integration/`; test mains, fixtures and shared
modules live in `support/`. Register each source explicitly in the
[test manifest](../source/test/CMakeLists.txt). A source move does not change
its GoogleTest `Suite.Case` filter or its need for assets or a display.

CTest labels select whole registrations. `ctest --test-dir build/linux-release -L '^Fast$'`
runs the asset-free toolchain, core, scheduler, simulation boundary and logic checks
without a display or loopback server. `Unit` selects the standalone scheduler
and simulation boundary suites. `Contract` covers core, game and frontend logic
and simulation boundaries. `Integration` selects the asset suites, loopback, platform,
I/O fault and renderer checks available in the build. These groups overlap;
use `-R` and `GTEST_FILTER` for individual cases in a mixed executable.

Substitute your configured build directory for `build/linux-release`.
The [native presets](../source/CMakePresets.json) select asset-free tests:

```sh
ctest --test-dir build/linux-release -L '^NoAssets$' --output-on-failure
```

`gtest_compatibility_test` checks the installed GoogleTest UTF-8 printers separately
from `core_tests`. Run it with `-L '^Toolchain$'` in a test-enabled build.

For logic only, without a boot configuration, owned assets or a display:

```sh
ctest --test-dir build/linux-release -L '^Logic$' --output-on-failure
```

- `game_logic_tests`: camera and animation, physics, item and damage values,
  Lua conversions, wire formats (including `ChatWire.*`) and simulation differentials.
- `fixed_scheduler_tests`: `FixedScheduler.*` and `MainThreadDispatcher.*`,
  including in headless builds.
- `frontend_logic_tests` (GUI builds): widget geometry, text, render settings
  and pending client commands. No SDL window is opened.

`-L '^Network$'` runs `tcp_loopback_tests` separately, including real loopback
I/O, concurrent close, buffered EOF and connection workers. These cases are
not repeated by `game_tests`. `UniverseConnections.All` uses an ephemeral
loopback port, so independent processes need no port lease. A `Suite.Case` keeps
its name when moved; a suite can span multiple executables.

Run the full `game_tests` and, with `STAR_BUILD_GUI`, `frontend_tests` using owned assets:

```sh
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets \
  ctest --test-dir build/linux-release -L '^Assets$' --output-on-failure
```

Use `-L '^Frontend$'` for both frontend suites, or `-R '^frontend_tests$'`
for just the asset-backed one. Keep label anchors: unanchored `Assets`
also matches `NoAssets`. Configuring
`-DSTAR_TEST_ASSETS=/absolute/path/to/Starbound/assets` overrides the environment.
Without either setting, asset-backed tests are explicitly **skipped**, not passed;
an invalid configured directory fails.

The [native asset runner](../source/test/run_asset_tests.cmake) uses one process
per executable, with private boot configuration, storage and logs under
`<build>/test/runtime/<executable>/<run-id>/`. It retains the runtime and
`results.json`, includes vanilla assets plus the three bundled sources
(`assets/asterbound`, `assets/asterbound-compat`, `assets/asterbound-legacy`), and
never reads normal boot configuration or saves. See
[test registrations](../source/test/CMakeLists.txt) for labels.

Linux Build CI partitions `NoAssets` into `Fast`, `Integration` excluding
`Assets` and `IsolatedDisplay`, and `IsolatedDisplay`. Only the last group
uses the private Vulkan display. The native matrix compiles the owned-asset
suites on Linux x86_64 but does not run them. On other distribution builds
`-DSTAR_BUILD_ASSET_TESTS=OFF` omits those suites from the default build and
CTest; local test builds include them by default.

Asset-free CTest presets allow **900 seconds per whole executable**, not per
GoogleTest case. Windows CI runs verbose CTest, writes
`build/windows-release/test-results.xml`, and uploads it with `Testing/Temporary/`
as `Windows-Test-Failure-Logs` on failure.

### Compatibility rules

Run `python3 scripts/ci/check-compat.py` without game assets. For the loader's
batch isolation, raw versus normalized guards, duplicate registrations and
later overrides, use an asset-enabled test build and an owned base pack:

```sh
python3 scripts/ci/smoke-compat.py build/linux-release/bin/game_tests /path/to/assets/packed.pak
```

This runs in temporary storage without Workshop subscriptions. A successful
process exit without the fixture's completion marker does not count as a pass.

### Entity snapshot export

`Game/Lua/ScalarPositions` and `Game/Lua/BatchPositions` compare the same
ordered position checksum from Lua over 8 or 128 live projectiles. World
setup and script compilation are outside the timer. Use `ASTERBOUND_TRACE`
in a separate run for `lua.call`, `lua.callback`, `lua.gc_step`, `lua.gc_full`,
`lua.allocations` and `lua.growth_bytes`. Growth is not live heap size.

`EntitySnapshot.*` exercises the production `world.entitySnapshot` binding:
missing entities, versioned persistent-entity round trips, a player replica
received through the real entity-create packet path, and projectile/plant-drop
full-state restoration without consuming replication updates.

Run it with owned assets through the isolated runner:

```sh
GTEST_FILTER='EntitySnapshot.*' ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets \
  ctest --test-dir build/linux-release -R '^game_tests$' --output-on-failure
```

Snapshots are saved with existing mod storage; there is no separate JSON-file
export API. Replica player snapshots may contain initialized defaults instead
of unsynchronized inventory, quests or script storage. Do not report them as
complete remote saves merely because serialization succeeded.

### Graphical client startup smoke

Windows, Linux and macOS CI exercise the actual graphical client's no-assets
`-version` path with redirected output, either output absent, and both absent.
Windows uses detached native process creation with explicit NULL handles.
To run the same bootstrap check:

```sh
python3 scripts/ci/smoke-client-startup.py dist/asterbound
```

On Windows use `python` and `dist/asterbound.exe`. This is not asset-loading,
rendered-session or cross-platform gameplay evidence.

### Native renderer regression suite

Linux GUI builds include `renderer_regression_tests`, which uses real SDL
windows and backend rendering without Root or game assets. Put Xvfb on `PATH`,
install a working Vulkan driver and the Khronos validation layer,
and launch the tests from the repository root:

```sh
python3 scripts/ci/linux/with-test-display.py ./dist/renderer_regression_tests

# Include both native frontend surface cases using the asset-backed runner:
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets \
  python3 scripts/ci/linux/with-test-display.py \
  ctest --test-dir build/linux-release -L '^Frontend$' --output-on-failure
```

The launcher allocates a fresh authenticated Xvfb, private HOME/XDG directories
and a temporary display lease; D-Bus and the invoking desktop are not used.
Do not export `ASTERBOUND_RENDER_TEST_DISPLAY` yourself. Without a requested
display the surface cases skip before SDL; a stale or mismatched lease fails.
In the Nix development shell the launcher selects Mesa, the software Vulkan
ICD and validation layers from the project's pinned nixpkgs for the test
process and its re-executed children. Xvfb keeps the host driver environment.
Outside Nix, pass any necessary driver overrides via `env` **after** the
launcher. Do not change the global loader or `LD_LIBRARY_PATH`.

The frontend suite re-executes each selected SDL scenario in a fresh process
because production signal registration is process-scoped. The parent checks
that the scenario actually ran and reports child assertion and application
errors without waiting for a modal dialog. Normal GoogleTest filtering still
selects the same individual cases. Linux Actions runs the asset-free preset
inside the same Xvfb launcher with Mesa software rendering.

Vulkan cases require the Khronos validation layer and enable synchronization
validation. Readback copies the engine's presentation-source image, not the
swapchain image; the latter is not allocated with transfer-source usage.

Set `ASTERBOUND_DUMP_RENDER_GRAPH=1` when launching the client to print
Graphviz DOT at graph compilation. The world and water graphs compile their
feature variants together, so a dump includes inactive variants as well as the
current one. This is a dependency view, not a count of draws in a frame.
`RenderGraphTest.*` exercises scheduling, invalid dependencies, dead outputs
and temporary resource lifetimes independently of the Vulkan driver.

Exercise atlas cell reuse and repeated ping-pong passes with native pixel
readback and synchronization validation. Use integer byte tolerances under
fast-math, and check validation output through teardown.

Set `ASTERBOUND_FRAME_STATS=1` to log one `cpu-frame` to stderr per successful
presentation. Redirect stderr to a file and run `python3 scripts/ci/frame-stats.py
capture.log` on a continuous steady-state segment. Exclude startup, loading,
minimization and resolution transitions. The report uses nearest-rank P50/P95/P99.
FPS uses consecutive present-return intervals; 1% low is the reciprocal of the
mean of the slowest 1% (rounded up, at least 100 intervals). Negative readings
are unavailable and omitted.

`simulation_us` totals owner update batches, including deadline bookkeeping.
`setup_us` includes the main-thread handshake, `prepare_us` the application
render callback, `seal_us` command sealing, `queue_us` the sealed frame wait,
and `consume_us` native command replay. These are elapsed times and can overlap
work on another thread. `input_us` starts at the oldest input enqueued for the
frame and ends at present return, not hardware input or display scanout. A frame
that fails to present contributes no input sample. GPU submissions have their
own numbering; do not join them to CPU tickets by line number. Capture a separate
run without GPU diagnostics when measuring throughput.

Set `ASTERBOUND_VK_STATS=1` to log completed slots as they are reused.
`slot_ms` measures the CPU completion wait and `acquire_ms` the WSI acquire call.
`gpu_front_ms` spans top-of-pipe through the first transfer timestamp, including
any acquire dependency; it is not an isolated measure of semaphore stalls.
`gpu_ms` spans the submission's timestamps. Negative values indicate missing
GPU samples. `blocks` and `allocated` are VMA backing and suballocated bytes
across heaps at collection time. `hits`/`misses` count descriptor lookups;
`spills` counts temporary upload buffers for that submission.

With the same flag, `VulkanRendererRegression.SpriteSubmissionOrderAndReuse`
also records CPU submission samples on a fixed sprite grid. Compare the same
fixture and driver across builds. Exclude first-use pipeline compilation;
report the GPU timestamps separately from CPU recording and presentation.

`VulkanRendererRegression.SparseBounceDispatchMatchesRasterAndPreservesCleanPatches`
uses the same flag to print `bounce_ms` for four emitters, first with a custom
vertex (raster), then with the built-in pair. A nonzero `bounce_dispatches`
confirms compute actually ran. Compare on one device; these timestamps cover
the bounce pass, not CPU propagation, presentation or overall frame rate.

For pipeline persistence run the same scene twice in one isolated profile.
The SDL preference directory holds `vulkan-pipelines.cache`. Check a cold
start, reload, and recovery after truncating the private copy. Loading the
file does not imply a pipeline hit: use the driver's application hit count.

For allocator changes, compare successful `vkAllocateMemory` calls and peak
live bytes on the same driver and scene. These measure backing allocations,
not resident VRAM or frame rate. The renderer suite also checks production
RGBA readback and forces device allocation failure before VMA has any blocks
to reuse; recovery must render a valid frame once allocations are allowed.

### Vulkan rendered-session checks

Use a private HOME/XDG/D-Bus and storage fixture; do not share writable saves
between instances. Vulkan needs an actual WSI surface. Enable the Khronos
validation layer and synchronization validation when available.

Swapchain replacement must pass the current non-retired handle in
`oldSwapchain`. That call retires the old chain even when creation fails, so
rollback cannot acquire from it again. Independent render targets and pipelines
are prepared before retirement; failed replacements release both swapchain
generations, and output-setting rollback creates a fresh chain for the previous
mode. Exercise resize, VSync and legacy/SDR changes, plus failures before
retirement, during creation and while creating replacement image views. Each
recoverable output failure must still allow presentation and later reselection.

The retirement regression probe on Linux X11/llvmpipe performed 32 real
swapchain creations and 29 image acquisitions, with three injected allocation
failures covering those boundaries. It rejected missing/retired `oldSwapchain`
handles and acquisitions from retired chains, recovered presentation after each
failure, and exited with no live swapchains or core/synchronization validation
errors. The real client also resized its window, applied SDR through Graphics,
and quit normally. This does not establish Windows or hardware-driver coverage.

Before removal of the second backend, the November 2026 Linux X11/Xvfb
`Application`/`ThreadedRenderer` probe compared baseline RGB images including
ImGui. It exercised ordered getter/transport-slot reuse,
texture deletion before native flush, retained-buffer updates after an earlier
draw, two ping-pong postprocess passes, rejected scriptable parameter types,
MSAA/HDR toggles, resize, VSync changes, reload and normal teardown. Hidden-window
checks observed no presentation acknowledgment until restoration and no busy
render loop. No Vulkan core or synchronization validation errors were observed.

The real Vulkan client also created a private character, entered its ship,
moved, opened inventory, reloaded assets and exited through Save & Quit.
A legacy-only shader override was rejected with the affected effect/stage and
variant migration instructions. The scheduler suite and 58 frontend cases
passed; frontend execution used a newer compatible glibc loader because a host
audio dependency required a newer symbol version than the pinned build runtime.

These checks are software-renderer evidence, not hardware performance, physical
VSync/VRR, monitor HDR, Windows/macOS or all-Mod compatibility evidence. Keep
actual driver strings and screenshots with comparisons; average FPS or successful
device creation alone is not rendered-session proof.

The HDR follow-up probe first confirmed that `(2, 4, 8)` survives a float scene
buffer but clips to white at legacy presentation; dividing before presentation
recovered the channels. The linear-SDR path then matched independent CPU
tone-map/alpha references within one byte across 26 sampled results, including
EV -2/0/+2. White and byte-gray UI stayed at 255/128. A linearly filtered
black/white byte texture produced midpoint 188, not gamma-filtered 128.
The same Vulkan probe exercised float-buffer overrides, MSAA, resize, VSync,
framebuffer reload, mode reselection and unsupported HDR10 rollback, then exited
normally without core/synchronization validation errors. The three
`RenderOutputSettings` boundary/nonfinite/JSON-narrowing cases passed.
The real 800×600 client also exercised the expanded graphics menu: applying SDR,
displaying an unsupported-HDR10 error without exiting, discarding staged changes
with Back, and restoring the saved SDR/EV settings on restart. The final header,
body and footer were inspected in the running client. The full
client's unsupported-output startup logged the intended error but its unattended
fatal-error path timed out; this is not clean-exit evidence.

This machine's internal eDP panel has a 128-byte EDID with no extension blocks
or CTA HDR metadata; the isolated software surface advertises no HDR10 format.
HDR10 rejection is verified, but successful HDR swapchain presentation, physical
peak/paper-white calibration and HDR UI appearance still require an HDR-capable
display/compositor. Do not infer those results from SDR screenshots.


## Nix asset-backed tests

These apps run `game_tests` only. The Nix build checks `NoAssets` separately:

```sh
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets nix run .#game-tests
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets nix run .#asserts-tests
ASTERBOUND_ASSETS=/absolute/path/to/Starbound/assets ASTERBOUND_TEST_JOBS=4 nix run .#sanitized-tests
```

Choose the [runner](../nix/run-game-tests.py) isolation level independently
of the filter. `--mode` overrides `ASTERBOUND_TEST_MODE`.

| Mode | One process and private runtime per | Use |
|---|---|---|
| `fast` | executable, streamed output | Local iteration; no discovery pass |
| `grouped` | selected GoogleTest suite | Regular and assertion builds (default) |
| `isolated` | selected case | Diagnosing order dependencies; sanitizer default |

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

| Setting | Meaning |
|---|---|
| `ASTERBOUND_TEST_JOBS` | Concurrent groups or cases; default `1`. Increase only with sufficient memory. |
| `ASTERBOUND_TEST_OUT` | Report root; default `./game-tests-report`. |
| `ASTERBOUND_TEST_TIMEOUT` | Timeout per process, not per case within a group; default 300 seconds, or 900 for assertion/sanitized apps. Use `0` for no timeout. |

Modes repeat asset initialization differently; their durations are not
comparable engine-speed measurements. Sanitized builds enable mimalloc
`MI_TRACK_ASAN` and `MI_DEBUG`: small overruns may be detected on free, not at the
write. LSan checks intercepted system allocations, **not individual mimalloc
allocations**, so a pass does not prove engine/Lua allocations leak-free.

## Regression coverage and test design

These are coverage boundaries to preserve, not claims that a build was tested.
Prefer bounded representative cases and independent complete-result oracles over
repeated matrices. Check error types and state/recovery; compare exact diagnostics
only when wording or first-error selection is the contract.

`MemoryTest.*` exercises move-only `MemoryAllocation` storage through its byte
span: failed growth preserves the size and contents, and shrinking on a fresh
thread uses that thread's allocator heap. The Lua allocator callback and global
replacement new/delete operators retain their required pointer-based ABIs.

Test executables link the toolchain's static `GTest::gtest`, not `gtest_main`.
Test mains, Root providers, syscall wrappers and SDK configuration stay executable-specific.
Reuse fixtures/assertion sequences without collapsing distinct failures,
single-pass inputs, recovery paths or lifecycle transitions.

### Native output and fatal errors

`ExceptionTest.*` covers typed error propagation, temporary summary ownership,
related-error aliasing and concurrent first rendering. `what()` is the short
original diagnostic, not the replaceable structured summary. Full rendering
resolves the captured origin, not the current caller's stack.

Compare `error_benchmarks --benchmark_filter='^Error/'` using matching binaries.
Separate capture without rendering, capture plus first full rendering, copying
an already rendered string, and assembling a report from cached details. The
first full render is per error; process-wide symbol caches may already be warm.
Compare the checked fixture labels, not raw addresses across processes.

Preserve noninteractive fatal termination, oversized growth/write-offset and
impossible-allocation checks. `NativeRuntimeStdioDeathTest.*` isolates stream
changes in children: absent outputs, preserved file/pipe bytes and file logging,
required-output/configured-device failures, Windows CRT/Win32 handle mismatch
under the default invalid-parameter policy, and closed POSIX stdin/outputs.

Absent-output recovery must set the existing `FILE` error with raw
`fwrite`/`fflush` before repair. Constructing a project exception first can cache
object files and reuse closed descriptors, invalidating the precondition.
See [native output rules](development.md#logging-and-native-process-output).

### Core correctness and concurrency

- Use short real-clock smoke tests and explicit synchronization, not long sleeps.
  Retain cold-cache contention, Lua's three entry points and post-error recovery,
  and bounded randomized insert/erase/reinsert/lifetime checks.
- Keep cancellation, fresh-worker restart/reconfiguration, duplicate start,
  writer priority and real blocking-socket close coverage. Readiness wakeups and
  buffered delivery after close are distinct. `fixed_scheduler_tests` covers
  pacing from 30 to 360 Hz, fractional and unlimited caps, catch-up at rounded
  deadlines, clock discontinuities, invalid rates and slow presents without
  assets. Run `ApplicationPacing.*` on an isolated display to check input
  order across a presentation and tick accounting under a low render cap.
- Exercise failed assets through cache clearing, unrelated queue draining and
  repaired hot reload. Collection repairs must preserve unknown providers,
  versions and bytes, reject partial matches, and cover CRLF, patch order and
  failure recovery through the real loader.
- Interpolation preserves scalar/vector arithmetic, integer result conversion,
  full-size sampling windows and inverse lower/upper duplicate selection.
  Nonperiodic cubic axes of length two or three use linear fallback; periodic
  axes retain cubic wrapping, including safe two-point neighbors. Empty lists
  and raw tensors return default values; checked `MultiTable` sampling rejects
  empty axes and recovers after reconfiguration. Tensor weight callables are
  const-invocable, deterministic and side-effect-free, evaluated once per axis.
  Retain non-affine rank-two/three/four and short-axis coverage, nested arithmetic
  association, complete image bytes and the legacy shifted bicubic image window.
  Keep low-rank bound collection separate from weight evaluation and retain
  the local fast-math inlining/reassociation boundaries.

### Python-style slicing

Run `ListSlice.*` in `core_tests` for owned results, extreme signed bounds,
full-width virtual input sizes, and ordered failure during bounded appends.
Check reverse slices with an omitted stop (`std::nullopt`) separately from an
explicit `-1`; a zero stride returns an empty result. For `String::slice`,
check codepoint selection rather than byte offsets, including embedded NUL and
malformed UTF-8 in an unselected suffix. `StringList::slice` owns its elements
and has no encoding failure to report.

For matched CPU timings, use `list_benchmarks --benchmark_filter=SliceCopy`
and `string_benchmarks --benchmark_filter=SliceMiddle`. The former measures
owned lists at unit and stride-three steps; the latter selects five middle
codepoints from ASCII, mixed UTF-8 and embedded-NUL inputs.

For a chat-bubble regression, send successive messages from the same entity.
The new bubble is inserted first, followed by the youngest previous bubbles.
With `maxMessagePerEntity` set to one, none are reinserted. For zero or negative
values, insertion preserves the old end-relative stop: omit the oldest
`1 - maxMessagePerEntity` previous bubbles, or all if there are fewer. The
subsequent per-tick visibility filter still applies.

### String boundaries and asset patterns

Character-array construction, comparison and hashing stop at the first NUL
within the array; an unterminated array contributes all its bytes. Use a
sized string view when embedded NUL is data. Test supplementary characters
in both directions at the native wide-string boundary.

Preserve lazy delimiter failures when checking trim and extraction, and
leave the receiver unchanged on error. Digest-ignore patterns are observed
in order; a later invalid pattern must not fail a path already ignored.
Use `string_benchmarks` to compare `Extract`, `ReverseExtract`, `Trim`,
`ReplaceInsensitiveHit`, `ReplaceInsensitiveMiss`, `PadLeft` and `PadRight`.
Keep the small-input and long-input results separate.

`StringView` borrows bytes even when its descriptor is copied. Search returns
codepoint positions, whereas split callbacks receive byte offsets. A successful
early match does not validate an unread suffix. Last-match searches must still
observe later decoding errors. Exercise mixed text and malformed tails as well
as ASCII when comparing search implementations.
Run `string_benchmarks --benchmark_filter='^StringView/'` for isolated
view operations; use text rendering and textbox navigation separately when
checking whether the same changes affect user-visible behavior.

### Bézier beam geometry

Arc length is a sampled polyline length, not the endpoint distance. A closed
curve with distinct interior controls is a useful regression: its chord is
zero but its length is positive. Check a nonzero subinterval on a straight
line independently, and check the range transition on the real paint tool.
Display segments use uniform curve parameters; detached particles use length
fractions. Extra display calls must not advance simulation randomness.
Run `Spline.*` for independent curve and inverse checks. The spline fixture
in `math_common_benchmarks` compares point sampling, changing-frame length
and batches of inverse queries. Report the length error alongside timings:
the former endpoint-distance implementation did not compute equivalent work.

### Spatial entity queries

Compare spatial-index membership against an exhaustive closed-box intersection
test, including points, lines, touching edges, negative coordinates and both
pieces of an entity split at a world seam. A move within the same sector must
update the exact bounds even if no bucket membership changes. Snapshot queries
can invoke callbacks that insert or move entries: the original matches are
visited at most once; removal during the callback is unsupported.
Large representable boxes remain queryable even when materializing every
covered sector would be impractical. Include moves between ordinary and
oversized bounds and a sector-size rebuild in the same oracle comparison.
Borrow entry references only from a live lvalue owner; deleting an entry
invalidates its references. Owning value lists do not borrow index storage.

Use `hash_benchmarks --benchmark_filter='^SpatialHash/'` for isolated queries
and updates. Compare query counts as well as time: a baseline that misses an
exact edge does less work and is not a throughput reference for correct hits.
Run `SpatialHash2DTest.*` in the production floating-point build as well:
rejection of infinities and NaNs must leave both the exact bounds and the
secondary index unchanged. For the game path, also run
`PhysicsObject.LocalBoundsAndWorldForcesAtLargeCoordinates` with real assets.

Run `stress_benchmarks --benchmark_filter='^Stress/Spatial/'` with a private
asset profile. Compare Hash and Hybrid at the same argument (0, 1 or 8 batches
of 64 queries per tick). Each iteration replays eight recorded projectile
steps forward and backward, including index maintenance. One probe in eight
is broad. The untimed pass checks exact membership and callback order against
brute force. This measures index cost, not simulation or rendering time.

### Tile damage and brush order

`TileAreaBrush.*` checks world-origin distance order, including large coordinates
and lexicographic ties. Material placement can consume only a prefix of this
list; compare ordered positions, not sets. `MaterialTypesTest.BrushCacheReusesQuantizedOriginAndTracksRadius`
exercises the material item across sub-tile movement and radius changes.

Run `TileDamageTest.*:TileDamageWire.*` for sparse factor merging, explicit
immunity, zero health, and legacy stream compatibility. Binary keys are bytes:
unnamed keys survive round trips, repeated keys keep the first value, and the
writer emits ascending keys regardless of input order.

### Process signal handling

`SignalHandler::create()` allows one successful registration per process.
Destruction restores the previous dispositions but does not start a new
registration generation: a late native callback must never interrupt a new
owner. `interrupted()` is sticky and is false on a moved-from handle.

Darwin's `<signal.h>` defines `sigemptyset`, `sigaddset` and `sigismember`
as expression macros. Call them without a leading `::` in portable code and tests.

Exercise signal disposition changes in a child process, not the test runner.
Distinguish graceful interrupt handling (sticky observation, normal shutdown)
from fatal diagnostics (bounded child lifetime and platform-specific exit
status). A successful Windows build alone does not test console dispatch,
dump writing or unattended exit. Measure shutdown latency at the application
polling boundary rather than timing a single atomic load.

### Command words

`split_shell_words` produces owning arguments, not POSIX shell syntax. Quoted
and unquoted segments concatenate; `""` is one empty argument, while a run
of separators contributes none. An unmatched quote extends to end of input.
Backslashes introduce escapes even inside single quotes. `ShellParser.*`
exercises client/server argument boundaries independently of command dispatch.

### SHA-256 compatibility

`ShaTest.*` checks independent digest vectors, chunk boundaries and hasher reuse.
Repeated `compute()` returns the same digest; the next `push()`, even empty,
starts a new message. The libsodium backend preserves the previous engine's
32-byte digests, including `BTreeSha256Database` keys. Builds predating the
64-bit length fix truncated the length for inputs of 512 MiB or more; keys
written by those historical builds may need rebuilding from the originals.
The handshake hashes the unchanged
sequence of UTF-8 password bytes, UTF-8 account bytes and binary salt.

### Multidimensional storage

`MultiArray` owns composed storage with last-index-contiguous layout. `extents()`
and `extent(dim)` describe shape; `size()` counts elements. `resize` preserves the
coordinate intersection and initializes new cells; `set_size` retains the linear
prefix instead. Use the latter before full overwrites, not as uninitialized storage.
Checked shape/growth operations reject invalid dimensions and overflowing products
before mutation. Trusted constructors use the existing fatal policy for bad shapes.

Retain zero-axis, clipped-copy and recovery coverage. `clear` and empty resizes
retain capacity; other reshapes need not. Region copies reject overlapping
self-copies before writing; identical regions are no-ops and disjoint ones work.
`view`, `elements` and checked `at` borrow only from lvalues and require real
references; proxy storage uses indexing, `set`/`get` and traversal. Reacquire borrows
after structural changes. Visitors and table evaluators are borrowed, including
noncopyable mutable callables; moved-from owners retain valid empty shapes.

Run `TileSectorArrayTest.*` for wrapped world coordinates and default tiles.
Sector regions are half-open; zero width or height visits nothing, including
when the origin is inside a sector rather than at its boundary. A missing
column has no span but retains its clipped length. Parallel callbacks can
finish out of order: a `false` stops that strip, and all submitted work must
finish before the callback or array can be released. Distinct logical cells
of a packed-bit output are not necessarily independently writable.

For non-sector-aligned worlds, horizontal *sector* steps wrap by sector count,
not tile width. A wrapped monitoring window may touch the same sector ID twice
through disjoint tile windows. Keep both windows for cell traversal, but only
one ID for membership. `WorldClientTest.MonitoringRetainsWrappedTilesAndEvictsDistantSectors`
checks the client through packets and ticks; `WorldSnapshot.ClientSnapshotsRetainPresenceAcrossCameraTransitions`
checks server membership and shared packets as the camera moves.

`WorldServerTilePackets.SharesClippedSnapshotAndPreservesDeltaAndMissingBytes`
checks the shared sector encoder against single-tile deltas and the default for
missing blocks. `WorldClientTest.TileArrayPatchesPreserveOtherCellsAndFullResendResetsDamage`
distinguishes partial packets (update only the supplied cells) from full
visible-sector snapshots (reset local damage even on resend).

`ClientLightingWideSnapshot.*` and `ClientLightingColumns.*` cover lighting's
different rule: every loaded image of a sector in the requested coordinate
space contributes, even across several wraps. Preserve the gaps for missing
sectors and the original (unwrapped) coordinates on both serial and worker paths.

`MultiTable` validates nondecreasing axes once when configuring or adopting data.
Duplicates and empty axes remain supported; failed configuration preserves the
old table. `assign` move-adopts matching axes and data without a second grid.
The owning array is read-only; bounded value views remain writable. Preserve
inverse-lower duplicate selection, including flat-domain boundaries.
Generic array serialization writes dimensions then last-index-contiguous values;
tile-update packets keep their distinct y-outer/x-inner traversal.

### Colors and byte codecs

`Color` uses finite straight RGBA floats and defaults to transparent black.
RGB getters round; alpha truncates, preserving the canonical float encoding of
each byte. Simulation and wire codecs keep their own quantization rules.
Gamma conversion changes RGB only; mixing does not implicitly convert color
spaces or premultiply alpha. `rgba_channels()` borrows only from lvalues;
`to_rgba_f()` returns an owned value.

HSV hue uses turns: factories and `set_hue` clamp, while shifts wrap.
Image hue directives take degrees. Placement warnings retain their clamped
red hue. Color and pixel kernels use the image-specific FP policy rather
than the simulation's fast-math defaults. Compare colors against independent
channel values at quantization boundaries; do not use differences caused
by approximate reciprocals or implicit FMA as reference values.

Angle boundary tests use a precise, non-inlined helper and derive pi from
`__builtin_acosl(-1.0L)`, rounded to the tested type. Caller pragmas do not
retroactively change the FP mode of `std::acos` compiled into `import std`;
the imported float wrapper can still reach an approximate macOS `acosf`.
Keep the independent `remainder` oracle and exact interval checks unchanged.

Hex parsing accepts only 3/4/6/8 ASCII digits; malformed digits fail rather than
silently becoming zero. Named lookup preserves the custom palette, ASCII case
folding, full UTF-8 validation and embedded-NUL extent. JSON/Lua retain byte
RGB[A] arrays and their existing coercions; binary colors remain four sequential
RGBA float scalars in the selected byte order, not packed ARGB32 words.
Retain independent byte oracles, failed-decode destination state and recovery.

### Hex and Base64

`hex_encode` / `base64_encode` and their decoders borrow bounded spans;
owning decoders accept a counted `std::string_view` and return `ByteArray`.
Span results count bytes written, not input consumed, and append no terminator.
Hex writes complete pairs, maps invalid nibbles to zero and ignores an odd tail.
Base64 accepts unpadded tails, may write a partial encoded group, and stops at
the first `=` or nonalphabet byte, including whitespace and NUL. Classification
is ASCII-only, independent of locale; URL-safe characters are not accepted.

Encoders require disjoint buffers; decoders additionally support the same starting
address, not arbitrary overlap. Retain independent full-byte and untouched-tail
oracles across capacities. Owning encoding checks exact lengths before allocating;
unrepresentable sizes follow the existing fatal allocation policy. UUID text
decodes directly into fixed storage after checking decoded length, preserving
32/33-character acceptance and permissive nibbles rather than truncating oversized
input. Reuse the existing ByteArray valid/permissive decode benchmarks.

### B-tree storage and transactions

`BTree` and `BTreeDatabase` use snake_case APIs and `erase`; record visitors
receive borrowed const key/value references for the synchronous call. Retained
records and `find` results own their bytes. Generic record, node and recovery
callbacks are constrained by their checked result and invoked as lvalues.
Callbacks run under the shared database lock: do not mutate, close or change
cache capacity on the same database from a callback.

`BTreeTest.*` covers owned/borrowed storage, less-than-only keys, mutable
noncopyable visitors, ordered ranges, local node pruning and root-leaf counts.
Node visitor `false` prunes locally, not globally. A root leaf counts as one,
including an empty tree. Relocating linked leaves must preserve incoming links.
`BTreeDatabaseTest.*` covers bounded index caching, concurrent configuration,
VLQ-size transitions, empty values, record ownership, free-index padding and
range erasure with per-key commit failures. Keep the commit fault matrix,
explicit rollback/retry and reopen checks: failed sync does not prove rollback.
Preserve the disk layout and all three durability barriers.
On Linux, `BTreeRepackerTest.*` runs the actual repacker against private files.
Keep recoverable source corruption separate from fatal destination failures:
the latter must not replace an existing output, including when paths alias.

Reuse `File/BTree/StageRollback` and `File/BTree/Commit` for matched timings;
`CommitPhaseDiagnostic` is instrumented evidence, not throughput. Report cache
pressure separately: the corrected capacity bound can increase misses compared
with the former unbounded insertion path.

### Polygon geometry

`PolyTest.*` covers strict SAT penetration (touching is not penetration),
singleton hulls, adjacent vertex compaction, axis-aligned bounds and signed
area. For movement changes run the existing `performance_benchmarks` with
`--benchmark_filter='^Collision/'`: compare the full result and permutation
labels between builds before comparing timings. One iteration is 64 moves;
these workloads do not measure clipping or hull construction.

`CollisionGenerator.*` checks all 256 platform neighborhoods, ordered marching
squares shapes and the two-tile halo. `TileSectorArrayTest.WrappedCollisionCacheRebuild`
and `CollisionRefillFailureRetriesWholeWindow` exercise wrapped writeback and
retry; a full-width query must not append the same physical cell twice. The three
cache slots are a bound **per generation coordinate**, not per query.

For the real consumers, run `MovementController.TerrainContactPreservesPositionAndVelocity`,
`MovementController.MovingPlatformAcrossSeam`,
`WorldClientTest.LiquidPacketPreservesPredictedTerrain` and
`TileSectorArrayTest.ObjectCollisionInvalidation` with private asset storage.
`Collision/*` starts with prepared candidates. To compare whole path searches
that consume the terrain cache, use the existing `game_benchmarks` workloads
`Game/AStar/flat_walk8` and `Game/AStar/flat_walk32_budget4` and check their
input/output labels. Neither suite measures isolated cache rebuild throughput.

`game_logic_tests --gtest_filter='WorldGeometryTest.*'` covers wrapped circle
containment, directed polygon hits and integer limits. An interval ending exactly on the seam has one
piece. Signed coordinate queries saturate only when their result does not
fit `int`; unsigned tile indices retain the full wrapped coordinate. Checked
integer splits reject unrepresentable endpoints rather than saturating them.
`GridRay/LoadedTileQuery` and `GridRay/MultiGlance` exercise consumers, not
isolated polygon splitting.

For rectangle changes run `RectTest.*` and the real-asset
`WeatherTest.CompleteStateRestoresAfterLocalClear`. Rectangle subtraction emits
left, right, bottom and top strips, omitting empty strips. Keep them inside the
original viewport: the weather client uses their areas and iteration order to
sample particle positions. A boolean line hit alone does not establish edge
intersection parity; also compare the first hit and its contact flags.
Integer centers retain truncation toward zero. `with_center` places the same
integer half-size on either side, so an odd requested size rounds down.
`set_aspect` and `make_cube` report failure without partially updating integer
bounds. Use `intersects` when a yes/no answer is sufficient: a directed
integer `intersection` requires a signed type wide enough for the displacement.

### Tile edits, prediction and refunds

For client-only tests that supply their own packets, use `TestClientWorld`:
it starts a real player and rendering client from a `WorldStartPacket` in
private storage. Use `TestUniverse` for login, generated worlds, warps and
server replies. Do not reuse a live player, client or mutable Root across cases.
For expiry checks, advance the input timestamp across the deadline rather than
sleeping. Keep real deadlines on network waits and thread shutdown.

Check both the returned **ordered** list of unplaced edits and the resulting
world. `WorldServerTileEdits.*` covers authoritative application and failure
replies; `WorldServerTileSwap.*` distinguishes replacement from damage alone.
`CharacterSession.RejectedTileEditsRefundSecondaryWhoPaid` drives a real
rejection after prediction and checks the exact descriptor and paying player.
`TileEditWire.*` keeps the version 4–6 replacement payload distinct from v7.

For performance comparisons, use identical loaded tiles and reset their state
outside the timed region. Measure single-position preflight separately from
whole-batch application; include all-success, all-refused, and reverse-order
support chains. A trailing permanent refusal must not prevent an earlier tile
from using support installed mid-pass. A change in the number actually placed
is a correctness result, not an equal-work speedup.

### Equipped tools

`ToolUserTest.DamageAndShieldGeometryFollowEquippedHands` uses two scripted
active items to check damage-source order and world-space shield hits across
unequip and suppression. Beam radius requires a bound owner, including after
`uninit()`. `ToolUserTest.HandEffectsKeepOrderAndDuplicates` checks that effects
from both instruments survive aggregation without deduplication.

For before/after comparisons, reuse the equipment fixtures in `game_tests`.
Measure nonempty hand lists, hit/miss queries and equipped ticks separately;
keep item creation and script initialization outside the timed calls. Distinguish
client spatial-debug logging from gameplay shield queries: disabling debug
geometry must not disable shield hits. `ItemTest.BeamTransitionsBelongToTicksNotDisplaySampling`
checks that extra display calls do not advance the beam simulation.

### Periodic scheduling

`PeriodicTest.*` checks tick cadence and phase preservation when the interval changes.
`PeriodicFunctionTest.*` checks that a large delta advances light flicker by only
one half-cycle and that invalid parameters fail before consuming random draws.
The two flicker intensities are phase endpoints, not sorted bounds: `ItemTest.ConstructItems` exercises the stock `gnomegun` whose blue light runs from 0.6 to 0.1.
Stock lamps can specify period variance equal to or greater than the period.
A nonpositive sampled duration reaches its target immediately, without division
by zero or a replacement draw.
Use `AssetsTest.ObjectCursorPreviewColdAndWarmCachesPreserveGameplayRandom` for
the installed-asset path and its gameplay/presentation random stream separation.

### Treasure generation

Compare ordered, complete item descriptors for a fixed pool, level and seed,
not just counts or the distribution of drops. Fill and child-pool results
deduplicate *built* items; direct weighted rolls deduplicate the *configured*
descriptor before calling a builder. A child may appear in two sibling
branches; only revisiting a pool on the active path is a cycle. Generation
must succeed before a bag is modified, and overflow preserves generation order.

For performance comparisons, use the same loaded item catalog and asset-backed
`game_tests` consumer. Measure repeated weighted rolls, shallow/deep nested
pools, and chest selection separately. Keep asset loading and world setup
outside timed calls. Use the same seeds, original chest ordering and placement
conditions: a failed placement and a successfully constructed container are
not equal work.

### Random stream compatibility

`RandomSource` and synchronized `RandomService` use snake_case C++ APIs; Lua's
existing random callback and source method names remain unchanged. Fixed-seed
MWC outputs, ordinary valid draw order, static hash encoding and closed unit
intervals remain compatibility contracts. Reseeding uses `seed`, entropy mixing
uses `mix_seed`, and raw draws use `next_u32`/`next_u64`.

Checked signed integer ranges, two-bound unsigned ranges, ranged reals, normals,
stochastic rounding and static selection/shuffle propagate errors to consumers.
Invalid parameters fail before drawing. Full-width integer ranges and rejected
quotient tails are corrected boundaries; normal sampling rejects zero radius
without caching a spare variate. Source shuffling uses a full-width URBG; service
shuffling retains its single seed draw, including empty inputs. Reference sampling
borrows only from lvalues or borrowed ranges, never owning temporaries.
Keep exact output/next-state regressions and error recovery; do not repin world
snapshots merely to hide changed output.
Point-coordinate regressions check the two components separately: each cell
draws `x`, then `y`, then invokes the data callback. A next-state check alone
cannot detect swapped coordinates.

Keep integer fast paths interface-visible and error construction cold. Batched
finite classification retains its reference/noinline boundary under fast-math;
speculative width subtraction and overflow interpolation stay narrowly precise.

`fill_uniform` retains the ordered scalar float draws under one service lock;
batching changes the possible interleaving between concurrent callers.
`fill_bytes` emits each 32-bit draw least-significant byte first. A partial tail
consumes one whole draw, and an empty span consumes none.

`secure_random_fill` borrows a bounded byte span and uses only the OS CSPRNG;
errors may leave a filled prefix. Grid point generation retains whole intersecting
cells rather than exact polygon clipping, with checked bounds and integer sector
keys and once-validated configuration. Invalid configuration still fails before
draws or callbacks in `generate`. No-argument TTL cleanup may skip traversal only
with a conservative earliest-timestamp bound; negative smear, TTL changes and
failed-insertion timestamps must remain covered. Filtered cleanup still visits
every entry. Revisiting evicted cells re-executes their deterministic callbacks.

### Humanoid appearance and pose

Use `game_tests --gtest_filter='HumanoidRenderTest.*:ArmorWearerTest.*'` with
real assets. A rejected configuration or movement state must leave the current
pose usable and the same request retryable. Compare the original appearance
before and after a dummy preview, including back armor and helmet masks.
Native names are independent of resource and script keys: for example,
`HumanoidTiming::state_cycle` still reads `"stateCycle"`. Keep saved identity
fields, animation tags, Lua callback names and binary field order unchanged.

For paired timings, exercise the legacy and animator paths separately. Compare
ordered drawable output for empty hands, two held items with non-rotated
prefixes, a dance, and a masked portrait before interpreting CPU times.

For player techs, run the asset-backed `TechControllerRegression.*` cases.
Failed preparation must leave the old script effects active; retiring the
modules must release their directives and tool suppression. Compare ordered
tech pieces on both sides of the humanoid at the same interpolation value.
When measuring `tick_master`, keep Lua update ticks separate from skipped
ticks: movement controls and pending messages still run on skipped ticks.

For tech catalog changes, compare `TechDatabase::create` on the same `.tech`
assets with a fresh asset cache and with the JSON already loaded. Timing a
second `Root::tech_database()` call only measures reuse of the published catalog.
`InventoryPane.TechIconsRebindAndTooltipsFollowEquipment` exercises the native
tooltip after a reload, including a changed description at the same icon path.

### Tenant catalog

Test `root.tenantConfig` and `root.getMatchingTenants` against the original
JSON, including mod fields. Indexing reads names only; a full match must still
validate a malformed nonmatching tenant. Compare index creation, the first
match on an empty tenant cache, and a repeated match separately. Keep asset
JSON cache state, tags, and the ordered result configs identical across builds.

### Game timers

`GameTimers.GlobalBreakRequestsFollowElapsedSteps` counts actual tile-entity
break checks in an active sector; the server clock keeps advancing even with
no pending request. In `game_logic_tests`, `GameTimerTest.*` and `EpochTimerTest.*`
cover the legacy wire layout and truncated reads. A countdown drops overshoot on reset; an
epoch clock rebases after a backward step without reducing elapsed time.

For the farm window, compare sampling and non-sampling ticks separately and
check crop survival at the immersion threshold. For crafting, a timed recipe
may finish one configured batch per UI update; instant crafting is separate.

### Falling blocks

`FallingBlocksTest.*` exercises wave scheduling and retries; `FallingBlocksWorld.*`
exercises server tiles, protection and drops. Keep immediate upward propagation
separate from the next update's six-cell neighborhood. Compare ordered moves
as well as final tiles: a shuffle or extra random draw can change which block
wins a contested destination. The asset key retains its legacy spelling,
`fallingBlocksImmediateUpwardPropogateProbability`.

### Entity splash particles

Run `game_tests --gtest_filter='EntitySplashTest.*'` with real assets.
Zero particles disables emission. Threshold equality can emit on either
direction of vertical motion, including coincident wet probes at a zero
level-difference threshold. Empty liquid emits nothing; unknown nonempty IDs
are errors. Compare ordered particle fields and the next RNG value, including
for a template with zero variance.

### Vehicles

`InteractionEntities.VehicleEnabledSeatsAndAnchorOrder` checks seating decisions,
including the single-seat case where no anchor lookup is required.
`WorldClientTest.VehicleSendsOrderedControlEdgesAndFullHeartbeats` inspects
the outgoing replica packets: presses before releases, aim after controls,
and a complete heartbeat for every seat, including an empty one.

For Release comparisons use the same vehicle config and seat order on both
sides. Measure interaction separately from construction and the master tick
separately from the client tick. Distinguish steady input, changed input,
heartbeat and connection expiry; compare packet payloads and held controls
before comparing time. Measure observed and unobserved spatial logging
separately: disabling debug geometry does not remove the physics sampler's
own collision-body calculation.

For the vehicle database, measure a fresh catalog separately from repeated
spawns against a loaded one. Use a vehicle in a subdirectory with relative
script and animation paths. Check the creation record and the versioned disk
record with a dynamic `name` override: the outer name is always the base
vehicle type, while the override remains in `dynamicConfig`. A repair script
can replace both, so each retry must construct and restore a fresh vehicle.

### Entity rendering

Verify world-space particle birth on the logic tick separately from drawable,
light and overlay sampling on repeated display frames. An absent or empty
global directives list selects no directive. Fullbright frames still sample
visible particles but do not request entity lights. Compare stable layer keys
and changing vehicle/script layers separately; preserve same-layer order and
check overlapping pixels as well as retained storage.

### Entity indexing

Automatic IDs use both endpoints of the assigned interval. Explicit IDs outside
it do not reduce automatic capacity. First-hit spatial queries keep the same
ordered membership snapshot as exhaustive queries and stop predicate dispatch
on the first match or error. For performance comparisons distinguish the
`SpatialHash/Query/*` index benchmarks from EntityMap tests with real entities,
capability casts, tile spaces and world wrapping.

Run `game_tests --gtest_filter='EntityMap.*:EntityRegistry.*'` for nested
removal, slot reuse and deferred component edits. Use `game_benchmarks
-bootconfig <private-config> --benchmark_filter='^Game/Components/'` to compare
full scans separately from shuffled lookups. Each row reads the same pose
epochs; world creation, registration and shuffling are outside the timer.
These are storage costs, not whole-tick or rendering measurements.
`LiveLookup` and `Registered` compare the same entity/pose join through the
live map and a dense per-registration pool. `Game/Presentation/ChangedSpeed`
and `SerialSpeed` compare adaptive and serial velocity projection by edit stride
and entity count. Edits and final value checks are outside the wall timer.

`game_benchmarks -bootconfig <private-config> --benchmark_filter='^Game/Motion/'`
compares a position projection over 100, 1,000 and 10,000 bodies in AoS,
flat SoA, 16-lane AoSoA and production 64-row chunks. For 500 warm samples
use `Stress/World/LongEntityTick/10000/`. Run `stress_benchmarks` separately
with `ASTERBOUND_TRACE=<output.json>` and a single size, for example
`--benchmark_filter='^Stress/World/EntityTick/1000/'`. Compare `entities`,
`tick` and `tick.allocations` over 100 updates, including the first one.
The fixture uses moving projectiles without clients, scripts or terrain
collision. Allocation counts cover the simulation thread, not worker threads.
Use `Stress/World/EntityTickScalar` at the same size to disable only the
motion prediction batch. Below 1,024 authoritative flights or when flights
account for less than half of motion rows, both paths are scalar. Worker
thresholds range from 2,048 rows for collision or acceleration to 16,384
for coasting, based on the exact flight mix. With only one coasting partition,
dense free flights can run directly on the owner without a plan. When at most a
quarter of rows are moving, staging resumes with a fresh plan. Collision,
acceleration and environment sampling remain eligible. A membership change can
overlap planning with rebuilding the spatial snapshot. Within `entity.commit`,
`entity.native`, `entity.callback` and `entity.refresh` report accumulated time
per traversal for native server flights, other callbacks and index publication.
These are totals, not contiguous timeline intervals. Use untraced runs for
throughput comparisons: attribution reads the clock between entities.
`flight.motion` and `flight.shared` sample one in 2,053 master updates per
thread, with `flight.effects` nested in shared work. `flight.publish` samples
direct position/contact publication independently at the same interval.
These are individual calls, not per-tick totals.
`startup_max_ms` covers
the first two updates, including sector activation. `warm_p50_ms`, `warm_p95_ms`
and `warm_p99_ms` use nearest ranks over the remaining updates; `warm_max_ms`
reports the slowest of those updates. The trace and
overall benchmark still include startup.
`planned`, `accepted` and `scalar` count plans, integrations using a plan and
integrations without one across all measured ticks. A discarded plan counts
toward `planned` but not `accepted`. `direct` is the subset of accepted
free flights committed without running the general movement loop.
Compare `environment` and `storage`
separately from `entities`: the first liquid activation is included.
Alternate the run order and compare multiple runs;
a single 100-tick P99 is sensitive to individual scheduling delays.

For a single-thread comparison of flight planning without worker dispatch,
run `stress_benchmarks` with `--benchmark_filter='^Stress/MotionPlan/'`
and `--benchmark_repetitions=5`. `Scalar` and `Packed` use the same motion
columns. `packed_rows` excludes scalar tails; the 1,027-row case deliberately
leaves three. Each run checks the plans against scalar results outside the
timer. Use `EntityTick` rather than these timings for whole-world throughput.

`toolchain_check` reports standard SIMD and native 128-bit support separately.
Use `MotionStorage.*`, `ParticlePresentation.*` and `LiquidEngine.*` for
mixed wrapped lanes, scalar tails and ordered pressure comparisons, including
signed zero and non-finite inputs. Run `ImageStorageTest.*` for channel
conversion, clipping and overlapping copies.

`EntityTick` and `EntityTickScalar` also accept 50000 and 100000. Run one
scale per process; compare final movement, warm percentiles and startup
separately. `motion.classify` measures dense dispatch selection;
`motion.environment` samples non-colliding flights with gravity or drag.
`entity.order` runs on a snapshot miss and `entity.commit` includes the live
callbacks and spatial refresh. These spans nest inside `entities`.

Run `^Stress/World/(Stationary|SparseMotion|EntityTick)/10000/` to compare
0%, 1% and 100% moving projectiles over 100 ticks. `reused` counts staged
rows whose integration did not need rebuilding, not skipped entity updates.
Stationary and sparse runs check final positions and require reuse. Compare
the same scenario across builds, alternating run order. `startup_max_ms`
includes the first liquid activation even for an empty sector; use a separate
trace to distinguish `environment` from `entities` during those ticks. Scripts,
lifetime, liquid, force and collision queries still run at their usual turns.

To isolate first activation, use `--benchmark_filter='^Stress/Liquid/Activation(Shifted)?/'`.
Compare `reads`, `digest_hi` and `digest_lo` at each size before comparing
median real times. `ActivationShifted` maps reads outside the local grid to
exercise hash lookup; it is not a measurement of an older release.
Use `^Stress/Liquid/ActivationPhases/` separately to time the dense activation
scan, cell reads and final bucket reconstruction. The scan includes deduplication
and timing overhead. Per-read clock calls perturb these diagnostic rows; use
the uninstrumented `Activation` rows for total time.

For projectile and particle stress, run `stress_benchmarks -bootconfig "$BOOT"
--benchmark_filter='^Stress/(World/(TerrainCollision|LuaProjectile|ProjectileChurn|MixedProjectiles)|Particles/Batch)/'`
with private storage and the base game assets. Each row reports real time per
update over eight 60 Hz steps. The server rows use a fresh world without clients:

- `TerrainCollision`: 1,024 projectiles must bounce off a solid wall and travel
  back past their starting positions without sideways drift at internal seams.
- `LuaProjectile`: 128 projectiles start at rest. Each runs its own Lua `update`
  callback; final displacement checks the velocity changes across all eight steps.
- `ProjectileChurn`: creating and registering 256 projectiles per tick is timed.
  Every wave must move on its first tick and disappear on its second.
- `MixedProjectiles`: all three loads share one world and update together.

World generation, initial placement, Lua setup and result checks are untimed.
`Particles/Batch` measures client particle updates separately, starting with
2,048 or 16,384 particles. Contacts are staggered over the eight steps. The
final presentation sample checks foreground stops, liquid removals and the
order and positions of free-moving survivors. Insertion, sampling and rendering
are not timed. These short workloads are not substitutes for `EntityTick` tail
latencies or a multiplayer combat run.

For scheduling comparisons, use `performance_benchmarks` with
`--benchmark_filter='^DamageLine/'` and `stress_benchmarks` with
`--benchmark_filter='^Stress/Particles/Grain/'`. Compare median real time at
the same input size with `--benchmark_repetitions=5`. The second particle
argument is the grain (0 forces serial); particle counts fall during the run.
Line timings include live bounds, staging and ordered selection, not discovery
or damage callbacks. Production schedules from 4,096 line candidates or
2,048 particles, with a grain of 1,024 in each case.

### Chat emotes and animation timing

Run `game_tests --gtest_filter='*Emote*'` with real assets. Matching ranks the
first occurrence of each binding by codepoint position and binding length;
equal scores retain configuration iteration order. A message must be valid UTF-8
even after the last match. A malformed binding reports an error only if the
search reaches its invalid bytes. Measure catalog construction separately from
ASCII, mixed-text misses and mixed-text hits on an already loaded processor.
The animation tests cover wire names and ordinals, frame boundaries, and retry
after a rejected transition.

### Effect delivery and status lifecycle

Run `game_tests --gtest_filter='EffectSourceTest.*:StatusControllerTest.*'` with
real assets. Effect source names match case-insensitively without rewriting wire
or disk spelling. A failed particle submission must leave its argument intact
so the emitter can retry it without sampling or submitting earlier events again.
An active status uses the default duration from the definition it started with;
a new instance uses the currently loaded definition.

### Dungeon generation

`game_tests --gtest_filter='*Dungeon*:WorldSnapshot.FixedCoordinateGenerationIsDeterministic'`
checks TMX layer decoding and query order, part footprints, connector candidate
order, liquid pressure and the fixed planetary fingerprint. Use real assets.
`STAR_BUILD_BENCHMARKS=ON` also builds `dungeon_generation_benchmark`. Run both
binaries with the same assets, `-dungeonWorld`, `-repetitions` and `-reportevery`.
Timing starts after loading Root and includes world creation, storage and server
shutdown; it is not a measurement of an individual generation pass.

For seeded comparisons, preserve the ordered list of tile events (including
overlapping TMX layers), not just the final footprint. A rejected connector
candidate still consumes its weighted draw. `overrideAllowAlways` skips the
anchor's world checks; it does not exempt a connected candidate from the
generator's collision rejection. Ordinary placements use the historical
truncated integer distance, not a strict Euclidean radius.

Native callers use `Root::dungeon_definitions()`, `DungeonDefinition::display_name()`
and `DungeonDefinition::is_protected()`. Keep asset keys such as `displayName`
and Lua entry points such as `world.placeDungeon` unchanged when migrating callers.

For image parts, the first PNG supplies the nominal dimensions; point queries
visit only layers covering the coordinate, in the same order as a full scan.
Tile colors are four integral bytes. Only opaque pixels can reference tiles.
Non-opaque palette definitions still parse their rules and brushes, but cannot
alias opaque white or black; duplicate opaque entries keep the first tile.
An unmapped pixel reports its original RGBA, PNG path and local coordinate.

For TMX parts, the **last** map supplies the nominal dimensions. The three flip
bits are not part of a tileset's GID range. Later definitions replace overlaps,
including empty entries. Holes within the covered extent use the layer's empty
tile; a GID beyond the extent fails only when visited. Compare dense and sparse
tileset construction separately from object parsing and repeated `can_place`
on a loaded part. `map_grep` reports each matching object once, not once per
covered tile.

`TilesetMaterialInput.*` covers full-token integer parsing at the Tiled boundary:
local tile IDs, numeric spawn seeds and item counts must fit their destination.
The literal `"stable"` is a construction-time RNG draw, not a shared seed for
both layers. `DungeonTmxTest.*` and `DungeonPartTest.TmxPaintOrderDeferredConstraintsAndOffMapOffsets`
exercise background-before-foreground construction, property inheritance and
ordered brush effects. Compare cold tileset construction separately from a
warm database lookup or a GID lookup on an already-built map.

`MicroDungeonPlacement.*` also exercises the server's Lua-facing placement path
with tile protection initially on and off. A failed lookup and a successful
placement must both restore the incoming setting. Resetting a reused dungeon
writer discards buffered commands; it does not undo facade calls already made.

### Weighted selection compatibility

`WeightedPool` retains original positive weights and entry order for JSON and
binary serialization. Checked insertion/range construction rejects nonfinite
weights and finite-total overflow; finite nonpositive weights remain ignored.
JSON decoding still converts an entry's item before insertion, even when its
weight is ignored, and returns the first conversion or insertion error.

Single selection retains the normalized scan and final-index fallback for
ordinary valid inputs: `select_index` consumes one `uniform_double` even for an empty pool;
owning `select` returns `Item{}` without consuming randomness when empty.

`select_unique` uses bounded weighted sampling without replacement by entry index,
not item equality. For partial selections of at least two entries, independent
exponential-clock ranks in log space avoid overflowing weight ratios; partitioning
and sorting the chosen indices take average `O(size + requested * log(requested))`
work and `O(size)` scratch space. Empty, one-entry and whole-pool requests use
shortcuts. Results retain original-index order, with index tie-breaking for equal
ranks. Partial multi-entry ranking consumes one seeded hash per stored entry;
the service overload always consumes exactly one `next_u64`, including a zero
request. Historical generated-seed results for unique selections, including
dungeon choices, intentionally change.
These are algorithm/compatibility guarantees, not measured runtime speedups.

### JSON values and preserved formatting

- Keep array bounds, self-aliasing and borrowed-child/snapshot coverage alongside
  direct-object writer traversal, embedded-NUL and invalid-UTF-8 partial-output
  checks. Builder copy/move coverage must finish active nested containers and
  reuse moved-from builders after malformed closes.
- Formatted insert/erase checks retain adjacent comments, duplicate-key reveal
  and exact numeric spellings, not just semantic equality. Preserve first-error
  order and missing/null/empty distinctions in real consumer checks.
- Patch regressions retain search-miss owner sharing, overlapping search-move
  insertion behavior, lazy merge values and unreachable suffix/error precedence.
  Native path protocol probes exercise read-only values, move-only mutable
  callbacks, custom parsers and empty callables. Actual Assets group-commit and
  real `json_tool` pointer/query get/set/add/remove checks complement unit tests.
- Reuse `json_benchmarks` plus the `Core/Json/` and `Hash/Json/` filters; do not
  create a parallel benchmark implementation. Direct-object output and immutable
  array edits include result destruction. Formatted token-only and
  serialize/destroy rows are separate; validate complete tokens/text and fixture
  fingerprints outside timing.
- `Json/Read/` in `json_benchmarks` measures one lookup, including typed
  conversion. Compare repeated and alternating query paths separately.
- `game_benchmarks --benchmark_filter='^(Json/ProjectileFilesParseDestroy|ProjectileDatabase/ColdEntireCatalogParse_WarmAssets|ObjectDatabase/ColdConfigParse_WarmAssets)'`
  separates parsing and destroying resident raw files from constructing the
  catalog and decoding object configs with warm Assets. Compare input/output
  fingerprints and counts first. Array capacities are logical slots,
  short strings count values (not keys) up to the empty `std::string` capacity,
  and variant sizes are per node, not process memory or allocator savings.
- Patch/path rows include serialization and destruction; do not attribute the
  complete timing to mutation alone. Keep identical consumer tokens apart from
  renamed APIs, compile flags, fixture/result labels and runtime dependencies.
  Retain alternating before/after samples, old/old drift and every regression.

### Path search

`Game/AStar/MixedWave` alternates villagers and poptops (32 or 128 actors).
Every active search queries a shared perception window before each bounded
flight search step. Registration and scripts are excluded; this measures
spatial queries and navigation, not the cost of an entire AI tick.

For a concurrent NPC workload use `game_benchmarks --benchmark_filter='^Game/AStar/NpcWave/'`.
It measures interleaved searches, not a full simulation tick. To opt into server
movement scheduling, set `/worldserver.config:navigationNodesPerTick` to a positive
integer (default 0 keeps immediate processing). This budgets primary controller
search slices, not synchronous Lua searches, bridge checks or elapsed time.
Pending requests resume on a later tick. Outside player windows navigation can
wait three additional rounds; script cadence and physics do not change.
Unconstrained dry horizontal flight may use a different valid route.
Run `PlatformerAStar.*` for queue, cancellation and flight coverage.

- `core_tests --gtest_filter='AStar.*'` covers cheaper open/pruned rediscovery,
  stale heap/early candidates, incremental/zero budgets, ordered validated
  fallback, stable partial failure, restart/extraction, active copies/moves and
  sticky typed callback errors. Compile-time consumers include non-default nodes
  with only the required ordering operations and reject malformed edges.
- `game_tests --gtest_filter='PlatformerAStar.*:PathController.*:MovementController.*'`
  uses private ephemeral real WorldServer terrain: floor walking, wall-detour
  flying, falling/platform drops and zero-cost landing, ledge/bounds overrides,
  missing-polygon error timing, opposite-target replan progress and actual Lua
  parameter/edge keys with repeatable incremental results.

### RPC promises and JSON transport

Native callers use `RpcPromise<T>::make_pair()` and `with_cancellation()`;
the Lua factory remains `sb.makePromise`. Native method names are not RPC
wire identifiers: do not rename registered remote method strings with them.

Use `core_tests --gtest_filter='RpcPromiseTest.*:JsonRpcTest.*:LuaTest.*Promise*'`
and the asset-backed `game_tests --gtest_filter='TeamClientTest.*'`. A remote
`fail` completes successfully with JSON null; malformed replies must not retire
the keeper for a subsequent valid response. A truncated binary batch must not
dispatch even its complete prefix. Local cancellation and transform diagnostics
are separate from these wire outcomes.

`TeamClientTest.*` counts real outgoing roster and invitation RPCs across
immediate solo replies and a delayed invitation. The roster test also feeds a
malformed second member while an unrelated invite is in flight: the previous
HUD snapshot must survive, and the late invite result must still be delivered.
Replies take effect only during the team update, in dispatch order. Retiring
one team client withdraws its unsent requests without cancelling another
client's requests on the same connection.

For server-side changes, run `TeamManagerTest.*` with `TeamClientTest.*` and
`UniverseServerTest.SynchronizesPartyChatAndPvpTeams`. The manager tests drive
the registered RPC handlers; the universe test checks what party members and
solo clients actually receive for PvP teams and chat channel membership.
For performance comparisons, use the same server-side handler and universe
update boundaries on both builds. Measure full status uploads separately from
dynamic updates and roster reads: only the full upload supplies a portrait.

Run the asset-backed `game_tests --gtest_filter=LuaComponentLifecycle.ClientEntityMessagesPreserveOrigin`
to check entity-message origin at the Lua handler. A direct call on the owner
is local; a server request and a request relayed from another client are not.

When comparing performance, measure direct observation, delegated observation,
cached transforms and a complete serialized round trip separately. Time the
query, not construction of a long chain, when measuring observation cost.

### Bidirectional maps

Run `core_tests --gtest_filter='BiMapTest.*'` for duplicate handling, cross-index
ownership and the lifetime of borrowed keys. An overwrite may be passed keys
borrowed from the map itself. Node addresses, not hash-table iterators, must
survive unrelated insertion. A reference obtained through a temporary
`expected` does not extend the lifetime of the map it contains.
Run `StringTest.FixedEnumNames*` for `enum_name`, `enum_value`, and `maybe_enum_value`:
canonical spellings, case-insensitive lookup, and malformed UTF-8 versus a valid miss.

Use the existing `core_benchmarks` filter `^Core/(BiMap|Perlin)/` for comparisons.
The 128-entry move round trip includes both move construction and move assignment;
the right-conflict case also checks the returned left iterator. The Perlin rows
measure a four-entry enum table and are not a proxy for moving a large map.

### Perlin noise

Run `core_tests --gtest_filter='PerlinTest.*'` in the optimized native build.
The suite checks empty and moved-from objects, explicit seed overrides, parsed
parameter reuse, fractional and zero octaves, and invalid narrowing. Runtime
IEEE bit patterns exercise nonfinite coordinate and parameter checks under
fast-math. Large finite coordinates must match their 512-cell periodic images;
coordinates overflowing only after an octave step must return an error.

When restoring a world template, a noise object tagged `uninitialized` is
an unused placeholder: old writers could store invalid octaves or nonfinite
parameters there. The reader restores the canonical empty object without
changing validation for active noise. `BiomePlacement.EmptyRandomPoolDoesNotPlaceDefaultGrass`
exercises this through a stored biome item distribution.

For the asset-facing path run `game_tests --gtest_filter='TerrainDatabaseTest.*'`.
Use a biased Perlin child as the reference for a cache wrapper, including
eviction and restoration from its stored config. Measure catalog construction,
layout/selector construction and fixed-coordinate sampling separately; compare
stored selector order and one-based region indices across builds.
Named-versus-direct agreement alone does not
prove seed compatibility: compare fixed-seed 1D/2D/3D sample bits for all three
modes against a pre-change build on the same target with the same FP flags.

### ID allocation

Use `core_tests --gtest_filter='IdMapTest.*:NetElements.*DynamicGroup*'` for inclusive
range wraparound, move-only payloads on collision, transactional decoding, and ordered
network removals. `core_benchmarks --benchmark_filter='^Core/IdMap/'` compares ordered
and hashed storage on the same ID sequences. The dense cases cross 256 occupied IDs
per operation; explicit duplicate rejection includes building the caller-visible error.
Do not infer hashed insertion cost from hole lookup alone: attempting insertion
at every occupied ID also runs the storage's duplicate-insertion path.

### Reload listeners

Run `core_tests --gtest_filter='Listener.*'` for aliased targets, cancellation during
recursive dispatch, the cross-thread clear barrier, and move-only callbacks.
`RootTest.SimultaneousRoots` exercises independent reload subscriptions with real
assets; `RootTest.LuaModulesRejectReentrantInvalidation` exercises hot reload from Lua.
The existing `core_benchmarks --benchmark_filter='^Core/Listener/'` separates idle
tracker polls from trigger-and-consume pairs. Each dispatch iteration calls 64
live listeners; the retained case also keeps 256 cancelled targets and handles alive.
These are dispatch costs, not full asset reload times.

### Command routing

Run `ServerTest.CommandDispatchAndPatchedHelp` and
`Rcon.IdleAndFragmentedRequestsDrainDelayedReplies` in `game_tests`,
`PendingClientCommands.*` in `frontend_logic_tests` and `ClientCommandProcessor.*`
in `frontend_tests`.
Use private storage and owned assets. For timing, compare the same requests
over authenticated loopback connections to both server builds: `echo` is
a transport control, `help` lists all groups, and `HeLp help` looks up one
topic. Compare response bytes before latency; exclude startup and login.
These timings do not measure client-side macro expansion or promise polling.

### Cellular lighting

Use `Lighting/Propagate/` to isolate propagation and `Lighting/GatherAndPropagate/`
to include input gathering. Compare scalar and RGB separately for spread-only,
point-only and mixed scenes. Wu rays use fractional obstacle coverage rather
than grid traversal; samples outside the array contribute no obstruction.
Retained mutable cell references may change obstacles between calculations.

Use `Lighting/Frame/` for per-frame changes. Compare serial, cached and
parallel output for stationary lights, movement, removal and tile edits.
A repeated identical input measures cache hits, not a full propagation.
Compare updated pixels and candidate counts alongside elapsed time. For
Vulkan upload volume, run `VulkanRendererRegression.LightMap*` with
`ASTERBOUND_VK_STATS=1`; compare `lightmap_upload_bytes` with `full_bytes`.

### Grid line traversal

`BlocksAlongLine.*` checks visitation order, not just the set of cells. Both
endpoints belong to their floored cells. A crossing through an interior corner
steps diagonally without reporting the two cells touched only at that point.
Visitor `false` means early termination, not an error. World collision queries
apply the hit limit before excluding glancing contacts.

`BlocksAlongLine.RejectsInvalidCoordinatesBeforeVisiting` requires an
`OutOfRangeException` before the first visitor call. Keep its NaN inputs
constant-initialized: under `-fno-honor-nans`, a runtime `quiet_NaN()` call
need not deliver a NaN to the code under test.

### Asset locators

- `core_tests --gtest_filter='AssetPathTest.*:PathEmbedTest.*:ImageDirectivePipelineTest.*'`
  covers base-only filename/extension ranges, UTF-8/NUL and bounded input views,
  delimiter normalization, literal replacement sub-paths, relative concatenation,
  embedded identity, moves/source reuse, canonical text/wire and truncated reads.
- Run `AssetsTest.All:EmbeddedAssetsTest.*` with explicit owned `packed.pak` and
  repository `assets/asterbound` sources in a private boot configuration/storage.
  These exercise real Assets/Lua image frames/directives, WAV/font decoding and
  script/raw permissions. Keep the bundled-version guard active: regenerate
  CMake build metadata after `version.json` changes rather than changing asset
  markers or bypassing checks to make stale binaries pass.
- Source readers have independent cursors. A memory reader and its clones
  retain the payload from `open`, even after replacement or erasure. Both memory
  and packed readers interpret `seek(n, IOSeek::End)` as `size() - n`, clamped
  to the entry bounds. Absolute seeks outside the entry fail without moving.
- `for_each_path` borrows each path for the synchronous call and stops on the
  visitor's first error. Do not mutate the source inside a visitor. Use
  `asset_paths()` when paths must survive mutation, and copy `metadata()` if it
  must outlive the source. Packing replaces the destination only after the
  staged contents and index have been written successfully.
- `file_benchmarks --benchmark_filter='enumerate_paths|directory_scan'` measures
  three providers walking 4096 paths and directory-source construction over
  2048 entries. These workloads measure traversal and indexing, not payload I/O.
  For peak packer memory, run the actual CLI on an input with a large single
  file and compare the resulting archive and extracted bytes as well as RSS.
- `performance_benchmarks --benchmark_filter='^Assets/Reload/'` uses private loose sources. Cold and warm start both create a new Root, without and with a saved directory index respectively (not a cold OS page cache). Compare `FullScanEdit` and `SingleEdit` on identical writes. `ModSwitch` alternates two 2048-entry sources; `Repeated` does full reloads; `Retained` holds up to four previous snapshots. Times include reading the effective JSON after publication but not fixture writes or process shutdown. Counters describe the final iteration, not peak RSS.
- Compare `Assets/NarrowPngScan`, `Assets/QueueImageList` and `Assets/QueueImageSet`
  for catalog filtering and batch enqueue costs. `Assets/SharedDefaultFrames`
  reports the number of distinct decoded specifications as well as wall time.
  `Assets/ReferenceBudgetCleanup` checks the number of surviving references;
  `Assets/IdleWorkerDispatch` separates an idle queue from a queue containing
  in-flight work. Keep worker count, fixtures and build flags matched.
- `Assets::queue_jsons`, `queue_images` and `queue_audios` validate a whole
  input range before enqueuing any item. JSON requests preload the base file;
  audio paths accept neither a subpath nor image directives. The snake_case
  names are C++ APIs; Lua callback names and asset metadata keys are unchanged.
- `hot_reload()` discards decoded results, not the source catalog or objects
  already held by readers. An old worker must not publish either a success
  or an error into the new cache. Short audio remains readable while one worker
  decompresses it; a decompression failure retains the compressed original.

### Images, gameplay and frontend lifecycles

- Image kernels retain full format/scaler coverage, byte-exact independent
  oracles, aliasing/ownership, checked layout and overflow, callback failure
  commits and PNG channel order. Pipelines use representative combinations and
  ordered failure prefixes instead of repeating every kernel matrix.
  `ImageScalingTest.*` uses narrowly scoped precise-FP scalar references;
  volatile loads alone do not prevent fast-math sampling changes. Keep independent
  nearest/directive checks on both sides of half-integer boundaries.
- For engine PNG changes, run `core_tests --gtest_filter='Image*Test.*'`.
  Compare decoded pixels, format and row orientation, not compressed PNG bytes
  across codecs. The `^Image/Png` benchmark rows measure encode and decode
  separately and report encoded size alongside raw-pixel throughput.
- Directives retain exact child text and ordered nonempty-child identity; empty
  appends preserve equality/hash and truth means nonempty. Entry ranges are UTF-8
  byte ranges. Parsed operations publish once and remain immutable; long children
  parse all operations on first operation access, not on metadata-only access.
  Preserve first-error order, committed successful prefixes, callback aliasing,
  source ownership and full pixels, including shared fade/scanline lookup tables.
  Font text policy must not mutate shared border syntax; glyph keys compare
  directive content and policy, not just hashes. Successful error reports suppress
  later reports per owner; failed callbacks remain retryable, without holding a
  lock across callbacks. Concurrent duplicate reports are permitted.
  The unchanged flattened string codec is not a lossless round trip for arbitrary
  group boundaries/prefixes; do not infer structural identity from flattened text.
- Asset-backed damage, humanoid rendering and blueprint tests preserve catalog,
  lighting and state/error boundaries. Presentation checks retain wrapped and
  repeatable sampling, tick-owned effects and gameplay-RNG isolation. Frontend
  matrices use fresh real panes; dedicated reload cases check live continuity.
- Animation state definitions use positive frame counts. A zero cycle denotes
  a static, single-frame `end` state, as in the bundled humanoid configuration.
  Finishing a cyclic transition chain reports an error; advancing a tick may
  still follow one transition in that chain. An unknown name in a batch of
  enabled state types must leave both the selection and cached parts unchanged.
- Spawn checks advance the real client until sectors and observed entity/script
  schedules are ready, acknowledge a post-update world message, then inspect
  rendered images. Use bounded readiness timeouts, not fixed frame counts; keep
  fixed-world coordinator script compilation explicit even without its entity.

### Universe directory locking

Run `core_tests --gtest_filter='LockFileTest.*'` for transfer, contention, and
filesystem errors. Unix subprocesses also check inode handoff, descriptor zero,
exec and process death; Linux checks an interrupted blocking `flock`.
With private assets and storage, run `game_tests --gtest_filter=ServerTest.DirectoryLockPrecedesLuaInit`.
The Lua counter distinguishes a rejected contender from a server that ran scripts
before discovering the lock, and checks reacquisition after failed initialization.

### Universe flags and save recovery

Use private assets and storage with `clearUniverseFiles` disabled. A malformed
`/universeflags.config` must fail startup without moving a valid `universe.dat`;
test malformed saved settings separately, with a valid action catalog.
On restoration the saved flags affect newly created instances, but are not
new flag transitions and must not enqueue actions against existing worlds.

For performance comparisons, time the `world.universeFlagSet` Lua call
separately from `world.universeFlags` (which returns a snapshot), and test
instance replay with matching and nonmatching actions. Separate catalog
construction from total world creation or loading; keep standalone worlds
and worlds initialized under a running universe distinct.

## Benchmarks

### Build and run

Build the headless executables, or use a separate result link for GUI targets:

```sh
nix build .#benchmarks
./result/bin/core_benchmarks --benchmark_repetitions=7 --benchmark_out=core.json --benchmark_out_format=json
nix build .#benchmarks-gui -o result-benchmarks-gui
```

Native builds require `STAR_BUILD_BENCHMARKS=ON` and
`VCPKG_MANIFEST_FEATURES="qt-tools;benchmarks"`; executables land in `dist/`
instead of `./result/bin/`. See the [build guide](building.md) and
[benchmark targets](../source/benchmark/CMakeLists.txt).
Asset-backed cases require owned assets and explicit private
`-bootconfig /absolute/path/to/sbinit.config`, with separate storage/logs:
**never use your saves**. See [runtime paths](building.md#runtime-paths-and-data-import).
GUI cases require a real display.
Executable targets remain separate; `star.benchmark_runner` shares CLI/reporting
and benchmark lifetime management, not Root/GUI ownership or workload timing.

### Entity diagnostics

Use `GTEST_FILTER` with `ctest -R '^(core_tests|game_tests|game_logic_tests|tcp_loopback_tests)$'`.
`ExceptionTest.*` covers truncation, repeat identity and full diagnostics.
`EntityDiagnostic.*:LuaHostRecovery.*:LuaComponentLifecycle.*:DamageManagerTest.*:StatusControllerTest.*:ProjectileLifecycle.*:WorldTimers.*`
covers failures and lifetime boundaries. For persistence and protocol checks
include `EntitySnapshot.*:WorldStorageLifecycle.*:MessageResponsePackets.*:UniverseConnections.*:EntityReplyRoutes.*`.
The asset-backed runner uses separate storage; use the compatibility smoke
above for additional mod overlays.

With private assets, run `game_benchmarks -bootconfig /absolute/path/to/sbinit.config
--benchmark_filter='^Game/EntityDiagnostic/' --benchmark_repetitions=7
--benchmark_enable_random_interleaving=true --benchmark_min_time=0.02s`.
Compare median **CPU** time for `Receive` and `Dispatch` on the same registered
projectile and unhandled message. `Snapshot` measures acquiring and releasing
a two-frame trigger chain, not a cost paid on each update. Repeat separately
with `ASTERBOUND_TRACE=/absolute/private/path/trace.json` for per-thread
`allocs_per_op` over 1,024 warmed operations. `scope_bytes` is stack object
size, `handle_bytes` is one retained handle, and `snapshot_bytes` covers the
chain and reserved frame slots, not allocation metadata, control blocks or RSS.
Do not extrapolate these measurements to frame rate or whole-world tick cost.

### Simulation traces and offline replay

Run `simulation_boundary_tests` and `game_logic_tests --gtest_filter='SimulationDifferential.*'`
for phase ordering, parallel preparation, failure, cancellation and shared-world
contention. Run `core_tests` with `SimulationBatches.*:Stdexec.*` and repeat
the differential tests with the [optional NVIDIA/stdexec backend](building.md#optional-nvidiastdexec-execution-backend)
enabled. This runs the same batch cases through senders and adds cold sender,
scheduler and cancellation coverage.
For end-to-end contention, run `stress_benchmarks` with a private asset profile
and `--benchmark_filter='^Stress/Network/CpuContention/4/'`. Compare completed
background updates alongside packet delivery; an idle background world is not
a valid throughput comparison.
`^Stress/Network/WorldBatches/` uses four clients and 4,096 accelerated
projectiles per background world to exercise shared CPU admission. Check
`slowest_world_updates` after join as well as the aggregate.

With `ASTERBOUND_TRACE`, average `snapshot.hit` over the relevant thread
for the cache hit rate. `snapshot.build` measures collection before sorting.
`motion.plan` includes nested work. Compare `batch.submit`, `batch.queue`
(publication to helper entry), `worker.wake`, `batch.compute` per partition
and `batch.barrier` (owner wait). These intervals overlap. `batch.helpers`
counts admitted helpers; `batch.assisted` counts extra partitions shared by
the caller and helpers. `batch.utilization` is summed partition wall time
per thousand units of available lane time from submission through join,
not CPU occupancy. Use separate untraced runs for throughput comparisons.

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

### Opt-in stress scenarios

Run `WorldBudget.*` in `core_tests` for competing active and background owners,
queued cancellation and bounded concurrency. `WorldServerThread.*` in
`game_tests` covers real owner retirement and packet order. With `ASTERBOUND_TRACE`
compare `world.admission` (wait), `world.turn` (elapsed owner occupancy, not CPU
instructions), `world.demand` (running plus waiting), `world.pending_io` (save
batches) and `world.memory` (tracked storage reservations, not process RSS).
The admission budget is shared within one execution runtime. Under contention
three foreground admissions give way to one waiting background world; parked
worlds retain fixed simulation steps and can wake on client or message arrival.

Run `stress_benchmarks -bootconfig "$BOOT" --benchmark_filter='^Stress/'`
with an isolated profile. For a small run use
`'^Stress/(Save/ConcurrentWorlds/1|Network/Clients/4|Liquid/Cells/4096)/'`.
Use `'^Stress/Liquid/(Serial|Cells)/(32768|65536)/'` to compare serial and
production scheduling at equal scale. The timed update excludes activation
and worker startup; both modes check the final state against a serial run.
Compare a given scenario only against the same scale and mode. `SlowPeer`
and `Congestion` temporarily withhold writes on real loopback connections;
the final drain verifies delivery outside the timed region. `ConcurrentWorlds`
times concurrent sync and checks the committed files before closing the worlds.

For cancellation, run `core_tests` with `ExecutionScope.*:Task.*:JsonRpcTest.*:Stdexec.*`.
Stopping a receiver cancels its own pending work, not sibling submissions.
Running work must acknowledge cancellation; a committed result or error wins.
`ResourceLoader.StopDrainsActiveLoadAndSkipsNewWork` and
`ContentRuntime.SupersededRequestsMergeCancelAndDrainWithoutLatePublication`
cover the shutdown and reload boundaries in `game_tests`.

With `STAR_ENABLE_STDEXEC=ON`, run `core_tests` with `Stdexec.*:Task.*`
and `game_tests` with `WorldStoragePersistence.*:WorldStorageLifecycle.*`.
These cover cross-domain continuations, cancellation, ordered failures,
coalescing during blocked writes and reopening the committed world.

For repeated autosaves, run
`stress_benchmarks -bootconfig "$BOOT" --benchmark_filter='^Stress/Save/Autosave/'`.
Each case warms up by saving one generated world, then drains 32 requests in
sequence. `Unchanged` makes no edits; `Sparse` changes one tile per request,
rotating among four probes. Both reopen the final committed file and check all
four hues before closing the original world.

- `request_us_mean`, `request_us_p95` and `request_us_max` measure owner time
  inside `request_save()`. `poll_us_max` is the longest individual `poll_save()`.
- `Time` (mean), `completion_us_p95` and `completion_us_max` measure wall time
  from request start through observed completion. Polling starts immediately,
  sleeps for 50 µs between incomplete polls and fails after five seconds pending.
  This includes scheduling and polling delay, not just disk I/O. Neither case
  measures simulation tick latency. Edits and readback are outside `Time`.

Use `ASTERBOUND_TRACE=/absolute/path/save.json` on a separate run to compare
`save.capture`, `save.encode`, `save.write`, `save.commit` and `save.wait`.
`save.clean_tiles`, `save.clean_entities` and `save.clean_metadata` count
unchanged records (use `sum`, not sample count). Compare sums of `save.encoded_bytes` and
`save.inserted_bytes` for compressed record traffic, **not** physical filesystem
writes or index pages. `save.snapshot_bytes` reports input payload per batch;
`save.spill` counts synchronous backpressure and `save.coalesced` counts merged
requests. A foreground sector load, export, explicit sync or shutdown can wait
for an outstanding write; export alone does not publish a new database root.

Run `WorldStoragePersistence.CloseDrainsQueuedPrefetchDuringWorldShutdown`
and `WorldStoragePersistence.DemandBypassesQueuedDecodeAndCloseDrainsIt`
with real saved sectors. A busy disk or decoder must not stall a demand load.
Shutdown waits for both stages before releasing the world.

The `Performance regression` workflow instead runs asset-free simulation
differentials and paired core/worker benchmarks. Full world replay needs
owned assets and is not run on public CI.

### Catalog and filters

For recorded runs, append `--benchmark_repetitions=7 --benchmark_out=<name>.json
--benchmark_out_format=json`. The target list also includes cases outside this
catalog; implementation and detailed labels live in [benchmark sources](../source/benchmark/).
`GameTypesTest.EntityConnectionBoundaries` checks entity-to-connection ownership,
including null and unassigned IDs. `EntitySnapshot` exercises a valid remote
entity through the world server. The existing `Game/AStar/flat_walk8` benchmark
is a world-scene comparison, not a timer for NPC offsets or ID lookup.

For actor movement, `PathController.*` covers incremental search and Lua result
delivery; `ActorMovementWire.*` checks the legacy field order. Neither the
platform search benchmark nor its output fingerprint measures actor tick cost.

| Area | Filtered command | Work |
|---|---|---|
| Lua | `./result/bin/core_benchmarks --benchmark_filter='Lua/'` | Calls, callbacks, contexts and coroutines; asset workers share one VM. |
| JSON | `./result/bin/json_benchmarks` | Parsing, preserved formatting, path updates and patches. |
| SAIL saves | `game_benchmarks --benchmark_filter='^Game/AiState/'` | Decode two ordered mission lists with 64 names each from existing JSON; excludes parsing text and widget rendering. |
| Ambient scheduling | `game_benchmarks --benchmark_filter='^Game/Ambient/'` | Stable playback with 16 playlist entries, an empty weather tick, and a pair of fixed floating-world override lookups. Excludes mixer callbacks and asset loading. |
| Sprite animation | `game_benchmarks --benchmark_filter='^Game/Sprite/'` | Same-frame and next-frame clock updates, repeated tagged drawable construction, and centered border processing with warm image metadata. Excludes GPU submission. |
| Asset locators | `./result/bin/core_benchmarks --benchmark_filter='^Core/AssetPath/'` | Byte parsing, canonical output, filename/extension, sub-path/directive edits and relative concatenation. |
| Path search | `core_benchmarks --benchmark_filter='^Core/AStar/'`; `game_benchmarks --benchmark_filter='^Game/AStar/'` | Graph chains/branches, partial fallback and budgeted restart; real WorldServer walk/flight. |
| Algorithms | `./result/bin/algorithm_benchmarks --benchmark_filter='Algorithm/'` | Ordinary/checked cached-key and stable sorting; held-key filtering. |
| Optional values | `./result/bin/optional_benchmarks --benchmark_filter='Optional/'` | Owning extraction, borrowing, traced empty errors and nested diagnostics. |
| Byte order | `./result/bin/bytes_benchmarks --benchmark_filter='Bytes/'` | Scalar and misaligned raw reversal/conversion. |
| Geometry | `./result/bin/line_benchmarks --benchmark_filter='Line/'` | Complete/boolean intersections and point distance. |
| Matrices | `./result/bin/matrix3_benchmarks --benchmark_filter='Matrix3/'` | Arithmetic, aliasing, affine composition, transforms, inverse and row-major packing. |
| Scalar math | `./result/bin/math_common_benchmarks --benchmark_filter='MathCommon/'` | Fractions, modular wrapping, angles, comparison policy and byte quantization; scalar and batched inputs. |
| I/O | `./result/bin/io_benchmarks --benchmark_filter='IO/'` | Borrowed deserialization, VLQ, UUID, file writes and full asset payload reads. |
| Universe directory locks | `file_benchmarks --benchmark_filter='^LockFile/'` | Uncontended acquire/release, immediate contention and a 2 ms wait. Compare elapsed time for all three; CPU time distinguishes sleeping from busy retrying. |
| Logging | `logging_benchmarks --benchmark_filter='^Logging/'` | Ordinary and suppressed messages, whole short/multiline file records, four-recipient local/dedicated map preparation, concurrent callers, and spatial logs. Map timings exclude packet encoding and network I/O. |
| Audio | `ownership_benchmarks -bootconfig <private-config> --benchmark_filter='^Ownership/Audio/'` | Shared-byte clone/seek/read, PCM resampling, looping mixer callbacks and cold filter lifecycles. |
| Flat hash storage | `./result/bin/flat_hash_benchmarks --benchmark_filter='FlatHash/'` | Insertion/duplicates, collision rehash, lookup, churn, reuse and sparse iteration. |
| Images | `./result/bin/image_benchmarks --benchmark_filter='^(Image/\|Vector/ImageBlend/)'` | Ownership, pixel operations, scaling, masks/blends, directives and libspng; historical `Vector/ImageBlend/*` rows now live here, not in `vector_benchmarks`. |
| LRU/TTL caches | `./result/bin/lru_benchmarks --benchmark_filter='^(Lru\|Ttl)/'` | Hits/misses, updates, trim/shrink, TTL refresh and cleanup. |
| Pools and small vectors | `./result/bin/block_allocator_benchmarks --benchmark_filter='^(BlockAllocator\|StdList\|StdMap\|SmallVector)/'` | Family allocation/reuse/release, real list/map nodes and inline/spill vectors. |
| Type identity and casts | `./result/bin/casting_benchmarks --benchmark_filter='Casting/'` | Identity, graph/owner/borrow casts, diagnostics and real Reader/NetElement graphs. |

`tile_performance_benchmarks` owns a visible SDL/Vulkan window on its calling
thread and uses the concrete renderer, not the threaded application renderer
facade. Keep cached/fresh framebuffer comparisons and
setup-failure/recovery checks before timing. This isolated renderer workload is
not production frame pacing or FPS evidence.

`TilePainter/Setup/Stable` times warm chunk lookup, not terrain submission;
`Foreground` exercises local rebuilds and `Reload` starts with a fresh painter.
To compare submission work, time the background, midground and foreground
render calls separately from `setup`, liquid, presentation and pixel readback.
`VulkanRendererRegression.TerrainChunkSeamPreservesTranslucentSubmissionOrder`
compares a cached edit against a fresh frame: a translucent fringe from the
preceding chunk must appear underneath the next tile, just as it does inside
a chunk. The left edge of this fixture also exercises the wrapped hash halo.

### Batch accounting and correctness oracles

- **Units and boundaries:** batch CPU time is not single-call latency. Use each
  label's batch count and work unit for amortized cost; vector rows are per vector,
  not per element. Concurrent logging uses process CPU time, including wakeup and
  completion. JSON includes destruction and, for path/patch cases, serialization.
  Respect labeled copies, resets, construction and destruction: construction-only
  pool/vector rows and casts excluding owner release are not whole-lifetime costs.
- **Oracles:** preserve untimed setup and independent complete-result validation
  before/after timing, including fixture/result fingerprints, order, identities,
  ownership, guards, bytes and cursors as applicable. Checksums alone cannot replace
  full-value checks. Keep real production allocators/codecs and deterministic
  fixtures; do not weaken checks to make a baseline pass. Labels/source define
  target-specific timed work and excluded cleanup.
- **Interpretation:** warm asset reads are payload work, not startup or physical
  storage throughput; file/log writes exclude durability sync. Full-hash collisions
  are stress cases. The image RGB alpha-only control is constant-foldable: count
  reductions, not pixel memory traffic (normalize the frozen consumer to one
  reduction per iteration). Matrix upload packing is CPU copying, not GPU work.
- **Matrix baseline:** keep independent long-double full-value and cofactor
  oracles. Historical inverse results are incorrect; missing direction support and
  narrowed double-angle results also make `AfterOnly` cases incomparable. Exclude
  them from baseline speedup claims rather than relaxing validation.
- **Scalar-math baseline:** preserve the original implementation and complete pre/post timed-output oracles. Ordinary-domain angle comparisons use the same independent numerical tolerance; their output bits can differ. Fixed endpoint/extended-precision behavior and fractions outside the old integer-conversion domain are correctness cases, not baseline speedups. Labels report fixture/output fingerprints and results per item; normalize by both batch size and result count.
- **Asset-locator baseline:** use 64-result batches with 32/1024-byte UTF-8
  directories. Setup and independent full-result/fingerprint checks are untimed;
  result destruction is timed, and join/text use prebuilt locators. Compare
  filename/extension on base-only inputs: suffix-bearing cases fix an old range
  bug and are correctness regressions, not valid old/new speedups. Historical
  benchmark labels retain their spelling independently of the snake_case API.

### Path-search comparison boundaries

Eight `Core/AStar` rows validate complete independent graph paths and input/output
fingerprints. `searches/batch` is one for fresh searches and four for budgeted
restart rows; divide batch time by that count, not by visited nodes. Four
`Game/AStar` rows use real ephemeral WorldServer terrain; setup, terrain/oracles
and teardown are untimed. Search construction, exploration and result destruction
are timed. Registrations calibrate real time; report CPU and wall metrics
explicitly rather than confusing them.

Cheaper-rediscovery/pruned-node and repeated-partial-terminal defects are
correctness cases, excluded from equivalent speedups. Optional
`ASTERBOUND_ASTAR_DIAGNOSTICS=1` prints their untimed native outcomes. Keep original
production-linked binaries, consumer token/API-name parity, compiler/dependency
parity, alternating A/B results, A/A drift and every regression. These search-only
measurements do not establish whole-NPC update or rendered-frame gains.

### Audio comparison boundaries

Reuse `ownership_benchmarks`; audio does not need a separate executable.
Clone rows include decoder/cursor reclamation. Resampling rows include seek-to-zero
and 512 output frames; mixer rows include eight 512-frame callbacks with 1/16/64
looping voices. Filter rows include buffer reset, factory, 64 stereo blocks and
reclamation, not just a steady-state kernel.

Validate complete PCM, read counts and frame cursors outside timing. Fixtures and
result labels carry fingerprints. Resampling, ordinary mixing and echo require
exact PCM; low-pass compares against independent zero-padded convolution within
one int16 LSB, so its original/current result hashes may intentionally differ.
Keep amplitude/pitch/pause/empty-loop fixes out of equivalent-throughput claims.
Clone measurements alone do not establish resampling or callback performance.

`AudioTest.*` and `MixerTest.*` cover scalar cursor ownership, finite inputs, short
resampling, empty loops, gain/ramp/pause behavior, batched positional gain, split
filter histories and effect error/reentry boundaries without assets. Asset-backed
coverage includes `AssetsTest.OggCloneIndependentCursorsAndLifetime` at nonzero/EOF
decompression positions and `MainMixerTest.*` for initially muted/live settings.
The latter permits one LSB after perceptual conversion and int16 quantization.

### Universe client sessions

`CelestialLua.MainWorldWorkerUsesConnectedStarMap` queries a cold region
through the primary world's worker callback table, then waits for the live
connection to deliver it. A headless world constructed *after* the handshake
does not exercise capture of the primary world's celestial database.

Compare roster enumeration with the same ordered saves and active players;
include the full Lua-visible rows, not just their count. For world packet
dispatch, preserve packet order, hooks and WorldStart/WorldStop generations.
For network diagnostics use a populated TCP or P2P statistics window, not a
local socket: only compare matching totals and worst-packet measurements.
Keep setup outside the timings and distinguish per-query costs from whole
client update time.

### Compression contracts and comparison

`star.compression` exposes span-based `compress`, `decompress` and
`decompress_gzip`; ByteArray is accepted as a contiguous range. Zlib keeps its
legacy empty-buffer representation and unlimited default decode size for saves.
Outputs clear before initialization; failed decode publishes only earlier
accepted codec calls. Overlapping input is staged before output mutation.
Owning results compact against actual size; reusable zlib outputs keep capacity.
The unused `CompressedFile` wrapper has been removed.

`ZstdContext` owns exclusive reusable native contexts and alternating scratch
buffers. Independent-frame errors preserve the caller's output; scratch can
retain its previous capacity until context destruction. `ZstdCompression` is the
one-shot convenience API. New empty results are valid Zstd frames; decoding also
accepts the old empty-buffer sentinel. Unknown-size frames still require streaming.

Move-only stream factories return values, not heap-allocated wrappers.
Compression flushes continuations rather than ending each frame. The bounded
decompression span overload reports consumed/produced counts for backpressure;
its input and output must not overlap. The ByteArray overload stages aliases,
appends within a per-call budget, and preserves the original logical output on
failure. Codec, progress and budget failures require `reset()` before reuse;
reset starts a new stream, not a retry of the discarded continuation.

TCP retains compressed input and native pending output while its plaintext buffer
is full, then resumes after packet parsing. This bounds buffering without imposing
a cumulative connection or multi-packet batch limit. P2P decoding applies the
same 64MiB packet-body bound as TCP. Embedded decoders independently retain their
strict 64MiB cap, bounded window, complete-frame consumption and rejection of
trailing/concatenated streams.
Embedded path layout errors take precedence over payload errors: validate all fields
before allocating decoded bytes. Raw image reads may omit frames but must validate
any supplied frame specification. Inline frame payloads are decoded by their JSON
consumer, not eagerly during image layout validation.

Run `CompressionTest.*:PathEmbedTest.*` in `core_tests`, `UniverseConnections.*`
in both `game_logic_tests` and `tcp_loopback_tests`, and
`UniverseConnections.*:EmbeddedAssetsTest.*` in a private asset-backed `game_tests`
fixture. The transport regression includes two valid packets whose combined
plaintext exceeds one packet budget.

`UniverseConnections.RegistrationDeliversUnreadHandshakeBeforeFreshBatch` checks
the handoff from the handshake reader to a network worker: unread packets must
precede newly arrived packets in the same callback. On a local socket, check
packet identity as well as order; `receive()` can report no wire I/O even when
`pull()` has packets. `ShardCallbacksReenterAndRemovalReturnsUnprocessedQueues`
covers callback reentry and the queues returned by removal. The existing
`Network/SnapshotManyClients` benchmark exercises the TCP connection queues,
not worker scheduling; measure idle wakeups and callback latency separately.
An empty shard waits for membership or shutdown. An occupied shard continues
polling remote ingress at the 1 ms interval when idle; outgoing work wakes only
its own worker. A callback may remove and re-add the same ID, so membership
changes invalidate the worker's snapshot even when the count is unchanged.

`WorldSnapshot.WorkerDrainsInterleavedPacketsAndReportsOnlyDetachedClients`
checks the world worker's single-packet and batch paths against one FIFO:
updates before the world acknowledgement are ignored, later updates reach the
final packet drain in order. A client detached from the world remains visible
to the universe's error survey until the worker registration is removed.
`CelestialDatabase.ServerDeliversMapDataAfterOneChunkFails` checks that a failed
map request does not suppress successful replies from the same queue.

Reuse `byte_array_benchmarks --benchmark_filter='^ByteArray/(Zlib|Zstd)/'`.
Its eight owning one-shot rows use 17/4096-byte independent fixtures, full native
decode validation and four operations per batch, including destruction. Preserve
fixture/result labels across API-only consumer adaptation, balanced A/B samples,
identical-binary A/A controls, compiler flags and dependency identities. These
rows do not measure reusable-context throughput, network streams, embedded assets,
large high-ratio retained memory or whole-game performance.


### Font rasterization and glyph caching

Use the real grayscale and color fonts when checking the rasterizer. Compare
the full padded image (including transparent RGB), bearing and color flag,
not just nonzero alpha. Both formats place source row `y` at destination
`height - y`, leaving one border pixel on all four sides. Only active pixel
bytes belong to a row; source pitch can include padding or be negative.

Use `tile_performance_benchmarks --benchmark_filter='^Font/'` with a private
`-bootconfig` and a real Vulkan surface. Separate CPU rasterization, cached
texture lookup, alternating-size width lookup and layered drawing. Compare
identical fonts, output fingerprints and renderer settings; synthetic pitch
tests cover row layouts that the installed fonts need not exercise.

### Either and its consumers

`Either` has two successful alternatives, not a success/error pair. Its wire
tags are **1 = left, 2 = right**, even when the payload types are identical.
Other tags consume only the tag and leave the destination unchanged. A
truncated payload reports an error without committing a partial replacement.
Do not substitute the zero-based `std::variant` stream codec.

When comparing lighting dispatch, use the existing `performance_benchmarks`
with a private `-bootconfig` and filter
`^Lighting/Propagate/(Colored|Monochrome)/Interior/Mixed/`. Compare the same
fixture, build profile and output oracle. These rows do not measure celestial
response assembly, wire throughput or whole-frame rendering.
Check the color and monochrome output fingerprints separately. In particular,
fast-math reassociation of the scalar RGB average can change the float bytes
even when both implementations pass their own serial-reference checks.

### Dynamic libraries

`DynamicLib::open`, `open_base` and `open_current` return a move-only library.
`find<int(int)>(name)` returns a callable that retains the lookup handle: resolve
it once, check the `expected`, then call it after the `DynamicLib` is destroyed.
This pins exports of the opened library and its load-time dependencies. A POSIX
current-process lookup can also see independently loaded global libraries:
open the exporting library itself if it may otherwise be unloaded. The signature,
including calling convention, must match the export's ABI; the loader cannot
check it. Paths and names containing NUL are rejected rather than truncated.
Final release drops the loader reference; OS unmapping is not an API guarantee.

Run `core_tests --gtest_filter='DynamicLibTest.*'` with the CMake-built fixture
library (an independent DSO, not linked into the test executable). The existing
`core_benchmarks --benchmark_filter='^Core/DynamicLib/'` uses the same exported
C function. `OpenClose` releases the validation handle before timing; it does
not drop the filesystem page cache. `ResidentOpenClose` holds a separate loader
reference; `FindAndCall` resolves, invokes and releases a symbol each iteration.
Compare elapsed time with the same fixture and build flags, pinning the CPU and
alternating the two binaries. None of these rows measures gameplay latency.

### Ed25519 identities and broadcasts

`star.curve25519` now uses libsodium, not the removed bundled curve arithmetic.
Headers and runtime require libsodium 1.0.21 or newer (ABI 26.3): earlier
`crypto_core_ed25519_is_valid_point` versions have incomplete subgroup checks.
See [point validation](https://doc.libsodium.org/advanced/point-arithmetic).
Nix and vcpkg carry the dependency; this is an intentional backend change.

Root creates one move-only identity from 32 OS-CSPRNG bytes before publishing
services. Entropy failures propagate without a PRNG fallback. `from_seed` takes
standard Ed25519 seed bytes without the historical pre-clamp; supplying an old
effective, already-clamped seed still produces the same standard key/signature.
Owned private bytes and temporary generated seeds are wiped with `sodium_memzero`;
borrowed caller-owned seeds remain the caller's responsibility.

Length checks precede native reads. Verification requires canonical main-subgroup
public keys and R points, and native scalar/signature checks; malformed, small-order
and noncanonical inputs intentionally lose legacy acceptance. A reusable Verifier
retains validated public-key bytes, not an undocumented point table. Native
signing still hashes its seed; no expanded-secret format or custom scalar math is
introduced. Input message/signature spans are borrowed only for each call.

Broadcast verifiers belong to current player entities and invalidate on key
replacement/removal, entity reuse and world reset. Modern and StarExtensions
tags/prefixes retain their wire bytes. Publication compares actual tags, avoiding
per-update serialization while repairing script changes and main-player reentry.
Raw broadcasts do not perform a redundant second signature.

Run `core_tests --gtest_filter='Curve25519Test.*:SecureRandomTest.*'` for
[RFC 8032](https://www.rfc-editor.org/rfc/rfc8032#section-7.1) complete key/signature
vectors, binary messages, move ownership, exact input boundaries, scalar
malleability and identity-key rejection. On Linux, `core_io_fault_tests` alone
wraps `read` and `write`; it checks entropy failure and recovery, short log
writes, and rotation after a partial write. In a private asset-backed fixture run
`RootTest.SecureIdentityStability:RootTest.SignedBroadcastPublicationAndKeyReplacement`
for actual WorldClient signing/receive paths, modern/legacy key replacement,
missing/wrong tags and repair after an update.

Reuse `core_benchmarks --benchmark_filter='^Core/Ed25519/'`, with no new executable.
Twelve rows cover seeded key generation/destruction, hot signing, one-shot verify
and reused verifier at three RFC fixtures (0/1/64 message bytes). Complete public
keys/signatures, accepted valid and rejected corrupt signatures are checked outside
timing. Freeze the original production native binary before dependency removal;
adapt only the small API adapters and public-key accessor spelling, not the
fixtures, full-result checks or measured operations. Native process initialization
and verifier construction are untimed; seeded identity construction/destruction
is timed only in key-generation rows.

This compares the original C implementation with the strict libsodium-backed
API, including its validation and secret-lifetime costs. Dependencies intentionally
differ; do not claim a wrapper-only or identical-backend speedup. OS randomness,
Root/world construction, publication serialization, end-to-end voice/network
latency and FPS are not measured. Keep balanced A/B pairs, A/A controls, raw JSON,
source/binary identities and every regression.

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

`performance_benchmarks --benchmark_filter='^Liquid/'` times one solver update;
basin construction, activation warmup and result checks are outside the timed
region. Compare `digest_hi`, `digest_lo`, mass and active counts **between
builds**: each executable derives its own reference. The digest includes
per-cell liquid, level and pressure bits, active membership and callback order.
Use `LiquidEngine.*` for failure recovery, especially the `read_write_trace`
property for activation reads and the subsequent flow-write order. Flow writes
can commit a prefix before a world callback fails; an update is not atomic.

## Runtime performance evidence

For automated input after a resolution change, move the window fully onto the
test display and verify its client geometry. A window capture can be clipped
at the desktop edge. Use window-relative coordinates, not the dimensions of
a cropped screenshot, and confirm the resulting pane or world transition.

Use the [simulation/rendering architecture](engine-notes.md#independent-simulation-and-rendering)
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

`StrongTypedefTest.FloatingOrder` checks tagged scalar comparison under the build's
floating-point flags. `WarpTargetTest.LegacyWireAndJson` checks fixed wire bytes
for spawn targets and empty inventory markers, JSON round trips, and preservation
of the destination on truncated warp input. To measure the cost of converting an
owning entity name to JSON, filter `game_benchmarks` to `^Warp/LongEntityTargetToJson$`.

`TextTest.CommandBoundariesAndStyleRollback` covers caret-only stripping,
visible Unicode length across a removed command, and rejection of an oversized
font without partially updating the style. Rendering additionally recognizes
ASCII ESC; `StringTest.EscapeProcessingPreservesBinaryFragmentsAndFirstCallbackError`
checks both command prefixes and failure propagation.

`ClockTest.*` checks freezing an unread interval on stop, cross-assignment,
countdown clipping and legacy signed millisecond rounding. Duration display
rounds once before splitting into hours, minutes, seconds and milliseconds;
hours can exceed 24. Compare `core_benchmarks --benchmark_filter='^Clock/'` on
the same CPU for running adjustment, stopped reads and timer restart. These
measure uncontended operations, not scheduler latency.

`UuidTest.*` checks the legacy permissive hex policy and native `char`
ordering. `DataStreamTest.*Uuid*` checks truncated reads and container codecs.
Use `io_benchmarks --benchmark_filter=IO/UuidRead` for fixed-size wire reads;
it does not measure text parsing or hash-table lookups.

`VlqTest.*` covers most-significant-group-first encoding, bounded input,
signed extremes, cursor advancement and error propagation. Low-level span
reads return `npos` without changing the destination on failure. Ordinary
streams accept noncanonical and wrapping encodings; PathEmbed's binary JSON
validator rejects overflow. `io_benchmarks --benchmark_filter='^IO/Vlq'`
compares external, owning and callback readers for 1-, 5- and 10-byte values.

`core_benchmarks --benchmark_filter='^Lua/Utility'` times calls through a
registered Lua `sb` table: `/0` logs 360 literal bytes, `/1` formats four
integers, and `/2` resolves two tags from a 64-entry Lua table. Context setup
and callback registration are outside the timed loop; Lua argument conversion
is included. Both logging cases include the default stdout sink; redirect its
output identically when comparing builds.
