module;
import star.system_world;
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
import star.game_types;
import star.liquid_types;
import star.material_types;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.lua;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.set;
import star.string;
import star.color;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.periodic_function;
import star.audio;
import star.map;
import star.image;

import star.lua_root;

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
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.collision_block;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.lua_game_converters;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.content_runtime;
import star.root;
import star.mod_storage;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.entity_rendering_types;
import star.lounging_entities;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.effect_emitter;
import star.npc;
import star.entity_rendering;
import star.aggressive_entity;
import star.monster_database;
import star.monster;
import star.dungeon_generator;
import star.image_lua_bindings;

module star.root_lua_bindings;
import star.stored_functions;
import star.treasure;
import star.name_generator;
import star.projectile_database;
import star.liquids_database;
import star.behavior_database;
import star.species_database;
import star.tech_database;
import star.collection_database;
import star.damage_database;
import star.status_effect_database;
import star.quest_template_database;
import star.tenant_database;
import star.versioning_database;
import star.npc_database;
import star.image_metadata_database;
import star.biome_database;
import star.material_database;

namespace Star::lua_bindings { namespace root_callbacks {
[[nodiscard]] std::expected<String, StarException> asset_data(Root& root, String const& path,
                                                              std::optional<bool> allowRemote);
[[nodiscard]] std::expected<Image, StarException> asset_image(Root& root, String const& path);
[[nodiscard]] std::expected<Json, StarException> asset_frames(Root& root, String const& path);
[[nodiscard]] std::expected<Json, StarException> asset_json(Root& root, String const& path);
[[nodiscard]] std::expected<Json, StarException>
make_current_versioned_json(Root& root, String const& identifier, Json const& content);
[[nodiscard]] std::expected<Json, StarException>
load_versioned_json(Root& root,
                    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
                    Json const& versionedJson, String const& expectedIdentifier);
[[nodiscard]] std::expected<double, StarException> eval_function(Root& root, String const& name,
                                                                 double input);
[[nodiscard]] std::expected<double, StarException> eval_function_2d(Root& root, String const& name,
                                                                    double x, double y);
[[nodiscard]] std::expected<Vec2U, StarException> image_size(Root& root, String const& arg1);
[[nodiscard]] std::expected<List<Vec2I>, StarException>
image_spaces(Root& root, String const& arg1, Vec2F const& arg2, float arg3, bool arg4);
[[nodiscard]] std::expected<RectU, StarException> non_empty_region(Root& root, String const& arg1);
[[nodiscard]] std::expected<Json, StarException> npc_config(Root& root, String const& arg1);
[[nodiscard]] std::expected<float, StarException> projectile_gravity_multiplier(Root& root,
                                                                                String const& arg1);
[[nodiscard]] std::expected<Json, StarException> projectile_config(Root& root, String const& arg1);
[[nodiscard]] std::expected<JsonArray, StarException> recipes_for_item(ItemDatabase const& database,
                                                                       String const& arg1);
[[nodiscard]] std::expected<JsonArray, StarException> all_recipes(ItemDatabase const& database,
                                                                  std::optional<StringSet> filter);
[[nodiscard]] std::expected<String, StarException> item_type(ItemDatabase const& database,
                                                             String const& itemName);
[[nodiscard]] std::expected<Json, StarException> item_tags(ItemDatabase const& database,
                                                           String const& itemName);
[[nodiscard]] std::expected<bool, StarException>
item_has_tag(ItemDatabase const& database, String const& itemName, String const& itemTag);
[[nodiscard]] std::expected<Json, StarException>
item_config(ItemDatabase const& database, Json const& descriptor, std::optional<float> const& level,
            std::optional<std::uint64_t> const& seed);
[[nodiscard]] std::expected<Json, StarException>
create_item(ItemDatabase const& database, Json const& descriptor, std::optional<float> const& level,
            std::optional<std::uint64_t> const& seed);
[[nodiscard]] std::expected<Json, StarException> tenant_config(Root& root,
                                                               String const& tenantName);
[[nodiscard]] std::expected<JsonArray, StarException>
get_matching_tenants(Root& root, StringMap<unsigned> const& colonyTags);
[[nodiscard]] std::expected<Json, StarException> liquid_status_effects(Root& root,
                                                                       LiquidId liquidId);
[[nodiscard]] std::expected<String, StarException>
generate_name(Root& root, String const& rulesAsset, std::optional<std::uint64_t> seed);
[[nodiscard]] std::expected<Json, StarException> quest_config(Root& root, String const& templateId);
[[nodiscard]] std::expected<JsonArray, StarException>
npc_portrait(Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
             String const& portraitMode, String const& species, String const& typeName, float level,
             std::optional<std::uint64_t> seed, std::optional<JsonObject> const& parameters);
[[nodiscard]] std::expected<Json, StarException>
npc_variant(Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
            String const& species, String const& typeName, float level,
            std::optional<std::uint64_t> seed, std::optional<JsonObject> const& parameters);
[[nodiscard]] std::expected<JsonArray, StarException>
monster_portrait(Root& root, String const& typeName, std::optional<JsonObject> const& parameters);
[[nodiscard]] std::expected<bool, StarException> is_treasure_pool(Root& root, String const& pool);
[[nodiscard]] std::expected<JsonArray, StarException>
create_treasure(Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
                String const& pool, float level, std::optional<std::uint64_t> seed);
enum class MaterialSound { Mining, Footstep };
[[nodiscard]] std::expected<std::optional<String>, StarException>
material_sound(Root& root, String const& materialName, std::optional<String> const& modName,
               MaterialSound kind);
}}  // namespace Star::lua_bindings::root_callbacks

namespace Star {

enum VariantTerrainLayer { Background, Platform, Foreground };
auto const VARIANT_TERRAIN_LAYER_NAMES = EnumMap<VariantTerrainLayer>::create({
    {VariantTerrainLayer::Background, "Background"},
    {VariantTerrainLayer::Platform, "Platform"},
    {VariantTerrainLayer::Foreground, "Foreground"},
});

// The held generation supplies both named and implicit provider attribution.
static std::expected<std::reference_wrapper<String const>, StarException>
resolve_mod_storage_id(Root& root, LuaEngine& engine, std::optional<String> const& modName) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (modName) {
        if (auto sourcePath = (*assets)->asset_source_path_for_name(*modName))
            return root.mod_storage_id(**assets, sourcePath->get());
        return std::unexpected(
            StarException(Star::format("Mod storage: no loaded mod is named '{}'", *modName)));
    }

    auto source = engine.script_source();
    if (!source)
        return std::unexpected(StarException("Mod storage requires a calling Lua script"));
    String chunk = std::move(*source);
    if (chunk.utf8().starts_with('@') || chunk.utf8().starts_with('=')) {
        auto path = chunk.substr(1);
        if (!path)
            return std::unexpected(std::move(path.error()));
        chunk = std::move(*path);
    }
    if (!chunk.utf8().starts_with('/'))
        return std::unexpected(
            StarException("Mod storage is only available to scripts loaded from assets"));
    auto descriptor = (*assets)->asset_descriptor(chunk);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    if (!*descriptor)
        return std::unexpected(
            StarException("Mod storage is only available to scripts loaded from assets"));
    auto sourcePath = (*assets)->asset_source_path((*descriptor)->source);
    if (!sourcePath)
        return std::unexpected(
            StarException("Mod storage could not find the asset source of this script"));
    return root.mod_storage_id(**assets, *sourcePath);
}

enum class StorageAccess { Read, Write };

template <StorageAccess access, auto operation, typename... Args>
requires std::invocable<decltype(operation), ModStorage&, String const&, Args...>
static auto mod_storage_callback(Root& root) {
    return [&root](LuaEngine& engine, Args... args, std::optional<String> const& modName)
               -> std::invoke_result_t<decltype(operation), ModStorage&, String const&, Args...> {
        if constexpr (access == StorageAccess::Write) {
            if (root.content().validating())
                return std::unexpected(
                    LuaException("Cannot write mod storage during content validation"));
        }
        return resolve_mod_storage_id(root, engine, modName)
            .and_then([&](std::reference_wrapper<String const> id) {
                return root.mod_storage().and_then([&](std::reference_wrapper<ModStorage> storage) {
                    return std::invoke(operation, storage.get(), id.get(),
                                       std::forward<Args>(args)...);
                });
            });
    };
}

std::expected<LuaCallbacks, StarException> lua_bindings::make_root_callbacks(
    Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) {
    LuaCallbacks callbacks;

    // Builders borrow their ready catalog. Regular calls retain the current
    // shared generation catalog until invocation completes, without freezing it.
    auto itemCallback = [&root, itemCatalog]<typename Result, typename... Args>(
                            Result (*callback)(ItemDatabase const&, Args...)) {
        return [&root, itemCatalog, callback](Args... args) -> Result {
            if (itemCatalog)
                return callback(itemCatalog->get(), std::forward<Args>(args)...);
            auto databaseOwner = root.item_database();
            if (!databaseOwner)
                return std::unexpected(std::move(databaseOwner.error()));
            return callback(**databaseOwner, std::forward<Args>(args)...);
        };
    };

    if (auto r =
            callbacks.register_callback("getModStorage",
                                        mod_storage_callback<StorageAccess::Read, &ModStorage::get,
                                                             String const&>(root));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setModStorage",
                                        mod_storage_callback<StorageAccess::Write, &ModStorage::set,
                                                             String const&, Json const&>(root));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("modStorageKeys",
                                             mod_storage_callback<StorageAccess::Read,
                                                                  &ModStorage::keys>(root));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("clearModStorage",
                                             mod_storage_callback<StorageAccess::Write,
                                                                  &ModStorage::clear>(root));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("flushModStorage",
                                        [&root]() -> std::expected<void, StarException> {
                                            if (root.content().validating())
                                                return std::unexpected(
                                                    LuaException("Cannot flush mod storage during "
                                                                 "content validation"));
                                            return root.mod_storage().and_then(
                                                [](std::reference_wrapper<ModStorage> storage) {
                                                    return storage.get().flush();
                                                });
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<String, StarException>, String,
                 std::optional<bool>>("assetData",
                                      [&root](String const& path, std::optional<bool> allowRemote) {
                                          return root_callbacks::asset_data(root, path,
                                                                            allowRemote);
                                      });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Image, StarException>,
                 String>("assetImage",
                         [&root](String const& path) {
                             return root_callbacks::asset_image(root, path);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("assetFrames",
                         [&root](String const& path) {
                             return root_callbacks::asset_frames(root, path);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("assetJson",
                         [&root](String const& path) {
                             return root_callbacks::asset_json(root, path);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>, String,
                 Json>("makeCurrentVersionedJson",
                       [&root](String const& identifier, Json const& content) {
                           return root_callbacks::make_current_versioned_json(root, identifier,
                                                                              content);
                       });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>, Json,
                 String>("loadVersionedJson",
                         [&root, itemCatalog](Json const& versionedJson, String const& identifier) {
                             return root_callbacks::load_versioned_json(root, itemCatalog,
                                                                        versionedJson, identifier);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<double, StarException>, String,
                 double>("evalFunction",
                         [&root](String const& name, double input) {
                             return root_callbacks::eval_function(root, name, input);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<double, StarException>, String, double,
                 double>("evalFunction2",
                         [&root](String const& name, double x, double y) {
                             return root_callbacks::eval_function_2d(root, name, x, y);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Vec2U, StarException>,
                 String>("imageSize",
                         [&root](String const& path) {
                             return root_callbacks::image_size(root, path);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<List<Vec2I>, StarException>, String, Vec2F, float,
                 bool>("imageSpaces",
                       [&root](String const& path, Vec2F const& position, float fillLimit,
                               bool flip) {
                           return root_callbacks::image_spaces(root, path, position, fillLimit,
                                                               flip);
                       });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<RectU, StarException>,
                 String>("nonEmptyRegion",
                         [&root](String const& path) {
                             return root_callbacks::non_empty_region(root, path);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("npcConfig",
                         [&root](String const& name) {
                             return root_callbacks::npc_config(root, name);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<float, StarException>,
                 String>("projectileGravityMultiplier",
                         [&root](String const& name) {
                             return root_callbacks::projectile_gravity_multiplier(root, name);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("projectileConfig",
                         [&root](String const& name) {
                             return root_callbacks::projectile_config(root, name);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>,
                 String>("recipesForItem", itemCallback(root_callbacks::recipes_for_item));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>,
                 std::optional<StringSet>>("allRecipes", itemCallback(root_callbacks::all_recipes));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<std::expected<String, StarException>,
                                                            String>("itemType",
                                                                    itemCallback(
                                                                        root_callbacks::item_type));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<std::expected<Json, StarException>,
                                                            String>("itemTags",
                                                                    itemCallback(
                                                                        root_callbacks::item_tags));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback_with_signature<std::expected<bool, StarException>, String,
                                                       String>("itemHasTag",
                                                               itemCallback(
                                                                   root_callbacks::item_has_tag));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>, Json, std::optional<float>,
                 std::optional<std::uint64_t>>("itemConfig",
                                               itemCallback(root_callbacks::item_config));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>, Json, std::optional<float>,
                 std::optional<std::uint64_t>>("createItem",
                                               itemCallback(root_callbacks::create_item));
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("tenantConfig",
                         [&root](String const& name) {
                             return root_callbacks::tenant_config(root, name);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>,
                 StringMap<unsigned>>("getMatchingTenants",
                                      [&root](StringMap<unsigned> const& tags) {
                                          return root_callbacks::get_matching_tenants(root, tags);
                                      });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 LiquidId>("liquidStatusEffects",
                           [&root](LiquidId liquidId) {
                               return root_callbacks::liquid_status_effects(root, liquidId);
                           });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<String, StarException>, String,
                 std::optional<std::uint64_t>>("generateName",
                                               [&root](String const& rules,
                                                       std::optional<std::uint64_t> seed) {
                                                   return root_callbacks::generate_name(root, rules,
                                                                                        seed);
                                               });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<Json, StarException>,
                 String>("questConfig",
                         [&root](String const& name) {
                             return root_callbacks::quest_config(root, name);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>, String, String, String, float,
                 std::optional<std::uint64_t>,
                 std::optional<JsonObject>>("npcPortrait",
                                            [&root,
                                             itemCatalog](String const& mode, String const& species,
                                                          String const& typeName, float level,
                                                          std::optional<std::uint64_t> seed,
                                                          std::optional<JsonObject> const
                                                              & parameters) {
                                                return root_callbacks::npc_portrait(root,
                                                                                    itemCatalog,
                                                                                    mode, species,
                                                                                    typeName, level,
                                                                                    seed,
                                                                                    parameters);
                                            });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback_with_signature<
                std::expected<Json, StarException>, String, String, float,
                std::optional<std::uint64_t>,
                std::optional<JsonObject>>("npcVariant",
                                           [&root, itemCatalog](String const& species,
                                                                String const& typeName, float level,
                                                                std::optional<std::uint64_t> seed,
                                                                std::optional<JsonObject> const
                                                                    & parameters) {
                                               return root_callbacks::npc_variant(root, itemCatalog,
                                                                                  species, typeName,
                                                                                  level, seed,
                                                                                  parameters);
                                           });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>, String,
                 std::optional<JsonObject>>("monsterPortrait",
                                            [&root](String const& typeName,
                                                    std::optional<JsonObject> const& parameters) {
                                                return root_callbacks::monster_portrait(root,
                                                                                        typeName,
                                                                                        parameters);
                                            });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<bool, StarException>,
                 String>("isTreasurePool",
                         [&root](String const& pool) {
                             return root_callbacks::is_treasure_pool(root, pool);
                         });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<JsonArray, StarException>, String, float,
                 std::optional<std::uint64_t>>("createTreasure",
                                               [&root,
                                                itemCatalog](String const& pool, float level,
                                                             std::optional<std::uint64_t> seed) {
                                                   return root_callbacks::
                                                       create_treasure(root, itemCatalog, pool,
                                                                       level, seed);
                                               });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<std::optional<String>, StarException>, String,
                 std::optional<
                     String>>("materialMiningSound",
                              [&root](String const& material, std::optional<String> const& mod) {
                                  return root_callbacks::
                                      material_sound(root, material, mod,
                                                     root_callbacks::MaterialSound::Mining);
                              });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback_with_signature<
                 std::expected<std::optional<String>, StarException>, String,
                 std::optional<
                     String>>("materialFootstepSound",
                              [&root](String const& material, std::optional<String> const& mod) {
                                  return root_callbacks::
                                      material_sound(root, material, mod,
                                                     root_callbacks::MaterialSound::Footstep);
                              });
        !r)
        return std::unexpected(std::move(r.error()));

    auto getVariant = [](unsigned x, unsigned y, bool isMatMod, VariantTerrainLayer layer,
                         unsigned variants) -> unsigned {
        XXHash32 state(2938728349);
        state.push(std::span<char const>(reinterpret_cast<char const*>(&x), sizeof(x)));
        state.push(std::span<char const>(reinterpret_cast<char const*>(&y), sizeof(y)));
        state.push(std::span<char const>(reinterpret_cast<char const*>(&layer), sizeof(layer)));
        if (isMatMod)
            state.push(std::span<char const>("mod", 3));
        else
            state.push(std::span<char const>("main", 4));
        return state.digest() % variants;
    };

    if (auto r = callbacks.register_callback("materialVariant",
                                             [getVariant](Vec2U const& tilePosition,
                                                          String const& layer, unsigned variants)
                                                 -> std::expected<unsigned, StarException> {
                                                 if (!VARIANT_TERRAIN_LAYER_NAMES)
                                                     return std::unexpected(
                                                         VARIANT_TERRAIN_LAYER_NAMES.error());
                                                 auto terrainLayer =
                                                     VARIANT_TERRAIN_LAYER_NAMES->get_left(layer);
                                                 if (!terrainLayer)
                                                     return std::unexpected(
                                                         std::move(terrainLayer.error()));
                                                 return getVariant(tilePosition.x(),
                                                                   tilePosition.y(), false,
                                                                   terrainLayer->get(), variants);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r = callbacks.register_callback("modVariant",
                                             [getVariant](Vec2U const& tilePosition,
                                                          String const& layer, unsigned variants)
                                                 -> std::expected<unsigned, StarException> {
                                                 if (!VARIANT_TERRAIN_LAYER_NAMES)
                                                     return std::unexpected(
                                                         VARIANT_TERRAIN_LAYER_NAMES.error());
                                                 auto terrainLayer =
                                                     VARIANT_TERRAIN_LAYER_NAMES->get_left(layer);
                                                 if (!terrainLayer)
                                                     return std::unexpected(
                                                         std::move(terrainLayer.error()));
                                                 return getVariant(tilePosition.x(),
                                                                   tilePosition.y(), true,
                                                                   terrainLayer->get(), variants);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("assetsByExtension",
                                        [&root](String const& extension)
                                            -> std::expected<StringList, StarException> {
                                            auto assets = root.assets();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            auto paths = (*assets)->scan_extension(extension);
                                            if (!paths)
                                                return std::unexpected(std::move(paths.error()));
                                            StringList result;
                                            result.reserve(paths->get().size());
                                            for (auto const& path : paths->get())
                                                result.push_back(path.string());
                                            return result;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("assetsScan",
                                        [&root](std::optional<String> const& a,
                                                std::optional<String> const& b)
                                            -> std::expected<StringList, StarException> {
                                            auto assets = root.assets();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            return b ? (*assets)->scan(a.value_or(String{}), *b)
                                                     : (*assets)->scan(a.value_or(String{}));
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("assetOrigin",
                                        [&root](String const& path)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto assets = root.assets();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            auto descriptor = (*assets)->asset_descriptor(path);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            if (*descriptor)
                                                return (*assets)->asset_source_path(
                                                    (*descriptor)->source);
                                            return std::nullopt;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks
                .register_callback("assetPatches",
                                   [&root](LuaEngine& engine, String const& path)
                                       -> std::expected<std::optional<LuaTable>, StarException> {
                                       auto assets = root.assets();
                                       if (!assets)
                                           return std::unexpected(std::move(assets.error()));
                                       auto descriptor = (*assets)->asset_descriptor(path);
                                       if (!descriptor)
                                           return std::unexpected(std::move(descriptor.error()));
                                       if (*descriptor) {
                                           auto& patches = (*descriptor)->patchSources;
                                           auto table = engine.create_table(patches.size(), 0);
                                           if (!table)
                                               return std::unexpected(std::move(table.error()));
                                           for (std::size_t i = 0; i != patches.size(); ++i) {
                                               auto& patch = patches[i];
                                               auto patchTable = engine.create_table(2, 0);
                                               if (!patchTable)
                                                   return std::unexpected(
                                                       std::move(patchTable.error()));
                                               if (auto sourcePath =
                                                       (*assets)->asset_source_path(patch.second)) {
                                                   auto set = patchTable->set(1, *sourcePath);
                                                   if (!set)
                                                       return std::unexpected(
                                                           std::move(set.error()));
                                               }
                                               auto setPath = patchTable->set(2, patch.first);
                                               if (!setPath)
                                                   return std::unexpected(
                                                       std::move(setPath.error()));
                                               auto setPatch = table->set(i + 1, *patchTable);
                                               if (!setPatch)
                                                   return std::unexpected(
                                                       std::move(setPatch.error()));
                                           }
                                           return std::move(*table);
                                       }
                                       return std::nullopt;
                                   });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks
                .register_callback("assetSourcePaths",
                                   [&root](LuaEngine& engine, std::optional<bool> withMetadata)
                                       -> std::expected<LuaTable, StarException> {
                                       auto assets = root.assets();
                                       if (!assets)
                                           return std::unexpected(std::move(assets.error()));
                                       auto assetSources = (*assets)->asset_sources();
                                       auto table = engine.create_table(assetSources.size(), 0);
                                       if (!table)
                                           return std::unexpected(std::move(table.error()));
                                       if (withMetadata.value_or(false)) {
                                           for (auto& assetSource : assetSources) {
                                               auto metadata =
                                                   (*assets)->asset_source_metadata(assetSource);
                                               if (!metadata)
                                                   return std::unexpected(
                                                       std::move(metadata.error()));
                                               auto set = table->set(assetSource, *metadata);
                                               if (!set)
                                                   return std::unexpected(std::move(set.error()));
                                           }
                                       } else {
                                           std::size_t i = 0;
                                           for (auto& assetSource : assetSources) {
                                               auto set = table->set(++i, assetSource);
                                               if (!set)
                                                   return std::unexpected(std::move(set.error()));
                                           }
                                       }
                                       return table;
                                   });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("assetSourceMetadata",
                                        [&root](String const& assetSourcePath)
                                            -> std::expected<JsonObject, StarException> {
                                            auto assets = root.assets();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            return (*assets)->asset_source_metadata(
                                                assetSourcePath);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("itemFile",
                                        [&root, itemCatalog](String const& itemName)
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (itemCatalog)
                                                return itemCatalog->get().item_file(itemName);
                                            auto database = root.item_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->item_file(itemName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    auto assetConfig = [&root](std::variant<MaterialId, String> const& nameOrId,
                               bool isMod) -> std::expected<Json, StarException> {
        auto database = root.material_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        MaterialId id;
        if (std::holds_alternative<String>(nameOrId)) {
            auto const& name = std::get<String>(nameOrId);
            auto resolved = isMod ? (*database)->mod_id(name) : (*database)->material_id(name);
            if (!resolved)
                return std::unexpected(std::move(resolved.error()));
            id = *resolved;
        } else {
            id = std::get<MaterialId>(nameOrId);
        }
        auto asset = isMod ? (*database)->mod_asset(id) : (*database)->material_asset(id);
        if (!asset)
            return std::unexpected(std::move(asset.error()));
        if (!*asset)
            return Json();
        auto const& entry = (*asset)->get();
        return JsonObject{{"path", entry.path}, {"config", entry.config}};
    };
    if (auto r = callbacks.register_callback("materialConfig",
                                             [assetConfig](
                                                 std::variant<MaterialId, String> const& nameOrId) {
                                                 return assetConfig(nameOrId, false);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("modConfig",
                                        [assetConfig](std::variant<ModId, String> const& nameOrId) {
                                            return assetConfig(nameOrId, true);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("liquidConfig",
                                        [&root](LuaEngine& engine, LuaValue nameOrId)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.liquids_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            LiquidId liquidId;
                                            auto id = engine.lua_maybe_to<LiquidId>(nameOrId);
                                            if (!id)
                                                return std::unexpected(std::move(id.error()));
                                            if (*id) {
                                                liquidId = **id;
                                            } else {
                                                auto name = engine.lua_maybe_to<String>(nameOrId);
                                                if (!name)
                                                    return std::unexpected(std::move(name.error()));
                                                if (!*name)
                                                    return Json();
                                                auto namedId = (*database)->liquid_id(**name);
                                                if (!namedId)
                                                    return std::unexpected(
                                                        std::move(namedId.error()));
                                                liquidId = *namedId;
                                            }
                                            auto settings = (*database)->liquid_settings(liquidId);
                                            if (!settings)
                                                return Json();
                                            auto const& liquid = settings->get();
                                            return JsonObject{{"path", liquid.path},
                                                              {"config", liquid.config}};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("liquidName",
                                        [&root](LiquidId liquidId)
                                            -> std::expected<String, StarException> {
                                            auto database = root.liquids_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->liquid_name(liquidId);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("liquidId",
                                        [&root](String const& liquidName)
                                            -> std::expected<LiquidId, StarException> {
                                            auto database = root.liquids_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->liquid_id(liquidName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("monsterSkillParameter",
                                        [&root](String const& skillName,
                                                String const& configParameterName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.monster_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)
                                                ->skill_config_parameter(skillName,
                                                                         configParameterName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("monsterParameters",
                                        [&root](String const& monsterType,
                                                std::optional<std::uint64_t> seed)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.monster_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto variant =
                                                (*database)->monster_variant(monsterType,
                                                                             seed.value_or(0));
                                            if (!variant)
                                                return std::unexpected(std::move(variant.error()));
                                            return std::move(variant->parameters);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks
                .register_callback("monsterMovementSettings",
                                   [&root](String const& monsterType,
                                           std::optional<std::uint64_t> seed)
                                       -> std::expected<ActorMovementParameters, StarException> {
                                       auto database = root.monster_database();
                                       if (!database)
                                           return std::unexpected(std::move(database.error()));
                                       auto variant =
                                           (*database)->monster_variant(monsterType,
                                                                        seed.value_or(0));
                                       if (!variant)
                                           return std::unexpected(std::move(variant.error()));
                                       return std::move(variant->movementSettings);
                                   });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("createBiome",
                                        [&root](String const& biomeName, std::uint64_t seed,
                                                float verticalMidPoint, float threatLevel)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.biome_database();
                                            if (!database) {
                                                if (database.error().is<BiomeException>())
                                                    return Json();
                                                return std::unexpected(std::move(database.error()));
                                            }
                                            auto biome = (*database)->create_biome(biomeName, seed,
                                                                                   verticalMidPoint,
                                                                                   threatLevel);
                                            if (!biome) {
                                                if (biome.error().is<BiomeException>())
                                                    return Json();
                                                return std::unexpected(std::move(biome.error()));
                                            }
                                            auto json = (*biome)->to_json();
                                            if (!json && json.error().is<BiomeException>())
                                                return Json();
                                            return json;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("materialHealth",
                                        [&root](String const& materialName)
                                            -> std::expected<float, StarException> {
                                            auto database = root.material_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto id = (*database)->material_id(materialName);
                                            if (!id)
                                                return std::unexpected(std::move(id.error()));
                                            auto parameters =
                                                (*database)->material_damage_parameters(*id);
                                            if (!parameters)
                                                return std::unexpected(
                                                    std::move(parameters.error()));
                                            return parameters->get().total_health();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("techType",
                                        [&root](String const& techName)
                                            -> std::expected<String, StarException> {
                                            auto database = root.tech_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto tech = (*database)->require_tech(techName);
                                            if (!tech)
                                                return std::unexpected(std::move(tech.error()));
                                            auto name =
                                                enum_name<TECH_TYPE_NAMES>(tech->get().type);
                                            if (!name)
                                                return std::unexpected(std::move(name.error()));
                                            return String(*name);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("hasTech",
                                        [&root](String const& tech)
                                            -> std::expected<bool, StarException> {
                                            auto database = root.tech_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->find_tech(tech).has_value();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("techConfig",
                                        [&root](String const& techName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.tech_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto tech = (*database)->require_tech(techName);
                                            if (!tech)
                                                return std::unexpected(std::move(tech.error()));
                                            return tech->get().parameters;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("treeStemDirectory",
                                        [&root](String const& stemName)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto database = root.plant_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->tree_stem_directory(stemName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("treeFoliageDirectory",
                                        [&root](String const& foliageName)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto database = root.plant_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->tree_foliage_directory(foliageName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("collection",
                                        [&root](String const& collectionName)
                                            -> std::expected<Collection, StarException> {
                                            auto database = root.collection_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->collection(collectionName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("collectables",
                                        [&root,
                                         itemCatalog = itemCatalog](String const& collectionName)
                                            -> std::expected<List<Collectable>, StarException> {
                                            auto database = root.collection_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->collectables(collectionName,
                                                                             itemCatalog);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("elementalResistance",
                                        [&root](String const& damageKindName)
                                            -> std::expected<String, StarException> {
                                            auto database = root.damage_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto kind = (*database)->damage_kind(damageKindName);
                                            if (!kind)
                                                return std::unexpected(std::move(kind.error()));
                                            return kind->get().elementalType.get().resistanceStat;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("elementalType",
                                        [&root](String const& damageKindName)
                                            -> std::expected<String, StarException> {
                                            auto database = root.damage_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto kind = (*database)->damage_kind(damageKindName);
                                            if (!kind)
                                                return std::unexpected(std::move(kind.error()));
                                            return kind->get().elementalType.get().name;
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("dungeonMetadata",
                                        [&root](String const& name)
                                            -> std::expected<JsonObject, StarException> {
                                            auto database = root.dungeon_definitions();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->get_metadata(name);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("systemObjectTypeConfig",
                                        [&root](String const& name)
                                            -> std::expected<Json, StarException> {
                                            return SystemWorld::system_object_type_config(root,
                                                                                          name);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("itemDescriptorsMatch",
                                        [](Json const& descriptor1, Json const& descriptor2,
                                           std::optional<bool> exactMatch)
                                            -> std::expected<bool, StarException> {
                                            auto first = ItemDescriptor::create(descriptor1);
                                            if (!first)
                                                return std::unexpected(std::move(first.error()));
                                            auto second = ItemDescriptor::create(descriptor2);
                                            if (!second)
                                                return std::unexpected(std::move(second.error()));
                                            return first->matches(*second,
                                                                  exactMatch.value_or(false));
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r = callbacks.register_callback("getConfiguration",
                                             [&root](String const& key)
                                                 -> std::expected<Json, StarException> {
                                                 if (key == "title")
                                                     return std::unexpected(StarException(
                                                         Star::format("Cannot get {}", key)));
                                                 auto configuration = root.configuration();
                                                 if (!configuration)
                                                     return std::unexpected(
                                                         std::move(configuration.error()));
                                                 return (*configuration)->get(key);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r = callbacks.register_callback("setConfiguration",
                                             [&root](String const& key, Json const& value)
                                                 -> std::expected<void, StarException> {
                                                 if (root.content().validating())
                                                     return std::unexpected(
                                                         LuaException("Cannot write configuration "
                                                                      "during content validation"));
                                                 if (key == "safeScripts" || key == "safe")
                                                     return std::unexpected(StarException(
                                                         Star::format("Cannot set {}", key)));
                                                 auto configuration = root.configuration();
                                                 if (!configuration)
                                                     return std::unexpected(
                                                         std::move(configuration.error()));
                                                 return (*configuration)->set(key, value);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("getConfigurationPath",
                                        [&root](String const& path)
                                            -> std::expected<Json, StarException> {
                                            if (path.empty())
                                                return std::unexpected(ConfigurationException(
                                                    Star::format("cannot get {}", path)));
                                            auto title = path.starts_with("title");
                                            if (!title)
                                                return std::unexpected(std::move(title.error()));
                                            if (*title)
                                                return std::unexpected(ConfigurationException(
                                                    Star::format("cannot get {}", path)));
                                            auto configuration = root.configuration();
                                            if (!configuration)
                                                return std::unexpected(
                                                    std::move(configuration.error()));
                                            return (*configuration)->get_path(path);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("setConfigurationPath",
                                        [&root](String const& path, Json const& value)
                                            -> std::expected<void, StarException> {
                                            if (root.content().validating())
                                                return std::unexpected(
                                                    LuaException("Cannot write configuration "
                                                                 "during content validation"));
                                            if (path.empty())
                                                return std::unexpected(ConfigurationException(
                                                    Star::format("cannot set {}", path)));
                                            auto safeScripts = path.starts_with("safeScripts");
                                            if (!safeScripts)
                                                return std::unexpected(
                                                    std::move(safeScripts.error()));
                                            if (*safeScripts)
                                                return std::unexpected(ConfigurationException(
                                                    Star::format("cannot set {}", path)));
                                            auto parts = path.split_any("[].");
                                            if (!parts)
                                                return std::unexpected(std::move(parts.error()));
                                            if (!parts->empty() && (*parts)[0] == "safe")
                                                return std::unexpected(ConfigurationException(
                                                    Star::format("cannot set {}", path)));
                                            auto configuration = root.configuration();
                                            if (!configuration)
                                                return std::unexpected(
                                                    std::move(configuration.error()));
                                            return (*configuration)->set_path(path, value);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("speciesConfig",
                                        [&root](String const& species)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.species_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto definition = (*database)->species(species);
                                            if (!definition)
                                                return std::unexpected(
                                                    std::move(definition.error()));
                                            return (*definition)->config();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks
                .register_callback("generateHumanoidIdentity",
                                   [&root, itemCatalog](String const& species,
                                                        std::optional<std::uint64_t> seed,
                                                        std::optional<String> gender)
                                       -> std::expected<
                                           LuaTupleReturn<Json, JsonObject, JsonObject>,
                                           StarException> {
                                       auto database = root.species_database();
                                       if (!database)
                                           return std::unexpected(std::move(database.error()));
                                       std::optional<Gender> parsedGender;
                                       if (gender) {
                                           auto parsed = enum_value<GENDER_NAMES>(*gender);
                                           if (!parsed)
                                               return std::unexpected(std::move(parsed.error()));
                                           parsedGender = *parsed;
                                       }
                                       auto result =
                                           (*database)
                                               ->generate_humanoid(species,
                                                                   seed ? *seed
                                                                        : root.random().next_u64(),
                                                                   parsedGender, itemCatalog);
                                       if (!result)
                                           return std::unexpected(std::move(result.error()));
                                       auto identity = result->identity.to_json();
                                       if (!identity)
                                           return std::unexpected(std::move(identity.error()));
                                       return LuaTupleReturn<
                                           Json, JsonObject,
                                           JsonObject>{std::move(*identity),
                                                       std::move(result->humanoidParameters),
                                                       std::move(result->armor)};
                                   });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.copy_callback("generateHumanoidIdentity", "generateHumanoid"); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks
                .register_callback("createHumanoid",
                                   [&root,
                                    itemCatalog](String name, String const& speciesChoice,
                                                 std::size_t genderChoice,
                                                 std::size_t bodyColorChoice, std::size_t alty,
                                                 std::size_t hairChoice, std::size_t heady,
                                                 std::size_t shirtChoice, std::size_t shirtColor,
                                                 std::size_t pantsChoice, std::size_t pantsColor,
                                                 std::size_t personality, LuaVariadic<LuaValue> ext)
                                       -> std::expected<
                                           LuaTupleReturn<Json, JsonObject, JsonObject>,
                                           StarException> {
                                       auto database = root.species_database();
                                       if (!database)
                                           return std::unexpected(std::move(database.error()));
                                       auto result =
                                           (*database)->create_humanoid(std::move(name),
                                                                        speciesChoice, genderChoice,
                                                                        bodyColorChoice, alty,
                                                                        hairChoice, heady,
                                                                        shirtChoice, shirtColor,
                                                                        pantsChoice, pantsColor,
                                                                        personality, ext,
                                                                        itemCatalog);
                                       if (!result)
                                           return std::unexpected(std::move(result.error()));
                                       auto identity = result->identity.to_json();
                                       if (!identity)
                                           return std::unexpected(std::move(identity.error()));
                                       return LuaTupleReturn<
                                           Json, JsonObject,
                                           JsonObject>{std::move(*identity),
                                                       std::move(result->humanoidParameters),
                                                       std::move(result->armor)};
                                   });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("effectConfig",
                                        [&root](String const& effect)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.status_effect_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto config = (*database)->unique_effect_config(effect);
                                            if (!config)
                                                return std::unexpected(std::move(config.error()));
                                            return config->get().to_json();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("monsterConfig",
                                        [&root](String const& typeName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.monster_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->monster_config(typeName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("biomeConfig",
                                        [&root](String const& typeName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.biome_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->biome_config(typeName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    if (auto r =
            callbacks.register_callback("treeFoliageConfig",
                                        [&root](String const& typeName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.plant_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->tree_foliage_config(typeName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("treeStemConfig",
                                        [&root](String const& typeName)
                                            -> std::expected<Json, StarException> {
                                            auto database = root.plant_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            return (*database)->tree_stem_config(typeName);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));

    return callbacks;
}

std::expected<String, StarException>
lua_bindings::root_callbacks::asset_data(Root& root, String const& path,
                                         std::optional<bool> allowRemote) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto bytes = (*assets)->bytes(path, allowRemote.value_or(false));
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return String(std::string_view((*bytes)->span().data(), (*bytes)->span().size()));
}

std::expected<Image, StarException> lua_bindings::root_callbacks::asset_image(Root& root,
                                                                              String const& path) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image = (*assets)->image(path);
    if (!image)
        return std::unexpected(std::move(image.error()));
    return **image;
}

std::expected<Json, StarException> lua_bindings::root_callbacks::asset_frames(Root& root,
                                                                              String const& path) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto frames = (*assets)->image_frames(path);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    if (*frames)
        return (*frames)->to_json();
    return Json();
}

std::expected<Json, StarException> lua_bindings::root_callbacks::asset_json(Root& root,
                                                                            String const& path) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->json(path);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::make_current_versioned_json(Root& root, String const& identifier,
                                                          Json const& content) {
    auto database = root.versioning_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto versioned = (*database)->make_current_versioned_json(identifier, content);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->to_json();
}

std::expected<Json, StarException> lua_bindings::root_callbacks::load_versioned_json(
    Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
    Json const& versionedJson, String const& identifier) {
    auto database = root.versioning_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto versioned = VersionedJson::from_json(versionedJson);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return (*database)->load_versioned_json(*versioned, identifier, itemCatalog);
}

std::expected<double, StarException>
lua_bindings::root_callbacks::eval_function(Root& root, String const& name, double input) {
    auto database = root.function_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->evaluate(name, input);
}

std::expected<double, StarException>
lua_bindings::root_callbacks::eval_function_2d(Root& root, String const& name, double x, double y) {
    auto database = root.function_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->evaluate_2d(name, x, y);
}

std::expected<Vec2U, StarException> lua_bindings::root_callbacks::image_size(Root& root,
                                                                             String const& arg1) {
    auto database = root.image_metadata_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->image_size(arg1);
}

std::expected<List<Vec2I>, StarException>
lua_bindings::root_callbacks::image_spaces(Root& root, String const& arg1, Vec2F const& arg2,
                                           float arg3, bool arg4) {
    auto database = root.image_metadata_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->image_spaces(arg1, arg2, arg3, arg4);
}

std::expected<RectU, StarException>
lua_bindings::root_callbacks::non_empty_region(Root& root, String const& arg1) {
    auto database = root.image_metadata_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->non_empty_region(arg1);
}

std::expected<Json, StarException> lua_bindings::root_callbacks::npc_config(Root& root,
                                                                            String const& arg1) {
    auto database = root.npc_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->build_config(arg1);
}

std::expected<float, StarException>
lua_bindings::root_callbacks::projectile_gravity_multiplier(Root& root, String const& arg1) {
    auto database = root.projectile_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->gravity_multiplier(arg1);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::projectile_config(Root& root, String const& arg1) {
    auto database = root.projectile_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->projectile_config(arg1);
}

std::expected<JsonArray, StarException>
lua_bindings::root_callbacks::recipes_for_item(ItemDatabase const& database, String const& arg1) {
    auto recipes = database.recipes_for_output_item(arg1);
    JsonArray result;
    result.reserve(recipes.size());
    for (auto& recipe : recipes) {
        auto json = recipe.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        result.push_back(std::move(*json));
    }
    return result;
}

std::expected<JsonArray, StarException>
lua_bindings::root_callbacks::all_recipes(ItemDatabase const& database,
                                          std::optional<StringSet> filter) {
    HashSet<ItemRecipe> filtered;
    auto recipes = std::cref(database.all_recipes());
    if (filter) {
        filtered = database.all_recipes(*filter);
        recipes = std::cref(filtered);
    }
    JsonArray result;
    result.reserve(recipes.get().size());
    for (auto& recipe : recipes.get()) {
        auto json = recipe.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        result.push_back(std::move(*json));
    }
    return result;
}

std::expected<String, StarException>
lua_bindings::root_callbacks::item_type(ItemDatabase const& database, String const& itemName) {
    auto type = database.item_type(itemName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto name = enum_name<ITEM_TYPE_NAMES>(*type);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return String(*name);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::item_tags(ItemDatabase const& database, String const& itemName) {
    auto tags = database.item_tags(itemName);
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    return json_from_string_set(*tags);
}

std::expected<bool, StarException>
lua_bindings::root_callbacks::item_has_tag(ItemDatabase const& database, String const& itemName,
                                           String const& itemTag) {
    auto tags = database.item_tags(itemName);
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    return tags->contains(itemTag);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::item_config(ItemDatabase const& database, Json const& descJson,
                                          std::optional<float> const& level,
                                          std::optional<std::uint64_t> const& seed) {
    auto descriptor = ItemDescriptor::create(descJson);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    if (!database.has_item(descriptor->name()))
        return Json();
    auto config = database.item_config(descriptor->name(), descriptor->parameters(), level, seed);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return JsonObject{{"directory", config->directory},
                      {"config", config->config},
                      {"parameters", config->parameters}};
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::create_item(ItemDatabase const& database, Json const& descriptor,
                                          std::optional<float> const& level,
                                          std::optional<std::uint64_t> const& seed) {
    auto parsed = ItemDescriptor::create(descriptor);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto item = database.item(*parsed, level, seed);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return (*item)->descriptor().to_json();
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::tenant_config(Root& root, String const& tenantName) {
    auto database = root.tenant_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->tenant_config(tenantName);
}

std::expected<JsonArray, StarException>
lua_bindings::root_callbacks::get_matching_tenants(Root& root,
                                                   StringMap<unsigned> const& colonyTags) {
    auto database = root.tenant_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->get_matching_tenants(colonyTags);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::liquid_status_effects(Root& root, LiquidId liquidId) {
    auto database = root.liquids_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    if (auto settings = (*database)->liquid_settings(liquidId))
        return settings->get().statusEffects;
    return Json();
}

std::expected<String, StarException>
lua_bindings::root_callbacks::generate_name(Root& root, String const& rulesAsset,
                                            std::optional<std::uint64_t> seed) {
    auto generator = root.name_generator();
    if (!generator)
        return std::unexpected(std::move(generator.error()));
    if (seed)
        return (*generator)->generate_name(rulesAsset, *seed);
    return (*generator)->generate_name(rulesAsset);
}

std::expected<Json, StarException>
lua_bindings::root_callbacks::quest_config(Root& root, String const& templateId) {
    auto database = root.quest_template_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto quest = (*database)->find_quest_template(templateId);
    if (!quest)
        return std::unexpected(std::move(quest.error()));
    if (*quest)
        return (*quest)->get().config;
    return std::unexpected(
        StarException::format("No quest template found for id '{}'", templateId));
}

std::expected<JsonArray, StarException> lua_bindings::root_callbacks::npc_portrait(
    Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
    String const& portraitMode, String const& species, String const& typeName, float level,
    std::optional<std::uint64_t> seed, std::optional<JsonObject> const& parameters) {
    auto database = root.npc_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto variant =
        (*database)->generate_npc_variant(species, typeName, level,
                                          seed.value_or(root.random().next_u64()),
                                          parameters.value_or(JsonObject{}), itemCatalog);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto mode = enum_value<PORTRAIT_MODE_NAMES>(portraitMode);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto drawables = (*database)->npc_portrait(*variant, *mode, itemCatalog);
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    JsonArray result;
    result.reserve(drawables->size());
    for (auto const& drawable : *drawables) {
        auto json = drawable.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        result.push_back(std::move(*json));
    }
    return result;
}

std::expected<Json, StarException> lua_bindings::root_callbacks::npc_variant(
    Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
    String const& species, String const& typeName, float level, std::optional<std::uint64_t> seed,
    std::optional<JsonObject> const& parameters) {
    auto database = root.npc_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto variant =
        (*database)->generate_npc_variant(species, typeName, level,
                                          seed.value_or(root.random().next_u64()),
                                          parameters.value_or(JsonObject{}), itemCatalog);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    return (*database)->write_npc_variant_to_json(*variant);
}

std::expected<JsonArray, StarException>
lua_bindings::root_callbacks::monster_portrait(Root& root, String const& typeName,
                                               std::optional<JsonObject> const& parameters) {
    auto database = root.monster_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    constexpr std::uint64_t SEED = 0;  // Reuse the cached portrait variant.
    auto variant = (*database)->monster_variant(typeName, SEED, parameters.value_or(JsonObject{}));
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto drawables = (*database)->monster_portrait(*variant);
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    JsonArray result;
    result.reserve(drawables->size());
    for (auto const& drawable : *drawables) {
        auto json = drawable.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        result.push_back(std::move(*json));
    }
    return result;
}

std::expected<bool, StarException>
lua_bindings::root_callbacks::is_treasure_pool(Root& root, String const& pool) {
    auto database = root.treasure_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return (*database)->is_treasure_pool(pool);
}

std::expected<JsonArray, StarException> lua_bindings::root_callbacks::create_treasure(
    Root& root, std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
    String const& pool, float level, std::optional<std::uint64_t> seed) {
    auto database = root.treasure_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto treasure =
        (*database)->create_treasure(pool, level, seed.value_or(root.random().next_u64()),
                                     itemCatalog);
    if (!treasure)
        return std::unexpected(std::move(treasure.error()));
    return treasure->transformed(
        [](std::shared_ptr<Item> const& item) { return item->descriptor().to_json(); });
}

std::expected<std::optional<String>, StarException>
lua_bindings::root_callbacks::material_sound(Root& root, String const& materialName,
                                             std::optional<String> const& modName,
                                             MaterialSound kind) {
    auto database = root.material_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto materialId = (*database)->material_id(materialName);
    if (!materialId)
        return std::unexpected(std::move(materialId.error()));
    ModId modId = NO_MOD_ID;
    if (modName) {
        auto id = (*database)->mod_id(*modName);
        if (!id)
            return std::unexpected(std::move(id.error()));
        modId = *id;
    }
    auto sound = kind == MaterialSound::Mining ? (*database)->mining_sound(*materialId, modId)
                                               : (*database)->footstep_sound(*materialId, modId);
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    if (sound->empty())
        return std::nullopt;
    return std::move(*sound);
}

}  // namespace Star
