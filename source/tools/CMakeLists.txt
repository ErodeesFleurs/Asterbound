add_library(star_tool_window STATIC StarToolWindow.cpp)
target_sources(
  star_tool_window
  PUBLIC FILE_SET CXX_MODULES FILES StarToolWindow.cppm
)
target_link_libraries(
  star_tool_window
  PUBLIC star_modules imgui::imgui ${STAR_SDL_TARGET}
  PRIVATE star_build_config star_application_modules ${STAR_IMGUI_BACKEND_TARGET}
)
set_target_properties(star_tool_window PROPERTIES CXX_SCAN_FOR_MODULES ON)
# The renderer archive also carries optional client SDK link dependencies.
# Only the uploader actually imports Steam functions.
if(STAR_SYSTEM_LINUX)
  target_link_options(star_tool_window INTERFACE "LINKER:--as-needed")
elseif(STAR_SYSTEM_MACOS)
  target_link_options(star_tool_window INTERFACE "LINKER:-dead_strip_dylibs")
endif()
