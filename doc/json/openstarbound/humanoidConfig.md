# humanoidConfig

[JSON reference](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

---

## `Vec2F` headRotationCenter
The rotation center for the head, in pixels, default is `[0,-2]`

---

## `String` `JsonObject` animation
Is an optional string path or a JsonObject for an animation config, if it is defined the humanoid will use the networked animator for its animations instead of the entirely hardcoded humanoid animations.

The animation must contain these transformation groups as they are used for some hardcoded behavior that happens locally to the client.
- `headRotation`
- `backCosmetic<slot>Rotation` for slots 1-20
- `frontArmRotation`
- `backArmRotation`
- `personalityHeadOffset`
- `personalityArmOffset`

In a `.dance` file, `cycle` is the time in seconds for one pass through `steps`;
`duration` is how long a player or NPC dance request stays active. Repeating the
same request refreshes its duration without restarting the humanoid's phase.
An empty `steps` array contributes no pose and does not hide held items.

A step can be a six-element array `[bodyFrame, frontArmFrame, backArmFrame,
headOffset, frontArmOffset, backArmOffset]`, or an object using those keys.
Object steps also accept `frontArmRotation` and `backArmRotation` in radians.
If the back angle is omitted it inherits the front angle, as in older assets;
set it to `0` explicitly to rotate only the front arm.

The animation must contain these stateTypes and states for some hardcoded behavior that happens locally to the client.
- `bodyDance`
    - `idle` set whenever the player/npc is not dancing or the dance step does not define a body frame
    - `dance` the default dance state set if the stateType does not contain a state matching the name of the body dance frame for the dance step
- `backArmDance`
    - `idle` set whenever the player/npc is not dancing or the dance step does not define a back arm frame
    - `dance` the default dance state set if the stateType does not contain a state matching the name of the back arm dance frame for the dance step
- `frontArmDance`
    - `idle` set whenever the player/npc is not dancing or the dance step does not define a front arm frame
    - `dance` the default dance state set if the stateType does not contain a state matching the name of the front arm dance frame for the dance step
- `backHandItem`
    - `inside` set when the held item is inside the hand
    - `outside` set when the held item is outside the hand
- `frontHandItem`
    - `inside` set when the held item is inside the hand
    - `outside` set when the held item is outside the hand
- `frontArm`
    - `idle` set when arm is not holding an item
    - `rotation` the default animation when holding an item and the stateType does not contain a state matching the name of the front arm rotation frame
- `backArm`
    - `idle` set when arm is not holding an item
    - `rotation` the default animation when holding an item and the stateType does not contain a state matching the name of the back arm rotation frame

All other animation data is entirely configurable.

For example, the hardcoded humanoid animations require fields such as `walkBob` and `armWalkSeq` to behave in a fixed way. The bundled [`/humanoid/asterbound/build.lua`](../../../assets/asterbound/humanoid/asterbound/build.lua) generates animation frame properties that imitate this behavior, but a custom build script can generate different output.

## `JsonObject` stateAnimations
Each key must be a humanoid state `idle`, `walk`, `run`, `jump`, `fall`, `swim`, `swimIdle`, `duck`, `sit`, `lay` for a JsonObject that will control what animation states defined in the animation config are triggered when each state is triggered, this is so that when connecting to a retail server, these animations will trigger locally on your client.
Example:
```json
"stateAnimations" : {
    "idle" : {
        "body" : ["idle"]
    },
    "walk" : {
        "body" : ["walk"]
    }
}
```
`body` there being the name of a stateType in the animation, and `idle` being one of its states, one can also add additional args that are equivalent to calling `animator.setLocalAnimationState`

## `JsonObject` stateAnimationsBackwards
Same as `stateAnimations` but for when the player is moving backwards.
Example:
```json
"stateAnimationsBackwards" : {
    "idle" : {
        "body" : ["idle"]
    },
    "walk" : {
        "body" : ["walk", false, true]
    }
}
```
Note the additional arguments supplied to `setLocalAnimationState` in this example so that the walk animation will play backwards.

## `JsonObject` emoteAnimations
Same as `stateAnimations`, but instead triggers for humanoid emote states, `idle`, `blabber`, `shout`, `happy`, `sad`, `neutral`, `laugh`, `annoyed`, `oh`, `oooh`, `blink`, `wink`, `eat`, `sleep`

## `JsonObject` portraitAnimations
Same as `stateAnimations`, but instead triggers for portrait mode states, `head`, `bust`, `full`, `fullNeutral`, `fullNude`, `fullNeutralNude`
These are never triggered on the player/npc in world, but instead in the animator instanced for portraits.

---

## `JsonObject` identityTags
Additional string substitutions for character images. Built-in identity fields take
precedence: `name`, `species`, `gender`, `personalityIdle`, `personalityArmIdle`,
`bodyDirectives`, `emoteDirectives`, and the `Group`, `Type` and `Directives` fields
of `hair`, `facialHair` and `facialMask`. Frameset substitution is single-pass;
an unknown tag expands to the literal `default`. Wearable
`humanoidAnimationTags` can also use `<slot>` in keys and `<directory>` in values.

## `JsonObject` identityFramesetTags
Both renderers accept framesets for `body`, `head`, `emote`, `hair`, `facialHair`,
`facialMask`, `frontArm`, `backArm`, `bodyMask`, `bodyHeadMask` and `vaporTrail`.
Use `Frameset` for the normal image, and `FlippedFrameset` for an optional
left-facing alternative. The left-facing sprite is still mirrored. Portraits use
the normal image. Custom animator parts can also use these tags.

```json
{
  "identityTags" : { "style" : "winter" },
  "identityFramesetTags" : {
    "bodyFrameset" : "<style>/<gender>body.png",
    "bodyFlippedFrameset" : "<style>/<gender>body-left.png",
    "headFrameset" : "/humanoid/human/<gender>head.png",
    "hairFlippedFrameset" : ""
  }
}
```

Paths beginning with `/` are absolute. Others are relative to `/humanoid/<imagePath>/`
(or the species directory when `imagePath` is missing or empty). An empty path
or an empty identity field used in a path disables that layer. Omit a left-facing
key to reuse the normal image. Set `useBodyMask` or `useBodyHeadMask` to enable
a body mask or a separate head-following layer, respectively. Both masks use the
current body frame. An empty mask leaves the body unmasked or omits the extra layer.

Custom animations can use `<bodyMaskPath>` for the resolved mask path.
When a `bodyHead` part exists, `<bodyHeadMaskPath>` and `<bodyHeadSource>`
supply its mask and body image paths. These tags follow facing. An empty
head mask also clears `<bodyHeadSource>` so the layer can disappear.

---

## `String` frontHandItemPart
## `String` backHandItemPart
When using the animator, the part that item drawables will be attached to.
Defaults are `frontHandItem` and `backHandItem`

## `String` headRotationPart
## `String` headRotationPartPoint
When using the animator, the part point used as the rotation center.
Defaults are `head` and `rotationCenter`

## `String` frontArmRotationPart
## `String` frontArmRotationPartPoint
When using the animator, the part point used as the rotation center.
Defaults are `frontArm` and `rotationCenter`

## `String` backArmRotationPart
## `String` backArmRotationPartPoint
When using the animator, the part point used as the rotation center.
Defaults are `backArm` and `rotationCenter`

## `String` mouthOffsetPart
## `String` mouthOffsetPartPoint
When using the animator, the part point used as the mouth offset.
Defaults are `head` and `mouthOffset`

## `String` feetOffsetPart
## `String` feetOffsetPartPoint
When using the animator, the part point used as the feet offset.
Defaults are `body` and `feetOffset`

## `String` headArmorOffsetPart
## `String` headArmorOffsetPartPoint
The head armor point defaults to `headCosmetic` → `armorOffset`.

## `String` chestArmorOffsetPart
## `String` chestArmorOffsetPartPoint
The chest armor point defaults to `chestCosmetic` → `armorOffset`.

## `String` legsArmorOffsetPart
## `String` legsArmorOffsetPartPoint
The leg armor point defaults to `legsCosmetic` → `armorOffset`.

## `String` backArmorOffsetPart
## `String` backArmorOffsetPartPoint
The back armor point defaults to `backCosmetic` → `armorOffset`.

If the animation defines `chestLegsCosmetic`, the chest and legs default to
that shared part and its `chestArmorOffset` and `legsArmorOffset` points.
Set `…Part` and `…PartPoint` to override the part and point independently.
For example, `"chestArmorOffsetPart": "torso"` and
`"chestArmorOffsetPartPoint": "badge"` select the `badge` point on `torso`.

A point is in tiles, relative to its animated part. If the part or the current
frame's point is absent, the corresponding `headArmorOffset`, `chestArmorOffset`,
`legsArmorOffset` or `backArmorOffset` from the humanoid config (in pixels)
is used instead. Both results follow the humanoid's rotation. Equipment
`humanoidAnimationTags` use the selected part even when its point is absent,
or `anchor` if the selected part is absent.

---

## `List<String>` animationScripts
Client side animation scripts to be paired with the animation, does not need an animation to be defined to function.
Gets uninitialized and initialized with new scripts when the humanoid instance is refreshed.

---
