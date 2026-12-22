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
  "terrainShadows": true,
  "terrainShadowQuality": 1,
  "terrainBounce": true,
  "materialReflection": true,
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

**MATERIAL OPTICS** remembers three independent choices when switched off.
With **DYNAMIC SHADOWS** enabled, use the left and right arrows to cycle shadow quality:
**LOW** (0) uses quarter resolution on each axis, **MEDIUM** (1, default)
uses half resolution, and **HIGH** (2) uses full resolution. Try **LOW** in
busy cities before turning off shadows or **INDIRECT LIGHT**.
**REFLECTIONS** controls surface tint and sheen. These switches do not
disable ordinary world lighting or water effects. Shadows are filtered at terrain
boundaries and may look softer on fine details.

With `/debug` and the debug HUD visible, `gpu_surface_ms` shows time spent on
indirect light, terrain shadows and sprite coverage. `gpu_frame_ms` shows the
frame total and remaining groups (world, reflection, water, post-processing
and other). Times
come from a completed frame and can lag the display. Unsupported devices or
pending frames have no GPU reading. Compare the same camera and zoom with
one option changed at a time; do not add these times to CPU submission times.
Unchanged shadows and indirect light can be reused. A zero time for a pass
does not necessarily mean the effect is disabled. Compare both a stationary
view and a moving camera.

The normal `world` effect reads per-tile optical data from the visible world
snapshot, separately for background and foreground terrain. Only materials with
`renderParameters.opticalProperties` apply the optical tint and sheen. Entity,
particle and liquid draws do not inherit the terrain's optical attributes.

With **MATERIAL OPTICS**, nearby local lights can also illuminate cave terrain
indirectly: light reaching an exposed wall contributes one diffuse reflection
to nearby terrain. The spatial filter is tied to world coordinates and respects
solid boundaries; it does not accumulate past frames. See [material fields](material-optical-properties.md).
This is a rendering effect, not a change to the CPU light solver or gameplay.

With **DYNAMIC SHADOWS**, foreground terrain and background walls receive shadows from the same sun and
local lights as optical water. For example, moving a torch to the opposite side
of a character moves its shadow across a bank and onto the water. A wall seen
through optically clear water receives that shadow once, not once per layer.
`waterShadowStrength` controls these shadows on dry terrain too; set it to zero
to keep material sheen and indirect light without the extra shadows.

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
  A thin layer of rainwater on another liquid shifts the reflected image with
  the waterline instead of cutting a dark stripe through the pool.
- Water darkens with depth, including under overhangs connected to open water.
  An enclosed pool with no visible connection uses the highest water level in
  its snapshot for absorption, without creating reflections on the ceiling.

Only explicitly opted-in liquids use this path. All vanilla liquids ship a
per-liquid optical patch; modded liquids retain legacy rendering unless they
add their own top-level `opticalProperties` object. See
`liquids/water.liquid.patch` for the format.

The client allocates the scene-copy targets only when water effects are enabled.
Disabling the setting releases those targets. The fullscreen atmosphere/bloom
Mod can still run afterward; it does not supply the liquid or occlusion data.

## Source-aware bloom for post-processing mods

A post-processing layer that needs emissive pixels can set `worldEmission` to
`true`. In the extracting effect, set `"worldEmissionTexture": "worldEmission"`.
On compatible Vulkan clients this binds a scene-sized texture from the primary
world draw. Sample it instead of `main` **before** thresholding and blurring;
using `main` makes an ordinary white wall indistinguishable from a lamp.
UI drawn after the world is not a bloom source.

Guard the sampler reference with `#ifdef STAR_WORLD_EMISSION_INPUT` and check
`starColorState.y != 0.0` before sampling. Otherwise use the scene texture for
ordinary brightness-based bloom, including on older clients. The glow target
is distinct from the water reflection buffer.

## Optional Vulkan post-processing contracts

Set `postProcess: true` on an effect to count its draws in the post-processing
GPU time. `fullOverwrite: true` is for opaque, full-target passes only: draw
one full-screen quad, write every pixel without discarding and do not rely on
blending or previous destination contents. For feedback, read the previous
image via `frameBufferTextures` instead.

Framebuffers can request `singleChannel: true` for floating-point scalar data
(read `.r`, including on devices that fall back to RGBA16F). Use
`transient: true` only for intermediates produced and consumed in the same
frame. Do not sample a skipped producer. `clear: false` avoids redundant
clears of fully overwritten intermediates. For persistent history use a
non-transient double buffer with `clear: false`, and invalidate on scene
changes. When `STAR_FRAME_TIME` is defined, `starColorState.z` supplies elapsed
seconds between rendered frames; allow for zero on startup and long pauses.

With `worldSurfaceInput: true`, declare an effect texture named `terrain` and
two non-scriptable `vec2` parameters `terrainOffset` and `terrainScale`. Check
`starColorState.w != 0.0` before using them: the foreground grid is optional
and requires active world material data. Transform bottom-left **main scene**
pixels with `floor((pixel - terrainOffset) / terrainScale)`, bounds-check
against `textureSize(terrain, 0)` and use `texelFetch`. Alpha in `[-1, 2)`
denotes open terrain. This is tile occupancy, not sprite coverage or depth.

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

