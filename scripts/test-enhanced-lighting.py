#!/usr/bin/env python3
"""
Test enhanced lighting shader with synthetic materials.

Creates test materials with known optical properties and verifies
shader produces expected visual changes when enabled vs disabled.
"""

import json
from pathlib import Path

TEST_MATERIALS = {
    "test_glass": {
        "materialName": "testglass",
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "renderParameters": {
            "representativePiece": "test.png:default",
            "radiantLight": [0, 0, 0],
            "opticalProperties": {
                "absorption": [0.06, 0.05, 0.05],
                "reflectivity": 0.35,
                "specularity": 0.85,
                "chromaticTransmission": True
            }
        }
    },
    "test_metal": {
        "materialName": "testmetal",
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "renderParameters": {
            "representativePiece": "test.png:default",
            "radiantLight": [0, 0, 0],
            "opticalProperties": {
                "absorption": [2.15, 2.45, 2.80],
                "reflectivity": 0.74,
                "specularity": 0.85,
                "chromaticTransmission": False
            }
        }
    },
    "test_stone": {
        "materialName": "teststone",
        "renderTemplate": "/tiles/classicmaterialtemplate.config",
        "renderParameters": {
            "representativePiece": "test.png:default",
            "radiantLight": [0, 0, 0],
            "opticalProperties": {
                "absorption": [1.18, 1.52, 1.94],
                "reflectivity": 0.52,
                "specularity": 0.38,
                "chromaticTransmission": False
            }
        }
    }
}

def generate_test_materials(output_dir: Path):
    """Generate synthetic test materials."""
    output_dir.mkdir(parents=True, exist_ok=True)
    
    for name, config in TEST_MATERIALS.items():
        material_path = output_dir / f"{name}.material"
        with open(material_path, 'w', encoding='utf-8') as f:
            json.dump(config, f, indent=2)
        print(f"Generated: {material_path}")

def generate_test_config(output_dir: Path):
    """Generate shader test configuration."""
    test_config = {
        "scenarios": [
            {
                "name": "baseline",
                "enhancedLightingEnabled": False,
                "materials": ["testglass", "testmetal", "teststone"]
            },
            {
                "name": "enhanced_low",
                "enhancedLightingEnabled": True,
                "specularStrength": 0.3,
                "reflectivityBoost": 0.2,
                "materials": ["testglass", "testmetal", "teststone"]
            },
            {
                "name": "enhanced_high",
                "enhancedLightingEnabled": True,
                "specularStrength": 0.7,
                "reflectivityBoost": 0.5,
                "materials": ["testglass", "testmetal", "teststone"]
            }
        ],
        "expected_differences": {
            "testglass": {
                "enhanced_vs_baseline": "Brighter highlights near edges, increased overall brightness due to high reflectivity"
            },
            "testmetal": {
                "enhanced_vs_baseline": "Strong specular highlights, metallic appearance"
            },
            "teststone": {
                "enhanced_vs_baseline": "Subtle highlights only, minimal visual change"
            }
        }
    }
    
    config_path = output_dir / "shader_test_scenarios.json"
    with open(config_path, 'w', encoding='utf-8') as f:
        json.dump(test_config, f, indent=2)
    print(f"Generated: {config_path}")

if __name__ == "__main__":
    output = Path("build/shader-test-materials")
    generate_test_materials(output)
    generate_test_config(output)
    
    print("\n=== Next Steps ===")
    print("1. Copy test materials to: assets/asterbound/materials/")
    print("2. Enable enhanced shader: use world_enhanced.config instead of world.config")
    print("3. In-game: Toggle 'enhancedLightingEnabled' via console or config")
    print("4. Visual verification: Compare glass/metal/stone appearance")
    print("5. Performance: Monitor FPS with enhanced enabled vs disabled")
