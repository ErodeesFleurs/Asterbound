# Lua API reference

[Project overview](../../README.md) · [Modding guide](../modding.md) · [JSON reference](../json/README.md) · [Editor stubs](stubs/README.md)

Start with the API for the script's host, then follow its related tables. A table's presence in this reference or in editor completion does **not** make it available in every script context. Each page describes its own availability and behavior.

Asterbound uses Lua 5.5.1 with additional operators and helpers; see the [Lua migration notes](../modding.md#lua-551-migration) before porting older scripts. The reference is organized into base API pages and Asterbound extensions. This organization is not a guarantee that every documented call works in retail Starbound: some base pages also describe extended behavior.

Extension pages are under `asterbound/` and their editor stubs are under
`stubs/asterbound/`. Public Lua identifiers are unchanged. See
[resource path migration](../modding.md#bundled-mod-compatibility) for affected imports and patches.

## Base API

### Script services and shared tables

| Table or topic | Reference |
| --- | --- |
| Asset and game-data queries | [root](root.md) |
| Utility functions | [sb](utility.md) |
| Configuration parameters | [config](config.md) |
| Entity messaging | [message](message.md) |
| Script update rate | [script](updatablescript.md) |
| Administrative command checks | [CommandProcessor](commandprocessor.md) |

### Entities and gameplay

| Table or topic | Reference |
| --- | --- |
| World queries and actions | [world](world.md) |
| Common entity functions | [entity](entity.md) |
| Player | [player](player.md) |
| Player companions | [playerCompanions](playercompanions.md) |
| NPC | [npc](npc.md) |
| Monster | [monster](monster.md) |
| Object | [object](object.md) |
| Vehicle | [vehicle](vehicle.md) |
| Projectile | [projectile](projectile.md) |
| Stagehand | [stagehand](stagehand.md) |
| Quest | [quest](quest.md) |
| Tech | [tech](tech.md) |
| Item | [item](item.md) |
| Active item | [activeItem](activeitem.md) |
| Movement controller | [mcontroller](movementcontroller.md) |
| Actor movement controller | [actor mcontroller](actormovementcontroller.md) |
| Object physics regions | [physics](physics.md) |
| Status controller | [status](statuscontroller.md) |
| Status effect | [effect](statuseffect.md) |

### Animation and interfaces

| Table or topic | Reference |
| --- | --- |
| Networked animator | [animator](animator.md) |
| Local animation and drawing | [localAnimator](localanimator.md) |
| Animation configuration | [animationConfig](scriptedanimator.md) |
| Active-item animation | [activeItemAnimation](activeitemanimation.md) |
| Object animation | [objectAnimator](objectanimator.md) |
| Sky, ship and celestial data | [celestial](celestial.md) |
| Scripted panes | [pane](scriptpane.md) |
| Container panes | [pane](containerpane.md) |
| Widgets and Canvas | [widget](widget.md) |

## Asterbound extensions

These pages document additional or changed APIs available in Asterbound. When a base page exists, read it alongside the extension page. Do not assume these extensions exist in retail Starbound or that a client-only mod can supply server-side behavior; see [compatibility boundaries](../modding.md#asterbound-compatibility-identity).

### Assets, runtime and messaging

| Table or topic | Reference |
| --- | --- |
| Asset-loading scripts and Lua asset patches | [assets](asterbound/assets.md) |
| Asset and tile queries | [root](asterbound/root.md) |
| Build information, formatting, promises and binding lifetimes | [sb](asterbound/utility.md) |
| Additional global functions (`loadstring`) | [Global functions](asterbound/unsorted.md) |
| Additional data types (`AudioInstance`) | [Data types](asterbound/datatypes.md) |
| Entity userdata | [Entity userdata](asterbound/entityuserdata.md) |
| Script contexts and lifecycle hooks | [Hooks](asterbound/hooks.md) |
| Asset-load error handlers | [Error handling](asterbound/errorHandling.md) |
| Scriptable threads | [threads](asterbound/threads.md) |
| Asynchronous HTTP requests | [http](asterbound/http.md) |
| Statistics and achievements | [statistics](asterbound/statistics.md) |
| Versioned-JSON migration scripts | [versioning](asterbound/versioning.md) |
| Universe/world administration | [universe](asterbound/universe.md) |
| World extensions | [world](asterbound/world.md) |

### Gameplay, animation and interfaces

| Table or topic | Reference |
| --- | --- |
| Player | [player](asterbound/player.md) |
| Local characters | [client](asterbound/client.md) |
| NPC | [npc](asterbound/npc.md) |
| Active item | [activeItem](asterbound/activeitem.md) |
| Status effect | [effect](asterbound/effect.md) |
| Scripted item drops | [itemDrop](asterbound/itemdrop.md) |
| Networked animator | [animator](asterbound/animator.md) |
| Local animator | [localAnimator](asterbound/localanimator.md) |
| Animation configuration | [animationConfig](asterbound/scriptedanimator.md) |
| Behavior trees | [behavior](asterbound/behavior.md) |
| Main interface and managed panes | [interface](asterbound/interface.md) |
| Scripted-pane runtime | [pane](asterbound/scriptpane.md) |
| Widgets | [widget](asterbound/widget.md) |
| Chat | [chat](asterbound/chat.md) |
| Camera | [camera](asterbound/camera.md) |
| User input | [input](asterbound/input.md) |
| Key bindings | [gameBinds](asterbound/gamebinds.md) |
| Voice chat | [voice](asterbound/voice.md) |
| Renderer and shaders | [renderer](asterbound/renderer.md) |
| System clipboard | [clipboard](asterbound/clipboard.md) |
| Songbook | [songbook](asterbound/songbook.md) |

## Authoring and troubleshooting

- [Editor setup and LuaLS stubs](stubs/README.md): annotations for completion and diagnostics, not runtime implementations.
- [JSON resource reference](../json/README.md): resource fields used with these APIs.
- [Mod compatibility and diagnostics](../modding.md): Lua migration, bundled repairs, real dependencies, provider attribution and script failure isolation.
- [Independent simulation and rendering](../architecture.md#independent-simulation-and-rendering): update/render timing considerations.
