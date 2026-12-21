# Building and running Asterbound

[Project overview](../README.md) · [Tests and benchmarks](testing.md) · [Development guide](development.md)

Run commands from the repository root unless a step changes directories.

- [Requirements](#requirements)
- [Linux without Nix](#linux-without-nix)
- [Nix on Linux](#nix-on-linux)
- [Graphics requirements](#graphics-requirements)
- [Runtime paths and data import](#runtime-paths-and-data-import)
- [Native CMake presets](#native-cmake-presets)
- [Packaging and version metadata](#packaging-and-version-metadata)
- [Continuous integration](#continuous-integration)
- [ThinLTO](#thinlto)
- [Steam and Discord SDKs](#steam-and-discord-sdks)
- [Windows cross-builds](#windows-cross-builds)

## Requirements

| Component | Requirement |
|---|---|
| Language | C++26 with named modules and `import std`; C++23 is available for comparison |
| Compiler | [xclang 23.1.7.1](https://github.com/clice-io/xclang/releases/tag/23.1.7.1), LLVM 23.1.7, bundled libc++; Nix uses the [official flake](https://github.com/clice-io/nix) |
| Build tools | CMake 3.28+, Ninja 1.11+ |
| Dependencies | Nix, or vcpkg with this repository's overlay ports/triplets |
| Game assets | `packed.pak` from an owned Starbound installation; never redistributed |

GCC, Apple Clang and MSVC builds are unsupported. Windows uses MinGW. Dependencies must use the same C++ runtime; all configurations use static mimalloc with `MI_OVERRIDE=OFF` and must not mix allocator heaps.

Engine PNG reads and writes use libspng 0.7.4 or newer. The pinned vcpkg
manifest supplies the `SPNG` CMake package, including `spng::spng_static` for
Windows; no libspng DLL is needed. Nix supplies the `spng` pkg-config module.
Qt's PNG support still uses its own libpng dependency.

Ogg audio uses the existing Vorbis decoder. CMake links the vcpkg target
`Vorbis::vorbisfile`, or the `vorbisfile` pkg-config module on Nix; the provider
supplies Ogg and the low-level Vorbis headers. Both dependency sets pin xxHash
0.8.3. A manual build needs its development headers and CMake config, not the
runtime library: the engine uses the inline implementation.
Client voice uses `Opus::opus` or the `opus` pkg-config module. SHA-256 and
Ed25519 use libsodium 1.0.21 or newer, discovered via vcpkg's
`unofficial-sodium::sodium` target or the versioned `libsodium` pkg-config check.

`BUILD_TESTING=ON` selects the vcpkg `tests` feature and requires a static
GoogleTest 1.17.0 built with the same xclang and libc++ as the test executables.
Both providers use [GTestBuildProfile.cmake](../cmake/dependencies/GTestBuildProfile.cmake)
to select C++23 and disable exceptions and RTTI. The Nix development shell
provides that build. `BUILD_TESTING=OFF` does not require GoogleTest.

Desktop GUI builds use Vulkan. They need headers/loader
version 1.3 or later, Vulkan Memory Allocator (VMA) 3.3 or newer, shaderc's C
compiler API, SDL's Vulkan window support, and ImGui 1.92.8's Vulkan backend.
VMA is compiled into the renderer; it has no separate runtime library. Nix and
the native vcpkg presets provide these dependencies through the GUI feature.
Installing the Vulkan loader alone does not enable Vulkan in an SDL build.
When updating an existing Windows installation, replace the rebuilt `SDL3.dll`
alongside the executable. `-DSTAR_BUILD_GUI=OFF` keeps Vulkan, VMA and shaderc out of a
headless build's dependency selection. Nix also rebuilds shaderc, glslang and
SPIRV-Tools with the same private xclang/libc++ closure as the engine; do not
substitute a distro shaderc or C++ archive linked against libstdc++.

Vulkan API structures are value-initialized before assigning `sType` and the
required fields, preserving zeroed optional fields without disabling
missing-field initializer diagnostics.

Optimized profiles retain fast scalar arithmetic through explicit Clang options
rather than a conflicting `-ffast-math` umbrella. macOS providers share full
complex arithmetic mode even with caller-selected math flags or Debug builds.
Image and color processing, light maps, and CPU raster preparation use
`star_image_math(...)` in their owning CMake directory: ordinary optimized
arithmetic without approximate division/functions, reassociation or implicit
multiply-add contraction. Register new pixel kernels there, including module
interfaces that define a kernel. This policy does not change the simulation
build flags, GPU feature requirements, or on-disk pixel formats.

Lua is fetched from the official [`lua/lua`](https://github.com/lua/lua) GitHub repository at the Lua 5.5.1 commit pinned by the [source URL and archive hash](../cmake/dependencies/lua.json), then receives the [project patch](../cmake/patches/lua-openstarbound.patch). Git is required unless using Nix or supplying prepatched Lua sources. Both CMake and Nix use the same lock and patch; prepatched source overrides must expose `lua.h` and the C sources directly at their root.

### C++26 and C++23 comparison builds

CMake, release presets and Nix packages build the engine and its standard
library module in C++26 mode by default. When upgrading, use a fresh build
tree without the former `STAR_EXPERIMENTAL_CXX26` flag. Keep separate build
and runtime directories for each mode; never reuse BMIs between them.
Language mode alone does not enable stdexec or require native standard-library
senders or SIMD.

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

World saves compose the encoder join and the IO writer using `let_value`.
All encoders retire before the writer can start. A failed or cancelled encode
skips the write; errors keep input order rather than worker completion order.

The sender backend covers CPU simulation batches including collision, motion,
world generation and parallel graph waves. It uses the same worker pool and
world budget. Both paths join before the caller publishes results, select the
first error in partition order and stop only unstarted partitions. This does
not enable native `std::execution` or move owner callbacks to workers.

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
  libtool libltdl-dev patchelf tarlz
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
follow [packaging](#packaging-and-version-metadata) to assemble the distribution,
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
| `.#default` / `.#asterbound` | Client, server and asset tools; Steam enabled on x86_64 |
| `.#server` | Headless server without GUI/vendor SDK dependencies |
| `.#full` | Steam and Qt tools; requires x86_64 |
| `.#tests` | The default distribution plus asset-free test executables |
| `.#full-tests` | Steam and Qt tools plus test executables; requires x86_64 |
| `.#asserts` | Engine assertions enabled |
| `.#sanitized` | ASan/UBSan instrumentation |
| `.#benchmarks` / `.#benchmarks-gui` | Opt-in benchmark targets |

Discord is disabled in all default variants. ARM64's default package is SDK-free. See the [testing guide](testing.md) for asset-backed runners and benchmark usage.

The Nix dependency overlay updates Abseil's captured-`this` annotations and RE2's
mutex calls for the pinned compiler/API without disabling their diagnostics.
Sanitized mimalloc uses an optimized, assertion-enabled `RelWithAsserts` profile
with ASan tracking and its existing allocator checks retained. Unused upstream
cpptrace demonstration executables are excluded from the default build; its
integration and unit tests remain enabled.
Known unsupported Nix-hook CMake variables are omitted before configuration;
unsetting them with `-U` still leaves CMake's unused-command-line warning.
HTTP requests use libcurl directly, including its IDN support for host approval.
The fixed-registry vcpkg overlays omit obsolete SDL console variables and
PCRE2's unused MSVC runtime option for our GNU ABI.
They retain the registry's versions, source hashes and other build/install steps.
Vulkan Loader's X11/Wayland/DirectFB WSI options are omitted on Windows and Apple
targets, whose platform backends do not consume those CMake options.
Its acquired host Python is added to `PATH` for code-generation branches instead
of passing an unused `Python3_EXECUTABLE` option. Its MinGW COFF import archive
uses `vulkan-1.lib`, with matching CMake/pkg-config metadata and unchanged GNU
ABI and `vulkan-1.dll` runtime name; Windows package checks remain enabled.
liblzma's sandbox option is passed only when building its CLI tools. MinGW SDL
keeps its GNU ABI and DLL name, but installs its COFF import archive as `.lib`
so Windows package validation can inspect it. Native Windows CI uses a short
temporary vcpkg root to avoid Qt's build-path limit.

Build variants into different result links when retaining more than one:

```sh
nix build .#server -o result-server
ASTERBOUND_ASSETS=/path/to/Starbound/assets ./result-server/bin/asterbound_server
```

Use `nix develop` for the default development environment or `nix develop .#full` for Qt tools. Development shells include the test build inputs even though `nix build` defaults to the runtime-only package; use `nix build .#tests` when the test executables are required. Limit `--cores` and `--max-jobs` to suit the machine; ThinLTO can use additional memory during linking.

## Qt maintenance tools

`json_tool` and, with Steam enabled, `mod_uploader` use static Qt 6 Core,
Gui and Widgets. The client and server do not use Qt. The existing pins provide
Qt 6.11.0 through vcpkg's `qt-tools` feature and Qt 6.11.2 through Nix's
`.#full` variant; this migration does not update either dependency lock.

Qt and its static platform/image plugins must use the same xclang/libc++ as the
project. Do not substitute a system Qt or installer-built GCC/MSVC package.
vcpkg disables Qt's default features and selects Widgets, fonts and PNG/JPEG,
plus XCB/fontconfig on Linux. Linux tools retain the XCB backend (XWayland on a
Wayland desktop), not native Wayland. No QML, Core5Compat or Linguist is needed.
Nix also builds double-conversion with the project's static C++ runtime and
fixes the installed Qt host tools' C-library RPATHs, so `moc` does not need
`LD_LIBRARY_PATH`.

Native vcpkg builds compile and run Qt's host tools in the same build; do
not set `QT_HOST_PATH` for them. The triplets leave CMake's system selection
to xclang rather than forcing cross mode with vcpkg's platform name. In
`windows-cross`, xclang still targets Windows and vcpkg supplies the Linux
host Qt tools from the host triplet.
The `ports/qtbase` overlay retains the pinned recipe and adds the headers
that declare `getenv` in CPU detection and `std::free` in the XCB plugin.

Use a fresh directory when switching from Qt 5 to Qt 6:

```sh
nix develop .#full -c cmake -S source -B build/qt6 -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSTAR_BUILD_QT_TOOLS=ON \
  -DSTAR_ENABLE_STEAM_INTEGRATION=ON -DSTAR_ENABLE_DISCORD_INTEGRATION=OFF
nix develop .#full -c cmake --build build/qt6 --target json_tool mod_uploader --parallel 4
```

These commands still write executables to `dist/`; do not run competing build
trees against that directory. Keep `AUTOMOC` disabled: the uploader's
`StarSPlainTextEdit.cppm` is processed with `Qt6::moc -i`, and the generated file
is included by its module-aware implementation rather than compiled separately.

For migration validation, exercise `json_tool` without a display as well as
actual edit/save/error windows, PNG/JPEG previews and 100/150/200% scaling.
The uploader also needs a real Steam initialization check; a missing-Steam
error dialog is not proof of successful login or Workshop publication.
Inspect platform binaries for accidental dynamic Qt or another C++ runtime.
Windows/macOS need native validation in addition to Linux smoke checks.
Static Qt distribution obligations are described in [OPENSOURCE.md](OPENSOURCE.md).

## Graphics requirements

Start `asterbound` without a renderer selector. The client uses Vulkan only;
remove `-renderer` from existing launch commands. There is no OpenGL fallback.
The client requires a Vulkan 1.3-capable driver with dynamic rendering; the
loader alone is not a driver. On Linux use SDL's X11 or Wayland window driver,
not direct KMSDRM. On macOS the standalone package requires an external Vulkan
loader and a compatible implementation such as MoltenVK.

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

The launcher writes `<runtime>/sbinit.config`. An explicit `-bootconfig` bypasses this generated path configuration. The engine accepts single-dash long options, such as `-version`, `-help` and `-bootconfig`; old `OPENSTARBOUND_*` environment variables are not aliases.

Use `-runtimeconfig <path>` to override the runtime configuration file for this launch. The path is relative to `storageDirectory`, not the working directory or the location of `sbinit.config`. If omitted, the executable keeps its usual default (normally `starbound.config` for the client).

The boot setting `logFileSizeLimit` limits each active log to 33554432 bytes (32 MiB) by default; `0` disables size-based rotation. Rotation happens before a record would exceed the limit, except that a single oversized record is kept whole and rotated before the following record. Startup and size-based rotation share the same `logFileBackups` backup set (default 10). Backups use `logDirectory` when configured, or `<storageDirectory>/logs` otherwise; setting `logFileBackups` to `0` discards old contents on rotation.

`workerPoolSize`, `referenceImagePixelBudget` (both under `assetsSettings`), `logFileBackups` and `logFileSizeLimit` require nonnegative whole numbers that fit their target types. Zero is valid; fractional counts are rejected, not rounded. `assetTimeToLive`, `referenceImageTimeToLive` and `audioDecompressLimit` accept fractional seconds within the finite `float` range. Omitting `assetDirectories` or `assetSources` means an empty list; an explicit `null` is not a list.

**Asset reload and cache budgets** (`assetsSettings` in `sbinit.config`):

- `incrementalDiscovery` defaults to `true`. Linux and Windows can use local filesystem notifications to avoid rereading unaffected loose files. Set it to `false` on unreliable or network filesystems. A full reload always recaptures loose bytes.
- `autoReload` defaults to `false`. Enable it for mod development to validate and publish batches of edits in the background. Missing watch support requires manual reload. A failed edit leaves the previous content active. Keep logs, storage and build output outside watched directories.
- `budget` accepts optional whole-byte retention targets: `rawBytes` and `jsonBytes` (128 MiB each), `imageBytes` and `textureBytes` (512 MiB each), `audioBytes` and `atlasBytes` (256 MiB each), `fontBytes` and `glyphBytes` (64 MiB each). Zero asks the cache to discard eligible entries. Frozen sources, active users, retained snapshots and GPU work in flight can exceed these targets. Texture and glyph payloads may occupy atlas pages; do not add their counters to atlas bytes to estimate VRAM. `budget.retirePerFrame` is a positive integer (default 128).
- JSON selectors share the patched document's cache entry. Preloading a selector validates it and retains the document. When live or preloaded documents exhaust `jsonBytes`, up to one quarter of that target stays available for reusable documents so routine lookups need not rebuild them every cleanup. Set `jsonBytes` to `0` to disable this allowance.

### Import OpenStarbound data

Stop both games and servers, keep a backup, then copy into an absent or completely empty target:

```sh
./result/bin/asterbound-import-openstarbound \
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
| macOS Apple Silicon | `macos-arm-release` | Xcode Command Line Tools, macOS 14-capable SDK, Homebrew `autoconf autoconf-archive automake libtool tarlz` |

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

Native Linux uses the host C SDK and xclang's static C++ runtime. CI targets Ubuntu 24.04/glibc 2.39, **not** glibc 2.17. Offline builds can set `FETCHCONTENT_SOURCE_DIR_STAR_LUA` to prepatched sources containing `lua.h` and C sources at their root, with `FETCHCONTENT_FULLY_DISCONNECTED=ON`.

## Packaging and version metadata

Binaries go to `dist/`: `asterbound`, `asterbound_server` and enabled tools (`.exe` on Windows). Assemble the distribution with the platform's [Linux](../scripts/ci/linux/assemble.sh), [Windows](../scripts/ci/windows/assemble.bat) or [macOS](../scripts/ci/macos/assemble.sh) script. Commercial `packed.pak` is never included. macOS tests also require `libsteam_api.dylib` beside the executable.

Windows CI publishes `Asterbound-Windows-Client.zip`, `Asterbound-Windows-Server.zip` and an installer. ZIPs are created with CMake. Matching `asterbound.pdb` and `asterbound_server.pdb` files accompany their executables; keep them together for symbolized stack traces.

Root [`version.json`](../version.json) is the shared version source:

| Field | Contract |
|---|---|
| `version` | Four-part Asterbound product version; consumed by C++, Nix, Windows resources and the installer |
| `assetVersion` | Shared version of both bundled asset sources and packs; also the engine's required `asterbound_base` version |
| `starboundVersion` | Base-game compatibility identifier, not the product version |

A product-version change alone does not require a wire or asset-version change. See [protocol and resource compatibility](modding.md#asterbound-compatibility-identity).
Each product component is decimal, in `0..65535`, without leading zeros except
for `0` itself. `STAR_SOURCE_IDENTIFIER` overrides the Git revision; an archive
without either reports `unknown`. The source ID is display metadata, not a wire version.
In a checkout, an incremental build tracks the active Git revision, including
linked worktrees and packed refs. `STAR_ARCHITECTURE` overrides the target
architecture; otherwise cross-builds report the toolchain target, not the host.

Edit `assetVersion` only in `version.json`, then synchronize both checked-in `_metadata` files:

```sh
cmake -DASTERBOUND_SYNC_ASSET_VERSIONS=ON -P cmake/AsterboundVersion.cmake
```

The command preserves metadata comments and formatting. Both `assets/asterbound` (`asterbound_base`) and `assets/asterbound-compat` (`asterbound_compat`) use this asset release number. Asterbound's asset series starts at `0.1.0.0`, independent of the former upstream main and compatibility versions. Product and asset versions remain independently controlled.
Automatic synchronization refuses ambiguous `version` fields rather than rewriting
nested metadata. It accepts asset identifiers consisting of letters, digits, `.`, `_`,
`+` and `-`; metadata outside this patch format can be updated manually.

`cmake -P cmake/AsterboundVersion.cmake` checks without writing. CMake configuration, CI source checks and all platform assembly scripts reject stale metadata. Changing either metadata file also triggers a CMake reconfiguration. The runtime's strict main-asset version check remains enabled for `asterbound_base`; network versions are unchanged.

macOS maps `a.b.c.d` to short version `a.b.c`, build version `(a*100+b).c.d`, and the full version in `CFBundleGetInfoString`. Each original component must be in `0..99` and the folded first component positive; unsupported values fail packaging. See Apple's [short-version](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleshortversionstring) and [build-version](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleversion) requirements.

Linux validation is not proof of Windows/macOS native packaging or SDK interoperability; use each platform's runner for those checks.

### Publishing signed client updates

Self-update is opt-in at **packaging time**. The first installation must already contain the updater with your trusted Ed25519 public key. An older client cannot bootstrap trust from a file on the same release page. No private key belongs in Git, CI, release artifacts or the installed game.

1. On an offline signing machine, generate an Ed25519 key once and back it up securely. With OpenSSL and the Go toolchain specified by `scripts/updater/go.mod`:

   ```sh
   umask 077
   openssl genpkey -algorithm ED25519 -out /secure/release.pem
   openssl pkey -in /secure/release.pem -pubout -out /secure/release-public.pem
   go -C scripts/updater run ./cmd/release public-key /secure/release-public.pem
   ```

2. Set the repository **Actions variable** `ASTERBOUND_UPDATE_PUBLIC_KEY` to the printed 64 hex digits. Local native assembly uses the environment variable of the same name. Without it, normal distributions still build, but don't include a helper. Nix installations remain package-managed.
3. Build all release platforms at the version recorded in `version.json`. Retrieve the `Update-*` workflow artifacts from that exact commit. Unwrap the Actions artifact and retain the inner `Asterbound-update-*.zip` bytes. Windows has separate client-only and combined installer payloads; publish both. Do not sign an unreviewed PR or rebuild payloads from a user's installation.
4. Verify the build provenance and sign each ZIP offline. `sign` writes the adjacent `.zip.sig`: a raw Ed25519 signature of the ZIP's binary SHA-256 digest.

   ```sh
   go -C scripts/updater run ./cmd/release sign /secure/release.pem /absolute/path/to/Asterbound-update-linux-amd64.zip
   ```

5. Publish with the [manual release workflow](../.github/workflows/release.yml). The workflow verifies the five signatures with `ASTERBOUND_UPDATE_PUBLIC_KEY`; it never receives the private key. A key rotation still requires a transition payload signed by the old key. Clients that miss that transition need a trusted manual reinstall.

#### Run a stable release

Commit the intended versions and synchronized metadata to `main` first. Wait for a successful **Build** on that exact commit (push, or manual with **all** platforms enabled). Copy the numeric run ID from its Actions URL. **Publish release** publishes that build as-is: it does not bump versions or rebuild. If `main` moves before dispatch, use a full Build and signatures for the new head.

On a connected machine, `gh run download RUN_ID --pattern 'Update-*' --dir update-artifacts` retrieves the four wrappers from that Build and extracts the five ZIPs. Check the source commit before taking the ZIPs to the offline signer in steps 3–4. Return **only the five `.zip.sig` files** to a directory called `signatures/` on the connected machine. Convert them to the single public JSON input:

```sh
python3 -c 'import json,pathlib; print(json.dumps({f.stem: f.read_bytes().hex() for f in pathlib.Path("signatures").glob("*.zip.sig")}))' > signatures.json
```

In **Actions → Publish release → Run workflow**, select `main`, enter the four-part product version (no `v`), the Build run ID and the contents of `signatures.json`. Or, from the repository, for example:

```sh
gh workflow run release.yml --ref main -f version=0.1.5.2 -f build_run_id=123456789 -F signatures=@signatures.json
```

The job checks the build and artifact digests, verifies all signatures, uploads the distributions, update ZIPs, signatures and `SHA256SUMS` to a draft, then publishes it as **Latest** only after the complete remote inventory matches. A failed upload leaves the release unpublished. Use **Re-run failed jobs** on the same workflow run to resume its matching draft with the original commit and signatures. Do not upload, delete or replace draft assets concurrently. No PAT or signing secret is needed in Actions.

**Interrupted update:** If `.asterbound-update` remains in the installation root, do not delete it blindly or run another updater. Stop any running client, server and updater for that installation. Inspect `plan.json` and `old/`; preserve the backup until all runtime files are from the same release. If recovery is uncertain, extract a verified client distribution into a fresh directory and import user data separately.

## Continuous integration

The native [Build workflow](../.github/workflows/build.yml) retains Windows x64, Linux x86_64/ARM64 and macOS ARM64 coverage and all development/client/server/installer artifacts. Asset-free tests run before distribution compression. Fast source checks have a 10-minute deadline; native and sanitizer jobs have 120-minute deadlines. New push/PR runs cancel superseded runs for the same event and branch; manual dispatches remain independent. Branch names containing `/` are supported.

The shared [native build action](../.github/actions/native-build/action.yml) pins CMake 3.29.2, Ninja 1.13.2, xclang 23.1.7.1 and immutable third-party Action revisions. Lua download/hash/patch preflight runs before expensive dependency configuration and exports the same prepatched source tree to the engine.

The GitHub Lua source tree does not ship the release-only `lua.hpp` wrapper. C++ implementation, module-global-fragment and test consumers include the official `lua.h`, `lualib.h` and `lauxlib.h` under `extern "C"` directly. Download/patch preflight is not a substitute for compiling the actual `star.lua` consumers and running `core_tests`.

Caches are restored and saved separately. Completed vcpkg packages survive later configuration/build/test failures; changed cache inventories produce new immutable keys instead of trying to overwrite an existing key. Keys include the compiler, architecture, preset and actual SDK/runner image identity. The compiler cache also receives the SDK identity through `SCCACHE_C_CUSTOM_CACHE_BUSTER`.

The [native cache maintenance workflow](../.github/workflows/cache-maintenance.yml) retains the two newest compiler/ThinLTO snapshots per exact branch, cache version and SDK/compiler namespace, only after observing a nonempty save during a completed trusted default-branch Build run. It checks out the trusted default branch, never triggering-run artifacts or code. Only the maintenance job has `actions: write`; native build jobs remain read-only. Dependency, tool and Nix caches are outside this policy. The [retention CLI](../scripts/ci/prune-build-caches.py) defaults to dry-run; `--apply` is explicit, and the fast source checks exercise deletion boundaries through an isolated loopback REST fixture. Older inactive SDK namespaces still rely on GitHub's normal eviction; this policy is not a repository-wide quota guarantee.

CI uses sccache 0.17.0 for C/C++ objects and named-module BMI sidecars, with direct mode disabled. Native `clang-scan-deps` and linking remain outside the compiler cache. Windows compiler and ThinLTO caches each have a 2 GiB budget; Linux/macOS retain 512 MiB budgets. The Windows baseline retained only 473 compiler-cache entries for 1,065 compile requests (5 hits), while several individual ThinLTO links consumed 690–894 MB and exceeded the previous 512 MiB policy. Neither cache restores across SDK identities. Do not replace this with ccache or cache an entire build directory: standard-module support and SDK/BMI identity must be preserved.

`STAR_THINLTO_CACHE_SIZE` selects the linker cache byte budget with an LLVM `k`, `m` or `g` suffix (default `512m`; Windows CI uses `2g`). It does not enable caching without `STAR_THINLTO_CACHE_DIR` or change the existing optimized-config/consumer IPO guards. Local builds retain their existing defaults. Cache pruning is a target, not a hard memory limit; measure warm-run occupancy, hit rate and link timings before further sizing changes.

Windows builds sccache from the SHA-256-pinned v0.17.0 source archive using [the installer](../scripts/ci/install-sccache.py), Rust 1.90.0 and `cargo build --locked --no-default-features` (local disk cache only). The [narrow source patch](../scripts/ci/sccache-windows-clang-response.patch) addresses [upstream issue 2397](https://github.com/mozilla/sccache/issues/2397): expanding Ninja's response file can still produce a Windows Clang preprocessor/compile command beyond `CreateProcessW`'s 32,767 UTF-16-unit limit. Only detected GNU-driver Clang commands on Windows regenerate an oversized argument list as a temporary UTF-8 GNU-quoted response file, retained until the child finishes; cache hashing keeps the expanded arguments. GCC, clang-cl/MSVC, compiler discovery, dependency scanning and other platforms are unchanged. Linux/macOS retain the pinned official sccache Action.

The [feature patch](../scripts/ci/sccache-local-features.patch) gates cloud imports
and distributed Rust metadata with their existing Cargo features. Disk-only
builds do not retain those fields or allocate their distribution-only copies;
both source patches participate in the executable and object-cache identities.

The patched executable cache includes architecture, runner image and installer/patch hashes; Windows object-cache keys also include those source-build inputs. Before configuring dependencies, the [Windows runtime smoke](../scripts/ci/smoke-sccache-windows.py) compiles an incoming response file exceeding 32K with spaces, quotes, backslashes and non-ASCII arguments, runs the linked result, deletes/restores its object through a measured cache hit, and checks macro invalidation. Its private foreground server does not change the default daemon.

Configuration, build timings, Ninja logs, resource samples and sccache statistics are uploaded as `Build-Diagnostics-<preset>`; failed CTest runs also upload their logs and JUnit results. The profiler's `--sccache` mode starts a private foreground server so compiler children remain inside the measured process tree/Windows Job, collects statistics before flushing and stopping it, and cleans up owned processes on cancellation without stopping unrelated cache servers. Timing summaries report successful link/archive edges from that invocation, not failed links or additive wall time. Resource semantics are recorded alongside the measurements.

The [cache report](../scripts/ci/cache-report.py) also writes the Job Summary and `build/ci/cache-summary.md`: actual matched restore keys and inventories, sccache hits/misses/errors and occupancy, configure/build wall time, and completed link/archive busy time with overlapping intervals merged. A prefix restore legitimately reports `cache-hit=false`; `cache-matched-key` identifies the restored snapshot. Missing or partial diagnostics are labelled unavailable rather than replaced with zero. To validate cache efficiency, compare two clean builds of the same commit/compiler/SDK; a local fixture is not proof of Windows CI speedup.

The nightly [Sanitizers workflow](../.github/workflows/sanitized.yml) uses Nix 2.35.0 and a GitHub Actions-backed Nix store cache; no external Cachix account or new secret is required. Valid completed store paths can be saved after a failed build. Its 4 GiB GC setting is a target, not a hard quota for rooted closures. Nix, vcpkg, compiler and link caches share the repository's Actions cache quota; monitor eviction and restore/save costs after rollout.

Before saving the Nix store, `cache-state.py nix-snapshot --exclude-file ...` writes an explicit GNU tar exclusion list for unregistered top-level store locks. Registered outputs named `Cargo.lock` are preserved; other unreadable files remain errors. The save-only `TAR_OPTIONS` leaves cache path/version matching unchanged and neither deletes locks nor changes their ownership/permissions. Fast source checks run `scripts/ci/smoke-nix-cache.py` against real unreadable files and archive byte/mode checks as an unprivileged Linux user.

Linux/macOS `.tar.lz` distributions use tarlz level 3 without changing their contents or format. Measurements used identical existing Linux client/server inputs and four workers:

| tarlz level | Combined time, pass 1 | Combined time, pass 2 | Combined archive bytes |
|---|---:|---:|---:|
| 9 | 148.16 s | 163.38 s | 179,619,993 |
| 3 | 60.58 s | 84.29 s | 203,094,204 |

Level 3 trades 13.07% more archive bytes for shorter compression. Byte/mode/type/symlink round trips passed. These are local packaging measurements, not macOS or whole-CI speedup claims.

## ThinLTO

ThinLTO defaults to ON for `Release`, `RelWithDebInfo`, `RelWithAsserts` and `MinSizeRel`; Debug is unchanged. CMake checks C/C++ IPO support and uses xclang's `-flto=thin` with matching LLVM archive tools for project targets, including `std` modules and Lua. Prebuilt dependencies are not rebuilt with LTO.

Pass `-DSTAR_ENABLE_THINLTO=OFF` at configure time to disable it. Changing the option rebuilds affected objects and libraries. Linking needs more time and memory; performance gains depend on workload.

For CI-style link control, configure `-DSTAR_LINK_JOBS=1 -DSTAR_THINLTO_CACHE_DIR=/absolute/cache/path`. Both options are opt-in; ordinary local builds keep their previous scheduler and no persistent link cache. `STAR_LINK_JOBS` requires Ninja and a positive integer. CI conservatively starts with one simultaneous link/archive job because each ThinLTO link can use multiple backend threads; use the uploaded timings and memory reports before increasing it. Debug, ThinLTO-OFF builds and individual targets opting out of IPO do not receive ThinLTO cache flags.

A local two-executable ThinLTO fixture also compared link concurrency. These wall times include the profiling wrapper; RSS is a sampled process-tree sum, not an exact peak. The fixture supports starting conservatively, not a universal engine concurrency recommendation:

| Concurrent links | Cold-cache wall time | Warm-cache wall time | Cold-cache sampled RSS |
|---|---:|---:|---:|
| 1 | 4.98 s | 0.60 s | 297 MiB |
| 2 | 7.86 s | 0.61 s | 537 MiB |

## Steam and Discord SDKs

| Integration | Dependency | Default |
|---|---|---|
| Steam | Steamworks SDK 1.65(a), [mirror commit `df2baab`](https://github.com/rlabrecque/SteamworksSDK/commit/df2baabf574a738ef1ea90a7e89339107fc0a279) | Enabled for the default x86_64 Nix package and supported native presets |
| Discord | [Game SDK 3.2.1](https://dl-game-sdk.discordapp.net/3.2.1/discord_game_sdk.zip), with local portability fixes | Disabled; requires your own application registration |

Valve's [official SDK download](https://partner.steamgames.com/doc/sdk) requires a Steamworks account; the mirror normalizes text line endings. All three desktop platforms use matching headers/libraries. Steam statistics use the preloaded cache; SDK 1.61 removed `RequestCurrentStats`.
Enable an SDK only when its build headers and matching native library are
available. A disabled integration does not require its SDK to configure.

Keep Steam running and use an account owning Starbound. The Nix client launcher defaults `SteamAppId` to Starbound's `211820` without overriding a nonempty supplied value or changing the working directory. Do not invent a new Steam ID for a product rename.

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
