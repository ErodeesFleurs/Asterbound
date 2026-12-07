# Material Optical Properties

## Overview

Asterbound's material system now supports optional optical properties for enhanced lighting effects. This feature is fully backward-compatible—materials without `opticalProperties` use legacy lighting behavior.

## Configuration

Add an `opticalProperties` object to any `.material` file's `renderParameters`:

```json
{
  "materialName": "crystalglass",
  "renderParameters": {
    "radiantLight": [0, 0, 0],
    "opticalProperties": {
      "absorption": [0.06, 0.05, 0.05],
      "reflectivity": 0.35,
      "specularity": 0.85,
      "chromaticTransmission": true
    }
  }
}
```

### Fields

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `absorption` | `[R, G, B]` | *required* | Beer-Lambert attenuation coefficients per tile. Lower = more light transmission. |
| `reflectivity` | `float` | `0.5` | Diffuse bounce intensity (0..1). Higher = brighter reflected light. |
| `specularity` | `float` | `0.25` | Specular highlight strength (0..1). Higher = shinier surface. |
| `chromaticTransmission` | `bool` | `false` | Whether material hue/paint filters transmitted wavelengths. |

## Absorption Values Reference

| Material Class | Absorption [R,G,B] | Visual Effect |
|----------------|-------------------|---------------|
| Clear Glass | `[0.06, 0.05, 0.05]` | Crystal-clear transmission |
| Ice | `[0.46, 0.17, 0.11]` | Blue-biased transmission |
| Slime | `[0.78, 0.24, 0.84]` | Green translucent |
| Wood | `[0.82, 1.18, 1.62]` | Warm edge penetration |
| Metal | `[2.15, 2.45, 2.80]` | Dense shadow-casting |
| Obsidian | `[2.80, 3.05, 3.35]` | Near-opaque |

## Chromatic Transmission

When `chromaticTransmission: true`:
- Material hue shift modulates transmitted RGB wavelengths
- Paint tool colors filter light (red-painted glass transmits red, blocks blue/green)
- Useful for stained glass, colored slime, gem crystals

When `false` (default):
- Hue/paint only affects reflected albedo
- Transmitted light remains neutral

## Implementation Status

**Phase 1 (Complete)**: Core data structure and parsing
- ✅ `MaterialRenderProfile::OpticalProperties` struct
- ✅ JSON parsing with validation
- ✅ Backward-compatible (optional field)
- ✅ Unit tests

**Phase 2 (In Progress)**: Material classification tooling
- Classification script to suggest properties for existing materials
- Batch `.material.patch` generation

**Phase 3 (Planned)**: Shader integration
- Optional post-processing effect using optical properties
- Configurable intensity via graphics menu

## Modding

Mods can add optical properties to:
- Custom materials via `.material` files
- Vanilla material overrides via `.material.patch`

Example patch for vanilla glass:

```json
{
  "renderParameters": {
    "opticalProperties": {
      "absorption": [0.06, 0.05, 0.05],
      "reflectivity": 0.35,
      "specularity": 0.85,
      "chromaticTransmission": true
    }
  }
}
```

## Migration Guide

Existing materials without `opticalProperties` continue working unchanged. To adopt:

1. Add `opticalProperties` to target materials
2. Test in-game visual appearance
3. Adjust absorption/reflectivity to taste
4. Enable enhanced lighting shader (Phase 3) for full effect

## Technical Notes

- Optical properties stored in `MaterialRenderProfile`
- Parsed during material database initialization
- Zero runtime overhead when field absent
- Validation rejects non-Vec3 absorption or out-of-range scalars
