# The project vendors the C declarations and C++ wrappers, not SDK headers in
# the native library prefix. The include root is used as "discord/discord.h".
get_filename_component(
  DISCORD_API_INCLUDE_DIR
  "${CMAKE_CURRENT_LIST_DIR}/../source/application"
  ABSOLUTE
)
if(
  NOT EXISTS "${DISCORD_API_INCLUDE_DIR}/discord/discord.h"
  OR NOT EXISTS "${DISCORD_API_INCLUDE_DIR}/discord/ffi.h"
)
  set(DISCORD_API_INCLUDE_DIR DISCORD_API_INCLUDE_DIR-NOTFOUND)
endif()

find_library(DISCORD_API_LIBRARY NAMES discord_game_sdk discord_game_sdk.dylib)
if(NOT EXISTS "${DISCORD_API_LIBRARY}" OR IS_DIRECTORY "${DISCORD_API_LIBRARY}")
  set(DISCORD_API_LIBRARY DISCORD_API_LIBRARY-NOTFOUND)
endif()

set(_discord_required_vars DISCORD_API_LIBRARY DISCORD_API_INCLUDE_DIR)
if(WIN32)
  get_filename_component(
    _discord_library_directory
    "${DISCORD_API_LIBRARY}"
    DIRECTORY
  )
  find_file(
    DISCORD_API_RUNTIME
    NAMES discord_game_sdk.dll
    HINTS "${_discord_library_directory}" "${_discord_library_directory}/../bin"
  )
  if(
    NOT EXISTS "${DISCORD_API_RUNTIME}"
    OR IS_DIRECTORY "${DISCORD_API_RUNTIME}"
  )
    set(DISCORD_API_RUNTIME DISCORD_API_RUNTIME-NOTFOUND)
  endif()
  list(APPEND _discord_required_vars DISCORD_API_RUNTIME)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  DiscordApi
  REQUIRED_VARS ${_discord_required_vars}
)

if(DiscordApi_FOUND AND NOT TARGET DiscordApi::DiscordApi)
  # The lobby test exercises the wrapper against its own DiscordCreate.
  add_library(DiscordApi::Headers INTERFACE IMPORTED)
  set_target_properties(
    DiscordApi::Headers
    PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${DISCORD_API_INCLUDE_DIR}"
  )

  add_library(DiscordApi::DiscordApi SHARED IMPORTED)
  target_link_libraries(DiscordApi::DiscordApi INTERFACE DiscordApi::Headers)
  if(WIN32)
    set_target_properties(
      DiscordApi::DiscordApi
      PROPERTIES
        IMPORTED_IMPLIB "${DISCORD_API_LIBRARY}"
        IMPORTED_LOCATION "${DISCORD_API_RUNTIME}"
    )
  else()
    set_target_properties(
      DiscordApi::DiscordApi
      PROPERTIES IMPORTED_LOCATION "${DISCORD_API_LIBRARY}"
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      # The SDK lacks a SONAME. Keep its absolute path out of DT_NEEDED.
      set_target_properties(
        DiscordApi::DiscordApi
        PROPERTIES IMPORTED_NO_SONAME TRUE
      )
    endif()
  endif()
endif()

mark_as_advanced(DISCORD_API_LIBRARY DISCORD_API_RUNTIME)
unset(_discord_library_directory)
unset(_discord_required_vars)
