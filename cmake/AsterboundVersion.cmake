# Root version.json owns product, bundled asset and base-game versions.
get_filename_component(asterbound_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(asterbound_version_file "${asterbound_root}/version.json")
file(READ "${asterbound_version_file}" asterbound_metadata)
string(JSON ASTERBOUND_VERSION GET "${asterbound_metadata}" version)
string(JSON ASTERBOUND_ASSET_VERSION GET "${asterbound_metadata}" assetVersion)
string(JSON STARBOUND_VERSION GET "${asterbound_metadata}" starboundVersion)
if(NOT ASTERBOUND_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+[.][0-9]+$")
  message(
    FATAL_ERROR
    "Expected four decimal product version components: ${ASTERBOUND_VERSION}"
  )
endif()
string(REPLACE "." ";" version_parts "${ASTERBOUND_VERSION}")
foreach(part IN LISTS version_parts)
  if(
    part GREATER 65535
    OR part MATCHES "^0[0-9]"
    OR part MATCHES "^[0-9][0-9][0-9][0-9][0-9][0-9]"
  )
    message(FATAL_ERROR "Invalid Windows version component: ${part}")
  endif()
endforeach()

if(NOT CMAKE_SCRIPT_MODE_FILE)
  set_property(
    DIRECTORY
    APPEND
    PROPERTY CMAKE_CONFIGURE_DEPENDS "${asterbound_version_file}"
  )
endif()

foreach(bundle asterbound asterbound-compat)
  set(asset_metadata_file "${asterbound_root}/assets/${bundle}/_metadata")
  file(READ "${asset_metadata_file}" asset_metadata)
  string(JSON asset_version GET "${asset_metadata}" version)
  if(NOT asset_version STREQUAL ASTERBOUND_ASSET_VERSION)
    if(ASTERBOUND_SYNC_ASSET_VERSIONS)
      string(
        REGEX MATCHALL "\"version\"[ \t\r\n]*:"
        version_keys
        "${asset_metadata}"
      )
      list(LENGTH version_keys key_count)
      if(
        NOT key_count EQUAL 1
        OR NOT ASTERBOUND_ASSET_VERSION MATCHES "^[A-Za-z0-9._+-]+$"
      )
        message(
          FATAL_ERROR
          "Cannot safely patch version in ${asset_metadata_file}"
        )
      endif()
      string(
        REGEX REPLACE "(\"version\"[ \t\r\n]*:[ \t\r\n]*)\"[^\"]*\""
        "\\1\"${ASTERBOUND_ASSET_VERSION}\""
        updated
        "${asset_metadata}"
      )
      string(JSON patched_version GET "${updated}" version)
      if(NOT patched_version STREQUAL ASTERBOUND_ASSET_VERSION)
        message(
          FATAL_ERROR
          "Top-level version was not updated in ${asset_metadata_file}"
        )
      endif()
      set(asset_metadata "${updated}")
      file(WRITE "${asset_metadata_file}" "${asset_metadata}")
      message(
        STATUS
        "Updated ${bundle} assets: "
        "${asset_version} -> ${ASTERBOUND_ASSET_VERSION}"
      )
    else()
      message(
        FATAL_ERROR
        "${asset_metadata_file} has version ${asset_version}; "
        "version.json requires ${ASTERBOUND_ASSET_VERSION}.\n"
        "Run cmake -DASTERBOUND_SYNC_ASSET_VERSIONS=ON "
        "-P cmake/AsterboundVersion.cmake from the repository root."
      )
    endif()
  endif()
  if(NOT CMAKE_SCRIPT_MODE_FILE)
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS "${asset_metadata_file}"
    )
  endif()
endforeach()
