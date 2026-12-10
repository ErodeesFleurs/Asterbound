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
Without metadata a material gets no optical tint or sheen, but can still receive
cast shadows and indirect light when **MATERIAL OPTICS** is on. Disable the
option to restore the original dry terrain shading.

Absorption and tint affect at most 15% of each lit surface channel; the sprite
keeps its painted diffuse color. In bright light, reflectivity and specularity
add up to 8% of that channel's original lit value, never a white overlay.
They do not change the CPU light propagation solver, gameplay light queries,
server behavior or illumination behind arbitrarily thick walls.

`.material.patch` files merge normally; no unpacking or manual asset merging is
required. `scripts/classify-material-optics.py` can suggest values for review,
but its name-based classifications are not measured physical properties.

Liquids opt in separately through a top-level `opticalProperties` object;
their water pass uses fill, open surface height, occlusion and depth data.
See the [surface effects guide](enhanced-lighting-shader.md) and the bundled
per-liquid patches for activation and limitations.

