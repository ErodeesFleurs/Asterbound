# JSON resource reference

[Project overview](../../README.md) · [Modding guide](../modding.md) · [Lua API](../lua/README.md)

This directory documents selected resource formats and fields, not a complete schema for every Starbound asset. Base pages describe shared formats; the `openstarbound/` pages describe extensions available in Asterbound. Those existing directory names remain stable for links and compatibility.

`/humanoid/asterbound/build.lua` is a virtual asset path;
`assets/asterbound/humanoid/asterbound/build.lua` is its repository path.
See [resource path migration](../modding.md#bundled-mod-compatibility).

## Base formats

| Format | Reference | Scope |
| --- | --- | --- |
| Animation | [animation](animation.md) | Format overview; see extensions for animator features |
| Species | [species](species.md) | Default humanoid configuration and overrides |

## OpenStarbound-compatible extensions

These fields are not a promise of retail Starbound support. Consult each page's restrictions and the [mod compatibility guide](../modding.md#asterbound-compatibility-identity), including client/server requirements.

| Format or resource | Reference | Scope |
| --- | --- | --- |
| Animation | [animation](openstarbound/animation.md) | Animator format version, includes, transformations, tags and flipped images |
| Species | [species](openstarbound/species.md) | Humanoid build and character-creation scripts |
| Humanoid configuration | [humanoidConfig](openstarbound/humanoidConfig.md) | Animator setup, states, attachment points and animation scripts |
| Armor items | [Armor item parameters](openstarbound/armorItem.md) | Cosmetic status effects, animation tags and appearance controls |
| Shared item fields | [Shared item parameters](openstarbound/items.md) | Rarity border and tooltip label |
| Objects | [object](openstarbound/object.md) | Animation timing and retained parameters in dropped items |
| Materials and liquids | [Optical properties](material-optical-properties.md) | Field placement, defaults, ranges and patch examples |

## Lighting and stars

In `/lighting.config`, set `pointMaxValue` and `spreadMaxValue` independently
under `lighting` (display) and `intensity` (world light queries). For example,
this `lighting.config.patch` increases the maximum reach of both kinds of light:

```json
{
  "lighting":  { "pointMaxValue": 2.0, "spreadMaxValue": 1.5 },
  "intensity": { "pointMaxValue": 2.0, "spreadMaxValue": 1.5 }
}
```

Each limit caps individual sources, not their sum. RGB channels scale together.
`0` disables that kind of source; `1` caps it at normal brightness. Higher limits
let bright lights reach farther without boosting dim ones. Omitting a limit
preserves Asterbound's uncapped source colors and original calculation distances.
`brightnessLimit` still limits the final lightmap. Tile and sky light are not
individual sources.

Use finite nonnegative numbers. The calculation border grows with the larger
of `pointMaxAir × pointMaxValue` and `spreadMaxAir × spreadMaxValue`. With
additive lighting the point component of `PointAsSpread` also uses
`spreadMaxAir × pointMaxValue`. Keep these distances small: a larger border
costs memory and CPU even for offscreen light. Configured reach above 1024
tiles is rejected.

In `/sky.config`, `stars.animationRate` multiplies the star atlas animation
speed, including each star's phase offset. The default is `1`; use `0.5` for
half speed or `2` for double speed. Zero or a negative rate holds frame zero
without stopping sky motion. The rate must fit a finite float.

## Shared Vulkan textures

Declare a case-sensitive name in `/rendering/vulkan.config` and use that same
key in each effect's `effectTextures`. For example:

```json
{
  "textures": {
    "myMod.mask": {
      "initialSize": [64, 32],
      "textureFiltering": "linear",
      "scriptable": true
    }
  }
}
```

```json
{
  "effectTextures": {
    "myMod.mask": { "textureUniform": "maskImage", "textureSizeUniform": "maskSize" }
  }
}
```

Each effect can choose its own GLSL identifiers. The shared declaration controls
`textureAddressing` (`clamp` or `wrap`) and `textureFiltering` (`nearest` or
`linear`); the first value in each pair is the default. `initialSize` is two
positive integers in pixels, each within the device's 2D texture size limit.
The texture starts as transparent black on first use. Omit `initialSize`
or use `[0, 0]` for a white 1×1 fallback until the first upload. An upload replaces
the pixels and dimensions for subsequent draws, including the size uniform.

Use a mod prefix and no whitespace. Undeclared slots stay private. Explicit
`frameBufferTextures` and the `worldSurfaceInput` terrain slot take precedence.
`lightMap` is the engine's shared lighting input. The names `materialBackground`,
`materialForeground`, `materialResponse`, `liquidMap`, `liquidOptics`,
`occlusionMap` and `waterEmitters` are reserved. Set `"scriptable": true` in the shared
declaration to allow client scripts to upload an image or asset path with
[`renderer.setTexture`](../lua/openstarbound/renderer.md). This permission
defaults to `false` and cannot be enabled for `lightMap`.

Graphics setting changes preserve compatible bindings. Reloading assets resets
them, so producers must republish their data.

## Cursors

In `.cursor` files, `pixelDensity` (positive integer, default `1`) divides
the interface scale; `offset` remains in source-image pixels. An explicit
nonzero `scale` stays absolute.

## Projectile animation

A finite non-positive `animationCycle` in a `.projectile` or spawn parameters
holds frame zero with no timed windup or winddown. Set `timeToLive` explicitly
for a static non-looping projectile: the default is its animation duration,
which is zero in this case.

## Weather projectiles

In Asterbound `.weather` assets, an entry in `projectiles` can omit `parameters`
to use the projectile's defaults, just like `"parameters": {}`. Supply an object
for instance overrides; an explicit `null` is not an empty override object.

## Related Lua APIs

- [Asset-loading and patch scripts](../lua/openstarbound/assets.md)
- [Networked animator extensions](../lua/openstarbound/animator.md)
- [Animation-script extensions](../lua/openstarbound/scriptedanimator.md)
- [Player extensions](../lua/openstarbound/player.md) and [NPC extensions](../lua/openstarbound/npc.md)
- [Full Lua API index](../lua/README.md)
