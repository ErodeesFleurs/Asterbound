# Keep the registry's CMake wrapper and platform packaging. The new release
# already includes the pkg-config fix for static C++ builds.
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
  PATCHES update-source.patch
)
set(overlay_port_dir "${CURRENT_PORT_DIR}")
set(CURRENT_PORT_DIR "${upstream}/ports/mimalloc")
include("${CURRENT_PORT_DIR}/portfile.cmake")
set(CURRENT_PORT_DIR "${overlay_port_dir}")
