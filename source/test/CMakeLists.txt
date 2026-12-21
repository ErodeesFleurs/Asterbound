find_package(GTest 1.17 CONFIG REQUIRED GLOBAL)
get_target_property(gtest_library_type GTest::gtest TYPE)
if(NOT gtest_library_type STREQUAL "STATIC_LIBRARY")
  message(
    FATAL_ERROR
    "Asterbound tests need a static GTest::gtest built with the engine's "
    "xclang/libc++ profile."
  )
endif()

set(
  star_core_tests_SOURCES
  core_tests_main.cpp
  engine_kernel_test.cpp
  execution_test.cpp
  world_budget_test.cpp
  task_test.cpp
  a_star_test.cpp
  algorithm_test.cpp
  array_test.cpp
  asset_path_test.cpp
  audio_test.cpp
  bi_map_test.cpp
  block_allocator_test.cpp
  blocks_along_line_test.cpp
  btree_database_test.cpp
  btree_test.cpp
  byte_array_test.cpp
  clock_test.cpp
  color_test.cpp
  container_test.cpp
  curve25519_test.cpp
  directory_watch_test.cpp
  dynamic_lib_test.cpp
  encode_test.cpp
  exception_test.cpp
  file_native_test.cpp
  file_test.cpp
  font_bitmap_test.cpp
  gtest_compatibility_test.cpp
  hash_test.cpp
  hash_append_test.cpp
  host_address_test.cpp
  id_map_test.cpp
  image_directive_pipeline_test.cpp
  image_processing_test.cpp
  image_scaling_test.cpp
  image_storage_test.cpp
  ref_ptr_test.cpp
  json_test.cpp
  json_contract_test.cpp
  json_path_patch_test.cpp
  path_embed_test.cpp
  flat_hash_test.cpp
  formatted_json_test.cpp
  line_test.cpp
  lexical_cast_test.cpp
  list_contract_test.cpp
  list_slice_test.cpp
  log_map_test.cpp
  lua_test.cpp
  lua_json_test.cpp
  lua_syntax_test.cpp
  math_test.cpp
  memory_test.cpp
  multi_table_test.cpp
  native_runtime_stdio_test.cpp
  net_states_test.cpp
  observer_stream_test.cpp
  ordered_map_test.cpp
  ordered_set_test.cpp
  periodic_test.cpp
  poly_test.cpp
  perlin_test.cpp
  random_test.cpp
  random_point_test.cpp
  rect_test.cpp
  rpc_promise_test.cpp
  serialization_test.cpp
  set_test.cpp
  secure_random_test.cpp
  set_storage_test.cpp
  spatial_hash_2d_test.cpp
  static_vector_test.cpp
  small_vector_test.cpp
  sha_test.cpp
  shell_parse.cpp
  string_test.cpp
  string_view_storage_test.cpp
  string_contract_test.cpp
  string_wide_test.cpp
  strong_typedef_test.cpp
  thread_test.cpp
  worker_pool_test.cpp
  weighted_pool_test.cpp
  variant_test.cpp
  vlq_test.cpp
  vector_test.cpp
)
add_executable(
  core_tests
  $<TARGET_OBJECTS:star_extern>
  $<TARGET_OBJECTS:star_core>
  ${star_core_tests_SOURCES}
)
target_sources(
  core_tests
  PRIVATE FILE_SET CXX_MODULES FILES StarTestVectorComparison.cppm
)
if(UNIX)
  target_sources(core_tests PRIVATE signal_handler_test.cpp)
elseif(WIN32)
  target_sources(core_tests PRIVATE signal_handler_windows_test.cpp)
endif()
add_dependencies(core_tests star_dynamic_lib_fixture)
target_compile_definitions(
  core_tests
  PRIVATE STAR_DYNAMIC_LIB_FIXTURE="$<TARGET_FILE:star_dynamic_lib_fixture>"
)
set(bundled_assets "${PROJECT_SOURCE_DIR}/../assets/asterbound")
set_property(
  SOURCE font_bitmap_test.cpp
  APPEND
  PROPERTY COMPILE_DEFINITIONS "STAR_BUNDLED_FONTS=\"${bundled_assets}\""
)
set_property(
  SOURCE audio_test.cpp
  APPEND
  PROPERTY
    COMPILE_DEFINITIONS
      "STAR_TEST_STEREO_OGG=\"${bundled_assets}/sfx/interface/voice_on.ogg\""
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_dependencies(core_tests btree_repacker)
  target_sources(core_tests PRIVATE btree_repacker_test.cpp)

  add_executable(core_io_fault_tests core_tests_main.cpp core_io_fault_test.cpp)
  target_link_libraries(
    core_io_fault_tests
    PRIVATE GTest::gtest star_build_config star_modules star_core star_extern
  )
  target_link_options(
    core_io_fault_tests
    PRIVATE "LINKER:--wrap=read" "LINKER:--wrap=write"
  )
  set_target_properties(core_io_fault_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
  add_test(NAME core_io_fault_tests COMMAND core_io_fault_tests)
  set_tests_properties(core_io_fault_tests PROPERTIES LABELS "NoAssets")
endif()
if(STAR_ENABLE_STEAM_INTEGRATION)
  target_sources(core_tests PRIVATE steam_dispatch_test.cpp)
  # Build the real dispatch against the in-process fixture, not DLL imports.
  target_sources(
    core_tests
    PRIVATE
      FILE_SET steam_dispatch
        TYPE CXX_MODULES
        BASE_DIRS ${PROJECT_SOURCE_DIR}/application
        FILES ${PROJECT_SOURCE_DIR}/application/StarSteamDispatch.cppm
  )
  set_property(
    SOURCE ${PROJECT_SOURCE_DIR}/application/StarSteamDispatch.cppm
    APPEND
    PROPERTY COMPILE_DEFINITIONS STEAM_API_EXPORTS
  )
  target_link_libraries(core_tests PRIVATE SteamApi::Headers)
endif()
target_include_directories(
  core_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${STAR_GAME_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}
)
# The star libraries are referenced by their objects, which carries no usage
# requirements, so the module target has to be linked in explicitly wherever a
# source imports it.
target_link_libraries(
  core_tests
  PRIVATE
    GTest::gtest
    star_base_modules
    star_build_config
    star_vorbis_dependencies
    star_lua
    zlib-ng::zlib
    Freetype::Freetype
    $<LINK_ONLY:star_core_dependencies>
    $<LINK_ONLY:star_extern_dependencies>
)
set_target_properties(core_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
add_test(
  NAME core_tests
  WORKING_DIRECTORY $<TARGET_FILE_DIR:core_tests>
  COMMAND core_tests
)

# Exercise the production deadline scheduler without SDL, a renderer, or assets.
# Its standalone module provider keeps the tests available in headless builds.
add_executable(
  fixed_scheduler_tests
  $<TARGET_OBJECTS:star_extern>
  $<TARGET_OBJECTS:star_core>
  core_tests_main.cpp
  fixed_scheduler_test.cpp
)
target_sources(
  fixed_scheduler_tests
  PRIVATE
    FILE_SET CXX_MODULES
      BASE_DIRS ${PROJECT_SOURCE_DIR}/application
      FILES ${PROJECT_SOURCE_DIR}/application/StarFixedScheduler.cppm
)
target_include_directories(
  fixed_scheduler_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(
  fixed_scheduler_tests
  PRIVATE
    GTest::gtest
    star_base_modules
    star_build_config
    star_vorbis_dependencies
    star_lua
    $<LINK_ONLY:star_core_dependencies>
    $<LINK_ONLY:star_extern_dependencies>
)
set_target_properties(fixed_scheduler_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
add_test(
  NAME fixed_scheduler_tests
  WORKING_DIRECTORY $<TARGET_FILE_DIR:fixed_scheduler_tests>
  COMMAND fixed_scheduler_tests
)
add_executable(
  simulation_boundary_tests
  $<TARGET_OBJECTS:star_extern>
  $<TARGET_OBJECTS:star_core>
  core_tests_main.cpp
  simulation_boundary_test.cpp
)
target_include_directories(
  simulation_boundary_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${STAR_GAME_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(
  simulation_boundary_tests
  PRIVATE
    GTest::gtest
    star_simulation_boundary
    star_build_config
    star_vorbis_dependencies
    star_lua
    $<LINK_ONLY:star_core_dependencies>
    $<LINK_ONLY:star_extern_dependencies>
)
set_target_properties(
  simulation_boundary_tests
  PROPERTIES CXX_SCAN_FOR_MODULES ON
)
add_test(
  NAME simulation_boundary_tests
  WORKING_DIRECTORY $<TARGET_FILE_DIR:simulation_boundary_tests>
  COMMAND simulation_boundary_tests
)
set_tests_properties(simulation_boundary_tests PROPERTIES LABELS "NoAssets")

set_tests_properties(fixed_scheduler_tests PROPERTIES LABELS "NoAssets")

if(
  STAR_BUILD_GUI
  AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
  AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|aarch64)$"
)
  add_executable(
    standalone_update_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    standalone_update_test.cpp
  )
  target_link_libraries(
    standalone_update_tests
    PRIVATE
      GTest::gtest
      star_application_modules
      star_build_config
      ${STAR_SDL_TARGET}
      $<LINK_ONLY:star_core_dependencies>
      $<LINK_ONLY:star_extern_dependencies>
  )
  target_link_options(
    standalone_update_tests
    PRIVATE "LINKER:--wrap=SDL_WriteIO"
  )
  set(
    standalone_update_fixture_dir
    "${CMAKE_CURRENT_BINARY_DIR}/standalone-update/$<CONFIG>/linux"
  )
  set_target_properties(
    standalone_update_tests
    PROPERTIES
      CXX_SCAN_FOR_MODULES ON
      RUNTIME_OUTPUT_DIRECTORY "${standalone_update_fixture_dir}"
      OUTPUT_NAME asterbound
  )
  foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES)
    string(TOUPPER "${config}" config_upper)
    set_property(
      TARGET standalone_update_tests
      PROPERTY
        "RUNTIME_OUTPUT_DIRECTORY_${config_upper}"
          "${standalone_update_fixture_dir}"
    )
  endforeach()
  # Use a private package layout and reuse the binary as the subprocess fixture.
  add_custom_command(
    TARGET standalone_update_tests
    POST_BUILD
    BYPRODUCTS "${standalone_update_fixture_dir}/asterbound-updater"
    COMMAND
      "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:standalone_update_tests>"
      "$<TARGET_FILE_DIR:standalone_update_tests>/asterbound-updater"
    VERBATIM
  )
  add_test(NAME standalone_update_tests COMMAND standalone_update_tests)
  set_tests_properties(
    standalone_update_tests
    PROPERTIES LABELS "NoAssets" TIMEOUT 15
  )
endif()

# Vulkan pixel readback and synchronization validation without assets.
# Run only on an isolated display explicitly leased by the test launcher.
if(STAR_BUILD_GUI AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(
    renderer_regression_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    $<TARGET_OBJECTS:star_game>
    core_tests_main.cpp
    renderer_regression_test.cpp
    render_graph_test.cpp
    surface_render_data_test.cpp
  )
  target_include_directories(
    renderer_regression_tests
    PRIVATE
      ${STAR_EXTERN_INCLUDES}
      ${STAR_CORE_INCLUDES}
      ${STAR_BASE_INCLUDES}
      ${STAR_PLATFORM_INCLUDES}
      ${STAR_APPLICATION_INCLUDES}
      ${CMAKE_CURRENT_SOURCE_DIR}
  )
  target_compile_definitions(
    renderer_regression_tests
    PRIVATE "STAR_BUNDLED_FONTS=\"${PROJECT_SOURCE_DIR}/../assets/asterbound\""
  )
  target_link_libraries(
    renderer_regression_tests
    PRIVATE
      GTest::gtest
      star_base_modules
      star_rendering_modules
      star_application_modules
      star_build_config
      star_vorbis_dependencies
      star_lua
      $<LINK_ONLY:star_core_dependencies>
      $<LINK_ONLY:star_extern_dependencies>
      star_application_dependencies
  )
  target_link_options(
    renderer_regression_tests
    PRIVATE
      "LINKER:--wrap=vkCreateInstance"
      "LINKER:--wrap=vkDestroyInstance"
      "LINKER:--wrap=vkCreateDevice"
      "LINKER:--wrap=vkDestroyDevice"
      "LINKER:--wrap=vkCreateSampler"
      "LINKER:--wrap=vkDestroySampler"
      "LINKER:--wrap=vkAllocateMemory"
      "LINKER:--wrap=vkCmdBlitImage"
      "LINKER:--wrap=vkCmdCopyBufferToImage"
      "LINKER:--wrap=vkCmdDispatch"
  )
  set_target_properties(
    renderer_regression_tests
    PROPERTIES CXX_SCAN_FOR_MODULES ON
  )
  add_test(
    NAME renderer_regression_tests
    WORKING_DIRECTORY $<TARGET_FILE_DIR:renderer_regression_tests>
    COMMAND renderer_regression_tests
  )
  set_tests_properties(
    renderer_regression_tests
    PROPERTIES LABELS "NoAssets;Renderer;IsolatedDisplay" RUN_SERIAL TRUE
  )
endif()

if(STAR_BUILD_GUI)
  # Compile the real PC services in isolation: no Steam initialization, GUI,
  # assets, or native Discord library. The SDK wrappers call our DiscordCreate
  # C-ABI fixture instead. Do not link the production PC module providers here.
  add_executable(
    discord_lobby_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    core_tests_main.cpp
    discord_lobby_test.cpp
    ${PROJECT_SOURCE_DIR}/application/StarP2PNetworkingService_pc.cpp
    ${PROJECT_SOURCE_DIR}/application/StarPlatformServices_pc.cpp
  )
  target_sources(
    discord_lobby_tests
    PRIVATE
      FILE_SET CXX_MODULES
        BASE_DIRS ${PROJECT_SOURCE_DIR}/application
        FILES
          ${PROJECT_SOURCE_DIR}/application/StarApplication.cppm
          ${PROJECT_SOURCE_DIR}/application/StarP2PNetworkingService_pc.cppm
          ${PROJECT_SOURCE_DIR}/application/StarPlatformServices_pc.cppm
  )
  target_include_directories(
    discord_lobby_tests
    PRIVATE
      ${STAR_EXTERN_INCLUDES}
      ${STAR_CORE_INCLUDES}
      ${STAR_BASE_INCLUDES}
      ${STAR_PLATFORM_INCLUDES}
      ${CMAKE_CURRENT_SOURCE_DIR}
  )
  target_link_libraries(
    discord_lobby_tests
    PRIVATE
      GTest::gtest
      star_base_modules
      star_platform_modules
      star_build_config
      star_discord_sdk_wrapper
      star_vorbis_dependencies
      star_lua
      $<LINK_ONLY:star_core_dependencies>
      $<LINK_ONLY:star_extern_dependencies>
  )
  # The in-process DiscordCreate fixture has no registered application.
  target_compile_definitions(
    discord_lobby_tests
    PRIVATE STAR_ENABLE_DISCORD_INTEGRATION STAR_DISCORD_APPLICATION_ID=0ULL
  )
  set_target_properties(discord_lobby_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
  add_test(
    NAME discord_lobby_tests
    WORKING_DIRECTORY $<TARGET_FILE_DIR:discord_lobby_tests>
    COMMAND discord_lobby_tests
  )
  set_tests_properties(discord_lobby_tests PROPERTIES LABELS "NoAssets;Discord")
endif()

set(
  STAR_TEST_ASSETS
  ""
  CACHE PATH
  "Owned Starbound assets for isolated CTest runs"
)

function(star_add_asset_test target)
  set(emulator "")
  if(CMAKE_CROSSCOMPILING)
    get_target_property(emulator ${target} CROSSCOMPILING_EMULATOR)
    if(NOT emulator)
      set(emulator "")
    endif()
  endif()
  add_test(
    NAME ${target}
    COMMAND
      "${CMAKE_COMMAND}" "-DTEST_EXECUTABLE=$<TARGET_FILE:${target}>"
      "-DTEST_EMULATOR=${emulator}" "-DTEST_ASSETS=${STAR_TEST_ASSETS}"
      "-DTEST_BUNDLED_ASSETS=${PROJECT_SOURCE_DIR}/../assets/asterbound"
      "-DTEST_COMPAT_ASSETS=${PROJECT_SOURCE_DIR}/../assets/asterbound-compat"
      "-DTEST_LEGACY_ASSETS=${PROJECT_SOURCE_DIR}/../assets/asterbound-legacy"
      "-DTEST_RUNTIME_ROOT=${CMAKE_CURRENT_BINARY_DIR}/runtime/${target}" -P
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/run_asset_tests.cmake"
  )
  set_tests_properties(
    ${target}
    PROPERTIES
      LABELS "Assets"
      SKIP_REGULAR_EXPRESSION "SKIP: set STAR_TEST_ASSETS or ASTERBOUND_ASSETS"
  )
endfunction()

set(
  star_game_tests_SOURCES
  game_tests_main.cpp
  StarTestUniverse.cpp
  StarGameTest.cpp
  ai_types_test.cpp
  assets_test.cpp
  assets_patch_read_test.cpp
  assets_reference_cache_test.cpp
  embedded_assets_test.cpp
  entity_snapshot_test.cpp
  ambient_test.cpp
  biome_placement_test.cpp
  camera_presentation_test.cpp
  celestial_cache_test.cpp
  celestial_persistence_test.cpp
  celestial_value_test.cpp
  character_session_test.cpp
  chat_routing_test.cpp
  chat_wire_test.cpp
  context_client_test.cpp
  context_layout_test.cpp
  context_session_test.cpp
  context_transport_test.cpp
  damage_database_test.cpp
  damage_manager_test.cpp
  dungeon_connector_test.cpp
  dungeon_tmx_test.cpp
  function_test.cpp
  humanoid_render_test.cpp
  interaction_types_test.cpp
  interpolation_tracker_test.cpp
  lighting_test.cpp
  item_test.cpp
  liquid_types_test.cpp
  lua_component_test.cpp
  material_input_consumers_test.cpp
  material_types_test.cpp
  material_optical_test.cpp
  movement_controller_test.cpp
  mod_storage_test.cpp
  particle_presentation_test.cpp
  parallax_wind_presentation_test.cpp
  interaction_entities_test.cpp
  physics_object_test.cpp
  platformer_astar_test.cpp
  player_storage_test.cpp
  quest_descriptor_test.cpp
  quest_manager_test.cpp
  resource_loader_test.cpp
  content_residency_test.cpp
  root_loader_test.cpp
  root_test.cpp
  server_test.cpp
  server_query_test.cpp
  spawn_test.cpp
  spawn_type_database_test.cpp
  spawner_test.cpp
  sky_presentation_test.cpp
  sky_render_data_test.cpp
  songbook_test.cpp
  species_test.cpp
  stagehand_test.cpp
  stat_test.cpp
  tile_array_test.cpp
  team_client_test.cpp
  world_geometry_test.cpp
  world_snapshot_test.cpp
  simulation_differential_test.cpp
  universe_connection_test.cpp
  weather_domain_test.cpp
  wire_processor_test.cpp
  weather_test.cpp
)
add_executable(
  game_tests
  $<TARGET_OBJECTS:star_extern>
  $<TARGET_OBJECTS:star_core>
  $<TARGET_OBJECTS:star_game>
  ${star_game_tests_SOURCES}
)
target_sources(
  game_tests
  PRIVATE FILE_SET CXX_MODULES FILES StarTestUniverse.cppm StarGameTest.cppm
)
target_include_directories(
  game_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${STAR_GAME_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(
  game_tests
  PRIVATE
    GTest::gtest
    star_base_modules
    star_server_modules
    star_game_modules
    star_build_config
    $<LINK_ONLY:star_core_dependencies>
    $<LINK_ONLY:star_extern_dependencies>
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_compile_definitions(game_tests PRIVATE STAR_TEST_WRAP_PTHREAD_CREATE=1)
  target_link_options(game_tests PRIVATE "LINKER:--wrap=pthread_create")
endif()
set_target_properties(game_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
star_add_asset_test(game_tests)

# These cases exercise real loopback sockets and only need Root's logger.
set(tcp_test_dir "${CMAKE_CURRENT_BINARY_DIR}/tcp_loopback")
file(
  GENERATE OUTPUT "${tcp_test_dir}/sbinit.config"
  CONTENT "{ \"storageDirectory\": \"storage\", \"includeUGC\": false }\n"
)
string(
  JOIN ":"
  tcp_test_filter
  UniverseConnections.TcpPartialDrainPreservesWireAndAppendOrder
  UniverseConnections.TcpCompressedTailPrecedesNewPlainFrames
  UniverseConnections.TcpEnablingCompressionUsesOnlyUnsentPlainTail
  UniverseConnections.TcpDrainCommitsPrefixBeforeNativeReset
  UniverseConnections.TcpCloseWakesNativeReadinessWithoutHoldingConnectionLock
  UniverseConnections.TcpCloseInterruptsBlockingReceive
  UniverseConnections.TcpShutdownWakesEveryNativeReadinessWaiter
  UniverseConnections.TcpCompletePacketBeforeEofAndTruncatedPacketAtEof
)
add_test(
  NAME tcp_loopback_tests
  WORKING_DIRECTORY "${tcp_test_dir}"
  COMMAND
    game_tests -bootconfig sbinit.config "--gtest_filter=${tcp_test_filter}"
)
set_tests_properties(tcp_loopback_tests PROPERTIES LABELS "NoAssets;Network")

set_tests_properties(core_tests PROPERTIES LABELS "NoAssets")

if(STAR_BUILD_GUI)
  add_executable(
    frontend_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    $<TARGET_OBJECTS:star_game>
    text_positioning_test.cpp
    render_preferences_test.cpp
    game_tests_main.cpp
    StarTestUniverse.cpp
    StarGameTest.cpp
    frontend_test.cpp
    bubble_presentation_test.cpp
    chat_bubble_test.cpp
  )
  target_sources(
    frontend_tests
    PRIVATE FILE_SET CXX_MODULES FILES StarTestUniverse.cppm StarGameTest.cppm
  )
  target_include_directories(
    frontend_tests
    PRIVATE
      ${STAR_EXTERN_INCLUDES}
      ${STAR_CORE_INCLUDES}
      ${STAR_BASE_INCLUDES}
      ${STAR_PLATFORM_INCLUDES}
      ${STAR_GAME_INCLUDES}
      ${STAR_APPLICATION_INCLUDES}
      ${STAR_RENDERING_INCLUDES}
      ${STAR_WINDOWING_INCLUDES}
      ${STAR_FRONTEND_INCLUDES}
      ${CMAKE_CURRENT_SOURCE_DIR}
  )
  target_link_libraries(
    frontend_tests
    PRIVATE
      GTest::gtest
      star_base_modules
      star_frontend_modules
      star_application_modules
      star_build_config
      $<LINK_ONLY:star_core_dependencies>
      $<LINK_ONLY:star_extern_dependencies>
      $<LINK_ONLY:star_application_dependencies>
      $<LINK_ONLY:star_voice_dependencies>
  )
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(frontend_tests PRIVATE ${STAR_SDL_TARGET})
    target_link_options(
      frontend_tests
      PRIVATE "LINKER:--wrap=SDL_ShowSimpleMessageBox"
    )
  endif()
  set_target_properties(frontend_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
  star_add_asset_test(frontend_tests)
  set_property(TEST frontend_tests APPEND PROPERTY LABELS "Frontend")
endif()
