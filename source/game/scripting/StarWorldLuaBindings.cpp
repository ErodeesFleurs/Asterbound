import star.world_lua_bindings;
import star.json_extra;
import star.json;
import star.xx_hash;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.optional;
import star.game_types;
import star.material_types;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.poly;
import star.color;
import star.string;
import star.lua;
import star.weighted_pool;
import star.logging;
import star.parametric_function;
import star.perlin;
import star.strong_typedef;
import star.set;
import star.math_common;
import star.periodic;
import star.periodic_function;
import star.audio;
import star.map;
import star.ordered_set;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.memory;
import star.format;
import star.output_proxy;
import star.image;
import star.worker_pool;
import star.encode;
import star.byte_array;
import star.entity_factory;
import star.plant_drop;

import std;
import star.sector_array_2d;
import star.net_compatibility;
import star.btree;
import star.data_stream_devices;
import star.btree_database;

import star.utility_lua_bindings;
import star.lua_root;
import star.root;
import star.simulation_batches;
import star.simulation_graph;

import star.lua_actor_movement_component;
import star.item;
import star.lua_components;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.entity_rendering;
import star.object;
import star.container_entity;
import star.container_object;
import star.loungeable_object;
import star.farmable_object;
import star.item_database;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.item_descriptor;
import star.item_recipe;
import star.drawable;
import star.collision_block;
import star.platformer_astar;
import star.blocks_along_line;
import star.entity_rendering_types;
import star.lounging_entities;
import star.uuid;
import star.humanoid;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.ai_types;
import star.player_types;
import star.radio_message_database;
import star.performance;
import star.player;
import star.aggressive_entity;
import star.monster_database;
import star.effect_emitter;
import star.monster;
import star.npc_database;
import star.npc;
import star.asset_source;
import star.assets;
import star.configuration;
import star.world_services;
import star.content_runtime;
import star.stagehand;
import star.projectile;
import star.tile_sector_array;
import star.liquid_types;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.warping;
import star.plant;
import star.versioning_database;
import star.world_storage;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_camera;
import star.entity_rendering_types;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawner;
import star.world_server;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_template;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.item_drop;
import star.lua_game_converters;
import star.universe_settings;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.vehicle;
import star.treasure;

import star.projectile_database;
import star.vehicle_database;
import star.stagehand_database;
import star.material_database;
import star.object_database;
import star.image_metadata_database;

import star.player_inventory;
import star.item_bag;

import star.sky;

import star.line;
import star.algorithm;
import star.pythonic;
namespace Star {

class World;
class WorldServer;
class WorldClient;
class Item;
class ScriptedEntity;

namespace lua_bindings {

[[nodiscard]] std::expected<void, StarException> add_world_debug_callbacks(SpatialLogger& debug,
                                                                           LuaCallbacks& callbacks);
[[nodiscard]] std::expected<void, StarException> add_world_entity_callbacks(LuaCallbacks& callbacks,
                                                                            World& world);
[[nodiscard]] std::expected<void, StarException>
add_world_environment_callbacks(LuaCallbacks& callbacks, World& world);
[[nodiscard]] std::expected<void, StarException>
add_world_geometry_callbacks(LuaCallbacks& callbacks, World& world);
[[nodiscard]] std::expected<void, StarException>
add_world_collision_callbacks(LuaCallbacks& callbacks, World& world);

namespace world_callbacks {
[[nodiscard]] std::expected<bool, StarException> place_object(World& world, String const& arg1,
                                                              Vec2I const& arg2,
                                                              std::optional<int> const& arg3,
                                                              Json const& arg4);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_item(World& world, Json const& itemType, Vec2F const& worldPosition,
           std::optional<std::size_t> const& inputCount, Json const& inputParameters,
           std::optional<Vec2F> const& initialVelocity, std::optional<float> const& intangibleTime);
[[nodiscard]] std::expected<List<EntityId>, StarException>
spawn_treasure(World& world, Vec2F const& position, String const& pool, float level,
               std::optional<std::uint64_t> seed);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_monster(World& world, String const& arg1, Vec2F const& arg2,
              std::optional<JsonObject> const& arg3);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_npc(World& world, Vec2F const& arg1, String const& arg2, String const& arg3, float arg4,
          std::optional<std::uint64_t> arg5, Json const& arg6);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_stagehand(World& world, Vec2F const& position, String const& type, Json const& overrides);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_projectile(World& world, String const& arg1, Vec2F const& arg2,
                 std::optional<EntityId> const& arg3, std::optional<Vec2F> const& arg4, bool arg5,
                 Json const& arg6);
[[nodiscard]] std::expected<std::optional<EntityId>, StarException>
spawn_vehicle(World& world, String const& vehicleName, Vec2F const& pos, Json const& extraConfig);
[[nodiscard]] std::expected<Json, StarException> get_property(World& world, String const& arg1,
                                                              Json const& arg2);
[[nodiscard]] std::expected<void, StarException> set_property(World& world, String const& arg1,
                                                              Json const& arg2);
[[nodiscard]] std::expected<std::optional<platformer_a_star::Path>, StarException>
find_platformer_path(World& world, Vec2F const& start, Vec2F const& end,
                     ActorMovementParameters actorMovementParameters,
                     platformer_a_star::Parameters searchParameters);
[[nodiscard]] std::expected<std::shared_ptr<platformer_a_star::PathFinder>, StarException>
platformer_path_start(World& world, Vec2F const& start, Vec2F const& end,
                      ActorMovementParameters actorMovementParameters,
                      platformer_a_star::Parameters searchParameters);
}  // namespace world_callbacks

namespace client_world_callbacks {
[[nodiscard]] std::expected<void, StarException> resend_entity(WorldClient& world, EntityId arg1);
[[nodiscard]] std::expected<RectI, StarException> client_window(WorldClient& world);
}  // namespace client_world_callbacks

namespace server_world_callbacks {
[[nodiscard]] std::expected<String, StarException> id(WorldServer& world);
[[nodiscard]] std::expected<bool, StarException> break_object(WorldServer& world, EntityId arg1,
                                                              bool arg2);
[[nodiscard]] std::expected<bool, StarException> is_visible_to_player(WorldServer& world,
                                                                      RectF const& arg1);
[[nodiscard]] std::expected<bool, StarException> load_region(WorldServer& world, RectF const& arg1);
[[nodiscard]] std::expected<bool, StarException> region_active(WorldServer& world,
                                                               RectF const& arg1);
[[nodiscard]] std::expected<void, StarException> set_tile_protection(WorldServer& world,
                                                                     DungeonId arg1, bool arg2);
[[nodiscard]] std::expected<bool, StarException> is_player_modified(WorldServer& world,
                                                                    RectI const& region);
[[nodiscard]] std::expected<std::optional<LiquidLevel>, StarException>
force_destroy_liquid(WorldServer& world, Vec2F const& position);
[[nodiscard]] std::expected<EntityId, StarException> load_unique_entity(WorldServer& world,
                                                                        String const& uniqueId);
[[nodiscard]] std::expected<void, StarException>
set_unique_id(WorldServer& world, EntityId entityId, std::optional<String> const& uniqueId);
[[nodiscard]] std::expected<Json, StarException>
take_item_drop(World& world, EntityId entityId, std::optional<EntityId> const& takenBy);
[[nodiscard]] std::expected<void, StarException>
set_player_start(WorldServer& world, Vec2F const& playerStart, std::optional<bool> respawnInWorld);
[[nodiscard]] std::expected<List<EntityId>, StarException> players(WorldServer& world);
[[nodiscard]] std::expected<LuaString, StarException> fidelity(WorldServer& world,
                                                               LuaEngine& engine);
[[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
call_script_context(WorldServer& world, String const& contextName, String const& function,
                    LuaVariadic<LuaValue> const& args);
[[nodiscard]] std::expected<bool, StarException> send_packet(WorldServer& world,
                                                             ConnectionId clientId,
                                                             String const& packetType,
                                                             Json const& packetData);
}  // namespace server_world_callbacks

namespace world_geometry_callbacks {
[[nodiscard]] std::expected<float, StarException> magnitude(World& world, Vec2F pos1,
                                                            std::optional<Vec2F> pos2);
[[nodiscard]] std::expected<Vec2F, StarException> distance(World& world, Vec2F const& arg1,
                                                           Vec2F const& arg2);
[[nodiscard]] std::expected<bool, StarException> poly_contains(World& world, PolyF const& poly,
                                                               Vec2F const& pos);
[[nodiscard]] std::expected<LuaValue, StarException> xwrap(World& world, LuaEngine& engine,
                                                           LuaValue const& positionOrX);
[[nodiscard]] std::expected<LuaValue, StarException>
nearest_to(World& world, LuaEngine& engine, std::variant<Vec2F, float> const& sourcePositionOrX,
           std::variant<Vec2F, float> const& targetPositionOrX);
}  // namespace world_geometry_callbacks

namespace world_collision_callbacks {
[[nodiscard]] std::expected<bool, StarException>
rect_collision(World& world, RectF const& arg1, std::optional<CollisionSet> const& arg2);
[[nodiscard]] std::expected<bool, StarException>
point_tile_collision(World& world, Vec2F const& arg1, std::optional<CollisionSet> const& arg2);
[[nodiscard]] std::expected<bool, StarException>
line_tile_collision(World& world, Vec2F const& begin, Vec2F const& end,
                    std::optional<CollisionSet> const& collisionSet);
[[nodiscard]] std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
line_tile_collision_point(World& world, Vec2F const& begin, Vec2F const& end,
                          std::optional<CollisionSet> const& collisionSet);
[[nodiscard]] std::expected<bool, StarException>
rect_tile_collision(World& world, RectF const& arg1, std::optional<CollisionSet> const& arg2);
[[nodiscard]] std::expected<bool, StarException>
rect_tile_supported(World& world, RectD const& bounds, std::optional<double> liquidLimit);
[[nodiscard]] std::expected<LuaTupleReturn<std::optional<Vec2F>, std::optional<Vec2F>>,
                            StarException>
line_collision(World& world, Vec2F const& start, Vec2F const& end,
               std::optional<CollisionSet> const& kinds);
[[nodiscard]] std::expected<bool, StarException>
poly_collision(World& world, PolyF const& poly, std::optional<Vec2F> const& offset,
               std::optional<CollisionSet> const& kinds);
[[nodiscard]] std::expected<List<Vec2I>, StarException>
collision_blocks_along_line(World& world, Vec2F const& begin, Vec2F const& end,
                            std::optional<CollisionSet> const& collisionSet,
                            std::optional<int> const& maxSize);
[[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
resolve_poly_collision(World& world, PolyF poly, Vec2F const& position, float maximumCorrection,
                       std::optional<CollisionSet> const& collisionSet);
}  // namespace world_collision_callbacks

namespace world_debug_callbacks {
[[nodiscard]] std::expected<void, StarException> debug_point(SpatialLogger& debug,
                                                             Vec2F const& arg1, Color const& arg2);
[[nodiscard]] std::expected<void, StarException> debug_line(SpatialLogger& debug, Vec2F const& arg1,
                                                            Vec2F const& arg2, Color const& arg3);
[[nodiscard]] std::expected<void, StarException> debug_poly(SpatialLogger& debug, PolyF const& poly,
                                                            Color const& color);
[[nodiscard]] std::expected<void, StarException> debug_text(SpatialLogger& debug, LuaEngine& engine,
                                                            LuaVariadic<LuaValue> const& args);
}  // namespace world_debug_callbacks

namespace world_entity_callbacks {
[[nodiscard]] std::expected<LuaTable, StarException> entity_query(World& world, LuaEngine& engine,
                                                                  Vec2F const& pos1,
                                                                  LuaValue const& pos2,
                                                                  std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException> monster_query(World& world, LuaEngine& engine,
                                                                   Vec2F const& pos1,
                                                                   LuaValue const& pos2,
                                                                   std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException> npc_query(World& world, LuaEngine& engine,
                                                               Vec2F const& pos1,
                                                               LuaValue const& pos2,
                                                               std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException> object_query(World& world, LuaEngine& engine,
                                                                  Vec2F const& pos1,
                                                                  LuaValue const& pos2,
                                                                  std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException>
item_drop_query(World& world, LuaEngine& engine, Vec2F const& pos1, LuaValue const& pos2,
                std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException> player_query(World& world, LuaEngine& engine,
                                                                  Vec2F const& pos1,
                                                                  LuaValue const& pos2,
                                                                  std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException>
loungeable_query(World& world, LuaEngine& engine, Vec2F const& pos1, LuaValue const& pos2,
                 std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException>
entity_line_query(World& world, LuaEngine& engine, Vec2F const& pos1, Vec2F const& pos2,
                  std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException>
object_line_query(World& world, LuaEngine& engine, Vec2F const& pos1, Vec2F const& pos2,
                  std::optional<LuaTable> options);
[[nodiscard]] std::expected<LuaTable, StarException>
npc_line_query(World& world, LuaEngine& engine, Vec2F const& pos1, Vec2F const& pos2,
               std::optional<LuaTable> options);
[[nodiscard]] std::expected<bool, StarException> entity_exists(World& world, EntityId entityId);
[[nodiscard]] std::expected<std::optional<Json>, StarException> entity_snapshot(World& world,
                                                                                EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> entity_can_damage(World& world, EntityId sourceId,
                                                                   EntityId targetId);
[[nodiscard]] std::expected<Json, StarException> entity_damage_team(World& world,
                                                                    EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> entity_aggressive(World& world, EntityId entityId);
[[nodiscard]] std::expected<std::optional<LuaString>, StarException>
entity_type(World& world, LuaEngine& engine, EntityId entityId);
[[nodiscard]] std::expected<std::optional<Vec2F>, StarException> entity_position(World& world,
                                                                                 EntityId entityId);
[[nodiscard]] std::expected<std::optional<Vec2F>, StarException> entity_velocity(World& world,
                                                                                 EntityId entityId);
[[nodiscard]] std::expected<std::optional<RectF>, StarException>
entity_meta_bound_box(World& world, EntityId entityId);
[[nodiscard]] std::expected<std::optional<std::uint64_t>, StarException>
entity_currency(World& world, EntityId entityId, String const& currencyType);
[[nodiscard]] std::expected<std::optional<std::uint64_t>, StarException>
entity_has_count_of_item(World& world, EntityId entityId, Json descriptor,
                         std::optional<bool> exactMatch);
[[nodiscard]] std::expected<std::optional<Vec2F>, StarException> entity_health(World& world,
                                                                               EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException> entity_species(World& world,
                                                                                 EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException> entity_gender(World& world,
                                                                                EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException> entity_name(World& world,
                                                                              EntityId entityId);
[[nodiscard]] std::expected<std::optional<Json>, StarException> entity_nametag(World& world,
                                                                               EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException>
entity_description(World& world, EntityId entityId, std::optional<String> const& species);
[[nodiscard]] std::expected<std::optional<List<Drawable>>, StarException>
entity_portrait(World& world, EntityId entityId, String const& portraitMode);
[[nodiscard]] std::expected<std::optional<String>, StarException>
entity_hand_item(World& world, EntityId entityId, String const& handName);
[[nodiscard]] std::expected<Json, StarException>
entity_hand_item_descriptor(World& world, EntityId entityId, String const& handName);
[[nodiscard]] std::expected<std::optional<String>, StarException>
entity_unique_id(World& world, EntityId entityId);
[[nodiscard]] std::expected<Json, StarException>
get_object_parameter(World& world, EntityId entityId, String const& parameterName,
                     std::optional<Json> const& defaultValue);
[[nodiscard]] std::expected<Json, StarException>
get_npc_script_parameter(World& world, EntityId entityId, String const& parameterName,
                         std::optional<Json> const& defaultValue);
[[nodiscard]] std::expected<List<Vec2I>, StarException> object_spaces(World& world,
                                                                      EntityId entityId);
[[nodiscard]] std::expected<std::optional<int>, StarException> farmable_stage(World& world,
                                                                              EntityId entityId);
[[nodiscard]] std::expected<std::optional<int>, StarException> container_size(World& world,
                                                                              EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> container_close(World& world, EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> container_open(World& world, EntityId entityId);
[[nodiscard]] std::expected<Json, StarException> container_items(World& world, EntityId entityId);
[[nodiscard]] std::expected<Json, StarException> container_item_at(World& world, EntityId entityId,
                                                                   std::size_t offset);
[[nodiscard]] std::expected<std::optional<bool>, StarException>
container_consume(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<std::optional<bool>, StarException>
container_consume_at(World& world, EntityId entityId, std::size_t offset, int count);
[[nodiscard]] std::expected<std::optional<std::size_t>, StarException>
container_available(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<Json, StarException> container_take_all(World& world,
                                                                    EntityId entityId);
[[nodiscard]] std::expected<Json, StarException> container_take_at(World& world, EntityId entityId,
                                                                   std::size_t offset);
[[nodiscard]] std::expected<Json, StarException>
container_take_num_items_at(World& world, EntityId entityId, std::size_t offset, int const& count);
[[nodiscard]] std::expected<std::optional<std::size_t>, StarException>
container_items_can_fit(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<Json, StarException>
container_items_fit_where(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<Json, StarException>
container_add_items(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<Json, StarException>
container_stack_items(World& world, EntityId entityId, Json const& items);
[[nodiscard]] std::expected<Json, StarException>
container_put_items_at(World& world, EntityId entityId, Json const& items, std::size_t offset);
[[nodiscard]] std::expected<Json, StarException>
container_swap_items(World& world, EntityId entityId, Json const& items, std::size_t offset);
[[nodiscard]] std::expected<Json, StarException>
container_swap_items_no_combine(World& world, EntityId entityId, Json const& items,
                                std::size_t offset);
[[nodiscard]] std::expected<Json, StarException>
container_item_apply(World& world, EntityId entityId, Json const& items, std::size_t offset);
[[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
call_scripted_entity(World& world, EntityId entityId, String const& function,
                     LuaVariadic<LuaValue> const& args);
[[nodiscard]] std::expected<RpcPromise<Vec2F>, StarException>
find_unique_entity(World& world, String const& uniqueId);
[[nodiscard]] std::expected<RpcPromise<Json>, StarException>
send_entity_message(World& world, LuaEngine& engine, LuaValue targetId, String const& message,
                    LuaVariadic<Json> args);
[[nodiscard]] std::expected<std::optional<List<EntityId>>, StarException>
lounging_entities(World& world, EntityId entityId, std::optional<std::size_t> anchorIndex);
[[nodiscard]] std::expected<std::optional<bool>, StarException>
loungeable_occupied(World& world, EntityId entityId, std::optional<std::size_t> anchorIndex);
[[nodiscard]] std::expected<std::optional<std::size_t>, StarException>
loungeable_anchor_count(World& world, EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> is_monster(World& world, EntityId entityId,
                                                            std::optional<bool> const& aggressive);
[[nodiscard]] std::expected<std::optional<String>, StarException> monster_type(World& world,
                                                                               EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException> npc_type(World& world,
                                                                           EntityId entityId);
[[nodiscard]] std::expected<std::optional<String>, StarException> stagehand_type(World& world,
                                                                                 EntityId entityId);
[[nodiscard]] std::expected<bool, StarException> is_npc(World& world, EntityId entityId,
                                                        std::optional<int> const& damageTeam);
}  // namespace world_entity_callbacks

namespace world_environment_callbacks {
[[nodiscard]] std::expected<float, StarException> light_level(World& world, Vec2F const& position);
[[nodiscard]] std::expected<float, StarException> wind_level(World& world, Vec2F const& position);
[[nodiscard]] std::expected<bool, StarException> breathable(World& world, Vec2F const& position);
[[nodiscard]] std::expected<bool, StarException> underground(World& world, Vec2F const& position);
[[nodiscard]] std::expected<LuaValue, StarException>
material(World& world, LuaEngine& engine, Vec2F const& position, String const& layerName);
[[nodiscard]] std::expected<LuaValue, StarException>
mod(World& world, LuaEngine& engine, Vec2F const& position, String const& layerName);
[[nodiscard]] std::expected<float, StarException>
material_hue_shift(World& world, Vec2F const& position, String const& layerName);
[[nodiscard]] std::expected<float, StarException> mod_hue_shift(World& world, Vec2F const& position,
                                                                String const& layerName);
[[nodiscard]] std::expected<MaterialColorVariant, StarException>
material_color(World& world, Vec2F const& position, String const& layerName);
[[nodiscard]] std::expected<void, StarException> set_material_color(World& world,
                                                                    Vec2F const& position,
                                                                    String const& layerName,
                                                                    MaterialColorVariant color);
[[nodiscard]] std::expected<bool, StarException> damage_tiles(World& world, List<Vec2I> const& arg1,
                                                              String const& arg2, Vec2F const& arg3,
                                                              String const& arg4, float arg5,
                                                              std::optional<unsigned> const& arg6,
                                                              std::optional<EntityId> sourceEntity);
[[nodiscard]] std::expected<bool, StarException>
damage_tile_area(World& world, Vec2F center, float radius, String layer, Vec2F sourcePosition,
                 String damageType, float damage, std::optional<unsigned> const& harvestLevel,
                 std::optional<EntityId> sourceEntity);
[[nodiscard]] std::expected<bool, StarException>
place_material(World& world, Vec2I const& arg1, String const& arg2, String const& arg3,
               std::optional<int> const& arg4, bool arg5);
[[nodiscard]] std::expected<bool, StarException>
replace_materials(World& world, List<Vec2I> const& tilePositions, String const& layer,
                  String const& materialName, std::optional<int> const& hueShift, bool enableDrops);
[[nodiscard]] std::expected<bool, StarException>
replace_material_area(World& world, Vec2F center, float radius, String const& layer,
                      String const& materialName, std::optional<int> const& hueShift,
                      bool enableDrops);
[[nodiscard]] std::expected<bool, StarException> place_mod(World& world, Vec2I const& arg1,
                                                           String const& arg2, String const& arg3,
                                                           std::optional<int> const& arg4,
                                                           bool arg5);
[[nodiscard]] std::expected<List<std::pair<Vec2I, LiquidLevel>>, StarException>
liquid_along_line(World& world, Vec2F const& start, Vec2F const& end);
[[nodiscard]] std::expected<bool, StarException> tile_is_occupied(World& world, Vec2I const& arg1,
                                                                  std::optional<bool> const& arg2,
                                                                  std::optional<bool> const& arg3);
[[nodiscard]] std::expected<double, StarException> time(World& world);
[[nodiscard]] std::expected<std::uint64_t, StarException> day(World& world);
[[nodiscard]] std::expected<double, StarException> time_of_day(World& world);
[[nodiscard]] std::expected<float, StarException> day_length(World& world);
[[nodiscard]] std::expected<std::optional<LiquidLevel>, StarException>
liquid_at(World& world, std::variant<RectF, Vec2I> boundBoxOrPoint);
[[nodiscard]] std::expected<float, StarException> gravity(World& world, Vec2F const& arg1);
[[nodiscard]] std::expected<bool, StarException> spawn_liquid(World& world, Vec2F const& arg1,
                                                              LiquidId arg2, float arg3);
[[nodiscard]] std::expected<std::optional<LiquidLevel>, StarException>
destroy_liquid(World& world, Vec2F const& position);
bool is_tile_protected(World& world, Vec2F const& position);
}  // namespace world_environment_callbacks
}  // namespace lua_bindings

}  // namespace Star

namespace Star { namespace lua_bindings {

namespace {
thread_local RenderFrameScope const* gRenderFrame = nullptr;
}

RenderFrameScope::RenderFrameScope(WorldFrameView const& view,
                                   std::shared_ptr<WorldClient> const& world,
                                   std::shared_ptr<Player> const& player)
    : previous_(gRenderFrame), view_(view), world_(world.get()), player_(player.get()) {
    camera_.restore_render_transform(view.camera);
    gRenderFrame = this;
}

RenderFrameScope::~RenderFrameScope() {
    gRenderFrame = previous_;
}

double RenderFrameScope::time() {
    return gRenderFrame ? gRenderFrame->view_.renderTime : 0;
}

double RenderFrameScope::delta() {
    return gRenderFrame ? gRenderFrame->view_.renderDelta : 0;
}

float RenderFrameScope::interpolation() {
    return gRenderFrame ? gRenderFrame->view_.presentation.interpolation() : 1.0f;
}

WorldCamera const& RenderFrameScope::camera(WorldCamera const& live) {
    return gRenderFrame ? gRenderFrame->camera_ : live;
}

Vec2F RenderFrameScope::position(Entity const& entity) {
    auto position = entity.position();
    if (auto scope = gRenderFrame; scope && scope->world_)
        position += scope->world_->sample_entity(entity, scope->view_.presentation).offset;
    return position;
}

Vec2F RenderFrameScope::position(MovementController const& controller) {
    auto position = controller.position();
    if (auto scope = gRenderFrame; scope && scope->world_ && scope->player_ &&
                                      &scope->player_->movement_controller() == &controller)
        position += scope->world_->sample_entity(*scope->player_, scope->view_.presentation).offset;
    return position;
}

enum class EntityBoundMode { MetaBoundBox, CollisionArea, Position };

inline constexpr auto ENTITY_BOUND_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<EntityBoundMode, std::string_view>>({
        {EntityBoundMode::MetaBoundBox, "MetaBoundBox"},
        {EntityBoundMode::CollisionArea, "CollisionArea"},
        {EntityBoundMode::Position, "Position"},
    }));

template <typename EntityT>
using Selector = std::function<std::expected<bool, StarException>(EntityT&)>;

constexpr std::size_t ENTITY_QUERY_BATCH_GRAIN = 64;
constexpr std::size_t DISTANCE_BATCH_GRAIN = 1024;

// Query-local perception data. Never reuse across callbacks or simulation ticks.
struct EntityQueryGeometrySnapshot {
    Vec2F position;
    RectF bounds;
    EntityId id;
    bool matched = false;
    float distance = 0;
};

struct EntityQuery {
    std::optional<EntityId> withoutEntityId;
    std::optional<ActorFilter::Types> includedTypes;
    bool actorsOnly = false;
    std::optional<String> callScript;
    LuaVariadic<LuaValue> callScriptArgs;
    LuaValue callScriptResult = LuaBoolean(true);
    std::optional<Line2F> lineQuery;
    std::optional<PolyF> polyQuery;
    std::optional<RectF> rectQuery;
    std::optional<std::pair<Vec2F, float>> radiusQuery;
    EntityBoundMode boundMode = EntityBoundMode::CollisionArea;
    std::optional<LuaString> order;

    [[nodiscard]] std::expected<void, StarException>
    read_types(std::optional<LuaTable> const& types);
    [[nodiscard]] std::expected<void, StarException> read(LuaTable const& options);

    template <typename EntityT, typename Result = LuaTable>
    [[nodiscard]] std::expected<Result, StarException> run(World& world, LuaEngine& engine,
                                                           std::optional<LuaTable> const& options,
                                                           Selector<EntityT> const& selector);
};

std::expected<void, StarException> EntityQuery::read(LuaTable const& options) {
    auto withoutEntityIdResult = options.get<std::optional<EntityId>>("withoutEntityId");
    if (!withoutEntityIdResult)
        return std::unexpected(std::move(withoutEntityIdResult.error()));
    withoutEntityId = *withoutEntityIdResult;
    auto types = options.get<std::optional<LuaTable>>("includedTypes");
    if (!types)
        return std::unexpected(std::move(types.error()));
    if (auto result = read_types(*types); !result)
        return result;

    auto callScriptNameResult = options.get<std::optional<String>>("callScript");
    if (!callScriptNameResult)
        return std::unexpected(std::move(callScriptNameResult.error()));
    callScript = std::move(*callScriptNameResult);
    auto callScriptArgsResult = options.get<std::optional<List<LuaValue>>>("callScriptArgs");
    if (!callScriptArgsResult)
        return std::unexpected(std::move(callScriptArgsResult.error()));
    if (*callScriptArgsResult)
        callScriptArgs = LuaVariadic<LuaValue>(std::move(**callScriptArgsResult));
    auto callScriptResultOptionalResult = options.get<std::optional<LuaValue>>("callScriptResult");
    if (!callScriptResultOptionalResult)
        return std::unexpected(std::move(callScriptResultOptionalResult.error()));
    if (*callScriptResultOptionalResult)
        callScriptResult = std::move(**callScriptResultOptionalResult);

    auto lineQueryResult = options.get<std::optional<Line2F>>("line");
    if (!lineQueryResult)
        return std::unexpected(std::move(lineQueryResult.error()));
    lineQuery = std::move(*lineQueryResult);
    auto polyQueryResult = options.get<std::optional<PolyF>>("poly");
    if (!polyQueryResult)
        return std::unexpected(std::move(polyQueryResult.error()));
    polyQuery = std::move(*polyQueryResult);
    auto rectQueryResult = options.get<std::optional<RectF>>("rect");
    if (!rectQueryResult)
        return std::unexpected(std::move(rectQueryResult.error()));
    rectQuery = std::move(*rectQueryResult);
    auto radiusResult = options.get<std::optional<float>>("radius");
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    auto radius = std::move(*radiusResult);
    if (radius) {
        auto centerResult = options.get<Vec2F>("center");
        if (!centerResult)
            return std::unexpected(std::move(centerResult.error()));
        auto center = std::move(*centerResult);
        radiusQuery = std::make_pair(center, *radius);
    }

    auto boundModeNameResult = options.get<std::optional<String>>("boundMode");
    if (!boundModeNameResult)
        return std::unexpected(std::move(boundModeNameResult.error()));
    if (*boundModeNameResult) {
        auto parsed = enum_value<ENTITY_BOUND_MODE_NAMES>(**boundModeNameResult);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        boundMode = *parsed;
    }
    auto orderResult = options.get<std::optional<LuaString>>("order");
    if (!orderResult)
        return std::unexpected(std::move(orderResult.error()));
    order = std::move(*orderResult);
    return {};
}

std::expected<void, StarException> EntityQuery::read_types(std::optional<LuaTable> const& types) {
    if (!types)
        return {};
    auto& mask = includedTypes.emplace();
    actorsOnly = true;
    auto add = [&](EntityType type) {
        mask[std::to_underlying(type)] = true;
        actorsOnly &= is_actor_type(type);
    };
    auto include = [&](StringView name) -> std::expected<void, StarException> {
        if (name == "mobile" || name == "creature") {
            add(EntityType::Player);
            add(EntityType::Monster);
            add(EntityType::Npc);
            if (name == "mobile") {
                add(EntityType::Projectile);
                add(EntityType::ItemDrop);
                add(EntityType::PlantDrop);
                add(EntityType::Vehicle);
            }
        } else {
            auto type = enum_value<ENTITY_TYPE_NAMES>(name);
            if (!type)
                return std::unexpected(std::move(type.error()));
            add(*type);
        }
        return {};
    };
    return types->iterate(
        [&](LuaStackValue, LuaStackValue value) -> std::expected<void, StarException> {
            if (value.is<LuaString>())
                return include(value.string_view());
            // Preserve LuaString's numeric coercion and conversion diagnostics.
            auto converted = value.to<LuaString>();
            if (!converted)
                return std::unexpected(std::move(converted.error()));
            return include(converted->view());
        });
}

template <typename EntityT, typename Result>
std::expected<Result, StarException> EntityQuery::run(World& world, LuaEngine& engine,
                                                      std::optional<LuaTable> const& options,
                                                      Selector<EntityT> const& selector) {
    constexpr bool COUNT_ONLY = std::same_as<Result, std::size_t>;
    performance::Span timing(performance::Metric::LuaEntityQuery);
    // Caller-supplied tables are observable. Read them after all positional writes,
    // including any changes made by __newindex, in the original field order.
    if (options) {
        if (auto result = read(*options); !result)
            return std::unexpected(std::move(result.error()));
    }
    bool const globalQuery = !lineQuery && !polyQuery && !rectQuery && !radiusQuery;
    auto geometry = world.geometry();
    auto batches = world.root().simulation_batches().shared_world();

    // Line traversal checks every live bound before filtering, even for actors.
    // Selectors must see even candidates later rejected by an option.
    constexpr bool TYPED_ACTOR = std::same_as<EntityT, Monster> || std::same_as<EntityT, Npc> ||
                                 std::same_as<EntityT, Player>;
    bool const actorView = !lineQuery && (TYPED_ACTOR || (actorsOnly && !selector));
    ActorFilter actorFilter;
    if (actorView && !selector) {
        if (includedTypes) {
            actorFilter.types = *includedTypes;
            includedTypes.reset();
        }
        actorFilter.excluded = withoutEntityId.value_or(NULL_ENTITY_ID);
        withoutEntityId.reset();
        if constexpr (TYPED_ACTOR) {
            constexpr auto type = std::same_as<EntityT, Monster> ? EntityType::Monster
                                  : std::same_as<EntityT, Npc>   ? EntityType::Npc
                                                                 : EntityType::Player;
            actorFilter.types &= ActorFilter::Types(1u << std::to_underlying(type));
        }
    }

    auto ownerAccepts = [&](EntityT& entity) -> std::expected<bool, StarException> {
        if (selector) {
            auto selectedResult = selector(entity);
            if (!selectedResult)
                return std::unexpected(std::move(selectedResult.error()));
            auto selected = std::move(*selectedResult);
            if (!selected)
                return false;
        }

        if (includedTypes) {
            auto type = std::to_underlying(entity.entity_type());
            if (type >= includedTypes->size() || !(*includedTypes)[type])
                return false;
        }

        if (withoutEntityId && entity.entity_id() == *withoutEntityId)
            return false;

        if (callScript) {
            auto scriptedEntity = as_ref<ScriptedEntity>(entity);
            if (!scriptedEntity || !scriptedEntity->get().is_master() ||
                !world.can_interact_with(entity))
                return false;

            auto scriptResult = scriptedEntity->get().dispatch_script(*callScript, callScriptArgs);
            if (!scriptResult)
                return std::unexpected(std::move(scriptResult.error()));
            auto& res = *scriptResult;
            if (!res || *res != callScriptResult)
                return false;
        }

        return true;
    };

    auto snapshotGeometry = [&](Entity const& entity) -> EntityQueryGeometrySnapshot {
        auto position = entity.position();
        RectF bounds = RectF::null();
        if (boundMode == EntityBoundMode::MetaBoundBox) {
            // If using MetaBoundBox, the regular line / box query methods already
            // enforce collision with MetaBoundBox
            if (radiusQuery)
                bounds = entity.meta_bound_box().translated(position);
        } else if (boundMode == EntityBoundMode::CollisionArea) {
            // Collision area queries either query based on the collision area if
            // that's given, or as a fallback the regular bound box.
            bounds = entity.collision_area();
            if (bounds.is_null())
                bounds = entity.meta_bound_box();
            bounds.translate(position);
        }
        return {position, bounds, entity.entity_id()};
    };

    // Options may supply several shapes. Only a radius that actually drives the
    // position test has the same center as the nearest ordering.
    bool const radialPosition = boundMode == EntityBoundMode::Position && radiusQuery &&
                                !lineQuery && !polyQuery && !rectQuery;
    // Borrow only read-only shapes and geometry, not the Lua options or live entities.
    auto geometryMatches =
        [&geometry, boundMode = boundMode, &lineQuery = lineQuery, &polyQuery = polyQuery,
         &rectQuery = rectQuery,
         &radiusQuery = radiusQuery](EntityQueryGeometrySnapshot const& snapshot,
                                     float& distance) -> std::expected<bool, StarException> {
        if (boundMode == EntityBoundMode::MetaBoundBox) {
            if (radiusQuery)
                return geometry.rect_intersects_circle(snapshot.bounds, radiusQuery->first,
                                                       radiusQuery->second);
        } else if (boundMode == EntityBoundMode::CollisionArea) {
            if (lineQuery)
                return geometry.line_intersects_rect(*lineQuery, snapshot.bounds);
            if (polyQuery)
                return geometry.poly_intersects_poly(*polyQuery, PolyF(snapshot.bounds));
            if (rectQuery)
                return geometry.rect_intersects_rect(*rectQuery, snapshot.bounds);
            if (radiusQuery)
                return geometry.rect_intersects_circle(snapshot.bounds, radiusQuery->first,
                                                       radiusQuery->second);
        } else if (boundMode == EntityBoundMode::Position) {
            if (lineQuery)
                return geometry.line_intersects_rect(*lineQuery,
                                                     RectF(snapshot.position, snapshot.position));
            if (polyQuery)
                return geometry.poly_contains(*polyQuery, snapshot.position);
            if (rectQuery)
                return geometry.rect_contains(*rectQuery, snapshot.position);
            if (radiusQuery) {
                distance = geometry.diff(radiusQuery->first, snapshot.position).magnitude();
                return distance <= radiusQuery->second;
            }
        }

        return true;
    };

    // The traversal pins each candidate through the callback, even on reentry.
    // Retain only accepted entities. Script selectors must run in encounter order
    // before geometry and may remove future candidates or fail mid-traversal.
    bool const testGeometry =
        !globalQuery && (boundMode != EntityBoundMode::MetaBoundBox || radiusQuery);
    bool const defer = testGeometry && !selector && !callScript;
    auto accepts = [&](Entity& entity) -> std::expected<bool, StarException> {
        auto typed = as_ref<EntityT>(entity);
        if (!typed)
            return false;
        auto accepted = ownerAccepts(typed->get());
        if (!accepted || !*accepted || !testGeometry || defer)
            return accepted;
        auto snapshot = snapshotGeometry(entity);
        return geometryMatches(snapshot, snapshot.distance);
    };
    // A pure actor walk can release each owner as soon as the spatial visitor
    // returns. Other walks retain the existing live-owner sampling boundary.
    bool const nearest = order && *order == "nearest";
    bool const snapshotActors = actorView && defer;
    // Global and broad-phase-only actor walks without a distance key need
    // neither an owner pin nor a geometry sample after the visitor returns.
    bool const idsOnly = actorView && !testGeometry && !nearest && !selector && !callScript;
    SmallList<EntityId, ENTITY_QUERY_BATCH_GRAIN> actorIds;
    SmallList<EntityQueryGeometrySnapshot, 16> snapshots;
    SmallList<std::shared_ptr<Entity>, 16> entities;
    std::int64_t candidates = 0;
    std::size_t resultCount = 0;
    // Count-only walks need no owner pins, sort keys or result array. Bound the
    // scratch space even for an unbounded world query, and reuse it across waves.
    constexpr auto COUNT_WINDOW = ENTITY_QUERY_BATCH_GRAIN * SimulationBatches::MAX_PARTITIONS;
    auto countWindow = [&]() -> std::expected<void, StarException> {
        performance::Span timingGeometry(performance::Metric::LuaQueryGeometry);
        std::array<std::size_t, SimulationBatches::MAX_PARTITIONS> counts{};
        auto compute = [&rows = std::as_const(snapshots), &geometryMatches,
                        &counts](std::size_t first, std::size_t last,
                                 std::size_t slot) -> std::expected<void, StarException> {
            std::size_t hits = 0;
            for (auto i = first; i < last; ++i) {
                float distance;
                auto match = geometryMatches(rows[i], distance);
                if (!match)
                    return std::unexpected(std::move(match.error()));
                hits += *match;
            }
            counts[slot] = hits;
            return {};
        };
        enum class Job { Filter, Reduce, Count };
        using R = TickResource;
        static constexpr SystemGraph<Job> PIPELINE{{Job::Filter, 0, RESOURCES<R::PerceptionInputs>,
                                                    RESOURCES<R::PerceptionResults>,
                                                    SystemThread::Worker},
                                                   {Job::Reduce, 0, RESOURCES<R::PerceptionResults>,
                                                    RESOURCES<R::PerceptionInputs>}};
        return PIPELINE.run(batches, [&](Job job) -> std::expected<void, StarException> {
            if (job == Job::Filter)
                return batches.run(snapshots.size(), ENTITY_QUERY_BATCH_GRAIN, compute);
            for (auto count : counts)
                resultCount += count;
            snapshots.clear();
            return {};
        });
    };
    auto collect =
        [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
        if (performance::ENABLED)
            ++candidates;
        auto accepted = accepts(*entity);
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (*accepted) {
            if constexpr (COUNT_ONLY) {
                if (!defer)
                    ++resultCount;
                else {
                    snapshots.push_back(snapshotGeometry(*entity));
                    if (snapshots.size() == COUNT_WINDOW)
                        return countWindow();
                }
            } else if (idsOnly)
                actorIds.push_back(entity->entity_id());
            else if (snapshotActors)
                snapshots.push_back(snapshotGeometry(*entity));
            else
                entities.push_back(entity);
        }
        return {};
    };

    auto nearestCenter = [&] {
        if (lineQuery)
            return lineQuery->min();
        if (polyQuery)
            return polyQuery->center();
        if (rectQuery)
            return rectQuery->center();
        return radiusQuery ? radiusQuery->first : Vec2F{};
    };

    // Project the sorted indices directly into Lua. Keep the same key/index
    // type, input order and distance-only std::sort as sort_by_key for ties.
    using DistanceIndex = std::pair<float, std::size_t>;
    SmallList<DistanceIndex, 16> nearestKeys;
    // Traversals are synchronous, including nested selectors. Borrow this
    // query's collector instead of heap-copying its captures into EntityCallback.
    auto visitor = std::ref(collect);
    if (globalQuery) {
        auto result = actorView ? world.for_each_actor({}, visitor, actorFilter)
                                : world.for_all_entities(visitor);
        if (!result)
            return std::unexpected(std::move(result.error()));
    } else {
        auto region = [&](RectF const& bounds) {
            return actorView ? world.for_each_actor(bounds, visitor, actorFilter)
                             : world.for_each_entity(bounds, visitor);
        };
        auto query = [&] {
            if (lineQuery)
                return world.for_each_entity_line(lineQuery->min(), lineQuery->max(), visitor);
            if (polyQuery)
                return region(polyQuery->bounding_box());
            if (rectQuery)
                return region(*rectQuery);
            auto extent = Vec2F::filled(radiusQuery->second);
            return region(RectF(radiusQuery->first - extent, radiusQuery->first + extent));
        };
        if (auto result = query(); !result)
            return std::unexpected(std::move(result.error()));
        if constexpr (COUNT_ONLY) {
            if (!snapshots.empty()) {
                if (auto result = countWindow(); !result)
                    return std::unexpected(std::move(result.error()));
            }
        } else if (defer) {
            performance::Span timingGeometry(performance::Metric::LuaQueryGeometry);
            auto count = snapshotActors ? snapshots.size() : entities.size();
            bool const needKeys = nearest && count > 1;
            if (needKeys)
                nearestKeys.reserve(count);
            bool const measureDistance = needKeys && !radialPosition;
            auto const center = measureDistance ? nearestCenter() : Vec2F{};
            auto evaluate =
                [&](EntityQueryGeometrySnapshot& row) -> std::expected<void, StarException> {
                auto match = geometryMatches(row, row.distance);
                if (!match)
                    return std::unexpected(std::move(match.error()));
                row.matched = *match;
                if (measureDistance && row.matched)
                    row.distance = geometry.diff(row.position, center).magnitude();
                return {};
            };
            bool const parallel = batches.parallel(count, ENTITY_QUERY_BATCH_GRAIN);
            if (parallel) {
                if (!snapshotActors) {
                    snapshots.reserve(count);
                    for (auto const& entity : entities)
                        snapshots.push_back(snapshotGeometry(*entity));
                }
                auto compute = [&](std::size_t first, std::size_t last,
                                   std::size_t) -> std::expected<void, StarException> {
                    for (auto i = first; i < last; ++i)
                        if (auto result = evaluate(snapshots[i]); !result)
                            return result;
                    return {};
                };
                if (auto result = batches.run(count, ENTITY_QUERY_BATCH_GRAIN, compute); !result)
                    return std::unexpected(std::move(result.error()));
            }
            // Compact in encounter order, independently of worker completion.
            std::size_t kept = 0;
            auto keep = [&](std::size_t i, EntityQueryGeometrySnapshot const& row) {
                if (!row.matched)
                    return;
                // A nearest key can address the original actor row, even
                // across holes. Otherwise only its ID is still observable.
                if (needKeys)
                    nearestKeys.emplace_back(row.distance, snapshotActors ? i : kept);
                if (kept != i) {
                    if (!snapshotActors)
                        entities[kept] = std::move(entities[i]);
                    else if (!needKeys)
                        snapshots[kept].id = row.id;
                }
                ++kept;
            };
            for (std::size_t i = 0; i < count; ++i) {
                if (parallel) {
                    keep(i, snapshots[i]);
                } else if (snapshotActors) {
                    if (auto result = evaluate(snapshots[i]); !result)
                        return std::unexpected(std::move(result.error()));
                    keep(i, snapshots[i]);
                } else {
                    auto row = snapshotGeometry(*entities[i]);
                    if (auto result = evaluate(row); !result)
                        return std::unexpected(std::move(result.error()));
                    keep(i, row);
                }
            }
            resultCount = kept;
            if (!snapshotActors)
                entities.resize(kept);
            else if (!needKeys)
                snapshots.resize(kept);
        }
    }

    if (!COUNT_ONLY && nearest && !defer && entities.size() > 1) {
        // A later selector can move an earlier match. Only sample these keys
        // once every callback (including nested queries) has returned.
        auto const center = nearestCenter();
        auto const orderGeometry = world.geometry();
        nearestKeys.reserve(entities.size());
        if (batches.parallel(entities.size(), DISTANCE_BATCH_GRAIN)) {
            List<Vec2F> positions;
            positions.reserve(entities.size());
            for (auto const& entity : entities)
                positions.push_back(entity->position());
            nearestKeys.resize(entities.size());
            auto compute = [&](std::size_t first, std::size_t last,
                               std::size_t) -> std::expected<void, StarException> {
                for (auto i = first; i < last; ++i)
                    nearestKeys[i] = {orderGeometry.diff(positions[i], center).magnitude(), i};
                return {};
            };
            if (auto result = batches.run(positions.size(), DISTANCE_BATCH_GRAIN, compute); !result)
                return std::unexpected(std::move(result.error()));
        } else {
            for (auto const& entity : entities)
                nearestKeys.emplace_back(orderGeometry.diff(entity->position(), center).magnitude(),
                                         nearestKeys.size());
        }
    } else if (order && !nearest) {
        if (*order != "random")
            return std::unexpected(
                StarException(Star::format("Unsupported query order {}", order->view())));
        // RandomService::shuffle seeds a private stream even for zero hits.
        if constexpr (COUNT_ONLY)
            world.services().random.next_u64();
        else if (idsOnly)
            world.services().random.shuffle(actorIds);
        else if (snapshotActors)
            world.services().random.shuffle(snapshots);
        else
            world.services().random.shuffle(entities);
    }

    if (!COUNT_ONLY && !defer)
        resultCount = idsOnly ? actorIds.size() : entities.size();
    if (resultCount > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return std::unexpected(LuaException("Too many entries for a Lua entity query table"));
    if (performance::ENABLED) {
        performance::counter(performance::Metric::LuaQueryCandidates, candidates);
        performance::counter(performance::Metric::LuaQueryResults, resultCount);
    }
    if constexpr (COUNT_ONLY) {
        return resultCount;
    } else {
        if (nearestKeys.size() > 1) {
            performance::Span timingSort(performance::Metric::LuaQuerySort);
            std::sort(nearestKeys.begin(), nearestKeys.end(),
                      [](DistanceIndex const& a, DistanceIndex const& b) {
                          return a.first < b.first;
                      });
        }
        performance::Span timingTable(performance::Metric::LuaQueryTable);
        auto idAt = [&](std::size_t i) {
            if (idsOnly)
                return actorIds[i];
            if (!nearestKeys.empty())
                i = nearestKeys[i].second;
            return snapshotActors ? snapshots[i].id : entities[i]->entity_id();
        };
        return engine.create_array_table(std::views::iota(std::size_t{}, resultCount) |
                                         std::views::transform(idAt));
    }
}

template <typename EntityT, typename Result = LuaTable>
[[nodiscard]] std::expected<Result, StarException>
entity_query(World& world, LuaEngine& engine, Vec2F const& pos1, LuaValue const& pos2,
             std::optional<LuaTable> options, Selector<EntityT> selector = {}) {
    EntityQuery query;
    auto radiusResult = engine.lua_maybe_to<float>(pos2);
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    if (auto radius = *radiusResult) {
        if (options) {
            if (auto result = options->set("center", pos1); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = options->set("radius", *radius); !result)
                return std::unexpected(std::move(result.error()));
        } else {
            query.radiusQuery.emplace(pos1, *radius);
        }
    } else {
        auto position = engine.lua_to<Vec2F>(pos2);
        if (!position)
            return std::unexpected(std::move(position.error()));
        RectF rect(pos1, *position);
        if (options) {
            if (auto result = options->set("rect", rect); !result)
                return std::unexpected(std::move(result.error()));
        } else if (!rect.is_null()) {
            // A null rectangle is encoded as Lua nil, i.e. no rectangle filter.
            query.rectQuery = rect;
        }
    }
    return query.run<EntityT, Result>(world, engine, options, selector);
}

template <typename EntityT>
[[nodiscard]] std::expected<LuaTable, StarException>
entity_line_query(World& world, LuaEngine& engine, Vec2F const& point1, Vec2F const& point2,
                  std::optional<LuaTable> options, Selector<EntityT> selector = {}) {
    EntityQuery query;
    Line2F line(point1, point2);
    if (options) {
        if (auto result = options->set("line", line); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        query.lineQuery = line;
    }
    return query.run<EntityT>(world, engine, options, selector);
}

static bool can_build(World const& world) {
    return world.has_world_permission(WorldPermissionType::Build);
}

static std::expected<WorldPermissionType, StarException>
world_permission(std::optional<String> const& name) {
    if (!name || *name == "Build")
        return WorldPermissionType::Build;
    if (*name == "Container" || *name == "Containers")
        return WorldPermissionType::Containers;
    if (*name == "Interact")
        return WorldPermissionType::Interact;
    return std::unexpected(StarException::format("Unknown world permission '{}'", *name));
}

// Lua's ordinary ConnectionId conversion narrows integers and truncates floats.
static std::expected<ConnectionId, StarException> permission_connection(LuaValue const& value) {
    if (std::holds_alternative<LuaInt>(value)) {
        auto id = std::get<LuaInt>(value);
        if (id >= 0 && id <= MAX_CLIENT_SUB_WORLD_CONNECTION_ID)
            return static_cast<ConnectionId>(id);
    } else if (std::holds_alternative<LuaFloat>(value)) {
        auto id = std::get<LuaFloat>(value);
        if (id >= 0 && id <= MAX_CLIENT_SUB_WORLD_CONNECTION_ID && id == std::trunc(id))
            return static_cast<ConnectionId>(id);
    }
    return std::unexpected(StarException("Invalid world connection ID"));
}

// Thread-safe callbacks that can be used from any thread under the world
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_thread_callbacks(SpatialLogger& debug, World& world) {
    LuaCallbacks callbacks;

    if (auto result = add_world_debug_callbacks(debug, callbacks); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_world_geometry_callbacks(callbacks, world); !result)
        return std::unexpected(std::move(result.error()));

    return callbacks;
}

[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_world_callbacks(World& world, LuaCallbacks callbacks,
                     std::optional<std::reference_wrapper<std::uint64_t>> projectileRevision) {

    if (auto result = add_world_environment_callbacks(callbacks, world); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_world_entity_callbacks(callbacks, world); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_world_collision_callbacks(callbacks, world); !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("havePermission",
                                        [&world](std::optional<String> const& name) {
                                            return world_permission(name).transform(
                                                [&world](auto type) {
                                                    return world.has_world_permission(type);
                                                });
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      bool, String, Vec2I, std::optional<int>,
                      Json>("placeObject",
                            [&world](String const& name, Vec2I const& position,
                                     std::optional<int> const& direction, Json const& parameters) {
                                return world_callbacks::place_object(world, name, position,
                                                                     direction, parameters);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<EntityId>, Json, Vec2F, std::optional<std::size_t>, Json,
                      std::optional<Vec2F>,
                      std::optional<float>>("spawnItem",
                                            [&world](Json const& item, Vec2F const& position,
                                                     std::optional<std::size_t> const& count,
                                                     Json const& parameters,
                                                     std::optional<Vec2F> const& velocity,
                                                     std::optional<float> const& intangibleTime) {
                                                return world_callbacks::spawn_item(world, item,
                                                                                   position, count,
                                                                                   parameters,
                                                                                   velocity,
                                                                                   intangibleTime);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                List<EntityId>, Vec2F, String, float,
                std::optional<std::uint64_t>>("spawnTreasure",
                                              [&world](Vec2F const& position, String const& pool,
                                                       float level,
                                                       std::optional<std::uint64_t> seed) {
                                                  return world_callbacks::spawn_treasure(world,
                                                                                         position,
                                                                                         pool,
                                                                                         level,
                                                                                         seed);
                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<EntityId>, String, Vec2F,
                std::optional<JsonObject>>("spawnMonster",
                                           [&world](String const& type, Vec2F const& position,
                                                    std::optional<JsonObject> const& parameters) {
                                               return world_callbacks::spawn_monster(world, type,
                                                                                     position,
                                                                                     parameters);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<EntityId>, Vec2F, String, String, float, std::optional<std::uint64_t>,
                Json>("spawnNpc",
                      [&world](Vec2F const& position, String const& species, String const& type,
                               float level, std::optional<std::uint64_t> seed,
                               Json const& parameters) {
                          return world_callbacks::spawn_npc(world, position, species, type, level,
                                                            seed, parameters);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<EntityId>, Vec2F, String,
                Json>("spawnStagehand",
                      [&world](Vec2F const& position, String const& type, Json const& parameters) {
                          return world_callbacks::spawn_stagehand(world, position, type,
                                                                  parameters);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<EntityId>, String, Vec2F, std::optional<EntityId>,
                      std::optional<Vec2F>, bool,
                      Json>("spawnProjectile",
                            [&world, projectileRevision](String const& type, Vec2F const& position,
                                                         std::optional<EntityId> const& source,
                                                         std::optional<Vec2F> const& direction,
                                                         bool trackSource, Json const& parameters) {
                                auto result =
                                    world_callbacks::spawn_projectile(world, type, position, source,
                                                                      direction, trackSource,
                                                                      parameters);
                                if (projectileRevision && result && *result)
                                    ++projectileRevision->get();
                                return result;
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<EntityId>, String, Vec2F,
                Json>("spawnVehicle",
                      [&world](String const& type, Vec2F const& position, Json const& parameters) {
                          return world_callbacks::spawn_vehicle(world, type, position, parameters);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto server = as_ref<WorldServer>(world)) {
        if (auto result = callbacks.register_callback_with_signature<
                          Json, String, Json>("getModData",
                                              [&host = server->get()](String const& key,
                                                                      Json const& def) {
                                                  return host.mod_data(key, def);
                                              });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          bool, String, Json>("setModData",
                                              [&host = server->get()](String const& key,
                                                                      Json const& value) {
                                                  return host.set_mod_data(key, value);
                                              });
            !result)
            return std::unexpected(std::move(result.error()));
    }
    if (auto result = callbacks.register_callback_with_signature<
                      Json, String, Json>("getProperty",
                                          [&world](String const& name, Json const& def) {
                                              return world_callbacks::get_property(world, name,
                                                                                   def);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, String, Json>("setProperty",
                                          [&world](String const& name, Json const& value) {
                                              return world_callbacks::set_property(world, name,
                                                                                   value);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<platformer_a_star::Path>, Vec2F, Vec2F, ActorMovementParameters,
                platformer_a_star::Parameters>("findPlatformerPath",
                                               [&world](Vec2F const& start, Vec2F const& end,
                                                        ActorMovementParameters&& movement,
                                                        platformer_a_star::Parameters&& search) {
                                                   return world_callbacks::
                                                       find_platformer_path(world, start, end,
                                                                            std::move(movement),
                                                                            std::move(search));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::shared_ptr<platformer_a_star::PathFinder>, Vec2F, Vec2F,
                ActorMovementParameters,
                platformer_a_star::Parameters>("platformerPathStart",
                                               [&world](Vec2F const& start, Vec2F const& end,
                                                        ActorMovementParameters&& movement,
                                                        platformer_a_star::Parameters&& search) {
                                                   return world_callbacks::
                                                       platformer_path_start(world, start, end,
                                                                             std::move(movement),
                                                                             std::move(search));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("name",
                                        [&world]() -> std::optional<String> {
                                            if (auto serverWorld = as_ref<WorldServer>(world)) {
                                                if (auto worldTemplate =
                                                        serverWorld->get().world_template())
                                                    return worldTemplate->world_name();
                                            } else if (auto clientWorld =
                                                           as_ref<WorldClient>(world)) {
                                                if (auto worldTemplate =
                                                        clientWorld->get().current_template())
                                                    return worldTemplate->world_name();
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("type",
                                        [&world](LuaEngine& engine)
                                            -> std::expected<LuaString, StarException> {
                                            if (auto serverWorld = as_ref<WorldServer>(world)) {
                                                if (auto worldParameters = serverWorld->get()
                                                                               .world_template()
                                                                               ->world_parameters())
                                                    return engine.create_string(
                                                        worldParameters->typeName);
                                            } else if (auto clientWorld =
                                                           as_ref<WorldClient>(world)) {
                                                if (auto worldParameters = clientWorld->get()
                                                                               .current_template()
                                                                               ->world_parameters())
                                                    return engine.create_string(
                                                        worldParameters->typeName);
                                            }
                                            return engine.create_string("unknown");
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("inSurfaceLayer",
                                        [&world](Vec2I const& position) -> bool {
                                            if (auto serverWorld = as_ref<WorldServer>(world))
                                                return serverWorld->get()
                                                    .world_template()
                                                    ->in_surface_layer(position);
                                            else if (auto clientWorld = as_ref<WorldClient>(world))
                                                return clientWorld->get()
                                                    .current_template()
                                                    ->in_surface_layer(position);
                                            return false;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("surfaceLevel",
                                        [&world]() -> float {
                                            if (auto serverWorld = as_ref<WorldServer>(world))
                                                return serverWorld->get()
                                                    .world_template()
                                                    ->surface_level();
                                            else if (auto clientWorld = as_ref<WorldClient>(world))
                                                return clientWorld->get()
                                                    .current_template()
                                                    ->surface_level();
                                            else
                                                return world.geometry().size()[1] / 2.0f;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("terrestrial",
                                        [&world]() -> bool {
                                            if (auto serverWorld = as_ref<WorldServer>(world)) {
                                                if (auto worldParameters = serverWorld->get()
                                                                               .world_template()
                                                                               ->world_parameters())
                                                    return worldParameters->type() ==
                                                           WorldParametersType::
                                                               TerrestrialWorldParameters;
                                            } else if (auto clientWorld =
                                                           as_ref<WorldClient>(world)) {
                                                if (auto worldParameters = clientWorld->get()
                                                                               .current_template()
                                                                               ->world_parameters())
                                                    return worldParameters->type() ==
                                                           WorldParametersType::
                                                               TerrestrialWorldParameters;
                                            }
                                            return false;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("biomeBlocksAt",
                                        [&world](Vec2I position)
                                            -> std::expected<std::optional<List<MaterialId>>,
                                                             StarException> {
                                            std::shared_ptr<WorldTemplate const> worldTemplate;
                                            if (auto client = as_ref<WorldClient>(world))
                                                worldTemplate = client->get().current_template();
                                            else if (auto server = as_ref<WorldServer>(world))
                                                worldTemplate = server->get().world_template();
                                            if (worldTemplate) {
                                                auto blockResult =
                                                    worldTemplate->block_info(position[0],
                                                                              position[1]);
                                                if (!blockResult)
                                                    return std::unexpected(
                                                        std::move(blockResult.error()));
                                                auto block = std::move(*blockResult);
                                                auto biomeResult =
                                                    worldTemplate->biome(block.blockBiomeIndex);
                                                if (!biomeResult)
                                                    return std::unexpected(
                                                        std::move(biomeResult.error()));
                                                auto biome = std::move(*biomeResult);
                                                if (biome) {
                                                    List<MaterialId> blocks = {biome->mainBlock};
                                                    blocks.append_range(biome->subBlocks);
                                                    return blocks;
                                                }
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("dungeonId",
                                        [&world](Vec2I position)
                                            -> std::expected<DungeonId, StarException> {
                                            if (auto serverWorld = as_ref<WorldServer>(world)) {
                                                return serverWorld->get().dungeon_id(position);
                                            } else {
                                                auto clientWorld = convert_ref<WorldClient>(world);
                                                if (!clientWorld)
                                                    return std::unexpected(
                                                        std::move(clientWorld.error()));
                                                return clientWorld->get().dungeon_id(position);
                                            }
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("biomeAt",
                                        [&world](
                                            Vec2I position) -> std::expected<Json, StarException> {
                                            std::shared_ptr<WorldTemplate const> worldTemplate;
                                            if (auto client = as_ref<WorldClient>(world))
                                                worldTemplate = client->get().current_template();
                                            else if (auto server = as_ref<WorldServer>(world))
                                                worldTemplate = server->get().world_template();
                                            if (worldTemplate) {
                                                auto blockResult =
                                                    worldTemplate->block_info(position[0],
                                                                              position[1]);
                                                if (!blockResult)
                                                    return std::unexpected(
                                                        std::move(blockResult.error()));
                                                auto block = std::move(*blockResult);
                                                auto biomeResult =
                                                    worldTemplate->biome(block.blockBiomeIndex);
                                                if (!biomeResult)
                                                    return std::unexpected(
                                                        std::move(biomeResult.error()));
                                                auto biome = std::move(*biomeResult);
                                                if (biome) {
                                                    return biome->to_json();
                                                }
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("blockInfoAt",
                                        [&world](
                                            Vec2I position) -> std::expected<Json, StarException> {
                                            std::shared_ptr<WorldTemplate const> worldTemplate;
                                            if (auto client = as_ref<WorldClient>(world))
                                                worldTemplate = client->get().current_template();
                                            else if (auto server = as_ref<WorldServer>(world))
                                                worldTemplate = server->get().world_template();
                                            if (!worldTemplate)
                                                return {};
                                            auto blockResult =
                                                worldTemplate->block_info(position[0], position[1]);
                                            if (!blockResult)
                                                return std::unexpected(
                                                    std::move(blockResult.error()));
                                            auto block = std::move(*blockResult);
                                            return block.to_json();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto clientWorld = as_ref<WorldClient>(world)) {
        if (auto result = callbacks.register_callback("permissionConnection",
                                                      [&world]() { return world.connection(); });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("inWorld",
                                                      [clientWorld]() {
                                                          return clientWorld->get().in_world();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("mainPlayer",
                                                      [clientWorld]() -> std::optional<int> {
                                                          if (clientWorld->get().is_headless()) {
                                                              return {};
                                                          } else {
                                                              return clientWorld->get()
                                                                  .client_state()
                                                                  .player_id();
                                                          }
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("headless",
                                                      [clientWorld]() {
                                                          return clientWorld->get().is_headless();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("subWorldId",
                                                      [clientWorld]() {
                                                          return clientWorld->get().sub_world_id();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("isClient", []() { return true; }); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("isServer", []() { return false; }); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("latency",
                                                      [clientWorld]() {
                                                          return clientWorld->get().latency();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    void, EntityId>("resendEntity",
                                    [clientWorld](EntityId entity) {
                                        return client_world_callbacks::resend_entity(clientWorld
                                                                                         ->get(),
                                                                                     entity);
                                    });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    RectI>("clientWindow",
                           [clientWorld]() {
                               return client_world_callbacks::client_window(clientWorld->get());
                           });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks
                    .register_callback("players",
                                       [clientWorld]()
                                           -> std::expected<List<EntityId>, StarException> {
                                           List<EntityId> playerIds;
                                           auto queried = clientWorld->get().for_all_entities(
                                               [&](std::shared_ptr<Entity> const& entity)
                                                   -> std::expected<void, StarException> {
                                                   if (entity->entity_type() == EntityType::Player)
                                                       playerIds.emplace_back(entity->entity_id());
                                                   return {};
                                               });
                                           if (!queried)
                                               return std::unexpected(std::move(queried.error()));
                                           return playerIds;
                                       });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("callScriptContext",
                                            [clientWorld](String const& contextName,
                                                          String const& function,
                                                          LuaVariadic<LuaValue> const& args)
                                                -> std::expected<std::optional<LuaValue>,
                                                                 StarException> {
                                                auto context =
                                                    clientWorld->get().script_context(contextName);
                                                if (!context)
                                                    return std::unexpected(
                                                        StarException::
                                                            format("Context {} does not exist",
                                                                   contextName));
                                                return context->invoke(function, args);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("unload",
                                            [clientWorld]() -> std::expected<void, StarException> {
                                                if (!clientWorld->get().is_headless())
                                                    return std::unexpected(StarException::format(
                                                        "Non-headless worlds cannot be unloaded."));
                                                clientWorld->get().request_destroy();
                                                return {};
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("template",
                                                      [clientWorld]() {
                                                          return clientWorld->get()
                                                              .current_template()
                                                              ->store();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("setTemplate",
                                                      [clientWorld](Json worldTemplate)
                                                          -> std::expected<void, StarException> {
                                                          if (!can_build(clientWorld->get()))
                                                              return {};
                                                          clientWorld->get().set_template(
                                                              std::move(worldTemplate));
                                                          return {};
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("wire",
                                            [clientWorld](Vec2I outputPosition,
                                                          std::size_t outputIndex,
                                                          Vec2I inputPosition,
                                                          std::size_t inputIndex)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(clientWorld->get()))
                                                    return {};
                                                clientWorld->get().wire(outputPosition, outputIndex,
                                                                        inputPosition, inputIndex);
                                                return {};
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
    }

    if (auto serverWorld = as_ref<WorldServer>(world)) {
        if (auto result = callbacks.register_callback("isClient", []() { return false; }); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("isServer", []() { return true; }); !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks.register_callback("permissionConnection",
                                            [&world]() {
                                                return world.operation_origin().connection();
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks
                    .register_callback("connectionHasPermission",
                                       [&server =
                                            serverWorld->get()](LuaValue const& connection,
                                                                std::optional<String> const& name)
                                           -> std::expected<bool, StarException> {
                                           auto id = permission_connection(connection);
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           auto type = world_permission(name);
                                           if (!type)
                                               return std::unexpected(std::move(type.error()));
                                           return server.connection_has_permission(*id, *type);
                                       });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks
                    .register_callback("setConnectionHasPermission",
                                       [&server = serverWorld->get()](LuaValue const& connection,
                                                                      String name,
                                                                      LuaValue const& allowed)
                                           -> std::expected<void, StarException> {
                                           auto id = permission_connection(connection);
                                           if (!id)
                                               return std::unexpected(std::move(id.error()));
                                           auto type = world_permission(std::move(name));
                                           if (!type)
                                               return std::unexpected(std::move(type.error()));
                                           if (!std::holds_alternative<LuaBoolean>(allowed))
                                               return std::unexpected(StarException(
                                                   "Expected a boolean permission value"));
                                           server
                                               .set_connection_has_permission(*id, *type,
                                                                              std::get<LuaBoolean>(
                                                                                  allowed));
                                           return {};
                                       });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks
                    .register_callback_with_signature<String>("id",
                                                              [serverWorld]() {
                                                                  return server_world_callbacks::id(
                                                                      serverWorld->get());
                                                              });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          bool, EntityId,
                          bool>("breakObject",
                                [serverWorld](EntityId entity, bool smash) {
                                    return server_world_callbacks::break_object(serverWorld->get(),
                                                                                entity, smash);
                                });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          bool, RectF>("isVisibleToPlayer",
                                       [serverWorld](RectF const& region) {
                                           return server_world_callbacks::
                                               is_visible_to_player(serverWorld->get(), region);
                                       });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    LuaTable, LuaEngine&,
                    List<RectF>>("visibleToPlayers",
                                 [serverWorld](LuaEngine& engine, List<RectF> const& regions)
                                     -> std::expected<LuaTable, StarException> {
                                     if (regions.size() > std::numeric_limits<int>::max())
                                         return std::unexpected(
                                             LuaException("Too many visibility regions"));
                                     auto flags = serverWorld->get().visible_to_players(
                                         std::span<RectF const>(regions.data(), regions.size()));
                                     if (!flags)
                                         return std::unexpected(std::move(flags.error()));
                                     auto table =
                                         engine.create_table(static_cast<int>(flags->size()), 0);
                                     if (!table)
                                         return std::unexpected(std::move(table.error()));
                                     for (std::size_t i = 0; i < flags->size(); ++i)
                                         if (auto set = table->set(static_cast<int>(i + 1),
                                                                   (*flags)[i] != 0);
                                             !set)
                                             return std::unexpected(std::move(set.error()));
                                     return table;
                                 });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    bool, RectF>("loadRegion",
                                 [serverWorld](RectF const& region) {
                                     return server_world_callbacks::load_region(serverWorld->get(),
                                                                                region);
                                 });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          bool, RectF>("regionActive",
                                       [serverWorld](RectF const& region) {
                                           return server_world_callbacks::region_active(serverWorld
                                                                                            ->get(),
                                                                                        region);
                                       });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    void, DungeonId,
                    bool>("setTileProtection",
                          [serverWorld](DungeonId dungeon, bool protect) {
                              return server_world_callbacks::set_tile_protection(serverWorld->get(),
                                                                                 dungeon, protect);
                          });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    bool, RectI>("isPlayerModified",
                                 [serverWorld](RectI const& region) {
                                     return server_world_callbacks::is_player_modified(serverWorld
                                                                                           ->get(),
                                                                                       region);
                                 });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    std::optional<LiquidLevel>,
                    Vec2F>("forceDestroyLiquid",
                           [serverWorld](Vec2F const& position) {
                               return server_world_callbacks::force_destroy_liquid(serverWorld
                                                                                       ->get(),
                                                                                   position);
                           });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          EntityId,
                          String>("loadUniqueEntity",
                                  [serverWorld](String const& uniqueId) {
                                      return server_world_callbacks::load_unique_entity(serverWorld
                                                                                            ->get(),
                                                                                        uniqueId);
                                  });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    void, EntityId,
                    String>("setUniqueId",
                            [serverWorld](EntityId entity, String&& uniqueId) {
                                return server_world_callbacks::set_unique_id(serverWorld->get(),
                                                                             entity,
                                                                             std::move(uniqueId));
                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    Json, EntityId,
                    std::optional<EntityId>>("takeItemDrop",
                                             [&world](EntityId entity,
                                                      std::optional<EntityId> const& takenBy) {
                                                 return server_world_callbacks::
                                                     take_item_drop(world, entity, takenBy);
                                             });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    void, Vec2F, std::optional<bool>>("setPlayerStart",
                                                      [serverWorld](Vec2F const& position,
                                                                    std::optional<bool> respawn) {
                                                          return server_world_callbacks::
                                                              set_player_start(serverWorld->get(),
                                                                               position, respawn);
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    std::optional<Json>, EntityId>("playerSyncSize",
                                                   [serverWorld](EntityId id) {
                                                       return serverWorld->get().player_sync_size(
                                                           id);
                                                   });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    List<EntityId>>("players",
                                    [serverWorld]() {
                                        return server_world_callbacks::players(serverWorld->get());
                                    });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    LuaString, LuaEngine&>("fidelity",
                                           [serverWorld](LuaEngine& engine) {
                                               return server_world_callbacks::fidelity(serverWorld
                                                                                           ->get(),
                                                                                       engine);
                                           });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          std::optional<LuaValue>, String, String,
                          LuaVariadic<LuaValue>>("callScriptContext",
                                                 [serverWorld](String const& context,
                                                               String const& function,
                                                               LuaVariadic<LuaValue> const& args) {
                                                     return server_world_callbacks::
                                                         call_script_context(serverWorld->get(),
                                                                             context, function,
                                                                             args);
                                                 });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback_with_signature<
                    bool, ConnectionId, String,
                    Json>("sendPacket",
                          [serverWorld](ConnectionId client, String const& type, Json const& data) {
                              return server_world_callbacks::send_packet(serverWorld->get(), client,
                                                                         type, data);
                          });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result = callbacks.register_callback_with_signature<double>("skyTime",
                                                                             [serverWorld]() {
                                                                                 return serverWorld
                                                                                     ->get()
                                                                                     .sky()
                                                                                     ->epoch_time();
                                                                             });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback_with_signature<
                          void, double>("setSkyTime",
                                        [serverWorld](double skyTime) {
                                            if (can_build(serverWorld->get()))
                                                serverWorld->get().sky()->set_epoch_time(skyTime);
                                        });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result = callbacks.register_callback("expiryTime",
                                                      [serverWorld]() -> float {
                                                          return serverWorld->get().expiry_time();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setExpiryTime",
                                            [serverWorld](float expiryTime) {
                                                if (can_build(serverWorld->get()))
                                                    serverWorld->get().set_expiry_time(expiryTime);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks.register_callback("wire",
                                            [serverWorld](Vec2I outputPosition,
                                                          std::size_t outputIndex,
                                                          Vec2I inputPosition,
                                                          std::size_t inputIndex)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(serverWorld->get()))
                                                    return {};
                                                return serverWorld->get().wire(outputPosition,
                                                                               outputIndex,
                                                                               inputPosition,
                                                                               inputIndex);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks.register_callback("flyingType",
                                            [serverWorld]()
                                                -> std::expected<String, StarException> {
                                                auto name = enum_name<FLYING_TYPE_NAMES>(
                                                    serverWorld->get().sky()->flying_type());
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                return String(*name);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("warpPhase",
                                            [serverWorld]()
                                                -> std::expected<String, StarException> {
                                                auto name = enum_name<WARP_PHASE_NAMES>(
                                                    serverWorld->get().sky()->warp_phase());
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                return String(*name);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setUniverseFlag",
                                            [&server = serverWorld->get()](String const& flagName)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.universe_settings()->set_flag(
                                                    flagName);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("universeFlags",
                                                      [serverWorld]() {
                                                          return serverWorld->get()
                                                              .universe_settings()
                                                              ->flags();
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = callbacks.register_callback("universeFlagSet",
                                                      [serverWorld](String const& flagName) {
                                                          return serverWorld->get()
                                                              .universe_settings()
                                                              ->has_flag(flagName);
                                                      });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("placeDungeon",
                                            [serverWorld](String dungeonName, Vec2I position,
                                                          std::optional<DungeonId> dungeonId)
                                                -> std::expected<bool, StarException> {
                                                if (!can_build(serverWorld->get()))
                                                    return false;
                                                return serverWorld->get().place_dungeon(dungeonName,
                                                                                        position,
                                                                                        dungeonId);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("tryPlaceDungeon",
                                            [serverWorld](String dungeonName, Vec2I position,
                                                          std::optional<DungeonId> dungeonId)
                                                -> std::expected<bool, StarException> {
                                                if (!can_build(serverWorld->get()))
                                                    return false;
                                                return serverWorld->get().place_dungeon(dungeonName,
                                                                                        position,
                                                                                        dungeonId,
                                                                                        false);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks.register_callback("addBiomeRegion",
                                            [&server = serverWorld->get()](Vec2I position,
                                                                           String const& biome,
                                                                           String const& selector,
                                                                           int width)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.add_biome_region(position, biome,
                                                                               selector, width);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("expandBiomeRegion",
                                            [&server = serverWorld->get()](Vec2I position,
                                                                           int width)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.expand_biome_region(position, width);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("pregenerateAddBiome",
                                            [&server = serverWorld->get()](Vec2I position,
                                                                           int width)
                                                -> std::expected<bool, StarException> {
                                                if (!can_build(server))
                                                    return false;
                                                return server.pregenerate_add_biome(position,
                                                                                    width);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("pregenerateExpandBiome",
                                            [&server = serverWorld->get()](Vec2I position,
                                                                           int width)
                                                -> std::expected<bool, StarException> {
                                                if (!can_build(server))
                                                    return false;
                                                return server.pregenerate_expand_biome(position,
                                                                                       width);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setLayerEnvironmentBiome",
                                            [&server = serverWorld->get()](Vec2I position)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.set_layer_environment_biome(position);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setPlanetType",
                                            [&server = serverWorld->get()](String const& type,
                                                                           String const& biome)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.set_planet_type(type, biome);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setDungeonGravity",
                                            [&server =
                                                 serverWorld->get()](DungeonId dungeonId,
                                                                     std::optional<float> gravity)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.set_dungeon_gravity(dungeonId,
                                                                                  gravity);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setDungeonBreathable",
                                            [&server =
                                                 serverWorld->get()](DungeonId dungeonId,
                                                                     std::optional<bool> breathable)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.set_dungeon_breathable(dungeonId,
                                                                                     breathable);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setDungeonId",
                                            [&server = serverWorld->get()](RectI tileRegion,
                                                                           DungeonId dungeonId)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(server))
                                                    return {};
                                                return server.set_dungeon_id(tileRegion, dungeonId);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));

        if (auto result =
                callbacks.register_callback("enqueuePlacement",
                                            [serverWorld = serverWorld](List<Json> const& configs,
                                                                        std::optional<DungeonId> id)
                                                -> std::expected<RpcPromise<Vec2I>, StarException> {
                                                auto& server = serverWorld->get();
                                                if (!can_build(server))
                                                    return RpcPromise<Vec2I>::make_failed(
                                                        "Build permission denied");
                                                List<BiomeItemDistribution> distributions;
                                                distributions.reserve(configs.size());
                                                for (auto const& config : configs) {
                                                    auto distribution = BiomeItemDistribution::
                                                        create(server.root(), config,
                                                               server.services().random.next_u64());
                                                    if (!distribution)
                                                        return std::unexpected(
                                                            std::move(distribution.error()));
                                                    distributions.push_back(
                                                        std::move(*distribution));
                                                }
                                                return serverWorld->get()
                                                    .enqueue_placement(std::move(distributions),
                                                                       id);
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("template",
                                            [serverWorld]() {
                                                return serverWorld->get().world_template()->store();
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                callbacks.register_callback("setTemplate",
                                            [serverWorld](Json worldTemplate)
                                                -> std::expected<void, StarException> {
                                                if (!can_build(serverWorld->get()))
                                                    return {};
                                                auto newTemplateResult =
                                                    WorldTemplate::create(serverWorld->get().root(),
                                                                          worldTemplate);
                                                if (!newTemplateResult)
                                                    return std::unexpected(
                                                        std::move(newTemplateResult.error()));
                                                auto newTemplate = std::move(*newTemplateResult);
                                                return serverWorld->get().set_template(
                                                    std::move(newTemplate));
                                            });
            !result)
            return std::unexpected(std::move(result.error()));
    }

    return callbacks;
}

[[nodiscard]] std::expected<LuaCallbacks, StarException> make_world_callbacks(SpatialLogger& debug,
                                                                              World& world) {
    auto baseCallbacks = make_world_thread_callbacks(debug, world);
    if (!baseCallbacks)
        return std::unexpected(std::move(baseCallbacks.error()));
    return make_world_callbacks(world, std::move(*baseCallbacks), std::nullopt);
}

std::expected<void, StarException> add_world_debug_callbacks(SpatialLogger& debug,
                                                             LuaCallbacks& callbacks) {
    if (auto result = callbacks.register_callback_with_signature<
                      void, Vec2F, Color>("debugPoint",
                                          [&debug](Vec2F const& position, Color const& color) {
                                              return world_debug_callbacks::debug_point(debug,
                                                                                        position,
                                                                                        color);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, Vec2F, Vec2F, Color>("debugLine",
                                           [&debug](Vec2F const& start, Vec2F const& end,
                                                    Color const& color) {
                                               return world_debug_callbacks::debug_line(debug,
                                                                                        start, end,
                                                                                        color);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, PolyF, Color>("debugPoly",
                                          [&debug](PolyF const& poly, Color const& color) {
                                              return world_debug_callbacks::debug_poly(debug, poly,
                                                                                       color);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      void, LuaEngine&,
                      LuaVariadic<LuaValue>>("debugText",
                                             [&debug](LuaEngine& engine,
                                                      LuaVariadic<LuaValue> const& args) {
                                                 return world_debug_callbacks::debug_text(debug,
                                                                                          engine,
                                                                                          args);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> add_world_entity_callbacks(LuaCallbacks& callbacks,
                                                              World& world) {
    // Compact, unsorted domain views. Selection, ordering, timers and bar
    // interpolation belong to the caller, not to the world service.
    auto damageBarView = [](DamageBarEntity const& entity,
                            bool details) -> std::expected<Json, StarException> {
        auto type = enum_name<DAMAGE_BAR_TYPE_NAMES>(entity.damage_bar());
        if (!type)
            return std::unexpected(std::move(type.error()));
        JsonObject view;
        view.reserve(details ? 7 : 4);
        view.set("id", entity.entity_id());
        view.set("type", *type);
        view.set("position", json_from_vec2f(entity.position()));
        auto team = entity.get_team().to_json();
        if (!team)
            return std::unexpected(std::move(team.error()));
        view.set("team", std::move(*team));
        if (details) {
            auto maximum = entity.max_health();
            if (!maximum)
                return std::unexpected(std::move(maximum.error()));
            auto name = entity.name();
            if (!name)
                return std::unexpected(std::move(name.error()));
            view.set("health", entity.health());
            view.set("maxHealth", *maximum);
            view.set("name", std::move(*name));
        }
        return view;
    };
    if (auto result =
            callbacks.register_callback("entityDamageBar",
                                        [&world, damageBarView](
                                            EntityId id) -> std::expected<Json, StarException> {
                                            if (auto entity = world.get<DamageBarEntity>(id))
                                                return damageBarView(*entity, true);
                                            return Json();
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("damageBarEntities",
                                   [&world, damageBarView](std::optional<RectF> region,
                                                           std::optional<String> typeName)
                                       -> std::expected<Json, StarException> {
                                       std::optional<DamageBarType> type;
                                       if (typeName) {
                                           auto parsed =
                                               enum_value<DAMAGE_BAR_TYPE_NAMES>(*typeName);
                                           if (!parsed)
                                               return std::unexpected(std::move(parsed.error()));
                                           type = *parsed;
                                       }
                                       JsonArray views;
                                       auto append = [&](std::shared_ptr<Entity> const& value)
                                           -> std::expected<void, StarException> {
                                           if (auto entity = as<DamageBarEntity>(value);
                                               entity && (!type || entity->damage_bar() == *type)) {
                                               auto view = damageBarView(*entity, false);
                                               if (!view)
                                                   return std::unexpected(std::move(view.error()));
                                               views.emplace_back(std::move(*view));
                                           }
                                           return {};
                                       };
                                       if (region) {
                                           auto entities = world.query<DamageBarEntity>(*region);
                                           if (!entities)
                                               return std::unexpected(std::move(entities.error()));
                                           views.reserve(entities->size());
                                           for (auto const& entity : *entities)
                                               if (auto added = append(entity); !added)
                                                   return std::unexpected(std::move(added.error()));
                                       } else {
                                           auto collected = world.for_all_entities(append);
                                           if (!collected)
                                               return std::unexpected(std::move(collected.error()));
                                       }
                                       return views;
                                   });
        !result)
        return std::unexpected(std::move(result.error()));

    // A one-entry cache bounds memory independently of the number of queried
    // entities. Animation still comes from the real portrait provider each
    // call; unchanged drawables do not cross Lua or repeat cropped-bound work.
    struct PortraitViewCache {
        std::weak_ptr<PortraitEntity> entity;
        String mode;
        List<Drawable> drawables;
        RectF bounds;
        std::uint64_t revision{};
    };
    auto portraitCache = std::make_shared<PortraitViewCache>();
    if (auto result =
            callbacks
                .register_callback("entityPortraitView",
                                   [&world,
                                    portraitCache](LuaEngine& engine, EntityId id,
                                                   String const& modeName,
                                                   std::optional<std::uint64_t> knownRevision)
                                       -> std::expected<std::optional<LuaTable>, StarException> {
                                       auto entity = world.get<PortraitEntity>(id);
                                       if (!entity)
                                           return {};
                                       auto mode = enum_value<PORTRAIT_MODE_NAMES>(modeName);
                                       if (!mode)
                                           return std::unexpected(std::move(mode.error()));
                                       auto portrait = entity->portrait(*mode);
                                       if (!portrait)
                                           return std::unexpected(std::move(portrait.error()));
                                       auto& cache = *portraitCache;
                                       if (cache.entity.lock() != entity ||
                                           cache.mode != modeName || cache.drawables != *portrait) {
                                           auto metadata =
                                               world.services()
                                                   .content.get<ImageMetadataDatabase>();
                                           if (!metadata)
                                               return std::unexpected(std::move(metadata.error()));
                                           auto bounds =
                                               Drawable::bound_box_all(**metadata, *portrait, true);
                                           if (!bounds)
                                               return std::unexpected(std::move(bounds.error()));
                                           cache.entity = entity;
                                           cache.mode = modeName;
                                           cache.drawables = std::move(*portrait);
                                           cache.bounds = *bounds;
                                           ++cache.revision;
                                       }
                                       auto view = engine.create_table(0, 3);
                                       if (!view)
                                           return std::unexpected(std::move(view.error()));
                                       if (auto set = view->set("revision", cache.revision); !set)
                                           return std::unexpected(std::move(set.error()));
                                       if (!knownRevision || *knownRevision != cache.revision) {
                                           if (auto set = view->set("drawables", cache.drawables);
                                               !set)
                                               return std::unexpected(std::move(set.error()));
                                           if (auto set = view->set("bounds", cache.bounds); !set)
                                               return std::unexpected(std::move(set.error()));
                                       }
                                       return std::move(*view);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("entityQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       entity_query(world, engine, position, bound,
                                                                    std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::size_t, LuaEngine&, Vec2F, LuaValue,
                std::optional<LuaTable>>("entityQueryCount",
                                         [&world](LuaEngine& engine, Vec2F const& position,
                                                  LuaValue const& bound,
                                                  std::optional<LuaTable>&& options) {
                                             return entity_query<Entity, std::size_t>(world, engine,
                                                                                      position,
                                                                                      bound,
                                                                                      std::move(
                                                                                          options));
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    // Bypass the temporary options and arguments tables, not the selector:
    // notify may mutate this very table, re-enter the query or move a later hit.
    if (auto result =
            callbacks.register_callback_with_signature<
                std::size_t, LuaEngine&, Vec2F, float, std::optional<LuaTable>,
                LuaTable>("notifyEntities",
                          [&world](LuaEngine& engine, Vec2F position, float radius,
                                   std::optional<LuaTable> const& types, LuaTable&& notification)
                              -> std::expected<std::size_t, StarException> {
                              EntityQuery query;
                              if (auto parsed = query.read_types(types); !parsed)
                                  return std::unexpected(std::move(parsed.error()));
                              query.radiusQuery.emplace(position, radius);
                              query.callScript.emplace("notify");
                              query.callScriptArgs.emplace_back(std::move(notification));
                              return query.run<Entity, std::size_t>(world, engine, {}, {});
                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("monsterQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       monster_query(world, engine, position, bound,
                                                                     std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTable, LuaEngine&, Vec2F, LuaValue,
                std::optional<LuaTable>>("npcQuery",
                                         [&world](LuaEngine& engine, Vec2F const& position,
                                                  LuaValue const& bound,
                                                  std::optional<LuaTable>&& options) {
                                             return world_entity_callbacks::npc_query(world, engine,
                                                                                      position,
                                                                                      bound,
                                                                                      std::move(
                                                                                          options));
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("objectQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       object_query(world, engine, position, bound,
                                                                    std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("itemDropQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       item_drop_query(world, engine, position,
                                                                       bound, std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("playerQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       player_query(world, engine, position, bound,
                                                                    std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, LuaValue,
                      std::optional<LuaTable>>("loungeableQuery",
                                               [&world](LuaEngine& engine, Vec2F const& position,
                                                        LuaValue const& bound,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       loungeable_query(world, engine, position,
                                                                        bound, std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, Vec2F,
                      std::optional<LuaTable>>("entityLineQuery",
                                               [&world](LuaEngine& engine, Vec2F const& start,
                                                        Vec2F const& end,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       entity_line_query(world, engine, start, end,
                                                                         std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, Vec2F,
                      std::optional<LuaTable>>("objectLineQuery",
                                               [&world](LuaEngine& engine, Vec2F const& start,
                                                        Vec2F const& end,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       object_line_query(world, engine, start, end,
                                                                         std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaTable, LuaEngine&, Vec2F, Vec2F,
                      std::optional<LuaTable>>("npcLineQuery",
                                               [&world](LuaEngine& engine, Vec2F const& start,
                                                        Vec2F const& end,
                                                        std::optional<LuaTable>&& options) {
                                                   return world_entity_callbacks::
                                                       npc_line_query(world, engine, start, end,
                                                                      std::move(options));
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("objectAt",
                                   [&world](Vec2I const& tilePosition)
                                       -> std::expected<std::optional<int>, StarException> {
                                       auto objectResult =
                                           world.find_entity_at_tile(tilePosition,
                                                                     [](std::shared_ptr<
                                                                         TileEntity> const& entity)
                                                                         -> std::expected<
                                                                             bool, StarException> {
                                                                         return is<Object>(entity);
                                                                     });
                                       if (!objectResult)
                                           return std::unexpected(std::move(objectResult.error()));
                                       auto object = std::move(*objectResult);
                                       if (object)
                                           return object->entity_id();
                                       return {};
                                   });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<std::shared_ptr<Entity>>,
                EntityId>("entity",
                          [&world](EntityId entityId) -> std::optional<std::shared_ptr<Entity>> {
                              if (auto entity = world.entity(entityId)) {
                                  return entity;
                              } else {
                                  return {};
                              }
                          });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("entities",
                                        [&world](LuaEngine& engine, std::optional<LuaTable> options)
                                            -> std::expected<LuaTable, StarException> {
                                            return EntityQuery{}.run<Entity>(world, engine, options,
                                                                             {});
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      bool, int>("entityExists",
                                 [&world](int entity) {
                                     return world_entity_callbacks::entity_exists(world, entity);
                                 });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Json>,
                      EntityId>("entitySnapshot",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_snapshot(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, int, int>("entityCanDamage",
                                      [&world](int source, int target) {
                                          return world_entity_callbacks::entity_can_damage(world,
                                                                                           source,
                                                                                           target);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId>("entityDamageTeam",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::entity_damage_team(world,
                                                                                            entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, EntityId>("entityAggressive",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::entity_aggressive(world,
                                                                                           entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<LuaString>, LuaEngine&,
                      int>("entityType",
                           [&world](LuaEngine& engine, int entity) {
                               return world_entity_callbacks::entity_type(world, engine, entity);
                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("entityPositions",
                                   [&world](LuaTable const& ids) {
                                       return ids.map_array<
                                           EntityId>(4096,
                                                     [&world](EntityId id)
                                                         -> std::expected<std::variant<Vec2F, bool>,
                                                                          StarException> {
                                                         if (auto entity = world.entity(id))
                                                             return entity->position();
                                                         return false;
                                                     });
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Vec2F>,
                      int>("entityPosition",
                           [&world](int entity) {
                               return world_entity_callbacks::entity_position(world, entity);
                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Vec2F>,
                      int>("entityVelocity",
                           [&world](int entity) {
                               return world_entity_callbacks::entity_velocity(world, entity);
                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<RectF>,
                      int>("entityMetaBoundBox",
                           [&world](int entity) {
                               return world_entity_callbacks::entity_meta_bound_box(world, entity);
                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<std::uint64_t>, EntityId,
                      String>("entityCurrency",
                              [&world](EntityId entity, String const& currency) {
                                  return world_entity_callbacks::entity_currency(world, entity,
                                                                                 currency);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<std::uint64_t>, EntityId, Json,
                      std::optional<bool>>("entityHasCountOfItem",
                                           [&world](EntityId entity, Json&& descriptor,
                                                    std::optional<bool> exactMatch) {
                                               return world_entity_callbacks::
                                                   entity_has_count_of_item(world, entity,
                                                                            std::move(descriptor),
                                                                            exactMatch);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Vec2F>,
                      EntityId>("entityHealth",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_health(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("entitySpecies",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_species(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("entityGender",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_gender(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("entityName",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_name(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<Json>,
                      EntityId>("entityNametag",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_nametag(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>, EntityId,
                      std::optional<String>>("entityDescription",
                                             [&world](EntityId entity,
                                                      std::optional<String> const& species) {
                                                 return world_entity_callbacks::
                                                     entity_description(world, entity, species);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<List<Drawable>>, EntityId,
                      String>("entityPortrait",
                              [&world](EntityId entity, String const& mode) {
                                  return world_entity_callbacks::entity_portrait(world, entity,
                                                                                 mode);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>, EntityId,
                      String>("entityHandItem",
                              [&world](EntityId entity, String const& hand) {
                                  return world_entity_callbacks::entity_hand_item(world, entity,
                                                                                  hand);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId,
                      String>("entityHandItemDescriptor",
                              [&world](EntityId entity, String const& hand) {
                                  return world_entity_callbacks::entity_hand_item_descriptor(world,
                                                                                             entity,
                                                                                             hand);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("entityUniqueId",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::entity_unique_id(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, String,
                std::optional<Json>>("getObjectParameter",
                                     [&world](EntityId entity, String const& name,
                                              std::optional<Json> const& def) {
                                         return world_entity_callbacks::get_object_parameter(world,
                                                                                             entity,
                                                                                             name,
                                                                                             def);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId, String,
                      std::optional<Json>>("getNpcScriptParameter",
                                           [&world](EntityId entity, String const& name,
                                                    std::optional<Json> const& def) {
                                               return world_entity_callbacks::
                                                   get_npc_script_parameter(world, entity, name,
                                                                            def);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                List<Vec2I>, EntityId>("objectSpaces",
                                       [&world](EntityId entity) {
                                           return world_entity_callbacks::object_spaces(world,
                                                                                        entity);
                                       });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<int>,
                      EntityId>("farmableStage",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::farmable_stage(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<int>,
                      EntityId>("containerSize",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::container_size(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, EntityId>("containerClose",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::container_close(world,
                                                                                         entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, EntityId>("containerOpen",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::container_open(world,
                                                                                        entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId>("containerItems",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::container_items(world,
                                                                                         entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId,
                      std::size_t>("containerItemAt",
                                   [&world](EntityId entity, std::size_t offset) {
                                       return world_entity_callbacks::container_item_at(world,
                                                                                        entity,
                                                                                        offset);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<bool>, EntityId,
                      Json>("containerConsume",
                            [&world](EntityId entity, Json const& items) {
                                return world_entity_callbacks::container_consume(world, entity,
                                                                                 items);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<bool>, EntityId, std::size_t,
                      int>("containerConsumeAt",
                           [&world](EntityId entity, std::size_t offset, int count) {
                               return world_entity_callbacks::container_consume_at(world, entity,
                                                                                   offset, count);
                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<std::size_t>, EntityId,
                      Json>("containerAvailable",
                            [&world](EntityId entity, Json const& items) {
                                return world_entity_callbacks::container_available(world, entity,
                                                                                   items);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId>("containerTakeAll",
                                      [&world](EntityId entity) {
                                          return world_entity_callbacks::container_take_all(world,
                                                                                            entity);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId,
                      std::size_t>("containerTakeAt",
                                   [&world](EntityId entity, std::size_t offset) {
                                       return world_entity_callbacks::container_take_at(world,
                                                                                        entity,
                                                                                        offset);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, std::size_t,
                int>("containerTakeNumItemsAt",
                     [&world](EntityId entity, std::size_t offset, int count) {
                         return world_entity_callbacks::container_take_num_items_at(world, entity,
                                                                                    offset, count);
                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<std::size_t>, EntityId,
                      Json>("containerItemsCanFit",
                            [&world](EntityId entity, Json const& items) {
                                return world_entity_callbacks::container_items_can_fit(world,
                                                                                       entity,
                                                                                       items);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId,
                      Json>("containerItemsFitWhere",
                            [&world](EntityId entity, Json const& items) {
                                return world_entity_callbacks::container_items_fit_where(world,
                                                                                         entity,
                                                                                         items);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, Json>("containerAddItems",
                                      [&world](EntityId entity, Json const& items) {
                                          return world_entity_callbacks::container_add_items(world,
                                                                                             entity,
                                                                                             items);
                                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Json, EntityId,
                      Json>("containerStackItems",
                            [&world](EntityId entity, Json const& items) {
                                return world_entity_callbacks::container_stack_items(world, entity,
                                                                                     items);
                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, Json,
                std::size_t>("containerPutItemsAt",
                             [&world](EntityId entity, Json const& items, std::size_t offset) {
                                 return world_entity_callbacks::container_put_items_at(world,
                                                                                       entity,
                                                                                       items,
                                                                                       offset);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, Json,
                std::size_t>("containerSwapItems",
                             [&world](EntityId entity, Json const& items, std::size_t offset) {
                                 return world_entity_callbacks::container_swap_items(world, entity,
                                                                                     items, offset);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, Json, std::size_t>("containerSwapItemsNoCombine",
                                                   [&world](EntityId entity, Json const& items,
                                                            std::size_t offset) {
                                                       return world_entity_callbacks::
                                                           container_swap_items_no_combine(world,
                                                                                           entity,
                                                                                           items,
                                                                                           offset);
                                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                Json, EntityId, Json,
                std::size_t>("containerItemApply",
                             [&world](EntityId entity, Json const& items, std::size_t offset) {
                                 return world_entity_callbacks::container_item_apply(world, entity,
                                                                                     items, offset);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<LuaValue>, EntityId, String,
                      LuaVariadic<LuaValue>>("callScriptedEntity",
                                             [&world](EntityId entity, String const& function,
                                                      LuaVariadic<LuaValue> const& args) {
                                                 return world_entity_callbacks::
                                                     call_scripted_entity(world, entity, function,
                                                                          args);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      RpcPromise<Vec2F>,
                      String>("findUniqueEntity",
                              [&world](String const& uniqueId) {
                                  return world_entity_callbacks::find_unique_entity(world,
                                                                                    uniqueId);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      RpcPromise<Json>, LuaEngine&, LuaValue, String,
                      LuaVariadic<Json>>("sendEntityMessage",
                                         [&world](LuaEngine& engine, LuaValue&& entity,
                                                  String const& message, LuaVariadic<Json>&& args) {
                                             return world_entity_callbacks::
                                                 send_entity_message(world, engine,
                                                                     std::move(entity), message,
                                                                     std::move(args));
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<List<EntityId>>, EntityId,
                      std::optional<std::size_t>>("loungingEntities",
                                                  [&world](EntityId entity,
                                                           std::optional<std::size_t> anchor) {
                                                      return world_entity_callbacks::
                                                          lounging_entities(world, entity, anchor);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<bool>, EntityId,
                      std::optional<std::size_t>>("loungeableOccupied",
                                                  [&world](EntityId entity,
                                                           std::optional<std::size_t> anchor) {
                                                      return world_entity_callbacks::
                                                          loungeable_occupied(world, entity,
                                                                              anchor);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<std::size_t>,
                      EntityId>("loungeableAnchorCount",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::loungeable_anchor_count(world,
                                                                                           entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, EntityId,
                std::optional<bool>>("isMonster",
                                     [&world](EntityId entity,
                                              std::optional<bool> const& aggressive) {
                                         return world_entity_callbacks::is_monster(world, entity,
                                                                                   aggressive);
                                     });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("monsterType",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::monster_type(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("npcType",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::npc_type(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<String>,
                      EntityId>("stagehandType",
                                [&world](EntityId entity) {
                                    return world_entity_callbacks::stagehand_type(world, entity);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, EntityId,
                std::optional<int>>("isNpc",
                                    [&world](EntityId entity, std::optional<int> const& team) {
                                        return world_entity_callbacks::is_npc(world, entity, team);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("isEntityInteractive",
                                        [&world](EntityId entityId) -> std::optional<bool> {
                                            if (auto entity =
                                                    world.get<InteractiveEntity>(entityId))
                                                return entity->is_interactive();
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("entityAimPosition",
                                        [&world](EntityId entityId)
                                            -> std::expected<std::optional<Vec2F>, StarException> {
                                            if (auto entity = world.get<ToolUserEntity>(entityId)) {
                                                auto position = entity->aim_position();
                                                if (!position)
                                                    return std::unexpected(
                                                        std::move(position.error()));
                                                return *position;
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("entityMouthPosition",
                                        [&world](EntityId entityId)
                                            -> std::expected<std::optional<Vec2F>, StarException> {
                                            if (auto entity = world.get<ChattyEntity>(entityId)) {
                                                auto positionResult = entity->mouth_position();
                                                if (!positionResult)
                                                    return std::unexpected(
                                                        std::move(positionResult.error()));
                                                auto position = std::move(*positionResult);
                                                return position;
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("entityTypeName",
                                        [&world](EntityId entityId)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto entity = world.entity(entityId);
                                            if (auto monster = as<Monster>(entity))
                                                return monster->type_name();
                                            if (auto npc = as<Npc>(entity))
                                                return npc->npc_type();
                                            if (auto vehicle = as<Vehicle>(entity))
                                                return vehicle->name();
                                            if (auto object = as<Object>(entity))
                                                return object->name();
                                            if (auto itemDrop = as<ItemDrop>(entity)) {
                                                if (itemDrop->item())
                                                    return itemDrop->item()->name();
                                            }
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("itemDropItem",
                                        [&world](EntityId const& entityId) -> Json {
                                            if (auto itemDrop = world.get<ItemDrop>(entityId))
                                                return itemDrop->item()->descriptor().to_json();
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> add_world_environment_callbacks(LuaCallbacks& callbacks,
                                                                   World& world) {
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F>("lightLevel",
                                    [&world](Vec2F const& position) {
                                        return world_environment_callbacks::light_level(world,
                                                                                        position);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F>("windLevel",
                                    [&world](Vec2F const& position) {
                                        return world_environment_callbacks::wind_level(world,
                                                                                       position);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2F>("breathable",
                                   [&world](Vec2F const& position) {
                                       return world_environment_callbacks::breathable(world,
                                                                                      position);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2F>("underground",
                                   [&world](Vec2F const& position) {
                                       return world_environment_callbacks::underground(world,
                                                                                       position);
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaValue, LuaEngine&, Vec2F,
                String>("material",
                        [&world](LuaEngine& engine, Vec2F const& position, String const& layer) {
                            return world_environment_callbacks::material(world, engine, position,
                                                                         layer);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaValue, LuaEngine&, Vec2F,
                String>("mod",
                        [&world](LuaEngine& engine, Vec2F const& position, String const& layer) {
                            return world_environment_callbacks::mod(world, engine, position, layer);
                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F,
                      String>("materialHueShift",
                              [&world](Vec2F const& position, String const& layer) {
                                  return world_environment_callbacks::material_hue_shift(world,
                                                                                         position,
                                                                                         layer);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F,
                      String>("modHueShift",
                              [&world](Vec2F const& position, String const& layer) {
                                  return world_environment_callbacks::mod_hue_shift(world, position,
                                                                                    layer);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      MaterialColorVariant, Vec2F,
                      String>("materialColor",
                              [&world](Vec2F const& position, String const& layer) {
                                  return world_environment_callbacks::material_color(world,
                                                                                     position,
                                                                                     layer);
                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                void, Vec2F, String, MaterialColorVariant>("setMaterialColor",
                                                           [&world](Vec2F const& position,
                                                                    String const& layer,
                                                                    MaterialColorVariant color) {
                                                               return world_environment_callbacks::
                                                                   set_material_color(world,
                                                                                      position,
                                                                                      layer, color);
                                                           });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks
                .register_callback("oceanLevel",
                                   [&world](Vec2I position) -> std::expected<int, StarException> {
                                       std::shared_ptr<WorldTemplate const> worldTemplate;
                                       if (auto server = as_ref<WorldServer>(world))
                                           worldTemplate = server->get().world_template();
                                       else {
                                           auto client = convert_ref<WorldClient>(world);
                                           if (!client)
                                               return std::unexpected(std::move(client.error()));
                                           worldTemplate = client->get().current_template();
                                       }
                                       auto blockResult =
                                           worldTemplate->block_info(position[0], position[1]);
                                       if (!blockResult)
                                           return std::unexpected(std::move(blockResult.error()));
                                       auto block = std::move(*blockResult);
                                       return block.oceanLiquidLevel;
                                   });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("environmentStatusEffects",
                                        [&world](Vec2F const& position) {
                                            return world.environment_status_effects(position);
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("weatherStatusEffects",
                                                  [&world](Vec2F const& position) {
                                                      return world.weather_status_effects(position);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("exposedToWeather",
                                                  [&world](Vec2F const& position) {
                                                      return world.exposed_to_weather(position);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("activeWeather",
                                                  [&world](Vec2F const& position) {
                                                      return world.active_weather(position);
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback_with_signature<
                bool, List<Vec2I>, String, Vec2F, String, float, std::optional<unsigned>,
                std::optional<EntityId>>("damageTiles",
                                         [&world](List<Vec2I> const& positions, String const& layer,
                                                  Vec2F const& source, String const& type,
                                                  float damage,
                                                  std::optional<unsigned> const& harvestLevel,
                                                  std::optional<EntityId> sourceEntity) {
                                             if (!can_build(world))
                                                 return std::expected<bool, StarException>(false);
                                             return world_environment_callbacks::
                                                 damage_tiles(world, positions, layer, source, type,
                                                              damage, harvestLevel, sourceEntity);
                                         });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2F, float, String, Vec2F, String, float, std::optional<unsigned>,
                      std::optional<EntityId>>("damageTileArea",
                                               [&world](Vec2F center, float radius, String&& layer,
                                                        Vec2F source, String&& type, float damage,
                                                        std::optional<unsigned> const& harvestLevel,
                                                        std::optional<EntityId> sourceEntity) {
                                                   return world_environment_callbacks::
                                                       damage_tile_area(world, center, radius,
                                                                        std::move(layer), source,
                                                                        std::move(type), damage,
                                                                        harvestLevel, sourceEntity);
                                               });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2I, String, String, std::optional<int>,
                bool>("placeMaterial",
                      [&world](Vec2I const& position, String const& layer, String const& material,
                               std::optional<int> const& hue, bool allowOverlap) {
                          return world_environment_callbacks::place_material(world, position, layer,
                                                                             material, hue,
                                                                             allowOverlap);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, List<Vec2I>, String, String, std::optional<int>,
                bool>("replaceMaterials",
                      [&world](List<Vec2I> const& positions, String const& layer,
                               String const& material, std::optional<int> const& hue,
                               bool enableDrops) {
                          if (!can_build(world))
                              return std::expected<bool, StarException>(false);
                          return world_environment_callbacks::replace_materials(world, positions,
                                                                                layer, material,
                                                                                hue, enableDrops);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2F, float, String, String, std::optional<int>,
                bool>("replaceMaterialArea",
                      [&world](Vec2F center, float radius, String const& layer,
                               String const& material, std::optional<int> const& hue,
                               bool enableDrops) {
                          return world_environment_callbacks::replace_material_area(world, center,
                                                                                    radius, layer,
                                                                                    material, hue,
                                                                                    enableDrops);
                      });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2I, String, String, std::optional<int>,
                      bool>("placeMod",
                            [&world](Vec2I const& position, String const& layer, String const& mod,
                                     std::optional<int> const& hue, bool allowOverlap) {
                                return world_environment_callbacks::place_mod(world, position,
                                                                              layer, mod, hue,
                                                                              allowOverlap);
                            });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result =
            callbacks.register_callback("radialTileQuery",
                                        [&world](Vec2F center, float radius, String layerName)
                                            -> std::expected<List<Vec2I>, StarException> {
                                            auto layerPointerResult =
                                                enum_value<TILE_LAYER_NAMES>(layerName);
                                            if (!layerPointerResult)
                                                return std::unexpected(
                                                    std::move(layerPointerResult.error()));
                                            auto layerPointer = std::move(*layerPointerResult);
                                            auto layer = layerPointer;
                                            List<Vec2I> tiles;
                                            for (auto const& tile :
                                                 tile_area_brush(radius, center, false)) {
                                                if (world.material(tile, layer) !=
                                                    EMPTY_MATERIAL_ID)
                                                    tiles.push_back(tile);
                                            }
                                            return tiles;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = callbacks.register_callback_with_signature<
                      List<std::pair<Vec2I, LiquidLevel>>, Vec2F,
                      Vec2F>("liquidAlongLine",
                             [&world](Vec2F const& start, Vec2F const& end) {
                                 return world_environment_callbacks::liquid_along_line(world, start,
                                                                                       end);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2I, std::optional<bool>,
                      std::optional<bool>>("tileIsOccupied",
                                           [&world](Vec2I const& position,
                                                    std::optional<bool> const& foreground,
                                                    std::optional<bool> const& background) {
                                               return world_environment_callbacks::
                                                   tile_is_occupied(world, position, foreground,
                                                                    background);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<float>("threatLevel",
                                                              [&world]() -> decltype(auto) {
                                                                  return world.threat_level();
                                                              });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                double>("time", [&world]() { return world_environment_callbacks::time(world); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::uint64_t>("day",
                               [&world]() { return world_environment_callbacks::day(world); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                double>("timeOfDay",
                        [&world]() { return world_environment_callbacks::time_of_day(world); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float>("dayLength",
                             [&world]() { return world_environment_callbacks::day_length(world); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<LiquidLevel>,
                      std::variant<RectF, Vec2I>>("liquidAt",
                                                  [&world](std::variant<RectF, Vec2I>&& bound) {
                                                      return world_environment_callbacks::
                                                          liquid_at(world, std::move(bound));
                                                  });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("gravitySamples",
                                        [&world](LuaTable const& positions) {
                                            return positions
                                                .map_array<Vec2F>(4096, [&world](Vec2F position) {
                                                    return world.gravity(position);
                                                });
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F>("gravity",
                                    [&world](Vec2F const& position) {
                                        return world_environment_callbacks::gravity(world,
                                                                                    position);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, Vec2F, LiquidId,
                      float>("spawnLiquid",
                             [&world](Vec2F const& position, LiquidId liquid, float amount) {
                                 return world_environment_callbacks::spawn_liquid(world, position,
                                                                                  liquid, amount);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      std::optional<LiquidLevel>,
                      Vec2F>("destroyLiquid",
                             [&world](Vec2F const& position) {
                                 return world_environment_callbacks::destroy_liquid(world,
                                                                                    position);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2F>("isTileProtected",
                             [&world](Vec2F const& position) {
                                 return world_environment_callbacks::is_tile_protected(world,
                                                                                       position);
                             });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> add_world_geometry_callbacks(LuaCallbacks& callbacks,
                                                                World& world) {

    if (auto result =
            callbacks.register_callback("size",
                                        [&world]() -> Vec2U { return world.geometry().size(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      float, Vec2F,
                      std::optional<Vec2F>>("magnitude",
                                            [&world](Vec2F position, std::optional<Vec2F> other) {
                                                return world_geometry_callbacks::magnitude(world,
                                                                                           position,
                                                                                           other);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      Vec2F, Vec2F, Vec2F>("distance",
                                           [&world](Vec2F const& start, Vec2F const& end) {
                                               return world_geometry_callbacks::distance(world,
                                                                                         start,
                                                                                         end);
                                           });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, PolyF, Vec2F>("polyContains",
                                    [&world](PolyF const& poly, Vec2F const& position) {
                                        return world_geometry_callbacks::poly_contains(world, poly,
                                                                                       position);
                                    });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      LuaValue, LuaEngine&,
                      LuaValue>("xwrap",
                                [&world](LuaEngine& engine, LuaValue const& position) {
                                    return world_geometry_callbacks::xwrap(world, engine, position);
                                });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaValue, LuaEngine&, std::variant<Vec2F, float>,
                std::variant<Vec2F, float>>("nearestTo",
                                            [&world](LuaEngine& engine,
                                                     std::variant<Vec2F, float> const& source,
                                                     std::variant<Vec2F, float> const& target) {
                                                return world_geometry_callbacks::nearest_to(world,
                                                                                            engine,
                                                                                            source,
                                                                                            target);
                                            });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> add_world_collision_callbacks(LuaCallbacks& callbacks,
                                                                 World& world) {
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, RectF,
                std::optional<CollisionSet>>("rectCollision",
                                             [&world](RectF const& rect,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     rect_collision(world, rect, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2F,
                std::optional<CollisionSet>>("pointTileCollision",
                                             [&world](Vec2F const& point,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     point_tile_collision(world, point, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2F, Vec2F,
                std::optional<CollisionSet>>("lineTileCollision",
                                             [&world](Vec2F const& start, Vec2F const& end,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     line_tile_collision(world, start, end, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<std::pair<Vec2F, Vec2I>>, Vec2F, Vec2F,
                std::optional<CollisionSet>>("lineTileCollisionPoint",
                                             [&world](Vec2F const& start, Vec2F const& end,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     line_tile_collision_point(world, start, end,
                                                                               kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, RectF,
                std::optional<CollisionSet>>("rectTileCollision",
                                             [&world](RectF const& rect,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     rect_tile_collision(world, rect, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      bool, RectD, std::optional<double>>("rectTileSupported",
                                                          [&world](RectD const& bounds,
                                                                   std::optional<double> limit) {
                                                              return world_collision_callbacks::
                                                                  rect_tile_supported(world, bounds,
                                                                                      limit);
                                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    // Keep the tile and liquid reads on the world owner. Translate in Lua's
    // double precision before the separate floor and body projections.
    if (auto result =
            callbacks
                .register_callback("supportedTilePositions",
                                   [&world](RectD const& bounds, LuaTable const& positions,
                                            Vec2F target, std::optional<double> limit) {
                                       return positions.map_array<
                                           Vec2D>(4096,
                                                  [&](Vec2D position)
                                                      -> std::expected<bool, StarException> {
                                                      auto supported = world_collision_callbacks::
                                                          rect_tile_supported(world,
                                                                              bounds.translated(
                                                                                  position),
                                                                              limit);
                                                      if (!supported || !*supported)
                                                          return supported;
                                                      auto blocked = world_collision_callbacks::
                                                          line_tile_collision(world,
                                                                              Vec2F(position),
                                                                              target, {});
                                                      if (!blocked)
                                                          return std::unexpected(
                                                              std::move(blocked.error()));
                                                      return !*blocked;
                                                  });
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, Vec2F,
                std::optional<CollisionSet>>("pointCollision",
                                             [&world](Vec2F const& point,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world
                                                     .point_collision(point,
                                                                      kinds.value_or(
                                                                          DEFAULT_COLLISION_SET));
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                LuaTupleReturn<std::optional<Vec2F>, std::optional<Vec2F>>, Vec2F, Vec2F,
                std::optional<CollisionSet>>("lineCollision",
                                             [&world](Vec2F const& start, Vec2F const& end,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     line_collision(world, start, end, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                bool, PolyF, std::optional<Vec2F>,
                std::optional<CollisionSet>>("polyCollision",
                                             [&world](PolyF const& poly,
                                                      std::optional<Vec2F> const& position,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     poly_collision(world, poly, position, kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback_with_signature<
                      List<Vec2I>, Vec2F, Vec2F, std::optional<CollisionSet>,
                      std::optional<int>>("collisionBlocksAlongLine",
                                          [&world](Vec2F const& start, Vec2F const& end,
                                                   std::optional<CollisionSet> const& kinds,
                                                   std::optional<int> const& limit) {
                                              return world_collision_callbacks::
                                                  collision_blocks_along_line(world, start, end,
                                                                              kinds, limit);
                                          });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback_with_signature<
                std::optional<Vec2F>, PolyF, Vec2F, float,
                std::optional<CollisionSet>>("resolvePolyCollision",
                                             [&world](PolyF&& poly, Vec2F const& position,
                                                      float correction,
                                                      std::optional<CollisionSet> const& kinds) {
                                                 return world_collision_callbacks::
                                                     resolve_poly_collision(world, std::move(poly),
                                                                            position, correction,
                                                                            kinds);
                                             });
        !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<float, StarException> world_geometry_callbacks::magnitude(World& world, Vec2F pos1,
                                                                        std::optional<Vec2F> pos2) {
    if (pos2)
        return world.geometry().diff(pos1, *pos2).magnitude();
    else
        return pos1.magnitude();
}

std::expected<Vec2F, StarException>
world_geometry_callbacks::distance(World& world, Vec2F const& arg1, Vec2F const& arg2) {
    return world.geometry().diff(arg1, arg2);
}

std::expected<bool, StarException>
world_geometry_callbacks::poly_contains(World& world, PolyF const& poly, Vec2F const& pos) {
    return world.geometry().poly_contains(poly, pos);
}

std::expected<LuaValue, StarException>
world_geometry_callbacks::xwrap(World& world, LuaEngine& engine, LuaValue const& positionOrX) {
    auto xResult = engine.lua_maybe_to<float>(positionOrX);
    if (!xResult)
        return std::unexpected(std::move(xResult.error()));
    auto x = std::move(*xResult);
    if (x)
        return LuaFloat(world.geometry().xwrap(*x));
    auto positionResult = engine.lua_to<Vec2F>(positionOrX);
    if (!positionResult)
        return std::unexpected(std::move(positionResult.error()));
    auto position = std::move(*positionResult);
    return engine.lua_from<Vec2F>(world.geometry().xwrap(position));
}

std::expected<LuaValue, StarException>
world_geometry_callbacks::nearest_to(World& world, LuaEngine& engine,
                                     std::variant<Vec2F, float> const& sourcePositionOrX,
                                     std::variant<Vec2F, float> const& targetPositionOrX) {
    if (std::holds_alternative<Vec2F>(targetPositionOrX)) {
        Vec2F targetPosition = std::get<Vec2F>(targetPositionOrX);
        Vec2F sourcePosition;
        if (std::holds_alternative<Vec2F>(sourcePositionOrX))
            sourcePosition = std::get<Vec2F>(sourcePositionOrX);
        else
            sourcePosition[0] = std::get<float>(sourcePositionOrX);

        return engine.lua_from<Vec2F>(world.geometry().nearest_to(sourcePosition, targetPosition));

    } else {
        float targetX = std::get<float>(targetPositionOrX);
        float sourceX;
        if (std::holds_alternative<Vec2F>(sourcePositionOrX))
            sourceX = std::get<Vec2F>(sourcePositionOrX)[0];
        else
            sourceX = std::get<float>(sourcePositionOrX);

        return LuaFloat(world.geometry().nearest_to(sourceX, targetX));
    }
}

std::expected<bool, StarException>
world_collision_callbacks::rect_collision(World& world, RectF const& arg1,
                                          std::optional<CollisionSet> const& arg2) {
    PolyF body = PolyF(arg1);

    return world.poly_collision(body, arg2.value_or(DEFAULT_COLLISION_SET));
}

std::expected<bool, StarException>
world_collision_callbacks::point_tile_collision(World& world, Vec2F const& arg1,
                                                std::optional<CollisionSet> const& arg2) {
    if (arg2)
        return world.point_tile_collision(arg1, *arg2);
    else
        return world.point_tile_collision(arg1);
}

std::expected<bool, StarException>
world_collision_callbacks::line_tile_collision(World& world, Vec2F const& begin, Vec2F const& end,
                                               std::optional<CollisionSet> const& collisionSet) {
    performance::Span timing(performance::Metric::LuaLineTileCollision);
    return world.line_tile_collision(begin, end,
                                     collisionSet ? *collisionSet : DEFAULT_COLLISION_SET);
}

std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
world_collision_callbacks::line_tile_collision_point(
    World& world, Vec2F const& begin, Vec2F const& end,
    std::optional<CollisionSet> const& collisionSet) {
    return world.line_tile_collision_point(begin, end,
                                           collisionSet ? *collisionSet : DEFAULT_COLLISION_SET);
}

std::expected<bool, StarException>
world_collision_callbacks::rect_tile_collision(World& world, RectF const& arg1,
                                               std::optional<CollisionSet> const& arg2) {
    RectI const region = RectI::integral(arg1);

    if (arg2)
        return world.rect_tile_collision(region, *arg2);
    else
        return world.rect_tile_collision(region);
}

std::expected<bool, StarException>
world_collision_callbacks::rect_tile_supported(World& world, RectD const& bounds,
                                               std::optional<double> liquidLimit) {
    // Use the same masks and cover as the two rectTileCollision calls. In Lua
    // the support strip is offset before conversion to single precision.
    static CollisionSet const OBSTACLES{CollisionKind::Null, CollisionKind::Block};
    static CollisionSet const SUPPORTS{CollisionKind::Null, CollisionKind::Block,
                                       CollisionKind::Dynamic, CollisionKind::Platform};
    // Keep the outward-rounded tile endpoints and their differences in int.
    constexpr double LIMIT = 1 << 29;
    if (!(bounds.x_min() >= -LIMIT && bounds.y_min() >= -LIMIT && bounds.x_max() <= LIMIT &&
          bounds.y_max() <= LIMIT) ||
        bounds.is_empty())
        return false;
    RectF body(bounds);
    auto blocked = world.rect_tile_collision(RectI::integral(body), OBSTACLES);
    if (!blocked)
        return std::unexpected(std::move(blocked.error()));
    if (*blocked)
        return false;
    RectF floor(body.x_min(), static_cast<float>(bounds.y_min() - 1.0), body.x_max(), body.y_min());
    auto supported = world.rect_tile_collision(RectI::integral(floor), SUPPORTS);
    if (!supported || !*supported || !liquidLimit)
        return supported;
    auto liquid = world.liquid_level(body);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    return liquid->liquid == EMPTY_LIQUID_ID || liquid->level < *liquidLimit;
}

std::expected<LuaTupleReturn<std::optional<Vec2F>, std::optional<Vec2F>>, StarException>
world_collision_callbacks::line_collision(World& world, Vec2F const& start, Vec2F const& end,
                                          std::optional<CollisionSet> const& kinds) {
    performance::Span timing(performance::Metric::LuaLineCollision);
    auto hit = world.line_collision(Line2F(start, end), kinds.value_or(DEFAULT_COLLISION_SET));
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    if (*hit)
        return lua_tuple_return(std::optional<Vec2F>((*hit)->first), (*hit)->second);
    return lua_tuple_return(std::optional<Vec2F>{}, std::optional<Vec2F>{});
}

std::expected<bool, StarException>
world_collision_callbacks::poly_collision(World& world, PolyF const& poly,
                                          std::optional<Vec2F> const& offset,
                                          std::optional<CollisionSet> const& kinds) {
    auto collisionSet = kinds.value_or(DEFAULT_COLLISION_SET);
    if (!offset)
        return world.poly_collision(poly, collisionSet);
    PolyF translated = poly;
    translated.translate(*offset);
    return world.poly_collision(translated, collisionSet);
}

std::expected<List<Vec2I>, StarException> world_collision_callbacks::collision_blocks_along_line(
    World& world, Vec2F const& begin, Vec2F const& end,
    std::optional<CollisionSet> const& collisionSet, std::optional<int> const& maxSize) {
    return world.colliding_tiles_along_line(begin, end,
                                            collisionSet ? *collisionSet : DEFAULT_COLLISION_SET,
                                            maxSize.value_or(-1));
}

std::expected<std::optional<Vec2F>, StarException>
world_collision_callbacks::resolve_poly_collision(
    World& world, PolyF poly, Vec2F const& position, float maximumCorrection,
    std::optional<CollisionSet> const& maybeCollisionSet) {
    struct CollisionPoly {
        PolyF poly;
        Vec2F center;
        float sortingDistance;
    };

    poly.translate(position);
    List<CollisionPoly> collisions;
    CollisionSet collisionSet = maybeCollisionSet.value_or(DEFAULT_COLLISION_SET);
    auto blocksResult =
        world.for_each_collision_block(RectI::integral(
                                           poly.bounding_box().padded(maximumCorrection + 1.0f)),
                                       [&](auto const& block)
                                           -> std::expected<void, StarException> {
                                           if (collisionSet.contains(block.kind))
                                               collisions.push_back(
                                                   {block.poly, Vec2F(block.space), 0.0f});
                                           return {};
                                       });
    if (!blocksResult)
        return std::unexpected(std::move(blocksResult.error()));

    auto resolveCollision = [&](std::optional<Vec2F> direction, float maximumDistance,
                                int loops) -> std::optional<Vec2F> {
        PolyF body = poly;
        Vec2F correction;
        for (int i = 0; i < loops; ++i) {
            Vec2F bodyCenter = body.center();
            for (auto& cp : collisions)
                cp.sortingDistance = vmag_squared(bodyCenter - cp.center);
            std::sort(collisions.begin(), collisions.end(), [](auto const& a, auto const& b) {
                return a.sortingDistance < b.sortingDistance;
            });

            bool anyIntersects = false;
            for (auto const& cp : collisions) {
                PolyF::IntersectResult intersection;
                if (direction)
                    intersection = body.directional_sat_intersection(cp.poly, *direction, false);
                else
                    intersection = body.sat_intersection(cp.poly);

                if (intersection.intersects) {
                    anyIntersects = true;
                    body.translate(intersection.overlap);
                    correction += intersection.overlap;
                    if (vmag(correction) > maximumDistance)
                        return {};
                }
            }

            if (!anyIntersects)
                return correction;
        }

        for (auto const& cp : collisions) {
            if (body.intersects(cp.poly))
                return {};
        }

        return correction;
    };

    // First try any-directional SAT separation for two loops
    if (auto resolution = resolveCollision({}, maximumCorrection, 2))
        return position + *resolution;

    // Then, try direction-limiting SAT in cardinals, then 45 degs, then in
    // between, for 16 total angles in a circle.
    for (int i : {4, 8, 12, 0, 2, 6, 10, 14, 1, 3, 7, 5, 15, 13, 9, 11}) {
        float angle = i * std::numbers::pi / 8;
        Vec2F dir = Vec2F::with_angle(angle, 1.0f);
        if (auto resolution = resolveCollision(dir, maximumCorrection, 1))
            return position + *resolution;
    }

    return {};
}

std::expected<List<std::pair<Vec2I, LiquidLevel>>, StarException>
world_environment_callbacks::liquid_along_line(World& world, Vec2F const& start, Vec2F const& end) {
    List<std::pair<Vec2I, LiquidLevel>> levels;
    auto traversed =
        for_each_block_along_line(start, world.geometry().diff(end, start),
                                  [&world, &levels](int x,
                                                    int y) -> std::expected<bool, StarException> {
                                      Vec2I const cell{x, y};
                                      // Both borders must be exact in binary32. Larger coordinates can
                                      // round the old float rectangle to zero width or span extra cells.
                                      constexpr int EXACT_INTEGER_LIMIT{1 << 24};
                                      if (x > -EXACT_INTEGER_LIMIT && x < EXACT_INTEGER_LIMIT &&
                                          y > -EXACT_INTEGER_LIMIT && y < EXACT_INTEGER_LIMIT) {
                                          auto liquid = world.liquid_level(cell);
                                          if (liquid.liquid != EMPTY_LIQUID_ID) {
                                              // The region sampler caps per-tile volume and only reports positive levels.
                                              liquid.level = std::min(1.0f, liquid.level);
                                              if (liquid.level > 0.0f)
                                                  levels.emplace_back(cell, liquid);
                                          }
                                          return true;
                                      }

                                      auto level = world.liquid_level(
                                          RectF::with_size(Vec2F(cell), Vec2F(1, 1)));
                                      if (!level)
                                          return std::unexpected(std::move(level.error()));
                                      if (level->liquid != EMPTY_LIQUID_ID)
                                          levels.emplace_back(cell, std::move(*level));
                                      return true;
                                  });
    if (!traversed)
        return std::unexpected(std::move(traversed.error()));
    return levels;
}

std::expected<bool, StarException>
world_environment_callbacks::tile_is_occupied(World& world, Vec2I const& arg1,
                                              std::optional<bool> const& arg2,
                                              std::optional<bool> const& arg3) {
    Vec2I const tile = arg1;
    bool const tileLayerBool = arg2.value_or(true);
    bool const includeEphemeral = arg3.value_or(false);

    TileLayer const tileLayer = tileLayerBool ? TileLayer::Foreground : TileLayer::Background;

    return world.tile_is_occupied(tile, tileLayer, includeEphemeral);
}

std::expected<bool, StarException>
world_callbacks::place_object(World& world, String const& objectType, Vec2I const& worldPosition,
                              std::optional<int> const& objectDirection,
                              Json const& objectParameters) {
    if (!can_build(world))
        return false;
    auto binding = world.services().content.pin();
    auto objectDatabaseResult = binding.snapshot().get<ObjectDatabase>();
    if (!objectDatabaseResult)
        return std::unexpected(std::move(objectDatabaseResult.error()));
    auto objectDatabase = std::move(*objectDatabaseResult);
    auto spawn = [&]() -> std::expected<bool, StarException> {
        Direction direction =
            objectDirection && *objectDirection < 0 ? Direction::Left : Direction::Right;
        auto placedObjectResult =
            objectDatabase->create_for_placement(world, objectType, worldPosition, direction,
                                                 objectParameters ? objectParameters
                                                                  : JsonObject());
        if (!placedObjectResult)
            return std::unexpected(std::move(placedObjectResult.error()));
        auto placedObject = std::move(*placedObjectResult);
        if (!placedObject)
            return false;
        if (auto operation = world.add_entity(placedObject); !operation)
            return std::unexpected(std::move(operation.error()));
        return true;
    };
    auto result = spawn();
    if (!result) {
        if (auto logged =
                world.services()
                    .logger
                    .warn_exception(Star::format("Could not create placable object of kind '{}'",
                                                 objectType),
                                    ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return false;
    }
    return std::move(*result);
}

std::expected<std::optional<EntityId>, StarException> world_callbacks::spawn_item(
    World& world, Json const& itemType, Vec2F const& worldPosition,
    std::optional<std::size_t> const& inputCount, Json const& inputParameters,
    std::optional<Vec2F> const& initialVelocity, std::optional<float> const& intangibleTime) {
    bool emptyItem = false;
    auto spawn = [&]() -> std::expected<std::optional<EntityId>, StarException> {
        auto descriptorResult =
            itemType.is_type(Json::Type::String) ? itemType.as<String>().and_then([&](String name) {
                return ItemDescriptor::create(std::move(name), inputCount.value_or(1),
                                              inputParameters ? inputParameters : JsonObject());
            })
                                                 : ItemDescriptor::create(itemType);
        if (!descriptorResult)
            return std::unexpected(std::move(descriptorResult.error()));
        auto itemDropResult =
            ItemDrop::create_randomized_drop(world.root(), *descriptorResult, worldPosition);
        if (!itemDropResult)
            return std::unexpected(std::move(itemDropResult.error()));
        auto itemDrop = std::move(*itemDropResult);
        if (!itemDrop) {
            emptyItem = true;
            return {};
        }
        if (initialVelocity)
            itemDrop->set_velocity(*initialVelocity);
        if (intangibleTime)
            itemDrop->set_intangible_time(*intangibleTime);
        if (auto operation = world.add_entity(itemDrop); !operation)
            return std::unexpected(std::move(operation.error()));
        return itemDrop->in_world() ? std::optional<EntityId>(itemDrop->entity_id()) : std::nullopt;
    };
    auto result = spawn();
    if (emptyItem) {
        auto logged = world.services().logger.warn(
            "Could not spawn item, item empty in WorldCallbacks::spawnItem");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    if (!result) {
        auto itemKindResult = itemType.repr();
        if (!itemKindResult)
            return std::unexpected(std::move(itemKindResult.error()));
        auto itemKind = std::move(*itemKindResult);
        if (auto logged =
                world.services()
                    .logger.warn_exception(Star::format("Could not spawn Item of kind '{}'",
                                                        itemKind),
                                           ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    }
    return std::move(*result);
}

std::expected<List<EntityId>, StarException>
world_callbacks::spawn_treasure(World& world, Vec2F const& position, String const& pool,
                                float level, std::optional<std::uint64_t> seed) {
    List<EntityId> entities;
    auto binding = world.services().content.pin();
    auto treasureDatabaseResult = binding.snapshot().get<TreasureDatabase>();
    if (!treasureDatabaseResult)
        return std::unexpected(std::move(treasureDatabaseResult.error()));
    auto treasureDatabase = std::move(*treasureDatabaseResult);
    auto spawn = [&]() -> std::expected<void, StarException> {
        auto treasureResult =
            treasureDatabase->create_treasure(pool, level,
                                              seed.value_or(world.services().random.next_u64()));
        if (!treasureResult)
            return std::unexpected(std::move(treasureResult.error()));
        auto treasure = std::move(*treasureResult);
        for (auto const& treasureItem : treasure) {
            auto entityResult =
                ItemDrop::create_randomized_drop(world.root(), treasureItem, position);
            if (!entityResult)
                return std::unexpected(std::move(entityResult.error()));
            auto entity = std::move(*entityResult);
            entities.push_back(entity->entity_id());
            if (auto operation = world.add_entity(entity); !operation)
                return std::unexpected(std::move(operation.error()));
        }
        return {};
    };
    if (auto result = spawn(); !result) {
        if (auto operation =
                world.services()
                    .logger.warn_exception(Star::format("Could not spawn treasure from pool '{}'",
                                                        pool),
                                           ExceptionDiagnostic(result.error()));
            !operation)
            return std::unexpected(std::move(operation.error()));
    }
    return entities;
}

std::expected<std::optional<EntityId>, StarException>
world_callbacks::spawn_monster(World& world, String const& typeName, Vec2F const& position,
                               std::optional<JsonObject> const& overrides) {
    auto binding = world.services().content.pin();
    auto database = binding.snapshot().get<MonsterDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto spawn = [&]() -> std::expected<std::optional<EntityId>, StarException> {
        JsonObject parameters;
        parameters["aggressive"] = world.services().random.next_bool();
        if (overrides)
            parameters.merge(*overrides, true);
        float level = 1;
        if (parameters.contains("level")) {
            auto levelConfig = parameters.get("level");
            if (!levelConfig)
                return std::unexpected(std::move(levelConfig.error()));
            auto parsedLevel = levelConfig->get().as<float>();
            if (!parsedLevel)
                return std::unexpected(std::move(parsedLevel.error()));
            level = *parsedLevel;
        }
        auto variant = (*database)->random_monster(typeName, parameters);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        auto created = (*database)->create_monster(std::move(*variant), level);
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto monster = std::move(*created);
        monster->set_position(position);
        if (auto operation = world.add_entity(monster); !operation)
            return std::unexpected(std::move(operation.error()));
        return monster->in_world() ? std::optional<EntityId>(monster->entity_id()) : std::nullopt;
    };
    auto result = spawn();
    if (!result) {
        if (auto logged =
                world.services()
                    .logger.warn_exception(Star::format("Could not spawn Monster of type '{}'",
                                                        typeName),
                                           ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    }
    return std::move(*result);
}

std::expected<std::optional<EntityId>, StarException>
world_callbacks::spawn_npc(World& world, Vec2F const& arg1, String const& arg2, String const& arg3,
                           float arg4, std::optional<std::uint64_t> arg5, Json const& arg6) {
    auto seed = arg5 ? *arg5 : world.services().random.next_u64();
    auto binding = world.services().content.pin();
    auto npcDatabaseResult = binding.snapshot().get<NpcDatabase>();
    if (!npcDatabaseResult)
        return std::unexpected(std::move(npcDatabaseResult.error()));
    auto npcDatabase = std::move(*npcDatabaseResult);
    auto spawn = [&]() -> std::expected<std::optional<EntityId>, StarException> {
        auto variantResult =
            npcDatabase->generate_npc_variant(arg2, arg3, arg4, seed, arg6 ? arg6 : JsonObject());
        if (!variantResult)
            return std::unexpected(std::move(variantResult.error()));
        auto npcResult = npcDatabase->create_npc(std::move(*variantResult));
        if (!npcResult)
            return std::unexpected(std::move(npcResult.error()));
        auto npc = std::move(*npcResult);
        npc->set_position(arg1);
        if (auto operation = world.add_entity(npc); !operation)
            return std::unexpected(std::move(operation.error()));
        return npc->in_world() ? std::optional<EntityId>(npc->entity_id()) : std::nullopt;
    };
    auto result = spawn();
    if (!result) {
        if (auto logged =
                world.services()
                    .logger
                    .warn_exception(Star::
                                        format("Could not spawn NPC of species '{}' and type '{}'",
                                               arg2, arg3),
                                    ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    }
    return std::move(*result);
}

std::expected<std::optional<EntityId>, StarException>
world_callbacks::spawn_stagehand(World& world, Vec2F const& position, String const& type,
                                 Json const& overrides) {
    auto binding = world.services().content.pin();
    auto database = binding.snapshot().get<StagehandDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto spawn = [&]() -> std::expected<std::optional<EntityId>, StarException> {
        auto stagehand = (*database)->create_stagehand(type, overrides);
        if (!stagehand)
            return std::unexpected(std::move(stagehand.error()));
        (*stagehand)->set_position(position);
        if (auto added = world.add_entity(*stagehand); !added)
            return std::unexpected(std::move(added.error()));
        return (*stagehand)->in_world() ? std::optional<EntityId>((*stagehand)->entity_id())
                                        : std::nullopt;
    };
    auto result = spawn();
    if (!result) {
        if (auto logged =
                world.services()
                    .logger.warn_exception(Star::format("Could not spawn Stagehand of type '{}'",
                                                        type),
                                           ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    }
    return std::move(*result);
}

std::expected<std::optional<EntityId>, StarException> world_callbacks::spawn_projectile(
    World& world, String const& projectileType, Vec2F const& spawnPosition,
    std::optional<EntityId> const& sourceEntityId, std::optional<Vec2F> const& projectileDirection,
    bool trackSourceEntity, Json const& projectileParameters) {
    auto spawn = [&]() -> std::expected<std::optional<EntityId>, StarException> {
        auto binding = world.services().content.pin();
        auto projectileDatabaseResult = binding.snapshot().get<ProjectileDatabase>();
        if (!projectileDatabaseResult)
            return std::unexpected(std::move(projectileDatabaseResult.error()));
        auto projectileDatabase = std::move(*projectileDatabaseResult);
        auto projectileResult =
            projectileDatabase->create_projectile(projectileType, projectileParameters
                                                                      ? projectileParameters
                                                                      : JsonObject());
        if (!projectileResult)
            return std::unexpected(std::move(projectileResult.error()));
        auto projectile = std::move(*projectileResult);
        projectile->set_initial_position(spawnPosition);
        projectile->set_initial_direction(projectileDirection.value_or(Vec2F{}));
        projectile->set_source_entity(sourceEntityId.value_or(NULL_ENTITY_ID), trackSourceEntity);
        if (auto operation = world.add_entity(projectile); !operation)
            return std::unexpected(std::move(operation.error()));
        return projectile->in_world() ? std::optional<EntityId>(projectile->entity_id())
                                      : std::nullopt;
    };
    auto result = spawn();
    if (!result) {
        if (auto logged =
                world.services()
                    .logger.warn_exception(Star::format("Could not spawn Projectile of type '{}'",
                                                        projectileType),
                                           ExceptionDiagnostic(result.error()));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return {};
    }
    return std::move(*result);
}

std::expected<std::optional<EntityId>, StarException>
world_callbacks::spawn_vehicle(World& world, String const& vehicleName, Vec2F const& pos,
                               Json const& extraConfig) {
    auto binding = world.services().content.pin();
    auto vehicleDatabaseResult = binding.snapshot().get<VehicleDatabase>();
    if (!vehicleDatabaseResult)
        return std::unexpected(std::move(vehicleDatabaseResult.error()));
    auto vehicleDatabase = std::move(*vehicleDatabaseResult);
    auto vehicleResult = vehicleDatabase->create(vehicleName, extraConfig);
    if (!vehicleResult)
        return std::unexpected(std::move(vehicleResult.error()));
    auto vehicle = std::move(*vehicleResult);
    vehicle->set_position(pos);
    if (auto operation = world.add_entity(vehicle); !operation)
        return std::unexpected(std::move(operation.error()));
    return vehicle->in_world() ? std::optional<EntityId>(vehicle->entity_id()) : std::nullopt;
}

std::expected<double, StarException> world_environment_callbacks::time(World& world) {
    return world.epoch_time();
}

std::expected<std::uint64_t, StarException> world_environment_callbacks::day(World& world) {
    return world.day();
}

std::expected<double, StarException> world_environment_callbacks::time_of_day(World& world) {
    return world.time_of_day() / world.day_length();
}

std::expected<float, StarException> world_environment_callbacks::day_length(World& world) {
    return world.day_length();
}

std::expected<Json, StarException> world_callbacks::get_property(World& world, String const& arg1,
                                                                 Json const& arg2) {
    return world.get_property(arg1, arg2);
}

std::expected<void, StarException> world_callbacks::set_property(World& world, String const& arg1,
                                                                 Json const& arg2) {
    if (!can_build(world))
        return {};
    return world.set_property(arg1, arg2);
}

std::expected<std::optional<LiquidLevel>, StarException>
world_environment_callbacks::liquid_at(World& world, std::variant<RectF, Vec2I> boundBoxOrPoint) {
    auto levelResult =
        std::visit([&world](auto const& value)
                       -> std::expected<LiquidLevel,
                                        StarException> { return world.liquid_level(value); },
                   boundBoxOrPoint);
    if (!levelResult)
        return std::unexpected(std::move(levelResult.error()));
    if (levelResult->liquid != EMPTY_LIQUID_ID)
        return *levelResult;
    return {};
}

std::expected<float, StarException> world_environment_callbacks::gravity(World& world,
                                                                         Vec2F const& arg1) {
    return world.gravity(arg1);
}

std::expected<bool, StarException> world_environment_callbacks::spawn_liquid(World& world,
                                                                             Vec2F const& position,
                                                                             LiquidId liquid,
                                                                             float quantity) {
    if (!can_build(world))
        return false;
    return world.modify_tile(Vec2I::floor(position),
                             PlaceLiquid{.liquid = liquid, .liquidLevel = quantity}, true);
}

std::expected<std::optional<LiquidLevel>, StarException>
world_environment_callbacks::destroy_liquid(World& world, Vec2F const& position) {
    if (!can_build(world))
        return {};
    auto liquidLevel = world.liquid_level(Vec2I::floor(position));
    if (liquidLevel.liquid != EMPTY_LIQUID_ID) {
        auto modifiedResult =
            world.modify_tile(Vec2I::floor(position),
                              PlaceLiquid{.liquid = EMPTY_LIQUID_ID, .liquidLevel = 0}, true);
        if (!modifiedResult)
            return std::unexpected(std::move(modifiedResult.error()));
        auto modified = std::move(*modifiedResult);
        if (modified)
            return liquidLevel;
    }
    return {};
}

bool world_environment_callbacks::is_tile_protected(World& world, Vec2F const& position) {
    return world.is_tile_protected(Vec2I::floor(position));
}

std::expected<std::optional<platformer_a_star::Path>, StarException>
world_callbacks::find_platformer_path(World& world, Vec2F const& start, Vec2F const& end,
                                      ActorMovementParameters actorMovementParameters,
                                      platformer_a_star::Parameters searchParameters) {
    auto pathFinderResult =
        platformer_a_star::PathFinder::create(world, start, end, std::move(actorMovementParameters),
                                              std::move(searchParameters));
    if (!pathFinderResult)
        return std::unexpected(std::move(pathFinderResult.error()));
    auto pathFinder = std::move(*pathFinderResult);
    if (auto operation = pathFinder->explore({}); !operation)
        return std::unexpected(std::move(operation.error()));
    return pathFinder->extract_result();
}

std::expected<std::shared_ptr<platformer_a_star::PathFinder>, StarException>
world_callbacks::platformer_path_start(World& world, Vec2F const& start, Vec2F const& end,
                                       ActorMovementParameters actorMovementParameters,
                                       platformer_a_star::Parameters searchParameters) {
    return platformer_a_star::PathFinder::create(world, start, end,
                                                 std::move(actorMovementParameters),
                                                 std::move(searchParameters));
}

std::expected<void, StarException> client_world_callbacks::resend_entity(WorldClient& world,
                                                                         EntityId arg1) {
    return world.resend_entity(arg1);
}

std::expected<RectI, StarException> client_world_callbacks::client_window(WorldClient& world) {
    return world.client_window();
}

std::expected<String, StarException> server_world_callbacks::id(WorldServer& world) {
    return world.world_id();
}

std::expected<bool, StarException> server_world_callbacks::break_object(WorldServer& world,
                                                                        EntityId arg1, bool arg2) {
    if (!can_build(world))
        return false;
    if (auto entity = world.get<Object>(arg1)) {
        bool smash = arg2;
        if (auto operation = entity->break_object(smash); !operation)
            return std::unexpected(std::move(operation.error()));
        return true;
    }
    return false;
}

std::expected<bool, StarException> server_world_callbacks::is_visible_to_player(WorldServer& world,
                                                                                RectF const& arg1) {
    return world.is_visible_to_player(arg1);
}

std::expected<bool, StarException> server_world_callbacks::load_region(WorldServer& world,
                                                                       RectF const& arg1) {
    return world.signal_region(RectI::integral(arg1));
}

std::expected<bool, StarException> server_world_callbacks::region_active(WorldServer& world,
                                                                         RectF const& arg1) {
    return world.region_active(RectI::integral(arg1));
}

std::expected<void, StarException>
server_world_callbacks::set_tile_protection(WorldServer& world, DungeonId arg1, bool arg2) {
    if (!can_build(world))
        return {};
    return world.set_tile_protection(arg1, arg2);
}

std::expected<bool, StarException> server_world_callbacks::is_player_modified(WorldServer& world,
                                                                              RectI const& region) {
    return world.is_player_modified(region);
}

std::expected<std::optional<LiquidLevel>, StarException>
server_world_callbacks::force_destroy_liquid(WorldServer& world, Vec2F const& position) {
    if (!can_build(world))
        return {};
    auto liquidLevel = world.liquid_level(Vec2I::floor(position));
    if (liquidLevel.liquid != EMPTY_LIQUID_ID) {
        auto modifiedResult =
            world.force_modify_tile(Vec2I::floor(position),
                                    PlaceLiquid{.liquid = EMPTY_LIQUID_ID, .liquidLevel = 0}, true);
        if (!modifiedResult)
            return std::unexpected(std::move(modifiedResult.error()));
        auto modified = std::move(*modifiedResult);
        if (modified)
            return liquidLevel;
    }
    return {};
}

std::expected<EntityId, StarException>
server_world_callbacks::load_unique_entity(WorldServer& world, String const& uniqueId) {
    return world.load_unique_entity(uniqueId);
}

std::expected<void, StarException>
server_world_callbacks::set_unique_id(WorldServer& world, EntityId entityId,
                                      std::optional<String> const& uniqueId) {
    if (!can_build(world))
        return {};
    auto entity = world.entity(entityId);
    if (!entity)
        return std::unexpected(StarException::format("No such entity with id {}", entityId));
    if (auto npc = as_ref<Npc>(*entity))
        npc->get().set_unique_id(uniqueId);
    else if (auto monster = as_ref<Monster>(*entity))
        monster->get().set_unique_id(uniqueId);
    else if (auto object = as_ref<Object>(*entity))
        object->get().set_unique_id(uniqueId);
    else if (auto stagehand = as_ref<Stagehand>(*entity))
        stagehand->get().set_unique_id(uniqueId);
    else {
        auto type = enum_name<ENTITY_TYPE_NAMES>(entity->entity_type());
        if (!type)
            return std::unexpected(std::move(type.error()));
        return std::unexpected(
            StarException::format("Cannot set unique id on entity of type {}", *type));
    }
    return {};
}

std::expected<Json, StarException>
server_world_callbacks::take_item_drop(World& world, EntityId entityId,
                                       std::optional<EntityId> const& takenBy) {
    if (auto itemDrop = world.get<ItemDrop>(entityId); itemDrop && itemDrop->is_master()) {
        auto taken = takenBy ? itemDrop->take_by(*takenBy) : itemDrop->take();
        if (!taken)
            return std::unexpected(std::move(taken.error()));
        if (*taken)
            return (*taken)->descriptor().to_json();
    }
    return Json();
}

std::expected<void, StarException>
server_world_callbacks::set_player_start(WorldServer& world, Vec2F const& playerStart,
                                         std::optional<bool> respawnInWorld) {
    if (can_build(world))
        world.set_player_start(playerStart, respawnInWorld.value_or(false));
    return {};
}

std::expected<List<EntityId>, StarException> server_world_callbacks::players(WorldServer& world) {
    return world.players();
}

std::expected<LuaString, StarException> server_world_callbacks::fidelity(WorldServer& world,
                                                                         LuaEngine& engine) {
    auto name = enum_name<WORLD_SERVER_FIDELITY_NAMES>(world.fidelity());
    if (!name)
        return std::unexpected(std::move(name.error()));
    return engine.create_string(*name);
}

std::expected<std::optional<LuaValue>, StarException>
server_world_callbacks::call_script_context(WorldServer& world, String const& contextName,
                                            String const& function,
                                            LuaVariadic<LuaValue> const& args) {
    auto context = world.script_context(contextName);
    if (!context)
        return std::unexpected(StarException::format("Context {} does not exist", contextName));
    return context->invoke(function, args);
}

std::expected<bool, StarException> server_world_callbacks::send_packet(WorldServer& world,
                                                                       ConnectionId clientId,
                                                                       String const& packetType,
                                                                       Json const& packetData) {
    auto type = packet_type_from_name(packetType);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto packetResult = create_packet(world.services().random, *type, packetData);
    if (!packetResult)
        return std::unexpected(std::move(packetResult.error()));
    auto packet = std::move(*packetResult);
    return world.send_packet(clientId, packet);
}

std::expected<void, StarException>
world_debug_callbacks::debug_point(SpatialLogger& debug, Vec2F const& arg1, Color const& arg2) {
    debug.log_point("world", arg1, arg2.to_rgba());
    return {};
}

std::expected<void, StarException> world_debug_callbacks::debug_line(SpatialLogger& debug,
                                                                     Vec2F const& arg1,
                                                                     Vec2F const& arg2,
                                                                     Color const& arg3) {
    debug.log_line("world", arg1, arg2, arg3.to_rgba());
    return {};
}

std::expected<void, StarException>
world_debug_callbacks::debug_poly(SpatialLogger& debug, PolyF const& poly, Color const& color) {
    debug.log_poly("world", poly, color.to_rgba());
    return {};
}

std::expected<void, StarException>
world_debug_callbacks::debug_text(SpatialLogger& debug, LuaEngine& engine,
                                  LuaVariadic<LuaValue> const& args) {
    if (args.size() < 3)
        return std::unexpected(
            StarException::format("Too few arguments to debugText: {}", args.size()));
    auto positionResult = engine.lua_to<Vec2F>(args[args.size() - 2]);
    if (!positionResult)
        return std::unexpected(std::move(positionResult.error()));
    auto position = std::move(*positionResult);
    auto colorResult = engine.lua_to<Color>(args[args.size() - 1]);
    if (!colorResult)
        return std::unexpected(std::move(colorResult.error()));
    auto color = std::move(*colorResult);
    auto formatResult = engine.lua_to<String>(args[0]);
    if (!formatResult)
        return std::unexpected(std::move(formatResult.error()));
    auto format = std::move(*formatResult);
    auto textResult =
        format_lua(format, std::span<LuaValue const>(args).subspan(1, args.size() - 3));
    if (!textResult)
        return std::unexpected(std::move(textResult.error()));
    auto text = std::move(*textResult);
    debug.log_text("world", std::move(text), position, color.to_rgba());
    return {};
}

std::expected<LuaTable, StarException>
world_entity_callbacks::entity_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                     LuaValue const& pos2, std::optional<LuaTable> options) {
    return lua_bindings::entity_query<Entity>(world, engine, pos1, pos2, std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::monster_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                      LuaValue const& pos2, std::optional<LuaTable> options) {
    return lua_bindings::entity_query<Monster>(world, engine, pos1, pos2, std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::npc_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                  LuaValue const& pos2, std::optional<LuaTable> options) {
    return lua_bindings::entity_query<Npc>(world, engine, pos1, pos2, std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::object_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                     LuaValue const& pos2, std::optional<LuaTable> options) {
    String objectName;
    if (options) {
        auto nameResult = options->get<std::optional<String>>("name");
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        objectName = std::move(name).value_or(String{});
    }

    if (objectName.empty())
        return lua_bindings::entity_query<Object>(world, engine, pos1, pos2, std::move(options));

    auto matches = [&](Object& entity) -> std::expected<bool, StarException> {
        auto name = entity.name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return *name == objectName;
    };
    return lua_bindings::entity_query<Object>(world, engine, pos1, pos2, std::move(options),
                                              matches);
}

std::expected<LuaTable, StarException>
world_entity_callbacks::item_drop_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                        LuaValue const& pos2, std::optional<LuaTable> options) {
    return lua_bindings::entity_query<ItemDrop>(world, engine, pos1, pos2, std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::player_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                     LuaValue const& pos2, std::optional<LuaTable> options) {
    return lua_bindings::entity_query<Player>(world, engine, pos1, pos2, std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::loungeable_query(World& world, LuaEngine& engine, Vec2F const& pos1,
                                         LuaValue const& pos2, std::optional<LuaTable> options) {
    String orientationName;
    if (options) {
        auto nameResult = options->get<std::optional<String>>("orientation");
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        orientationName = std::move(name).value_or(String{});
    }

    LoungeOrientation orientation = LoungeOrientation::None;
    if (orientationName == "sit")
        orientation = LoungeOrientation::Sit;
    else if (orientationName == "lay")
        orientation = LoungeOrientation::Lay;
    else if (orientationName == "stand")
        orientation = LoungeOrientation::Stand;
    else if (orientationName.empty())
        orientation = LoungeOrientation::None;
    else
        return std::unexpected(StarException(
            Star::format("Unsupported loungeableQuery orientation {}", orientationName)));

    auto filter = [orientation](LoungeableObject& entity) -> std::expected<bool, StarException> {
        auto loungeable = as_ref<LoungeableEntity>(entity);
        if (!loungeable || loungeable->get().anchor_count() == 0)
            return false;

        if (orientation == LoungeOrientation::None)
            return true;
        auto posResult = loungeable->get().lounge_anchor(0);
        if (!posResult)
            return std::unexpected(std::move(posResult.error()));
        auto pos = std::move(*posResult);
        return pos && pos->orientation == orientation;
    };

    return lua_bindings::entity_query<LoungeableObject>(world, engine, pos1, pos2,
                                                        std::move(options), filter);
}

std::expected<LuaTable, StarException>
world_entity_callbacks::entity_line_query(World& world, LuaEngine& engine, Vec2F const& point1,
                                          Vec2F const& point2, std::optional<LuaTable> options) {
    return lua_bindings::entity_line_query<Entity>(world, engine, point1, point2,
                                                   std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::object_line_query(World& world, LuaEngine& engine, Vec2F const& point1,
                                          Vec2F const& point2, std::optional<LuaTable> options) {
    return lua_bindings::entity_line_query<Object>(world, engine, point1, point2,
                                                   std::move(options));
}

std::expected<LuaTable, StarException>
world_entity_callbacks::npc_line_query(World& world, LuaEngine& engine, Vec2F const& point1,
                                       Vec2F const& point2, std::optional<LuaTable> options) {
    return lua_bindings::entity_line_query<Npc>(world, engine, point1, point2, std::move(options));
}

std::expected<bool, StarException> world_entity_callbacks::entity_exists(World& world,
                                                                         EntityId entityId) {
    return static_cast<bool>(world.entity(entityId));
}

std::expected<std::optional<Json>, StarException>
world_entity_callbacks::entity_snapshot(World& world, EntityId entityId) {
    auto entity = world.entity(entityId);
    if (!entity || (is<ContainerObject>(entity) &&
                    !world.has_world_permission(WorldPermissionType::Containers)))
        return {};
    auto type = enum_name<ENTITY_TYPE_NAMES>(entity->entity_type());
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto binding = world.services().content.pin();
    auto factory = binding.snapshot().get<EntityFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));

    bool master = entity->is_master();
    bool transient = entity->entity_type() == EntityType::Projectile ||
                     entity->entity_type() == EntityType::PlantDrop;
    JsonObject snapshot{{"schema", "asterbound.entitySnapshot"},
                        {"schemaVersion", 1},
                        {"type", *type},
                        {"entityId", entityId},
                        {"position", json_from_vec2f(entity->position())},
                        {"authority", std::string_view(master ? "master" : "replica")},
                        {"complete", master && !transient},
                        {"format", std::string_view(transient ? "net" : "disk")}};
    JsonArray warnings;
    if (transient) {
        NetCompatibilityRules rules;
        auto store = (*factory)->net_store_entity(entity, rules);
        if (!store)
            return std::unexpected(std::move(store.error()));
        // These types keep their live state directly in NetElements. Unlike
        // write_net_state(0), this read does not advance their replication version.
        auto state = [&]() -> std::expected<std::pair<ByteArray, std::uint64_t>, StarException> {
            if (auto projectile = as<Projectile>(entity))
                return projectile->snapshot_net_state(rules);
            if (auto plantDrop = as<PlantDrop>(entity))
                return plantDrop->snapshot_net_state(rules);
            return std::unexpected(
                EntityException("Transient entity type does not match its native class"));
        }();
        if (!state)
            return std::unexpected(std::move(state.error()));
        snapshot["data"] = JsonObject{{"encoding", "base64"},
                                      {"compatibilityVersion", rules.version()},
                                      {"netStore", base64_encode(*store)},
                                      {"netState", base64_encode(state->first)},
                                      {"netStateVersion", state->second}};
        warnings.push_back(
            "Network reconstruction record, not a persistent save. netState is a full "
            "read_net_state record; netStateVersion is observational, not a continuation token.");
    } else {
        // The existing dispatcher includes Player::diskStore on replicas too.
        // Keep its errors (including live Lua storage conversion errors) intact.
        auto store = (*factory)->store_versioned_entity(entity);
        if (!store)
            return std::unexpected(std::move(store.error()));
        snapshot["data"] = store->to_json();
        warnings.push_back("Single-entity engine persistence state only; external assets and world "
                           "relationships are not included.");
    }
    if (!master) {
        warnings.push_back(
            "Local replica only: fields not synchronized to this world may be absent, stale, or "
            "local defaults; this is not the remote authoritative save.");
        if (entity->entity_type() == EntityType::Player)
            warnings.push_back(
                "Player disk serialization includes locally held inventory, quests, and script "
                "storage, but cannot recover inventory, quests, script storage, or other private "
                "fields the remote player has not transmitted.");
    }
    snapshot["warnings"] = std::move(warnings);
    return std::optional<Json>(Json(std::move(snapshot)));
}

std::expected<bool, StarException>
world_entity_callbacks::entity_can_damage(World& world, EntityId sourceId, EntityId targetId) {
    performance::Span timing(performance::Metric::TargetValidation);
    auto source = world.entity_damage_team(sourceId);
    if (!source)
        return false;
    // This Lua predicate compares factions, not physical self-hit eligibility.
    // Reuse only within this call; even a nested selector can switch teams.
    if (sourceId == targetId)
        return source->can_damage(*source, false);
    auto target = world.entity_damage_team(targetId);
    return target && source->can_damage(*target, false);
}

std::expected<Json, StarException> world_entity_callbacks::entity_damage_team(World& world,
                                                                              EntityId entityId) {
    if (auto team = world.entity_damage_team(entityId))
        return team->to_json();
    return {};
}

std::expected<bool, StarException> world_entity_callbacks::entity_aggressive(World& world,
                                                                             EntityId entityId) {
    auto entity = world.entity(entityId);
    if (!entity)
        return false;
    if (auto monster = as_ref<Monster>(*entity))
        return monster->get().aggressive();
    if (auto npc = as_ref<Npc>(*entity))
        return npc->get().aggressive();
    return false;
}

std::expected<std::optional<LuaString>, StarException>
world_entity_callbacks::entity_type(World& world, LuaEngine& engine, EntityId entityId) {
    if (auto entity = world.entity(entityId)) {
        auto name = enum_name<ENTITY_TYPE_NAMES>(entity->entity_type());
        if (!name)
            return std::unexpected(std::move(name.error()));
        return engine.create_string(*name);
    }
    return {};
}

std::expected<std::optional<Vec2F>, StarException>
world_entity_callbacks::entity_position(World& world, EntityId entityId) {
    if (auto entity = world.entity(entityId)) {
        return RenderFrameScope::position(*entity);
    } else {
        return {};
    }
}

std::expected<std::optional<RectF>, StarException>
world_entity_callbacks::entity_meta_bound_box(World& world, EntityId entityId) {
    if (auto entity = world.entity(entityId)) {
        return entity->meta_bound_box();
    } else {
        return {};
    }
}

std::expected<std::optional<Vec2F>, StarException>
world_entity_callbacks::entity_velocity(World& world, EntityId entityId) {
    auto entity = world.entity(entityId);

    if (auto mobileEntity = as<MobileEntity>(entity))
        return mobileEntity->movement_controller().velocity();

    return {};
}

std::expected<std::optional<std::uint64_t>, StarException>
world_entity_callbacks::entity_currency(World& world, EntityId entityId,
                                        String const& currencyType) {
    if (auto player = world.get<Player>(entityId)) {
        return player->currency(currencyType);
    } else {
        return {};
    }
}

std::expected<std::optional<std::uint64_t>, StarException>
world_entity_callbacks::entity_has_count_of_item(World& world, EntityId entityId, Json descriptor,
                                                 std::optional<bool> exactMatch) {
    if (auto player = world.get<Player>(entityId)) {
        auto itemDescriptorResult = ItemDescriptor::create(descriptor);
        if (!itemDescriptorResult)
            return std::unexpected(std::move(itemDescriptorResult.error()));
        auto itemDescriptor = std::move(*itemDescriptorResult);
        return player->inventory()->has_count_of_item(itemDescriptor, exactMatch.value_or(false));
    } else {
        return {};
    }
}

std::expected<std::optional<Vec2F>, StarException>
world_entity_callbacks::entity_health(World& world, EntityId entityId) {
    if (auto entity = world.get<DamageBarEntity>(entityId)) {
        auto maximumResult = entity->max_health();
        if (!maximumResult)
            return std::unexpected(std::move(maximumResult.error()));
        auto maximum = std::move(*maximumResult);
        return Vec2F(entity->health(), maximum);
    }
    return {};
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_species(World& world, EntityId entityId) {
    if (auto player = world.get<Player>(entityId)) {
        return player->species();
    } else if (auto npc = world.get<Npc>(entityId)) {
        return npc->species();
    } else {
        return {};
    }
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_gender(World& world, EntityId entityId) {
    std::optional<Gender> gender;
    if (auto player = world.get<Player>(entityId))
        gender = player->gender();
    else if (auto npc = world.get<Npc>(entityId))
        gender = npc->gender();
    if (!gender)
        return {};
    auto namePointerResult = enum_name<GENDER_NAMES>(*gender);
    if (!namePointerResult)
        return std::unexpected(std::move(namePointerResult.error()));
    auto namePointer = std::move(*namePointerResult);
    String name(namePointer);
    return name;
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_name(World& world, EntityId entityId) {
    if (auto entity = world.entity(entityId)) {
        auto nameResult = entity->name();
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        return name;
    }
    return {};
}

std::expected<std::optional<Json>, StarException>
world_entity_callbacks::entity_nametag(World& world, EntityId entityId) {
    auto entity = world.entity(entityId);

    Json result;
    if (auto nametagEntity = as<NametagEntity>(entity)) {
        auto nametag = nametagEntity->nametag();
        if (!nametag)
            return std::unexpected(std::move(nametag.error()));
        auto color = nametagEntity->nametag_color();
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto origin = nametagEntity->nametag_origin();
        if (!origin)
            return std::unexpected(std::move(origin.error()));
        result = JsonObject{
            {"nametag", std::move(*nametag)},
            {"displayed", nametagEntity->display_nametag()},
            {"color", json_from_color(Color::rgb(*color))},
            {"origin", json_from_vec2f(*origin)},
        };
        if (auto status = nametagEntity->status_text()) {
            auto updated = result.set("status", *status);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            result = std::move(*updated);
        }
    }

    return result;
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_description(World& world, EntityId entityId,
                                           std::optional<String> const& species) {
    if (auto entity = world.entity(entityId)) {
        if (auto inspectableEntity = as<InspectableEntity>(entity)) {
            if (species) {
                auto descriptionResult = inspectableEntity->inspection_description(*species);
                if (!descriptionResult)
                    return std::unexpected(std::move(descriptionResult.error()));
                auto description = std::move(*descriptionResult);
                return description;
            }
        }

        auto valueResult = entity->description();
        if (!valueResult)
            return std::unexpected(std::move(valueResult.error()));
        auto value = std::move(*valueResult);
        return value;
    }

    return {};
}

std::expected<std::optional<List<Drawable>>, StarException>
world_entity_callbacks::entity_portrait(World& world, EntityId entityId,
                                        String const& portraitMode) {
    if (auto entity = as<PortraitEntity>(world.entity(entityId))) {
        auto modePointerResult = enum_value<PORTRAIT_MODE_NAMES>(portraitMode);
        if (!modePointerResult)
            return std::unexpected(std::move(modePointerResult.error()));
        auto modePointer = std::move(*modePointerResult);
        auto mode = modePointer;
        auto portraitResult = entity->portrait(mode);
        if (!portraitResult)
            return std::unexpected(std::move(portraitResult.error()));
        return std::move(*portraitResult);
    }
    return {};
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_hand_item(World& world, EntityId entityId, String const& handName) {
    ToolHand toolHand;
    if (handName == "primary") {
        toolHand = ToolHand::Primary;
    } else if (handName == "alt") {
        toolHand = ToolHand::Alt;
    } else {
        return std::unexpected(StarException(Star::format("Unknown tool hand {}", handName)));
    }

    if (auto entity = world.get<ToolUserEntity>(entityId)) {
        if (auto item = entity->hand_item(toolHand)) {
            return item->name();
        }
    }

    return {};
}

std::expected<Json, StarException>
world_entity_callbacks::entity_hand_item_descriptor(World& world, EntityId entityId,
                                                    String const& handName) {
    ToolHand toolHand;
    if (handName == "primary") {
        toolHand = ToolHand::Primary;
    } else if (handName == "alt") {
        toolHand = ToolHand::Alt;
    } else {
        return std::unexpected(StarException(Star::format("Unknown tool hand {}", handName)));
    }

    if (auto entity = world.get<ToolUserEntity>(entityId)) {
        if (auto item = entity->hand_item(toolHand)) {
            return item->descriptor().to_json();
        }
    }

    return Json();
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::entity_unique_id(World& world, EntityId entityId) {
    if (auto entity = world.entity(entityId))
        return entity->unique_id();
    return {};
}

std::expected<Json, StarException>
world_entity_callbacks::get_object_parameter(World& world, EntityId entityId,
                                             String const& parameterName,
                                             std::optional<Json> const& defaultValue) {
    Json val = Json();

    if (auto objectEntity = as<Object>(world.entity(entityId))) {
        auto parameterResult = objectEntity->config_value(parameterName);
        if (!parameterResult)
            return std::unexpected(std::move(parameterResult.error()));
        auto parameter = std::move(*parameterResult);
        val = std::move(parameter);
        if (!val && defaultValue)
            val = *defaultValue;
    }

    return val;
}

std::expected<Json, StarException>
world_entity_callbacks::get_npc_script_parameter(World& world, EntityId entityId,
                                                 String const& parameterName,
                                                 std::optional<Json> const& defaultValue) {
    Json val = Json();

    if (auto npcEntity = as<Npc>(world.entity(entityId))) {
        auto parameterResult = npcEntity->script_config_parameter(parameterName);
        if (!parameterResult)
            return std::unexpected(std::move(parameterResult.error()));
        auto parameter = std::move(*parameterResult);
        val = std::move(parameter);
        if (!val && defaultValue)
            val = *defaultValue;
    }

    return val;
}

std::expected<List<Vec2I>, StarException> world_entity_callbacks::object_spaces(World& world,
                                                                                EntityId entityId) {
    if (auto tileEntity = as<TileEntity>(world.entity(entityId)))
        return tileEntity->spaces();
    return {};
}

std::expected<std::optional<int>, StarException>
world_entity_callbacks::farmable_stage(World& world, EntityId entityId) {
    if (auto farmable = world.get<FarmableObject>(entityId)) {
        return farmable->stage();
    }

    return {};
}

namespace {
std::shared_ptr<ContainerObject> accessible_container(World& world, EntityId entityId) {
    if (!world.has_world_permission(WorldPermissionType::Containers))
        return {};
    return world.get<ContainerObject>(entityId);
}
}  // namespace

std::expected<std::optional<int>, StarException>
world_entity_callbacks::container_size(World& world, EntityId entityId) {
    if (auto container = accessible_container(world, entityId))
        return container->container_size();

    return {};
}

std::expected<bool, StarException> world_entity_callbacks::container_close(World& world,
                                                                           EntityId entityId) {
    if (auto container = accessible_container(world, entityId)) {
        if (auto operation = container->container_close(); !operation)
            return std::unexpected(std::move(operation.error()));
        return true;
    }

    return false;
}

std::expected<bool, StarException> world_entity_callbacks::container_open(World& world,
                                                                          EntityId entityId) {
    if (auto container = accessible_container(world, entityId)) {
        if (auto operation = container->container_open(); !operation)
            return std::unexpected(std::move(operation.error()));
        return true;
    }

    return false;
}

std::expected<Json, StarException> world_entity_callbacks::container_items(World& world,
                                                                           EntityId entityId) {
    if (auto container = accessible_container(world, entityId)) {
        JsonArray res;
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        for (auto const& item : container->item_bag()->items())
            res.push_back(itemDb->to_json(item));
        return res;
    }

    return Json();
}

std::expected<Json, StarException>
world_entity_callbacks::container_item_at(World& world, EntityId entityId, std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto items = container->item_bag()->items();
        if (offset < items.size()) {
            return itemDb->to_json(items[offset]);
        }
    }

    return Json();
}

std::expected<std::optional<bool>, StarException>
world_entity_callbacks::container_consume(World& world, EntityId entityId, Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto toConsumeResult = ItemDescriptor::create(items);
        if (!toConsumeResult)
            return std::unexpected(std::move(toConsumeResult.error()));
        auto toConsume = std::move(*toConsumeResult);
        auto promiseResult = container->consume_items(toConsume);
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        return promise.result();
    }

    return {};
}

std::expected<std::optional<bool>, StarException>
world_entity_callbacks::container_consume_at(World& world, EntityId entityId, std::size_t offset,
                                             int count) {
    if (auto container = accessible_container(world, entityId)) {
        if (offset < container->container_size()) {
            auto promiseResult = container->consume_items(offset, count);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            return promise.result();
        }
    }

    return {};
}

std::expected<std::optional<std::size_t>, StarException>
world_entity_callbacks::container_available(World& world, EntityId entityId, Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemBag = container->item_bag();
        auto toCheckResult = ItemDescriptor::create(items);
        if (!toCheckResult)
            return std::unexpected(std::move(toCheckResult.error()));
        auto toCheck = std::move(*toCheckResult);
        return itemBag->available(toCheck);
    }

    return {};
}

std::expected<Json, StarException> world_entity_callbacks::container_take_all(World& world,
                                                                              EntityId entityId) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto promiseResult = container->clear_container();
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        auto itemListResult = promise.result();
        if (!itemListResult)
            return std::unexpected(std::move(itemListResult.error()));
        auto itemList = std::move(*itemListResult);
        if (itemList) {
            JsonArray res;
            for (auto const& item : *itemList)
                res.push_back(itemDb->to_json(item));
            return res;
        }
    }
    return Json();
}

std::expected<Json, StarException>
world_entity_callbacks::container_take_at(World& world, EntityId entityId, std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->take_items(offset);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return Json();
}

std::expected<Json, StarException>
world_entity_callbacks::container_take_num_items_at(World& world, EntityId entityId,
                                                    std::size_t offset, int const& count) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->take_items(offset, count);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return Json();
}

std::expected<std::optional<std::size_t>, StarException>
world_entity_callbacks::container_items_can_fit(World& world, EntityId entityId,
                                                Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto itemBag = container->item_bag();
        auto toSearchResult = itemDb->from_json(items);
        if (!toSearchResult)
            return std::unexpected(std::move(toSearchResult.error()));
        auto toSearch = std::move(*toSearchResult);
        return itemBag->items_can_fit(optional_ref(toSearch));
    }

    return {};
}

std::expected<Json, StarException>
world_entity_callbacks::container_items_fit_where(World& world, EntityId entityId,
                                                  Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto itemBag = container->item_bag();
        auto toSearchResult = itemDb->from_json(items);
        if (!toSearchResult)
            return std::unexpected(std::move(toSearchResult.error()));
        auto toSearch = std::move(*toSearchResult);
        auto res = itemBag->items_fit_where(optional_ref(toSearch));
        auto slotsResult = json_from_list<std::size_t>(res.slots);
        if (!slotsResult)
            return std::unexpected(std::move(slotsResult.error()));
        auto slots = std::move(*slotsResult);
        return JsonObject{{"leftover", res.leftover}, {"slots", std::move(slots)}};
    }

    return Json();
}

std::expected<Json, StarException>
world_entity_callbacks::container_add_items(World& world, EntityId entityId, Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        auto promiseResult = container->add_items(toInsert);
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        auto resResult = promise.result();
        if (!resResult)
            return std::unexpected(std::move(resResult.error()));
        auto res = std::move(*resResult);
        if (res)
            return itemDb->to_json(*res);
    }
    return items;
}

std::expected<Json, StarException>
world_entity_callbacks::container_stack_items(World& world, EntityId entityId, Json const& items) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        auto promiseResult = container->add_items(toInsert);
        if (!promiseResult)
            return std::unexpected(std::move(promiseResult.error()));
        auto promise = std::move(*promiseResult);
        auto resResult = promise.result();
        if (!resResult)
            return std::unexpected(std::move(resResult.error()));
        auto res = std::move(*resResult);
        if (res)
            return itemDb->to_json(*res);
    }
    return items;
}

std::expected<Json, StarException>
world_entity_callbacks::container_put_items_at(World& world, EntityId entityId, Json const& items,
                                               std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->put_items(offset, toInsert);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return items;
}

std::expected<Json, StarException>
world_entity_callbacks::container_swap_items(World& world, EntityId entityId, Json const& items,
                                             std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->swap_items(offset, toInsert, true);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return items;
}

std::expected<Json, StarException>
world_entity_callbacks::container_swap_items_no_combine(World& world, EntityId entityId,
                                                        Json const& items, std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->swap_items(offset, toInsert, false);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return items;
}

std::expected<Json, StarException>
world_entity_callbacks::container_item_apply(World& world, EntityId entityId, Json const& items,
                                             std::size_t offset) {
    if (auto container = accessible_container(world, entityId)) {
        auto itemDbResult = world.services().content.get<ItemDatabase>();
        if (!itemDbResult)
            return std::unexpected(std::move(itemDbResult.error()));
        auto itemDb = std::move(*itemDbResult);
        auto toInsertResult = itemDb->from_json(items);
        if (!toInsertResult)
            return std::unexpected(std::move(toInsertResult.error()));
        auto toInsert = std::move(*toInsertResult);
        if (offset < container->container_size()) {
            auto promiseResult = container->swap_items(offset, toInsert, false);
            if (!promiseResult)
                return std::unexpected(std::move(promiseResult.error()));
            auto promise = std::move(*promiseResult);
            auto resResult = promise.result();
            if (!resResult)
                return std::unexpected(std::move(resResult.error()));
            auto res = std::move(*resResult);
            if (res)
                return itemDb->to_json(*res);
        }
    }
    return items;
}

std::expected<std::optional<LuaValue>, StarException> world_entity_callbacks::call_scripted_entity(
    World& world, EntityId entityId, String const& function, LuaVariadic<LuaValue> const& args) {
    auto entity = as<ScriptedEntity>(world.entity(entityId));
    if (!entity || !entity->is_master())
        return std::unexpected(
            StarException::
                format("Entity {} does not exist or is not a local master scripted entity",
                       entityId));
    if (!world.can_interact_with(*entity))
        return {};
    return entity->dispatch_script(function, args);
}

std::expected<RpcPromise<Vec2F>, StarException>
world_entity_callbacks::find_unique_entity(World& world, String const& uniqueId) {
    return world.find_unique_entity(uniqueId);
}

std::expected<RpcPromise<Json>, StarException>
world_entity_callbacks::send_entity_message(World& world, LuaEngine& engine, LuaValue targetId,
                                            String const& message, LuaVariadic<Json> args) {
    auto arguments = JsonArray::from(std::move(args));
    if (std::holds_alternative<LuaString>(targetId)) {
        auto idResult = engine.lua_to<String>(targetId);
        if (!idResult)
            return std::unexpected(std::move(idResult.error()));
        auto id = std::move(*idResult);
        return world.send_script_message(id, message, arguments);
    }
    auto idResult = engine.lua_to<EntityId>(targetId);
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    return world.send_script_message(id, message, arguments);
}

std::expected<std::optional<List<EntityId>>, StarException>
world_entity_callbacks::lounging_entities(World& world, EntityId entityId,
                                          std::optional<std::size_t> anchorIndex) {
    if (auto entity = world.get<LoungeableEntity>(entityId)) {
        auto entitiesResult = entity->entities_lounging_in(anchorIndex.value_or(std::size_t{}));
        if (!entitiesResult)
            return std::unexpected(std::move(entitiesResult.error()));
        auto entities = std::move(*entitiesResult);
        return entities.values();
    }
    return {};
}

std::expected<std::optional<bool>, StarException>
world_entity_callbacks::loungeable_occupied(World& world, EntityId entityId,
                                            std::optional<std::size_t> anchorIndex) {
    auto entity = world.get<LoungeableEntity>(entityId);
    auto anchor = anchorIndex.value_or(std::size_t{});
    if (entity && entity->anchor_count() > anchor) {
        auto entitiesResult = entity->entities_lounging_in(anchor);
        if (!entitiesResult)
            return std::unexpected(std::move(entitiesResult.error()));
        auto entities = std::move(*entitiesResult);
        return !entities.empty();
    }
    return {};
}

std::expected<std::optional<std::size_t>, StarException>
world_entity_callbacks::loungeable_anchor_count(World& world, EntityId entityId) {
    if (auto entity = world.get<LoungeableEntity>(entityId))
        return entity->anchor_count();
    return {};
}

std::expected<bool, StarException>
world_entity_callbacks::is_monster(World& world, EntityId entityId,
                                   std::optional<bool> const& aggressive) {
    if (auto entity = world.get<Monster>(entityId))
        return !aggressive || *aggressive == entity->aggressive();

    return false;
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::monster_type(World& world, EntityId entityId) {
    if (auto monster = world.get<Monster>(entityId))
        return monster->type_name();

    return {};
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::npc_type(World& world, EntityId entityId) {
    if (auto npc = world.get<Npc>(entityId))
        return npc->npc_type();

    return {};
}

std::expected<std::optional<String>, StarException>
world_entity_callbacks::stagehand_type(World& world, EntityId entityId) {
    if (auto stagehand = world.get<Stagehand>(entityId))
        return stagehand->type_name();

    return {};
}

std::expected<bool, StarException>
world_entity_callbacks::is_npc(World& world, EntityId entityId,
                               std::optional<int> const& damageTeam) {
    if (auto entity = world.get<Npc>(entityId)) {
        return !damageTeam || *damageTeam == entity->get_team().team;
    }

    return false;
}

std::expected<float, StarException>
world_environment_callbacks::light_level(World& world, Vec2F const& position) {
    return world.light_level(position);
}

std::expected<float, StarException> world_environment_callbacks::wind_level(World& world,
                                                                            Vec2F const& position) {
    return world.wind_level(position);
}

std::expected<bool, StarException> world_environment_callbacks::breathable(World& world,
                                                                           Vec2F const& position) {
    return world.breathable(position);
}

std::expected<bool, StarException> world_environment_callbacks::underground(World& world,
                                                                            Vec2F const& position) {
    return world.is_underground(position);
}

std::expected<LuaValue, StarException>
world_environment_callbacks::material(World& world, LuaEngine& engine, Vec2F const& position,
                                      String const& layerName) {
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(
            StarException(Star::format("Unsupported material layer {}", layerName)));
    }

    auto materialId = world.material(Vec2I::floor(position), layer);
    if (materialId == NULL_MATERIAL_ID) {
        return LUA_NIL;
    } else if (materialId == EMPTY_MATERIAL_ID) {
        return false;
    } else {
        auto materials = world.services().content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto name = (*materials)->material_name(materialId);
        if (!name)
            return std::unexpected(std::move(name.error()));
        return engine.create_string(*name);
    }
}

std::expected<LuaValue, StarException> world_environment_callbacks::mod(World& world,
                                                                        LuaEngine& engine,
                                                                        Vec2F const& position,
                                                                        String const& layerName) {
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(StarException(Star::format("Unsupported mod layer {}", layerName)));
    }

    auto modId = world.mod(Vec2I::floor(position), layer);
    if (is_real_mod(modId)) {
        auto materials = world.services().content.get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto name = (*materials)->mod_name(modId);
        if (!name)
            return std::unexpected(std::move(name.error()));
        return engine.create_string(name->get());
    }

    return LUA_NIL;
}

std::expected<float, StarException>
world_environment_callbacks::material_hue_shift(World& world, Vec2F const& position,
                                                String const& layerName) {
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(
            StarException(Star::format("Unsupported material layer {}", layerName)));
    }

    return world.material_hue_shift(Vec2I::floor(position), layer);
}

std::expected<float, StarException>
world_environment_callbacks::mod_hue_shift(World& world, Vec2F const& position,
                                           String const& layerName) {
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(
            StarException(Star::format("Unsupported material layer {}", layerName)));
    }

    return world.mod_hue_shift(Vec2I::floor(position), layer);
}

std::expected<MaterialColorVariant, StarException>
world_environment_callbacks::material_color(World& world, Vec2F const& position,
                                            String const& layerName) {
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(
            StarException(Star::format("Unsupported material layer {}", layerName)));
    }

    return world.color_variant(Vec2I::floor(position), layer);
}

std::expected<void, StarException> world_environment_callbacks::set_material_color(
    World& world, Vec2F const& position, String const& layerName, MaterialColorVariant color) {
    if (!can_build(world))
        return {};
    TileLayer layer;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(
            StarException(Star::format("Unsupported material layer {}", layerName)));
    }

    if (auto operation =
            world.modify_tile(Vec2I::floor(position),
                              PlaceMaterialColor{.layer = layer, .color = color}, true);
        !operation)
        return std::unexpected(std::move(operation.error()));
    return {};
}

std::expected<bool, StarException>
world_environment_callbacks::damage_tiles(World& world, List<Vec2I> const& arg1, String const& arg2,
                                          Vec2F const& arg3, String const& arg4, float arg5,
                                          std::optional<unsigned> const& arg6,
                                          std::optional<EntityId> sourceEntity) {
    List<Vec2I> const& tilePositions = arg1;

    TileLayer layer;
    auto layerName = arg2;
    if (layerName == "foreground") {
        layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        layer = TileLayer::Background;
    } else {
        return std::unexpected(StarException(Star::format("Unsupported tile layer {}", layerName)));
    }

    unsigned harvestLevel = 999;
    if (arg6)
        harvestLevel = *arg6;

    auto damageTypeResult = enum_value<TILE_DAMAGE_TYPE_NAMES>(arg4);
    if (!damageTypeResult)
        return std::unexpected(std::move(damageTypeResult.error()));
    auto damageType = *damageTypeResult;
    auto tileDamage = TileDamage(damageType, arg5, harvestLevel);
    auto resResult = world.damage_tiles(tilePositions, layer, arg3, tileDamage, sourceEntity);
    if (!resResult)
        return std::unexpected(std::move(resResult.error()));
    auto res = std::move(*resResult);
    return res != TileDamageResult::None;
}

std::expected<bool, StarException> world_environment_callbacks::damage_tile_area(
    World& world, Vec2F center, float radius, String layer, Vec2F sourcePosition, String damageType,
    float damage, std::optional<unsigned> const& harvestLevel,
    std::optional<EntityId> sourceEntity) {
    if (!can_build(world))
        return false;
    auto tiles = tile_area_brush(radius, center, false);
    return damage_tiles(world, tiles, layer, sourcePosition, damageType, damage, harvestLevel,
                        sourceEntity);
}

std::expected<bool, StarException>
world_environment_callbacks::place_material(World& world, Vec2I const& arg1, String const& arg2,
                                            String const& arg3, std::optional<int> const& arg4,
                                            bool arg5) {
    if (!can_build(world))
        return false;
    auto tilePosition = arg1;

    PlaceMaterial placeMaterial;

    std::string layerName = arg2.utf8();
    auto split = layerName.find_first_of('+');
    if (split != npos) {
        auto overrideName = layerName.substr(split + 1);
        layerName = layerName.substr(0, split);
        if (overrideName == "empty" || overrideName == "none")
            placeMaterial.collisionOverride = TileCollisionOverride::Empty;
        else if (overrideName == "block")
            placeMaterial.collisionOverride = TileCollisionOverride::Block;
        else if (overrideName == "platform")
            placeMaterial.collisionOverride = TileCollisionOverride::Platform;
        else
            return std::unexpected(
                StarException(Star::format("Unsupported collision override {}", overrideName)));
    }

    if (layerName == "foreground")
        placeMaterial.layer = TileLayer::Foreground;
    else if (layerName == "background")
        placeMaterial.layer = TileLayer::Background;
    else
        return std::unexpected(StarException(Star::format("Unsupported tile layer {}", layerName)));

    auto const& materialName = arg3;
    auto materials = world.services().content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    if (!(*materials)->is_material_name(materialName))
        return std::unexpected(
            StarException(Star::format("Unknown material name {}", materialName)));
    auto materialId = (*materials)->material_id(materialName);
    if (!materialId)
        return std::unexpected(std::move(materialId.error()));
    placeMaterial.material = *materialId;

    if (arg4)
        placeMaterial.materialHueShift = static_cast<MaterialHue>(*arg4);

    bool allowOverlap = arg5;

    return world.modify_tile(tilePosition, placeMaterial, allowOverlap);
}

std::expected<bool, StarException> world_environment_callbacks::replace_materials(
    World& world, List<Vec2I> const& tilePositions, String const& layer, String const& materialName,
    std::optional<int> const& hueShift, bool enableDrops) {
    PlaceMaterial placeMaterial;

    std::string layerName = layer.utf8();
    auto split = layerName.find_first_of('+');
    if (split != npos) {
        auto overrideName = layerName.substr(split + 1);
        layerName = layerName.substr(0, split);
        if (overrideName == "empty" || overrideName == "none")
            placeMaterial.collisionOverride = TileCollisionOverride::Empty;
        else if (overrideName == "block")
            placeMaterial.collisionOverride = TileCollisionOverride::Block;
        else if (overrideName == "platform")
            placeMaterial.collisionOverride = TileCollisionOverride::Platform;
        else
            return std::unexpected(
                StarException(Star::format("Unsupported collision override {}", overrideName)));
    }

    if (layerName == "foreground")
        placeMaterial.layer = TileLayer::Foreground;
    else if (layerName == "background")
        placeMaterial.layer = TileLayer::Background;
    else
        return std::unexpected(StarException(Star::format("Unsupported tile layer {}", layerName)));

    auto materials = world.services().content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    if (!(*materials)->is_material_name(materialName))
        return std::unexpected(
            StarException(Star::format("Unknown material name {}", materialName)));
    auto materialId = (*materials)->material_id(materialName);
    if (!materialId)
        return std::unexpected(std::move(materialId.error()));
    placeMaterial.material = *materialId;

    if (hueShift)
        placeMaterial.materialHueShift = static_cast<MaterialHue>(*hueShift);

    TileModificationList modifications;
    for (auto pos : tilePositions) {
        auto connectableResult = world.is_tile_connectable(pos, placeMaterial.layer, true);
        if (!connectableResult)
            return std::unexpected(std::move(connectableResult.error()));
        auto connectable = std::move(*connectableResult);
        if (!connectable)
            continue;
        modifications.emplace_back(pos, placeMaterial);
    }

    if (modifications.empty())
        return true;

    TileDamage damage;
    if (enableDrops) {
        damage.amount = 1.0f;
        damage.harvestLevel = 999;
    } else {
        damage.amount = -1.0f;
    }

    auto failedResult = world.replace_tiles(modifications, damage);
    if (!failedResult)
        return std::unexpected(std::move(failedResult.error()));
    auto failed = std::move(*failedResult);
    return failed.empty();
}

std::expected<bool, StarException> world_environment_callbacks::replace_material_area(
    World& world, Vec2F center, float radius, String const& layer, String const& materialName,
    std::optional<int> const& hueShift, bool enableDrops) {
    if (!can_build(world))
        return false;
    auto tiles = tile_area_brush(radius, center, false);
    return replace_materials(world, tiles, layer, materialName, hueShift, enableDrops);
}

std::expected<bool, StarException>
world_environment_callbacks::place_mod(World& world, Vec2I const& arg1, String const& arg2,
                                       String const& arg3, std::optional<int> const& arg4,
                                       bool arg5) {
    if (!can_build(world))
        return false;
    auto tilePosition = arg1;

    PlaceMod placeMod;

    auto layerName = arg2;
    if (layerName == "foreground") {
        placeMod.layer = TileLayer::Foreground;
    } else if (layerName == "background") {
        placeMod.layer = TileLayer::Background;
    } else {
        return std::unexpected(StarException(Star::format("Unsupported tile layer {}", layerName)));
    }

    auto const& modName = arg3;
    auto materials = world.services().content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    if (!(*materials)->is_mod_name(modName))
        return std::unexpected(StarException(Star::format("Unknown mod name {}", modName)));
    auto modId = (*materials)->mod_id(modName);
    if (!modId)
        return std::unexpected(std::move(modId.error()));
    placeMod.mod = *modId;

    if (arg4)
        placeMod.modHueShift = static_cast<MaterialHue>(*arg4);

    bool allowOverlap = arg5;

    return world.modify_tile(tilePosition, placeMod, allowOverlap);
}
}}  // namespace Star::lua_bindings
