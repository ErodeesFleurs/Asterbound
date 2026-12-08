# Material optical properties

Materials can add optional optical data under `renderParameters`:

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
|---|---|---|
| `absorption` | Required | Three finite, nonnegative channel attenuation coefficients |
| `reflectivity` | `0.5` | Surface reflected-light contribution, finite [0,1] |
| `specularity` | `0.25` | Surface highlight strength, finite [0,1] |
| `chromaticTransmission` | `false` | Include the rendered material color in local transmitted-light shading |

Enable **MATERIAL OPTICS** in Graphics and select Apply. Per-tile GPU maps carry
the parsed properties to the active world shader. Background and foreground
materials are separate; entities and particles do not inherit their settings.
Without metadata, or with the option disabled, original shading is preserved.

Absorption and transmission here affect local rendered surface shading.
They do not change the CPU light propagation solver, gameplay light queries,
server behavior or illumination behind arbitrarily thick walls.

`.material.patch` files merge normally; no unpacking or manual asset merging is
required. `scripts/classify-material-optics.py` can suggest values for review,
but its name-based classifications are not measured physical properties.

Liquids opt in separately through a top-level `opticalProperties` object;
their water pass uses fill, open surface height, occlusion and depth data.
See the [surface effects guide](enhanced-lighting-shader.md) and bundled water
liquid patch for activation and limitations.

