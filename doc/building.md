# Building and running Asterbound

[Project overview](../README.md) · [Testing](testing.md) · [Development](development.md) · [Packaging and releases](releasing.md)

Run from the repository root unless a step changes directories.

- **Build:** [Linux without Nix](#linux-without-nix), [Nix on Linux](#nix-on-linux),
  [macOS and Windows](#native-cmake-presets), [Windows cross-builds](#windows-cross-builds).
- **Run:** [Graphics and shaders](#graphics-requirements), [runtime paths and data import](#runtime-paths-and-data-import).
- **Options:** [C++ language mode](#c26-and-c23-comparison-builds),
  [stdexec](#optional-nvidiastdexec-execution-backend), [JSON and Workshop tools](#json-and-workshop-tools),
  [ThinLTO](#thinlto), [Steam and Discord](#steam-and-discord-sdks).

## Requirements

| Component | Requirement |
|---|---|
| Language | C++26 with named modules and `import std`; C++23 is available for comparison |
| Compiler | [xclang 23.1.7.1](https://github.com/clice-io/xclang/releases/tag/23.1.7.1), LLVM 23.1.7, bundled libc++; Nix uses the [official flake](https://github.com/clice-io/nix) |
| Build tools | CMake 3.28+, Ninja 1.11+ (native CI: CMake 4.5.2 and Ninja 1.13.2) |
| [Signed updater](releasing.md#publishing-signed-client-updates) | Go 1.25+ (CI: Go 1.27.5); not required to build the engine |
| Dependencies | Nix, or vcpkg with this repository's overlay ports/triplets |
| Game assets | `packed.pak` from an owned Starbound installation; never redistributed |

GCC, Apple Clang and MSVC builds are unsupported. Windows uses MinGW. Dependencies must use the same C++ runtime; all configurations use static mimalloc with `MI_OVERRIDE=OFF` and must not mix allocator heaps.

Use the [vcpkg manifest](../source/vcpkg.json) or [Nix dependencies](../nix/dependencies.nix).
Keep C++ dependencies on the same xclang/libc++ runtime. `BUILD_TESTING=ON`
requires the [matching static GoogleTest build](../cmake/dependencies/GTestBuildProfile.cmake).
For headless builds use `-DSTAR_BUILD_GUI=OFF`. Desktop builds need libcurl 8.8+
with TLS and IDN support for update checks and Lua HTTP, Vulkan headers and loader,
VMA, shaderc, Vulkan-enabled SDL and ImGui's Vulkan backend.
On Windows update `SDL3.dll` alongside the executable.

Both build routes use the [pinned Lua sources](../cmake/dependencies/lua.json)
and [project patch](../cmake/patches/lua-asterbound.patch). Native builds
need Git unless using prepatched sources. For offline builds provide
`FETCHCONTENT_SOURCE_DIR_STAR_LUA` with `lua.h` and the C sources directly at
its root, and set `FETCHCONTENT_FULLY_DISCONNECTED=ON`.

### C++26 and C++23 comparison builds

C++26 is the default. Use separate build and runtime directories for C++23
and C++26; never reuse BMIs between them. Neither mode enables stdexec.

For a fast check with the pinned `XCLANG_ROOT` and native SDK, run from the
repository root, without vcpkg, Lua, GoogleTest or game assets:

```sh
cmake -S source -B build/check26 -G Ninja --toolchain "$PWD/triplets/toolchain.cmake" \
  -DSTAR_TOOLCHAIN_CHECK_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/check26
ctest --test-dir build/check26 --no-tests=error -V
```

Use `build/check23` and `-DSTAR_CXX_STANDARD=23` for the baseline. In
`nix develop`, omit `--toolchain` and its argument to use the shell's native
compiler and scanner wrappers. The manual [C++ toolchain matrix](../.github/workflows/toolchain.yml)
runs both modes on Linux x64/ARM64, Windows x64 and macOS ARM64. It checks
module import, linking, cancellation and resource accounting, not a complete
client build. Its sender and SIMD results refer to the standard library, not
the optional NVIDIA/stdexec adapter or Clang vector extensions.

### Optional NVIDIA/stdexec execution backend

Set `-DSTAR_ENABLE_STDEXEC=ON -DSTAR_STDEXEC_ROOT=/absolute/path/to/stdexec`
with an unmodified LF checkout of NVIDIA/stdexec v0.11.0
(`fc5937a544db908edbde37c9aa67b8d308e6a788`). This works independently of the
language mode. No dependency is downloaded, and the default build uses the
direct batch path.

See [simulation scheduling](architecture.md#simulation-and-scheduling) for
ownership and [testing](testing.md#choosing-a-workload) for differential checks.

## Linux without Nix

This is the native build route for conventional Linux distributions; it does not
require Nix. Ubuntu 24.04 is the CI baseline on x86_64 and ARM64. Other
distributions need equivalent development packages and the requirements above;
their package names and runtime compatibility may differ.

### System dependencies

On Ubuntu 24.04, install the bootstrap tools and native libraries used by the
[Linux CI job](../.github/workflows/build.yml):

```sh
sudo apt-get update
sudo apt-get install -y build-essential git curl zip unzip tar python3 cmake ninja-build \
  libc6-dev pkgconf libasound2-dev libpulse-dev \
  libaudio-dev libjack-dev libsndio-dev libx11-dev libxext-dev \
  libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
  libxkbcommon-dev libdbus-1-dev libibus-1.0-dev libudev-dev libpipewire-0.3-dev \
  libwayland-dev libdecor-0-dev liburing-dev '^libxcb.*-dev' libx11-xcb-dev \
  libxrender-dev libxkbcommon-x11-dev autoconf autoconf-archive automake \
  libtool libltdl-dev patchelf zstd
```

The system compiler supplied by `build-essential` is for dependency bootstrap;
the engine itself must use the pinned xclang toolchain, not GCC.

### Configure, build and test

From the Asterbound repository root, bootstrap vcpkg outside the source tree.
If you already have a bootstrapped checkout, set `VCPKG_ROOT` to it and skip the
clone/bootstrap commands:

```sh
export VCPKG_ROOT="$HOME/vcpkg"
git clone https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT"
"$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics

export VCPKG_MAX_CONCURRENCY=4
cmake -DXCLANG_INSTALL_DIR="$PWD/build/compiler-sdk" -P scripts/ci/install-xclang.cmake
export XCLANG_ROOT="$PWD/build/compiler-sdk/xclang"
cd source
cmake --preset linux-release
cmake --build --preset linux-release --parallel 4
ctest --preset linux-release
cd ..
```

On ARM64, replace `linux-release` in all three commands with
`linux-arm-release`. Adjust both concurrency settings for available memory.
The presets select the repository's vcpkg overlays/triplets and run asset-free
tests; see [asset-backed tests](testing.md#native-ctest-suites) for owned assets.

The compiler installer downloads the pinned xclang release; configuration
downloads/builds vcpkg dependencies and Lua. First builds require network access.
Outputs go to `dist/`, but this alone is not a runnable installation:
follow [packaging](releasing.md#assemble-a-distribution) to assemble the distribution,
then add your owned `packed.pak`. `ASTERBOUND_ASSETS` configures the Nix launcher,
not a bare native executable.

## Nix on Linux

### NixOS

Use the flake rather than the host-package/vcpkg instructions above. On NixOS,
add this setting to your existing system configuration if the features are not
already enabled, and rebuild that configuration using your normal workflow:

```nix
nix.settings.experimental-features = [ "nix-command" "flakes" ];
```

Alternatively, enable them for one invocation without changing the system:

```sh
nix --extra-experimental-features 'nix-command flakes' build
```

The commands below work on NixOS and on other Linux distributions with Nix
installed. They do not require `nixos-rebuild`, a system package installation or
an independently installed xclang/vcpkg toolchain.

### Build and run

Supports x86_64 and ARM64:

```sh
nix build
ASTERBOUND_ASSETS=/path/to/Starbound/assets ./result/bin/asterbound
```

`ASTERBOUND_ASSETS` points to a directory containing the owned `packed.pak`, not to the file itself. Bundled Asterbound resources are supplied separately by the package.

| Output | Purpose |
|---|---|
| `.#default` / `.#asterbound` | Client, server, asset tools and JSON editor; Steam and Workshop uploader on x86_64 |
| `.#server` | Headless server without GUI/vendor SDK dependencies |
| `.#import-openstarbound` | Standalone [OpenStarbound data importer](#import-openstarbound-data) |
| `.#full` | Default distribution with Steam required; x86_64 only |
| `.#tests` | The default distribution plus asset-free test executables |
| `.#full-tests` | `.#full` plus test executables; x86_64 only |
| `.#asserts` | Engine assertions enabled |
| `.#sanitized` | ASan/UBSan instrumentation |
| `.#tsan` | Headless ThreadSanitizer build with instrumented mimalloc and concurrency checks |
| `.#copyprof-compiler` | Independent Clang 24 snapshot with CopyProf, module scanner and the pinned xclang libc++ SDK; x86_64 Linux only |
| `.#copyprof` | [Copy profiling](testing.md#copyprof) client, server, tools and tests; x86_64 Linux only |
| `.#benchmarks` / `.#benchmarks-gui` | Opt-in benchmark targets |

Discord is disabled in all default variants. ARM64's default package is SDK-free. See the [testing guide](testing.md) for asset-backed runners and benchmark usage.

Nix and vcpkg builds use RE2's built-in Unicode tables. In asset ignore rules and text box
patterns, use `\p{Han}` rather than ICU-only forms such as `\p{Script=Han}`.

Build variants into different result links when retaining more than one:

```sh
nix build .#server -o result-server
ASTERBOUND_ASSETS=/path/to/Starbound/assets ./result-server/bin/asterbound_server
```

Use `nix develop` for the default development environment. Development shells include the test build inputs even though `nix build` defaults to the runtime-only package; use `nix build .#tests` when the test executables are required. Limit `--cores` and `--max-jobs` to suit the machine; ThinLTO can use additional memory during linking.

## JSON and Workshop tools

`json_tool` is a console program in every build, including `STAR_BUILD_GUI=OFF`
and the Nix server package. It reads files, `-j` literals or standard input
without a display. For example:

```sh
json_tool --get /tags example.object
json_tool -i --set /tags '["furniture"]' --after objectName example.object
```

`json_tool --edit /tags --input csv example.object` starts `json_editor`
beside the actual CLI executable. Install both together for interactive editing
(`.#default` on Nix). Without the editor, `--edit` exits with an error and does
not write files. The other commands only need the `json_tool` target.

`STAR_BUILD_GUI=ON` builds `json_editor`. Enabling
`STAR_ENABLE_STEAM_INTEGRATION=ON` in the same build also provides
`mod_uploader` for Steam Workshop. Both run without game assets, using SDL3,
Dear ImGui and the same Vulkan 1.3 renderer as the client. For additional
glyphs set `ASTERBOUND_TOOL_FONT` to a local TrueType or OpenType font.
Use `mod_uploader --offline /path/to/mod` to edit local files without starting
Steam or publishing anything. To build the tools and CLI on x86_64 Linux:

```sh
nix develop -c cmake -S source -B build/tools -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSTAR_BUILD_GUI=ON \
  -DSTAR_ENABLE_STEAM_INTEGRATION=ON -DSTAR_ENABLE_DISCORD_INTEGRATION=OFF \
  -DSTEAM_API_INCLUDE_DIR="$PWD/lib/linux/include" \
  -DSTEAM_API_LIBRARY="$PWD/lib/linux/libsteam_api.so"
nix develop -c cmake --build build/tools --target json_tool json_editor mod_uploader --parallel 4
```

Do not run competing builds against the same `dist/`.

## Graphics requirements

Start `asterbound` without a renderer selector. The client uses Vulkan only;
remove `-renderer` from existing launch commands. There is no OpenGL fallback.
The client requires a Vulkan 1.3-capable driver with dynamic rendering; the
loader alone is not a driver. On Linux use SDL's X11 or Wayland window driver,
not direct KMSDRM. On macOS the standalone package requires an external Vulkan
loader and a compatible implementation such as MoltenVK.

### Fullscreen recovery

Graphics settings list the current display's exclusive fullscreen resolutions.
If a saved fullscreen mode is unavailable at startup (for example after unplugging
a monitor), the client tries the desktop resolution, then a borderless window,
then an 800×600 window. The working mode is saved automatically. A rejected
**Apply** or in-game **F11** switch restores the previous mode when possible
and shows a notice. Use **Borderless** if the display offers no exclusive modes.

### Output color and HDR10

Graphics settings stage output mode, scene exposure, HDR paper white and peak
luminance until **Apply**. **Back** discards those pending changes. A rejected
output change leaves the previous output usable and shows the backend error in
the menu; an explicit unsupported HDR10 request never silently selects SDR.

| Configuration key | Default | Meaning / accepted range |
|---|---|---|
| `renderOutput` | `"legacy"` | `"legacy"` preserves existing colors; `"sdr"` enables linear-scene tone mapping to SDR; `"hdr10"` requests real HDR10 output |
| `renderExposure` | `0` | Scene exposure in EV, finite `-10` to `10`; ordinary UI is unaffected |
| `hdrPaperWhite` | `203` | Diffuse reference white and UI brightness, finite `80` to `500` nits |
| `hdrPeakLuminance` | `1000` | Output peak, finite and at least paper white, at most `10000` nits |

HDR10 additionally requires the window surface to advertise an HDR10
ST2084 10-bit format and colorspace. Enable HDR in the operating system/display
configuration where supported; the game does not change desktop color modes.
Software-GPU validation does not establish physical monitor HDR support.

The existing `hdr` boolean, now labelled **Float scene buffer**, only controls
legacy floating-point scene storage. It is not a display HDR switch, and its
existing behavior and default remain unchanged. New SDR/HDR10 output modes
require floating-point scene storage regardless of that legacy checkbox.
[Material optics and water](enhanced-lighting-shader.md) are independent settings.

### Effect shader variants

`effectShadersVulkan` is the only executable shader map. The client compiles
its vertex and fragment sources to SPIR-V through shaderc at startup and on
asset reload. Existing Vulkan variants keep their names, paths and bindings.
There is no automatic OpenGL translation. If an effect is incompatible, the
client restores essential effects from `asterbound_base` (including their
configuration, stages and included libraries). It skips an incompatible
post-process layer and subsequent layers that need its missing framebuffer
outputs. Independent layers still run. Layer names and saved group preferences
are retained; reloading assets retries the effects. The title screen indicates
compatibility mode and the log identifies the affected assets and providers.

Set `"strictShaderCompatibility": true` in `starbound.config` before starting
the client to fail on the first incompatible effect instead. Device errors,
allocation failures and failures loading the bundled fallback are always fatal.

The bundled world and interface effects retain `effectShaders` paths **only
as migration metadata**. The files at those retired paths are not shipped.
If a mod supplies one of them (or inline source), `vulkanLegacySourceGuard`
checks its final source against the recorded FNV-1a-64 fingerprint, treating
CRLF as LF. A mismatch triggers the same compatibility policy as a missing
Vulkan variant. A dual-format mod that changes a guarded stage
must supply its matching Vulkan variant and update the guard.

Vulkan variant sources use GLSL 450. The engine supplies uniform and sampler
declarations from the effect configuration; variant sources must not redeclare
them. The shared interface includes typed effect parameters, effect textures and
`lightMap`. Vertex inputs
are location 0 position, location 1 UV, location 2 normalized RGBA8 color and
location 3 integer flags. Preserve these interfaces when authoring variants.
See [post-processing contracts](enhanced-lighting-shader.md#optional-vulkan-post-processing-contracts).

For axis-aligned sprites, guard standard vertex inputs with `#ifndef STAR_QUAD_INSTANCE`
and opt in with `// @asterbound:quad-instance-v1` in the fragment stage only
when the shader uses the standard transform and texture slots and does not rely
on primitive or instance IDs. Unmarked pairs keep the triangle path.

## Runtime paths and data import

### Nix paths

The launcher creates a writable runtime under `$XDG_DATA_HOME/asterbound`, falling back to `~/.local/share/asterbound`.

| Environment variable | Default |
|---|---|
| `ASTERBOUND_RUNTIME_DIR` | The runtime root above |
| `ASTERBOUND_ASSETS` | `<runtime>/assets` |
| `ASTERBOUND_MODS` | `<runtime>/mods` |
| `ASTERBOUND_STORAGE` | `<runtime>/storage` |
| `ASTERBOUND_LOGS` | `<runtime>/logs` |

The launcher writes `<runtime>/sbinit.config`. An explicit `-bootconfig` bypasses
this generated path configuration. Old `OPENSTARBOUND_*` variables are not aliases.

### Configuration and logs

Use single-dash options such as `-version`, `-help` and `-bootconfig <path>`.
A parameter consumes the next token even if it looks like a switch. Otherwise
a standalone `--` ends option recognition.

Use `-runtimeconfig <path>` to override the runtime configuration file for this launch. The path is relative to `storageDirectory`, not the working directory or the location of `sbinit.config`. If omitted, the executable keeps its usual default (normally `starbound.config` for the client).

The boot setting `logFileSizeLimit` limits each active log to 33554432 bytes (32 MiB) by default; `0` disables size-based rotation. Rotation happens before a record would exceed the limit, except that a single oversized record is kept whole and rotated before the following record. Startup and size-based rotation share the same `logFileBackups` backup set (default 10). Backups use `logDirectory` when configured, or `<storageDirectory>/logs` otherwise; setting `logFileBackups` to `0` discards old contents on rotation.

`workerPoolSize`, `referenceImagePixelBudget` (both under `assetsSettings`), `logFileBackups` and `logFileSizeLimit` require nonnegative whole numbers that fit their target types. Zero is valid; fractional counts are rejected, not rounded. `assetTimeToLive`, `referenceImageTimeToLive` and `audioDecompressLimit` accept fractional seconds within the finite `float` range. Omitting `assetDirectories` or `assetSources` means an empty list; an explicit `null` is not a list.

**Asset reload and cache budgets** (`assetsSettings` in `sbinit.config`):

- `incrementalDiscovery` defaults to `true`. Linux and Windows can use local filesystem notifications to avoid rereading unaffected loose files. Set it to `false` on unreliable or network filesystems. A full reload always recaptures loose bytes.
- `autoReload` defaults to `false`. Enable it for mod development to validate and publish batches of edits in the background. Missing watch support requires manual reload. A failed edit leaves the previous content active. Keep logs, storage and build output outside watched directories.
- `budget` accepts optional whole-byte retention targets: `rawBytes` and `jsonBytes` (128 MiB each), `imageBytes` and `textureBytes` (512 MiB each), `audioBytes` and `atlasBytes` (256 MiB each), `fontBytes` and `glyphBytes` (64 MiB each). Zero asks the cache to discard eligible entries. Frozen sources, active users, retained snapshots and GPU work in flight can exceed these targets. Texture and glyph payloads may occupy atlas pages; do not add their counters to atlas bytes to estimate VRAM. `budget.retirePerFrame` is a positive integer (default 128).
- JSON selectors share the patched document's cache entry. Preloading a selector validates it and retains the document. When live or preloaded documents exhaust `jsonBytes`, up to one quarter of that target stays available for reusable documents so routine lookups need not rebuild them every cleanup. Set `jsonBytes` to `0` to disable this allowance.

### Import OpenStarbound data

The importer is a separate Nix package. You can run it without building the game.
Stop both games and servers, keep a backup, then copy into an absent or completely empty target:

```sh
nix run .#import-openstarbound -- \
  "$HOME/.local/share/openstarbound" "$HOME/.local/share/asterbound"
```

The target argument is optional and defaults to the Asterbound runtime root. The tool:

- Copies `assets/`, `mods/` and `storage/`, including user configuration in storage, without modifying the source.
- Copies linked files as independent data; it does not share writable saves.
- Excludes `sbinit.config`, logs and log rotations.
- Refuses populated targets, same/nested source and target paths, and directory-link cycles.
- Leaves a partial target after a failed copy rather than automatically deleting data.

Move old bundled `opensb.pak` / `opensb-compat.pak` files or corresponding resource directories out of scanned asset directories before launch. Their old metadata identities do not replace the new Asterbound sources and can cause duplicate patches. Keep the owned `packed.pak` and your local content; migrate Mod dependencies as described in [resource names and Mod compatibility](modding.md#bundled-mod-compatibility).

### Portable distributions and manual builds

Install into a separate directory and explicitly copy the saves/mods you want to import. A built executable alone is not an assembled distribution: it still needs assets, a boot configuration and any enabled vendor runtimes. Do not point two running installations at the same writable storage.

## Native CMake presets

Bootstrap [vcpkg](https://github.com/microsoft/vcpkg#quick-start) outside this repository, set `VCPKG_ROOT`, and retain the repository's overlay ports/triplets.

| Platform | Preset | Additional requirements |
|---|---|---|
| Linux x86_64 | `linux-release` | Native C SDK (`libc6-dev`) and packages listed in [CI](../.github/workflows/build.yml) |
| Linux ARM64 | `linux-arm-release` | Same; Steam/Discord disabled |
| Windows x64 | `windows-release` | MSYS2 UCRT64 `make`; set `MSYS2_ROOT` and add `ucrt64/bin` to `PATH` |
| macOS Apple Silicon | `macos-arm-release` | Xcode Command Line Tools, macOS 14-capable SDK, Homebrew `autoconf autoconf-archive automake libtool zstd` |

### macOS

Export `SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"` and use `macos-arm-release`:

```sh
export VCPKG_ROOT=/absolute/path/to/vcpkg
export VCPKG_MAX_CONCURRENCY=16
cmake -DXCLANG_INSTALL_DIR="$PWD/build/compiler-sdk" -P scripts/ci/install-xclang.cmake
export XCLANG_ROOT="$PWD/build/compiler-sdk/xclang"
cd source
cmake --preset macos-arm-release
cmake --build --preset macos-arm-release --parallel 16
ctest --preset macos-arm-release
```

### Windows PowerShell

With `VCPKG_ROOT` and `MSYS2_ROOT` configured:

```powershell
$env:VCPKG_MAX_CONCURRENCY = "16"
cmake "-DXCLANG_INSTALL_DIR=$PWD/build/compiler-sdk" -P scripts/ci/install-xclang.cmake
$env:XCLANG_ROOT = "$PWD/build/compiler-sdk/xclang"
cd source
cmake --preset windows-release
cmake --build --preset windows-release --parallel 16
ctest --preset windows-release
```

Both examples run asset-free tests through the preset. Run [asset-backed tests](testing.md#native-ctest-suites) separately. Adjust concurrency for available memory.

## Continuous integration

The [Build workflow](../.github/workflows/build.yml) and [native build action](../.github/actions/native-build/action.yml)
define the platform matrix, tool pins and artifacts. Linux CI targets Ubuntu
24.04/glibc 2.39, not glibc 2.17. See [test selection](testing.md#native-ctest-suites)
and the separate [sanitizer workflow](../.github/workflows/sanitized.yml).

For build failures inspect `Build-Diagnostics-<preset>` and the CTest logs.
For cache misses check the [cache report](../scripts/ci/cache-report.py) and
matched restore key; a prefix restore is not an exact hit. Never reuse a build
tree across SDKs or compilers. See [packaging and releases](releasing.md) for
assembly, version synchronization and publication.

## ThinLTO

ThinLTO defaults to ON for `Release`, `RelWithDebInfo`, `RelWithAsserts` and `MinSizeRel`; Debug is unchanged. CMake checks C/C++ IPO support and uses xclang's `-flto=thin` with matching LLVM archive tools for project targets, including `std` modules and Lua. Prebuilt dependencies are not rebuilt with LTO.

Pass `-DSTAR_ENABLE_THINLTO=OFF` at configure time to disable it. Changing the option rebuilds affected objects and libraries. Linking needs more time and memory; performance gains depend on workload.

For memory-constrained Ninja builds, set `-DSTAR_LINK_JOBS=1`. A single link
can still use multiple backend threads. Enable persistent caching with
`-DSTAR_THINLTO_CACHE_DIR=/absolute/cache/path`; `STAR_THINLTO_CACHE_SIZE`
accepts an LLVM `k`, `m` or `g` suffix (default `512m`). This is a pruning
target, not a memory limit. Targets without IPO do not receive cache flags.

## GitHub Actions cache maintenance

After a default-branch Build, **Native cache maintenance** keeps the two newest
nonempty sccache and ThinLTO snapshots per platform, preset, toolchain, SDK and
cache version when the run saved a new snapshot. The daily sweep (02:41 UTC)
also catches missed cleanups and removes default-branch caches after:

- 5 days without access for vcpkg and the ASan/UBSan and TSan Nix stores.
- 3 days without access for older xclang releases or superseded native SDKs
  and compiler revisions. SDK and revision changes require a newer nonempty
  save in the same cache family, target and cache version after the old
  namespace was last used.

Closing a PR clears only its merge-ref caches. The daily sweep also checks
for closed PRs; open PRs and other branches are left alone.

To preview the sweep, open **Actions → Native cache maintenance → Run workflow**
on the default branch. Leave `dry_run` checked to see candidates in the log
and totals in the job summary. Uncheck it to apply a fresh plan.

## Steam and Discord SDKs

| Integration | Dependency | Default |
|---|---|---|
| Steam | Steamworks SDK 1.65(a), [mirror commit `df2baab`](https://github.com/rlabrecque/SteamworksSDK/commit/df2baabf574a738ef1ea90a7e89339107fc0a279) | Enabled for the default x86_64 Nix package and supported native presets |
| Discord | [Game SDK 3.2.1](https://dl-game-sdk.discordapp.net/3.2.1/discord_game_sdk.zip), with local portability fixes | Disabled; requires your own application registration |

Valve's [official SDK download](https://partner.steamgames.com/doc/sdk) requires a Steamworks account; the mirror normalizes text line endings. All three desktop platforms use matching headers/libraries. Steam statistics use the preloaded cache; SDK 1.61 removed `RequestCurrentStats`.
Enable an SDK only when its build headers and matching native library are
available. A disabled integration does not require its SDK to configure.

Keep Steam running and use an account owning Starbound. The Nix client launcher defaults `SteamAppId` to Starbound's `211820` without overriding a nonempty supplied value or changing the working directory. Do not invent a new Steam ID for a product rename.

Steam **View Game Info** shows the menu or `discord.activityDetails` (normally
character and world), plus player counts when available. This does not require
Discord, change the inline friends-list status or enable joining.

### Enabling Discord

Official CI clients enable Discord on Windows x64, Linux x86_64 and macOS ARM64 using the repository Actions **variable** `DISCORD_APPLICATION_ID`. Forks can set this public application ID to their own registration or leave it unset to build without Discord. Linux ARM64 has no matching Game SDK and remains disabled. Local preset and Nix defaults are unchanged.

Append both options to the native `cmake --preset` configure command, replacing
the ID with your registered application ID:

```sh
cmake --preset linux-release -DSTAR_ENABLE_DISCORD_INTEGRATION=ON \
  -DSTAR_DISCORD_APPLICATION_ID="$DISCORD_APPLICATION_ID"
```

Run this from `source/` after setting `DISCORD_APPLICATION_ID`. A Nix package
override uses `discordSupport = true; discordApplicationId = "<your-registered-id>";`.
The ID must be a positive decimal string fitting an int64. Registering the
application and configuring its presence assets are external steps.

Discord has [archived Game SDK](https://docs.discord.com/developers/developer-tools/game-sdk). This integration retains presence, invitations and lobbies rather than migrating to Social SDK:

- Presence does not require a fetched Discord user.
- Quitting Discord while playing disables Discord features for the rest of that game session. Discord peers disconnect, but single-player, Steam and direct-IP games continue. Restart the game with Discord running to restore the integration.
- Unsupported `CREATE_LOBBY` disables Discord lobby networking for that session; presence, Steam networking and direct-IP connections remain separate. No repeated lobby-creation attempts occur on later world joins.
- `UpdateActivity` failures are warnings. Unchanged failed activities are not retried each frame; later changed activities can publish. Lobby/network and logging failures retain their checked error boundaries.

GUI builds with tests enabled run `discord_lobby_tests` against an in-process Discord fixture, even without a registered application or the native SDK. These tests do not prove that overlays, invitations or multiplayer work on every platform.

## Windows cross-builds

From Linux, enter `nix develop .#full` and export the native compiler root before running the compiler installer from the native-build instructions:

```sh
export OSB_NATIVE_COMPILER_ROOT="$(dirname "$(dirname "$(command -v clang)")")"
```

Use `windows-cross` with the same vcpkg/bootstrap steps. Tests require Wine 11+ and `-DCMAKE_CROSSCOMPILING_EMULATOR=wine`, or a native Windows runner. macOS cross-builds remain unverified and require an authorized Apple SDK.
