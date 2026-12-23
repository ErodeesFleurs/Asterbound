# Reuse the registry's split TurboJPEG feature and platform fixes.
string(
  CONCAT registry_sha512
  "289668083e7f49ba59b49398707c5a93e40fcaa07d65e3f8247f496cf46004f9"
  "1d0061d533b6a8938930817c37f87a586be681561c6626f1fa058c1dfe81f077"
)
vcpkg_from_github(
  OUT_SOURCE_PATH upstream
  REPO microsoft/vcpkg
  REF 5e7b2816be2a4e2046bab384277689402e32f2c9
  SHA512 "${registry_sha512}"
  PATCHES update-source.patch
)
set(overlay_port_dir "${CURRENT_PORT_DIR}")
set(CURRENT_PORT_DIR "${upstream}/ports/libjpeg-turbo")
include("${CURRENT_PORT_DIR}/portfile.cmake")
set(CURRENT_PORT_DIR "${overlay_port_dir}")
