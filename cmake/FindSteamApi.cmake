if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(_steam_library_name steam_api64)
else()
  set(_steam_library_name steam_api)
endif()

find_library(STEAM_API_LIBRARY NAMES "${_steam_library_name}")
find_path(STEAM_API_INCLUDE_DIR NAMES steam/steam_api.h)
if(
  NOT EXISTS "${STEAM_API_INCLUDE_DIR}/steam/steam_api.h"
  OR NOT EXISTS "${STEAM_API_INCLUDE_DIR}/steam/steam_api_flat.h"
)
  # A cached include path can outlive the SDK installation.
  set(STEAM_API_INCLUDE_DIR STEAM_API_INCLUDE_DIR-NOTFOUND)
endif()
if(NOT EXISTS "${STEAM_API_LIBRARY}" OR IS_DIRECTORY "${STEAM_API_LIBRARY}")
  set(STEAM_API_LIBRARY STEAM_API_LIBRARY-NOTFOUND)
endif()

set(_steam_required_vars STEAM_API_LIBRARY STEAM_API_INCLUDE_DIR)
if(WIN32)
  get_filename_component(
    _steam_library_directory
    "${STEAM_API_LIBRARY}"
    DIRECTORY
  )
  find_file(
    STEAM_API_RUNTIME
    NAMES "${_steam_library_name}.dll"
    HINTS "${_steam_library_directory}" "${_steam_library_directory}/../bin"
  )
  if(NOT EXISTS "${STEAM_API_RUNTIME}" OR IS_DIRECTORY "${STEAM_API_RUNTIME}")
    set(STEAM_API_RUNTIME STEAM_API_RUNTIME-NOTFOUND)
  endif()
  list(APPEND _steam_required_vars STEAM_API_RUNTIME)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  SteamApi
  REQUIRED_VARS ${_steam_required_vars}
)

if(SteamApi_FOUND AND NOT TARGET SteamApi::SteamApi)
  # The manual-dispatch test supplies its own C ABI and only uses the headers.
  add_library(SteamApi::Headers INTERFACE IMPORTED)
  set_target_properties(
    SteamApi::Headers
    PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${STEAM_API_INCLUDE_DIR}"
  )

  add_library(SteamApi::SteamApi SHARED IMPORTED)
  target_link_libraries(SteamApi::SteamApi INTERFACE SteamApi::Headers)
  if(WIN32)
    set_target_properties(
      SteamApi::SteamApi
      PROPERTIES
        IMPORTED_IMPLIB "${STEAM_API_LIBRARY}"
        IMPORTED_LOCATION "${STEAM_API_RUNTIME}"
    )
  else()
    set_target_properties(
      SteamApi::SteamApi
      PROPERTIES IMPORTED_LOCATION "${STEAM_API_LIBRARY}"
    )
  endif()
endif()

mark_as_advanced(STEAM_API_LIBRARY STEAM_API_INCLUDE_DIR STEAM_API_RUNTIME)
unset(_steam_library_name)
unset(_steam_library_directory)
unset(_steam_required_vars)
