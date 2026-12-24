#!/usr/bin/env python3
"""
Material Optical Properties Classification Tool

Analyzes existing .material files and suggests optical properties based on:
- Material name heuristics
- Footstep sound classification
- Light transparency flags
- Material health (density proxy)

Outputs .material.patch files for human review before applying.
"""

import json
import sys
from pathlib import Path
from typing import Any

# Reference optical classes from OpenStarbound PR #698
OPTICAL_CLASSES = {
    "glass": {
        "absorption": [0.06, 0.05, 0.05],
        "reflectivity": 0.35,
        "specularity": 0.85,
        "chromaticTransmission": True,
    },
    "tinted_glass": {
        "absorption": [0.68, 0.68, 0.64],
        "reflectivity": 0.30,
        "specularity": 0.72,
        "chromaticTransmission": True,
    },
    "ice": {
        "absorption": [0.46, 0.17, 0.11],
        "reflectivity": 0.66,
        "specularity": 0.80,
        "chromaticTransmission": True,
    },
    "crystal": {
        "absorption": [0.40, 0.18, 0.15],
        "reflectivity": 0.78,
        "specularity": 0.88,
        "chromaticTransmission": True,
    },
    "slime": {
        "absorption": [0.78, 0.24, 0.84],
        "reflectivity": 0.68,
        "specularity": 0.70,
        "chromaticTransmission": True,
    },
    "metal": {
        "absorption": [2.15, 2.45, 2.80],
        "reflectivity": 0.74,
        "specularity": 0.85,
        "chromaticTransmission": False,
    },
    "wood": {
        "absorption": [0.82, 1.18, 1.62],
        "reflectivity": 0.58,
        "specularity": 0.22,
        "chromaticTransmission": False,
    },
    "stone": {
        "absorption": [1.18, 1.52, 1.94],
        "reflectivity": 0.52,
        "specularity": 0.38,
        "chromaticTransmission": False,
    },
    "organic": {
        "absorption": [0.68, 1.02, 1.48],
        "reflectivity": 0.56,
        "specularity": 0.22,
        "chromaticTransmission": False,
    },
    "soil": {
        "absorption": [0.76, 1.12, 1.56],
        "reflectivity": 0.48,
        "specularity": 0.14,
        "chromaticTransmission": False,
    },
}


def classify_material(config: dict[str, Any]) -> tuple[str, dict[str, Any]]:
    """Classify a material and return suggested optical properties."""
    name = config.get("materialName", "").lower()
    render_params = config.get("renderParameters", {})
    footstep = render_params.get("footstepSound", "").lower()
    health = render_params.get("health", 4.0)
    fg_transparent = render_params.get("foregroundLightTransparent", False)

    # Glass detection
    if fg_transparent and "glass" in name:
        if "black" in name or "tinted" in name or "dark" in name:
            return "tinted_glass", OPTICAL_CLASSES["tinted_glass"]
        return "glass", OPTICAL_CLASSES["glass"]

    # Transparent but not glass -> lattice/window
    if fg_transparent and "window" in name:
        return "glass", OPTICAL_CLASSES["glass"]

    # Ice family
    if "ice" in name or "frozen" in name or "frost" in footstep:
        return "ice", OPTICAL_CLASSES["ice"]

    # Crystal/gem family
    if any(word in name for word in ["crystal", "gem", "prism", "diamond"]):
        return "crystal", OPTICAL_CLASSES["crystal"]

    # Slime/jelly family
    if any(word in name for word in ["slime", "ooze", "jelly", "gel", "mucus"]):
        return "slime", OPTICAL_CLASSES["slime"]

    # Metal family
    if any(
        word in name for word in ["metal", "steel", "iron", "copper", "gold", "silver"]
    ):
        return "metal", OPTICAL_CLASSES["metal"]
    if any(word in footstep for word in ["metal", "metallic"]):
        return "metal", OPTICAL_CLASSES["metal"]

    # Wood family
    if any(word in name for word in ["wood", "plank", "timber", "log", "bamboo"]):
        return "wood", OPTICAL_CLASSES["wood"]
    if "wood" in footstep:
        return "wood", OPTICAL_CLASSES["wood"]

    # Organic family
    if any(
        word in name for word in ["flesh", "plant", "leaf", "vine", "moss", "coral"]
    ):
        return "organic", OPTICAL_CLASSES["organic"]

    # Soil family
    if any(word in footstep for word in ["dirt", "sand", "mud", "gravel"]):
        return "soil", OPTICAL_CLASSES["soil"]

    # Dense materials (high health)
    if health >= 16.0:
        dense = OPTICAL_CLASSES["stone"].copy()
        dense["absorption"] = [2.65, 2.95, 3.30]
        dense["reflectivity"] = 0.34
        return "dense", dense

    # Default: stone
    return "stone", OPTICAL_CLASSES["stone"]


def process_material_file(
    material_path: Path, output_dir: Path, dry_run: bool = False
) -> str | None:
    """Process a single .material file and generate patch if needed."""
    try:
        with open(material_path, "r", encoding="utf-8") as f:
            config = json.load(f)
    except (OSError, ValueError, RecursionError) as e:
        return f"ERROR: {material_path}: {e}"

    # Skip if already has optical properties
    if config.get("renderParameters", {}).get("opticalProperties"):
        return None

    # Classify and generate patch
    class_name, optical_props = classify_material(config)
    material_name = config.get("materialName", material_path.stem)

    patch = {"renderParameters": {"opticalProperties": optical_props}}

    # Write patch file
    patch_path = output_dir / f"{material_path.stem}.material.patch"
    if not dry_run:
        output_dir.mkdir(parents=True, exist_ok=True)
        with open(patch_path, "w", encoding="utf-8") as f:
            json.dump(patch, f, indent=2)

    return f"CLASSIFIED: {material_name} → {class_name} → {patch_path.relative_to(output_dir.parent)}"


def main():
    if len(sys.argv) < 2:
        print(
            "Usage: classify-material-optics.py <assets-dir> [output-dir] [--dry-run]"
        )
        print("\nExample:")
        print(
            "  python3 scripts/classify-material-optics.py assets/asterbound build/material-patches"
        )
        sys.exit(1)

    assets_dir = Path(sys.argv[1])
    output_dir = (
        Path(sys.argv[2]) if len(sys.argv) > 2 else Path("build/material-patches")
    )
    dry_run = "--dry-run" in sys.argv

    if not assets_dir.exists():
        print(f"ERROR: Assets directory not found: {assets_dir}")
        sys.exit(1)

    # Find all .material files
    material_files = list(assets_dir.rglob("*.material"))
    print(f"Found {len(material_files)} material files in {assets_dir}")

    if dry_run:
        print("\n=== DRY RUN MODE (no files written) ===\n")

    results = {"classified": 0, "skipped": 0, "errors": 0}
    for material_path in sorted(material_files):
        result = process_material_file(material_path, output_dir, dry_run)
        if result:
            if result.startswith("ERROR"):
                results["errors"] += 1
            elif result.startswith("CLASSIFIED"):
                results["classified"] += 1
            print(result)
        else:
            results["skipped"] += 1

    print("\n=== Summary ===")
    print(f"Classified: {results['classified']}")
    print(f"Skipped (already has optical properties): {results['skipped']}")
    print(f"Errors: {results['errors']}")

    if not dry_run and results["classified"] > 0:
        print(f"\nGenerated patches in: {output_dir}")
        print("Review patches and apply with: git apply <patch-file>")


if __name__ == "__main__":
    main()
