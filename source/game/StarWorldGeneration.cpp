import std;
import star.xx_hash;
import star.json;
import star.id_map;
import star.vector;
import star.set;
import star.map;
import star.random;
import star.game_types;
import star.material_types;
import star.poly;
import star.list;
import star.small_vector;
import star.bi_map;
import star.math_common;
import star.format;
import star.rect;
import star.spatial_hash_2d;
import star.casting;
import star.data_stream;
import star.perlin;
import star.weighted_pool;
import star.strong_typedef;
import star.logging;
import star.thread;
import star.worker_pool;
import star.simulation_batches;
import star.execution;
import star.world_pressure;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.string;
import star.image;
import star.ordered_map;
import star.lru_cache;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.either;
import star.net_compatibility;
import star.a_star;
import star.lua;
import star.periodic_function;
import star.audio;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.periodic;
import star.time;
import star.ttl_cache;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.world_impl;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.item_descriptor;
import star.drawable;
import star.item;
import star.item_recipe;

import star.dungeon_generator;
import star.dungeon_placement;
import star.inspectable_entity;
import star.plant;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.cellular_liquid;
import star.plant_database;
import star.biome_placement;

import star.tile_modification;
import star.world;
import star.world_services;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.warping;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_structure;
import star.lua_components;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.world_server;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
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
import star.lounging_entities;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.npc_database;
import star.effect_emitter;
import star.npc;
import star.spawn_type_database;
import star.biome;
import star.world_template;
import star.wiring;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.wire_entity;
import star.item_drop;
import star.asset_source;
import star.assets;

import star.configuration;
import star.root;
import star.content_runtime;
import star.status_effect_entity;
import star.projectile;
import star.entity_rendering;
import star.object;
import star.container_entity;
import star.container_object;
import star.aggressive_entity;
import star.monster_database;
import star.monster;
import star.actor_content;
import star.fault_isolation;
import star.stagehand;
import star.vehicle;

import star.material_database;

import star.spawner;
import star.sky;

import star.falling_blocks_agent;
import star.entity_map;

import star.static_random;
import star.algorithm;
namespace Star { namespace {

bool is_preserved_tile_collision_override(CollisionKind collision) {
    return collision == CollisionKind::None || collision == CollisionKind::Platform ||
           collision == CollisionKind::Block;
}

[[nodiscard]] std::expected<CollisionKind, StarException>
biome_foreground_collision(MaterialDatabase const& materials, MaterialId oldForeground,
                           MaterialId newForeground, CollisionKind currentCollision) {
    auto oldCollision = materials.material_collision_kind(oldForeground);
    if (!oldCollision)
        return oldCollision;
    if (oldForeground == newForeground)
        return is_preserved_tile_collision_override(currentCollision) ? currentCollision
                                                                      : *oldCollision;
    auto newCollision = materials.material_collision_kind(newForeground);
    if (!newCollision)
        return newCollision;

    if (currentCollision != *oldCollision && is_preserved_tile_collision_override(currentCollision))
        return currentCollision;

    return *newCollision;
}

}}  // namespace Star

import star.projectile_database;
import star.liquids_database;
import star.vehicle_database;
import star.world_generation;
import star.generation_profile;
import star.micro_dungeon;
import star.stagehand_database;
import star.item_database;
import star.object_database;
import star.treasure;

namespace Star {

static constexpr int PLANT_ADJUSTMENT_LIMIT = 2;

static bool within_plant_adjustment(Vec2I const& offset) {
    return -PLANT_ADJUSTMENT_LIMIT < offset[0] && offset[0] < PLANT_ADJUSTMENT_LIMIT &&
           -PLANT_ADJUSTMENT_LIMIT < offset[1] && offset[1] < PLANT_ADJUSTMENT_LIMIT;
}

namespace {
// One sorted placement batch may reference many variants but no objects or
// treasure. Resolve each catalog only on its first matching placement.
struct BiomeResources {
    ContentSnapshot const& content;
    DungeonGeneratorWorld::PrepareTerrain prepare{};
    std::shared_ptr<PlantDatabase const> plants{};
    std::shared_ptr<ObjectDatabase const> objects{};
    std::shared_ptr<TreasureDatabase const> treasures{};

    std::expected<std::shared_ptr<Plant>, StarException> create_plant(auto const& variant,
                                                                      std::uint64_t seed) {
        if (!plants) {
            auto loaded = content.get<PlantDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            plants = std::move(*loaded);
        }
        return plants->create_plant(variant, seed);
    }

    std::expected<std::shared_ptr<Object>, StarException> create_object(WorldServer& world,
                                                                        ObjectPool const& pool,
                                                                        Vec2I const& position,
                                                                        std::uint64_t seed) {
        if (!objects) {
            auto loaded = content.get<ObjectDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            objects = std::move(*loaded);
        }
        auto direction = seed % 2 ? Direction::Left : Direction::Right;
        // An empty pool historically passed a default name and parameters to placement.
        if (pool.empty())
            return objects->create_for_placement(world, String{}, position, direction, Json{},
                                                 prepare);
        auto const& [name, parameters] = pool.items()[pool.select_index(seed)].second;
        return objects->create_for_placement(world, name, position, direction, parameters, prepare);
    }
};

template <typename PlacePlant>
static std::expected<void, StarException>
place_biome_item(BiomeResources& resources, WorldServer& world, BiomeItemPlacement const& placement,
                 std::uint64_t seed, PlacePlant&& placePlant) {
    auto const& item = placement.item;
    auto const& position = placement.position;
    auto placeVariant = [&](auto const& variant) -> std::expected<void, StarException> {
        auto plant = resources.create_plant(variant, seed);
        if (!plant)
            return std::unexpected(std::move(plant.error()));
        if (auto placed = placePlant(*plant, position); !placed)
            return std::unexpected(std::move(placed.error()));
        return {};
    };

    if (auto grass = std::get_if<GrassVariant>(&item))
        return placeVariant(*grass);
    if (auto bush = std::get_if<BushVariant>(&item))
        return placeVariant(*bush);
    if (auto tree = std::get_if<TreePair>(&item))
        return placeVariant(seed % 2 == 0 ? tree->first : tree->second);
    if (auto pool = std::get_if<ObjectPool>(&item)) {
        auto object = resources.create_object(world, *pool, position, seed);
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (*object)
            return world.add_entity(*object);
    } else if (auto treasure = std::get_if<TreasureBoxSet>(&item)) {
        if (!resources.treasures) {
            auto loaded = resources.content.get<TreasureDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            resources.treasures = std::move(*loaded);
        }
        auto direction = seed % 2 ? Direction::Left : Direction::Right;
        auto chest = resources.treasures->create_treasure_chest(world, treasure->name, position,
                                                                direction, seed, resources.prepare);
        if (!chest)
            return std::unexpected(std::move(chest.error()));
        if (*chest)
            return world.add_entity(*chest);
    }
    return {};
}

}  // namespace

std::expected<std::shared_ptr<LiquidWorld>, StarException> LiquidWorld::create(WorldServer& world) {
    struct MakeShared final : LiquidWorld {
        explicit MakeShared(WorldServer& world) : LiquidWorld(world) {}
    };
    if (auto ready = world.refresh_physics_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return std::make_shared<MakeShared>(world);
}

Vec2I LiquidWorld::unique_location(Vec2I const& location) const {
    return worldServer_.geometry().xwrap(location);
}

std::expected<float, StarException> LiquidWorld::drain_level(Vec2I const& location) const {
    auto worldTemplate = worldServer_.world_template();
    if (!(static_cast<float>(location[1]) > worldTemplate->underground_level()))
        return 0.0f;
    auto tile = worldServer_.get_server_tile(location);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return std::unexpected(std::move(ready.error()));
    auto const& materials = *worldServer_.physicsMaterials_;
    auto blocked = materials.blocks_liquid_flow(tile->get().background);
    if (!blocked)
        return std::unexpected(std::move(blocked.error()));
    if (*blocked)
        return 0.0f;

    auto below = worldServer_.get_server_tile(location + Vec2I(0, -1));
    if (!below)
        return std::unexpected(std::move(below.error()));
    auto const& belowTile = below->get();
    auto backgroundBlocks = materials.blocks_liquid_flow(belowTile.background);
    if (!backgroundBlocks)
        return std::unexpected(std::move(backgroundBlocks.error()));
    if (*backgroundBlocks)
        return worldServer_.physicsLiquids_->background_drain();
    auto foregroundBlocks = materials.blocks_liquid_flow(belowTile.foreground);
    if (!foregroundBlocks)
        return std::unexpected(std::move(foregroundBlocks.error()));
    return *foregroundBlocks || belowTile.liquid.source
               ? worldServer_.physicsLiquids_->background_drain()
               : 0.0f;
}

std::expected<CellularLiquidCell<LiquidId>, StarException>
LiquidWorld::cell(Vec2I const& location) const {
    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return std::unexpected(std::move(ready.error()));
    // Activation reads never signal sectors. Borrow only after refreshing
    // content, so no tile reference crosses the refresh boundary.
    auto const& tile = worldServer_.worldState_.tiles->tile(location);
    auto blocked = worldServer_.physicsMaterials_->blocks_liquid_flow(tile.foreground);
    if (!blocked)
        return std::unexpected(std::move(blocked.error()));
    if (*blocked)
        return CellularLiquidCollisionCell{};
    if (tile.liquid.source)
        return CellularLiquidSourceCell<LiquidId>{.liquid = tile.liquid.liquid,
                                                  .pressure = tile.liquid.pressure};
    if (tile.liquid.liquid != EMPTY_LIQUID_ID)
        return CellularLiquidFlowCell<LiquidId>{.liquid = tile.liquid.liquid,
                                                .level = tile.liquid.level,
                                                .pressure = tile.liquid.pressure};
    return CellularLiquidFlowCell<LiquidId>{};
}

std::expected<void, StarException>
LiquidWorld::set_flow(Vec2I const& location, CellularLiquidFlowCell<LiquidId> const& flow) {
    if (!flow.liquid)
        return worldServer_.set_liquid(location, EMPTY_LIQUID_ID, 0.0f, 0.0f);
    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return ready;
    auto const& materials = *worldServer_.physicsMaterials_;
    if (auto written = worldServer_.set_liquid(location, *flow.liquid, flow.level, flow.pressure);
        !written)
        return written;
    auto result = worldServer_.get_server_tile(location);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& tile = result->get();
    if (auto interaction = materials.liquid_material_interaction(*flow.liquid, tile.background);
        interaction && !interaction->topOnly && tile.liquid.level >= interaction->consumeLiquid) {
        auto modified = worldServer_.modify_server_tile(location);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
        if (*modified) {
            auto& target = (*modified)->get();
            target.liquid.drain(interaction->consumeLiquid);
            target.background = interaction->transformTo;
            if (auto activated = worldServer_.activate_liquid_location(location); !activated)
                return activated;
        }
    }
    if (auto interaction = materials.liquid_mod_interaction(*flow.liquid, tile.backgroundMod);
        interaction && !interaction->topOnly && tile.liquid.level >= interaction->consumeLiquid) {
        auto modified = worldServer_.modify_server_tile(location);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
        if (*modified) {
            auto& target = (*modified)->get();
            target.liquid.drain(interaction->consumeLiquid);
            target.backgroundMod = interaction->transformTo;
            return worldServer_.activate_liquid_location(location);
        }
    }
    return {};
}

std::expected<void, StarException> LiquidWorld::liquid_interaction(Vec2I const& a, LiquidId aLiquid,
                                                                   Vec2I const& b,
                                                                   LiquidId bLiquid) {
    auto binding = worldServer_.services().content.pin();
    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return ready;
    auto handleInteraction = [this](Vec2I const& target, LiquidId current,
                                    LiquidId other) -> std::expected<void, StarException> {
        auto interaction = worldServer_.physicsLiquids_->interact(current, other);
        if (!interaction)
            return {};
        if (auto material = interaction->maybe_left_ref()) {
            if (auto placed = worldServer_.modify_tile(target,
                                                       PlaceMaterial{.layer = TileLayer::Foreground,
                                                                     .material = material->get(),
                                                                     .materialHueShift = 0},
                                                       false);
                !placed)
                return std::unexpected(std::move(placed.error()));
            return {};
        }
        auto level = worldServer_.liquid_level(target).level;
        return worldServer_.set_liquid(target, interaction->right_ref(), level, level);
    };
    if (auto result = handleInteraction(a, aLiquid, bLiquid); !result)
        return result;
    return handleInteraction(b, bLiquid, aLiquid);
}

std::expected<void, StarException>
LiquidWorld::liquid_collision(Vec2I const& liquidPos, LiquidId liquidId, Vec2I const& blockPos) {
    auto result = worldServer_.get_server_tile(blockPos);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& block = result->get();
    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return ready;
    auto const& materials = *worldServer_.physicsMaterials_;
    if (auto interaction = materials.liquid_material_interaction(liquidId, block.foreground);
        interaction && (!interaction->topOnly || liquidPos[1] > blockPos[1]) &&
        worldServer_.liquid_level(liquidPos).level >= interaction->consumeLiquid) {
        auto liquidTile = worldServer_.modify_server_tile(liquidPos);
        if (!liquidTile)
            return std::unexpected(std::move(liquidTile.error()));
        auto blockTile = worldServer_.modify_server_tile(blockPos);
        if (!blockTile)
            return std::unexpected(std::move(blockTile.error()));
        if (*liquidTile && *blockTile) {
            (*liquidTile)->get().liquid.drain(interaction->consumeLiquid);
            auto& target = (*blockTile)->get();
            target.foreground = interaction->transformTo;
            auto multicolor = materials.is_multi_color(interaction->transformTo);
            if (!multicolor)
                return std::unexpected(std::move(multicolor.error()));
            if (!*multicolor)
                target.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            if (auto activated = worldServer_.activate_liquid_location(liquidPos); !activated)
                return activated;
        }
    }
    if (auto interaction = materials.liquid_mod_interaction(liquidId, block.foregroundMod);
        interaction && (!interaction->topOnly || liquidPos[1] > blockPos[1]) &&
        worldServer_.liquid_level(liquidPos).level >= interaction->consumeLiquid) {
        auto liquidTile = worldServer_.modify_server_tile(liquidPos);
        if (!liquidTile)
            return std::unexpected(std::move(liquidTile.error()));
        auto blockTile = worldServer_.modify_server_tile(blockPos);
        if (!blockTile)
            return std::unexpected(std::move(blockTile.error()));
        if (*liquidTile && *blockTile) {
            (*liquidTile)->get().liquid.drain(interaction->consumeLiquid);
            (*blockTile)->get().foregroundMod = interaction->transformTo;
            return worldServer_.activate_liquid_location(liquidPos);
        }
    }
    return {};
}

std::expected<std::shared_ptr<FallingBlocksWorld>, StarException>
FallingBlocksWorld::create(WorldServer& world) {
    struct MakeShared final : FallingBlocksWorld {
        explicit MakeShared(WorldServer& world) : FallingBlocksWorld(world) {}
    };
    if (auto ready = world.refresh_physics_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return std::make_shared<MakeShared>(world);
}

std::expected<FallingBehavior, StarException>
FallingBlocksWorld::source_behavior(Vec2I const& pos) {
    auto geometry = worldServer_.geometry();
    auto location = geometry.xwrap(pos);
    auto y = location[1];
    if (y < 0 || std::cmp_greater(y, geometry.height()))
        return FallingBehavior::Stationary;
    if (std::cmp_less(y, geometry.height())) {
        auto tile = worldServer_.get_server_tile(location, true);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!tile->get().rootSource && tile->get().foreground != EMPTY_MATERIAL_ID) {
            if (auto ready = worldServer_.refresh_physics_(); !ready)
                return std::unexpected(std::move(ready.error()));
            auto behavior =
                worldServer_.physicsMaterials_->falling_behavior(tile->get().foreground);
            if (!behavior || *behavior != FallingBehavior::Stationary)
                return behavior;
        }
    }

    // The old below probe also requested its sector. Keep that request when
    // skipping a stationary source would otherwise leave a different sector asleep.
    if (y > 0 && (y % WORLD_SECTOR_SIZE == 0 || std::cmp_equal(y, geometry.height()))) {
        if (auto signaled =
                worldServer_.signal_region(RectI::with_size({location[0], y - 1}, {1, 1}));
            !signaled)
            return std::unexpected(std::move(signaled.error()));
    }
    return FallingBehavior::Stationary;
}

std::expected<bool, StarException> FallingBlocksWorld::target_open(Vec2I const& pos) {
    auto geometry = worldServer_.geometry();
    if (pos[1] < 0 || std::cmp_greater_equal(pos[1], geometry.height()))
        return false;
    auto location = geometry.xwrap(pos);
    auto tile = worldServer_.get_server_tile(location, true);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (tile->get().rootSource || tile->get().foreground != EMPTY_MATERIAL_ID)
        return false;
    auto occupied = worldServer_.tile_is_occupied(location, TileLayer::Foreground);
    if (!occupied)
        return occupied;
    return !*occupied;
}

std::expected<BlockMoveResult, BlockMoveError> FallingBlocksWorld::move_block(Vec2I const& from,
                                                                              Vec2I const& to) {
    auto geometry = worldServer_.geometry();
    auto sourcePos = geometry.xwrap(from);
    auto targetPos = geometry.xwrap(to);
    auto writableTile = [&](Vec2I const& pos)
        -> std::expected<std::optional<std::reference_wrapper<ServerTile>>, StarException> {
        if (pos[1] < 0 || std::cmp_greater_equal(pos[1], geometry.height()))
            return {};
        return worldServer_.modify_server_tile(pos, true);
    };
    auto sourceTile = writableTile(sourcePos);
    if (!sourceTile)
        return std::unexpected(BlockMoveError{std::move(sourceTile.error())});
    auto targetTile = writableTile(targetPos);
    if (!targetTile)
        return std::unexpected(BlockMoveError{std::move(targetTile.error())});
    if (!*sourceTile || !*targetTile)
        return BlockMoveResult::Unchanged;
    auto& source = (*sourceTile)->get();
    auto& target = (*targetTile)->get();
    if (source.foreground == EMPTY_MATERIAL_ID || target.foreground != EMPTY_MATERIAL_ID)
        return BlockMoveResult::Unchanged;

    auto binding = worldServer_.services().content.pin();
    if (worldServer_.is_tile_protected(targetPos)) {
        auto material = source.foreground;
        auto mod = source.foregroundMod;
        auto drops = worldServer_.destroy_block(TileLayer::Foreground, sourcePos, true, true);
        // destroyBlock can fail either before mutation or while notifying neighbors.
        // A mod-only break is committed work even though the material still stands.
        auto result = source.foreground != material || source.foregroundMod != mod
                          ? BlockMoveResult::Changed
                          : BlockMoveResult::Unchanged;
        if (!drops)
            return std::unexpected(BlockMoveError{std::move(drops.error()), result});
        for (auto const& drop : *drops) {
            auto entity =
                ItemDrop::create_randomized_drop(worldServer_.root(), drop, Vec2F(targetPos));
            if (!entity)
                return std::unexpected(BlockMoveError{std::move(entity.error()), result});
            auto added = worldServer_.add_entity(*entity);
            if (!added)
                return std::unexpected(BlockMoveError{std::move(added.error()), result});
        }
        return result;
    }

    if (auto ready = worldServer_.refresh_physics_(); !ready)
        return std::unexpected(BlockMoveError{std::move(ready.error())});
    auto collision = worldServer_.physicsMaterials_->material_collision_kind(source.foreground);
    if (!collision)
        return std::unexpected(BlockMoveError{std::move(collision.error())});
    target.foreground = source.foreground;
    target.foregroundMod = NO_MOD_ID;
    target.foregroundHueShift = source.foregroundHueShift;
    target.foregroundColorVariant = source.foregroundColorVariant;
    target.update_collision(*collision);
    source.foreground = EMPTY_MATERIAL_ID;
    source.foregroundMod = NO_MOD_ID;
    source.update_collision(CollisionKind::None);
    worldServer_.request_global_break_check();
    return BlockMoveResult::Changed;
}

DungeonGeneratorWorld::DungeonGeneratorWorld(WorldServer& worldServer, bool markForActivation,
                                             Actors actors, PrepareTerrain const& prepare)
    : worldServer_(worldServer),
      markForActivation_(markForActivation),
      actors_(actors),
      prepare_(prepare) {}

WorldGeometry DungeonGeneratorWorld::get_world_geometry() const {
    return worldServer_.geometry();
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_region(RectI const& region) {
    generation::DetailScope profile(generation::Detail::Region);
    auto const& services = worldServer_.services();
    if (!markForActivation_)
        return {};
    {
        if (auto logged = services.logger.debug("Marking {} as dungeon region", region); !logged)
            return logged;
    }
    {
        if (auto operationResult = worldServer_.signal_region(region); !operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    {
        if (auto operationResult = worldServer_.activate_liquid_region(region); !operationResult)
            return operationResult;
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_terrain(PolyF const& region) {
    auto const& services = worldServer_.services();
    auto const& worldTemplate = worldServer_.world_template();
    if (!markForActivation_)
        return {};
    {
        if (auto logged =
                services.logger.debug("Marking poly as dungeon terrain region: {}", region);
            !logged)
            return logged;
    }
    worldTemplate->add_custom_terrain_region(region);

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_space(PolyF const& region) {
    auto const& services = worldServer_.services();
    auto const& worldTemplate = worldServer_.world_template();
    if (!markForActivation_)
        return {};
    {
        if (auto logged = services.logger.debug("Marking poly as dungeon space region: {}", region);
            !logged)
            return logged;
    }
    worldTemplate->add_custom_space_region(region);

    return {};
}

namespace {
void paint_dungeon_material(ServerTile& tile, TileLayer layer,
                            DungeonGeneratorWorldFacade::Material const& value) {
    if (layer == TileLayer::Foreground) {
        tile.foreground = value.material;
        tile.foregroundHueShift = value.hueshift;
        tile.foregroundColorVariant = value.colorVariant;
        tile.foregroundMod = NO_MOD_ID;
        tile.foregroundModHueShift = {};
    } else {
        tile.background = value.material;
        tile.backgroundHueShift = value.hueshift;
        tile.backgroundColorVariant = value.colorVariant;
        tile.backgroundMod = NO_MOD_ID;
        tile.backgroundModHueShift = {};
    }
}

void paint_dungeon_mod(ServerTile& tile, TileLayer layer, DungeonGeneratorWorldFacade::Mod value) {
    if (layer == TileLayer::Foreground) {
        tile.foregroundMod = value.mod;
        tile.foregroundModHueShift = value.hueshift;
    } else {
        tile.backgroundMod = value.mod;
        tile.backgroundModHueShift = value.hueshift;
    }
}

// The writer walks x, then y. Merge overlapping halos up each column and
// adjacent columns of equal height, never spanning a gap across the world seam.
class DungeonCollisionChanges {
    ServerTileSectorArray& tiles_;
    RectI column_ = RectI::null();
    RectI region_ = RectI::null();

    void finish_column_() {
        if (column_.is_null())
            return;
        if (!region_.is_null() && region_.x_max() == column_.x_min() &&
            region_.y_min() == column_.y_min() && region_.y_max() == column_.y_max()) {
            region_.set_x_max(column_.x_max());
        } else {
            world_impl::invalidate_collision_cache(tiles_, region_);
            region_ = column_;
        }
    }
public:
    explicit DungeonCollisionChanges(ServerTileSectorArray& tiles) : tiles_(tiles) {}

    void add(Vec2I const& pos) {
        constexpr int GAP = 2 * CollisionGenerator::BLOCK_INFLUENCE_RADIUS;
        if (!column_.is_null() && column_.x_min() == pos[0] && pos[1] >= column_.y_max() &&
            pos[1] - column_.y_max() <= GAP) {
            column_.set_y_max(pos[1] + 1);
        } else {
            finish_column_();
            column_ = RectI::with_size(pos, {1, 1});
        }
    }

    ~DungeonCollisionChanges() {
        // Publish the committed prefix even if a later material lookup failed.
        finish_column_();
        world_impl::invalidate_collision_cache(tiles_, region_);
    }
};
}  // namespace

void DungeonGeneratorWorld::notify_tile_(Vec2I const& position) {
    worldServer_.liquidEngine_->visit_location(position);
    worldServer_.replication_.queue_tile(*worldServer_.worldState_.tiles, position);
}

std::expected<void, StarException>
DungeonGeneratorWorld::write_materials(WorldGeometry const& geometry, TileLayers const& layers,
                                       TileLayer layer) {
    if (!tileBatches_)
        return DungeonGeneratorWorldFacade::write_materials(geometry, layers, layer);

    bool front = layer == TileLayer::Foreground;
    auto const& writes = front ? layers.foreground : layers.background;
    if (writes.empty() || !worldServer_.has_world_permission(WorldPermissionType::Build))
        return {};

    auto& tiles = *worldServer_.worldState_.tiles;
    DungeonCollisionChanges changed(tiles);
    std::shared_ptr<MaterialDatabase const> materials;
    auto back = layers.background.begin();
    for (auto const& [pos, value] : writes) {
        auto wrapped = geometry.xwrap(pos);
        auto cell = tiles.modify_tile(wrapped);
        if (!cell)
            continue;

        // No callbacks between these layers. A matching background command
        // already queued both notifications; aliases still apply in brush order.
        if (front)
            while (back != layers.background.end() && back->first < pos)
                ++back;
        if (!front || back == layers.background.end() || back->first != pos)
            notify_tile_(wrapped);

        if (!materials) {
            auto loaded = worldServer_.services().content.get<MaterialDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            materials = std::move(*loaded);
        }
        auto& tile = cell->get();
        if (auto cleared =
                worldServer_.modify_liquid_(tile, wrapped, EMPTY_LIQUID_ID, 0, false, *materials);
            !cleared)
            return std::unexpected(std::move(cleared.error()));

        paint_dungeon_material(tile, layer, value);
        if (front) {
            auto kind = materials->material_collision_kind(value.material);
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            if (tile.update_collision(*kind))
                changed.add(wrapped);
        }
    }
    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::write_mods(WorldGeometry const& geometry,
                                                                     TileLayers const& layers) {
    if (!tileBatches_)
        return DungeonGeneratorWorldFacade::write_mods(geometry, layers);
    if ((layers.foregroundMods.empty() && layers.backgroundMods.empty()) ||
        !worldServer_.has_world_permission(WorldPermissionType::Build))
        return {};

    auto& tiles = *worldServer_.worldState_.tiles;
    auto apply = [&](TileLayer layer, Map<Vec2I, Mod> const& mods) {
        for (auto const& [pos, value] : mods) {
            auto wrapped = geometry.xwrap(pos);
            if (auto cell = tiles.modify_tile(wrapped)) {
                if (!layers.foreground.contains(pos) && !layers.background.contains(pos) &&
                    (layer == TileLayer::Foreground || !layers.foregroundMods.contains(pos)))
                    notify_tile_(wrapped);
                paint_dungeon_mod(cell->get(), layer, value);
            }
        }
    };
    apply(TileLayer::Foreground, layers.foregroundMods);
    apply(TileLayer::Background, layers.backgroundMods);
    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::write_dungeon_ids(Map<Vec2I, DungeonId> const& ids) {
    if (!tileBatches_)
        return DungeonGeneratorWorldFacade::write_dungeon_ids(ids);
    if (ids.empty() || !worldServer_.has_world_permission(WorldPermissionType::Build))
        return {};

    // Entity placement can run scripts between painting and marking. Publish
    // these edits separately, preserving the original unwrapped notification.
    auto& tiles = *worldServer_.worldState_.tiles;
    for (auto const& [position, id] : ids) {
        if (auto cell = tiles.modify_tile(position)) {
            notify_tile_(position);
            cell->get().dungeonId = id;
        }
    }
    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_foreground_material(Vec2I const& position, MaterialId material,
                                               MaterialHue hueShift,
                                               MaterialColorVariant colorVariant) {
    auto const& services = worldServer_.services();
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = *tileResult) {
        {
            if (auto operationResult = worldServer_.modify_liquid(position, EMPTY_LIQUID_ID, 0);
                !operationResult)
                return operationResult;
        }
        paint_dungeon_material(tile->get(), TileLayer::Foreground,
                               {material, hueShift, colorVariant});
        auto materialDatabaseResult = services.content.get<MaterialDatabase>();
        if (!materialDatabaseResult)
            return std::unexpected(std::move(materialDatabaseResult.error()));
        auto tileCollisionResult =
            (*materialDatabaseResult)->material_collision_kind(tile->get().foreground);
        if (!tileCollisionResult)
            return std::unexpected(std::move(tileCollisionResult.error()));
        tile->get().update_collision(*tileCollisionResult);
    }

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_background_material(Vec2I const& position, MaterialId material,
                                               MaterialHue hueShift,
                                               MaterialColorVariant colorVariant) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = *tileResult) {
        {
            if (auto operationResult = worldServer_.modify_liquid(position, EMPTY_LIQUID_ID, 0);
                !operationResult)
                return operationResult;
        }
        paint_dungeon_material(tile->get(), TileLayer::Background,
                               {material, hueShift, colorVariant});
    }

    return {};
}

namespace {
// Floating dungeons can depend on every brush for progression. Elsewhere,
// preserve explicit identities (including script-assigned quest actors).
bool has_dungeon_identity(Json const& parameters) {
    if (parameters.is_null())
        return false;
    auto fields = parameters.object_ref();
    if (!fields)
        return true;
    auto const& object = fields->get();
    if (object.contains("uniqueId") || object.contains("keepAlive"))
        return true;
    auto script = object.find("scriptConfig");
    return script != object.end() && script->second.contains("uniqueId").value_or(true);
}

std::expected<void, StarException> skip_dungeon_entity(WorldServer& world, std::string_view kind,
                                                       String const& name, auto const& position,
                                                       StarException const& error) {
    return world.services().logger.warn_exception(Star::format("Skipping dungeon {} '{}' at {}",
                                                               kind, name, position),
                                                  ExceptionDiagnostic(error));
}
}  // namespace

std::expected<void, StarException> DungeonGeneratorWorld::place_object(Vec2I const& pos,
                                                                       String const& objectName,
                                                                       Star::Direction direction,
                                                                       Json const& parameters) {
    auto const& services = worldServer_.services();
    auto binding = services.content.pin();
    if (!prepare_) {
        if (auto operationResult = worldServer_.signal_region(RectI::with_size(pos, {1, 1}));
            !operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    auto objectDatabaseResult = binding.snapshot().get<ObjectDatabase>();
    if (!objectDatabaseResult)
        return std::unexpected(std::move(objectDatabaseResult.error()));
    // Registration follows immediately on the world thread. No other brush or
    // script can change the support tiles before Object::init consumes this probe.
    auto objectResult =
        (*objectDatabaseResult)
            ->create_for_placement_(worldServer_, objectName, pos, direction, parameters, prepare_,
                                    ObjectDatabase::Placement::Immediate);
    if (!objectResult) {
        // Placement also probes existing tiles and anchors. Only an object-specific
        // failure identifies the brush rather than a world or material lookup.
        auto const& error = objectResult.error();
        if (error.is<ObjectException>() && !error.has_related_error() &&
            !worldServer_.is_floating_dungeon_world_() && !has_dungeon_identity(parameters))
            return skip_dungeon_entity(worldServer_, "object", objectName, pos, error);
        return std::unexpected(std::move(objectResult.error()));
    }
    if (auto object = std::move((*objectResult))) {
        if (auto operationResult = worldServer_.add_entity(object); !operationResult)
            return operationResult;
    } else {
        if (auto logged = services.logger
                              .warn("Failed to place dungeon object: {} direction: {} position: {}",
                                    objectName, static_cast<int>(direction), pos);
            !logged)
            return logged;
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::place_vehicle(Vec2F const& pos,
                                                                        String const& vehicleName,
                                                                        Json const& parameters) {
    auto binding = worldServer_.services().content.pin();
    if (!prepare_) {
        if (auto operationResult = worldServer_.signal_region(RectI::with_size(Vec2I(pos), {1, 1}));
            !operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    auto vehicleDatabaseResult = binding.snapshot().get<VehicleDatabase>();
    if (!vehicleDatabaseResult)
        return std::unexpected(std::move(vehicleDatabaseResult.error()));
    auto vehicleDatabase = std::move((*vehicleDatabaseResult));
    auto vehicleParameters = parameters.opt().value_or(JsonObject{}).set("persistent", true);
    if (!vehicleParameters)
        return std::unexpected(std::move(vehicleParameters.error()));
    auto created = vehicleDatabase->create(vehicleName, std::move(*vehicleParameters));
    if (!created) {
        if (!worldServer_.is_floating_dungeon_world_() && !has_dungeon_identity(parameters) &&
            recoverable_content_error<VehicleDatabaseException, NetworkedAnimatorException>(
                created.error()))
            return skip_dungeon_entity(worldServer_, "vehicle", vehicleName, pos, created.error());
        return std::unexpected(std::move(created.error()));
    }
    auto vehicle = std::move(*created);
    vehicle->set_position(pos);
    {
        if (auto operationResult = worldServer_.add_entity(vehicle); !operationResult)
            return operationResult;
    }

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::place_surface_biome_items(Vec2I const& pos) {
    auto binding = worldServer_.services().content.pin();
    auto items = worldServer_.world_template()->surface_decorations(pos);
    if (!items)
        return std::unexpected(std::move(items.error()));
    return place_biome_items_(binding.snapshot(), pos, *items);
}

std::expected<void, StarException> DungeonGeneratorWorld::place_biome_tree(Vec2I const& pos) {
    auto binding = worldServer_.services().content.pin();
    auto const& worldTemplate = worldServer_.world_template();
    auto biome = worldTemplate->block_biome(pos[0], pos[1]);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    if (*biome) {
        if (!prepare_) {
            if (auto signalled = worldServer_.signal_region(RectI::with_size(pos, {1, 1}));
                !signalled)
                return std::unexpected(std::move(signalled.error()));
        }
        auto seed = worldTemplate->seed_for(pos[0], pos[1]);
        if (auto tree = (*biome)->surfacePlaceables.first_tree()) {
            auto plants = binding.snapshot().get<PlantDatabase>();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(tree->get(), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            return place_plant_(binding.snapshot(), *plant, pos);
        }
    }
    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::place_plant_(ContentSnapshot const& content,
                                    std::shared_ptr<Plant> const& plant, Vec2I const& position) {
    if (!plant)
        return {};

    auto spaces = plant->spaces();
    auto roots = plant->roots();
    auto primaryRoot = plant->primary_root();
    if (prepare_) {
        RectI reach(Vec2I{}, Vec2I{});
        reach.combine(primaryRoot);
        for (auto const& space : spaces)
            reach.combine(space);
        for (auto const& root : roots)
            reach.combine(root);
        auto ready = prepare_({position + reach.min(), position + reach.max() + Vec2I{1, 1}});
        if (!ready)
            return std::unexpected(std::move(ready.error()));
        if (!*ready)
            return {};
    }
    // Keep snapshots: the adjustment passes may overwrite either source tile.
    auto primaryTileResult = worldServer_.get_server_tile(position);
    if (!primaryTileResult)
        return std::unexpected(std::move(primaryTileResult.error()));
    auto const primaryTile = primaryTileResult->get();
    auto rootTileResult = worldServer_.get_server_tile(position + primaryRoot);
    if (!rootTileResult)
        return std::unexpected(std::move(rootTileResult.error()));
    auto const rootTile = rootTileResult->get();
    if (is_connectable_material(primaryTile.foreground) ||
        !is_connectable_material(rootTile.foreground))
        return {};
    bool adjustBackground =
        primaryTile.background == EMPTY_MATERIAL_ID || primaryTile.background == NULL_MATERIAL_ID;
    // First bail out if we can't fit anything we're not adjusting
    for (auto const& space : spaces) {
        auto spacePosition = position + space;
        bool canAdjust = within_plant_adjustment(space);
        if (canAdjust) {
            auto occupying = worldServer_.at_tile<Plant>(spacePosition);
            if (!occupying)
                return std::unexpected(std::move(occupying.error()));
            if (!occupying->empty())
                return {};
        }

        // Bail out if we hit a different plant's root tile, or if we're not in the
        // adjustment space and we hit a non-empty tile.
        auto tile =
            space == Vec2I{} ? primaryTileResult : worldServer_.get_server_tile(spacePosition);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        auto const& spaceTile = tile->get();
        if (spaceTile.rootSource || (!canAdjust && spaceTile.foreground != EMPTY_MATERIAL_ID &&
                                     spaceTile.foreground != NULL_MATERIAL_ID))
            return {};
    }

    // Check all the roots outside of the adjustment limit
    for (auto const& root : roots) {
        if (within_plant_adjustment(root))
            continue;
        auto tile = worldServer_.get_server_tile(position + root);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!is_connectable_material(tile->get().foreground))
            return {};
    }

    // Clear all the necessary blocks within the adjustment limit
    std::shared_ptr<MaterialDatabase const> materials;
    auto collisionFor = [&](MaterialId material) -> std::expected<CollisionKind, StarException> {
        if (!materials) {
            auto database = content.get<MaterialDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            materials = std::move(*database);
        }
        return materials->material_collision_kind(material);
    };
    for (auto const& space : spaces) {
        if (!within_plant_adjustment(space))
            continue;

        auto tile = worldServer_.modify_server_tile(position + space);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return {};
        auto& spaceTile = (*tile)->get();
        if (is_connectable_material(spaceTile.foreground))
            spaceTile = primaryTile;
        if (adjustBackground)
            spaceTile.background = EMPTY_MATERIAL_ID;
        spaceTile.collision = CollisionKind::None;
        auto collision = collisionFor(spaceTile.foreground);
        if (!collision)
            return std::unexpected(std::move(collision.error()));
        spaceTile.update_collision(*collision);
    }

    // Make all the root blocks a real material based on the primary root.
    std::optional<CollisionKind> rootCollision;
    for (auto const& root : roots) {
        auto tile = worldServer_.modify_server_tile(position + root);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return {};
        auto& supportTile = (*tile)->get();
        if (is_real_material(supportTile.foreground))
            continue;
        supportTile = rootTile;
        if (!rootCollision) {
            auto collision = collisionFor(rootTile.foreground);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            rootCollision = *collision;
        }
        supportTile.update_collision(*rootCollision);
    }
    if (auto positioned = plant->set_tile_position(position); !positioned)
        return positioned;
    return worldServer_.add_entity(plant);
}

std::expected<void, StarException>
DungeonGeneratorWorld::place_biome_items_(ContentSnapshot const& content, Vec2I const& pos,
                                          List<BiomeItemPlacement>& potentialItems) {
    if (!prepare_)
        if (auto signalled = worldServer_.signal_region(RectI::with_size(pos, {1, 1})); !signalled)
            return std::unexpected(std::move(signalled.error()));
    auto const worldTemplate = worldServer_.world_template();
    std::sort(potentialItems.begin(), potentialItems.end(), std::less<BiomeItemPlacement>());
    BiomeResources resources{content, prepare_};
    for (auto const& placement : potentialItems) {
        auto seed = worldTemplate->seed_for(placement.position[0], placement.position[1]);
        if (auto placed =
                place_biome_item(resources, worldServer_, placement, seed,
                                 [this, &content](auto const& plant, Vec2I const& position) {
                                     return place_plant_(content, plant, position);
                                 });
            !placed)
            return placed;
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::add_drop(Vec2F const& position,
                                                                   ItemDescriptor const& item) {
    {
        auto dropResult = ItemDrop::create_randomized_drop(worldServer_.root(), item, position);
        if (!dropResult)
            return std::unexpected(std::move(dropResult.error()));
        if (auto operationResult = worldServer_.add_entity((*dropResult)); !operationResult)
            return operationResult;
    }

    return {};
}

namespace {
// Preparation has no world hooks. Once add_entity starts, even a content
// error can follow a script side effect, so never recover across that call.
std::expected<std::shared_ptr<Entity>, StarException>
prepare_dungeon_npc(Vec2F position, NpcDatabase const& database, NpcVariant variant) {
    auto npc = database.create_npc(std::move(variant));
    if (!npc)
        return std::unexpected(std::move(npc.error()));
    auto offset = (*npc)->feet_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    (*npc)->set_position(position - *offset);
    return std::move(*npc);
}

std::expected<std::shared_ptr<Entity>, StarException>
prepare_dungeon_monster(Vec2F position, MonsterDatabase const& database, MonsterVariant variant) {
    auto monster = database.create_monster(std::move(variant));
    if (!monster)
        return std::unexpected(std::move(monster.error()));
    (*monster)->set_position(position);
    return std::move(*monster);
}

// Only local patrol, shop and furniture settings may accompany persistent.
// Unknown extensions might assign an identity or start a quest at init.
bool local_resident_settings(JsonObject const& overrides) {
    if (overrides.size() == 1)
        return true;
    auto script = overrides.find("scriptConfig");
    if (overrides.size() != 2 || script == overrides.end())
        return false;
    auto config = script->second.object_ref();
    if (!config)
        return false;
    for (auto const& [key, value] : config->get()) {
        if (key == "noticePlayersRadius")
            continue;
        auto fields = value.object_ref();
        if (!fields)
            return false;
        auto only = [&](std::initializer_list<std::string_view> allowed) {
            return std::ranges::all_of(fields->get(), [&](auto const& field) {
                return std::ranges::contains(allowed, std::string_view(field.first.utf8()));
            });
        };
        if (key == "merchant") {
            if (!only({"storeRadius", "categories", "priceVarianceRange", "numItems"}))
                return false;
        } else if (key == "guard") {
            if (!only({"patrolDistance"}))
                return false;
        } else if (key == "sit") {
            if (!only({"searchRadius", "moveTimeLimit"}))
                return false;
        } else if (key == "sleep") {
            if (!only({"searchRadius", "moveToBedTimeLimit"}))
                return false;
        } else if (key != "work" || !only({"searchDistance"})) {
            return false;
        }
    }
    return true;
}
}  // namespace

std::expected<void, StarException> DungeonGeneratorWorld::spawn_npc(Vec2F const& position,
                                                                    Json const& parameters) {
    auto const& services = worldServer_.services();
    auto kindResult = parameters.get<String>("kind");
    if (!kindResult)
        return std::unexpected(std::move(kindResult.error()));
    auto kind = std::move((*kindResult));
    auto binding = services.content.pin();
    // Keep bespoke brushes (including identity, quest or script overrides)
    // synchronous. A sector which already completed will never finalize again.
    auto pendingSector = [&]() -> std::optional<WorldStorage::Sector> {
        if (actors_ != Actors::OnActivation || has_dungeon_identity(parameters))
            return {};
        auto& storage = *worldServer_.persistence_.storage;
        auto sector =
            storage.sector_for_position(Vec2I::floor(worldServer_.geometry().xwrap(position)));
        if (sector && storage.sector_generation_level(*sector) >= SectorGenerationLevel::Complete)
            return {};
        return sector;
    };
    auto defer =
        [&](WorldStorage::Sector sector, bool npc,
            std::expected<Json, StarException> variant) -> std::expected<void, StarException> {
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        worldServer_.metadata_.dungeonActors[sector].waiting.push_back(
            {worldServer_.geometry().xwrap(position), npc, std::move(*variant)});
        if (generation::gDetails)
            ++generation::gDetails->deferredActors;
        return {};
    };
    auto failed = [&](String const& type, StarException&& error,
                      bool required = false) -> std::expected<void, StarException> {
        auto overrides = parameters.find("parameters");
        if (required || worldServer_.is_floating_dungeon_world_() ||
            !recoverable_actor_content_error(error) || has_dungeon_identity(parameters) ||
            !overrides || (*overrides && has_dungeon_identity((*overrides)->get())))
            return std::unexpected(std::move(error));
        return skip_dungeon_entity(worldServer_, kind.utf8(), type, position, error);
    };
    if (auto isNpc = [&]() -> std::expected<bool, StarException> {
            auto kindMatch = kind.equals("npc", String::CaseInsensitive);
            if (!kindMatch)
                return kindMatch;
            return static_cast<bool>(*kindMatch);
        }();
        !isNpc)
        return std::unexpected(std::move(isNpc.error()));
    else if (*isNpc) {
        auto npcDatabaseResult = binding.snapshot().get<NpcDatabase>();
        if (!npcDatabaseResult)
            return std::unexpected(std::move(npcDatabaseResult.error()));
        auto npcDatabase = std::move((*npcDatabaseResult));
        auto seedResult = parameters.get<std::uint64_t>("seed", services.random.next_u64());
        if (!seedResult)
            return std::unexpected(std::move(seedResult.error()));
        std::uint64_t seed = *seedResult;
        auto speciesResult = parameters.get<String>("species");
        if (!speciesResult)
            return std::unexpected(std::move(speciesResult.error()));
        String species = std::move((*speciesResult));
        auto typeNameResult = parameters.get<String>("typeName", "default");
        if (!typeNameResult)
            return std::unexpected(std::move(typeNameResult.error()));
        String typeName = std::move((*typeNameResult));
        auto uniqueParametersResult = parameters.get<JsonObject>("parameters", {});
        if (!uniqueParametersResult)
            return std::unexpected(std::move(uniqueParametersResult.error()));
        JsonObject uniqueParameters = std::move((*uniqueParametersResult));
        if (!uniqueParameters.contains("persistent"))
            uniqueParameters["persistent"] = true;
        auto threatResult = worldServer_.threat_level();
        if (!threatResult)
            return std::unexpected(std::move(threatResult.error()));
        generation::DetailScope stage(generation::Detail::Variant);
        auto variantResult = npcDatabase->generate_npc_variant(species, typeName, (*threatResult),
                                                               seed, uniqueParameters);
        if (!variantResult)
            return failed(typeName, std::move(variantResult.error()));
        auto config = variantResult->scriptConfig.object_ref();
        bool required = variantResult->keepAlive || (config && config->get().contains("uniqueId"));
        if (variantResult->persistent && !required && local_resident_settings(uniqueParameters)) {
            if (auto sector = pendingSector()) {
                stage.next(generation::Detail::ResidentSave);
                if (generation::gDetails && uniqueParameters.size() > 1)
                    ++generation::gDetails->tunedResidents;
                return defer(*sector, true, npcDatabase->write_npc_variant_to_json(*variantResult));
            }
        }
        stage.next(generation::Detail::ActorCreate);
        auto prepared = prepare_dungeon_npc(position, *npcDatabase, std::move(*variantResult));
        if (!prepared)
            return failed(typeName, std::move(prepared.error()), required);
        return worldServer_.add_entity(*prepared);
    } else if (auto isMonster = [&]() -> std::expected<bool, StarException> {
                   auto kindMatch = kind.equals("monster", String::CaseInsensitive);
                   if (!kindMatch)
                       return kindMatch;
                   return static_cast<bool>(*kindMatch);
               }();
               !isMonster)
        return std::unexpected(std::move(isMonster.error()));
    else if (*isMonster) {
        auto database = binding.snapshot().get<MonsterDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto seed = parameters.get<std::uint64_t>("seed", services.random.next_u64());
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        auto typeName = parameters.get<String>("typeName");
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        auto uniqueParameters = parameters.get<JsonObject>("parameters", {});
        if (!uniqueParameters)
            return std::unexpected(std::move(uniqueParameters.error()));
        if (!uniqueParameters->contains("persistent"))
            (*uniqueParameters)["persistent"] = true;
        auto sector = uniqueParameters->size() == 1 ? pendingSector() : std::nullopt;
        generation::DetailScope stage(generation::Detail::Variant);
        auto variant = (*database)->monster_variant(*typeName, *seed, std::move(*uniqueParameters));
        if (!variant)
            return failed(*typeName, std::move(variant.error()));
        bool required = has_dungeon_identity(variant->parameters);
        if (sector && variant->persistent && !required) {
            stage.next(generation::Detail::ResidentSave);
            return defer(*sector, false, (*database)->write_monster_variant_to_json(*variant));
        }
        stage.next(generation::Detail::ActorCreate);
        auto prepared = prepare_dungeon_monster(position, **database, std::move(*variant));
        if (!prepared)
            return failed(*typeName, std::move(prepared.error()), required);
        return worldServer_.add_entity(*prepared);
    }
    return std::unexpected(StarException(Star::format("Unknown spawnable kind '{}'", kind)));
}

std::expected<void, StarException>
WorldServer::activate_dungeon_actors_(WorldStorage::Sector const& sector, bool single) {
    auto& pending = metadata_.dungeonActors;
    auto it = pending.find(sector);
    if (it == pending.end() || it->second.activating)
        return {};

    // A synchronous load can originate in a client's packet. Residents, like
    // the terrain that owns them, are authored by the server.
    OperationScope generationOrigin(*this, {});
    auto& population = it->second;
    population.activating = true;
    auto finish = make_scope_exit([&] {
        if (population.waiting.empty())
            pending.erase(it);
        else
            population.activating = false;
    });
    auto binding = services().content.pin();
    while (!population.waiting.empty()) {
        generation::Scope profile(generation::Stage::Population);
        // The saved variant owns the original seed, identity, gear and level.
        // Keep the uncommitted suffix available to saves and generation retries.
        auto const& actor = population.waiting.front();
        bool skipped = false;
        auto failed = [&](StarException&& error) -> std::expected<void, StarException> {
            if (is_floating_dungeon_world_() || !recoverable_actor_content_error(error))
                return std::unexpected(std::move(error));
            skipped = true;
            std::string_view typeKey = actor.npc ? "typeName" : "type";
            auto type = actor.variant.get<String>(typeKey);
            return services()
                .logger
                .warn_exception(Star::format("Skipping dormant dungeon {} '{}' at {} in sector {}",
                                             actor.npc ? "NPC" : "monster",
                                             type.value_or("<unknown>"), actor.position, sector),
                                ExceptionDiagnostic(error));
        };
        auto publish = [&](std::expected<std::shared_ptr<Entity>, StarException> prepared) {
            if (!prepared)
                return failed(std::move(prepared.error()));
            return add_entity(*prepared);
        };
        auto restore = [&]() -> std::expected<void, StarException> {
            generation::DetailScope stage(generation::Detail::ActorDecode);
            if (actor.npc) {
                auto database = binding.snapshot().get<NpcDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto variant = (*database)->read_npc_variant_from_json(actor.variant);
                if (!variant)
                    return failed(std::move(variant.error()));
                stage.next(generation::Detail::ActorCreate);
                return publish(
                    prepare_dungeon_npc(actor.position, **database, std::move(*variant)));
            }
            auto database = binding.snapshot().get<MonsterDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto variant = (*database)->read_monster_variant_from_json(actor.variant);
            if (!variant)
                return failed(std::move(variant.error()));
            stage.next(generation::Detail::ActorCreate);
            return publish(
                prepare_dungeon_monster(actor.position, **database, std::move(*variant)));
        };
        if (auto result = restore(); !result)
            return std::unexpected(
                std::move(result.error())
                    .with_context(Star::format("Activating dungeon {} at {}",
                                               actor.npc ? "NPC" : "monster", actor.position)));
        population.waiting.pop_front();
        if (!skipped && generation::gDetails)
            ++generation::gDetails->activatedActors;
        if (single)
            break;
    }
    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::spawn_stagehand(Vec2F const& position,
                                                                          Json const& definition) {
    auto binding = worldServer_.services().content.pin();
    auto database = binding.snapshot().get<StagehandDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto type = definition.get<String>("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto parameters = definition.get("parameters", Json());
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto stagehand = (*database)->create_stagehand(*type, *parameters);
    if (!stagehand) {
        if (!worldServer_.is_floating_dungeon_world_() && !has_dungeon_identity(definition) &&
            !has_dungeon_identity(*parameters) &&
            recoverable_content_error<MapException>(stagehand.error()))
            return skip_dungeon_entity(worldServer_, "stagehand", *type, position,
                                       stagehand.error());
        return std::unexpected(std::move(stagehand.error()));
    }
    (*stagehand)->set_position(position);
    return worldServer_.add_entity(std::move(*stagehand));
}

std::expected<void, StarException> DungeonGeneratorWorld::set_liquid(Vec2I const& pos,
                                                                     LiquidStore const& liquid) {
    auto tileResult = worldServer_.modify_server_tile(pos);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto tile = *tileResult;
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((tile));
    }
    if (tile)
        tile->get().liquid = liquid;

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_player_start(Vec2F const& startPosition) {
    worldServer_.set_player_start(startPosition);

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::connect_wire_group(List<Vec2I> const& wireGroup) {
    auto const& services = worldServer_.services();
    SmallVector<WireConnection, 4> outbounds;
    SmallVector<WireConnection, 4> inbounds;

    for (auto entry : wireGroup) {
        auto before = inbounds.size() + outbounds.size();
        Vec2F positionCenter = center_of_tile(entry);
        RectF bounds = {positionCenter - Vec2F(16, 16), positionCenter + Vec2F(16, 16)};
        auto collect = [&](auto const& owner) -> std::expected<void, StarException> {
            auto wire = as_ref<WireEntity>(*owner);
            if (!wire)
                return {};
            auto const& entity = wire->get();
            for (auto direction : {WireDirection::Input, WireDirection::Output}) {
                auto count = entity.node_count(direction);
                if (!count)
                    continue;
                auto location = entity.tile_position();
                auto& matches = direction == WireDirection::Input ? inbounds : outbounds;
                for (std::size_t i = 0; i < count; ++i) {
                    auto offset = entity.node_position({.direction = direction, .nodeIndex = i});
                    if (!offset)
                        return std::unexpected(std::move(offset.error()));
                    if (location + *offset == entry)
                        matches.push_back(
                            WireConnection{.entityLocation = location, .nodeIndex = i});
                }
            }
            return {};
        };
        if (auto scanned = worldServer_.for_each_entity(bounds, collect); !scanned)
            return scanned;
        if (before == inbounds.size() + outbounds.size()) {
            if (auto logged = services.logger.warn("Dungeon wire endpoint not found. {}", entry);
                !logged)
                return logged;
        }
    }

    if (outbounds.empty() || inbounds.empty())
        return services.logger.warn("Dungeon wires did not make a circuit.");

    // Connection callbacks may change the world. Resolve the first occupant at
    // each original lookup point, including repeated inputs across outputs.
    for (auto const& outbound : outbounds) {
        auto outputEntities = worldServer_.at_tile<WireEntity>(outbound.entityLocation);
        if (!outputEntities)
            return std::unexpected(std::move(outputEntities.error()));
        auto outputEntity = (*outputEntities).first();
        if (!outputEntity)
            return std::unexpected(std::move(outputEntity.error()));
        auto out = std::move(outputEntity->get());
        for (auto const& inbound : inbounds) {
            auto inputEntities = worldServer_.at_tile<WireEntity>(inbound.entityLocation);
            if (!inputEntities)
                return std::unexpected(std::move(inputEntities.error()));
            auto inputEntity = (*inputEntities).first();
            if (!inputEntity)
                return std::unexpected(std::move(inputEntity.error()));
            auto in = std::move(inputEntity->get());
            {
                if (auto inputConnectionAdded =
                        in->add_node_connection({.direction = WireDirection::Input,
                                                 .nodeIndex = inbound.nodeIndex},
                                                outbound);
                    !inputConnectionAdded)
                    return inputConnectionAdded;
            }
            {
                if (auto outputConnectionAdded =
                        out->add_node_connection({.direction = WireDirection::Output,
                                                  .nodeIndex = outbound.nodeIndex},
                                                 inbound);
                    !outputConnectionAdded)
                    return outputConnectionAdded;
            }
        }
    }

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_foreground_mod(Vec2I const& position, ModId mod, MaterialHue hueShift) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = *tileResult)
        paint_dungeon_mod(tile->get(), TileLayer::Foreground, {mod, hueShift});

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueShift) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = *tileResult)
        paint_dungeon_mod(tile->get(), TileLayer::Background, {mod, hueShift});

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::set_tile_protection(DungeonId dungeonId,
                                                                              bool isProtected) {
    {
        if (auto operationResult = worldServer_.set_tile_protection(dungeonId, isProtected);
            !operationResult)
            return operationResult;
    }

    return {};
}

std::expected<bool, StarException> DungeonGeneratorWorld::check_solid(Vec2I const& position,
                                                                      TileLayer layer) {
    auto tileResult = worldServer_.get_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto const& tile = std::move(tileResult->get());
    return tile.material(layer) != EMPTY_MATERIAL_ID && tile.material(layer) != NULL_MATERIAL_ID;
}

std::expected<bool, StarException> DungeonGeneratorWorld::check_open(Vec2I const& position,
                                                                     TileLayer layer) {
    auto tileResult = worldServer_.get_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto const& tile = std::move(tileResult->get());
    return tile.material(layer) == EMPTY_MATERIAL_ID || tile.material(layer) == NULL_MATERIAL_ID;
}

std::expected<bool, StarException>
DungeonGeneratorWorld::check_ocean_liquid(Vec2I const& position) {
    return dungeon_ocean_at(*worldServer_.world_template(), position);
}

std::expected<DungeonId, StarException>
DungeonGeneratorWorld::get_dungeon_id_at(Vec2I const& position) {
    auto tileResult = worldServer_.get_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto dungeonId = tileResult->get().dungeonId;

    return dungeonId;
}

std::expected<void, StarException> DungeonGeneratorWorld::set_dungeon_id_at(Vec2I const& position,
                                                                            DungeonId dungeonId) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = *tileResult)
        tile->get().dungeonId = dungeonId;

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::clear_tile_entities(RectI const& bounds, Set<Vec2I> const& positions,
                                           bool clearAnchoredObjects) {
    auto entitiesResult =
        worldServer_.entity_query(RectF(bounds).padded(1), entity_type_filter<TileEntity>());
    if (!entitiesResult)
        return std::unexpected(std::move(entitiesResult.error()));
    auto entities = std::move((*entitiesResult));
    auto geometry = worldServer_.geometry();
    entities.filter(
        [&positions, geometry, clearAnchoredObjects](std::shared_ptr<Entity> const& entity) {
            auto tileEntity = as<TileEntity>(entity);
            for (auto pos : tileEntity->spaces()) {
                if (positions.contains(geometry.xwrap(pos + tileEntity->tile_position())))
                    return true;
            }
            if (clearAnchoredObjects) {
                for (auto pos : tileEntity->roots()) {
                    if (positions.contains(geometry.xwrap(pos + tileEntity->tile_position())))
                        return true;
                }
                if (auto object = as<Object>(entity)) {
                    for (auto pos : object->anchor_positions()) {
                        if (positions.contains(geometry.xwrap(pos)))
                            return true;
                    }
                }
            }

            return false;
        });

    for (auto const& entity : entities) {
        if (auto entityRemoved = worldServer_.remove_entity(entity->entity_id(), false);
            !entityRemoved)
            return entityRemoved;
    }

    return {};
}

SpawnerWorld::SpawnerWorld(WorldServer& worldServer) : worldServer_(worldServer) {}

WorldGeometry SpawnerWorld::geometry() const {
    return worldServer_.geometry();
}

std::expected<bool, StarException> SpawnerWorld::signal_region(RectF const& region) const {
    return worldServer_.signal_region(RectI::integral(region));
}

std::expected<CollisionKind, StarException> SpawnerWorld::collision(Vec2I const& position) const {
    auto tile = worldServer_.get_server_tile(position + Vec2I(0, 1));
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    return tile->get().collision;
}

std::expected<bool, StarException> SpawnerWorld::is_free_space(RectF const& area) const {
    auto collides = worldServer_.poly_collision(PolyF(area));
    if (!collides)
        return collides;
    return !*collides;
}

std::expected<bool, StarException> SpawnerWorld::is_background_empty(Vec2I const& position) const {
    auto tile = worldServer_.get_server_tile(position);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    return tile->get().background == EMPTY_MATERIAL_ID;
}

LiquidLevel SpawnerWorld::liquid_level(Vec2I const& position) const {
    return worldServer_.liquid_level(position);
}

std::expected<bool, StarException> SpawnerWorld::spawning_prohibited(RectF const& area) const {
    auto region = RectI::integral(area);

    // Don't spawn the entity if its region overlaps with a dungeon.
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            auto tileResult = worldServer_.get_server_tile({x, y});
            if (!tileResult)
                return std::unexpected(std::move(tileResult.error()));
            auto const& tile = tileResult->get();
            if (tile.get_collision() == CollisionKind::Null || tile.dungeonId != NO_DUNGEON_ID)
                return true;
        }
    }
    return false;
}

std::uint64_t SpawnerWorld::spawn_seed() const {
    return worldServer_.world_template()->world_seed();
}

std::expected<std::shared_ptr<SpawnProfile const>, StarException>
SpawnerWorld::spawn_profile(Vec2F const& position) const {
    auto tilePosition = Vec2I::floor(position);
    // Block biomes, unlike environment biomes, include detached biomes.
    auto biome = worldServer_.world_template()->block_biome(tilePosition[0], tilePosition[1]);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    if (!*biome)
        return {};

    // Dungeons, including player-built areas, are immune from spawning.
    auto tile = worldServer_.get_server_tile(tilePosition);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (tile->get().dungeonId != NO_DUNGEON_ID)
        return {};

    // The alias retains this biome even after its world layout is replaced.
    auto const& profile = (*biome)->spawnProfile;
    return std::shared_ptr<SpawnProfile const>(std::move(*biome), std::addressof(profile));
}

float SpawnerWorld::day_level() const {
    return worldServer_.sky()->day_level();
}

std::expected<float, StarException> SpawnerWorld::threat_level() const {
    return worldServer_.threat_level();
}

std::expected<EntityId, StarException>
SpawnerWorld::spawn_entity(std::shared_ptr<Entity> entity) const {
    if (auto added = worldServer_.add_entity(entity); !added)
        return std::unexpected(std::move(added.error()));
    return entity->entity_id();
}

std::expected<void, StarException> SpawnerWorld::despawn_entity(EntityId entityId) {
    return worldServer_.remove_entity(entityId, false);
}

std::shared_ptr<Entity> SpawnerWorld::get_entity(EntityId entityId) const {
    return worldServer_.entity(entityId);
}

std::expected<void, StarException>
WorldGenerator::generate_base_wave(WorldStorage& storage, std::span<Sector const> sectors) {
    for (auto sector : sectors)
        bypass_plan_(sector);
    OperationScope generation(worldServer_, {});
    auto binding = worldServer_.services().content.pin();
    generation::Scope profile(generation::Stage::Base);
    return prepare_tiles_(binding.snapshot(), storage, sectors);
}

std::expected<void, StarException>
WorldGenerator::generate_sector_level(WorldStorage& worldStorage, Sector const& sector,
                                      SectorGenerationLevel generationLevel) {
    if (generationLevel == SectorGenerationLevel::MicroDungeons) {
        auto advanced =
            advance_micro_dungeons(worldStorage, sector, generation::Clock::time_point::max());
        if (!advanced)
            return std::unexpected(std::move(advanced.error()));
        return {};
    }
    // A client request can synchronously load a sector, not author its contents.
    OperationScope generation(worldServer_, {});
    auto binding = worldServer_.services().content.pin();
    if (generationLevel == SectorGenerationLevel::BaseTiles) {
        bypass_plan_(sector);
        generation::Scope profile(generation::Stage::Base);
        {
            if (auto prepared =
                    prepare_tiles_(binding.snapshot(), worldStorage, std::span(&sector, 1));
                !prepared)
                return prepared;
        }
    } else if (generationLevel == SectorGenerationLevel::CaveLiquid) {
        generation::Scope profile(generation::Stage::Liquid);
        if (!worldStorage.floating_dungeon_world()) {
            if (auto generated = generate_cave_liquid_(binding.snapshot(), worldStorage, sector);
                !generated)
                return generated;
        }
    } else if (generationLevel == SectorGenerationLevel::Finalize) {
        generation::Scope profile(generation::Stage::Finalize);
        if (!worldStorage.floating_dungeon_world()) {
            if (auto prepared = prepare_sector_(binding.snapshot(), worldStorage, sector);
                !prepared)
                return prepared;
        } else {
            if (auto prepared =
                    prepare_sector_biome_blocks_(binding.snapshot(), worldStorage, sector);
                !prepared)
                return prepared;
        }
        {
            if (auto activated = worldServer_.activate_liquid_region(
                    worldStorage.tile_array()->sector_region(sector));
                !activated)
                return activated;
        }
    }

    return {};
}

bool WorldGenerator::population_pending(Sector const& sector) const {
    return worldServer_.metadata_.dungeonActors.contains(sector);
}

std::expected<void, StarException> WorldGenerator::populate_sector(Sector const& sector) {
    return worldServer_.activate_dungeon_actors_(sector, false);
}

std::expected<void, StarException>
WorldGenerator::sector_load_level_changed(WorldStorage& worldStorage, Sector const& sector,
                                          SectorLoadLevel loadLevel) {
    if (loadLevel != SectorLoadLevel::Loaded)
        candidates_.erase(sector);
    if (loadLevel == SectorLoadLevel::Loaded) {
        if (worldStorage.sector_generation_level(sector) == SectorGenerationLevel::Complete) {
            if (auto activated = worldServer_.activate_liquid_region(
                    worldStorage.tile_array()->sector_region(sector));
                !activated)
                return activated;
        }
    }

    return {};
}

std::expected<void, StarException> WorldGenerator::terraform_sector(WorldStorage& worldStorage,
                                                                    Sector const& sector) {
    auto binding = worldServer_.services().content.pin();
    return reapply_biome_(binding.snapshot(), worldStorage, sector);
}

std::expected<void, StarException>
WorldGenerator::init_entity(WorldStorage&, EntityId entityId,
                            std::shared_ptr<Entity> const& entity) {
    OperationScope restore(worldServer_, {});
    if (auto initialized =
            init_entity_with_context(*entity, worldServer_, entityId, EntityMode::Master);
        !initialized)
        return initialized;
    if (auto tileEntity = as<TileEntity>(entity)) {
        auto tiles = worldServer_.update_tile_entity_tiles(*tileEntity, false, false);
        if (!tiles)
            return std::unexpected(with_entity_context(std::move(tiles.error()), *entity, "init"));
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::destruct_entity(WorldStorage&, std::shared_ptr<Entity> const& entity) {
    if (entity->is_slave())
        return std::unexpected(
            with_entity_context(StarException("Cannot destruct slave entity in WorldStorage, "
                                              "something has gone wrong!"),
                                *entity, "uninit"));
    if (auto tileEntity = as<TileEntity>(entity)) {
        auto tiles = worldServer_.update_tile_entity_tiles(*tileEntity, true, false);
        if (!tiles)
            return std::unexpected(
                with_entity_context(std::move(tiles.error()), *entity, "uninit"));
    }
    return uninit_entity_with_context(*entity);
}

std::expected<bool, StarException>
WorldGenerator::entity_keep_alive(WorldStorage&, std::shared_ptr<Entity> const& entity) const {
    return entity->is_slave() || (entity->is_master() && entity->keep_alive());
}

std::expected<bool, StarException>
WorldGenerator::entity_persistent(WorldStorage&, std::shared_ptr<Entity> const& entity) const {
    return entity->is_master() && entity->persistent();
}

std::expected<RpcPromise<Vec2I>, StarException>
WorldGenerator::enqueue_placement(List<BiomeItemDistribution> distributions,
                                  std::optional<DungeonId> id) {
    if (std::ranges::none_of(distributions, &BiomeItemDistribution::can_place_micro_dungeon))
        return std::unexpected(StarException("Queued placement cannot produce a microdungeon"));

    auto promise = RpcPromise<Vec2I>::make_pair();
    queuedPlacements_.push_back(
        std::make_shared<QueuedPlacement>(std::move(distributions), id, std::move(promise.second)));
    return std::move(promise.first);
}

static std::expected<void, StarException>
resolve_biome_blocks(MaterialDatabase const& materials,
                     std::shared_ptr<Biome const> const& blockBiome, ServerTile& tile) {
    struct Layer {
        MaterialId material;
        MaterialHue hue;
    };
    auto resolveLayer = [&](MaterialId material, MaterialHue hue) -> Layer {
        if (!is_biome_material(material))
            return {material, hue};
        if (!blockBiome)
            return {EMPTY_MATERIAL_ID, 0};
        auto const& subBlocks = blockBiome->subBlocks;
        auto resolved = material == BIOME_MATERIAL_ID || subBlocks.empty()
                            ? blockBiome->mainBlock
                            : subBlocks[static_cast<std::size_t>(material - BIOME1_MATERIAL_ID) %
                                        subBlocks.size()];
        return {resolved, blockBiome->hue_for_material(resolved)};
    };

    auto foreground = resolveLayer(tile.foreground, tile.foregroundHueShift);
    auto background = resolveLayer(tile.background, tile.backgroundHueShift);
    auto collision =
        biome_foreground_collision(materials, tile.foreground, foreground.material, tile.collision);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    // A failed lookup must leave the original placeholders intact for replay.
    tile.foreground = foreground.material;
    tile.foregroundHueShift = foreground.hue;
    tile.background = background.material;
    tile.backgroundHueShift = background.hue;
    if (!blockBiome) {
        if (is_biome_mod(tile.foregroundMod)) {
            tile.foregroundMod = NO_MOD_ID;
            tile.foregroundModHueShift = 0;
        }
        if (is_biome_mod(tile.backgroundMod)) {
            tile.backgroundMod = NO_MOD_ID;
            tile.backgroundModHueShift = 0;
        }
    }
    tile.update_collision(*collision);

    return {};
}

std::expected<void, StarException> WorldGenerator::replace_biome_blocks(ServerTile& tile) {
    auto materials = worldServer_.services().content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto biome = worldServer_.world_template()->biome(tile.blockBiomeIndex);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    return resolve_biome_blocks(**materials, *biome, tile);
}

namespace {

struct TileNeighborFields {
    MaterialId foreground = EMPTY_MATERIAL_ID;
    MaterialId background = EMPTY_MATERIAL_ID;
};

std::expected<void, StarException> finalize_biome_tile(WorldTemplate const& worldTemplate,
                                                       MaterialDatabase const& materials,
                                                       Vec2I const& position, ServerTile& tile,
                                                       TileNeighborFields const& above,
                                                       TileNeighborFields const& below);

constexpr std::size_t GENERATION_TILE_GRAIN = 128;

struct GenerationTileRange {
    explicit GenerationTileRange(RectI const& rect)
        : xMin(rect.x_min()),
          yMin(rect.y_min()),
          width(rect.width()),
          height(rect.height()) {}

    [[nodiscard]] std::size_t count() const {
        return width > 0 && height > 0
                   ? static_cast<std::size_t>(width) * static_cast<std::size_t>(height)
                   : std::size_t{0};
    }

    [[nodiscard]] Vec2I at(std::size_t index) const {
        auto columnHeight = static_cast<std::size_t>(height);
        return Vec2I{xMin + static_cast<int>(index / columnHeight),
                     yMin + static_cast<int>(index % columnHeight)};
    }

    int xMin;
    int yMin;
    int width;
    int height;
};

TileNeighborFields neighbor_fields(ServerTile const& tile) {
    return TileNeighborFields{tile.foreground, tile.background};
}

struct PreparedBaseTile {
    enum class LiquidAction : std::uint8_t { Keep, Clear, Endless, Filled };

    // Runs cover a column in input order; no per-run world coordinate.
    std::uint16_t length = 1;
    BiomeIndex blockBiomeIndex = NULL_BIOME_INDEX;
    BiomeIndex environmentBiomeIndex = NULL_BIOME_INDEX;
    bool biomeTransition = false;

    bool setForeground = false;
    MaterialId foreground = EMPTY_MATERIAL_ID;
    MaterialColorVariant foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    MaterialHue foregroundHueShift = {};
    bool setForegroundMod = false;
    ModId foregroundMod = NO_MOD_ID;
    MaterialHue foregroundModHueShift = {};

    bool setBackground = false;
    MaterialId background = EMPTY_MATERIAL_ID;
    MaterialColorVariant backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    MaterialHue backgroundHueShift = {};
    bool setBackgroundMod = false;
    ModId backgroundMod = NO_MOD_ID;
    MaterialHue backgroundModHueShift = {};

    LiquidAction liquidAction = LiquidAction::Keep;
    LiquidStore liquid;
};

struct FinalizedTilePatch {
    Vec2I position;
    MaterialId foreground = EMPTY_MATERIAL_ID;
    MaterialHue foregroundHueShift = {};
    ModId foregroundMod = NO_MOD_ID;
    MaterialHue foregroundModHueShift = {};
    MaterialColorVariant foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    MaterialId background = EMPTY_MATERIAL_ID;
    MaterialHue backgroundHueShift = {};
    ModId backgroundMod = NO_MOD_ID;
    MaterialHue backgroundModHueShift = {};
    MaterialColorVariant backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    CollisionKind collision = CollisionKind::Null;
    LiquidStore liquid;
};

std::expected<PreparedBaseTile, StarException>
prepare_base_tile(WorldTemplate const& worldTemplate, WorldTemplate::BlockInfo const& blockInfo,
                  MaterialDatabase const& materials, ServerTile const& source,
                  Vec2I const& position) {
    PreparedBaseTile prepared;
    prepared.blockBiomeIndex = blockInfo.blockBiomeIndex;
    prepared.environmentBiomeIndex = blockInfo.environmentBiomeIndex;
    prepared.biomeTransition = blockInfo.biomeTransition;

    MaterialId foreground = source.foreground;
    if (foreground == NULL_MATERIAL_ID) {
        prepared.setForeground = true;
        prepared.foreground = blockInfo.foreground;
        prepared.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        auto hue =
            worldTemplate.biome_material_hue_shift(blockInfo.blockBiomeIndex, prepared.foreground);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        prepared.foregroundHueShift = *hue;
        auto supportsMod = materials.supports_mod(prepared.foreground, blockInfo.foregroundMod);
        if (!supportsMod)
            return std::unexpected(std::move(supportsMod.error()));
        if (*supportsMod) {
            prepared.setForegroundMod = true;
            prepared.foregroundMod = blockInfo.foregroundMod;
            auto modHue = worldTemplate.biome_mod_hue_shift(blockInfo.blockBiomeIndex,
                                                            prepared.foregroundMod);
            if (!modHue)
                return std::unexpected(std::move(modHue.error()));
            prepared.foregroundModHueShift = *modHue;
        }
        foreground = prepared.foreground;
    }

    MaterialId background = source.background;
    if (background == NULL_MATERIAL_ID) {
        prepared.setBackground = true;
        prepared.background = blockInfo.background;
        prepared.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        auto hue =
            worldTemplate.biome_material_hue_shift(blockInfo.blockBiomeIndex, prepared.background);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        prepared.backgroundHueShift = *hue;
        auto supportsMod = materials.supports_mod(prepared.background, blockInfo.backgroundMod);
        if (!supportsMod)
            return std::unexpected(std::move(supportsMod.error()));
        if (*supportsMod) {
            prepared.setBackgroundMod = true;
            prepared.backgroundMod = blockInfo.backgroundMod;
            auto modHue = worldTemplate.biome_mod_hue_shift(blockInfo.blockBiomeIndex,
                                                            prepared.backgroundMod);
            if (!modHue)
                return std::unexpected(std::move(modHue.error()));
            prepared.backgroundModHueShift = *modHue;
        }
        background = prepared.background;
    }

    // Microdungeons can have painted a prepared border before the rest
    // of this sector is generated. Their drained rooms and pools are final.
    if (!prepared.setForeground && !prepared.setBackground && source.dungeonId != NO_DUNGEON_ID)
        return prepared;
    if (foreground != EMPTY_MATERIAL_ID) {
        prepared.liquidAction = PreparedBaseTile::LiquidAction::Clear;
        prepared.liquid = LiquidStore();
    } else if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID &&
               position[1] < blockInfo.oceanLiquidLevel) {
        float pressure =
            static_cast<float>(static_cast<std::int64_t>(blockInfo.oceanLiquidLevel) - position[1]);
        if (background == EMPTY_MATERIAL_ID) {
            prepared.liquidAction = PreparedBaseTile::LiquidAction::Endless;
            prepared.liquid = LiquidStore::endless(blockInfo.oceanLiquid, pressure);
        } else if (blockInfo.encloseLiquids) {
            prepared.liquidAction = PreparedBaseTile::LiquidAction::Filled;
            prepared.liquid = LiquidStore::filled(blockInfo.oceanLiquid, 1.0f, pressure);
        }
    }
    return prepared;
}

void commit_base_tile(ServerTile& tile, PreparedBaseTile const& prepared) {
    tile.blockBiomeIndex = prepared.blockBiomeIndex;
    tile.environmentBiomeIndex = prepared.environmentBiomeIndex;
    tile.biomeTransition = prepared.biomeTransition;
    if (prepared.setForeground) {
        tile.foreground = prepared.foreground;
        tile.foregroundColorVariant = prepared.foregroundColorVariant;
        tile.foregroundHueShift = prepared.foregroundHueShift;
    }
    if (prepared.setForegroundMod) {
        tile.foregroundMod = prepared.foregroundMod;
        tile.foregroundModHueShift = prepared.foregroundModHueShift;
    }
    if (prepared.setBackground) {
        tile.background = prepared.background;
        tile.backgroundColorVariant = prepared.backgroundColorVariant;
        tile.backgroundHueShift = prepared.backgroundHueShift;
    }
    if (prepared.setBackgroundMod) {
        tile.backgroundMod = prepared.backgroundMod;
        tile.backgroundModHueShift = prepared.backgroundModHueShift;
    }
    if (prepared.liquidAction != PreparedBaseTile::LiquidAction::Keep)
        tile.liquid = prepared.liquid;
}

// Probe tiles are normal base terrain, never a completed sector. They use
// the same material, hue and liquid rules as the parallel base pass. Later
// probes see the first committed sample, including any subsequent paint.
std::expected<void, StarException> prepare_border_tile(WorldTemplate const& planet,
                                                       MaterialDatabase const& materials,
                                                       WorldTemplate::BlockSampler& samples,
                                                       Vec2I wrapped, ServerTile& tile) {
    auto block = samples.block_info(wrapped.x(), wrapped.y());
    if (!block)
        return std::unexpected(std::move(block.error()));
    auto prepared = prepare_base_tile(planet, *block, materials, tile, wrapped);
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    commit_base_tile(tile, *prepared);
    if (generation::gProfile)
        ++generation::gProfile->borderTiles;
    return {};
}

std::expected<void, StarException> prepare_border(WorldTemplate const& planet,
                                                  MaterialDatabase const& materials,
                                                  ServerTileSectorArray& tiles,
                                                  RectI const& region) {
    WorldTemplate::BlockSampler samples(planet);
    WorldGeometry geometry(tiles.size());
    return tiles.tile_eval(region,
                           [&](Vec2I const& pos,
                               ServerTile& tile) -> std::expected<void, StarException> {
                               if (tile.foreground != NULL_MATERIAL_ID &&
                                   tile.background != NULL_MATERIAL_ID)
                                   return {};
                               return prepare_border_tile(planet, materials, samples,
                                                          geometry.xwrap(pos), tile);
                           });
}

std::expected<TileNeighborFields, StarException>
resolved_neighbor_fields(WorldTemplate const& worldTemplate, MaterialDatabase const& materials,
                         ServerTileSectorArray const& tiles, Vec2I const& position) {
    if (!tiles.tile_loaded(position))
        return neighbor_fields(tiles.tile(position));
    ServerTile resolved = tiles.tile(position);
    auto biomeResult = worldTemplate.biome(resolved.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    if (auto resolvedResult = resolve_biome_blocks(materials, *biomeResult, resolved);
        !resolvedResult)
        return std::unexpected(std::move(resolvedResult.error()));
    return neighbor_fields(resolved);
}

std::expected<FinalizedTilePatch, StarException>
finalized_tile_patch(WorldTemplate const& worldTemplate, WorldTemplate::BlockSampler& samples,
                     MaterialDatabase const& materials, ServerTile const& source,
                     Vec2I const& position, TileNeighborFields const& above,
                     TileNeighborFields const& below, bool adjustLiquidAndColor) {
    ServerTile computed = source;
    if (adjustLiquidAndColor) {
        if (computed.liquid.source) {
            auto blockInfoResult = samples.block_info(position[0], position[1]);
            if (!blockInfoResult)
                return std::unexpected(std::move(blockInfoResult.error()));
            auto const& blockInfo = *blockInfoResult;
            if (!is_real_dungeon(computed.dungeonId) && computed.background != EMPTY_MATERIAL_ID)
                computed.liquid.source = false;
            if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID &&
                position[1] < blockInfo.oceanLiquidLevel) {
                computed.liquid.pressure = static_cast<float>(
                    static_cast<std::int64_t>(blockInfo.oceanLiquidLevel) - position[1]);
            }
        }
        if (!is_real_material(computed.foreground))
            computed.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
        if (!is_real_material(computed.background))
            computed.backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
    }
    if (auto finalized =
            finalize_biome_tile(worldTemplate, materials, position, computed, above, below);
        !finalized)
        return std::unexpected(std::move(finalized.error()));

    FinalizedTilePatch patch;
    patch.position = position;
    patch.foreground = computed.foreground;
    patch.foregroundHueShift = computed.foregroundHueShift;
    patch.foregroundMod = computed.foregroundMod;
    patch.foregroundModHueShift = computed.foregroundModHueShift;
    patch.foregroundColorVariant = computed.foregroundColorVariant;
    patch.background = computed.background;
    patch.backgroundHueShift = computed.backgroundHueShift;
    patch.backgroundMod = computed.backgroundMod;
    patch.backgroundModHueShift = computed.backgroundModHueShift;
    patch.backgroundColorVariant = computed.backgroundColorVariant;
    patch.collision = computed.collision;
    patch.liquid = computed.liquid;
    return patch;
}

bool commit_finalized_tile(ServerTile& tile, FinalizedTilePatch const& patch) {
    tile.foreground = patch.foreground;
    tile.foregroundHueShift = patch.foregroundHueShift;
    tile.foregroundMod = patch.foregroundMod;
    tile.foregroundModHueShift = patch.foregroundModHueShift;
    tile.foregroundColorVariant = patch.foregroundColorVariant;
    tile.background = patch.background;
    tile.backgroundHueShift = patch.backgroundHueShift;
    tile.backgroundMod = patch.backgroundMod;
    tile.backgroundModHueShift = patch.backgroundModHueShift;
    tile.backgroundColorVariant = patch.backgroundColorVariant;
    tile.liquid = patch.liquid;
    return tile.update_collision(patch.collision);
}

std::expected<void, StarException>
finalize_sector_tiles(WorldTemplate const& worldTemplate, MaterialDatabase const& materials,
                      ServerTileSectorArray& tiles, RectI const& sectorTiles,
                      SimulationBatches batches, bool adjustLiquidAndColor) {
    GenerationTileRange range(sectorTiles);
    auto const count = range.count();
    if (!count)
        return {};
    auto const slotCount = SimulationBatches::partition_count(count, GENERATION_TILE_GRAIN);
    std::array<List<FinalizedTilePatch>, SimulationBatches::MAX_PARTITIONS> partitions;
    if (auto ran =
            batches.run(count, GENERATION_TILE_GRAIN,
                        [&](std::size_t first, std::size_t last,
                            std::size_t slot) -> std::expected<void, StarException> {
                            auto& output = partitions[slot];
                            output.reserve(last - first);
                            WorldTemplate::BlockSampler samples(worldTemplate);
                            bool haveResolvedBelow = false;
                            TileNeighborFields resolvedBelow;
                            for (std::size_t index = first; index < last; ++index) {
                                Vec2I position = range.at(index);
                                auto const& aboveTile = tiles.tile(position + Vec2I{0, 1});
                                TileNeighborFields above = neighbor_fields(aboveTile);
                                TileNeighborFields below;
                                if (position[1] > range.yMin) {
                                    if (!haveResolvedBelow) {
                                        auto resolved =
                                            resolved_neighbor_fields(worldTemplate, materials,
                                                                     tiles,
                                                                     position + Vec2I{0, -1});
                                        if (!resolved)
                                            return std::unexpected(std::move(resolved.error()));
                                        resolvedBelow = *resolved;
                                    }
                                    below = resolvedBelow;
                                } else {
                                    below = neighbor_fields(tiles.tile(position + Vec2I{0, -1}));
                                }

                                auto const& source = tiles.tile(position);
                                if (!tiles.tile_loaded(position)) {
                                    resolvedBelow = neighbor_fields(source);
                                    haveResolvedBelow = true;
                                    continue;
                                }
                                auto patch = finalized_tile_patch(worldTemplate, samples, materials,
                                                                  source, position, above, below,
                                                                  adjustLiquidAndColor);
                                if (!patch)
                                    return std::unexpected(std::move(patch.error()));
                                resolvedBelow =
                                    TileNeighborFields{patch->foreground, patch->background};
                                haveResolvedBelow = true;
                                output.push_back(*patch);
                            }
                            return {};
                        });
        !ran)
        return ran;

    RectI changed = RectI::null();
    for (std::size_t slot = 0; slot < slotCount; ++slot) {
        for (auto const& patch : partitions[slot]) {
            auto tile = tiles.modify_tile(patch.position);
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile));
            }
            if (!tile)
                continue;
            if (commit_finalized_tile(tile->get(), patch))
                changed.combine(RectI::with_size(patch.position, {1, 1}));
        }
    }
    world_impl::invalidate_collision_cache(tiles, changed);
    return {};
}

std::expected<void, StarException>
collect_sector_biome_placements(WorldTemplate const& worldTemplate,
                                ServerTileSectorArray const& tiles, RectI const& sectorTiles,
                                SimulationBatches batches, List<BiomeItemPlacement>& queue) {
    GenerationTileRange range(sectorTiles);
    auto const count = range.count();
    if (!count)
        return {};
    auto const slotCount = SimulationBatches::partition_count(count, GENERATION_TILE_GRAIN);
    std::array<List<BiomeItemPlacement>, SimulationBatches::MAX_PARTITIONS> partitions;
    auto batch = worldTemplate.block_batch(range.at(0));
    if (!batch)
        return std::unexpected(std::move(batch.error()));
    if (auto ran =
            batches.run(count, GENERATION_TILE_GRAIN,
                        [&](std::size_t first, std::size_t last,
                            std::size_t slot) -> std::expected<void, StarException> {
                            auto& output = partitions[slot];
                            WorldTemplate::BlockSampler samples(*batch);
                            for (std::size_t index = first; index < last; ++index) {
                                Vec2I position = range.at(index);
                                if (tiles.tile(position).dungeonId != NO_DUNGEON_ID)
                                    continue;
                                auto sites = samples.biome_item_sites_at(position);
                                if (!sites)
                                    return std::unexpected(std::move(sites.error()));
                                if (auto sampled =
                                        worldTemplate.append_decorations(position, *sites, output);
                                    !sampled)
                                    return sampled;
                            }
                            return {};
                        });
        !ran)
        return ran;

    std::size_t total = 0;
    for (std::size_t slot = 0; slot < slotCount; ++slot)
        total += partitions[slot].size();
    queue.clear();
    queue.reserve(total);
    for (std::size_t slot = 0; slot < slotCount; ++slot)
        for (auto& placement : partitions[slot])
            queue.push_back(std::move(placement));
    return {};
}

// Only the owner loads sectors. These borrows end before any write, Lua call
// or entity activation. Each task owns a disjoint range of columns and output.
struct BaseInput {
    GenerationTileRange range;
    std::optional<std::reference_wrapper<WorldStorage::TileArray const>> cells;
    WorldTemplate::BlockBatch batch;
    std::size_t first, strips;
};

struct alignas(64) BaseSlice {
    std::size_t input;
    int first, last;
    List<PreparedBaseTile> runs;
    List<WorldTemplate::MicroDungeonItem> trials;
    List<BiomeItemPlacement> decorations;
    bool sampled = false;
};

std::expected<void, StarException> sample_base(BaseInput const& input, WorldTemplate const& planet,
                                               MaterialDatabase const& materials, bool candidates,
                                               BaseSlice& output,
                                               std::stop_token const& stop = {}) {
    static ServerTile const pristine;
    auto const& range = input.range;
    WorldTemplate::BlockSampler samples(input.batch);
    output.runs.reserve(static_cast<std::size_t>(output.last - output.first) * range.height);
    std::array<WorldTemplate::BlockInfo, WORLD_SECTOR_SIZE> column;
    auto blocks = std::span(column).first(range.height);
    output.sampled = candidates;
    for (int x = output.first; x < output.last; ++x) {
        if (stop.stop_requested())
            return {};
        auto ready = static_cast<int>(samples.ready_column(range.xMin + x, range.yMin, blocks));
        bool extending = false;
        for (int y = 0; y < range.height; ++y) {
            Vec2I position{range.xMin + x, range.yMin + y};
            auto const& tile = input.cells ? input.cells->get()(x, y) : pristine;
            if (y >= ready) {
                auto sampled = samples.block_info(position.x(), position.y());
                if (!sampled)
                    return std::unexpected(std::move(sampled.error()));
                blocks[y] = *sampled;
            }
            auto const& block = blocks[y];

            // A fully painted solid outside a dungeon only gets biome fields
            // and a liquid clear. Never merge it with an unpainted run.
            bool solid = tile.foreground != NULL_MATERIAL_ID &&
                         tile.foreground != EMPTY_MATERIAL_ID &&
                         tile.background != NULL_MATERIAL_ID && tile.dungeonId == NO_DUNGEON_ID;
            bool plain =
                tile.foreground == NULL_MATERIAL_ID && tile.background == NULL_MATERIAL_ID &&
                block.foregroundMod == NO_MOD_ID && block.backgroundMod == NO_MOD_ID &&
                (block.oceanLiquid == EMPTY_LIQUID_ID || position.y() >= block.oceanLiquidLevel);
            if ((plain || solid) && extending) {
                auto& run = output.runs.back();
                if (run.setForeground == plain &&
                    (solid ||
                     (run.foreground == block.foreground && run.background == block.background)) &&
                    run.blockBiomeIndex == block.blockBiomeIndex &&
                    run.environmentBiomeIndex == block.environmentBiomeIndex &&
                    run.biomeTransition == block.biomeTransition) {
                    ++run.length;
                    continue;
                }
            }
            auto prepared = prepare_base_tile(planet, block, materials, tile, position);
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
            output.runs.push_back(*prepared);
            extending = plain || solid;
        }
        // A speculative neighbor or rule can fail on a site later painted over.
        // Finish the terrain but leave all candidate work to the live stage.
        for (int y = 0; output.sampled && y < range.height; ++y) {
            Vec2I pos{range.xMin + x, range.yMin + y};
            auto sites = samples.biome_item_sites_at(pos, range.yMin, blocks);
            if (!sites) {
                output.sampled = false;
            } else if (sites->surface || sites->ocean || sites->caveFloor || sites->caveCeiling ||
                       sites->caveBackground) {
                output.sampled = planet.append_micro_dungeons(pos, *sites, output.trials) &&
                                 planet.append_decorations(pos, *sites, output.decorations);
            }
        }
    }
    return {};
}

}  // namespace

// The world owns capacity, not the worker pool. Neither page pins nor live
// candidates may survive a failed join or be retained by another world.
struct WorldGenerator::BaseScratch {
    List<BaseSlice> slices;
};

// One padded sector, including both edges. Index order is Vec2I key order
// (x, then y), even where several keys wrap onto the same physical column.
struct WorldGenerator::CaveFlood {
    static constexpr int STRIDE = 3 * WORLD_SECTOR_SIZE - 1;
    static constexpr int CELLS = STRIDE * STRIDE;
    static_assert(CELLS <= std::numeric_limits<std::uint16_t>::max());
    static_assert(STRIDE <= std::numeric_limits<std::uint8_t>::max());

    std::bitset<CELLS> examined, bad, candidate;
    std::array<std::uint16_t, CELLS> queue;
    std::array<std::uint8_t, CELLS> pressure;
    std::array<std::uint64_t, (CELLS + 63) / 64> roots;

    void reset() {
        examined.reset();
        bad.reset();
        candidate.reset();
        roots.fill(0);
    }

    // Any reverse leak entering a candidate from outside the set must cross
    // one of its three proposed edges. Its predecessor was therefore already
    // rejected. Do not search unrelated air from the entire perimeter.
    int drain_leaks(int count) {
        int leaked = 0;
        auto drain = [&](int id) {
            if (candidate[id]) {
                candidate.reset(id);
                queue[leaked++] = static_cast<std::uint16_t>(id);
            }
        };
        // Compact direct leaks in place before propagating sideways and up.
        for (int i = 0; i < count; ++i) {
            int id = queue[i];
            if (bad[id - STRIDE] || bad[id + STRIDE] || bad[id - 1])
                drain(id);
            else
                roots[id / 64] |= std::uint64_t{1} << (id % 64);
        }
        for (int i = 0; i < leaked; ++i) {
            int id = queue[i];
            drain(id - STRIDE);
            drain(id + STRIDE);
            drain(id + 1);
            roots[id / 64] &= ~(std::uint64_t{1} << (id % 64));
        }
        return leaked;
    }

    // Keep the list of surviving keys independent of the reused BFS queue.
    void each(auto&& visit) const {
        for (std::size_t i = 0; i < roots.size(); ++i)
            for (auto word = roots[i]; word; word &= word - 1)
                visit(static_cast<int>(i * 64) + std::countr_zero(word));
    }
};

namespace {
void sort_trials(List<WorldTemplate::MicroDungeonItem>& trials) {
    std::sort(trials.begin(), trials.end(), [](auto const& a, auto const& b) {
        return std::tie(a.priority, a.queueOrder) < std::tie(b.priority, b.queueOrder);
    });
}
}  // namespace

// Slots are owned by the world turn. Workers receive no storage, live tile,
// entity, script or generator references. Cancellation retains a slot until
// the receiver publishes completion, including rejection before dispatch.
struct WorldGenerator::Planning {
    enum class Outcome { Committed, Reused, Abandoned, Stale, Evicted, Bypassed, Denied };
    struct Job {
        Job(WorldPressure& pressure, Sector key, RectI region)
            : reservation(pressure, 256u << 10),
              sector(key),
              bounds(region) {}
        WorldPressure::Reservation reservation;
        Sector const sector;
        RectI const bounds;
        std::stop_source stop;
        BaseSlice output{};
        List<MicroDungeonFactory::Layout> layouts;
        std::size_t absentTurns = 0;
        bool late = false;
        Outcome cancelled = Outcome::Abandoned;
        std::optional<std::chrono::nanoseconds> cpu;
        bool success = false;
        std::atomic<bool> done{false};

        ExecutionResult compute(WorldTemplate const& snapshot, MaterialDatabase const& materials,
                                std::stop_token const& token) {
            GenerationTileRange range(bounds);
            auto batch = snapshot.block_batch(range.at(0));
            if (!batch)
                return ExecutionStatus::Stopped;
            BaseInput input{range, {}, std::move(*batch), 0, 1};
            output.last = range.width;
            if (!sample_base(input, snapshot, materials, true, output, token) ||
                token.stop_requested())
                return ExecutionStatus::Stopped;
            if (output.sampled && !output.trials.empty()) {
                sort_trials(output.trials);
                auto envelope = bounds.padded(WORLD_SECTOR_SIZE - 1);
                layouts.reserve(output.trials.size());
                for (auto const& trial : output.trials) {
                    if (token.stop_requested())
                        return ExecutionStatus::Stopped;
                    layouts.push_back(MicroDungeonFactory::prepare_layout(envelope, snapshot.size(),
                                                                          trial.position));
                }
            }
            return ExecutionStatus::Succeeded;
        }
    };

    explicit Planning(WorkerScheduler scheduler) : scope(scheduler) {}
    std::weak_ptr<WorldTemplate const> source;
    std::uint64_t revision{}, publication{};
    std::shared_ptr<WorldTemplate const> snapshot;
    std::shared_ptr<MaterialDatabase const> materials;
    std::array<std::shared_ptr<Job>, PLAN_LIMIT> slots;
    ExecutionScope scope;

    bool current(std::shared_ptr<WorldTemplate> const& planet, std::uint64_t version) const {
        return publication == version && revision == planet->block_revision() &&
               source.lock() == planet;
    }

    static constexpr std::size_t INITIAL = 9;
    std::size_t capacity = INITIAL;
    unsigned retired = 0, hits = 0;

    // Only the owner accounts a terminal result, after acquiring done or
    // joining the scope. A cancelled slot can survive several reconciliations.
    void finish(std::shared_ptr<Job>& job, Outcome outcome) {
        bool hit = outcome == Outcome::Committed || outcome == Outcome::Reused;
        hits += hit;
        if (++retired == 16) {
            if (hits < 7)
                capacity = std::max<std::size_t>(4, capacity - 2);
            else if (hits >= 10)
                capacity = std::min(PLAN_LIMIT, capacity + 1);
            retired = hits = 0;
        }
        if (generation::gProfile) {
            auto& p = *generation::gProfile;
            if (job->cpu) {
                ++p.asyncTimed;
                p.asyncCpuNs += job->cpu->count();
                if (!hit)
                    p.asyncLostCpuNs += job->cpu->count();
            }
            p.asyncCancelled += !hit;
            switch (outcome) {
                case Outcome::Committed:
                    ++p.asyncCommitted;
                    break;
                case Outcome::Reused:
                    ++p.asyncReused;
                    break;
                case Outcome::Abandoned:
                    ++p.asyncAbandoned;
                    break;
                case Outcome::Stale:
                    ++p.asyncStale;
                    break;
                case Outcome::Evicted:
                    ++p.asyncEvicted;
                    break;
                case Outcome::Bypassed:
                    ++p.asyncBypassed;
                    break;
                case Outcome::Denied:
                    ++p.asyncDenied;
                    break;
            }
        }
        job.reset();
    }

    void retire(std::shared_ptr<Job>& job, Outcome reason) {
        if (job->stop.request_stop())
            job->cancelled = reason;
        if (job->done.load(std::memory_order_acquire))
            finish(job, job->cancelled);
    }

    void publish(WorldGenerator& owner, Job& job) const {
        auto& output = job.output;
        owner.candidates_.insert_or_assign(job.sector,
                                           Candidates{revision, std::move(output.trials),
                                                      std::move(output.decorations),
                                                      std::move(job.layouts), publication, source});
        owner.candidates_.set_capacity(owner.candidates_.capacity());
    }
};

std::size_t WorldGenerator::plan_capacity() const {
    return planning_ ? planning_->capacity : Planning::INITIAL;
}

void WorldGenerator::cancel_plan(Sector sector) {
    if (planning_)
        for (auto& job : planning_->slots)
            if (job && job->sector == sector)
                planning_->retire(job, Planning::Outcome::Abandoned);
}

void WorldGenerator::bypass_plan_(Sector sector) {
    if (planning_)
        for (auto& job : planning_->slots)
            if (job && job->sector == sector && !job->late)
                planning_->retire(job, Planning::Outcome::Bypassed);
}

void WorldGenerator::reuse_late_plan_(Sector sector) {
    if (!planning_)
        return;
    auto& state = *planning_;
    for (auto& job : state.slots) {
        if (!job || job->sector != sector || !job->late || job->stop.stop_requested())
            continue;
        if (!state.current(worldServer_.world_template(),
                           worldServer_.root().assets_generation())) {
            state.retire(job, Planning::Outcome::Stale);
        } else if (!job->done.load(std::memory_order_acquire)) {
            state.retire(job, Planning::Outcome::Bypassed);
        } else if (!job->success || !job->output.sampled) {
            state.finish(job, Planning::Outcome::Denied);
        } else {
            state.publish(*this, *job);
            state.finish(job, Planning::Outcome::Reused);
        }
        break;
    }
}

void WorldGenerator::stop_planning() {
    if (!planning_)
        return;
    (void)planning_->scope.stop_and_join();
    for (auto& job : planning_->slots)
        if (job)
            planning_->retire(job, Planning::Outcome::Abandoned);
    planning_.reset();
}

bool WorldGenerator::plan_sectors(WorldStorage const& storage, std::span<Sector const> wanted,
                                  std::uint64_t publication) {
    if (!planning_ && wanted.empty())
        return false;
    auto planet = worldServer_.world_template();
    auto& services = worldServer_.services();
    if (!planet->world_layout())
        wanted = {};
    if (!planning_) {
        if (wanted.empty())
            return false;
        auto scheduler = services.execution.scheduler();
        if (!scheduler || scheduler->is_current())
            return false;
        planning_ = std::make_unique<Planning>(*scheduler);
    }
    auto& state = *planning_;
    bool current = state.current(planet, publication);
    for (auto& job : state.slots) {
        if (!job)
            continue;
        // Viewer priority rotates every turn. Not being first in the next
        // shortlist is not cancellation: keep the ring through a rotation.
        auto level = storage.sector_generation_level(job->sector);
        if (job->stop.stop_requested()) {
            state.retire(job, job->cancelled);
        } else if (current && job->late && level == SectorGenerationLevel::BaseTiles &&
                   job->done.load(std::memory_order_acquire)) {
            reuse_late_plan_(job->sector);
        } else if (wanted.empty()) {
            state.retire(job, Planning::Outcome::Evicted);
        } else if (!current) {
            state.retire(job, Planning::Outcome::Stale);
        } else if (job->late && level == SectorGenerationLevel::BaseTiles) {
            continue;
        } else if (level > SectorGenerationLevel::None) {
            state.retire(job, Planning::Outcome::Bypassed);
        } else if (std::ranges::contains(wanted, job->sector)) {
            job->absentTurns = 0;
        } else if (++job->absentTurns >= PLAN_LIMIT) {
            state.retire(job, Planning::Outcome::Evicted);
        }
    }
    if (wanted.empty()) {
        state.snapshot.reset();
        state.materials.reset();
        return false;
    }
    if (!current || !state.snapshot) {
        auto materials = services.content.get<MaterialDatabase>();
        if (!materials)
            return false;
        state.materials = std::move(*materials);
        state.snapshot = planet->generation_snapshot();
        state.source = planet;
        state.revision = planet->block_revision();
        state.publication = publication;
    }
    auto& budget = services.execution.world_budget();
    auto occupied = PLAN_LIMIT - std::ranges::count(state.slots, nullptr);
    for (auto key : wanted) {
        if (occupied >= state.capacity || budget.storage_pressure())
            break;
        if (std::ranges::any_of(state.slots, [&](auto const& j) { return j && j->sector == key; }))
            continue;
        auto slot = std::ranges::find(state.slots, nullptr);
        ++occupied;
        auto job =
            std::make_shared<Planning::Job>(budget, key, storage.tile_array()->sector_region(key));
        *slot = job;
        state.scope.submission().submit(
            [job, snapshot = state.snapshot, materials = state.materials,
             measure = generation::gProfile.has_value(),
             &budget](std::stop_token const& token) -> ExecutionResult {
                WorldBudget::Helpers lane(budget, 1);
                if (!lane.count())
                    return ExecutionStatus::Stopped;
                auto start = measure ? Thread::cpu_time() : std::nullopt;
                auto result = job->compute(*snapshot, *materials, token);
                if (start)
                    if (auto end = Thread::cpu_time())
                        job->cpu = *end - *start;
                return result;
            },
            [job](ExecutionTrace const&, ExecutionResult const& result) {
                job->success = result && *result == ExecutionStatus::Succeeded;
                job->done.store(true, std::memory_order_release);
            },
            job->stop.get_token());
        if (generation::gProfile)
            ++generation::gProfile->asyncSubmitted;
    }
    if (generation::gProfile) {
        auto& peak = generation::gProfile->asyncPendingPeak;
        peak = std::max<std::uint64_t>(peak, PLAN_LIMIT - std::ranges::count(state.slots, nullptr));
    }
    return true;
}

WorldGenerator::BasePlan WorldGenerator::consume_plan(WorldStorage& storage, Sector sector,
                                                      std::uint64_t publication, bool idle) {
    if (!planning_)
        return BasePlan::Miss;
    auto& state = *planning_;
    auto slot = std::ranges::find_if(state.slots, [&](auto const& job) {
        return job && job->sector == sector && !job->stop.stop_requested();
    });
    if (slot == state.slots.end())
        return BasePlan::Miss;
    auto fallback = [&](Planning::Outcome reason = Planning::Outcome::Denied) {
        state.retire(*slot, reason);
        if (generation::gProfile)
            ++generation::gProfile->asyncFallback;
        return BasePlan::Miss;
    };
    auto planet = worldServer_.world_template();
    if (!state.current(planet, publication))
        return fallback(Planning::Outcome::Stale);
    auto& job = **slot;
    if (!job.done.load(std::memory_order_acquire)) {
        // The first mandatory step cannot wait for an occupied pool or
        // for the same viewer to win priority a second time.
        if (!idle) {
            // Demand borrows ready pages now. Keep the worker's candidate
            // pass until the first dungeon turn, but never apply its tiles.
            job.late = true;
            if (generation::gProfile)
                ++generation::gProfile->asyncFallback;
            return BasePlan::Miss;
        }
        if (generation::gProfile)
            ++generation::gProfile->asyncYielded;
        return BasePlan::Pending;
    }
    if (!job.success || storage.sector_generation_level(sector) != SectorGenerationLevel::None ||
        storage.sector_load_level(sector) != SectorLoadLevel::Loaded)
        return fallback();

    generation::Scope profile(generation::Stage::Base);
    auto& cells = storage.tile_array()->sector_array(sector)->get();
    GenerationTileRange range(job.bounds);
    // The plan assumes both layers are unknown. Re-evaluate only painted
    // cells, including rooms prepared by a neighboring microdungeon. Do all
    // fallible work before publishing even the first unmodified run.
    SmallList<std::pair<std::size_t, PreparedBaseTile>, 4> repairs;
    WorldTemplate::BlockSampler samples(*state.snapshot);
    for (int x = 0; x < range.width; ++x) {
        for (int y = 0; y < range.height; ++y) {
            auto const& tile = cells(x, y);
            if (tile.foreground == NULL_MATERIAL_ID && tile.background == NULL_MATERIAL_ID)
                continue;
            Vec2I pos{range.xMin + x, range.yMin + y};
            auto block = samples.block_info(pos.x(), pos.y());
            if (!block)
                return fallback();
            auto repaired = prepare_base_tile(*state.snapshot, *block, *state.materials, tile, pos);
            if (!repaired)
                return fallback();
            repairs.emplace_back(x * WORLD_SECTOR_SIZE + y, *repaired);
        }
    }
    auto& output = job.output;
    std::size_t offset = 0;
    auto repair = repairs.begin();
    for (auto const& run : output.runs) {
        for (unsigned i = 0; i < run.length; ++i, ++offset) {
            auto const& patch =
                repair != repairs.end() && repair->first == offset ? (repair++)->second : run;
            commit_base_tile(cells.elements[offset], patch);
        }
        if (offset % WORLD_SECTOR_SIZE == std::size_t(range.height))
            offset += WORLD_SECTOR_SIZE - range.height;
    }
    candidates_.erase(sector);
    if (output.sampled)
        state.publish(*this, job);
    if (generation::gProfile) {
        auto& stats = *generation::gProfile;
        stats.asyncRepaired += repairs.size();
        stats.baseTiles += range.count();
        stats.baseRuns += output.runs.size();
        stats.runBytes += output.runs.size() * sizeof(PreparedBaseTile);
    }
    state.finish(*slot, Planning::Outcome::Committed);
    return BasePlan::Committed;
}

WorldGenerator::WorldGenerator(WorldServer& server)
    : worldServer_(server),
      microDungeonFactory_(server.root()) {}

WorldGenerator::~WorldGenerator() = default;

std::expected<void, StarException> WorldGenerator::prepare_tiles_(ContentSnapshot const& content,
                                                                  WorldStorage& worldStorage,
                                                                  std::span<Sector const> sectors) {
    auto live = worldServer_.world_template();
    // A demand miss can still reuse pages already filled by a worker, without
    // waiting for the rest of its sector or publishing into the live cache.
    auto const& planet =
        planning_ && planning_->snapshot && planning_->current(live, content.publication())
            ? *planning_->snapshot
            : *live;
    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto const& tiles = *worldStorage.tile_array();
    bool const wave = sectors.size() > 1;
    SmallList<BaseInput, 8> inputs;
    inputs.reserve(sectors.size());
    bool const blank = !planet.world_layout();
    bool const detail = generation::gDetails && generation::gProfile;
    std::size_t tasks = 0, tileCount = 0;
    for (auto const& sector : sectors) {
        auto cells = tiles.sector_array(sector);
        if (!cells)
            return std::unexpected(StarException("Unloaded base generation input"));
        GenerationTileRange range(tiles.sector_region(sector));
        auto batch = planet.block_batch(range.at(0));
        if (!batch)
            return std::unexpected(std::move(batch.error()));
        // Warm pages and large rings can cover 8x8 density patches without
        // starving lanes. A miss still samples the first unpublished cell.
        bool warm = batch->likely_warm();
        auto grain = warm || sectors.size() > 4 ? 2 * GENERATION_TILE_GRAIN : GENERATION_TILE_GRAIN;
        // A single ready page has no speculative candidate pass to parallelize.
        auto strips = blank || (warm && !wave)
                          ? 1u
                          : SimulationBatches::partition_count(range.count(), grain);
        inputs.push_back({range, std::cref(cells->get()), std::move(*batch), tasks, strips});
        tasks += strips;
        tileCount += range.count();
        if (generation::gProfile && warm)
            ++generation::gProfile->warmSectors;
    }

    if (!baseScratch_)
        baseScratch_ = std::make_unique<BaseScratch>();
    auto& buffers = baseScratch_->slices;
    if (buffers.size() < tasks)
        buffers.resize(tasks);
    auto slices = std::span(buffers).first(tasks);
    auto clear = make_scope_exit([&] {
        for (auto& part : slices) {
            part.runs.clear();
            part.trials.clear();
            part.decorations.clear();
        }
    });
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        auto const& input = inputs[i];
        for (std::size_t j = 0; j < input.strips; ++j) {
            auto& part = slices[input.first + j];
            part.input = i;
            part.first = static_cast<int>(j * input.range.width / input.strips);
            part.last = static_cast<int>((j + 1) * input.range.width / input.strips);
            auto count = static_cast<std::size_t>(part.last - part.first) * input.range.height;
            if (detail && part.runs.capacity() >= count)
                ++generation::gProfile->reusedRuns;
        }
    }
    struct Lane {
        std::thread::id thread;
        generation::Clock::duration busy{};
    };
    std::array<Lane, SimulationBatches::MAX_PARTITIONS> lanes;
    bool const measure = wave && detail;
    auto const start = measure ? generation::Clock::now() : generation::Clock::time_point{};
    auto compute = [&](std::size_t first, std::size_t last,
                       std::size_t slot) -> std::expected<void, StarException> {
        auto const begin = measure ? generation::Clock::now() : generation::Clock::time_point{};
        for (auto task = first; task < last; ++task) {
            auto& part = slices[task];
            if (auto result = sample_base(inputs[part.input], planet, **materials, wave, part);
                !result)
                return result;
        }
        if (measure) {
            lanes[slot].thread = std::this_thread::get_id();
            lanes[slot].busy += generation::Clock::now() - begin;
        }
        return {};
    };
    auto batches = worldServer_.root().simulation_batches().shared_world();
    bool const serial = tileCount < 2 * GENERATION_TILE_GRAIN || !batches.parallel(tasks, 1);
    if (auto ran = serial ? compute(0, tasks, 0) : batches.run_balanced(tasks, 1, compute); !ran)
        return ran;
    if (generation::gProfile) {
        generation::gProfile->baseTasks += tasks;
        generation::gProfile->serialBatches += serial;
    }
    if (wave && generation::gProfile) {
        auto& stats = *generation::gProfile;
        stats.timings[std::size_t(generation::Stage::Base)].calls += sectors.size() - 1;
        ++stats.waves;
        stats.waveSectors += sectors.size();
        stats.waveTasks += slices.size();
        if (measure) {
            stats.waveTime += generation::Clock::now() - start;
            std::uint64_t count = 0;
            generation::Clock::duration peak{};
            for (auto& lane : lanes) {
                if (lane.thread == std::thread::id{})
                    continue;
                ++count;
                for (auto& other : lanes) {
                    if (&lane != &other && other.thread == lane.thread) {
                        lane.busy += other.busy;
                        other.thread = {};
                    }
                }
                stats.busy += lane.busy;
                peak = std::max(peak, lane.busy);
            }
            stats.peakLanes = std::max(stats.peakLanes, count);
            stats.busiest += peak;
        }
    }

    // No fallible terrain work or callbacks between the first write and the
    // storage level updates. A candidate hint never owns the generation cursor.
    auto const commitStart = detail ? generation::Clock::now() : generation::Clock::time_point{};
    for (std::size_t i = 0; i < sectors.size(); ++i) {
        auto const& sector = sectors[i];
        auto const& range = inputs[i].range;
        auto& cells = worldStorage.tile_array()->sector_array(sector)->get();
        auto parts = slices.subspan(inputs[i].first, inputs[i].strips);
        if (generation::gProfile)
            generation::gProfile->baseTiles += range.count();
        std::size_t offset = 0;
        int remaining = range.height;
        for (auto const& part : parts) {
            if (generation::gProfile) {
                generation::gProfile->baseRuns += part.runs.size();
                generation::gProfile->runBytes += part.runs.size() * sizeof(PreparedBaseTile);
            }
            for (auto const& run : part.runs) {
                for (auto& tile : std::span(cells.elements).subspan(offset, run.length))
                    commit_base_tile(tile, run);
                offset += run.length;
                remaining -= run.length;
                if (!remaining) {
                    offset += WORLD_SECTOR_SIZE - range.height;
                    remaining = range.height;
                }
            }
        }
        candidates_.erase(sector);
        if (!wave || !std::ranges::all_of(parts, &BaseSlice::sampled))
            continue;
        Candidates plan{planet.block_revision(),
                        List<WorldTemplate::MicroDungeonItem>{},
                        {},
                        {},
                        content.publication(),
                        worldServer_.world_template()};
        std::size_t trials = 0, decorations = 0;
        for (auto const& part : parts) {
            trials += part.trials.size();
            decorations += part.decorations.size();
        }
        plan.trials->reserve(trials);
        plan.decorations.reserve(decorations);
        for (auto& part : parts) {
            for (auto& trial : part.trials)
                plan.trials->push_back(std::move(trial));
            for (auto& decoration : part.decorations)
                plan.decorations.push_back(std::move(decoration));
        }
        candidates_.insert_or_assign(sector, std::move(plan));
    }
    if (wave)
        candidates_.set_capacity(candidates_.capacity());
    if (detail)
        generation::gProfile->baseCommit += generation::Clock::now() - commitStart;
    return {};
}

std::expected<bool, StarException>
WorldGenerator::advance_micro_dungeons(WorldStorage& worldStorage, Sector sector,
                                       generation::Clock::time_point deadline) {
    OperationScope generation(worldServer_, {});
    auto binding = worldServer_.services().content.pin();
    generation::Scope profile(generation::Stage::Micro);
    if (worldStorage.floating_dungeon_world())
        return true;
    reuse_late_plan_(sector);
    for (auto cursor = activeMicroDungeonSector_; cursor; cursor = cursor->get().previous) {
        if (cursor->get().sector == sector)
            return std::unexpected(
                StarException("Microdungeon generation for this sector is already in progress"));
    }
    ActiveMicroDungeonSector const active{sector, activeMicroDungeonSector_};
    activeMicroDungeonSector_ = std::cref(active);
    auto leaveSector =
        make_scope_exit([this, &active] { activeMicroDungeonSector_ = active.previous; });

    auto worldTemplate = worldServer_.world_template();
    RectI sectorTiles = worldStorage.tile_array()->sector_region(active.sector);
    if (auto retry = microDungeonRetries_.find(active.sector);
        retry != microDungeonRetries_.end()) {
        // Nested generation of other sectors cannot invalidate a map node.
        if (auto ran =
                run_micro_dungeon_trials_(worldStorage, *worldTemplate, sectorTiles, retry->second,
                                          generation::Clock::time_point::max());
            !ran)
            return std::unexpected(std::move(ran.error()));
        microDungeonRetries_.erase(retry);
    } else {
        MicroDungeonProgress progress;
        auto hints = candidates_.find_ref(active.sector);
        if (hints && hints->get().revision == worldTemplate->block_revision() &&
            hints->get().source.lock() == worldTemplate &&
            hints->get().publication == binding.snapshot().publication() && hints->get().trials &&
            queuedPlacements_.empty()) {
            progress.nextTrial = hints->get().nextTrial;
            progress.trials = std::move(*hints->get().trials);
            progress.layouts = std::move(hints->get().layouts);
            hints->get().trials.reset();
            if (generation::gProfile)
                ++generation::gProfile->microHits;
        } else {
            // Queue order, pending state and retries belong to this turn,
            // never to an earlier base wave.
            deadline = generation::Clock::time_point::max();
            if (auto collected =
                    collect_micro_dungeon_trials_(*worldTemplate, sectorTiles, progress);
                !collected)
                return std::unexpected(std::move(collected.error()));
        }
        if (!progress.nextTrial && generation::gDetails)
            generation::gDetails->candidates += progress.trials.size();
        if (!progress.nextTrial && progress.layouts.empty()) {
            generation::DetailScope sort(generation::Detail::Sort);
            sort_trials(progress.trials);
        }
        auto ran = run_micro_dungeon_trials_(worldStorage, *worldTemplate, sectorTiles, progress,
                                             deadline);
        if (progress.paused) {
            // Loading probe borders may reenter generation and evict the
            // original hints. Never carry a borrowed cache node across it.
            if (auto saved = candidates_.find_ref(sector)) {
                saved->get().trials.emplace(std::move(progress.trials));
                saved->get().layouts = std::move(progress.layouts);
                saved->get().nextTrial = progress.nextTrial;
            }
            return false;
        }
        if (!ran) {
            // Flush writes to the world before biome replacement. Preserve the exact
            // sorted inputs and cursors once any of those writes have succeeded.
            if (progress.painted)
                microDungeonRetries_.try_emplace(active.sector, std::move(progress));
            return std::unexpected(std::move(ran.error()));
        }
    }

    auto fulfilled =
        std::ranges::remove_if(queuedPlacements_,
                               [](std::shared_ptr<QueuedPlacement> const& placement) {
                                   return placement->state == QueuedPlacementState::Fulfilled;
                               });
    queuedPlacements_.erase(fulfilled.begin(), fulfilled.end());
    return true;
}

std::expected<void, StarException>
WorldGenerator::collect_micro_dungeon_trials_(WorldTemplate const& worldTemplate,
                                              RectI const& sectorTiles,
                                              MicroDungeonProgress& progress) const {
    generation::DetailScope profile(generation::Detail::Sample);
    progress.queue = queuedPlacements_;

    // Only sample immutable distributions here. Placement, callbacks, retries
    // and queue settlement stay on the owner, after the complete ordered join.
    GenerationTileRange range(sectorTiles);
    std::array<List<WorldTemplate::MicroDungeonItem>, SimulationBatches::MAX_PARTITIONS> partitions;
    auto batch = worldTemplate.block_batch({range.xMin, range.yMin});
    if (!batch)
        return std::unexpected(std::move(batch.error()));
    auto sample = [&](std::size_t first, std::size_t last,
                      std::size_t slot) -> std::expected<void, StarException> {
        auto& output = partitions[slot];
        WorldTemplate::BlockSampler samples(*batch);
        for (std::size_t i = first; i < last; ++i) {
            auto position = range.at(i);
            auto sites = samples.biome_item_sites_at(position);
            if (!sites)
                return std::unexpected(std::move(sites.error()));
            if (auto natural = worldTemplate.append_micro_dungeons(position, *sites, output);
                !natural)
                return natural;
            for (std::size_t index = 0; index < progress.queue.size(); ++index) {
                if (auto sampled =
                        worldTemplate.append_micro_dungeons(position, *sites, output, index + 1,
                                                            progress.queue[index]->distributions);
                    !sampled)
                    return sampled;
            }
        }
        return {};
    };
    auto batches = worldServer_.root().simulation_batches().shared_world();
    if (auto ran = batches.run(range.count(), GENERATION_TILE_GRAIN, sample); !ran)
        return ran;
    std::size_t total = 0;
    for (auto const& part : partitions)
        total += part.size();
    progress.trials.reserve(total);
    for (auto& part : partitions)
        for (auto& trial : part)
            progress.trials.push_back(std::move(trial));

    return {};
}

std::expected<void, StarException>
WorldGenerator::run_micro_dungeon_trials_(WorldStorage& storage, WorldTemplate const& worldTemplate,
                                          RectI const& sectorTiles, MicroDungeonProgress& progress,
                                          generation::Clock::time_point deadline) {
    generation::DetailScope profile(generation::Detail::Trials);
    if (progress.trials.empty())
        return {};
    // Only prefetch independently selected natural definitions. Selection is
    // coordinate-seeded; pending requests, errors and all draws stay ordered.
    if (progress.trials.size() > 1 && !progress.nextTrial && !progress.modifiedTiles) {
        SmallList<String, SimulationBatches::MAX_PARTITIONS> names;
        for (auto const& item : progress.trials) {
            if (item.queueOrder)
                continue;
            auto seed = worldTemplate.seed_for(item.position[0], item.position[1]);
            auto selected = static_random_from(*item.dungeonNames, seed);
            if (!selected)
                break;
            if (!std::ranges::contains(names, selected->get()))
                names.push_back(selected->get());
            if (names.size() == SimulationBatches::MAX_PARTITIONS)
                break;
        }
        if (names.size() > 1) {
            auto definitions = worldServer_.services().content.get<DungeonDefinitions>();
            if (!definitions)
                return std::unexpected(std::move(definitions.error()));
            if (auto ready = (*definitions)->prefetch(names); !ready)
                return ready;
        }
    }
    auto const bounds = sectorTiles.padded(WORLD_SECTOR_SIZE - 1);
    // The unshifted trial belongs to one sector. Every part and its support
    // must be admitted before painting; do not activate a second owner here.
    // The envelope can straddle the horizontal seam or a clipped last sector.
    auto const size = storage.tile_array()->size();
    auto const width = static_cast<int>(size[0]);
    std::shared_ptr<MaterialDatabase const> materials;
    DungeonPlacementMap index(worldServer_);
    // The neighboring rings are often already sampled. Hold an independent
    // reference across callbacks and switch back on the first terrain edit.
    auto frozen = planning_ && planning_->source.lock().get() == &worldTemplate
                      ? planning_->snapshot
                      : nullptr;
    std::optional<WorldTemplate::BlockSampler> samples;
    auto terrain = [&]() -> WorldTemplate const& {
        if (frozen && frozen->block_revision() != worldTemplate.block_revision()) {
            samples.reset();
            frozen.reset();
        }
        return frozen ? *frozen : worldTemplate;
    };
    auto admit = [&](RectI const& region, bool fill) -> std::expected<bool, StarException> {
        if (sectorTiles.contains(region))
            return true;
        if (region.y_min() < 0 || region.y_max() > static_cast<int>(size[1]) ||
            std::int64_t{region.x_max()} - region.x_min() > width)
            return false;
        // The writer wraps entity origins before asking for support.
        if (!bounds.contains(region)) {
            std::int64_t shift = region.x_min() < bounds.x_min() ? width : -width;
            if (std::int64_t{region.x_min()} + shift < bounds.x_min() ||
                std::int64_t{region.x_max()} + shift > bounds.x_max() ||
                region.y_min() < bounds.y_min() || region.y_max() > bounds.y_max())
                return false;
        }
        SmallList<Sector, 12> sectors;
        if (auto result = storage.tile_array()->append_valid_sectors(region, sectors); !result)
            return std::unexpected(std::move(result.error()));
        bool needsTerrain = false;
        for (auto const& sector : sectors) {
            if (storage.sector_load_level(sector) != SectorLoadLevel::Loaded) {
                // Loading persistent entities can run scripts and change already
                // sampled neighbors. No map entries survive that boundary.
                index.invalidate();
                if (auto loaded = storage.load_sector(sector); !loaded)
                    return std::unexpected(std::move(loaded.error()));
            }
            auto level = storage.sector_generation_level(sector);
            if (level >= SectorGenerationLevel::CaveLiquid)
                return false;
            needsTerrain |= level == SectorGenerationLevel::None;
        }
        if (!needsTerrain)
            return true;
        if (!materials) {
            auto loaded = worldServer_.services().content.get<MaterialDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            materials = std::move(*loaded);
        }
        if (fill) {
            if (auto ready = prepare_border(terrain(), *materials, *storage.tile_array(), region);
                !ready)
                return std::unexpected(std::move(ready.error()));
        }
        return true;
    };
    DungeonGeneratorWorld::PrepareTerrain prepare = [&](RectI const& region) {
        return admit(region, true);
    };
    WorldGeometry geometry(size);
    MicroDungeonFactory::SiteSearch sites{sectorTiles, index, prepare,
                                          [&](RectI const& region) { return admit(region, false); },
                                          [&](Vec2I pos) -> std::expected<void, StarException> {
                                              auto& tiles = *storage.tile_array();
                                              auto& tile = tiles.modify_tile(pos)->get();
                                              if (tile.foreground != NULL_MATERIAL_ID &&
                                                  tile.background != NULL_MATERIAL_ID)
                                                  return {};
                                              // Never reconstruct a cleared cell in a sector past base generation.
                                              if (storage.sector_generation_level(tiles.sector_for(
                                                      pos)) != SectorGenerationLevel::None)
                                                  return {};
                                              auto const& source = terrain();
                                              if (!samples)
                                                  samples.emplace(source);
                                              return prepare_border_tile(source, *materials,
                                                                         *samples,
                                                                         geometry.xwrap(pos), tile);
                                          }};
    auto const firstTrial = progress.nextTrial;
    for (; progress.nextTrial < progress.trials.size(); ++progress.nextTrial) {
        // A rejected probe has no committed dungeon or pending promise.
        // Once painting starts the whole suffix is atomic with the level.
        if (progress.nextTrial != firstTrial && !progress.painted &&
            deadline != generation::Clock::time_point::max() &&
            generation::Clock::now() >= deadline) {
            progress.paused = true;
            return {};
        }
        auto const& item = progress.trials[progress.nextTrial];
        auto queueOrder = item.queueOrder;

        std::optional<std::reference_wrapper<QueuedPlacement>> queued;
        if (queueOrder != 0)
            queued = std::ref(*progress.queue[queueOrder - 1]);

        if (!progress.modifiedTiles) {
            if (queued && queued->get().state != QueuedPlacementState::Pending)
                continue;
            auto seed = worldTemplate.seed_for(item.position[0], item.position[1]);
            auto selected = static_random_from(*item.dungeonNames, seed);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            auto threat = worldServer_.threat_level();
            if (!threat)
                return std::unexpected(std::move(threat.error()));

            // Reserve the request through draw callbacks and any suspended
            // postprocessing; another sector must not draw it at a different site.
            if (queued)
                queued->get().state = QueuedPlacementState::Placing;
            if (generation::gDetails)
                ++generation::gDetails->attempts;
            if (!progress.layouts.empty())
                sites.layout = std::cref(progress.layouts[progress.nextTrial]);
            auto drawn = microDungeonFactory_.generate(bounds, selected->get(), item.position, seed,
                                                       *threat, worldServer_, sites);
            if (!drawn || !*drawn) {
                if (queued)
                    queued->get().state = QueuedPlacementState::Pending;
                if (!drawn)
                    return std::unexpected(std::move(drawn.error()));
                continue;
            }
            if (generation::gDetails) {
                ++generation::gDetails->placed;
                auto const& result = **drawn;
                auto const& site = storage.tile_array()->tile(item.position);
                static thread_local std::vector<generation::Details::MicroPlacement> records;
                auto& placements = generation::gDetails->microPlacements;
                if (placements.empty())
                    records.clear();
                auto& record =
                    records.emplace_back(selected->get().utf8(), item.position[0], item.position[1],
                                         site.blockBiomeIndex, result.bounds.size(),
                                         result.modifiedTiles.size());
                placements = records;
                // Raw absolute coordinates retain the lift across the world seam.
                // Sum independent little-endian (x,y) hashes, not set iteration order.
                for (auto const& pos : result.modifiedTiles) {
                    record.seam |= pos[0] < 0 || pos[0] >= width;
                    record.outsideOwner |=
                        pos[0] < sectorTiles.x_min() || pos[0] >= sectorTiles.x_max() ||
                        pos[1] < sectorTiles.y_min() || pos[1] >= sectorTiles.y_max();
                    XXHash64 hash;
                    hash_append(hash, pos[0]);
                    hash_append(hash, pos[1]);
                    record.tileDigest += hash.digest();
                }
            }
            progress.modifiedTiles.emplace(std::move((*drawn)->modifiedTiles));
            progress.painted = true;
        }

        generation::DetailScope replacement(generation::Detail::Replace);
        auto const& modifiedTiles = *progress.modifiedTiles;
        auto tilePosition = modifiedTiles.begin();
        std::ranges::advance(tilePosition,
                             static_cast<std::iter_difference_t<decltype(tilePosition)>>(
                                 progress.nextTile));
        for (; tilePosition != modifiedTiles.end(); ++tilePosition, ++progress.nextTile) {
            auto tile = worldServer_.modify_server_tile(*tilePosition);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (*tile) {
                auto& tileValue = (*tile)->get();
                if (auto replaced = replace_biome_blocks(tileValue); !replaced)
                    return replaced;
                if (queued && queued->get().dungeonId)
                    tileValue.dungeonId = *queued->get().dungeonId;
            }
        }

        if (queued) {
            if (auto fulfilled = queued->get().promise.fulfill(item.position); !fulfilled)
                return fulfilled;
            queued->get().state = QueuedPlacementState::Fulfilled;
        }
        progress.modifiedTiles.reset();
        progress.nextTile = 0;
    }
    return {};
}

namespace {
struct CaveSeedGrid {
    std::int64_t x, y, step;
};

// Test source eligibility without allocating a node set. Planning and the
// actual flood share validation, spacing, and the half-open sector bounds.
std::expected<std::optional<CaveSeedGrid>, StarException> cave_seed_grid(RectI const& sectorTiles,
                                                                         float const& seedDensity) {
    // Keep nonfinite input in storage until classified: Release assumes
    // floating-point arguments passed by value are finite.
    auto const bits = std::bit_cast<std::uint32_t>(seedDensity);
    if ((bits & 0x7fff'ffffu) == 0)
        return {};
    if (!is_finite(seedDensity) || (bits >> 31) || seedDensity > 100.0f)
        return std::unexpected(
            StarException("Cave liquid seed density must be finite and in [0, 100]"));
    float const spacing = 100.0f / seedDensity;
    if (!is_finite(spacing) || static_cast<double>(spacing) > std::numeric_limits<int>::max())
        return std::unexpected(StarException("Cave liquid seed spacing exceeds int range"));

    auto const frequency = static_cast<int>(spacing);
    auto firstSeed = [frequency](std::int64_t lower) {
        return ((lower + frequency - 1) / frequency) * frequency;
    };
    auto x = firstSeed(sectorTiles.x_min());
    auto y = firstSeed(sectorTiles.y_min());
    if (x >= sectorTiles.x_max() || y >= sectorTiles.y_max())
        return {};
    return CaveSeedGrid{x, y, frequency};
}

// Flood candidates travel left, right and down, never up. The reverse
// poison pass can remove candidates but cannot create a new inlet.
bool has_liquid_inlet(ServerTileSectorArray const& tiles, RectI const& target) {
    for (int x = target.x_min(); x < target.x_max(); ++x)
        if (tiles.tile({x, target.y_max() - 1}).foreground == EMPTY_MATERIAL_ID)
            return true;
    for (int y = target.y_min(); y + 1 < target.y_max(); ++y)
        if (tiles.tile({target.x_min(), y}).foreground == EMPTY_MATERIAL_ID ||
            tiles.tile({target.x_max() - 1, y}).foreground == EMPTY_MATERIAL_ID)
            return true;
    return false;
}
}  // namespace

std::expected<std::reference_wrapper<WorldGenerator::CaveSource const>, StarException>
WorldGenerator::cave_source_(std::shared_ptr<WorldTemplate const> const& world, Sector sector,
                             RectI const& bounds) const {
    // A direct-mapped neighborhood. A partial sector at the wrap can add a
    // fourth column; aliases or a jump simply replace the previous hint.
    auto& slot = caveSources_[(sector[0] % 4) * 4 + sector[1] % 4];
    if (slot && slot->bounds == bounds && slot->revision == world->block_revision() &&
        slot->world.lock() == world) {
        if (generation::gDetails)
            ++generation::gDetails->liquidSourceHits;
        return std::cref(*slot);
    }
    if (generation::gDetails)
        ++generation::gDetails->liquidSourceMisses;
    auto center = bounds.center();
    auto info = world->block_info(center.x(), center.y());
    if (!info)
        return std::unexpected(std::move(info.error()));
    auto grid = cave_seed_grid(bounds, info->caveLiquidSeedDensity);
    if (!grid)
        return std::unexpected(std::move(grid.error()));
    auto [x, y, step] = grid->value_or(CaveSeedGrid{});
    slot.emplace(bounds, world, world->block_revision(), x, y, step, info->caveLiquid,
                 info->fillMicrodungeons, info->encloseLiquids);
    return std::cref(*slot);
}

std::expected<List<WorldGenerator::Sector>, StarException>
WorldGenerator::generation_dependencies(WorldStorage const& storage, Sector const& sector,
                                        SectorGenerationLevel level) const {
    using Level = SectorGenerationLevel;
    auto const& tiles = *storage.tile_array();
    auto const target = tiles.sector_region(sector);
    auto world = worldServer_.world_template();
    if (storage.floating_dungeon_world() || !world->world_layout())
        return {};

    // Seal after all owners whose placement envelopes can reach this sector.
    // This also supplies the real surface and root tiles needed by decorations.
    auto reach = target.padded(WORLD_SECTOR_SIZE - 1);
    if (level == Level::Finalize) {
        if (!has_liquid_inlet(tiles, target))
            return {};
        reach.set_y_min(target.y_min());
    }
    auto nearby = storage.sectors_for_region(reach);
    if (!nearby)
        return nearby;
    auto output = nearby->begin();
    for (auto candidate : *nearby) {
        if (candidate == sector || std::find(nearby->begin(), output, candidate) != output)
            continue;
        if (level == Level::Finalize) {
            if (storage.sector_generation_level(candidate) >= Level::CaveLiquid)
                continue;
            auto source = cave_source_(world, candidate, tiles.sector_region(candidate));
            if (!source)
                return std::unexpected(std::move(source.error()));
            if (!source->get().step) {
                if (generation::gProfile)
                    ++generation::gProfile->liquidSkipped;
                continue;
            }
            if (generation::gProfile)
                ++generation::gProfile->liquidSources;
        }
        *output++ = candidate;
    }
    nearby->resize(static_cast<std::size_t>(output - nearby->begin()));
    return std::move(*nearby);
}

std::expected<void, StarException>
WorldGenerator::generate_cave_liquid_(ContentSnapshot const& content, WorldStorage& worldStorage,
                                      ServerTileSectorArray::Sector const& sector) {
    auto const& tileArray = worldStorage.tile_array();
    auto const worldTemplate = worldServer_.world_template();
    auto const sectorTiles = tileArray->sector_region(sector);
    auto const samplePoint = sectorTiles.center();
    auto source = cave_source_(worldTemplate, sector, sectorTiles);
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto const& seed = source->get();
    if (!seed.step)
        return {};
    auto materials = content.get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));

    auto bounds = sectorTiles.padded(WORLD_SECTOR_SIZE - 1);
    bounds.min()[1] = std::max(0, bounds.y_min());
    bounds.max()[1] = std::min(int(tileArray->size().y()) - 1, bounds.y_max());
    constexpr int STRIDE = CaveFlood::STRIDE;
    auto position = [&](int id) { return bounds.min() + Vec2I{id / STRIDE, id % STRIDE}; };
    if (!caveFlood_)
        caveFlood_ = std::make_unique_for_overwrite<CaveFlood>();
    auto& flood = *caveFlood_;
    flood.reset();
    auto& queue = flood.queue;
    int count = 0;

    // Only valid during this synchronous fill. A player may open a border or
    // the neighbor may finish generation before the next source is visited.
    struct Boundary {
        Sector sector;
        bool sealed;
    };
    std::array<std::optional<Boundary>, 16> boundaries;
    auto sealed = [&](Vec2I pos) {
        if (pos.x() >= sectorTiles.x_min() && pos.x() < sectorTiles.x_max() &&
            pos.y() >= sectorTiles.y_min() && pos.y() < sectorTiles.y_max())
            return false;
        auto neighbor = tileArray->sector_for(pos);
        auto& entry = boundaries[(neighbor[0] % 4) * 4 + neighbor[1] % 4];
        if (!entry || entry->sector != neighbor)
            entry.emplace(neighbor,
                          neighbor != sector && worldStorage.sector_generation_level(neighbor) >=
                                                    SectorGenerationLevel::Complete);
        return entry->sealed;
    };

    // Seeds expand even from solid cells. They do not themselves qualify as
    // candidates unless proposed by another seed or an open neighbor.
    auto propose = [&](int id) -> std::expected<void, StarException> {
        if (flood.examined[id])
            return {};
        flood.examined.set(id);
        auto pos = position(id);
        if (!bounds.contains(pos, false)) {
            flood.bad.set(id);
            return {};
        }
        auto const& tile = tileArray->tile(pos);
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(tile.foreground != NULL_MATERIAL_ID);
        if (tile.foreground != EMPTY_MATERIAL_ID) {
            auto collision = (*materials)->material_collision_kind(tile.foreground);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (!BLOCK_COLLISION_SET.contains(*collision))
                flood.bad.set(id);
        } else if (sealed(pos) ||
                   (tile.dungeonId != NO_DUNGEON_ID &&
                    (!seed.fillMicrodungeons || tile.dungeonId != BIOME_MICRO_DUNGEON_ID)) ||
                   (!seed.enclose && tile.background == EMPTY_MATERIAL_ID) ||
                   (tile.liquid.liquid != seed.liquid && tile.liquid.liquid != EMPTY_LIQUID_ID)) {
            flood.bad.set(id);
        } else {
            flood.candidate.set(id);
            queue[count++] = static_cast<std::uint16_t>(id);
        }
        return {};
    };
    auto expand = [&](int id) -> std::expected<void, StarException> {
        if (auto applied = propose(id - STRIDE); !applied)
            return applied;
        if (auto applied = propose(id + STRIDE); !applied)
            return applied;
        // A seed (unlike a candidate) can sit on the bottom world row.
        if (id % STRIDE)
            return propose(id - 1);
        return {};
    };
    for (auto y = seed.y; y < sectorTiles.y_max(); y += seed.step) {
        for (auto x = seed.x; x < sectorTiles.x_max(); x += seed.step) {
            if (auto applied = expand(int((x - bounds.x_min()) * STRIDE + y - bounds.y_min()));
                !applied)
                return applied;
        }
    }
    for (int i = 0; i < count; ++i)
        if (auto applied = expand(queue[i]); !applied)
            return applied;
    int leaked = flood.drain_leaks(count);
    if (generation::gDetails) {
        auto& details = *generation::gDetails;
        auto columns = 1 + (sectorTiles.x_max() - 1 - seed.x) / seed.step;
        auto rows = 1 + (sectorTiles.y_max() - 1 - seed.y) / seed.step;
        auto probes = 3 * (columns * rows + count) - (seed.y == bounds.y_min() ? columns : 0);
        details.liquidSeeds += columns * rows;
        details.liquidProbes += probes;
        details.liquidRepeated += probes - flood.examined.count();
        details.liquidCandidates += count;
        details.liquidLeaked += leaked;
    }

    auto sampleBiome = worldTemplate->biome(tileArray->tile(samplePoint).blockBiomeIndex);
    if (!sampleBiome)
        return std::unexpected(std::move(sampleBiome.error()));
    if (!*sampleBiome)
        return std::unexpected(
            StarException("Cave liquid generation requires a biome at the sector center"));
    auto const biomeBlock = (*sampleBiome)->mainBlock;
    if (count == leaked)
        return {};

    // Only cluster adjacency wraps. Flood, exposure and write keys stay in
    // search coordinates; on a narrow world this makes adjacency asymmetric.
    auto const& geometry = worldServer_.geometry();
    auto const wraps = bounds.x_min() < 0 || bounds.x_max() >= int(geometry.width());
    auto unclaimed = flood.candidate;
    flood.each([&](int root) {
        if (!unclaimed[root])
            return;
        if (generation::gDetails)
            ++generation::gDetails->liquidPools;
        int size = 0;
        auto enqueue = [&](int id) {
            if (unclaimed[id]) {
                unclaimed.reset(id);
                queue[size++] = static_cast<std::uint16_t>(id);
            }
        };
        enqueue(root);
        int top = 0, opening = STRIDE;
        for (int i = 0; i < size; ++i) {
            int id = queue[i];
            int y = id % STRIDE;
            top = std::max(top, y);
            if (y < opening && !flood.candidate[id + 1] &&
                tileArray->tile(position(id + 1)).foreground == EMPTY_MATERIAL_ID)
                opening = y;
            if (!wraps) {
                enqueue(id - STRIDE);
                enqueue(id + STRIDE);
                enqueue(id - 1);
                enqueue(id + 1);
            } else {
                auto const x = position(id).x();
                auto wrapped = [&](int column, int row) {
                    int local = geometry.xwrap(column) - bounds.x_min();
                    if (local >= 0 && local <= bounds.width())
                        enqueue(local * STRIDE + row);
                };
                wrapped(x - 1, y);
                wrapped(x + 1, y);
                wrapped(x, y - 1);
                wrapped(x, y + 1);
            }
        }
        int level = std::min(top, opening);
        for (int i = 0; i < size; ++i) {
            int id = queue[i];
            flood.pressure[id] = static_cast<std::uint8_t>(std::max(0, level + 1 - id % STRIDE));
        }
    });

    // Later keys win if two unwrapped cells address the same physical tile.
    flood.each([&](int id) {
        if (!flood.pressure[id])
            return;
        auto tile = tileArray->modify_tile(position(id));
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed((tile));
        if (!tile)
            return;
        tile->get().liquid = LiquidStore::filled(seed.liquid, 1.0f, flood.pressure[id]);
        if (seed.enclose && tile->get().background == EMPTY_MATERIAL_ID)
            tile->get().background = biomeBlock;
        if (generation::gDetails)
            ++generation::gDetails->liquidFilled;
    });
    return {};
}

std::expected<void, StarException>
WorldGenerator::prepare_sector_(ContentSnapshot const& content, WorldStorage& worldStorage,
                                ServerTileSectorArray::Sector const& sector) {
    auto const& worldTemplate = worldServer_.world_template();
    auto materialDatabaseResult = content.get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto const& materialDatabase = **materialDatabaseResult;
    auto tileArray = worldStorage.tile_array();
    RectI sectorTiles = tileArray->sector_region(sector);
    auto batches = worldServer_.root().simulation_batches().shared_world();
    if (auto finalized = finalize_sector_tiles(*worldTemplate, materialDatabase, *tileArray,
                                               sectorTiles, batches, true);
        !finalized)
        return finalized;

    List<BiomeItemPlacement> placementQueue;
    auto hints = candidates_.find_ref(sector);
    if (hints && hints->get().revision == worldTemplate->block_revision() &&
        hints->get().source.lock() == worldTemplate &&
        hints->get().publication == content.publication()) {
        placementQueue = std::move(hints->get().decorations);
        // This and neighboring owners may have painted after sampling.
        // Filter in place without changing equal-priority input order.
        auto rejected = std::ranges::remove_if(placementQueue, [&](auto const& placement) {
            return tileArray->tile(placement.position).dungeonId != NO_DUNGEON_ID;
        });
        placementQueue.erase(rejected.begin(), rejected.end());
        if (generation::gProfile)
            ++generation::gProfile->decorationHits;
    } else if (auto collected =
                   collect_sector_biome_placements(*worldTemplate, *tileArray, sectorTiles, batches,
                                                   placementQueue);
               !collected) {
        return collected;
    }
    candidates_.erase(sector);

    if (placementQueue.empty())
        return {};
    // Between CaveLiquid and Finalize the budget can expire and the world
    // can be reopened. Restore occupancy, not extra liquid passes, for the
    // neighboring terrain already settled by the building owners.
    auto neighbors = worldStorage.sectors_for_region(sectorTiles.padded(WORLD_SECTOR_SIZE - 1));
    if (!neighbors)
        return std::unexpected(std::move(neighbors.error()));
    for (auto neighbor : *neighbors) {
        if (worldStorage.sector_load_level(neighbor) == SectorLoadLevel::Loaded)
            continue;
        if (auto loaded = worldStorage.load_sector(neighbor); !loaded)
            return loaded;
    }
    if (generation::gDetails)
        generation::gDetails->decorations += placementQueue.size();
    std::sort(placementQueue.begin(), placementQueue.end(), std::less<BiomeItemPlacement>());
    BiomeResources resources{content};
    for (auto const& placement : placementQueue) {
        auto seed = worldTemplate->seed_for(placement.position[0], placement.position[1]);
        if (auto placed =
                place_biome_item(resources, worldServer_, placement, seed,
                                 [this, &worldStorage,
                                  &materials = **materialDatabaseResult](auto const& plant,
                                                                         Vec2I const& position) {
                                     return place_plant_(materials, worldStorage, plant, position);
                                 });
            !placed)
            return placed;
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::prepare_sector_biome_blocks_(ContentSnapshot const& content,
                                             WorldStorage& worldStorage,
                                             ServerTileSectorArray::Sector const& sector) {
    auto const& tileArray = worldStorage.tile_array();
    auto worldTemplate = worldServer_.world_template();
    auto materialDatabaseResult = content.get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    RectI sectorTiles = tileArray->sector_region(sector);
    // Floating dungeons have no microdungeon or flood dependencies. Only
    // the floor/ceiling test crosses a sector boundary.
    for (int y : {sectorTiles.y_min() - 1, sectorTiles.y_max()}) {
        auto row = RectI::with_size({sectorTiles.x_min(), y}, {sectorTiles.width(), 1});
        if (auto ready = prepare_border(*worldTemplate, **materialDatabaseResult, *tileArray, row);
            !ready)
            return ready;
    }
    auto batches = worldServer_.root().simulation_batches().shared_world();
    return finalize_sector_tiles(*worldTemplate, **materialDatabaseResult, *tileArray, sectorTiles,
                                 batches, false);
}

namespace {

std::expected<void, StarException> finalize_biome_tile(WorldTemplate const& worldTemplate,
                                                       MaterialDatabase const& materials,
                                                       Vec2I const& position, ServerTile& tile,
                                                       TileNeighborFields const& above,
                                                       TileNeighborFields const& below) {
    auto biomeResult = worldTemplate.biome(tile.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    if (auto resolved = resolve_biome_blocks(materials, *biomeResult, tile); !resolved)
        return resolved;
    if (auto const& blockBiome = *biomeResult) {
        // determine layer for grass mod calculation
        TileLayer modLayer =
            tile.foreground != EMPTY_MATERIAL_ID ? TileLayer::Foreground : TileLayer::Background;

        // don't place mods in dungeons unless explicitly specified, also don't
        // touch non-grass mods
        if (tile.mod(modLayer) == BIOME_MOD_ID || tile.mod(modLayer) == UNDERGROUND_BIOME_MOD_ID ||
            (tile.dungeonId == NO_DUNGEON_ID && tile.mod(modLayer) == NO_MOD_ID)) {
            // check whether we're floor or ceiling
            bool isFloor =
                (tile.foreground != EMPTY_MATERIAL_ID && above.foreground == EMPTY_MATERIAL_ID) ||
                (tile.background != EMPTY_MATERIAL_ID && above.background == EMPTY_MATERIAL_ID);
            bool isCeiling =
                !isFloor &&
                ((tile.foreground != EMPTY_MATERIAL_ID && below.foreground == EMPTY_MATERIAL_ID) ||
                 (tile.background != EMPTY_MATERIAL_ID && below.background == EMPTY_MATERIAL_ID));

            // get the appropriate placeables for above/below ground
            BiomePlaceables const& placeables =
                ((isFloor && above.background != EMPTY_MATERIAL_ID) ||
                 (isCeiling && below.background != EMPTY_MATERIAL_ID))
                    ? blockBiome->undergroundPlaceables
                    : blockBiome->surfacePlaceables;

            // determine the proper grass mod or lack thereof
            ModId grassModId = NO_MOD_ID;
            if (isFloor) {
                auto grassChance =
                    static_random_float(worldTemplate.world_seed(), position[0], position[1]);
                if (is_real_mod(placeables.grassMod) && grassChance <= placeables.grassModDensity)
                    grassModId = placeables.grassMod;
            } else if (isCeiling) {
                auto grassChance =
                    static_random_float(worldTemplate.world_seed(), position[0], position[1]);
                if (is_real_mod(placeables.ceilingGrassMod) &&
                    grassChance <= placeables.ceilingGrassModDensity)
                    grassModId = placeables.ceilingGrassMod;
            }

            // set the selected grass mod
            if (modLayer == TileLayer::Foreground) {
                tile.foregroundMod = grassModId;
                tile.backgroundMod = NO_MOD_ID;
            } else {
                tile.foregroundMod = NO_MOD_ID;
                tile.backgroundMod = grassModId;
            }
        }

        tile.foregroundModHueShift = blockBiome->hue_for_mod(tile.foregroundMod);
        tile.backgroundModHueShift = blockBiome->hue_for_mod(tile.backgroundMod);
    }

    return {};
}

}  // namespace

std::expected<void, StarException>
WorldGenerator::reapply_biome_(ContentSnapshot const& content, WorldStorage& worldStorage,
                               ServerTileSectorArray::Sector const& sector) {
    auto const& worldTemplate = worldServer_.world_template();
    auto const& worldLayout = worldTemplate->world_layout();
    auto materialsResult = content.get<MaterialDatabase>();
    if (!materialsResult)
        return std::unexpected(std::move(materialsResult.error()));
    auto const& materialDatabase = **materialsResult;
    auto planet = worldTemplate;
    auto tileArray = worldStorage.tile_array();
    RectI sectorTiles = tileArray->sector_region(sector);

    // generation_root.logger().info("Reapplying biome in sector {}...", sector_tiles);
    auto entitiesResult = worldServer_.entity_query(RectF(sectorTiles.padded(1)));
    if (!entitiesResult)
        return std::unexpected(std::move(entitiesResult.error()));
    auto entities = std::move((*entitiesResult));
    List<std::shared_ptr<TileEntity>> biomeTileEntities;
    for (auto const& entity : entities) {
        if (auto plant = as<Plant>(entity)) {
            biomeTileEntities.push_back(as<TileEntity>(entity));
        } else if (auto object = as<Object>(entity)) {
            if (object->biome_placed())
                biomeTileEntities.push_back(as<TileEntity>(entity));
        }
    }

    List<Vec2I> biomeItemTiles;

    for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
        for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
            Vec2I position(x, y);
            auto tileResult = worldServer_.modify_server_tile(position);
            if (!tileResult)
                return std::unexpected(std::move(tileResult.error()));
            auto tile = *tileResult;
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile));
            }
            if (!tile)
                continue;
            auto blockResult = planet->block_biome_info(position[0], position[1]);
            if (!blockResult)
                return std::unexpected(std::move(blockResult.error()));
            auto blockInfo = *blockResult;
            if (blockInfo.blockBiomeIndex != tile->get().blockBiomeIndex) {
                auto newResult = planet->biome(blockInfo.blockBiomeIndex);
                if (!newResult)
                    return std::unexpected(std::move(newResult.error()));
                auto newBiome = std::move((*newResult));
                auto oldResult = planet->biome(tile->get().blockBiomeIndex);
                if (!oldResult)
                    return std::unexpected(std::move(oldResult.error()));
                auto oldBiome = std::move((*oldResult));
                MaterialId oldForeground = tile->get().foreground;

                for (auto iter = biomeTileEntities.begin(); iter != biomeTileEntities.end();) {
                    if ((*iter)->tile_position() == position) {
                        if (auto removed = worldServer_.remove_entity((*iter)->entity_id(), false);
                            !removed)
                            return removed;
                        iter = biomeTileEntities.erase(iter);
                    } else {
                        ++iter;
                    }
                }

                // update biome index
                tile->get().blockBiomeIndex = blockInfo.blockBiomeIndex;
                tile->get().environmentBiomeIndex = blockInfo.environmentBiomeIndex;
                tile->get().biomeTransition = true;

                // replace biome blocks
                if (tile->get().foreground == oldBiome->mainBlock ||
                    oldBiome->subBlocks.contains(tile->get().foreground)) {
                    tile->get().foreground = blockInfo.foreground;
                    tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                    if (tile->get().foreground == newBiome->mainBlock)
                        tile->get().foregroundHueShift = newBiome->materialHueShift;
                }

                if (tile->get().background == oldBiome->mainBlock ||
                    oldBiome->subBlocks.contains(tile->get().background)) {
                    tile->get().background = blockInfo.background;
                    tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                    if (tile->get().background == newBiome->mainBlock)
                        tile->get().backgroundHueShift = newBiome->materialHueShift;
                }

                if (tile->get().foreground != EMPTY_MATERIAL_ID ||
                    tile->get().background != EMPTY_MATERIAL_ID) {
                    // remove old biome mods
                    if (tile->get().foregroundMod == oldBiome->surfacePlaceables.grassMod ||
                        tile->get().foregroundMod == oldBiome->surfacePlaceables.ceilingGrassMod ||
                        tile->get().foregroundMod == oldBiome->undergroundPlaceables.grassMod ||
                        tile->get().foregroundMod ==
                            oldBiome->undergroundPlaceables.ceilingGrassMod) {

                        tile->get().foregroundMod = NO_MOD_ID;
                        tile->get().foregroundModHueShift = 0;
                    }

                    if (tile->get().backgroundMod == oldBiome->surfacePlaceables.grassMod ||
                        tile->get().backgroundMod == oldBiome->surfacePlaceables.ceilingGrassMod ||
                        tile->get().backgroundMod == oldBiome->undergroundPlaceables.grassMod ||
                        tile->get().backgroundMod ==
                            oldBiome->undergroundPlaceables.ceilingGrassMod) {

                        tile->get().backgroundMod = NO_MOD_ID;
                        tile->get().backgroundModHueShift = 0;
                    }

                    // apply new biome mods
                    TileLayer modLayer = tile->get().foreground != EMPTY_MATERIAL_ID
                                             ? TileLayer::Foreground
                                             : TileLayer::Background;

                    if (tile->get().mod(modLayer) == NO_MOD_ID) {
                        // check whether we're floor or ceiling
                        auto tileAbove = worldStorage.tile_array()->tile(position + Vec2I(0, 1));
                        auto tileBelow = worldStorage.tile_array()->tile(position + Vec2I(0, -1));
                        bool isFloor = tile->get().foreground != EMPTY_MATERIAL_ID &&
                                       tileAbove.foreground == EMPTY_MATERIAL_ID;
                        bool isCeiling = !isFloor && tile->get().foreground != EMPTY_MATERIAL_ID &&
                                         tileBelow.foreground == EMPTY_MATERIAL_ID;
                        bool isModFloor, isModCeiling;
                        if (modLayer == TileLayer::Foreground) {
                            isModFloor = isFloor;
                            isModCeiling = isCeiling;
                        } else {
                            isModFloor = tile->get().background != EMPTY_MATERIAL_ID &&
                                         tileAbove.background == EMPTY_MATERIAL_ID;
                            isModCeiling = !isModFloor &&
                                           tile->get().background != EMPTY_MATERIAL_ID &&
                                           tileBelow.background == EMPTY_MATERIAL_ID;
                        }

                        // get the appropriate placeables for above/below ground
                        BiomePlaceables const& placeables =
                            ((isFloor && tileAbove.background != EMPTY_MATERIAL_ID) ||
                             (isCeiling && tileBelow.background != EMPTY_MATERIAL_ID))
                                ? newBiome->undergroundPlaceables
                                : newBiome->surfacePlaceables;

                        // determine the proper grass mod or lack thereof
                        ModId grassModId = NO_MOD_ID;
                        if (isModFloor) {
                            auto grassChance = static_random_float(worldTemplate->world_seed(),
                                                                   position[0], position[1]);
                            if (is_real_mod(placeables.grassMod) &&
                                grassChance <= placeables.grassModDensity)
                                grassModId = placeables.grassMod;
                        } else if (isModCeiling) {
                            auto grassChance = static_random_float(worldTemplate->world_seed(),
                                                                   position[0], position[1]);
                            if (is_real_mod(placeables.ceilingGrassMod) &&
                                grassChance <= placeables.ceilingGrassModDensity)
                                grassModId = placeables.ceilingGrassMod;
                        }

                        // set the selected grass mod
                        auto foreground = modLayer == TileLayer::Foreground;
                        auto supportsGrass =
                            materialDatabase.supports_mod(foreground ? tile->get().foreground
                                                                     : tile->get().background,
                                                          grassModId);
                        if (!supportsGrass)
                            return std::unexpected(std::move(supportsGrass.error()));
                        if (*supportsGrass) {
                            tile->get().foregroundMod = foreground ? grassModId : NO_MOD_ID;
                            tile->get().backgroundMod = foreground ? NO_MOD_ID : grassModId;
                        }
                    }
                } else {
                    tile->get().foregroundMod = NO_MOD_ID;
                    tile->get().backgroundMod = NO_MOD_ID;
                }
                {
                    auto collision =
                        biome_foreground_collision(materialDatabase, oldForeground,
                                                   tile->get().foreground, tile->get().collision);
                    if (!collision)
                        return std::unexpected(std::move(collision.error()));
                    tile->get().update_collision(*collision);
                }
            }

            if (tile->get().biomeTransition && !blockInfo.biomeTransition) {
                tile->get().biomeTransition = false;
                if (!is_solid_colliding(tile->get().collision))
                    biomeItemTiles.push_back(position);
            }
        }
    }

    auto simplePlacePlant = [&](std::shared_ptr<Plant> const& plant,
                                Vec2I const& position) -> std::expected<bool, StarException> {
        if (!plant)
            return false;
        auto spaces = plant->spaces();
        auto roots = plant->roots();
        auto primaryRoot = plant->primary_root();
        auto biome =
            worldLayout->get_biome(worldStorage.tile_array()->tile(position).blockBiomeIndex);
        if (!biome)
            return std::unexpected(std::move(biome.error()));
        auto blockBiome = biome->get();

        auto positionValid = [&](Vec2I const& pos) -> std::expected<bool, StarException> {
            auto const& primaryTile = worldStorage.tile_array()->tile(pos);
            auto const& primaryRootTile = worldStorage.tile_array()->tile(pos + primaryRoot);
            if (is_connectable_material(primaryTile.foreground) ||
                !is_connectable_material(primaryRootTile.foreground))
                return false;

            for (auto const& root : roots) {
                auto const& rootTile = worldStorage.tile_array()->tile(root + pos);
                if (!is_connectable_material(rootTile.foreground) ||
                    rootTile.blockBiomeIndex != primaryTile.blockBiomeIndex ||
                    (rootTile.foreground != blockBiome->mainBlock &&
                     !blockBiome->subBlocks.contains(rootTile.foreground)))
                    return false;
            }
            for (auto const& space : spaces) {
                auto tilePos = space + pos;
                auto occupying = worldServer_.at_tile<TileEntity>(tilePos);
                if (!occupying)
                    return std::unexpected(std::move(occupying.error()));
                if (!occupying->empty() ||
                    worldStorage.tile_array()->tile(tilePos).foreground != EMPTY_MATERIAL_ID)
                    return false;
            }
            return true;
        };

        static std::array<Vec2I, 9> const offsets = {
            {{0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {-1, 1}, {-1, -1}, {1, 1}, {1, -1}}};
        for (auto const& offset : offsets) {
            auto pos = position + offset;
            auto valid = positionValid(pos);
            if (!valid)
                return valid;
            if (!*valid)
                continue;
            if (auto positioned = plant->set_tile_position(pos); !positioned)
                return std::unexpected(std::move(positioned.error()));
            if (auto added = worldServer_.add_entity(plant); !added)
                return std::unexpected(std::move(added.error()));
            return true;
        }
        return false;
    };

    BiomeResources resources{content};
    auto placeBiomeItem = [&](BiomeItem const& item,
                              Vec2I const& position) -> std::expected<void, StarException> {
        auto seed = worldTemplate->seed_for(position[0], position[1]);
        auto placePlant = [&](auto const& variant) -> std::expected<void, StarException>
        requires requires(PlantDatabase const& database) { database.create_plant(variant, seed); }
        {
            auto plant = resources.create_plant(variant, seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = simplePlacePlant(*plant, position); !placed)
                return std::unexpected(std::move(placed.error()));
            return {};
        };

        if (std::holds_alternative<GrassVariant>(item))
            return placePlant(std::get<GrassVariant>(item));
        if (std::holds_alternative<BushVariant>(item))
            return placePlant(std::get<BushVariant>(item));
        if (std::holds_alternative<TreePair>(item)) {
            auto const& pair = std::get<TreePair>(item);
            return placePlant(seed % 2 == 0 ? pair.first : pair.second);
        }
        if (std::holds_alternative<ObjectPool>(item)) {
            auto object =
                resources.create_object(worldServer_, std::get<ObjectPool>(item), position, seed);
            if (!object)
                return std::unexpected(std::move(object.error()));
            if (*object && (*object)->biome_placed()) {
                if (auto added = worldServer_.add_entity(*object); !added)
                    return added;
            }
        }
        return {};
    };

    for (auto const& position : biomeItemTiles) {
        auto tile = worldServer_.modify_server_tile(position);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            continue;
        auto biome = worldLayout->get_biome((*tile)->get().blockBiomeIndex);
        if (!biome)
            return std::unexpected(std::move(biome.error()));
        // Keep the distribution owner alive across entity placement callbacks.
        auto blockBiome = biome->get();
        auto above = worldServer_.get_server_tile(position + Vec2I{0, 1});
        if (!above)
            return std::unexpected(std::move(above.error()));
        bool solidAbove = is_solid_colliding(above->get().collision);
        auto below = worldServer_.get_server_tile(position + Vec2I{0, -1});
        if (!below)
            return std::unexpected(std::move(below.error()));
        bool solidBelow = is_solid_colliding(below->get().collision);

        auto placeMode = [&](BiomePlaceables const& placeables,
                             BiomePlacementMode mode) -> std::expected<void, StarException> {
            for (auto const& distribution : placeables.itemDistributions) {
                if (distribution.mode() != mode || !distribution.can_place_decoration())
                    continue;
                auto item = distribution.item_at(position[0], position[1]);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                if (*item && !std::holds_alternative<MicroDungeonNames>((*item)->get())) {
                    if (auto placed = placeBiomeItem((*item)->get(), position); !placed)
                        return placed;
                }
            }
            return {};
        };

        if ((*tile)->get().background != EMPTY_MATERIAL_ID) {
            if (auto background =
                    placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Background);
                !background)
                return background;
            if (solidAbove) {
                if (auto ceiling =
                        placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Ceiling);
                    !ceiling)
                    return ceiling;
            }
            if (solidBelow) {
                if (auto floor =
                        placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Floor);
                    !floor)
                    return floor;
            }
        } else if (solidBelow) {
            if (auto floor = placeMode(blockBiome->surfacePlaceables, BiomePlacementMode::Floor);
                !floor)
                return floor;
        }
    }

    return {};
}

std::expected<bool, StarException> WorldGenerator::place_plant_(MaterialDatabase const& materials,
                                                                WorldStorage& worldStorage,
                                                                std::shared_ptr<Plant> const& plant,
                                                                Vec2I const& position) {
    if (!plant)
        return false;

    auto spaces = plant->spaces();
    auto roots = plant->roots();
    auto& tiles = *worldStorage.tile_array();

    // Keep snapshots: the adjustment passes may overwrite either source tile.
    auto const primaryTile = tiles.tile(position);
    auto const rootTile = tiles.tile(position + plant->primary_root());
    if (primaryTile.dungeonId != NO_DUNGEON_ID || rootTile.dungeonId != NO_DUNGEON_ID)
        return false;
    if (is_connectable_material(primaryTile.foreground) ||
        !is_connectable_material(rootTile.foreground))
        return false;
    bool adjustBackground =
        primaryTile.background == EMPTY_MATERIAL_ID || primaryTile.background == NULL_MATERIAL_ID;
    auto const owner = tiles.sector_for(position);
    auto mayAdjust = [&](Vec2I const& pos, ServerTile const& tile) {
        if (tile.dungeonId != NO_DUNGEON_ID || tile.rootSource)
            return false;
        auto neighbor = tiles.sector_for(pos);
        return neighbor == owner ||
               worldStorage.sector_generation_level(neighbor) < SectorGenerationLevel::Complete;
    };

    // First bail out if we can't fit anything we're not adjusting
    for (auto const& space : spaces) {
        auto spacePosition = position + space;
        bool canAdjust = within_plant_adjustment(space);
        if (canAdjust) {
            if (!mayAdjust(spacePosition, tiles.tile(spacePosition)))
                return false;
            auto occupying = worldServer_.at_tile<Plant>(spacePosition);
            if (!occupying)
                return std::unexpected(std::move(occupying.error()));
            if (!occupying->empty())
                return false;
        }

        // Bail out if we hit a different plant's root tile, or if we're not in the
        // adjustment space and we hit a non-empty tile.
        auto const& tile = space == Vec2I{} ? primaryTile : tiles.tile(spacePosition);
        if (tile.rootSource || (!canAdjust && tile.foreground != EMPTY_MATERIAL_ID))
            return false;
    }

    // Validate the entire support before changing any tile.
    for (auto const& root : roots) {
        auto const pos = position + root;
        auto const& support = tiles.tile(pos);
        if (!within_plant_adjustment(root) && !is_connectable_material(support.foreground))
            return false;
        if (!is_real_material(support.foreground) && !mayAdjust(pos, support))
            return false;
    }

    // Clear all the necessary blocks within the adjustment limit
    for (auto const& space : spaces) {
        if (!within_plant_adjustment(space))
            continue;
        auto spacePosition = position + space;
        auto tile = tiles.modify_tile(spacePosition);
        if (!tile)
            return false;
        auto& spaceTile = tile->get();
        auto before = spaceTile.get_collision();
        if (is_connectable_material(spaceTile.foreground))
            spaceTile = primaryTile;
        if (adjustBackground)
            spaceTile.background = EMPTY_MATERIAL_ID;
        spaceTile.update_collision(CollisionKind::None);
        if (spaceTile.get_collision() != before)
            world_impl::invalidate_collision_cache(tiles, RectI::with_size(spacePosition, {1, 1}));
    }

    // Make all the root blocks a real material based on the primary root.
    std::optional<CollisionKind> rootCollision;
    for (auto const& root : roots) {
        auto rootPosition = position + root;
        auto tile = tiles.modify_tile(rootPosition);
        if (!tile)
            return false;
        auto& supportTile = tile->get();
        if (is_real_material(supportTile.foreground))
            continue;
        if (!rootCollision) {
            auto collision = materials.material_collision_kind(rootTile.foreground);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            rootCollision = *collision;
        }
        auto before = supportTile.get_collision();
        supportTile = rootTile;
        supportTile.update_collision(*rootCollision);
        if (supportTile.get_collision() != before)
            world_impl::invalidate_collision_cache(tiles, RectI::with_size(rootPosition, {1, 1}));
    }
    if (auto positioned = plant->set_tile_position(position); !positioned)
        return std::unexpected(std::move(positioned.error()));
    if (auto added = worldServer_.add_entity(plant); !added)
        return std::unexpected(std::move(added.error()));
    return true;
}

}  // namespace Star
