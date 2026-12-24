add_executable(mod_uploader WIN32 $<TARGET_OBJECTS:star_core> StarModUploader.cpp main.cpp)
target_sources(mod_uploader PRIVATE FILE_SET CXX_MODULES FILES StarModUploader.cppm)
target_link_libraries(
  mod_uploader
  PRIVATE
    star_base_modules
    star_steam_dispatch_modules
    star_tool_window
    star_build_config
    SteamApi::SteamApi
    ${STAR_TURBOJPEG_TARGET}
    $<LINK_ONLY:star_core_dependencies>
)
set_target_properties(mod_uploader PROPERTIES CXX_SCAN_FOR_MODULES ON)
