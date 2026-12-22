# Material and liquid optical properties

[JSON reference](README.md) · [Graphics settings and effects](../enhanced-lighting-shader.md) · [Patch generation](../../assets/asterbound/tiles/materials/README.md)

Use `renderParameters.opticalProperties` for terrain and top-level
`opticalProperties` for liquids. A missing or `null` object opts out. The
fields inside an object have different defaults for the two formats.

## Materials

Example `.material.patch`:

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

| Field | Default | Meaning |
| --- | --- | --- |
| `absorption` | Required | Three finite, nonnegative RGB attenuation coefficients |
| `reflectivity` | `0.5` | Reflected-light contribution, finite in [0, 1] |
| `specularity` | `0.25` | Highlight strength, finite in [0, 1] |
| `chromaticTransmission` | `false` | Include the rendered material color in transmitted light |

Absorption and tint affect at most 15% of each lit channel. In bright light,
reflection and highlights add up to 8% of its original lit value. A material
without metadata can still receive cast shadows and indirect light.

## Liquids

See the bundled [water patch](../../assets/asterbound/liquids/water.liquid.patch)
for a complete `.liquid.patch`. These values belong to the liquid, not the
client's global water controls.

| Field | Default | Accepted values |
| --- | --- | --- |
| `absorption` | `[0, 0, 0]` | Three finite, nonnegative RGB coefficients |
| `reflectivity` | `0.5` | Finite in [0, 1] |
| `refractionStrength` | `0` | Finite, nonnegative and representable as a float |
| `roughness` | `0.5` | Finite in [0, 1] |
