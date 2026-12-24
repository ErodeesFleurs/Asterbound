{
  lib,
  stdenv,
  fetchFromGitHub,
  cmake,
  ninja,
  sdl3,
  freetype,
  vulkan-headers,
  vulkan-loader,
}:

stdenv.mkDerivation (finalAttrs: {
  pname = "openstarbound-imgui";
  version = "1.93.1";
  src = fetchFromGitHub {
    owner = "ocornut";
    repo = "imgui";
    tag = "v${finalAttrs.version}";
    hash = "sha256-CuEeHIhNvUYhIEgsRDHHt0e1scO8dcBkoWnP6sL4wdg=";
  };

  strictDeps = true;
  nativeBuildInputs = [
    cmake
    ninja
  ];
  propagatedBuildInputs = [
    freetype
    sdl3
    vulkan-headers
    vulkan-loader
  ];
  # Its C++ API shares the program's private bundled libc++ runtime.
  cmakeFlags = [
    (lib.cmakeBool "BUILD_SHARED_LIBS" false)
    # This C++-only library has no test targets; undo generic hook defaults.
    "-UCMAKE_C_COMPILER"
    "-UBUILD_TESTING"
  ];

  postPatch = ''
    cp ${./imgui/CMakeLists.txt} CMakeLists.txt
    cp ${./imgui/imgui-config.cmake.in} imgui-config.cmake.in
    # vcpkg makes this visible to consumers that compile without imported targets.
    substituteInPlace imconfig.h \
      --replace-fail $'//#define IMGUI_ENABLE_FREETYPE\n' $'#define IMGUI_ENABLE_FREETYPE\n'
  '';

  meta = {
    description = "Dear ImGui with FreeType and SDL3/Vulkan backends";
    homepage = "https://github.com/ocornut/imgui";
    license = lib.licenses.mit;
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
      "x86_64-darwin"
      "aarch64-darwin"
    ];
  };
})
