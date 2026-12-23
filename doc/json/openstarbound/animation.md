# animation

[JSON reference](../README.md#openstarbound-compatible-extensions) · [Base format](../animation.md) · [Modding guide](../../modding.md)

This page documents extensions to the [base animation format](../animation.md).

Changes that introduce new animator behavior require a `version` field at the root of the config.

| Animator format | `version` |
| --- | --- |
| Retail Starbound | `0` |
| Asterbound (OpenStarbound-compatible extensions) | `1` |

## includes

In the root of the config, one can define an array `includes` which will contain the paths to other animation configs that will be merged underneath the current animation config when the animator is initialized.

This allows `animationCustom` parameters on weapons or objects to include large modifications without bloating the parameter data stored in the item. It also allows modular animations to be reused without copying them.

Shared includes are valid across branches, but repeating a file on the active
include chain is a cycle. Likewise, multiple parts can share an `anchorPart`
but the active pose cannot contain an anchor cycle.

## State timing

`stateTypes.<type>.states.<state>.frames` must be a positive integer that fits
an `int`. Use `1`, not `0`, for a single frame. A finite non-positive `cycle`
holds frame zero; a `transition` with that duration advances to its target on
the next update. Values outside the finite `float` range are invalid.

## animation transform properties

The `properties` or `frameProperties` of a stateType's state can define transformations that are added onto a transform group's transformation.

This is intended to be useful for transformations that are tied to an animation state, and should always be applied in the same way for the same frame every time, as using the networked transformation groups in script often leads to desync on clients.

If the transformation group is marked as interpolated, then it will interpolate the resulting transformation between the current frame and the next.

Transformation properties are defined as the name of the transformation group, and then an array of transformations to apply.

Here is an example used in `frameProperties`
```json
"transformGroupName" : [
    [["reset"],	["scale",[1, 1]],	["rotateDegrees", 0],	["translate",[0, 0]]],
    [["reset"],	["scale",[0, 0]],	["rotateDegrees", 180],	["translate",[0, -2]]]
]
```
If the transform group named `transformGroupName` is interpolated, then between frame 1 and frame 2, the transform group would be scaled down to 0, rotated upside down, and lowered two blocks. Do note the `reset` at the beginning of the array, if it were not there, the transformation would continually build on itself each frame.

Here is another example that could be within `properties`
```json
"transformGroupName" : [["rotateDegrees", 1]]
```
With the lack of a `reset` this transformation would be applied for every update tick, which would make `transformGroupName` continually rotate by 1 degree every tick endlessly.

The transformations of only the highest priority animation for the relevant transformGroup are applied.

The animation transform property is an array of actions, which are themselves an array, where the first index is a string for the action to perform, and the following indices are the arguments for that action

These are the available actions
- `["reset"]` resets the animation transform.
- `["translate", Vec2F translation]` translates the animation transform
- `["rotate", float rotation, Maybe<Vec2F> rotationCenter]`, rotates the animation transform in radians by the optional rotation center, falls back to the `rotationCenter` property of the state if it exists.
- `["rotateDegrees", float rotation, Maybe<Vec2F> rotationCenter]`, rotates the animation transform in degrees by the optional rotation center, falls back to the `rotationCenter` property of the state if it exists.
- `["scale", Vec2F scale, Maybe<Vec2F> scaleCenter]`, scales the animation transform by the optional scale center, falls back to the `scalingCenter` property of the state if it exists.
- `["transform", float a, float b, float c, float d, float tx, float ty]`, transforms the animation transform.

These are also available in part state `properties` and `frameProperties` by defining a `transforms` property, it can also be interpolated by setting the `interpolated` property on the part to true.

## animation tag properties
The `properties` or `frameProperties` of a stateType's state can define an `animationTags` JsonObject, where each key : value pair is a tag that gets set while it is active.

## flipped image property
Use `flippedImage` and `flippedZLevel` in `properties` or `frameProperties` to
override the image and draw order when the animator is flipped.

## imageParts

In a version 1 animation, a part can draw several named images on the same
animation clock. For example, use this object as the part's `properties`:

```json
{
  "imageParts": {
    "base": {
      "image": "body.png:<frame>",
      "flippedImage": "body-left.png:<frame>"
    },
    "glow": {
      "image": "glow.png:<frame>",
      "zLevel": 1,
      "flippedZLevel": -1,
      "fullbright": true,
      "transformationGroups": ["pulse"],
      "processingDirectives": "?multiply=<tint>"
    }
  }
}
```

Use a part with an active animation state and frames named `1`, `2`, etc.
`<frame>` counts from one and `<frameIndex>` from zero. Without a frame both
expand to `default`. Define `pulse` in the animator's `transformationGroups`
and set the `tint` tag to a color such as `ff8800`.
Layer groups act in part-local coordinates
before the parent transform. Layers inherit `centered` and `fullbright` unless
overridden. They use the same frame and tag substitutions as the main image.
Layer `processingDirectives` run after the animator, effect, part and state
directives. An empty image path hides only that layer.

The main `image`, if present, draws first. Layers follow in ascending `zLevel`
(default `0`), breaking ties by layer name. Scripted part drawables come last.
Layer Z values never move an image in front of or behind a different part:
the whole stack uses the part's Z for that purpose.

A part state's `properties.imageParts` replaces the part's whole layer set.
`frameProperties.imageParts` takes an array of such objects, one per frame;
use `{}` to hide the layers on a frame. Omit the override to keep the part's set.

## Status effect layers

Set `"includeBack": true` next to `animationConfig` in a `.statuseffect`.
For the status controller's own `primaryAnimationConfig`, set
`"primaryAnimationIncludeBack": true` in the same settings object.

Parts with negative `zLevel` draw behind the player, NPC or monster. Zero,
positive and omitted values draw in front. On players, the back parts go
behind back techs and the front parts go in front of front techs. Each
part's `imageParts` stay on the same side as their parent. Use two parts,
not two images in one part, to wrap an effect around a character.

Both options default to `false`, keeping the entire animation in front.
Remote characters use the same split with extension protocol 19 or later.
Older connections receive front-only effects.
