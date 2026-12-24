# External CMake commands used by vcpkg overlay ports.
command_definitions = {
    "vcpkg_from_github": {
        "one_value_keywords": ["OUT_SOURCE_PATH", "REPO", "REF", "SHA512"],
        "multi_value_keywords": ["PATCHES"],
    },
}
