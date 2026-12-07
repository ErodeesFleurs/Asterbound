# Enhanced Lighting Shader - Phase 3 Implementation Guide

## Prototype Status

**Shader Implementation**: `world_enhanced.frag` - Gradient-based specular approximation
**Configuration**: `world_enhanced.config` - Adds 3 new parameters
**Test Materials**: Generated in `build/shader-test-materials/`

## Activation Instructions

### Option 1: Runtime Toggle (Recommended for Testing)

Add to `assets/asterbound/client.config.patch`:

```json
{
  "renderingConfig": {
    "effectParameters": {
      "enhancedLightingEnabled": true,
      "specularStrength": 0.5,
      "reflectivityBoost": 0.3
    }
  }
}
```

### Option 2: Replace World Effect

Rename files to activate enhanced shader:
```bash
cd assets/asterbound/rendering/effects
mv world.config world_legacy.config
mv world_enhanced.config world.config
mv vulkan/world.frag vulkan/world_legacy.frag
mv vulkan/world_enhanced.frag vulkan/world.frag
```

## Shader Algorithm

### Current Implementation (Prototype V1)

**Specular Calculation**:
- Samples light map gradient via finite differences
- Gradient magnitude → edge detection → specular intensity
- `pow(gradient * 2.0, 2.5)` concentrates highlights on sharp transitions

**Reflectivity Boost**:
- Derives material brightness from base color luminance
- Bright materials (0.299R + 0.587G + 0.114B) get higher reflectivity
- Simulates glass/crystal/metal enhanced reflection without material database access

**Limitations**:
1. No per-material `opticalProperties` lookup (requires material ID texture)
2. Gradient-based specular approximates real surface normals
3. Uniform boost across all materials (can't distinguish glass from metal)

## Performance Characteristics

**Additional Operations per Fragment**:
- 4 extra light map samples (gradient calculation)
- 3 sqrt operations (gradient magnitude)
- 1 pow operation (specular curve)

**Expected Impact**: 2-8% frame time increase depending on light complexity

## Validation Checklist

- [ ] Shader compiles without errors
- [ ] Fallback to legacy path when `enhancedLightingEnabled: false`
- [ ] Visual difference observable on bright materials
- [ ] No artifacts on dark/unlit areas
- [ ] FPS impact < 10% on reference scene
- [ ] Compatible with existing world.vert (no vertex shader changes)

## Next Development Steps

### Immediate (Complete Prototype)

1. **Material ID Texture**: Pass per-tile material specularity to shader
   - Add `materialProperties` texture binding to `world_enhanced.config`
   - Encode specularity in texture R channel (0-255 → 0.0-1.0)
   - Replace brightness-based reflectivity with real material lookup

2. **Normal Map Support**: Use actual tile texture normals instead of gradients
   - Check if material has normal map texture
   - Sample normal map if present, fall back to gradient

3. **Configuration UI**: Add Graphics menu controls
   - "Enhanced Lighting" checkbox
   - "Specular Strength" slider (0.0 - 1.0)
   - "Reflectivity Boost" slider (0.0 - 1.0)

### Advanced (Post-Validation)

4. **Chromatic Transmission**: Implement colored glass light filtering
   - Requires material `chromaticTransmission` flag in texture
   - Modulate transmitted light by material albedo

5. **Absorption Attenuation**: Multi-tile light penetration
   - Requires ray-marching or pre-computed depth texture
   - Likely too expensive for real-time

## Testing Protocol

1. **Baseline Measurement**:
   ```
   enhancedLightingEnabled: false
   Run for 60s in test world, record avg FPS
   ```

2. **Enhanced Measurement**:
   ```
   enhancedLightingEnabled: true
   specularStrength: 0.5
   reflectivityBoost: 0.3
   Run same scene for 60s, record avg FPS
   ```

3. **Visual Comparison**:
   - Screenshot glass blocks with torchlight
   - Screenshot metal walls with sunlight
   - Screenshot stone cave with player light
   - Compare highlights and brightness

4. **Artifact Check**:
   - Black screens (divide-by-zero)
   - Flickering highlights (gradient instability)
   - Over-brightening (reflectivity too high)

## Known Issues

- Gradient calculation crosses tile boundaries (may cause seams)
- No material-specific specularity yet (uniform approximation)
- Requires Vulkan backend (OpenGL version not implemented)

## Rollback Procedure

If shader causes crashes or severe artifacts:
```bash
cd assets/asterbound/rendering/effects
git checkout world.config vulkan/world.frag
```

Or set in config:
```json
{"renderingConfig": {"effectParameters": {"enhancedLightingEnabled": false}}}
```
