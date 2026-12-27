---@meta

--- renderer API
---@class renderer
renderer = {}

--- Enables or disables a post process shader group. If save is true, this change is saved to configuration as well. ---
---@param group string
---@param enabled boolean
---@param save? boolean
function renderer.setPostProcessGroupEnabled(group, enabled, save) end

--- Returns true if the specified post process group is enabled. ---
---@param group string
---@return boolean
function renderer.postProcessGroupEnabled(group) end

--- Returns every post process group. Identical to grabbing them from client.config with root.assetJson. ---
---@return Json
function renderer.postProcessGroups() end

--- Sets the specified scriptable parameter of the specified shader effect to the provided value. This is accessed from the shader as a uniform and must be defined in the effect's configuration. ---
--- One ordered main-thread transaction; numeric int values truncate toward zero. Other type mismatches raise immediately without changing the previous value and can be caught with pcall.
---@param effectName string
---@param parameterName string
---@param value number|boolean|number[]
function renderer.setEffectParameter(effectName, parameterName, value) end

--- Returns the specified scriptable parameter of the specified shader effect.
--- Waits for preceding graphics-state writes before returning.
---@param effectName string
---@param parameterName string
---@return Json
function renderer.getEffectParameter(effectName, parameterName) end

--- Replaces a scriptable shared texture for subsequent draws. Snapshots the pixels at the call.
--- Unknown, private and non-scriptable names raise an error. Republish after asset reload.
---@param name string Case-sensitive key in /rendering/vulkan.config textures.
---@param imageOrPath Image|string Image or image asset path, including frames and directives.
function renderer.setTexture(name, imageOrPath) end

---@return unsigned
function renderer.framesSkipped() end

--- Completed GPU pass durations in milliseconds, summed across the whole frame.
---@class RendererGpuTimings
---@field total number
---@field world number
---@field postProcess number
---@field terrainShadow number
---@field terrainBounce number
---@field worldReflection number
---@field waterSpriteMask number
---@field water number
---@field other number

--- Poll for a new completed sample without waiting. Each call requests timing for two seconds.
--- Returns nil on first poll, after a gap, if unsupported or if no distinct sample is ready.
---@return RendererGpuTimings?
function renderer.gpuTimings() end

--- Sets the number of rendering passes for a post-process layer.
---@param layer string
---@param passes unsigned
function renderer.setPostProcessLayerPasses(layer, passes) end
