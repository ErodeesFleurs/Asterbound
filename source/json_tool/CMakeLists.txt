add_library(star_json_tool STATIC common.cpp)
target_sources(
  star_json_tool
  PUBLIC FILE_SET CXX_MODULES FILES json_tool.cppm
  INTERFACE $<TARGET_OBJECTS:star_core>
)
target_include_directories(
  star_json_tool
  PUBLIC ${STAR_EXTERN_INCLUDES} ${STAR_CORE_INCLUDES}
)
target_link_libraries(
  star_json_tool
  PUBLIC star_modules
  PRIVATE star_build_config $<LINK_ONLY:star_core_dependencies>
)
set_target_properties(star_json_tool PROPERTIES CXX_SCAN_FOR_MODULES ON)

add_executable(json_tool json_tool.cpp)
target_link_libraries(json_tool PRIVATE star_json_tool star_build_config)
set_target_properties(json_tool PROPERTIES CXX_SCAN_FOR_MODULES ON)
# A full Nix build's global search path also references the client SDKs.
if(DEFINED ENV{ASTERBOUND_CORE_RPATH})
  set_target_properties(
    json_tool
    PROPERTIES
      BUILD_RPATH "$ENV{ASTERBOUND_CORE_RPATH}"
      INSTALL_RPATH "$ENV{ASTERBOUND_CORE_RPATH}"
  )
endif()

if(STAR_BUILD_GUI)
  add_executable(json_editor editor_gui.cpp)
  target_sources(json_editor PRIVATE FILE_SET CXX_MODULES FILES editor_gui.cppm)
  target_link_libraries(
    json_editor
    PRIVATE star_json_tool star_tool_window star_build_config
  )
  set_target_properties(json_editor PROPERTIES CXX_SCAN_FOR_MODULES ON)
endif()
