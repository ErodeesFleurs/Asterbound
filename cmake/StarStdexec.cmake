option(
  STAR_ENABLE_STDEXEC
  "Use NVIDIA/stdexec for simulation batches and task and scheduler adapters"
  OFF
)
if(NOT STAR_ENABLE_STDEXEC)
  return()
endif()

# Use local headers instead of upstream's network-enabled CMake bootstrap.
# Pin the contents so both git checkouts and extracted sources work offline.
set(
  STAR_STDEXEC_ROOT
  ""
  CACHE PATH
  "Local NVIDIA/stdexec v0.11.0 source directory"
)
block()
  set(revision fc5937a544db908edbde37c9aa67b8d308e6a788)
  set(headers "${STAR_STDEXEC_ROOT}/include")
  if(NOT STAR_STDEXEC_ROOT OR NOT EXISTS "${headers}/stdexec/execution.hpp")
    message(
      FATAL_ERROR
      "Set STAR_STDEXEC_ROOT to NVIDIA/stdexec v0.11.0 (${revision})."
    )
  endif()
  # SHA-256 of the sorted sha256sum manifest relative to include/ (LF checkout).
  file(GLOB_RECURSE files RELATIVE "${headers}" "${headers}/stdexec/*.hpp")
  list(SORT files)
  set(manifest "")
  foreach(file IN LISTS files)
    file(SHA256 "${headers}/${file}" hash)
    string(APPEND manifest "${hash}  ${file}\n")
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS "${headers}/${file}"
    )
  endforeach()
  string(SHA256 digest "${manifest}")
  set(interface "${STAR_STDEXEC_ROOT}/modules/stdexec.cppm")
  file(SHA256 "${interface}" module_digest)
  if(
    NOT
      digest
        STREQUAL
        "608faee6ed9e918f9ef2cbdc0ac707579e45933159402c2a244cace0a971dbd1"
    OR
      NOT
        module_digest
          STREQUAL
          "196d361ce3e7220fe09725cda0dd36921e572ccc6ebc44dced88abb7d284a7a9"
  )
    message(
      FATAL_ERROR
      "Expected unmodified NVIDIA/stdexec v0.11.0 (${revision}) "
      "with LF line endings."
    )
  endif()

  # The core batch provider imports only upstream stdexec. The task/scheduler
  # adapter depends on core and must not be a dependency of core itself.
  add_library(star_stdexec_provider STATIC)
  set_target_properties(star_stdexec_provider PROPERTIES CXX_SCAN_FOR_MODULES
                        ON)
  target_sources(
    star_stdexec_provider
    PUBLIC
      FILE_SET upstream
        TYPE CXX_MODULES
        BASE_DIRS "${STAR_STDEXEC_ROOT}/modules"
        FILES "${interface}"
  )
  target_include_directories(star_stdexec_provider SYSTEM PRIVATE "${headers}")
  target_compile_definitions(star_stdexec_provider PRIVATE
                             STDEXEC_BUILD_MODULES)
  target_link_libraries(
    star_stdexec_provider
    PUBLIC star_std
    PRIVATE star_build_config
  )
  target_link_libraries(star_modules PUBLIC star_stdexec_provider)
  set_property(
    SOURCE "${PROJECT_SOURCE_DIR}/core/StarSimulationBatches.cppm"
    TARGET_DIRECTORY star_modules
    APPEND PROPERTY COMPILE_DEFINITIONS STAR_ENABLE_STDEXEC=1
  )

  add_library(star_stdexec STATIC)
  target_sources(
    star_stdexec
    PUBLIC FILE_SET CXX_MODULES FILES core/StarStdexec.cppm
  )
  set_target_properties(star_stdexec PROPERTIES CXX_SCAN_FOR_MODULES ON)
  target_link_libraries(
    star_stdexec
    PUBLIC star_modules
    PRIVATE star_build_config
  )
  target_link_libraries(star_game_modules PRIVATE star_stdexec)
  set_property(
    SOURCE "${PROJECT_SOURCE_DIR}/game/StarWorldStorage.cpp"
    TARGET_DIRECTORY star_game_modules
    APPEND PROPERTY COMPILE_DEFINITIONS STAR_ENABLE_STDEXEC=1
  )
  if(BUILD_TESTING)
    target_sources(
      core_tests
      PRIVATE "${PROJECT_SOURCE_DIR}/test/core/concurrency/stdexec_test.cpp"
    )
    target_link_libraries(core_tests PRIVATE star_stdexec)
    target_link_libraries(game_logic_tests PRIVATE star_stdexec)
    set_property(SOURCE
                 "${PROJECT_SOURCE_DIR}/test/integration/simulation/simulation_differential_test.cpp"
                 TARGET_DIRECTORY game_logic_tests APPEND PROPERTY
                 COMPILE_DEFINITIONS STAR_ENABLE_STDEXEC=1)
  endif()
endblock()
