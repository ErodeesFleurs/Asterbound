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
import star.status_effect_entity;
import star.projectile;
import star.entity_rendering;
import star.object;
import star.container_entity;
import star.container_object;
import star.aggressive_entity;
import star.monster_database;
import star.monster;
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
        return std::unexpected(std::move(oldCollision.error()));
    if (oldForeground == newForeground)
        return is_preserved_tile_collision_override(currentCollision) ? currentCollision
                                                                      : *oldCollision;
    auto newCollision = materials.material_collision_kind(newForeground);
    if (!newCollision)
        return std::unexpected(std::move(newCollision.error()));

    if (currentCollision != *oldCollision && is_preserved_tile_collision_override(currentCollision))
        return currentCollision;

    return *newCollision;
}

}}  // namespace Star

import star.projectile_database;
import star.liquids_database;
import star.vehicle_database;
import star.world_generation;
import star.micro_dungeon;
import star.stagehand_database;
import star.item_database;
import star.object_database;
import star.treasure;

namespace Star {

static int const PLANT_ADJUSTMENT_LIMIT = 2;

static std::expected<std::shared_ptr<Object>, StarException>
create_biome_object(WorldServer& world, ObjectPool const& pool, Vec2I const& position,
                    std::uint64_t seed) {
    auto objects = world.root().object_database();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto direction = seed % 2 ? Direction::Left : Direction::Right;
    // An empty pool historically passed a default name and parameters to placement.
    if (pool.empty())
        return (*objects)->create_for_placement(world, String{}, position, direction, Json{});
    auto const& [name, parameters] = pool.items()[pool.select_index(seed)].second;
    return (*objects)->create_for_placement(world, name, position, direction, parameters);
}

std::expected<std::shared_ptr<LiquidWorld>, StarException> LiquidWorld::create(WorldServer& world) {
    struct MakeShared final : LiquidWorld {
        explicit MakeShared(WorldServer& world) : LiquidWorld(world) {}
    };
    auto liquids = world.root().liquids_database();
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));
    auto materials = world.root().material_database();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto result = std::make_shared<MakeShared>(world);
    result->liquidsDatabase_ = std::move(*liquids);
    result->materialDatabase_ = std::move(*materials);
    return result;
}

Vec2I LiquidWorld::unique_location(Vec2I const& location) const {
    return worldServer_.geometry().xwrap(location);
}

std::expected<float, StarException> LiquidWorld::drain_level(Vec2I const& location) const {
    auto worldTemplate = worldServer_.world_template();
    if (!(location[1] > worldTemplate->underground_level()))
        return 0.0f;
    auto tile = worldServer_.get_server_tile(location);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    auto blocked = materialDatabase_->blocks_liquid_flow(tile->get().background);
    if (!blocked)
        return std::unexpected(std::move(blocked.error()));
    if (*blocked)
        return 0.0f;

    auto below = worldServer_.get_server_tile(location + Vec2I(0, -1));
    if (!below)
        return std::unexpected(std::move(below.error()));
    auto const& belowTile = below->get();
    auto backgroundBlocks = materialDatabase_->blocks_liquid_flow(belowTile.background);
    if (!backgroundBlocks)
        return std::unexpected(std::move(backgroundBlocks.error()));
    if (*backgroundBlocks)
        return liquidsDatabase_->background_drain();
    auto foregroundBlocks = materialDatabase_->blocks_liquid_flow(belowTile.foreground);
    if (!foregroundBlocks)
        return std::unexpected(std::move(foregroundBlocks.error()));
    return *foregroundBlocks || belowTile.liquid.source ? liquidsDatabase_->background_drain()
                                                        : 0.0f;
}

std::expected<CellularLiquidCell<LiquidId>, StarException>
LiquidWorld::cell(Vec2I const& location) const {
    auto result = worldServer_.get_server_tile(location);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& tile = result->get();
    auto blocked = materialDatabase_->blocks_liquid_flow(tile.foreground);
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
    auto written = worldServer_.set_liquid(location, *flow.liquid, flow.level, flow.pressure);
    if (!written)
        return std::unexpected(std::move(written.error()));
    auto result = worldServer_.get_server_tile(location);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& tile = result->get();
    if (auto interaction =
            materialDatabase_->liquid_material_interaction(*flow.liquid, tile.background);
        interaction && !interaction->topOnly && tile.liquid.level >= interaction->consumeLiquid) {
        auto modified = worldServer_.modify_server_tile(location);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
        if (*modified) {
            auto& target = (*modified)->get();
            target.liquid.drain(interaction->consumeLiquid);
            target.background = interaction->transformTo;
            auto activated = worldServer_.activate_liquid_location(location);
            if (!activated)
                return std::unexpected(std::move(activated.error()));
        }
    }
    if (auto interaction =
            materialDatabase_->liquid_mod_interaction(*flow.liquid, tile.backgroundMod);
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
    auto handleInteraction = [this](Vec2I const& target, LiquidId current,
                                    LiquidId other) -> std::expected<void, StarException> {
        auto interaction = liquidsDatabase_->interact(current, other);
        if (!interaction)
            return {};
        if (auto material = interaction->maybe_left_ref()) {
            auto placed = worldServer_.modify_tile(target,
                                                   PlaceMaterial{.layer = TileLayer::Foreground,
                                                                 .material = material->get(),
                                                                 .materialHueShift = 0},
                                                   false);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
            return {};
        }
        auto level = worldServer_.liquid_level(target).level;
        return worldServer_.set_liquid(target, interaction->right_ref(), level, level);
    };
    if (auto result = handleInteraction(a, aLiquid, bLiquid); !result)
        return std::unexpected(std::move(result.error()));
    return handleInteraction(b, bLiquid, aLiquid);
}

std::expected<void, StarException>
LiquidWorld::liquid_collision(Vec2I const& liquidPos, LiquidId liquidId, Vec2I const& blockPos) {
    auto result = worldServer_.get_server_tile(blockPos);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto const& block = result->get();
    if (auto interaction =
            materialDatabase_->liquid_material_interaction(liquidId, block.foreground);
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
            auto multicolor = materialDatabase_->is_multi_color(interaction->transformTo);
            if (!multicolor)
                return std::unexpected(std::move(multicolor.error()));
            if (!*multicolor)
                target.foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            auto activated = worldServer_.activate_liquid_location(liquidPos);
            if (!activated)
                return std::unexpected(std::move(activated.error()));
        }
    }
    if (auto interaction = materialDatabase_->liquid_mod_interaction(liquidId, block.foregroundMod);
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
    auto materials = world.root().material_database();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto result = std::make_shared<MakeShared>(world);
    result->materialDatabase_ = std::move(*materials);
    return result;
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
            auto behavior = materialDatabase_->falling_behavior(tile->get().foreground);
            if (!behavior || *behavior != FallingBehavior::Stationary)
                return behavior;
        }
    }

    // The old below probe also requested its sector. Keep that request when
    // skipping a stationary source would otherwise leave a different sector asleep.
    if (y > 0 && (y % WORLD_SECTOR_SIZE == 0 || std::cmp_equal(y, geometry.height()))) {
        auto signaled = worldServer_.signal_region(RectI::with_size({location[0], y - 1}, {1, 1}));
        if (!signaled)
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
        return std::unexpected(std::move(occupied.error()));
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

    auto collision = materialDatabase_->material_collision_kind(source.foreground);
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

DungeonGeneratorWorld::DungeonGeneratorWorld(WorldServer& worldServer, bool markForActivation)
    : worldServer_(worldServer),
      markForActivation_(markForActivation) {}

WorldGeometry DungeonGeneratorWorld::get_world_geometry() const {
    return worldServer_.geometry();
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_region(RectI const& region) {
    auto& generationRoot = worldServer_.root();
    if (!markForActivation_)
        return {};
    {
        auto logged = generationRoot.logger().debug("Marking {} as dungeon region", region);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    {
        auto operationResult = worldServer_.signal_region(region);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    {
        auto operationResult = worldServer_.activate_liquid_region(region);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_terrain(PolyF const& region) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    if (!markForActivation_)
        return {};
    {
        auto logged =
            generationRoot.logger().debug("Marking poly as dungeon terrain region: {}", region);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    worldTemplate->add_custom_terrain_region(region);

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::mark_space(PolyF const& region) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    if (!markForActivation_)
        return {};
    {
        auto logged =
            generationRoot.logger().debug("Marking poly as dungeon space region: {}", region);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    worldTemplate->add_custom_space_region(region);

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_foreground_material(Vec2I const& position, MaterialId material,
                                               MaterialHue hueShift,
                                               MaterialColorVariant colorVariant) {
    auto& generationRoot = worldServer_.root();
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = std::move((*tileResult))) {
        {
            auto operationResult = worldServer_.modify_liquid(position, EMPTY_LIQUID_ID, 0);
            if (!operationResult)
                return std::unexpected(std::move(operationResult.error()));
        }
        tile->get().foreground = material;
        tile->get().foregroundHueShift = hueShift;
        tile->get().foregroundColorVariant = colorVariant;
        tile->get().foregroundMod = NO_MOD_ID;
        tile->get().foregroundModHueShift = MaterialHue();
        auto materialDatabaseResult = generationRoot.material_database();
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
    if (auto tile = std::move((*tileResult))) {
        {
            auto operationResult = worldServer_.modify_liquid(position, EMPTY_LIQUID_ID, 0);
            if (!operationResult)
                return std::unexpected(std::move(operationResult.error()));
        }
        tile->get().background = material;
        tile->get().backgroundHueShift = hueShift;
        tile->get().backgroundColorVariant = colorVariant;
        tile->get().backgroundMod = NO_MOD_ID;
        tile->get().backgroundModHueShift = MaterialHue();
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::place_object(Vec2I const& pos,
                                                                       String const& objectName,
                                                                       Star::Direction direction,
                                                                       Json const& parameters) {
    auto& generationRoot = worldServer_.root();
    {
        auto operationResult = worldServer_.signal_region(RectI::with_size(pos, {1, 1}));
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    auto objectDatabaseResult = generationRoot.object_database();
    if (!objectDatabaseResult)
        return std::unexpected(std::move(objectDatabaseResult.error()));
    auto objectDatabase = std::move((*objectDatabaseResult));
    auto objectResult =
        objectDatabase->create_for_placement(worldServer_, objectName, pos, direction, parameters);
    if (!objectResult)
        return std::unexpected(std::move(objectResult.error()));
    if (auto object = std::move((*objectResult))) {
        auto operationResult = worldServer_.add_entity(object);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    } else {
        auto logged = generationRoot.logger()
                          .warn("Failed to place dungeon object: {} direction: {} position: {}",
                                objectName, static_cast<int>(direction), pos);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::place_vehicle(Vec2F const& pos,
                                                                        String const& vehicleName,
                                                                        Json const& parameters) {
    auto& generationRoot = worldServer_.root();
    {
        auto operationResult = worldServer_.signal_region(RectI::with_size(Vec2I(pos), {1, 1}));
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    auto vehicleDatabaseResult = generationRoot.vehicle_database();
    if (!vehicleDatabaseResult)
        return std::unexpected(std::move(vehicleDatabaseResult.error()));
    auto vehicleDatabase = std::move((*vehicleDatabaseResult));
    auto vehicleParameters = parameters.opt().value_or(JsonObject{}).set("persistent", true);
    if (!vehicleParameters)
        return std::unexpected(std::move(vehicleParameters.error()));
    auto created = vehicleDatabase->create(vehicleName, std::move(*vehicleParameters));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto vehicle = std::move(*created);
    vehicle->set_position(pos);
    {
        auto operationResult = worldServer_.add_entity(vehicle);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::place_surface_biome_items(Vec2I const& pos) {
    auto potential = worldServer_.world_template()->potential_biome_items_at(pos[0], pos[1]);
    if (!potential)
        return std::unexpected(std::move(potential.error()));
    return place_biome_items_(pos, potential->surfaceBiomeItems);
}

std::expected<void, StarException> DungeonGeneratorWorld::place_biome_tree(Vec2I const& pos) {
    auto const& worldTemplate = worldServer_.world_template();
    auto biome = worldTemplate->block_biome(pos[0], pos[1]);
    if (!biome)
        return std::unexpected(std::move(biome.error()));
    if (*biome) {
        auto signalled = worldServer_.signal_region(RectI::with_size(pos, {1, 1}));
        if (!signalled)
            return std::unexpected(std::move(signalled.error()));
        auto seed = worldTemplate->seed_for(pos[0], pos[1]);
        if (auto tree = (*biome)->surfacePlaceables.first_tree()) {
            auto plants = worldServer_.root().plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(tree->get(), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            return place_plant_(*plant, pos);
        }
    }
    return {};
}

// yay, copy paste coding, kyren WILL kill me
std::expected<void, StarException>
DungeonGeneratorWorld::place_plant_(std::shared_ptr<Plant> const& plant, Vec2I const& position) {
    auto& generationRoot = worldServer_.root();
    if (!plant)
        return {};

    auto spaces = plant->spaces();
    auto roots = plant->roots();
    auto primaryRoot = plant->primary_root();
    auto backgroundResult = worldServer_.get_server_tile(position);
    if (!backgroundResult)
        return std::unexpected(std::move(backgroundResult.error()));
    auto background = std::move(backgroundResult->get().background);
    bool adjustBackground = background == EMPTY_MATERIAL_ID || background == NULL_MATERIAL_ID;

    auto withinAdjustment = [=](Vec2I const& pos) {
        return PLANT_ADJUSTMENT_LIMIT - std::abs(pos[0]) > 0 &&
               PLANT_ADJUSTMENT_LIMIT - std::abs(pos[1]) > 0;
    };

    // Bail out if we don't have at least one free space, and root in the primary
    // root position, or if we're in a dungeon region.
    auto primaryTileResult = worldServer_.get_server_tile(position);
    if (!primaryTileResult)
        return std::unexpected(std::move(primaryTileResult.error()));
    auto primaryTile = std::move(primaryTileResult->get());
    auto rootTileResult = worldServer_.get_server_tile(position + primaryRoot);
    if (!rootTileResult)
        return std::unexpected(std::move(rootTileResult.error()));
    auto rootTile = std::move(rootTileResult->get());
    if (is_connectable_material(primaryTile.foreground) ||
        !is_connectable_material(rootTile.foreground))
        return {};

    // First bail out if we can't fit anything we're not adjusting
    for (auto space : spaces) {
        Vec2I spacePosition = space + position;

        if (auto existingPlant = [&]() -> std::expected<bool, StarException> {
                return [&]() -> std::expected<bool, StarException> {
                    auto left = [&]() -> std::expected<bool, StarException> {
                        auto condition = std::move(withinAdjustment(space));
                        return static_cast<bool>(condition);
                    }();
                    if (!left)
                        return std::unexpected(std::move(left.error()));
                    if (!*left)
                        return false;
                    auto plantQuery = worldServer_.at_tile<Plant>(spacePosition);
                    if (!plantQuery)
                        return std::unexpected(std::move(plantQuery.error()));
                    auto condition = std::move(!(*plantQuery).empty());
                    return static_cast<bool>(condition);
                }();
            }();
            !existingPlant)
            return std::unexpected(std::move(existingPlant.error()));
        else if (*existingPlant)
            return {};

        // Bail out if we hit a different plant's root tile, or if we're not in the
        // adjustment space and we hit a non-empty tile.
        auto tileResult = worldServer_.get_server_tile(spacePosition);
        if (!tileResult)
            return std::unexpected(std::move(tileResult.error()));
        auto tile = std::move(tileResult->get());
        if (tile.rootSource ||
            (!withinAdjustment(space) &&
             !(tile.foreground == EMPTY_MATERIAL_ID || tile.foreground == NULL_MATERIAL_ID)))
            return {};
    }

    // Check all the roots outside of the adjustment limit
    for (auto root : roots) {
        root += position;
        if (auto unsupportedRoot = [&]() -> std::expected<bool, StarException> {
                return [&]() -> std::expected<bool, StarException> {
                    auto left = [&]() -> std::expected<bool, StarException> {
                        auto condition = std::move(!withinAdjustment(root));
                        return static_cast<bool>(condition);
                    }();
                    if (!left)
                        return std::unexpected(std::move(left.error()));
                    if (!*left)
                        return false;
                    auto rootCheck = worldServer_.get_server_tile(root);
                    if (!rootCheck)
                        return std::unexpected(std::move(rootCheck.error()));
                    auto condition =
                        std::move(!is_connectable_material(rootCheck->get().foreground));
                    return static_cast<bool>(condition);
                }();
            }();
            !unsupportedRoot)
            return std::unexpected(std::move(unsupportedRoot.error()));
        else if (*unsupportedRoot)
            return {};
    }

    // Clear all the necessary blocks within the adjustment limit
    for (auto space : spaces) {
        if (!withinAdjustment(space))
            continue;

        space += position;
        auto tileResult = worldServer_.modify_server_tile(space);
        if (!tileResult)
            return std::unexpected(std::move(tileResult.error()));
        if (auto tile = std::move((*tileResult))) {
            if (is_connectable_material(tile->get().foreground))
                tile->get() = primaryTile;
            if (adjustBackground)
                tile->get().background = EMPTY_MATERIAL_ID;
            tile->get().collision = CollisionKind::None;
            auto materialDatabaseResult = generationRoot.material_database();
            if (!materialDatabaseResult)
                return std::unexpected(std::move(materialDatabaseResult.error()));
            auto tileCollisionResult =
                (*materialDatabaseResult)->material_collision_kind(tile->get().foreground);
            if (!tileCollisionResult)
                return std::unexpected(std::move(tileCollisionResult.error()));
            tile->get().update_collision(*tileCollisionResult);
        } else {
            return {};
        }
    }

    // Make all the root blocks a real material based on the primary root.
    for (auto root : roots) {
        root += position;
        auto tileResult = worldServer_.modify_server_tile(root);
        if (!tileResult)
            return std::unexpected(std::move(tileResult.error()));
        if (auto tile = std::move((*tileResult))) {
            if (!is_real_material(tile->get().foreground)) {
                tile->get() = rootTile;
                auto materialDatabaseResult = generationRoot.material_database();
                if (!materialDatabaseResult)
                    return std::unexpected(std::move(materialDatabaseResult.error()));
                auto tileCollisionResult =
                    (*materialDatabaseResult)->material_collision_kind(tile->get().foreground);
                if (!tileCollisionResult)
                    return std::unexpected(std::move(tileCollisionResult.error()));
                tile->get().update_collision(*tileCollisionResult);
            }
        } else {
            return {};
        }
    }
    {
        auto operationResult = plant->set_tile_position(position);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    {
        auto operationResult = worldServer_.add_entity(plant);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::place_biome_items_(Vec2I const& pos,
                                          List<BiomeItemPlacement>& potentialItems) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    {
        auto operationResult = worldServer_.signal_region(RectI::with_size(pos, {1, 1}));
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }
    std::sort(potentialItems.begin(), potentialItems.end(), std::less<BiomeItemPlacement>());
    for (auto const& placement : potentialItems) {
        auto seed = worldTemplate->seed_for(placement.position[0], placement.position[1]);
        if (std::holds_alternative<GrassVariant>(placement.item)) {
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(std::get<GrassVariant>(placement.item), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(*plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<BushVariant>(placement.item)) {
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(std::get<BushVariant>(placement.item), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(*plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<TreePair>(placement.item)) {
            auto const& treePair = std::get<TreePair>(placement.item);
            auto const& treeVariant = seed % 2 == 0 ? treePair.first : treePair.second;
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(treeVariant, seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(*plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<ObjectPool>(placement.item)) {
            auto object = create_biome_object(worldServer_, std::get<ObjectPool>(placement.item),
                                              placement.position, seed);
            if (!object)
                return std::unexpected(std::move(object.error()));
            if (*object) {
                auto added = worldServer_.add_entity(*object);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
        } else if (std::holds_alternative<TreasureBoxSet>(placement.item)) {
            auto const& treasureSet = std::get<TreasureBoxSet>(placement.item).name;
            auto direction = seed % 2 ? Direction::Left : Direction::Right;
            auto treasures = generationRoot.treasure_database();
            if (!treasures)
                return std::unexpected(std::move(treasures.error()));
            auto chest = (*treasures)
                             ->create_treasure_chest(worldServer_, treasureSet, placement.position,
                                                     direction, seed);
            if (!chest)
                return std::unexpected(std::move(chest.error()));
            if (auto treasureContainer = std::move((*chest))) {
                auto operationResult = worldServer_.add_entity(treasureContainer);
                if (!operationResult)
                    return std::unexpected(std::move(operationResult.error()));
            }
        }
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::add_drop(Vec2F const& position,
                                                                   ItemDescriptor const& item) {
    auto& generationRoot = worldServer_.root();
    {
        auto dropResult = ItemDrop::create_randomized_drop(generationRoot, item, position);
        if (!dropResult)
            return std::unexpected(std::move(dropResult.error()));
        auto operationResult = worldServer_.add_entity((*dropResult));
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::spawn_npc(Vec2F const& position,
                                                                    Json const& parameters) {
    auto& generationRoot = worldServer_.root();
    auto kindResult = parameters.get_string("kind");
    if (!kindResult)
        return std::unexpected(std::move(kindResult.error()));
    auto kind = std::move((*kindResult));
    if (auto isNpc = [&]() -> std::expected<bool, StarException> {
            auto kindMatch = kind.equals("npc", String::CaseInsensitive);
            if (!kindMatch)
                return std::unexpected(std::move(kindMatch.error()));
            auto condition = std::move((*kindMatch));
            return static_cast<bool>(condition);
        }();
        !isNpc)
        return std::unexpected(std::move(isNpc.error()));
    else if (*isNpc) {
        auto npcDatabaseResult = generationRoot.npc_database();
        if (!npcDatabaseResult)
            return std::unexpected(std::move(npcDatabaseResult.error()));
        auto npcDatabase = std::move((*npcDatabaseResult));
        auto seedResult = parameters.get_uint("seed", generationRoot.random().next_u64());
        if (!seedResult)
            return std::unexpected(std::move(seedResult.error()));
        std::uint64_t seed = std::move((*seedResult));
        auto speciesResult = parameters.get_string("species");
        if (!speciesResult)
            return std::unexpected(std::move(speciesResult.error()));
        String species = std::move((*speciesResult));
        auto typeNameResult = parameters.get_string("typeName", "default");
        if (!typeNameResult)
            return std::unexpected(std::move(typeNameResult.error()));
        String typeName = std::move((*typeNameResult));
        auto uniqueParametersResult = parameters.get_object("parameters", {});
        if (!uniqueParametersResult)
            return std::unexpected(std::move(uniqueParametersResult.error()));
        JsonObject uniqueParameters = std::move((*uniqueParametersResult));
        if (!uniqueParameters.contains("persistent"))
            uniqueParameters["persistent"] = true;
        auto threatResult = worldServer_.threat_level();
        if (!threatResult)
            return std::unexpected(std::move(threatResult.error()));
        auto variantResult = npcDatabase->generate_npc_variant(species, typeName, (*threatResult),
                                                               seed, uniqueParameters);
        if (!variantResult)
            return std::unexpected(std::move(variantResult.error()));
        auto npcResult = npcDatabase->create_npc(std::move(*variantResult));
        if (!npcResult)
            return std::unexpected(std::move(npcResult.error()));
        auto npc = std::move((*npcResult));
        {
            auto operationResult = npc->feet_offset();
            if (!operationResult)
                return std::unexpected(std::move(operationResult.error()));
            npc->set_position(position - (*operationResult));
        }
        {
            auto operationResult = worldServer_.add_entity(npc);
            if (!operationResult)
                return std::unexpected(std::move(operationResult.error()));
        }
    } else if (auto isMonster = [&]() -> std::expected<bool, StarException> {
                   auto kindMatch = kind.equals("monster", String::CaseInsensitive);
                   if (!kindMatch)
                       return std::unexpected(std::move(kindMatch.error()));
                   auto condition = std::move((*kindMatch));
                   return static_cast<bool>(condition);
               }();
               !isMonster)
        return std::unexpected(std::move(isMonster.error()));
    else if (*isMonster) {
        auto database = generationRoot.monster_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto seed = parameters.get_uint("seed", generationRoot.random().next_u64());
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        auto typeName = parameters.get_string("typeName");
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        auto uniqueParameters = parameters.get_object("parameters", {});
        if (!uniqueParameters)
            return std::unexpected(std::move(uniqueParameters.error()));
        if (!uniqueParameters->contains("persistent"))
            (*uniqueParameters)["persistent"] = true;
        auto variant = (*database)->monster_variant(*typeName, *seed, std::move(*uniqueParameters));
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        auto created = (*database)->create_monster(std::move(*variant));
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto monster = std::move(*created);
        monster->set_position(position);
        {
            auto operationResult = worldServer_.add_entity(monster);
            if (!operationResult)
                return std::unexpected(std::move(operationResult.error()));
        }
    } else
        return std::unexpected(StarException(Star::format("Unknown spawnable kind '{}'", kind)));

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::spawn_stagehand(Vec2F const& position,
                                                                          Json const& definition) {
    auto database = worldServer_.root().stagehand_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto type = definition.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto parameters = definition.get("parameters", Json());
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto stagehand = (*database)->create_stagehand(*type, *parameters);
    if (!stagehand)
        return std::unexpected(std::move(stagehand.error()));
    (*stagehand)->set_position(position);
    return worldServer_.add_entity(std::move(*stagehand));
}

std::expected<void, StarException> DungeonGeneratorWorld::set_liquid(Vec2I const& pos,
                                                                     LiquidStore const& liquid) {
    auto tileResult = worldServer_.modify_server_tile(pos);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto tile = std::move((*tileResult));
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
    auto& generationRoot = worldServer_.root();
    List<WireConnection> outbounds;
    List<WireConnection> inbounds;

    for (auto entry : wireGroup) {
        bool found = false;
        Vec2F positionCenter = center_of_tile(entry);
        RectF bounds = {positionCenter - Vec2F(16, 16), positionCenter + Vec2F(16, 16)};
        auto rangeValuesResult = worldServer_.query<WireEntity>(bounds);
        if (!rangeValuesResult)
            return std::unexpected(std::move(rangeValuesResult.error()));
        auto rangeValues = std::move((*rangeValuesResult));
        for (auto entity : rangeValues) {
            for (std::size_t i = 0; i < entity->node_count(WireDirection::Input); ++i) {
                if (auto inputNodeMatches = [&]() -> std::expected<bool, StarException> {
                        auto nodeOffset = entity->node_position(
                            {.direction = WireDirection::Input, .nodeIndex = i});
                        if (!nodeOffset)
                            return std::unexpected(std::move(nodeOffset.error()));
                        auto condition =
                            std::move(entity->tile_position() + (*nodeOffset) == entry);
                        return static_cast<bool>(condition);
                    }();
                    !inputNodeMatches)
                    return std::unexpected(std::move(inputNodeMatches.error()));
                else if (*inputNodeMatches) {
                    inbounds.push_back(
                        WireConnection{.entityLocation = entity->tile_position(), .nodeIndex = i});
                    found = true;
                }
            }
            for (std::size_t i = 0; i < entity->node_count(WireDirection::Output); ++i) {
                if (auto outputNodeMatches = [&]() -> std::expected<bool, StarException> {
                        auto nodeOffset = entity->node_position(
                            {.direction = WireDirection::Output, .nodeIndex = i});
                        if (!nodeOffset)
                            return std::unexpected(std::move(nodeOffset.error()));
                        auto condition =
                            std::move(entity->tile_position() + (*nodeOffset) == entry);
                        return static_cast<bool>(condition);
                    }();
                    !outputNodeMatches)
                    return std::unexpected(std::move(outputNodeMatches.error()));
                else if (*outputNodeMatches) {
                    outbounds.push_back(
                        WireConnection{.entityLocation = entity->tile_position(), .nodeIndex = i});
                    found = true;
                }
            }
        }
        if (!found) {
            auto logged =
                generationRoot.logger().warn("Dungeon wire endpoint not found. {}", entry);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }

    if (!outbounds.size() || !inbounds.size()) {
        {
            auto logged = generationRoot.logger().warn("Dungeon wires did not make a circuit.");
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
        return {};
    }

    for (auto outbound : outbounds) {
        auto outputEntities = worldServer_.at_tile<WireEntity>(outbound.entityLocation);
        if (!outputEntities)
            return std::unexpected(std::move(outputEntities.error()));
        auto outputEntity = (*outputEntities).first();
        if (!outputEntity)
            return std::unexpected(std::move(outputEntity.error()));
        auto out = std::move(outputEntity->get());
        for (auto inbound : inbounds) {
            auto inputEntities = worldServer_.at_tile<WireEntity>(inbound.entityLocation);
            if (!inputEntities)
                return std::unexpected(std::move(inputEntities.error()));
            auto inputEntity = (*inputEntities).first();
            if (!inputEntity)
                return std::unexpected(std::move(inputEntity.error()));
            auto in = std::move(inputEntity->get());
            {
                auto inputConnectionAdded =
                    in->add_node_connection({.direction = WireDirection::Input,
                                             .nodeIndex = inbound.nodeIndex},
                                            outbound);
                if (!inputConnectionAdded)
                    return std::unexpected(std::move(inputConnectionAdded.error()));
            }
            {
                auto outputConnectionAdded =
                    out->add_node_connection({.direction = WireDirection::Output,
                                              .nodeIndex = outbound.nodeIndex},
                                             inbound);
                if (!outputConnectionAdded)
                    return std::unexpected(std::move(outputConnectionAdded.error()));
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
    auto tile = std::move((*tileResult));
    if (tile) {
        tile->get().foregroundMod = mod;
        tile->get().foregroundModHueShift = hueShift;
    }

    return {};
}

std::expected<void, StarException>
DungeonGeneratorWorld::set_background_mod(Vec2I const& position, ModId mod, MaterialHue hueShift) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto tile = std::move((*tileResult));
    if (tile) {
        tile->get().backgroundMod = mod;
        tile->get().foregroundModHueShift = hueShift;
    }

    return {};
}

std::expected<void, StarException> DungeonGeneratorWorld::set_tile_protection(DungeonId dungeonId,
                                                                              bool isProtected) {
    {
        auto operationResult = worldServer_.set_tile_protection(dungeonId, isProtected);
        if (!operationResult)
            return std::unexpected(std::move(operationResult.error()));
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
    auto const& worldTemplate = worldServer_.world_template();
    auto blockResult = worldTemplate->block_info(position[0], position[1]);
    if (!blockResult)
        return std::unexpected(std::move(blockResult.error()));
    auto const& block = std::move((*blockResult));
    return block.oceanLiquid != EMPTY_LIQUID_ID && position[1] < block.oceanLiquidLevel;
}

std::expected<DungeonId, StarException>
DungeonGeneratorWorld::get_dungeon_id_at(Vec2I const& position) {
    auto tileResult = worldServer_.get_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    auto dungeonId = std::move(tileResult->get().dungeonId);

    return dungeonId;
}

std::expected<void, StarException> DungeonGeneratorWorld::set_dungeon_id_at(Vec2I const& position,
                                                                            DungeonId dungeonId) {
    auto tileResult = worldServer_.modify_server_tile(position);
    if (!tileResult)
        return std::unexpected(std::move(tileResult.error()));
    if (auto tile = std::move((*tileResult)))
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
        auto entityRemoved = worldServer_.remove_entity(entity->entity_id(), false);
        if (!entityRemoved)
            return std::unexpected(std::move(entityRemoved.error()));
    }

    return {};
}

SpawnerWorld::SpawnerWorld(WorldServer& worldServer) : worldServer_(worldServer) {}

WorldGeometry SpawnerWorld::geometry() const {
    return worldServer_.geometry();
}

List<RectF> SpawnerWorld::client_windows() const {
    return worldServer_.client_windows();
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
        return std::unexpected(std::move(collides.error()));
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
    auto added = worldServer_.add_entity(entity);
    if (!added)
        return std::unexpected(std::move(added.error()));
    return entity->entity_id();
}

std::expected<void, StarException> SpawnerWorld::despawn_entity(EntityId entityId) {
    return worldServer_.remove_entity(entityId, false);
}

std::shared_ptr<Entity> SpawnerWorld::get_entity(EntityId entityId) const {
    return worldServer_.entity(entityId);
}

WorldGenerator::WorldGenerator(WorldServer& server)
    : worldServer_(server),
      microDungeonFactory_(server.root()) {}

std::expected<void, StarException>
WorldGenerator::generate_sector_level(WorldStorage& worldStorage, Sector const& sector,
                                      SectorGenerationLevel generationLevel) {
    if (generationLevel == SectorGenerationLevel::BaseTiles) {
        {
            auto operationResult1 = prepare_tiles_(worldStorage, sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    } else if (generationLevel == SectorGenerationLevel::MicroDungeons) {
        if (!worldStorage.floating_dungeon_world())
            return generate_micro_dungeons_(worldStorage, sector);
    } else if (generationLevel == SectorGenerationLevel::CaveLiquid) {
        if (!worldStorage.floating_dungeon_world()) {
            auto operationResult1 = generate_cave_liquid_(worldStorage, sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    } else if (generationLevel == SectorGenerationLevel::Finalize) {
        if (!worldStorage.floating_dungeon_world()) {
            auto operationResult1 = prepare_sector_(worldStorage, sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        } else {
            auto operationResult1 = prepare_sector_biome_blocks_(worldStorage, sector);
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        {
            auto operationResult1 = worldServer_.activate_liquid_region(
                worldStorage.tile_array()->sector_region(sector));
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::sector_load_level_changed(WorldStorage& worldStorage, Sector const& sector,
                                          SectorLoadLevel loadLevel) {
    if (loadLevel == SectorLoadLevel::Loaded) {
        if (worldStorage.sector_generation_level(sector) == SectorGenerationLevel::Complete) {
            auto operationResult1 = worldServer_.activate_liquid_region(
                worldStorage.tile_array()->sector_region(sector));
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }

    return {};
}

std::expected<void, StarException> WorldGenerator::terraform_sector(WorldStorage& worldStorage,
                                                                    Sector const& sector) {
    return reapply_biome_(worldStorage, sector);
}

std::expected<void, StarException>
WorldGenerator::init_entity(WorldStorage&, EntityId entityId,
                            std::shared_ptr<Entity> const& entity) {
    auto initialized = entity->init(worldServer_, entityId, EntityMode::Master);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto tileEntity = as<TileEntity>(entity)) {
        auto operationResult1 = worldServer_.update_tile_entity_tiles(tileEntity, false, false);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::destruct_entity(WorldStorage&, std::shared_ptr<Entity> const& entity) {
    if (entity->is_slave())
        return std::unexpected(StarException(
            "Cannot destruct slave entity in WorldStorage, something has gone wrong!"));
    if (auto tileEntity = as<TileEntity>(entity)) {
        auto operationResult1 = worldServer_.update_tile_entity_tiles(tileEntity, true, false);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    auto uninitialized = entity->uninit();
    if (!uninitialized)
        return std::unexpected(std::move(uninitialized.error()));

    return {};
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

std::expected<void, StarException> WorldGenerator::replace_biome_blocks(ServerTile& tile) {
    auto& root = worldServer_.root();
    auto const worldTemplate = worldServer_.world_template();
    auto materialDatabase = root.material_database();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));

    auto biomeResult = worldTemplate->biome(tile.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    auto const& blockBiome = *biomeResult;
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
    auto collision = biome_foreground_collision(**materialDatabase, tile.foreground,
                                                foreground.material, tile.collision);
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

std::expected<void, StarException>
WorldGenerator::prepare_tiles_(WorldStorage& worldStorage,
                               ServerTileSectorArray::Sector const& sector) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    auto materialDatabaseResult = generationRoot.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move((*materialDatabaseResult));
    auto planet = worldTemplate;
    // Generate sector.
    auto tileArray = worldStorage.tile_array();
    RectI sectorRegion = tileArray->sector_region(sector);
    for (int x = sectorRegion.x_min(); x < sectorRegion.x_max(); ++x) {
        for (int y = sectorRegion.y_min(); y < sectorRegion.y_max(); ++y) {
            Vec2I pos(x, y);
            auto tile = tileArray->modify_tile(pos);
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile));
            }
            if (!tile)
                continue;
            auto autoblockInfoResult1 = planet->block_info(pos[0], pos[1]);
            if (!autoblockInfoResult1)
                return std::unexpected(std::move(autoblockInfoResult1.error()));
            auto blockInfo = std::move((*autoblockInfoResult1));

            tile->get().blockBiomeIndex = blockInfo.blockBiomeIndex;
            tile->get().environmentBiomeIndex = blockInfo.environmentBiomeIndex;
            tile->get().biomeTransition = blockInfo.biomeTransition;

            if (tile->get().foreground == NULL_MATERIAL_ID) {
                tile->get().foreground = blockInfo.foreground;
                tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                auto tileforegroundHueShiftResult1 =
                    planet->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                     tile->get().foreground);
                if (!tileforegroundHueShiftResult1)
                    return std::unexpected(std::move(tileforegroundHueShiftResult1.error()));
                tile->get().foregroundHueShift = std::move((*tileforegroundHueShiftResult1));

                auto supportsMod =
                    materialDatabase->supports_mod(tile->get().foreground, blockInfo.foregroundMod);
                if (!supportsMod)
                    return std::unexpected(std::move(supportsMod.error()));
                if (*supportsMod) {
                    tile->get().foregroundMod = blockInfo.foregroundMod;
                    auto tileforegroundModHueShiftResult1 =
                        planet->biome_mod_hue_shift(tile->get().blockBiomeIndex,
                                                    tile->get().foregroundMod);
                    if (!tileforegroundModHueShiftResult1)
                        return std::unexpected(std::move(tileforegroundModHueShiftResult1.error()));
                    tile->get().foregroundModHueShift =
                        std::move((*tileforegroundModHueShiftResult1));
                }
            }

            if (tile->get().background == NULL_MATERIAL_ID) {
                tile->get().background = blockInfo.background;
                tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
                auto tilebackgroundHueShiftResult1 =
                    planet->biome_material_hue_shift(tile->get().blockBiomeIndex,
                                                     tile->get().background);
                if (!tilebackgroundHueShiftResult1)
                    return std::unexpected(std::move(tilebackgroundHueShiftResult1.error()));
                tile->get().backgroundHueShift = std::move((*tilebackgroundHueShiftResult1));

                auto supportsMod =
                    materialDatabase->supports_mod(tile->get().background, blockInfo.backgroundMod);
                if (!supportsMod)
                    return std::unexpected(std::move(supportsMod.error()));
                if (*supportsMod) {
                    tile->get().backgroundMod = blockInfo.backgroundMod;
                    auto tilebackgroundModHueShiftResult1 =
                        planet->biome_mod_hue_shift(tile->get().blockBiomeIndex,
                                                    tile->get().backgroundMod);
                    if (!tilebackgroundModHueShiftResult1)
                        return std::unexpected(std::move(tilebackgroundModHueShiftResult1.error()));
                    tile->get().backgroundModHueShift =
                        std::move((*tilebackgroundModHueShiftResult1));
                }
            }

            if (tile->get().foreground != EMPTY_MATERIAL_ID) {
                tile->get().liquid = LiquidStore();
            } else if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID &&
                       pos[1] < blockInfo.oceanLiquidLevel) {
                float pressure = blockInfo.oceanLiquidLevel - pos[1];
                if (tile->get().background == EMPTY_MATERIAL_ID)
                    tile->get().liquid = LiquidStore::endless(blockInfo.oceanLiquid, pressure);
                else if (blockInfo.encloseLiquids)
                    tile->get().liquid = LiquidStore::filled(blockInfo.oceanLiquid, 1.0f, pressure);
            }
        }
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::generate_micro_dungeons_(WorldStorage& worldStorage, Sector const& sector) {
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
    RectI bounds = sectorTiles.padded(WORLD_SECTOR_SIZE - 1);
    if (auto retry = microDungeonRetries_.find(active.sector);
        retry != microDungeonRetries_.end()) {
        // Nested generation of other sectors cannot invalidate a map node.
        auto ran = run_micro_dungeon_trials_(*worldTemplate, bounds, retry->second);
        if (!ran)
            return std::unexpected(std::move(ran.error()));
        microDungeonRetries_.erase(retry);
    } else {
        MicroDungeonProgress progress;
        auto collected = collect_micro_dungeon_trials_(*worldTemplate, sectorTiles, progress);
        if (!collected)
            return std::unexpected(std::move(collected.error()));
        auto ran = run_micro_dungeon_trials_(*worldTemplate, bounds, progress);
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
    return {};
}

std::expected<void, StarException>
WorldGenerator::collect_micro_dungeon_trials_(WorldTemplate const& worldTemplate,
                                              RectI const& sectorTiles,
                                              MicroDungeonProgress& progress) const {
    progress.queue = queuedPlacements_;

    WorldTemplate::PotentialMicroDungeonItems scratch;
    for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
        for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
            auto potential = worldTemplate.potential_micro_dungeon_items_at(x, y, scratch);
            if (!potential)
                return std::unexpected(std::move(potential.error()));
            auto validity = worldTemplate.biome_item_validity_at(x, y);
            if (!validity)
                return std::unexpected(std::move(validity.error()));
            auto appendValid = [&](std::size_t queueOrder) {
                scratch.append_valid(*validity, [&](WorldTemplate::MicroDungeonItem&& item) {
                    progress.trials.push_back({std::move(item), queueOrder});
                });
            };
            appendValid(0);

            for (std::size_t index = 0; index < progress.queue.size(); ++index) {
                auto sampled =
                    worldTemplate
                        .add_potential_micro_dungeon_items(x, y, scratch,
                                                           progress.queue[index]->distributions);
                if (!sampled)
                    return std::unexpected(std::move(sampled.error()));
                appendValid(index + 1);
            }
        }
    }

    // Non-dungeon candidates must participate in this non-stable sort: their
    // equal keys can affect the order of otherwise indistinguishable anchors.
    std::sort(progress.trials.begin(), progress.trials.end(),
              [](MicroDungeonTrial const& a, MicroDungeonTrial const& b) {
                  if (a.item.priority < b.item.priority)
                      return true;
                  if (b.item.priority < a.item.priority)
                      return false;
                  return a.queueOrder < b.queueOrder;
              });
    return {};
}

std::expected<void, StarException>
WorldGenerator::run_micro_dungeon_trials_(WorldTemplate const& worldTemplate, RectI const& bounds,
                                          MicroDungeonProgress& progress) {
    std::optional<DungeonGeneratorWorld> facade;
    for (; progress.nextTrial < progress.trials.size(); ++progress.nextTrial) {
        auto const& [item, queueOrder] = progress.trials[progress.nextTrial];
        if (!item.dungeonNames)
            continue;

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
            if (!facade)
                facade.emplace(worldServer_, false);

            // Reserve the request through draw callbacks and any suspended
            // postprocessing; another sector must not draw it at a different site.
            if (queued)
                queued->get().state = QueuedPlacementState::Placing;
            auto drawn = microDungeonFactory_.generate(bounds, selected->get(), item.position, seed,
                                                       *threat, *facade);
            if (!drawn || !*drawn) {
                if (queued)
                    queued->get().state = QueuedPlacementState::Pending;
                if (!drawn)
                    return std::unexpected(std::move(drawn.error()));
                continue;
            }
            progress.modifiedTiles.emplace(std::move((*drawn)->modifiedTiles));
            progress.painted = true;
        }

        auto const& modifiedTiles = *progress.modifiedTiles;
        auto tilePosition = modifiedTiles.begin();
        std::ranges::advance(tilePosition, progress.nextTile);
        for (; tilePosition != modifiedTiles.end(); ++tilePosition, ++progress.nextTile) {
            auto tile = worldServer_.modify_server_tile(*tilePosition);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (*tile) {
                auto& tileValue = (*tile)->get();
                auto replaced = replace_biome_blocks(tileValue);
                if (!replaced)
                    return std::unexpected(std::move(replaced.error()));
                if (queued && queued->get().dungeonId)
                    tileValue.dungeonId = *queued->get().dungeonId;
            }
        }

        if (queued) {
            auto fulfilled = queued->get().promise.fulfill(item.position);
            if (!fulfilled)
                return std::unexpected(std::move(fulfilled.error()));
            queued->get().state = QueuedPlacementState::Fulfilled;
        }
        progress.modifiedTiles.reset();
        progress.nextTile = 0;
    }
    return {};
}

std::expected<void, StarException>
WorldGenerator::generate_cave_liquid_(WorldStorage& worldStorage,
                                      ServerTileSectorArray::Sector const& sector) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    auto liquidSeeds = cave_liquid_seeds_(worldStorage, sector);
    if (!liquidSeeds)
        return std::unexpected(std::move(liquidSeeds.error()));
    Set<Vec2I> openNodes = std::move((*liquidSeeds));

    if (!openNodes.size())
        return {};

    auto tileArray = worldStorage.tile_array();

    Vec2I dimensions(tileArray->size());

    auto wrapCoords = [=](Vec2I const& coord) -> Vec2I {
        return Vec2I{positive_mod<int>(coord[0], dimensions[0]), coord[1]};
    };

    RectI sectorTiles = tileArray->sector_region(sector);
    RectI bounds = sectorTiles.padded(Vec2I(WORLD_SECTOR_SIZE - 1, WORLD_SECTOR_SIZE - 1));

    bounds.min()[1] = clamp<int>(bounds.min()[1], 0, dimensions[1] - 1);
    bounds.max()[1] = clamp<int>(bounds.max()[1], 0, dimensions[1] - 1);
    auto materialDatabaseResult = generationRoot.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move((*materialDatabaseResult));

    auto samplePoint = sectorTiles.center();
    auto autoblockInfoResult1 = worldTemplate->block_info(samplePoint[0], samplePoint[1]);
    if (!autoblockInfoResult1)
        return std::unexpected(std::move(autoblockInfoResult1.error()));
    auto blockInfo = std::move((*autoblockInfoResult1));
    LiquidId fillLiquid = blockInfo.caveLiquid;
    bool fillMicrodungeons = blockInfo.fillMicrodungeons;
    bool encloseLiquids = blockInfo.encloseLiquids;

    Set<Vec2I> badNodes;

    for (int i = bounds.x_min(); i <= bounds.x_max(); i++) {
        badNodes.add({i, bounds.y_min()});
        badNodes.add({i, bounds.y_max()});
    }
    for (int i = bounds.y_min(); i <= bounds.y_max(); i++) {
        badNodes.add({bounds.x_min(), i});
        badNodes.add({bounds.x_max(), i});
    }

    Set<Vec2I> candidateNodes;

    auto propose = [&](Vec2I const& position) -> std::expected<void, StarException> {
        if (!bounds.contains(position))
            return {};
        if (candidateNodes.contains(position))
            return {};
        if (badNodes.contains(position))
            return {};
        auto tile = tileArray->tile(wrapCoords(position));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((tile.foreground != NULL_MATERIAL_ID));
        }
        if (tile.foreground != EMPTY_MATERIAL_ID) {
            // Not sure why this doesn't poison solid materials, but it does (occasionally) encounter that case
            auto collision = materialDatabase->material_collision_kind(tile.foreground);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (!BLOCK_COLLISION_SET.contains(*collision))
                badNodes.add(position);
            return {};
        }
        if ((tile.dungeonId != NO_DUNGEON_ID &&
             (!fillMicrodungeons || tile.dungeonId != BIOME_MICRO_DUNGEON_ID)) ||
            (!encloseLiquids && tile.background == EMPTY_MATERIAL_ID) ||
            (tile.liquid.liquid != fillLiquid && tile.liquid.liquid != EMPTY_LIQUID_ID)) {
            badNodes.add(position);
            return {};
        }
        candidateNodes.add(position);
        openNodes.add(position);
        return {};
    };

    while (openNodes.size()) {
        auto node = *openNodes.begin();
        openNodes.remove(node);
        {
            auto operationResult1 = propose(node + Vec2I(-1, 0));
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        {
            auto operationResult1 = propose(node + Vec2I(1, 0));
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
        {
            auto operationResult1 = propose(node + Vec2I(0, -1));
            if (!operationResult1)
                return std::unexpected(std::move(operationResult1.error()));
        }
    }

    Set<Vec2I> visitedNodes;

    auto poison = [&](Vec2I position) {
        if (!bounds.contains(position))
            return;
        if (visitedNodes.contains(position))
            return;
        visitedNodes.add(position);
        auto tile = tileArray->tile(wrapCoords(position));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((tile.foreground != NULL_MATERIAL_ID));
        }
        if (tile.foreground != EMPTY_MATERIAL_ID)
            return;
        badNodes.add(position);
    };

    while (badNodes.size()) {
        auto node = *badNodes.begin();
        badNodes.remove(node);
        candidateNodes.remove(node);
        poison(node + Vec2I(-1, 0));
        poison(node + Vec2I(1, 0));
        poison(node + Vec2I(0, 1));  // upwards, not downwards
    }

    Set<Vec2I> solidSurroundings(candidateNodes);

    auto solids = [&](Vec2I position) {
        auto tile = tileArray->tile(wrapCoords(position));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((tile.foreground != NULL_MATERIAL_ID));
        }
        if (tile.foreground != EMPTY_MATERIAL_ID)
            solidSurroundings.add(position);
    };

    for (auto position : candidateNodes) {
        solids(position + Vec2I(1, 0));
        solids(position + Vec2I(-1, 0));
        solids(position + Vec2I(0, 1));
        solids(position + Vec2I(0, -1));
    }
    auto sampleBiome = worldTemplate->biome(tileArray->tile(samplePoint).blockBiomeIndex);
    if (!sampleBiome)
        return std::unexpected(std::move(sampleBiome.error()));
    MaterialId biomeBlock = (*sampleBiome)->mainBlock;
    Map<Vec2I, float> drops = determine_liquid_level_(candidateNodes, solidSurroundings);
    for (auto iter = drops.begin(); iter != drops.end(); ++iter) {
        auto tile = tileArray->modify_tile(wrapCoords(iter->first));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((tile));
        }
        if (!tile)
            continue;
        if (iter->second)
            tile->get().liquid = LiquidStore::filled(fillLiquid, 1.0f, iter->second);
        if (encloseLiquids && tile->get().background == EMPTY_MATERIAL_ID)
            tile->get().background = biomeBlock;
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::prepare_sector_(WorldStorage& worldStorage,
                                ServerTileSectorArray::Sector const& sector) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    auto materialDatabaseResult = generationRoot.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto planet = worldTemplate;
    auto tileArray = worldStorage.tile_array();
    RectI sectorTiles = tileArray->sector_region(sector);
    world_impl::invalidate_collision_cache(*tileArray, sectorTiles);

    for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
        for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
            Vec2I position(x, y);
            auto tile = tileArray->modify_tile(position);
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile));
            }
            if (!tile)
                continue;
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile->get().foreground != NULL_MATERIAL_ID));
            }

            if (tile->get().liquid.source) {
                auto autoblockInfoResult1 = planet->block_info(position[0], position[1]);
                if (!autoblockInfoResult1)
                    return std::unexpected(std::move(autoblockInfoResult1.error()));
                auto blockInfo = std::move((*autoblockInfoResult1));
                // make sure that ocean liquid never exists on tiles without empty
                // background (except in real dungeons)
                if (!is_real_dungeon(tile->get().dungeonId) &&
                    tile->get().background != EMPTY_MATERIAL_ID)
                    tile->get().liquid.source = false;
                // pressurize liquid under the ocean
                if (blockInfo.oceanLiquid != EMPTY_LIQUID_ID &&
                    position[1] < blockInfo.oceanLiquidLevel) {
                    float pressure = blockInfo.oceanLiquidLevel - position[1];
                    tile->get().liquid.pressure = pressure;
                }
            }

            if (!is_real_material(tile->get().foreground))
                tile->get().foregroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            if (!is_real_material(tile->get().background))
                tile->get().backgroundColorVariant = DEFAULT_MATERIAL_COLOR_VARIANT;
            {
                auto operationResult1 = replace_biome_blocks(tile->get());
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            {
                auto operationResult1 = place_biome_grass_(worldStorage, tile->get(), position);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            {
                auto collision =
                    biome_foreground_collision(**materialDatabaseResult, tile->get().foreground,
                                               tile->get().foreground, tile->get().collision);
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                tile->get().update_collision(*collision);
            }
        }
    }

    List<BiomeItemPlacement> placementQueue;
    for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
        for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
            auto tile = tileArray->tile(Vec2I(x, y));
            if (tile.dungeonId == NO_DUNGEON_ID) {
                auto potential = worldTemplate->potential_biome_items_at(x, y);
                if (!potential)
                    return std::unexpected(std::move(potential.error()));
                auto placements = worldTemplate->valid_biome_items(x, y, std::move(*potential));
                if (!placements)
                    return std::unexpected(std::move(placements.error()));
                for (auto& placement : *placements)
                    placementQueue.push_back(std::move(placement));
            }
        }
    }

    std::sort(placementQueue.begin(), placementQueue.end(), std::less<BiomeItemPlacement>());
    for (auto const& placement : placementQueue) {
        auto seed = worldTemplate->seed_for(placement.position[0], placement.position[1]);
        if (std::holds_alternative<GrassVariant>(placement.item)) {
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(std::get<GrassVariant>(placement.item), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(worldStorage, *plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<BushVariant>(placement.item)) {
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(std::get<BushVariant>(placement.item), seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(worldStorage, *plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<TreePair>(placement.item)) {
            auto const& treePair = std::get<TreePair>(placement.item);
            auto const& treeVariant = seed % 2 == 0 ? treePair.first : treePair.second;
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(treeVariant, seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            if (auto placed = place_plant_(worldStorage, *plant, placement.position); !placed)
                return std::unexpected(std::move(placed.error()));
        } else if (std::holds_alternative<ObjectPool>(placement.item)) {
            auto object = create_biome_object(worldServer_, std::get<ObjectPool>(placement.item),
                                              placement.position, seed);
            if (!object)
                return std::unexpected(std::move(object.error()));
            if (*object) {
                auto added = worldServer_.add_entity(*object);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
        } else if (std::holds_alternative<TreasureBoxSet>(placement.item)) {
            auto const& treasureSet = std::get<TreasureBoxSet>(placement.item).name;
            auto direction = seed % 2 ? Direction::Left : Direction::Right;
            auto treasures = generationRoot.treasure_database();
            if (!treasures)
                return std::unexpected(std::move(treasures.error()));
            auto chest = (*treasures)
                             ->create_treasure_chest(worldServer_, treasureSet, placement.position,
                                                     direction, seed);
            if (!chest)
                return std::unexpected(std::move(chest.error()));
            if (auto treasureContainer = std::move((*chest))) {
                auto addedContainer = worldServer_.add_entity(treasureContainer);
                if (!addedContainer)
                    return std::unexpected(std::move(addedContainer.error()));
            }
        }
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::prepare_sector_biome_blocks_(WorldStorage& worldStorage,
                                             ServerTileSectorArray::Sector const& sector) {
    auto& generationRoot = worldServer_.root();
    auto tileArray = worldStorage.tile_array();
    auto materialDatabaseResult = generationRoot.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    RectI sectorTiles = tileArray->sector_region(sector);
    world_impl::invalidate_collision_cache(*tileArray, sectorTiles);

    for (int x = sectorTiles.x_min(); x < sectorTiles.x_max(); ++x) {
        for (int y = sectorTiles.y_min(); y < sectorTiles.y_max(); ++y) {
            Vec2I position(x, y);
            auto tile = tileArray->modify_tile(position);
            {
                auto operationResult1 = replace_biome_blocks(tile->get());
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            {
                auto operationResult1 = place_biome_grass_(worldStorage, tile->get(), position);
                if (!operationResult1)
                    return std::unexpected(std::move(operationResult1.error()));
            }
            {
                auto collision =
                    biome_foreground_collision(**materialDatabaseResult, tile->get().foreground,
                                               tile->get().foreground, tile->get().collision);
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                tile->get().update_collision(*collision);
            }
        }
    }

    return {};
}

std::expected<void, StarException> WorldGenerator::place_biome_grass_(WorldStorage& worldStorage,
                                                                      ServerTile& tile,
                                                                      Vec2I const& position) {
    auto const& worldTemplate = worldServer_.world_template();
    auto biomeResult = worldTemplate->biome(tile.blockBiomeIndex);
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    if (auto blockBiome = std::move((*biomeResult))) {
        // determine layer for grass mod calculation
        TileLayer modLayer =
            tile.foreground != EMPTY_MATERIAL_ID ? TileLayer::Foreground : TileLayer::Background;

        // don't place mods in dungeons unless explicitly specified, also don't
        // touch non-grass mods
        if (tile.mod(modLayer) == BIOME_MOD_ID || tile.mod(modLayer) == UNDERGROUND_BIOME_MOD_ID ||
            (tile.dungeonId == NO_DUNGEON_ID && tile.mod(modLayer) == NO_MOD_ID)) {
            // check whether we're floor or ceiling
            auto tileAbove = worldStorage.tile_array()->tile(position + Vec2I(0, 1));
            auto tileBelow = worldStorage.tile_array()->tile(position + Vec2I(0, -1));
            bool isFloor =
                (tile.foreground != EMPTY_MATERIAL_ID &&
                 tileAbove.foreground == EMPTY_MATERIAL_ID) ||
                (tile.background != EMPTY_MATERIAL_ID && tileAbove.background == EMPTY_MATERIAL_ID);
            bool isCeiling = !isFloor && ((tile.foreground != EMPTY_MATERIAL_ID &&
                                           tileBelow.foreground == EMPTY_MATERIAL_ID) ||
                                          (tile.background != EMPTY_MATERIAL_ID &&
                                           tileBelow.background == EMPTY_MATERIAL_ID));

            // get the appropriate placeables for above/below ground
            BiomePlaceables const& placeables =
                ((isFloor && tileAbove.background != EMPTY_MATERIAL_ID) ||
                 (isCeiling && tileBelow.background != EMPTY_MATERIAL_ID))
                    ? blockBiome->undergroundPlaceables
                    : blockBiome->surfacePlaceables;

            // determine the proper grass mod or lack thereof
            ModId grassModId = NO_MOD_ID;
            if (isFloor) {
                auto grassChance =
                    static_random_float(worldTemplate->world_seed(), position[0], position[1]);
                if (is_real_mod(placeables.grassMod) && grassChance <= placeables.grassModDensity)
                    grassModId = placeables.grassMod;
            } else if (isCeiling) {
                auto grassChance =
                    static_random_float(worldTemplate->world_seed(), position[0], position[1]);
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

        // update hue shifts appropriately
        auto tileforegroundModHueShiftResult1 =
            worldTemplate->biome_mod_hue_shift(tile.blockBiomeIndex, tile.foregroundMod);
        if (!tileforegroundModHueShiftResult1)
            return std::unexpected(std::move(tileforegroundModHueShiftResult1.error()));
        tile.foregroundModHueShift = std::move((*tileforegroundModHueShiftResult1));
        auto tilebackgroundModHueShiftResult1 =
            worldTemplate->biome_mod_hue_shift(tile.blockBiomeIndex, tile.backgroundMod);
        if (!tilebackgroundModHueShiftResult1)
            return std::unexpected(std::move(tilebackgroundModHueShiftResult1.error()));
        tile.backgroundModHueShift = std::move((*tilebackgroundModHueShiftResult1));
    }

    return {};
}

std::expected<void, StarException>
WorldGenerator::reapply_biome_(WorldStorage& worldStorage,
                               ServerTileSectorArray::Sector const& sector) {
    auto& generationRoot = worldServer_.root();
    auto const& worldTemplate = worldServer_.world_template();
    auto const& worldLayout = worldTemplate->world_layout();
    auto materialsResult = generationRoot.material_database();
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
            auto tile = std::move((*tileResult));
            if constexpr (Star::DEBUG_ENABLED) {
                Star::star_assert_failed((tile));
            }
            if (!tile)
                continue;
            auto blockResult = planet->block_biome_info(position[0], position[1]);
            if (!blockResult)
                return std::unexpected(std::move(blockResult.error()));
            auto blockInfo = std::move((*blockResult));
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
                        auto removed = worldServer_.remove_entity((*iter)->entity_id(), false);
                        if (!removed)
                            return std::unexpected(std::move(removed.error()));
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
                        if (auto condition94 = [&]() -> std::expected<bool, StarException> {
                                return [&]() -> std::expected<bool, StarException> {
                                    auto left = [&]() -> std::expected<bool, StarException> {
                                        auto condition =
                                            std::move(modLayer == TileLayer::Foreground);
                                        return static_cast<bool>(condition);
                                    }();
                                    if (!left)
                                        return std::unexpected(std::move(left.error()));
                                    if (!*left)
                                        return false;
                                    auto supportsGrass =
                                        materialDatabase.supports_mod(tile->get().foreground,
                                                                      grassModId);
                                    if (!supportsGrass)
                                        return std::unexpected(std::move(supportsGrass.error()));
                                    auto condition = std::move((*supportsGrass));
                                    return static_cast<bool>(condition);
                                }();
                            }();
                            !condition94)
                            return std::unexpected(std::move(condition94.error()));
                        else if (*condition94) {
                            tile->get().foregroundMod = grassModId;
                            tile->get().backgroundMod = NO_MOD_ID;
                        } else if (auto condition93 = [&]() -> std::expected<bool, StarException> {
                                       return [&]() -> std::expected<bool, StarException> {
                                           auto left = [&]() -> std::expected<bool, StarException> {
                                               auto condition =
                                                   std::move(modLayer == TileLayer::Background);
                                               return static_cast<bool>(condition);
                                           }();
                                           if (!left)
                                               return std::unexpected(std::move(left.error()));
                                           if (!*left)
                                               return false;
                                           auto supportsGrass =
                                               materialDatabase.supports_mod(tile->get().background,
                                                                             grassModId);
                                           if (!supportsGrass)
                                               return std::unexpected(
                                                   std::move(supportsGrass.error()));
                                           auto condition = std::move((*supportsGrass));
                                           return static_cast<bool>(condition);
                                       }();
                                   }();
                                   !condition93)
                            return std::unexpected(std::move(condition93.error()));
                        else if (*condition93) {
                            tile->get().foregroundMod = NO_MOD_ID;
                            tile->get().backgroundMod = grassModId;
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
                return std::unexpected(std::move(valid.error()));
            if (!*valid)
                continue;
            auto positioned = plant->set_tile_position(pos);
            if (!positioned)
                return std::unexpected(std::move(positioned.error()));
            auto added = worldServer_.add_entity(plant);
            if (!added)
                return std::unexpected(std::move(added.error()));
            return true;
        }
        return false;
    };

    auto placeBiomeItem = [&](BiomeItem const& item,
                              Vec2I const& position) -> std::expected<void, StarException> {
        auto seed = worldTemplate->seed_for(position[0], position[1]);
        auto placePlant = [&](auto const& variant) -> std::expected<void, StarException>
        requires requires(PlantDatabase const& database) { database.create_plant(variant, seed); }
        {
            auto plants = generationRoot.plant_database();
            if (!plants)
                return std::unexpected(std::move(plants.error()));
            auto plant = (*plants)->create_plant(variant, seed);
            if (!plant)
                return std::unexpected(std::move(plant.error()));
            auto placed = simplePlacePlant(*plant, position);
            if (!placed)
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
                create_biome_object(worldServer_, std::get<ObjectPool>(item), position, seed);
            if (!object)
                return std::unexpected(std::move(object.error()));
            if (*object && (*object)->biome_placed()) {
                auto added = worldServer_.add_entity(*object);
                if (!added)
                    return std::unexpected(std::move(added.error()));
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
                if (distribution.mode() != mode)
                    continue;
                auto item = distribution.item_at(position[0], position[1]);
                if (!item)
                    return std::unexpected(std::move(item.error()));
                if (*item) {
                    auto placed = placeBiomeItem((*item)->get(), position);
                    if (!placed)
                        return std::unexpected(std::move(placed.error()));
                }
            }
            return {};
        };

        if ((*tile)->get().background != EMPTY_MATERIAL_ID) {
            auto background =
                placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Background);
            if (!background)
                return std::unexpected(std::move(background.error()));
            if (solidAbove) {
                auto ceiling =
                    placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Ceiling);
                if (!ceiling)
                    return std::unexpected(std::move(ceiling.error()));
            }
            if (solidBelow) {
                auto floor =
                    placeMode(blockBiome->undergroundPlaceables, BiomePlacementMode::Floor);
                if (!floor)
                    return std::unexpected(std::move(floor.error()));
            }
        } else if (solidBelow) {
            auto floor = placeMode(blockBiome->surfacePlaceables, BiomePlacementMode::Floor);
            if (!floor)
                return std::unexpected(std::move(floor.error()));
        }
    }

    return {};
}

std::expected<Set<Vec2I>, StarException>
WorldGenerator::cave_liquid_seeds_(WorldStorage& worldStorage,
                                   ServerTileSectorArray::Sector const& sector) {
    auto const& worldTemplate = worldServer_.world_template();
    RectI sectorTiles = worldStorage.tile_array()->sector_region(sector);
    auto samplePoint = sectorTiles.center();
    auto autoblockInfoResult1 = worldTemplate->block_info(samplePoint[0], samplePoint[1]);
    if (!autoblockInfoResult1)
        return std::unexpected(std::move(autoblockInfoResult1.error()));
    auto blockInfo = std::move((*autoblockInfoResult1));
    float seedDensity = blockInfo.caveLiquidSeedDensity;
    Set<Vec2I> nodes;
    if (seedDensity > 0) {
        int frequency = static_cast<int>(100 / seedDensity);
        for (int y = frequency * std::floor(sectorTiles.min()[1] / frequency);
             y < sectorTiles.max()[1]; y += frequency) {
            for (int x = frequency * std::floor(sectorTiles.min()[0] / frequency);
                 x < sectorTiles.max()[0]; x += frequency) {
                if (sectorTiles.contains(Vec2I(x, y)))
                    nodes.add(Vec2I(x, y));
            }
        }
    }
    return nodes;
}

Map<Vec2I, float> WorldGenerator::determine_liquid_level_(Set<Vec2I> const& spots,
                                                          Set<Vec2I> const& filled) {
    Set<Vec2I> openSet(spots);
    Map<Vec2I, float> results;

    auto geometry = worldServer_.geometry();

    while (openSet.size() > 0) {
        Set<Vec2I> cluster;
        Set<Vec2I> openCluster;
        openCluster.add(*(openSet.begin()));
        while (openCluster.size() > 0) {
            Vec2I node = *(openCluster.begin());
            openCluster.remove(node);
            if (openSet.contains(node)) {
                openSet.remove(node);
                cluster.add(node);
                openCluster.add(geometry.xwrap(Vec2I(node.x(), node.y() + 1)));
                openCluster.add(geometry.xwrap(Vec2I(node.x(), node.y() - 1)));
                openCluster.add(geometry.xwrap(Vec2I(node.x() + 1, node.y())));
                openCluster.add(geometry.xwrap(Vec2I(node.x() - 1, node.y())));
            }
        }
        level_cluster_(cluster, filled, results);
    }
    return results;
}

void WorldGenerator::level_cluster_(Set<Vec2I>& cluster, Set<Vec2I> const& filled,
                                    Map<Vec2I, float>& results) {
    int maxY = std::numeric_limits<int>::min();
    int minY = std::numeric_limits<int>::max();
    for (auto iter = cluster.begin(); iter != cluster.end(); iter++) {
        auto droplet = (*iter);
        if (filled.contains(droplet + Vec2I(1, 0)) && filled.contains(droplet + Vec2I(-1, 0)) &&
            filled.contains(droplet + Vec2I(0, -1))) {
            if (droplet.y() > maxY)
                maxY = droplet.y();
            if (!filled.contains(droplet + Vec2I(0, 1))) {
                if (droplet.y() <= minY)
                    minY = droplet.y();
            }
        } else {
            if (droplet.y() <= minY)
                minY = droplet.y() - 1;
        }
    }
    int liquidLevel = std::min(maxY, minY);
    for (auto iter = cluster.begin(); iter != cluster.end(); iter++) {
        int pressure = (liquidLevel - (*iter).y());
        if (pressure >= 0)
            results[*iter] = 1.0f + pressure;
    }
}

std::expected<bool, StarException> WorldGenerator::place_plant_(WorldStorage& worldStorage,
                                                                std::shared_ptr<Plant> const& plant,
                                                                Vec2I const& position) {
    auto& generationRoot = worldServer_.root();
    if (!plant)
        return false;

    auto spaces = plant->spaces();
    auto roots = plant->roots();
    auto primaryRoot = plant->primary_root();
    auto autobackgroundResult1 = worldServer_.get_server_tile(position);
    if (!autobackgroundResult1)
        return std::unexpected(std::move(autobackgroundResult1.error()));
    auto background = std::move(autobackgroundResult1->get().background);
    bool adjustBackground = background == EMPTY_MATERIAL_ID || background == NULL_MATERIAL_ID;

    auto withinAdjustment = [=](Vec2I const& pos) {
        return PLANT_ADJUSTMENT_LIMIT - std::abs(pos[0]) > 0 &&
               PLANT_ADJUSTMENT_LIMIT - std::abs(pos[1]) > 0;
    };

    // Bail out if we don't have at least one free space, and root in the primary
    // root position, or if we're in a dungeon region.
    auto primaryTile = worldStorage.tile_array()->tile(position);
    auto rootTile = worldStorage.tile_array()->tile(position + primaryRoot);
    if (primaryTile.dungeonId != NO_DUNGEON_ID || rootTile.dungeonId != NO_DUNGEON_ID)
        return false;
    if (is_connectable_material(primaryTile.foreground) ||
        !is_connectable_material(rootTile.foreground))
        return false;

    // First bail out if we can't fit anything we're not adjusting
    for (auto space : spaces) {
        Vec2I pspace = space + position;

        if (auto condition95 = [&]() -> std::expected<bool, StarException> {
                return [&]() -> std::expected<bool, StarException> {
                    auto left = [&]() -> std::expected<bool, StarException> {
                        auto condition = std::move(withinAdjustment(space));
                        return static_cast<bool>(condition);
                    }();
                    if (!left)
                        return std::unexpected(std::move(left.error()));
                    if (!*left)
                        return false;
                    auto conditionResult1 = worldServer_.at_tile<Plant>(pspace);
                    if (!conditionResult1)
                        return std::unexpected(std::move(conditionResult1.error()));
                    auto condition = std::move(!(*conditionResult1).empty());
                    return static_cast<bool>(condition);
                }();
            }();
            !condition95)
            return std::unexpected(std::move(condition95.error()));
        else if (*condition95)
            return false;

        // Bail out if we hit a different plant's root tile, or if we're not in the
        // adjustment space and we hit a non-empty tile.
        auto tile = worldStorage.tile_array()->tile(pspace);
        if (tile.rootSource || (!withinAdjustment(space) && tile.foreground != EMPTY_MATERIAL_ID))
            return false;
    }

    // Check all the roots outside of the adjustment limit
    for (auto root : roots) {
        root += position;
        if (!withinAdjustment(root) &&
            !is_connectable_material(worldStorage.tile_array()->tile(root).foreground))
            return false;
    }

    // Clear all the necessary blocks within the adjustment limit
    for (auto space : spaces) {
        if (!withinAdjustment(space))
            continue;

        space += position;
        if (auto tile = worldStorage.tile_array()->modify_tile(space)) {
            auto before = tile->get().get_collision();
            if (is_connectable_material(tile->get().foreground))
                tile->get() = primaryTile;
            if (adjustBackground)
                tile->get().background = EMPTY_MATERIAL_ID;
            tile->get().update_collision(CollisionKind::None);
            if (tile->get().get_collision() != before)
                world_impl::invalidate_collision_cache(*worldStorage.tile_array(),
                                                       RectI::with_size(space, {1, 1}));
        } else {
            return false;
        }
    }

    // Make all the root blocks a real material based on the primary root.
    for (auto root : roots) {
        root += position;
        if (auto tile = worldStorage.tile_array()->modify_tile(root)) {
            if (!is_real_material(tile->get().foreground)) {
                auto materialDatabaseResult = generationRoot.material_database();
                if (!materialDatabaseResult)
                    return std::unexpected(std::move(materialDatabaseResult.error()));
                auto tileCollisionResult =
                    (*materialDatabaseResult)->material_collision_kind(rootTile.foreground);
                if (!tileCollisionResult)
                    return std::unexpected(std::move(tileCollisionResult.error()));
                auto before = tile->get().get_collision();
                tile->get() = rootTile;
                tile->get().update_collision(*tileCollisionResult);
                if (tile->get().get_collision() != before)
                    world_impl::invalidate_collision_cache(*worldStorage.tile_array(),
                                                           RectI::with_size(root, {1, 1}));
            }
        } else {
            return false;
        }
    }
    {
        auto operationResult1 = plant->set_tile_position(position);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    {
        auto operationResult1 = worldServer_.add_entity(plant);
        if (!operationResult1)
            return std::unexpected(std::move(operationResult1.error()));
    }
    return true;
}

}  // namespace Star
