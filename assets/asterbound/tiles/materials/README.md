# Material optics patches

These `.material.patch` files add [optical properties](../../../../doc/json/material-optical-properties.md)
to vanilla materials. The engine merges them automatically. For activation and
visual limits see [surface effects](../../../../doc/enhanced-lighting-shader.md).

## Regeneration

From the repository root, point the [classifier](../../../../scripts/classify-material-optics.py)
at unpacked vanilla assets and use a fresh output directory:

```sh
python3 scripts/classify-material-optics.py /path/to/unpacked-assets build/new-patches
```

Names, footstep sounds, transparency and health are heuristics, not measured
properties. Review the generated values against the artwork and existing
patches before copying selected files here. Keep manual adjustments when
regenerating. See [crystal](crystalblock.material.patch) and [copper](copperblock.material.patch).
