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
snapshot, separately for background and foreground terrain. Materials without
`renderParameters.opticalProperties` keep their original shading. Entity,
particle and liquid draws do not inherit the terrain's optical attributes.

See [material fields](material-optical-properties.md). This is local surface
shading, not a replacement for the CPU light solver: colored glass does not
produce physically traced colored illumination throughout surrounding terrain.

## Water

Water shading runs at the liquid layer, before foreground terrain, foreground
effects, overhead bars and UI. It uses liquid fill/type and solid-tile data,
not color-based water detection.

- Shore proximity and bounded two-dimensional occlusion rays darken water near
  banks and behind blockers.
- World-anchored, periodic wave normals drive refraction and surface highlights.
- Refraction samples the scene captured before liquid drawing, while retaining
  the original liquid texture and tint.
- Planar reflections use a separate world-layer capture that includes foreground
  terrain but excludes UI and later overlays.
- Per-channel Beer–Lambert attenuation increases with depth below a known surface.

Only explicitly opted-in liquids use this path. Vanilla water has an optical
patch; other liquids retain legacy rendering unless a mod adds its own
top-level `opticalProperties` object. See `liquids/water.liquid.patch` for an example.

The client allocates the scene-copy targets only when water effects are enabled.
Disabling the setting releases those targets. The fullscreen atmosphere/bloom
Mod can still run afterward; it does not supply the liquid or occlusion data.

## Limits

These are screen-space effects for a two-dimensional world, not ReShade depth
reconstruction, three-dimensional ray tracing or global illumination.
Reflections cannot reveal offscreen objects and fade at capture boundaries.
Unknown, offscreen or sealed liquid surfaces suppress planar reflections rather
than inventing a waterline. Solid-tile occlusion does not include arbitrary
sprite silhouettes. Water geometry and simulation are unchanged; waves alter
shading rather than the collision surface. Caustics are not part of this pass.

For comparison, use the same camera, liquid and lighting while toggling each
setting independently. Include a shallow bank, deep pool, enclosed pool,
mixed liquids, a foreground obstacle and an object above the waterline.
Do not infer performance or physical HDR display support from shader compilation.

