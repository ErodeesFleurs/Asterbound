# Surface lighting and water effects

[Project overview](../README.md) · [Graphics requirements](building.md#graphics-requirements) · [Material and liquid fields](json/material-optical-properties.md) · [Lua renderer API](lua/openstarbound/renderer.md)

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
  "sunFollowsSky": true,
  "waterShadowDirection": [-0.6, 0.8]
}
```

Reflection, specular and shadow strengths range from 0 to 1; refraction ranges
from 0 to 2. Set `sunFollowsSky` to `false` to override the shared solar direction
for terrain, water and post-processing. The direction points toward the light, with finite components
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
boundaries and may look softer on fine details. Sunlight shadows on terrain
and submerged surfaces preserve diffuse skylight, especially near sunrise and
sunset. This does not raise the brightness of unlit caves.

With `/debug` and the debug HUD visible, `gpu_surface_ms` reports indirect
light, shadows and sprite coverage; `gpu_frame_ms` reports the frame and other
groups. Compare the same camera and zoom with one setting changed, both still
and moving. Results can lag or be unavailable; a cached pass can cost zero.
Do not add GPU times to CPU submission times.

Only opted-in materials receive tint and sheen. Foreground and background
terrain are separate; sprites and particles do not inherit terrain properties.
Indirect light adds a local diffuse bounce from exposed walls without changing
gameplay light queries. Nearby lights and the sun can cast shadows across
both banks and water. Setting `waterShadowStrength` to zero disables those
shadows **on dry terrain too**.

## Water

All vanilla liquids ship with [optical patches](json/material-optical-properties.md#liquids).
Modded liquids keep legacy rendering until they opt in. The shader uses liquid
type, fill, open surface height and depth, not pixel color.

- Refraction samples the scene before liquid drawing and keeps the liquid's
  texture and tint. Reflections use a separate capture including foreground
  terrain but excluding UI and later overlays.
- Daylight shadows soften near the four-tile trace limit. Up to four local
  emitters contribute. Players, NPCs, monsters and vegetation cast shadows
  from visible sprite pixels; particles and UI do not.
- Water darkens with depth. Enclosed pools without a visible surface use the
  highest water level in the snapshot for absorption, not a ceiling reflection.
  Waves affect shading, not collision or simulation.

Turning off water effects releases their scene-copy targets. Fullscreen
post-processing can still run independently.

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

For `postProcess: true` effects, any of the following options injects
`STAR_WORLD_ENVIRONMENT` and the environment uniforms. Guard references with
`#ifdef STAR_WORLD_ENVIRONMENT` for older clients. Coordinates use bottom-left
main-scene pixels, not a reduced pass's `gl_FragCoord`.

- `worldEnvironmentInput`: `starSky.rgb` is linear sky color; `.w` is nonzero
  only with primary-world data. `starSun.xy` points toward the light, `.zw`
  are daylight and sky alpha. `starView.xy` is the camera's lower-left tile
  position, `.z` pixels per tile, `.w` presentation seconds modulo 64.
- `worldLightInput`: `starWorldInputs.x` is the light multiplier (zero when
  absent). Sample `starLightMap` at `(pixel - starLightTransform.xy) /
  starLightTransform.zw` in texels. This is lighting, not emissive albedo.
- `worldLiquidInput`: when `starWorldInputs.y` is nonzero, use the same formula
  with `starLiquidTransform` and floor to a cell. Bounds-check before fetching
  `starLiquidMap` (fill, surface, liquid ID, shore distance), `starLiquidOptics`
  (RGB absorption, reflectivity) and `starLiquidGeometry` (occlusion and shape).
  Negative surface means absorption only, not an open interface. Match the
  coverage test in `surface_receiver.glsl`.
- `worldOcclusionInput`: `starWorldInputs.z` indicates a current sprite mask;
  `starOcclusionMap.r` is coverage at screen UV. Cached shadows need not
  regenerate the mask every frame.
- `worldShadowInput`: `starWorldInputs.w` indicates current terrain visibility.
  Fetch `starShadowMap.rgb` at `floor(uv * size) + starShadowScroll.xy`,
  wrapping by the actual shadow texture size. This includes local lights.

These requests do not enable surface features or force additional world
passes. Missing inputs have zero availability; do not sample them.

## Limits

Reflections fade at capture boundaries and cannot reveal offscreen objects.
Unknown, offscreen or sealed surfaces suppress reflections. Sprite masks cover
only the viewport. The base renderer does not add caustics or recursive light bounces.

Compare a shallow bank, deep and enclosed pools, mixed liquids, a foreground
obstacle and an object above the waterline under identical lighting. See
[runtime measurements](testing.md#runtime-performance-evidence) for timing limits.

