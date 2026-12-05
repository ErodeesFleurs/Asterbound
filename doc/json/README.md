# JSON resource reference

[Project overview](../../README.md) · [Modding guide](../modding.md) · [Lua API](../lua/README.md)

This directory documents selected resource formats and fields, not a complete schema for every Starbound asset. Base pages describe shared formats; the `openstarbound/` pages describe extensions available in Asterbound. Those existing directory names remain stable for links and compatibility.

Resource paths such as `/humanoid/asterbound/build.lua` are virtual asset paths. Repository paths such as `assets/asterbound/humanoid/asterbound/build.lua` refer to files on disk. Owned virtual `opensb` path segments have moved to `asterbound`; external Mod imports and patches must migrate, and no old-path aliases are shipped. Entity IDs and public API reference paths remain unchanged; see [the migration boundary](../modding.md#bundled-mod-compatibility).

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
| Objects | [object](openstarbound/object.md) | Retaining object parameters in dropped items |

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
