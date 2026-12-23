# Use the pinned recipe with Vulkan windowing and corrected MinGW metadata.
string(
  CONCAT registry_sha512
  "4880d3ba45ba526f1d4f116019bf1f533ef63e0aee8fc2ee4a27275446c15d6e"
  "6dc8ed1a5fb6b4a60bad4230e3693542fe0c37a1b236725f141a120d6b3c0c4d"
)
vcpkg_from_github(
  OUT_SOURCE_PATH upstream
  REPO microsoft/vcpkg
  REF 9eec002df1cd109f8f104cd966a763daf9751489
  SHA512 "${registry_sha512}"
  PATCHES configure-vulkan-platform.patch
)
set(
  ASTERBOUND_SDL_IMPLIB_PATCH
  "${CURRENT_PORT_DIR}/mingw-import-library.patch"
)
set(
  ASTERBOUND_SDL_WAYLAND_WITHOUT_EGL_PATCH
  "${CURRENT_PORT_DIR}/wayland-without-egl.patch"
)
set(overlay_port_dir "${CURRENT_PORT_DIR}")
set(CURRENT_PORT_DIR "${upstream}/ports/sdl3")
include("${CURRENT_PORT_DIR}/portfile.cmake")
set(CURRENT_PORT_DIR "${overlay_port_dir}")
