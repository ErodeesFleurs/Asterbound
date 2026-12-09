# Surface lighting and water effects

## Enable

In **Options → Graphics**, enable **MATERIAL OPTICS** and/or **WATER EFFECTS**,
then select **Apply**. Both are disabled by default. Back discards staged changes.
The settings are independent of legacy, linear SDR and HDR10 output modes.
No shader files need renaming.

The equivalent keys in the client's persistent configuration are:

```json
{
  "enhancedLighting": true,
  "waterEffects": true,
  "waterReflectionStrength": 1.0,
  "waterRefractionStrength": 1.0,
  "waterShadowStrength": 0.45,
  "waterSpecularStrength": 0.6,
  "waterShadowDirection": [-0.6, 0.8]
}
```

Reflection, specular and shadow strengths range from 0 to 1; refraction ranges
from 0 to 2. The shadow direction points toward the light, with finite components
in [-1,1] and nonzero length. These strengths control individual contributions;
disable `waterEffects` to restore the entire original liquid rendering path.

## Material optics

The normal `world` effect reads per-tile optical data from the visible world
snapshot, separately for background and foreground terrain. Only materials with
`renderParameters.opticalProperties` apply the optical tint and sheen. Entity,
particle and liquid draws do not inherit the terrain's optical attributes.

With **MATERIAL OPTICS**, nearby local lights can also illuminate cave terrain
indirectly: light reaching an exposed wall contributes one diffuse reflection
to nearby terrain. The spatial filter is tied to world coordinates and respects
solid boundaries; it does not accumulate past frames. See [material fields](material-optical-properties.md).
This is a rendering effect, not a change to the CPU light solver or gameplay.

## Water

Water shading runs at the liquid layer, before foreground terrain, foreground
effects, overhead bars and UI. It uses liquid fill/type and solid-tile data,
not color-based water detection.

- The daylight shadow traces five fixed directions through the foreground grid
  toward a finite-width light. Visibility fades near the four-tile trace limit;
  a straight bank casts a penumbra instead of a rectangular strip. At night the
  daylight term drops out. Set `waterShadowStrength` to zero to compare without
  shadows while leaving reflections and refraction on.
- Up to four local emitters supply position, color, range and effective size.
  The water shader traces toward each emitter rather than treating torchlight as
  sunlight. Only its estimated share of the already-lit scene can be shadowed.
- Players, NPCs, monsters and vegetation can cast shadows into water. The mask
  comes from the alpha of their drawn sprites, not their bounding rectangles;
  particles, interface elements and entity overlays are not shadow casters.
- World-anchored, periodic wave normals drive refraction and surface highlights.
- Refraction samples the scene captured before liquid drawing, while retaining
  the original liquid texture and tint.
- Planar reflections use a separate world-layer capture that includes foreground
  terrain but excludes UI and later overlays.
- Per-channel Beer–Lambert attenuation increases with depth below a known surface.

Only explicitly opted-in liquids use this path. All vanilla liquids ship a
per-liquid optical patch; modded liquids retain legacy rendering unless they
add their own top-level `opticalProperties` object. See
`liquids/water.liquid.patch` for the format.

The client allocates the scene-copy targets only when water effects are enabled.
Disabling the setting releases those targets. The fullscreen atmosphere/bloom
Mod can still run afterward; it does not supply the liquid or occlusion data.

## Limits

These are screen-space effects for a two-dimensional world, not ReShade depth
reconstruction, three-dimensional ray tracing or global illumination.
Reflections cannot reveal offscreen objects and fade at capture boundaries.
Unknown, offscreen or sealed liquid surfaces suppress planar reflections rather
than inventing a waterline. Sprite masks only cover the captured viewport.
Water geometry and simulation are unchanged; waves alter shading rather than the
collision surface. Caustics and recursive multi-bounce transport are not included.

For comparison, use the same camera, liquid and lighting while toggling each
setting independently. Include a shallow bank, deep pool, enclosed pool,
mixed liquids, a foreground obstacle and an object above the waterline.
Do not infer performance or physical HDR display support from shader compilation.

