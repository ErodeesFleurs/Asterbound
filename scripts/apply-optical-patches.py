#!/usr/bin/env python3
"""
Apply generated optical property patches to .material files.

Merges .material.patch JSON into corresponding .material files,
preserving all existing fields and only adding opticalProperties.
"""

import json
import sys
from pathlib import Path
from typing import Any


def deep_merge(base: dict[str, Any], patch: dict[str, Any]) -> dict[str, Any]:
    """Recursively merge patch into base, preserving base values."""
    result = base.copy()
    for key, value in patch.items():
        if key in result and isinstance(result[key], dict) and isinstance(value, dict):
            result[key] = deep_merge(result[key], value)
        else:
            result[key] = value
    return result


def apply_patch(material_path: Path, patch_path: Path) -> bool:
    """Apply a single patch to a material file."""
    try:
        with open(material_path, "r", encoding="utf-8") as f:
            material = json.load(f)
        with open(patch_path, "r", encoding="utf-8") as f:
            patch = json.load(f)

        if not isinstance(material, dict) or not isinstance(patch, dict):
            raise TypeError("Material and patch must be JSON objects")

        # Merge patch into material
        updated = deep_merge(material, patch)

        # Write back to material file
        with open(material_path, "w", encoding="utf-8") as f:
            json.dump(updated, f, indent=2)

        return True
    except (OSError, TypeError, ValueError, RecursionError) as e:
        print(f"ERROR applying {patch_path.name} to {material_path}: {e}")
        return False


def main():
    if len(sys.argv) < 3:
        print("Usage: apply-optical-patches.py <patch-dir> <materials-dir>")
        print("\nExample:")
        print("  python3 scripts/apply-optical-patches.py \\")
        print("    build/mod-test-optical-patches \\")
        print("    ~/.local/share/asterbound/mod_test/unpacked/tiles/materials")
        sys.exit(1)

    patch_dir = Path(sys.argv[1])
    materials_dir = Path(sys.argv[2])

    if not patch_dir.exists():
        print(f"ERROR: Patch directory not found: {patch_dir}")
        sys.exit(1)
    if not materials_dir.exists():
        print(f"ERROR: Materials directory not found: {materials_dir}")
        sys.exit(1)

    patches = list(patch_dir.glob("*.material.patch"))
    print(f"Found {len(patches)} patches in {patch_dir}")

    applied = 0
    skipped = 0
    errors = 0

    for patch_path in sorted(patches):
        material_name = patch_path.stem.replace(".material", "")
        material_path = materials_dir / f"{material_name}.material"

        if not material_path.exists():
            print(f"SKIP: {material_name} (material file not found)")
            skipped += 1
            continue

        if apply_patch(material_path, patch_path):
            print(f"APPLIED: {material_name}")
            applied += 1
        else:
            errors += 1

    print("\n=== Summary ===")
    print(f"Applied: {applied}")
    print(f"Skipped: {skipped}")
    print(f"Errors: {errors}")


if __name__ == "__main__":
    main()
