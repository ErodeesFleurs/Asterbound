# Renderer

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `renderer` table is accessible from almost every client-side script and allows configuring shaders.

Calls belong to the client application owner. Graphics-state reads and scriptable parameter writes use an ordered main-thread barrier and may wait for pending presentation. Getters observe preceding writes. A scriptable parameter type mismatch raises an error in the setter itself: `pcall` can catch it without invalidating later frames.

---

#### `void` renderer.setPostProcessGroupEnabled(`String` group, `bool` enabled, [`bool` save])

Enables or disables a post process shader group. If save is true, this change is saved to configuration as well.

---

#### `bool` renderer.postProcessGroupEnabled(`String` group)

Returns true if the specified post process group is enabled.

---

#### `Json` renderer.postProcessGroups()

Returns every post process group. Identical to grabbing them from client.config with root.assetJson.

---

#### `void` renderer.setEffectParameter(`String` effectName, `String` parameterName, `Json` value)

Sets the specified scriptable parameter of the specified shader effect to the provided value. 
This is accessed from the shader as a uniform and must be defined in the effect's configuration.

The setter resolves the declared type, converts numeric Lua values for `int` parameters (truncating fractions toward zero), and applies the value in one ordered main-thread transaction. Other type mismatches raise immediately and leave the previous value unchanged. Missing effects or parameters remain no-ops; their getters return `nil`.

---

#### `Json` renderer.getEffectParameter(`String` effectName, `String` parameterName)

Returns the specified scriptable parameter of the specified shader effect.

---

#### `void` renderer.setTexture(`String` name, `Variant<Image, String>` imageOrPath)

Replaces the pixels and dimensions of a [shared Vulkan texture](../../json/README.md#shared-vulkan-textures)
for all effects that bind it. Set `"scriptable": true` on the entry in
`/rendering/vulkan.config` under `textures`, not on the individual effect.
Names are case-sensitive. An unknown, private or non-scriptable texture (including
`lightMap`) raises a Lua error before any asset lookup.

```lua
renderer.setTexture("myMod.mask", "/textures/mask.png?flipx")
local image = root.assetImage("/textures/mask.png")
image:set(0, 0, {255, 0, 0, 255})
renderer.setTexture("myMod.mask", image)
```

Paths use the same asset lookup, frames, directives and configured missing-image
fallback as `root.assetImage`. The renderer snapshots the image at the call;
editing it later has no effect until the next upload. The write is ordered with
draws, not a wait for GPU completion. Upload only when pixels change and
republish after an asset reload.

---

#### `unsigned` renderer.framesSkipped()

Returns the number of update ticks processed since the last rendered frame. The counter resets to `0` at the start of each render, so a non-zero value means rendering is falling behind simulation.

---

#### `RendererGpuTimings` or `nil` renderer.gpuTimings()

Polls the latest completed GPU frame without waiting for the renderer. Each call requests timing for the next two seconds, independently of the debug HUD. Stop polling to let the request expire. The first call (including after expiry) returns `nil`, as do unsupported devices and polls without a new reading. Each script's `renderer` table sees a reading at most once; consecutive identical readings are combined.

All fields are **milliseconds**: `total`, `world`, `postProcess`, `terrainShadow`, `terrainBounce`, `worldReflection`, `waterSpriteMask`, `water` and `other`. Pass times are summed across the frame. `postProcess` covers **all** effects marked `postProcess: true`, not just the calling mod. `other` includes clears, copies and unclassified work. These asynchronous GPU times are not CPU time or display latency.

For example, poll every 0.5 seconds while adaptive quality is enabled. On older clients or when a sample is missing, keep the current quality rather than treating the cost as zero.

```lua
local sample = renderer.gpuTimings and renderer.gpuTimings()
if sample then
  sb.logInfo("Post-processing: %s ms of %s ms GPU", sample.postProcess, sample.total)
end
```

---

#### `void` renderer.setPostProcessLayerPasses(`String` layer, `unsigned` passes)

Sets the number of rendering passes for a post-process layer. The change applies to later frames. An unknown layer name raises an error.
