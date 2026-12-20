# External CMake commands used by the Qt tools and vcpkg overlay ports.
command_definitions = {
    "qt6_import_plugins": {
        "front_positional_arguments": ["target"],
        "options": ["NO_DEFAULT"],
        "multi_value_keywords": [
            "INCLUDE",
            "EXCLUDE",
            "INCLUDE_BY_TYPE",
            "EXCLUDE_BY_TYPE",
        ],
    },
    "vcpkg_from_github": {
        "one_value_keywords": ["OUT_SOURCE_PATH", "REPO", "REF", "SHA512"],
        "multi_value_keywords": ["PATCHES"],
    },
}
