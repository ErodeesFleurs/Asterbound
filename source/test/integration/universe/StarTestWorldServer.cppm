module;
import star.json;
import star.string;
import star.game_types;
import std;
import star.ordered_map;
import star.list;
import star.hash;
import star.map;
import star.logging;
import star.world_geometry;
import star.entity;
import star.entity_map;
import star.tile_sector_array;
import star.world_tiles;
import star.tile_entity;
import star.world_storage;
import star.world_services;
import star.world_simulation;
import star.world_scripts;
import star.world_structure;
import star.world_server;
import star.configuration;
import star.root;
import star.content_runtime;
import star.game_test;
import star.file;
import star.algorithm;
import star.vector;
import star.rect;
import star.object;
import star.format;
import star.game_timers;
import star.time;

#include "gtest/gtest.h"

namespace Star {

struct WorldServerTestAccess {
    using Timing = WorldServer::UpdateTiming;
    using Limit = WorldServer::ProcessingLimit;
    using Persistence = WorldServer::WorldPersistence;

    static List<Vec2I> damage_order(WorldServer const& world) {
        return world.damagedBlocks_.values();
    }

    static std::expected<void, StarException> recover_blocks(WorldServer& world, float dt) {
        auto binding = world.root().content().pin();
        return world.update_damaged_blocks_(binding.snapshot(), dt);
    }

    static std::expected<void, StarException>
    snapshot_regions(WorldServer& world, std::initializer_list<ConnectionId> observers,
                     List<RectI> const& regions) {
        WorldServer::WorldReplication::Batch batch;
        auto content = world.root().content().capture();
        for (auto observer : observers) {
            if (auto queued =
                    world.replication_.queue_update(world, content, observer, true, regions, batch);
                !queued)
                return queued;
        }
        return {};
    }

    static std::expected<void, StarException>
    snapshot_region(WorldServer& world, std::initializer_list<ConnectionId> observers,
                    Vec2F position) {
        return snapshot_regions(world, observers,
                                {RectI::with_center(Vec2I::floor(position), {16, 16})});
    }

    static std::expected<void, StarException>
    snapshot_region(WorldServer& world, ConnectionId observer, Vec2F position) {
        return snapshot_region(world, std::initializer_list{observer}, position);
    }

    static auto withhold_snapshot_tiles(WorldServer& world, ConnectionId observer, Vec2I position) {
        auto& tiles = *world.worldState_.tiles;
        auto const sector = tiles.sector_for(position);
        world.replication_.clients.get(observer).value().get()->pendingSectors.add(sector);
        return make_scope_exit([&tiles, sector, block = tiles.unload_sector(sector)]() mutable {
            tiles.load_sector(sector, std::move(block));
        });
    }

    static std::shared_ptr<EntityMap>& entity_map(WorldServer& world) {
        return world.worldState_.entities;
    }

    static void start_break_clock(WorldServer& world) {
        world.worldState_.reset_clock(world.current_step(), 120);
        world.tileEntityBreakCheckTimer_ = GameTimer(0.125f);
    }

    static void set_configuration(WorldServer& world, Json settings) {
        auto updated = world.serverConfig_.set("fidelitySettings", std::move(settings));
        ASSERT_TRUE(updated) << updated.error().what();
        world.serverConfig_ = std::move(*updated);
    }

    static std::expected<std::optional<unsigned>, StarException>
    schedule(WorldServer& world, Timing timing, std::uint64_t step) {
        world.worldState_.reset_clock(step, world.worldState_.elapsed());
        return world.should_run_this_step_(timing);
    }

    static std::expected<std::optional<std::uint64_t>, StarException> limit(WorldServer& world,
                                                                            Limit limit) {
        return world.processing_limit_(limit);
    }

    static WorldStorage& world_storage(WorldServer& world) {
        return *world.persistence_.storage;
    }

    static std::expected<void, StarException> generate_queued_sectors(WorldServer& world) {
        return world.persistence_.storage->generate_queue({});
    }

    static std::expected<void, StarException> unload_sectors(WorldServer& world) {
        return world.persistence_.storage->unload_all(true);
    }

    static WorldStructure& central_structure(WorldServer& world) {
        return world.metadata_.centralStructure;
    }

    static void install_join_script(WorldServer& world,
                                    std::shared_ptr<WorldServer::ScriptComponent> script) {
        world.scripts_.contexts.set("joinProbe", std::move(script));
    }
};

}  // namespace Star

export module star.test_world_server;

export namespace Star {
using ::Star::WorldServerTestAccess;

auto limit_entity_ids(WorldServer& world, EntityId first, EntityId last) {
    auto original =
        std::exchange(WorldServerTestAccess::entity_map(world),
                      std::make_shared<EntityMap>(world.geometry().size(), first, last));
    return make_scope_exit([&world, original = std::move(original)]() mutable {
        WorldServerTestAccess::entity_map(world) = std::move(original);
    });
}

std::expected<std::shared_ptr<WorldServer>, StarException> create_scheduling_world(Root& root) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
}

class BreakCountingChair : public Object {
public:
    explicit BreakCountingChair(Root& root) : Entity(root), Object(root) {}
    using Object::initialize;

    std::expected<bool, StarException> check_broken() override {
        ++checks;
        return Object::check_broken();
    }

    unsigned checks = 0;
};

std::expected<std::unique_ptr<Root>, StarException>
plant_test_root(GameTest& fixture, String const& directory, String const& overlay = {}) {
    auto settings = private_root_settings(fixture.root_settings(), directory, overlay);
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

}  // namespace Star
