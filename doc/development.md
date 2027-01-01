# Development guide

[Project overview](../README.md) · [Build](building.md) · [Architecture](architecture.md) · [Testing](testing.md)

Use this guide for first-party code, including optional tools, platform backends,
tests and benchmarks. Run commands from the repository root.

## Tooling

Use the [supported compiler and build presets](building.md#requirements). Start a
fresh build tree after changing compiler, language mode, ABI or sanitizer flags.
Do not mix module artifacts from different environments.

- For clangd, run `nix develop -c bash scripts/ide/configure-clangd.sh` and use
  `build/clangd/compile_commands.json` with clangd 23's `--experimental-modules-support`.
- Use the pinned clang-format version and the repository's [format](../.clang-format), based
  on the [mcpp style reference](https://github.com/mcpp-community/mcpp-style-ref).
  Keep include order and macro-dependent declarations intact.
- [Formatting](../scripts/format-source.sh) checks changed lines by default.
  Use `--base <commit>` for branch comparisons, `--all` for tracked first-party
  sources and `--apply` instead of `--check` to write changes.

```sh
python3 -m venv build/source-quality
build/source-quality/bin/pip install "clang-format==$(scripts/format-source.sh --format-version)"
CLANG_FORMAT=build/source-quality/bin/clang-format scripts/format-source.sh --all --check
```

### Native diagnostics

On a Linux host with Nix and `flock`, run the local checks from the repository
root, outside a development shell:

```sh
scripts/ide/verify-native.sh
LINT_JOBS=6 scripts/ide/verify-native.sh --test game_logic_tests --filter 'SimulationDifferential.*'
scripts/ide/verify-native.sh --full
```

The runner refreshes the IDE database, runs both gates in sequence and only
builds tests when requested. By default `--base :worktree` checks local changes
against HEAD, not changes already committed on the branch. `--full` drops the
scope restriction but still uses the local Analyzer cache (`--cache`).
The cache under `build/analysis-cache/` is local to this checkout. Module edits
invalidate dependent units, including indirect importers. Changes to local
headers or analyzer settings conservatively invalidate the whole cache. A cache
hit still contributes to the report. To check cache behavior in isolation, run
`nix develop .#lint -c python3 -B scripts/ci/smoke-analyzer-cache.py`.
Runners in this checkout wait on one lock. The job budget for both diagnostics
and test builds is `LINT_JOBS`, otherwise `CMAKE_BUILD_PARALLEL_LEVEL`, otherwise
4. Don't run separate checks against the same database or reports concurrently.

Repeat `--test` for additional GoogleTest executable targets. `--filter` (or
`GTEST_FILTER`) applies to each target; each must select tests. To rerun only
tests, use e.g. `scripts/ide/verify-native.sh --tests-only --test core_tests`.
The persistent Ninja tree `build/verify-native` uses Release `-O2` without
ThinLTO and has its own `dist/`. Start a fresh tree after a toolchain change.
Set `ASTERBOUND_ASSETS` for `game_tests` and `frontend_tests`; the runner uses
[isolated CTest storage and display launchers](testing.md#owned-assets).
Frontend and renderer runs require the [display tools](testing.md#graphics-and-startup).

Before release, run both full gates **without** the local cache, as in full CI:

```sh
nix develop -c bash scripts/ide/configure-clangd.sh
nix develop .#lint -c bash scripts/ide/check-native.sh
nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --gate
```

The full CI scan runs weekly and on dispatch.
PRs use `--base <revision>` against HEAD for changed units, consumers of
changed module interfaces and the modules they require. Changes outside the
supported dependency graph fall back to a full scan. Omit `--base` to include
uncommitted edits in a full local review.
Use clang-tidy 23.1.7 for configuration validation and clice `1.0.0+g125e55d`
for module-aware analysis. The latter builds its own modules; do not feed
it a different toolchain's PCMs. The database includes tests, tools and
benchmarks, not inactive platform or SDK variants.

A nonzero result may indicate findings. Check `completed`, `failedTus` and
`compilerError` before interpreting the counts. Review explicit result
discards separately. Floating-point classification warnings need the
effective flags: `star_image_math` restores NaN and infinity handling,
while generic stream templates may also accept types beyond float and double.
Never apply ownership or numeric fixes in bulk.

Read `build/lint.md` for coverage, severity, changes and review candidates;
`build/lint.json` contains the locations and notes. Compiler errors, incomplete
analysis and new error-level findings block the gate. A full scan also blocks
on stale error entries. Warnings and advice are review queues, not merge
blockers. Incremental results cannot establish that an issue was resolved.

The native job also runs `nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --gate`
with the same optional `--base <revision>`. This separate Clang Static Analyzer
pass blocks division by zero, null dereferences, escaping stack addresses,
invalid calls, uninitialized branches or array indices and pure virtual calls.
It uses no accepted-findings baseline. See the job log for failing paths.
The clice gate also blocks unsafe member and coroutine captures, misplaced
allocation arithmetic, suspicious memset calls, optional value conversions,
chained comparisons and suspicious semicolons.

For advisory project AST checks, use
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --project --cache --base :worktree`.
Omit `--base :worktree` for all active units. Results go to `build/project-checks.json`
and do not change either blocking gate. Add named `asterbound-` queries in
`scripts/ide/project-checks.json` using [clang-tidy custom checks](https://clang.llvm.org/extra/clang-tidy/QueryBasedCustomChecks.html).
The driver batches queries and isolates the experimental checks from editor
configuration. Use matchers for structural patterns, not path-sensitive proofs.

### Unified review queue

After the native, analyzer gate and combined flow scans, run
`python3 -B scripts/ide/diagnostic_triage.py` from the same checkout. Use
`--partial` for matching incremental reports. This reuses the three reports
without compiling. `build/triage.md` summarizes `build/triage.json`. Sites
group by scope, source location and column; signal IDs retain target, rule and
path context. P0 covers production gate rules including baseline exceptions,
P1 correctness and lifetime review, P2 other production work, and P3 tests
and benchmarks. These priorities do not change the individual gates.

Save `build/triage-inventory.json` outside the build directory before the next
full run and pass that copy with `--baseline PATH` to compare. Only full runs
write inventories and report removals. CI uses the compatible trusted native
artifact; unavailable deltas are shown as `—`.

### Asterbound flow gate

Run `nix develop .#lint -c python3 -B scripts/ide/flow_gate.py --cache --base :worktree`
for local changes. Omit `--base :worktree` for a full scan. All eight rules share
one clang-tidy pass per active compile command. For the raw report alone, use
`check-borrows.py --flows` in the same shell.

`build/flows.md` separates tests and benchmarks from production. The gate blocks
new production fast-math conflicts and Lua string reads after loss of a tracked
stack root. It checks target, source context, notes and multiplicity, not line
numbers. A full scan also rejects stale entries. Compare `build/flows.baseline`
with `scripts/ide/flows.baseline` after a full run; review each difference in
`build/flows.json` before updating the tracked exceptions. Never refresh from
a partial scan. An existing exception is not proof that the code is safe.

Other findings remain visible for review, including test assertions whose
control flow is not modeled, callbacks that cannot mutate a particular owner,
and joins through thread collections. Scheduled and manual default-branch runs
publish the full inventory with the native baseline. If the trusted inventory
is unavailable or incompatible, advisory deltas are unknown, not zero. This
does not disable the repository gate. Individual rule commands below do not
enforce the combined gate.

For `std::expected`, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --expected --cache --base :worktree`.
This builds a pinned clang-tidy plugin once and writes advisory findings to
`build/expected.json`. It checks `value()`, `*`, `->` and `error()` against
local control flow. An unknown state is a review candidate, not proof of an
invalid access. Member storage, aliases and interprocedural contracts are not
tracked. The check does not block the native gate.

For borrow lifetimes across callbacks, use
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --reentrant --cache --base :worktree`.
`build/reentrant.json` records a use, its borrow site and a possible callback
on the path. Review iterator lookups, element references, data pointers and
wrapped references across indirect calls, callable objects and dispatch methods
such as `invoke`. Reacquire the element or retain an owning snapshot where
needed. This local CFG check does not prove that a callback mutates the owner,
model arbitrary aliases or follow calls into other functions. It is advisory.

For asynchronous captures, use
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --async-capture --cache --base :worktree`.
`build/async.json` reports non-owning captures in returned closures, worker jobs,
execution scope submissions, deferred tasks, threads and futures. Inspect the
launch site and verify completion on every path before the borrowed storage
expires. A timed wait is not a completion barrier. This is local, advisory
analysis, not a proof about aliases, owner shutdown or external synchronization.

To review floating-point validity checks, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --fast-math --cache --base :worktree`.
`build/fast-math.json` reports classification calls, floating self-comparisons
and comparisons with infinity under conflicting NaN or infinity assumptions.
The check uses Clang's effective expression options, including source overrides.
Review generic operands and imported definitions before changing code. For
supported types prefer `Star::is_finite` over an inline exponent test. A finding
is not evidence that the optimizer actually removed a check.

For read-only JSON copies, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --json-copy --cache --base :worktree`.
`build/json-copy.json` distinguishes local container copies and `as<JsonArray>` /
`as<JsonObject>` materialization from shared `Json` values copied in array loops.
Only simple queries are covered. Keep snapshots when aliases or callbacks can
change the owner, and preserve conversion errors when switching to a borrow.

For Lua C API review, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --lua-stack --cache --base :worktree`.
`build/lua-stack.json` compares known exit stack deltas for direct state parameters
outside callback-shaped functions. It also flags reads of local `lua_tolstring`
pointers after removal of a tracked negative-index slot. Review other roots before
changing code. Paths are bounded; aliases, arbitrary helpers, repeated loop
iterations and Lua long jumps are not modeled.

For allocator handoffs, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --allocator --cache --base :worktree`.
`build/allocator.json` flags asynchronous sharing of `BlockAllocator` families
and local unsynchronized PMR resources, and differing allocation/deallocation
origins. A join does not exclude concurrent access before completion. Review
external serialization and reassignment manually: origins follow initializers,
not arbitrary aliases. These are review candidates, not demonstrated races.

For DataStream integer conversions, run
`nix develop .#lint -c python3 -B scripts/ide/check-borrows.py --wire --cache --base :worktree`.
`build/wire.json` reviews narrowing at direct writes, stream insertion, converted
reads and VLQ boundaries. It recognizes fitting integer constants, simple
`std::in_range` guards and unsigned upper bounds. Review protocol-specific
limits and intentional representations manually; do not widen the wire format
to silence a finding.

For local review, omit `--gate` to generate `build/borrows.json`, or replace
it with `--analyzer` for the broader `build/analyzer.json` path report.
Unchecked optional access, reference returns, analyzer move diagnostics,
dead stores and model-sensitive assignment/return paths require manual review.

The shared move gate uses `scripts/ide/moves.baseline`. Other snapshots live
locally in `build/lint-baselines/<check>.tsv` and are not committed.
Successful weekly and manual full scans of the default branch publish a
30-day Actions baseline for warnings and advice. CI compares with a successful
default-branch ancestor of the PR base, not an artifact from a PR. The summary
identifies the run and revision. Missing artifacts or mismatched provenance,
compiler, clice, clang-tidy or configuration show `—` instead of new/resolved
counts. Blocking checks stay independent of the artifact. Dispatch a full
scan on the default branch to seed or replace the baseline.
After reviewing a full scan, refresh only the relevant checks:
`python3 -B scripts/ide/check-native.py --update bugprone-use-after-move`.
Repeat `--update` for additional local checks. Review changes to the shared move baseline.

The performance and numeric checks include redundant moves, copying, container
growth, smart pointers and narrowing. Counts are not timings. For a candidate,
verify owner lifetime, reentry, wire format and numeric behavior, then compare
equivalent Release workloads using the [performance guidance](testing.md).

### Brand artwork

Edit `scripts/branding/icon.png` and run `python3 scripts/generate-branding.py`
with Pillow to regenerate the application PNG, Windows icons and installer bitmap.
macOS ICNS derives from the application PNG. The title uses
`assets/asterbound/interface/title/starbound.png` directly. Maintain the mod icon
separately at `assets/asterbound/asterbound/modicon.png`.

## C++ implementation boundaries

Use named modules, `import std;` and `std::expected`, without RTTI or exceptions.
Put interfaces in `.cppm` files and non-template definitions in implementation
units. Import dependencies directly in the unit that uses them. Register
implementation units as private CMake sources with `CXX_SCAN_FOR_MODULES`.
Keep native headers and ABI details at the integration boundary.

| Declaration | Spelling | Example |
| --- | --- | --- |
| Class, struct, enum type, alias | PascalCase | `WorldGeometry` |
| Function, method, concept | snake_case | `crosses_wrap()` |
| Parameter, local, public field | lowerCamelCase | `worldWidth` |
| Private field or method | corresponding spelling plus `_` | `worldWidth_`, `update_bounds_()` |
| Named compile-time constant | UPPER_CASE | `MAX_WIDTH` |
| Mutable namespace-scope variable | gPascalCase | `gWorldCount` |

Formatting is enforced in PRs; naming diagnostics are advisory. Review renames by
declaration, not text substitution. Check overrides, friends, dependent templates,
aggregate designators and platform-specific consumers. Compile affected targets
with compatible BMIs. Keep the `Star` namespace, `star.*` module names, standard
customization points, ABI names and SDK overrides. Do not rename Lua callbacks,
asset paths, widget IDs, wire or save keys, or externally selected tests as a
side effect of native cleanup.

### Ownership and values

- Use references for required borrows, optional reference wrappers for nullable
  borrows and spans for bounded ranges. Confine raw addresses to the ABI or
  standard-library operation requiring them. Compose owning containers.
- Never keep a borrow across destruction, mutation or reentry that can replace
  its owner. Reacquire it after callbacks, or retain an owning snapshot when a
  pass must observe its original membership. Avoid copies for synchronous reads.
- For an [entity turn](architecture.md#simulation-and-scheduling), register
  capabilities once and use the existing component as the source of truth.
  A slot borrow pins storage, not membership. After reentry, check the original
  registration before accessing its spatial node or publishing a result.
  Exercise removal, same-ID replacement and the next successful turn.
- Use `query_type<T>` for capabilities and `as_ref`/`convert_ref` for borrows.
  `as`/`convert` operate on owners. Preserve constness, adjusted aliases and the
  original owner on failed transfers. Type keys are process-local, not wire IDs.
- Preserve evaluation order, random draws, wrap behavior, ties, numeric precision
  and callback-visible side effects. Use fast-math-safe finite checks. Register
  pixel kernels with `star_image_math(...)` in the owning CMake directory.
- Keep wire tags, field order, widths and byte order stable. Distinguish input
  consumption from destination mutation; stage a complete read before replacing
  a value when failure must preserve the previous one.

### Errors and logging

Name checked results by operation or payload. Use `if (auto written = ...; !written)`
for status checks. Preserve the original failure, first-error order, committed
prefixes and recovery boundary. Add context before releasing the failing owner;
do not infer historical entities from a reused numeric ID.

Filter before formatting. Dispatch a diagnostic summary and its details together;
keep checked file and console output distinct from best-effort emergency reports.
GUI startup may repair missing output handles but must preserve redirects. Never
silently discard an infrastructure error as a recoverable script error.

## Threading and cancellation

Follow [runtime ownership](architecture.md#thread-ownership). A native thread
borrows its derived owner at a fixed address. Move the owner handle, not the
thread. A completed thread still needs joining before restart.

1. Keep the stop domain stable for the run. Request stop and wake waiters or
   shut down native I/O before waiting for completion.
2. Choose whether queued work is cancelled (`WorkerPool::stop`) or drained
   (`finish`). Do not join or drain a pool from its own jobs. Nested work must
   not wait on the same exhausted pool.
3. Join before destroying any borrowed state, including derived members.
   Consume a one-shot result once; a readiness check is not synchronization
   for concurrent moves or destruction. Retain the promise while borrowing its result.

Callbacks can reenter and unsubscribe. Do not equate disconnection with the
current callback having returned. Publish owned data across threads, and do not
mutate a published result without synchronization.

## JSON values and formatting

`Json` is immutable. Use `find`, `string_ref()`, `array_ref()` and `object_ref()`
for synchronous access through a live lvalue. Retain the corresponding owning
handle or range across callbacks that can replace the source. Converting to
`JsonArray` or `JsonObject` copies mutable containers. Use sized keys for embedded
NULs and numeric indices for arrays.

For symmetric codecs, `import star.json_schema;` and define `schema()` with
`json_fields::required`, `defaulted` or optional fields. Use `json.as<T>()` and
`json_encode` for the same wire representation. `read_into` commits in declaration
order; use a new value for all-or-nothing decoding. Keep asymmetric codecs explicit.
Preserve missing, null and empty distinctions, duplicate keys, comments and
numeric spellings where the format requires them.

Use `default_if_missing` when explicit null must reach the decoder, and
`if_present` when a missing key must leave the destination untouched.
`optional` writes null for an empty value; `optional_omit` leaves out the key.
Use `optional_read_only` for legacy inputs that must never be emitted.
Use `enum_codec<NAMES>()` for a fixed name table. Keep context-dependent
validation and version selection outside the schema. When composing flat
records, `encode_into` appends fields in order and rejects key collisions;
discard the partial output on failure. Reserve `encode_infallible` for records
whose writers all produce JSON directly.

For input-only configuration, use `json_read_schema` with `read_required`,
`read_optional`, `read_if_present`, `read_defaulted` or `read_default_if_missing`.
Use `member_path` for a flat key targeting a nested member. A decoder takes
the input value and optionally the context passed to `read_into`. Use
`checked_value<T>` for a custom check or `bounded_value(low, high)` for a
finite inclusive range. A default factory receives the partially populated
const object and optionally the context; it runs only when selected. Keep
resource reads inside `Assets::read_json` for provider and patch diagnostics.
Split groups around order-sensitive work; use `read_fields` for dynamic keys.

Prefer native codecs over equivalent `converted` pairs. A required key with
a nullable value is `required` on an optional member, not `optional`: the latter
also accepts an absent key. Test old input and canonical output separately;
a round trip alone can hide coordinated changes to both. Keep binary streams,
version dispatch and unknown-key passthrough explicit. Compare equivalent
schemas on pre-parsed input, separating allocation counts from timed runs.

Use `json_metadata::describe(schema, json_metadata::Notes{.key = "name",
.description = "Display name", .minLength = 1})` for optional tooling metadata.
`visit` enumerates fields in declaration order without constructing the owner.
Inspect `input`, `emission`, `Target`, `defaultKind`, and `fallback`; never
execute a computed default for documentation. `Target` describes the C++ side,
not necessarily the wire type. Enum readers expose `choices`, bounded readers
expose `low` and `high`. Notes describe constraints, converters and versions;
they do not validate input. Unknown or duplicate annotation keys and reversed
bounds fail during constant evaluation.

## Lua embedding

`LuaConverter<T>` works through `LuaStack` and `LuaStackValue`, including on
coroutines. Stack and string views borrow; use `own()` or an owning Lua handle
when retaining them. Request zero results for `void`, one for scalars, the tuple
arity for tuples and all results for `LuaVariadic`. Respect metamethods and
byte-length keys. Keep callbacks on the destination stack.

See [context retirement and module loading](architecture.md#assets-and-lua-lifetime)
before changing `require`, reload or shutdown. A reentrant `uninit` must not
remove bindings still needed by a running hook. Keep cleanup failures and the
earlier script diagnostic when both operations fail.

## Tests and documentation

Exercise the changed behavior and its callers using the [testing guide](testing.md).
Keep tests discoverable through their registrations rather than duplicating their
names and assertions in prose. Document new commands, constraints and behavior
where readers use them:

- [Build](building.md) and [release](releasing.md) for operator procedures;
  [architecture](architecture.md) for cross-system ownership and ordering.
- [Lua reference](lua/README.md) **and** [editor stubs](lua/stubs/README.md)
  for changed bindings. Check signatures, results and availability against
  the C++ registrations and converters.
- [JSON reference](json/README.md) for asset fields; [modding](modding.md) for
  migration, compatibility and troubleshooting.

Link to the authoritative configuration instead of maintaining a second version
list. Keep local implementation rationale near the code and historical results
in the relevant change or release, not in the current operating instructions.
