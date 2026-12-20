global modules, next, renderer, root

local function applyGroup(group, config)
  if group.enabledParameter then
    -- Groups patching another effect can control their own enable switch.
    local enabled = group.enabledDefault
    if config then enabled = config.enabled end
    for _, effect in next, group.enabledParameterEffects do
      renderer.setEffectParameter(effect, group.enabledParameter, not not enabled)
    end
  end

  local parameters = config and config.parameters
  if not parameters then return end
  for name, parameter in next, group.parameters do
    local value = parameters[name]
    if value ~= nil then
      if parameter.isPasses then
        for _, layer in next, parameter.layers do
          renderer.setPostProcessLayerPasses(layer, value)
        end
      else
        for _, effect in next, parameter.effects do
          renderer.setEffectParameter(effect, name, value)
        end
      end
    end
  end
end

local function loadConfig()
  local config = root.getConfiguration("postProcessGroups")
  for name, group in next, renderer.postProcessGroups() do
    applyGroup(group, config and config[name])
  end
end

modules.config_loader = { init = loadConfig }
