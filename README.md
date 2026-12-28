# Asterbound

[![Discord](https://img.shields.io/badge/Discord-%235865F2.svg?&logo=discord&logoColor=white)](https://discord.gg/9QJkWVV2s2) ![C++](https://img.shields.io/badge/C++-%2300599C.svg?logo=c%2B%2B&logoColor=white)

Asterbound is an independently maintained fork of [OpenStarbound](https://github.com/OpenStarbound/OpenStarbound),
derived from [Starbound 1.4.4](https://archive.org/details/starbound_source_code).
It adds engine fixes, Lua-driven interfaces and Vulkan rendering.

**You must own Starbound.** Commercial game assets are not included.

## Installation

1. Check the [Vulkan 1.3 requirements](doc/building.md#graphics-requirements). Download a
   [stable release](https://github.com/ErodeesFleurs/Asterbound/releases/latest) and install
   separately from Starbound and OpenStarbound. [Development builds](https://github.com/ErodeesFleurs/Asterbound/actions)
   are not stable releases. [Nix installations](doc/building.md#nix-on-linux) use `ASTERBOUND_ASSETS` instead of copying the pack.
2. For a standalone installation, copy `assets/packed.pak` from your Starbound installation into Asterbound's `assets/` directory.
3. Back up and [import saves and local mods](doc/building.md#runtime-paths-and-data-import).
   Never share writable storage between running installations. Keep Steam running for Workshop subscriptions on Steam-enabled builds.

## Updates and recovery

The title screen checks GitHub for stable releases. On standalone installations
with the signed updater, click the button beside **Mods** to download, verify,
install and restart. Close other instances first. Nothing installs without a
click. Saves, mods, boot configuration and `assets/packed.pak` are not update targets.

Nix, development builds and installations without the helper open the release
page instead. Update through your usual installation method. To disable automatic
checks, set `"checkForUpdates": false` in `storage/starbound.config`. Manual checks still work.

**Interrupted update:** If `.asterbound-update` remains, stop all clients, servers
and updaters using that installation. Do not delete it or retry blindly. Inspect
`plan.json` and `old/`; keep the backup until runtime files match one release.
If unsure, install a verified distribution in a fresh directory and import user data separately.

## Features

- Independent simulation and rendering, configurable FPS limits, legacy color, linear SDR and HDR10.
- Multithreaded lighting, extended colors, [material optics and water effects](doc/enhanced-lighting-shader.md).
- Lua interfaces, status HUDs and **Options → Keybindings** for both game and mod actions.
- Positional Opus voice chat, character swapping, multiple fonts and instrument volume control.
- **Options → Mute When Unfocused** silences playback, including voice chat, when you switch windows. It does not mute your microphone.
- Inventory recovery and tile prediction. Custom tile collision requires Asterbound or a compatible OpenStarbound server.
- Mod repairs, entity snapshots and [scripted multi-character sessions](doc/lua/asterbound/client.md) over one connection.

Use `/help` in game or read the [command reference](assets/asterbound/help.config.patch).

## Documentation

| Task | Guide |
| --- | --- |
| Build or configure the game | [Native and Nix builds](doc/building.md) |
| Port mods or investigate an error | [Compatibility, dependencies and diagnostics](doc/modding.md) |
| Look up a script or asset field | [Lua API](doc/lua/README.md) · [JSON reference](doc/json/README.md) |
| Change the engine | [Development guide](doc/development.md) · [Architecture](doc/architecture.md) |
| Run tests or measure performance | [Tests and benchmarks](doc/testing.md) |
| Package and publish a version | [Release guide](doc/releasing.md) |

## Community and credits

Join [Discord](https://discord.gg/9QJkWVV2s2) or [report an issue](https://github.com/ErodeesFleurs/Asterbound/issues).
yLinKis drew the main-menu title, project icon and Keybindings artwork.
Original attribution and copyright notices are retained. [Third-party notices](doc/OPENSOURCE.md)
are not a blanket license for the game source or assets; renaming does not grant redistribution rights.
