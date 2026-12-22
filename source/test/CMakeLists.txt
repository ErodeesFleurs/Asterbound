find_package(GTest 1.17 CONFIG REQUIRED GLOBAL)
get_target_property(gtest_library_type GTest::gtest TYPE)
if(NOT gtest_library_type STREQUAL "STATIC_LIBRARY")
  message(
    FATAL_ERROR
    "Asterbound tests need a static GTest::gtest built with the engine's "
    "xclang/libc++ profile."
  )
endif()

# Exercise the installed archive's C++20 UTF-8 printers without linking the engine.
add_executable(gtest_compatibility_test core/toolchain/gtest_compatibility_test.cpp)
target_link_libraries(gtest_compatibility_test PRIVATE GTest::gtest_main star_build_config)
add_test(NAME gtest_compatibility_test COMMAND gtest_compatibility_test)
set_tests_properties(gtest_compatibility_test PROPERTIES LABELS "NoAssets;Toolchain")

set(
  star_core_tests_SOURCES
  support/core_tests_main.cpp
  core/runtime/engine_kernel_test.cpp
  core/concurrency/execution_test.cpp
  core/concurrency/world_budget_test.cpp
  core/concurrency/task_test.cpp
  core/math/a_star_test.cpp
  core/containers/algorithm_test.cpp
  core/containers/array_test.cpp
  assets/loading/asset_path_test.cpp
  core/media/audio_test.cpp
  core/containers/bi_map_test.cpp
  core/containers/block_allocator_test.cpp
  core/math/blocks_along_line_test.cpp
  core/io/btree_database_test.cpp
  core/containers/btree_test.cpp
  core/containers/byte_array_test.cpp
  core/runtime/clock_test.cpp
  core/math/color_test.cpp
  core/containers/container_test.cpp
  core/crypto/curve25519_test.cpp
  core/io/directory_watch_test.cpp
  core/io/dynamic_lib_test.cpp
  core/serialization/encode_test.cpp
  core/runtime/exception_test.cpp
  core/io/file_native_test.cpp
  core/io/file_test.cpp
  core/media/font_bitmap_test.cpp
  core/serialization/hash_test.cpp
  core/serialization/hash_append_test.cpp
  network/protocol/host_address_test.cpp
  core/containers/id_map_test.cpp
  core/media/image_directive_pipeline_test.cpp
  core/media/image_processing_test.cpp
  core/media/image_scaling_test.cpp
  core/media/image_storage_test.cpp
  core/containers/ref_ptr_test.cpp
  core/serialization/json_test.cpp
  core/serialization/json_contract_test.cpp
  core/serialization/json_path_patch_test.cpp
  core/io/path_embed_test.cpp
  core/containers/flat_hash_test.cpp
  core/serialization/formatted_json_test.cpp
  core/math/line_test.cpp
  core/serialization/lexical_cast_test.cpp
  core/containers/list_contract_test.cpp
  core/containers/list_slice_test.cpp
  core/containers/log_map_test.cpp
  scripting/lua/lua_test.cpp
  scripting/lua/lua_json_test.cpp
  scripting/lua/lua_syntax_test.cpp
  core/math/math_test.cpp
  core/runtime/memory_test.cpp
  core/containers/multi_table_test.cpp
  core/runtime/native_runtime_stdio_test.cpp
  network/protocol/net_states_test.cpp
  core/concurrency/observer_stream_test.cpp
  core/containers/ordered_map_test.cpp
  core/containers/ordered_set_test.cpp
  core/runtime/periodic_test.cpp
  core/math/poly_test.cpp
  core/math/perlin_test.cpp
  core/math/random_test.cpp
  core/math/random_point_test.cpp
  core/math/rect_test.cpp
  core/concurrency/rpc_promise_test.cpp
  core/serialization/serialization_test.cpp
  core/containers/set_test.cpp
  core/crypto/secure_random_test.cpp
  core/containers/set_storage_test.cpp
  core/containers/spatial_hash_2d_test.cpp
  core/containers/static_vector_test.cpp
  core/containers/small_vector_test.cpp
  core/crypto/sha_test.cpp
  core/text/shell_parse.cpp
  core/text/string_test.cpp
  core/text/string_view_storage_test.cpp
  core/text/string_contract_test.cpp
  core/text/string_wide_test.cpp
  core/runtime/strong_typedef_test.cpp
  core/concurrency/thread_test.cpp
  core/concurrency/worker_pool_test.cpp
  core/containers/weighted_pool_test.cpp
  core/containers/variant_test.cpp
  core/serialization/vlq_test.cpp
  core/math/vector_test.cpp
)
add_executable(
  core_tests
  $<TARGET_OBJECTS:star_extern>
  $<TARGET_OBJECTS:star_core>
  ${star_core_tests_SOURCES}
)
target_sources(
  core_tests
  PRIVATE FILE_SET CXX_MODULES FILES support/StarTestVectorComparison.cppm
)
if(UNIX)
  target_sources(core_tests PRIVATE core/runtime/signal_handler_test.cpp)
elseif(WIN32)
  target_sources(core_tests PRIVATE
                 core/runtime/signal_handler_windows_test.cpp)
endif()
add_dependencies(core_tests star_dynamic_lib_fixture)
target_compile_definitions(
  core_tests
  PRIVATE STAR_DYNAMIC_LIB_FIXTURE="$<TARGET_FILE:star_dynamic_lib_fixture>"
)
set(bundled_assets "${PROJECT_SOURCE_DIR}/../assets/asterbound")
set_property(
  SOURCE core/media/font_bitmap_test.cpp
  APPEND
  PROPERTY COMPILE_DEFINITIONS "STAR_BUNDLED_FONTS=\"${bundled_assets}\""
)
set_property(
  SOURCE core/media/audio_test.cpp
  APPEND
  PROPERTY
    COMPILE_DEFINITIONS
      "STAR_TEST_STEREO_OGG=\"${bundled_assets}/sfx/interface/voice_on.ogg\""
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_dependencies(core_tests btree_repacker)
  target_sources(core_tests PRIVATE core/io/btree_repacker_test.cpp)

  add_executable(
    core_io_fault_tests
    support/core_tests_main.cpp
    core/io/core_io_fault_test.cpp
  )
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
  set_tests_properties(core_io_fault_tests PROPERTIES LABELS
                       "NoAssets;Integration")
endif()
if(STAR_ENABLE_STEAM_INTEGRATION)
  target_sources(core_tests PRIVATE frontend/platform/steam_dispatch_test.cpp)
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
    ${CMAKE_CURRENT_SOURCE_DIR}/support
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
  support/core_tests_main.cpp
  frontend/application/fixed_scheduler_test.cpp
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
    ${CMAKE_CURRENT_SOURCE_DIR}/support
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
  support/core_tests_main.cpp
  integration/simulation/simulation_boundary_test.cpp
)
target_include_directories(
  simulation_boundary_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${STAR_GAME_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/support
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
set_tests_properties(
  simulation_boundary_tests PROPERTIES LABELS "NoAssets;Unit;Contract"
)

set_tests_properties(fixed_scheduler_tests PROPERTIES LABELS "NoAssets;Unit")

if(
  STAR_BUILD_GUI
  AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
  AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|aarch64)$"
)
  add_executable(
    standalone_update_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    frontend/application/standalone_update_test.cpp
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
    PROPERTIES LABELS "NoAssets;Integration" TIMEOUT 15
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
    support/core_tests_main.cpp
    rendering/vulkan/resource_test.cpp
    rendering/vulkan/environment_test.cpp
    rendering/vulkan/world_painter_test.cpp
    rendering/vulkan/pixel_readback_test.cpp
    rendering/vulkan/surface_test.cpp
    rendering/vulkan/lighting_test.cpp
    rendering/graph/render_graph_test.cpp
    rendering/surface/surface_render_data_test.cpp
  )
  target_sources(
    renderer_regression_tests
    PRIVATE
      FILE_SET CXX_MODULES
        FILES
          rendering/vulkan/StarTestVulkan.cppm
  )
  target_include_directories(
    renderer_regression_tests
    PRIVATE
      ${STAR_EXTERN_INCLUDES}
      ${STAR_CORE_INCLUDES}
      ${STAR_BASE_INCLUDES}
      ${STAR_PLATFORM_INCLUDES}
      ${STAR_APPLICATION_INCLUDES}
      ${CMAKE_CURRENT_SOURCE_DIR}/support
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
    PROPERTIES
      LABELS "NoAssets;Renderer;IsolatedDisplay;Integration"
      RUN_SERIAL TRUE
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
    support/core_tests_main.cpp
    frontend/platform/discord_lobby_test.cpp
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
      ${CMAKE_CURRENT_SOURCE_DIR}/support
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
  set_tests_properties(
    discord_lobby_tests PROPERTIES LABELS "NoAssets;Discord;Integration"
  )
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
      LABELS "Assets;Integration"
      SKIP_REGULAR_EXPRESSION "SKIP: set STAR_TEST_ASSETS or ASTERBOUND_ASSETS"
  )
endfunction()

set(
  star_game_tests_SOURCES
  support/game_tests_main.cpp
  support/StarTestUniverse.cpp
  support/StarGameTest.cpp
  game/entities/ai_types_test.cpp
  assets/loading/discovery_test.cpp
  game/entities/object_and_plant_test.cpp
  assets/loading/asset_source_test.cpp
  game/presentation/animated_part_set_test.cpp
  game/presentation/effect_source_test.cpp
  assets/loading/audio_asset_test.cpp
  assets/patching/worker_queue_test.cpp
  assets/caching/image_metadata_test.cpp
  assets/caching/asset_lifecycle_test.cpp
  game/presentation/emote_and_dance_test.cpp
  assets/loading/asset_reader_test.cpp
  assets/patching/assets_patch_read_test.cpp
  assets/caching/assets_reference_cache_test.cpp
  assets/loading/embedded_assets_test.cpp
  network/replication/entity_snapshot_test.cpp
  game/presentation/ambient_test.cpp
  game/world/biome_placement_test.cpp
  game/presentation/camera_presentation_test.cpp
  game/world/celestial_cache_test.cpp
  integration/persistence/celestial_persistence_test.cpp
  game/world/celestial_value_test.cpp
  network/session/character_session_test.cpp
  network/session/chat_routing_test.cpp
  network/protocol/chat_wire_test.cpp
  network/session/context_client_test.cpp
  network/session/context_layout_test.cpp
  network/session/context_session_test.cpp
  network/session/context_transport_test.cpp
  game/entities/damage_database_test.cpp
  game/entities/damage_manager_test.cpp
  game/world/dungeon_connector_test.cpp
  game/world/dungeon_tmx_test.cpp
  game/world/function_test.cpp
  game/entities/player_deployment_test.cpp
  game/entities/player_interaction_test.cpp
  game/entities/player_render_test.cpp
  game/entities/animator_sampling_test.cpp
  game/entities/humanoid_render_test.cpp
  game/entities/projectile_render_test.cpp
  game/entities/interaction_types_test.cpp
  game/presentation/interpolation_tracker_test.cpp
  game/presentation/lighting_test.cpp
  game/items/tool_user_test.cpp
  game/items/item_descriptor_test.cpp
  game/items/game_timer_test.cpp
  game/items/item_recipe_test.cpp
  game/items/item_lifecycle_test.cpp
  game/items/player_inventory_test.cpp
  game/items/item_world_test.cpp
  game/physics/liquid_types_test.cpp
  scripting/bindings/lua_component_test.cpp
  game/world/material_input_consumers_test.cpp
  game/world/material_types_test.cpp
  game/world/material_optical_test.cpp
  game/physics/movement_controller_test.cpp
  scripting/bindings/mod_storage_test.cpp
  game/presentation/particle_presentation_test.cpp
  game/presentation/parallax_wind_presentation_test.cpp
  game/entities/interaction_entities_test.cpp
  game/physics/physics_object_test.cpp
  game/physics/platformer_astar_test.cpp
  integration/persistence/player_storage_test.cpp
  game/quests/quest_descriptor_test.cpp
  game/quests/quest_manager_test.cpp
  assets/loading/resource_loader_test.cpp
  assets/caching/content_residency_test.cpp
  assets/loading/root_loader_test.cpp
  game/root/configuration_and_wire_test.cpp
  game/root/root_content_test.cpp
  game/root/tech_and_lua_consumers_test.cpp
  game/root/world_client_test.cpp
  game/root/root_lua_test.cpp
  game/root/dungeon_part_test.cpp
  game/root/statistics_test.cpp
  game/root/status_test.cpp
  game/root/versioning_test.cpp
  game/root/generation_catalog_test.cpp
  game/root/root_isolation_test.cpp
  game/root/inventory_hud_test.cpp
  integration/universe/world_server_join_test.cpp
  integration/universe/world_server_tiles_test.cpp
  integration/persistence/world_storage_test.cpp
  integration/universe/block_simulation_test.cpp
  integration/universe/universe_server_test.cpp
  game/entities/plant_drop_test.cpp
  game/world/world_layout_topology_test.cpp
  network/protocol/server_query_test.cpp
  integration/universe/spawn_test.cpp
  game/world/spawn_type_database_test.cpp
  game/world/spawner_test.cpp
  game/presentation/sky_presentation_test.cpp
  game/presentation/sky_render_data_test.cpp
  game/presentation/songbook_test.cpp
  game/entities/species_test.cpp
  scripting/bindings/stagehand_test.cpp
  game/entities/stat_test.cpp
  game/world/tile_array_test.cpp
  network/session/team_client_test.cpp
  game/world/world_geometry_test.cpp
  network/replication/world_snapshot_test.cpp
  integration/simulation/simulation_differential_test.cpp
  network/transport/protocol_test.cpp
  network/transport/universe_connection_test.cpp
  network/transport/rcon_test.cpp
  network/transport/tcp_test.cpp
  game/world/weather_domain_test.cpp
  game/world/wire_processor_test.cpp
  game/world/weather_test.cpp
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
  PRIVATE
    FILE_SET CXX_MODULES
      FILES
        support/StarTestUniverse.cppm
        support/StarGameTest.cppm
        assets/StarTestAssets.cppm
        game/entities/StarTestPlayerWorld.cppm
        game/items/StarTestItem.cppm
        game/root/StarRootTestSupport.cppm
        integration/universe/StarTestWorldServer.cppm
        network/transport/StarTestTransport.cppm
)
target_include_directories(
  game_tests
  PRIVATE
    ${STAR_EXTERN_INCLUDES}
    ${STAR_CORE_INCLUDES}
    ${STAR_BASE_INCLUDES}
    ${STAR_PLATFORM_INCLUDES}
    ${STAR_GAME_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/support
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
set_tests_properties(
  tcp_loopback_tests PROPERTIES LABELS "NoAssets;Network;Integration"
)

set_tests_properties(core_tests PROPERTIES LABELS "NoAssets;Contract")

if(STAR_BUILD_GUI)
  add_executable(
    frontend_tests
    $<TARGET_OBJECTS:star_extern>
    $<TARGET_OBJECTS:star_core>
    $<TARGET_OBJECTS:star_game>
    frontend/widgets/text_positioning_test.cpp
    frontend/application/render_preferences_test.cpp
    support/game_tests_main.cpp
    support/StarTestUniverse.cpp
    support/StarGameTest.cpp
    frontend/application/dispatch_test.cpp
    frontend/application/surface_test.cpp
    frontend/widgets/rendering_test.cpp
    frontend/panes/navigation_test.cpp
    frontend/panes/inventory_test.cpp
    frontend/widgets/controls_test.cpp
    frontend/widgets/layout_test.cpp
    frontend/widgets/selection_test.cpp
    frontend/widgets/text_test.cpp
    frontend/panes/script_test.cpp
    frontend/panes/manager_test.cpp
    frontend/hud/input_test.cpp
    frontend/hud/presentation_test.cpp
    frontend/hud/quests_test.cpp
    frontend/widgets/bubble_presentation_test.cpp
    frontend/widgets/chat_bubble_test.cpp
  )
  target_sources(
    frontend_tests
    PRIVATE
      FILE_SET CXX_MODULES
        FILES
          support/StarTestUniverse.cppm
          support/StarGameTest.cppm
          frontend/StarFrontendTest.cppm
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
      ${CMAKE_CURRENT_SOURCE_DIR}/support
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
