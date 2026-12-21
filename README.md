# Asterbound

[![Discord](https://img.shields.io/badge/Discord-%235865F2.svg?&logo=discord&logoColor=white)](https://discord.gg/9QJkWVV2s2) ![C++](https://img.shields.io/badge/C++-%2300599C.svg?logo=c%2B%2B&logoColor=white)

Asterbound is an independently maintained fork of OpenStarbound, derived from [Starbound 1.4.4](https://archive.org/details/starbound_source_code). It adds engine fixes, Lua-driven interfaces and rendering improvements while retaining OpenStarbound's protocol and mod compatibility contracts.

Upstream OpenStarbound repository: <https://github.com/OpenStarbound/OpenStarbound>.

**You must own Starbound.** Commercial game assets are not included.

## Installation

1. Obtain an available [release](https://github.com/ErodeesFleurs/Asterbound/releases), a [development build](https://github.com/ErodeesFleurs/Asterbound/actions), or [build from source](doc/building.md). Install separately from Starbound and OpenStarbound.
2. Copy `assets/packed.pak` from your owned Starbound installation into the new installation's `assets/` directory. Nix users instead set `ASTERBOUND_ASSETS` as shown below.
3. Import saves and local mods explicitly; never let two running installations write the same storage. See [runtime paths and data import](doc/building.md#runtime-paths-and-data-import). Keep Steam running to load subscribed Workshop mods when Steam integration is enabled.

Development artifacts are not stable releases. Keep backups before importing saves.

The title screen checks GitHub for stable releases. On a standalone installation with the signed-update helper, click the update button next to **Mods** to download, verify, install and restart. Nothing is installed without the click. Saves, mods, your boot configuration and `assets/packed.pak` are not update targets. Close other instances sharing the installation first.

Nix, development builds and older distributions without the helper keep the release-page button; update those through their usual installation method. To disable automatic checks, set `"checkForUpdates": false` in `storage/starbound.config`. Manual checks still work. See [publishing signed updates](doc/building.md#publishing-signed-client-updates).

## Features

- Multithreaded lighting, extended colors and additive point lights.
- Lua-managed interfaces, asset/image patches and status HUDs. **Options → Keybindings** edits both game actions and installed mods' `.binds` actions without migrating existing settings.
- Lua entity snapshots with explicit authority/completeness metadata, suitable for persistence through existing mod storage.
- Positional Opus voice chat, character swapping, multiple fonts and instrument volume control.
- Lua-only multi-character sessions over one connection, with no additional UI, keybinds or commands. See the [client character API](doc/lua/openstarbound/client.md).
- Inventory recovery, mod compatibility fixes and client-side tile prediction. Custom tile collision requires Asterbound or a compatible OpenStarbound server.
- Independent simulation and rendering, configurable FPS limits and interpolated world presentation.
- Vulkan rendering with legacy-color, linear SDR and HDR10 output. See [graphics requirements](doc/building.md#graphics-requirements) for drivers and shader-mod compatibility.

Use `/help` in game or read the [command reference](assets/asterbound/help.config.patch).

## Building

### General Linux distributions

Use the native xclang + vcpkg workflow on Ubuntu and other conventional Linux
distributions; Nix is not required. See [Linux without Nix](doc/building.md#linux-without-nix)
for system dependencies, vcpkg setup and configure/build/test commands.

### NixOS / Linux with Nix

Run from the repository root with Nix commands and flakes enabled:

```sh
nix build
ASTERBOUND_ASSETS=/path/to/Starbound/assets ./result/bin/asterbound
```

See [NixOS setup](doc/building.md#nixos) for feature configuration and development shells.
Native builds on other platforms default to C++26 with CMake, Ninja and the pinned xclang
toolchain; see [platform instructions](doc/building.md#native-cmake-presets).
GCC, Apple Clang and MSVC builds are unsupported.

## Documentation

| Task | Guide |
|---|---|
| Install, build, configure SDKs or import saves | [Build and runtime guide](doc/building.md) |
| Run tests, sanitizers or benchmarks | [Testing guide](doc/testing.md) |
| Work on C++, Lua embedding or brand artwork | [Development guide](doc/development.md) |
| Understand networking and simulation/render ownership | [Engine notes](doc/engine-notes.md) |
| Migrate or diagnose mods | [Mod compatibility and diagnostics](doc/modding.md) |
| Find script APIs and their available contexts | [Lua API index](doc/lua/README.md) |
| Find asset configuration extensions | [JSON reference index](doc/json/README.md) |

## Compatibility and provenance

The wire baseline is Starbound protocol **747**, OpenStarbound extension protocol **18**, and stream version **18**. Physical asset directories, packages and owned resource paths use Asterbound names; existing entity IDs, the `opensb` input group, public Lua names and save-format identifiers remain compatibility contracts. External Mod imports and patches targeting old owned resource paths must migrate; no old-path aliases are shipped. See [compatibility scope and verified boundaries](doc/modding.md#asterbound-compatibility-identity); this is not a guarantee for every older or future OpenStarbound release.

[`version.json`](version.json) records product, bundled-asset and base-game versions separately. Bundled assets must match the engine's asset version.

**Artwork:** yLinKis drew the Asterbound main-menu title, the project icon, and the artwork for the Keybindings screen.

Original attribution and copyright notices are retained. [Third-party notices](doc/OPENSOURCE.md) are not a blanket license for the game source or assets; renaming does not grant redistribution rights.

## Community

Join the [Discord server](https://discord.gg/9QJkWVV2s2) and read the [issues and contributions](https://github.com/ErodeesFleurs/Asterbound/issues) guide.
