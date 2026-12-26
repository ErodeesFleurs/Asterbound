#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.byte_array;
import star.damage;
import star.damage_database;
import star.damage_manager;
import star.damage_types;
import star.line;
import star.poly;
import star.entity;
import star.performance;
import star.entity_map;
import star.entity_registry;
import star.simulation_batches;
import star.simulation_graph;
import star.motion_storage;
import star.projectile;
import star.movement_controller;
import star.map;
import star.client_context;
import star.net_compatibility;
import star.net_packets;
import star.player_types;
import star.server_client_context;
import star.uuid;
import star.world_storage;
import star.chat_processor;
import star.chat_types;
import star.message_types;
import star.rpc_promise;
import star.celestial_database;
import star.celestial_coordinate;
import star.celestial_parameters;
import star.celestial_types;
import star.biome;
import star.biome_placement;
import star.plant_database;
import star.behavior_database;
import star.behavior_state;
import star.assets;
import star.asset_path;
import star.file;
import star.io_device;
import star.format;
import star.json;
import star.ai_types;
import star.animation;
import star.drawable;
import star.ambient;
import star.world_template;
import star.sky_parameters;
import star.list;
import star.logging;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.native_runtime;
import star.benchmark_runner;
import star.monster;
import star.monster_database;
import star.npc;
import star.npc_database;
import star.object_database;
import star.object;
import star.tile_entity;
import star.projectile_database;
import star.root;
import star.content_runtime;
import star.root_loader;
import star.warping;
import star.string;
import star.world_layout;
import star.world_parameters;
import star.algorithm;
import star.actor_movement_controller;
import star.actor_entity;
import star.status_controller;
import star.stat_collection;
import star.stat_set;
import star.status_types;
import star.casting;
import star.collision_block;
import star.game_types;
import star.material_database;
import star.material_types;
import star.liquid_types;
import star.platformer_astar;
import star.platformer_astar_types;
import star.rect;
import star.tile_modification;
import star.vector;
import star.world_server;
import star.world_client;
import star.world_geometry;
import star.entity_rendering_types;
import star.world_lua_bindings;
import star.world_tiles;
import star.collection_database;
import star.codex;
import star.codex_database;
import star.item_database;
import star.player;
import star.player_codexes;
import star.player_factory;
import star.player_lua_bindings;

using namespace Star;

namespace Star {
struct WorldClientTestAccess {
    using Presentation = WorldClient::WorldPresentation;
};

struct WorldServerTestAccess {
    static WorldStorage& world_storage(WorldServer& world) {
        return *world.persistence_.storage;
    }
};
}  // namespace Star

void register_player_storage_benchmarks(Star::Root& root, bool& failed);

namespace {

struct BenchmarkSession {
    Root& root;
    bool failed = false;

    void fail(benchmark::State& state, std::string_view message) {
        failed = true;
        state.SkipWithError(message.data());
    }

    void fail(benchmark::State& state, StarException const& error) {
        fail(state, error.what());
    }
};

class ComponentEntity final : public Entity {
public:
    explicit ComponentEntity(Root& root, TickActivity activity = {})
        : Entity(root),
          activity_(activity) {}
    TickActivity tick_activity() const noexcept override {
        return activity_;
    }
    EntityType entity_type() const override {
        return EntityType::Stagehand;
    }
    Vec2F position() const override {
        return {1024, 1024};
    }
    RectF meta_bound_box() const override {
        return {-1, -1, 1, 1};
    }
private:
    TickActivity activity_;
};

// Compare identical ordered work, not the cost of executing scripts or drawing.
// Every fourth registration emits damage, every other one emits events.
void benchmark_activity(benchmark::State& state, BenchmarkSession& session, bool indexed) {
    auto storage = File::ephemeral_file(session.root.random());
    if (!storage)
        return session.fail(state, storage.error());
    auto world = WorldServer::create(session.root, Vec2U(2048, 2048), std::move(*storage));
    if (!world)
        return session.fail(state, world.error());
    auto count = static_cast<EntityId>(state.range(0));
    EntityMap map({2048, 2048}, 1, count);
    auto cleanup = make_scope_exit([&] {
        for (auto id : map.entity_ids())
            if (auto result = map.remove_entity(id)->uninit(); !result)
                session.fail(state, result.error());
        if (auto result = (*world)->close(); !result)
            session.fail(state, result.error());
    });
    std::pmr::vector<EntityHandle> deaths;
    for (EntityId id = 1; id <= count; ++id) {
        Entity::TickActivity activity{id % 4 == 0, id % 2 == 0};
        auto entity = std::make_shared<ComponentEntity>(session.root, activity);
        if (auto init = entity->init(**world, id, EntityMode::Master); !init)
            return session.fail(state, init.error());
        if (auto added = map.add_entity(entity); !added)
            return session.fail(state, added.error());
        if (id <= state.range(1))
            deaths.push_back(map.handle(id));
    }
    using C = EntityMap::Capability;
    struct Result {
        std::uint64_t digest = 0;
        std::size_t damage = 0, events = 0;
        bool operator==(Result const&) const = default;
    };
    auto scan = [&]<bool Indexed>() {
        Result result;
        auto damage = map.for_each_live(
            [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
                if (Indexed || entity->tick_activity().damage) {
                    ++result.damage;
                    result.digest = result.digest * 31 + handle.id;
                }
                return {};
            },
            {}, Indexed ? C::Damage : C::Any);
        if (!damage)
            session.fail(state, damage.error());
        std::optional<TickEntitySet> retiring;
        if constexpr (Indexed)
            retiring.emplace(deaths);
        auto events = map.for_each_live(
            [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
                bool removed =
                    Indexed ? retiring->contains(handle) : std::ranges::contains(deaths, handle);
                if (!removed && (Indexed || entity->tick_activity().renderEvents)) {
                    ++result.events;
                    result.digest = result.digest * 31 + handle.id;
                }
                return {};
            },
            {}, Indexed ? C::RenderEvents : C::Any);
        if (!events)
            session.fail(state, events.error());
        return result;
    };
    auto reference = scan.template operator()<false>();
    if (scan.template operator()<true>() != reference)
        return session.fail(state, "Activity views changed ordered work");
    for (auto _ : state) {
        auto result =
            indexed ? scan.template operator()<true>() : scan.template operator()<false>();
        benchmark::DoNotOptimize(result);
    }
    state.counters["damage"] = double(reference.damage);
    state.counters["events"] = double(reference.events);
    state.counters["candidates"] = indexed ? count / 4 + count / 2 : 2 * count;
    state.SetLabel(std::format("digest={}", reference.digest));
}

// Drive the production graph with identical active jobs in both cases. Reinsert
// one registration between turns to invalidate both dense windows and live views.
void benchmark_system_wave(benchmark::State& state, BenchmarkSession& session, bool parallel) {
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto world = WorldServer::create(session.root, {2048, 2048}, std::move(*file));
    if (!world)
        return session.fail(state, world.error());
    struct Participant final : Entity {
        explicit Participant(Root& root) : Entity(root) {}
        EntityType entity_type() const override {
            return entity_id() % 3 ? EntityType::Monster : EntityType::Stagehand;
        }
        TickActivity tick_activity() const noexcept override {
            return {entity_id() % 5 != 0, false, entity_id() % 4 != 0};
        }
        Vec2F position() const override {
            return {float(1000 + entity_id() % 32), 1000};
        }
        RectF meta_bound_box() const override {
            return {-1, -1, 1, 1};
        }
    };
    auto count = static_cast<EntityId>(state.range(0));
    EntityMap map({2048, 2048}, 1, count);
    auto cleanup = make_scope_exit([&] {
        for (auto id : map.entity_ids())
            if (auto closed = map.remove_entity(id)->uninit(); !closed)
                session.fail(state, closed.error());
        if (auto closed = (*world)->close(); !closed)
            session.fail(state, closed.error());
    });
    for (EntityId id = 1; id <= count; ++id) {
        auto entity = std::make_shared<Participant>(session.root);
        if (auto init = entity->init(**world, id, EntityMode::Master); !init)
            return session.fail(state, init.error());
        if (auto added = map.add_entity(entity); !added)
            return session.fail(state, added.error());
    }
    using C = EntityMap::Capability;
    RectF bounds(995, 995, 1040, 1005);
    auto scan = [&](bool reference) {
        std::array<std::uint64_t, 4> digest{};
        for (std::size_t i = 0; i != digest.size(); ++i) {
            auto record = [&](EntityHandle h, auto const&) -> std::expected<void, StarException> {
                if (!reference || (i % 2 == 0 ? h.id % 3 : i == 1 ? h.id % 4 : h.id % 5))
                    digest[i] = digest[i] * 31 + h.id;
                return {};
            };
            auto filter = reference    ? C::Any
                          : i % 2 == 0 ? C::Actor
                          : i == 1     ? C::DamageReceiver
                                       : C::Damage;
            auto result = i < 2 ? map.for_each_live_in(bounds, record, filter)
                                : map.for_each_live(record, {}, filter);
            if (!result)
                session.fail(state, result.error());
        }
        return digest;
    };
    auto batches =
        parallel ? session.root.simulation_batches().shared_world() : SimulationBatches{};
    EntityMap::MotionUpdate motion{1.f / 60, batches, (*world)->geometry()};
    auto expected = scan(true);
    if (scan(false) != expected || scan(false) != expected)
        return session.fail(state, "Invalid activity or spatial order");
    for (auto _ : state) {
        state.PauseTiming();
        if (auto added = map.add_entity(map.remove_entity(1)); !added)
            return session.fail(state, added.error());
        expected = scan(true);
        state.ResumeTiming();
        if (auto updated = map.update_by_type({}, motion); !updated)
            return session.fail(state, updated.error());
        if (scan(false) != expected)
            return session.fail(state, "Stale or reordered system wave");
    }
    state.SetItemsProcessed(state.iterations() * count);
}

// Independent cells: one receiver and nine potential emitters per
// cell. Both paths use DamageManager, including team checks and group expiry.
enum class DamageWorkload { Density, Paired, Churn, Cooldown, Battle };

void benchmark_damage_density(benchmark::State& state, BenchmarkSession& session, bool filtered,
                              DamageWorkload workload = DamageWorkload::Density) {
    bool const battle = workload == DamageWorkload::Battle;
    bool const churn = workload == DamageWorkload::Churn;
    bool const cooldown = workload == DamageWorkload::Cooldown;
    bool const paired = battle || churn || workload == DamageWorkload::Paired;
    struct Counts {
        bool paired;
        bool cooldown;
        bool battle;
        std::int64_t sources = 0, queries = 0, hits = 0, notified = 0;
    } counts{paired, cooldown, battle};
    struct Participant : Entity {
        Participant(Root& root, Counts& counts, bool filtered, bool receiver, bool active)
            : Entity(root),
              counts(counts),
              filtered(filtered),
              receiver(receiver),
              active(active) {
            set_team(EntityDamageTeam(receiver ? TeamType::Enemy : TeamType::Friendly));
            if (filtered) {
                set_damage_emitter(active);
                disable_self_damage_notifications();
            }
        }
        TickActivity tick_activity() const noexcept override {
            return {.damage = !filtered || !receiver, .hitTarget = !filtered || receiver};
        }
        EntityType entity_type() const override {
            return EntityType::Stagehand;
        }
        Vec2F position() const override {
            if (counts.battle) {
                auto cell = (entity_id() - 1) / 10;
                return {float(100 + 8 * (cell % 100)), float(100 + 8 * (cell / 100))};
            }
            if (entity_id() == 1001)
                return {1500, 1500};
            return {float(100 + 8 * ((entity_id() - 1) / 10)), 100};
        }
        RectF meta_bound_box() const override {
            return {-1, -1, 1, 1};
        }
        std::expected<List<DamageSource>, StarException> damage_sources() const override {
            ++counts.sources;
            if (!active)
                return {};
            DamageSource source;
            source.damageArea = PolyF(meta_bound_box());
            source.sourceEntityId = entity_id();
            source.team = get_team();
            if (!counts.cooldown || entity_id() % 2)
                source.damageRepeatGroup = "pulse";
            source.damageRepeatTimeout = counts.cooldown ? 10.f : 1.f / 32;
            if (counts.battle) {
                source.damageType = DamageType::Damage;
                source.damage = 3.5f;
                source.damageSourceKind = "battle-pulse";
            }
            List<DamageSource> sources;
            if (counts.paired) {
                auto sweep = source;
                sweep.damageArea = Line2F(Vec2F(-1, -1), Vec2F(1, 1));
                sources.push_back(std::move(sweep));
            }
            sources.push_back(std::move(source));
            return sources;
        }
        std::expected<std::optional<HitType>, StarException>
        query_hit(DamageSource const&) const override {
            ++counts.queries;
            return HitType::Hit;
        }
        std::expected<void, StarException> hit_other(EntityId target,
                                                     DamageRequest const&) override {
            if (target != entity_id() - (entity_id() - 1) % 10)
                return std::unexpected(StarException("Damage crossed cells"));
            ++counts.hits;
            return {};
        }
        float health = 256.f;
        std::expected<List<DamageNotification>, StarException>
        apply_damage(DamageRequest const& request) override {
            health -= request.damage;
            return List<DamageNotification>{{request.sourceEntityId, entity_id(), position(),
                                             request.damage, request.damage, request.hitType,
                                             request.damageSourceKind, "flesh"}};
        }
        std::expected<void, StarException> damaged_other(DamageNotification const& event) override {
            if (event.sourceEntityId != entity_id())
                return std::unexpected(StarException("Wrong battle notification owner"));
            ++counts.notified;
            return {};
        }
        void set_awake(bool awake) {
            set_damage_emitter(awake);
        }
        Counts& counts;
        bool filtered, receiver, active;
    };
    struct ChurnReceiver final : Participant {
        ChurnReceiver(Root& root, Counts& counts, EntityMap& map)
            : Participant(root, counts, true, true, false),
              map(map) {}
        std::expected<std::optional<HitType>, StarException>
        query_hit(DamageSource const& source) const override {
            // Mutate the global revision between repeated local sweeps.
            auto distant = map.remove_entity(1001);
            if (!distant)
                return std::unexpected(StarException("Missing distant damage registration"));
            if (auto added = map.add_entity(std::move(distant)); !added)
                return std::unexpected(std::move(added.error()));
            return Participant::query_hit(source);
        }
        EntityMap& map;
    };
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto world = WorldServer::create(session.root, {2048, 2048}, std::move(*file));
    if (!world)
        return session.fail(state, world.error());
    int cells = battle ? 800 : 100;
    int population = cells * 10 + int(churn);
    EntityMap map({2048, 2048}, 1, population);
    auto cleanup = make_scope_exit([&] {
        for (auto id : map.entity_ids())
            if (auto result = map.remove_entity(id)->uninit(); !result)
                session.fail(state, result.error());
        if (auto result = (*world)->close(); !result)
            session.fail(state, result.error());
    });
    auto emitters = state.range(0) * cells / 10;
    std::vector<std::reference_wrapper<Participant>> sleepers, victims;
    for (EntityId id = 1; id <= population; ++id) {
        auto lane = (id - 1) % 10;
        bool active = lane && (lane - 1) * cells + (id - 1) / 10 < emitters;
        std::shared_ptr<Participant> entity;
        if (churn && !lane && id != 1001)
            entity = std::make_shared<ChurnReceiver>(session.root, counts, map);
        else
            entity = std::make_shared<Participant>(session.root, counts, filtered, !lane, active);
        if (cooldown && active)
            sleepers.emplace_back(*entity);
        if (battle) {
            // damaged_other resolves the attacker through World::entity.
            if (!lane)
                victims.emplace_back(*entity);
            if (auto added = (*world)->add_entity(entity, id); !added)
                return session.fail(state, added.error());
            continue;
        }
        if (auto init = entity->init(**world, id, EntityMode::Master); !init)
            return session.fail(state, init.error());
        if (auto added = map.add_entity(entity); !added)
            return session.fail(state, added.error());
    }
    if (battle) {
        DamageManager manager(**world, WorldReplayAccess::entities(**world), SERVER_CONNECTION_ID,
                              DamageManager::Presentation::None);
        std::vector<int> lastHit(cells, -1);
        int tick = 0;
        for (auto _ : state) {
            if (auto result = manager.update(1.f / 64); !result)
                return session.fail(state, result.error());
            auto events = manager.pull_remote_damage_notifications();
            auto expected = (tick % 2 == 0) ? victims.size() : 0;
            if (events.size() != expected || manager.has_pending_notifications() ||
                !manager.pull_remote_hit_requests().empty() ||
                !manager.pull_remote_damage_requests().empty())
                return session.fail(state, "Unexpected battle delivery");
            for (auto const& remote : events) {
                auto const& event = remote.damageNotification;
                auto id = event.targetEntityId;
                if (id < 1 || id > population || (id - 1) % 10 ||
                    event.sourceEntityId != remote.sourceEntityId || remote.sourceEntityId <= id ||
                    remote.sourceEntityId > id + 9 || event.damageDealt != 3.5f ||
                    event.healthLost != 3.5f || event.hitType != HitType::Hit ||
                    event.damageSourceKind != "battle-pulse" ||
                    event.targetMaterialKind != "flesh" || lastHit[id / 10] == tick)
                    return session.fail(state, "Invalid or duplicate battle event");
                lastHit[id / 10] = tick;
            }
            ++tick;
        }
        auto pulses = (tick + 1) / 2;
        if (counts.hits != pulses * cells || counts.notified != counts.hits ||
            counts.queries != tick * emitters * 2)
            return session.fail(state, "Incorrect battle callbacks");
        for (auto victim : victims)
            if (victim.get().health != 256.f - pulses * 3.5f)
                return session.fail(state, "Incorrect battle health");
        state.counters["queries"] = double(counts.queries) / tick;
        state.counters["notifications"] = double(counts.notified) / tick;
        return;
    }
    DamageManager manager(**world, map, SERVER_CONNECTION_ID);
    if (cooldown) {
        if (auto result = manager.update(0); !result)
            return session.fail(state, result.error());
        // Five implicit pairs and one shared group in each of 100 cells.
        if (counts.hits != 600 || counts.queries != 900)
            return session.fail(state, "Unexpected initial cooldown population");
        for (auto emitter : sleepers)
            emitter.get().set_awake(false);
    }
    for (auto _ : state)
        if (auto result = manager.update(1.f / 64); !result)
            return session.fail(state, result.error());
    if (cooldown) {
        if (counts.hits != 600 || counts.queries != 900)
            return session.fail(state, "Sleeping emitter was queried");
        for (auto emitter : sleepers)
            emitter.get().set_awake(true);
        if (auto result = manager.update(1.f); !result)
            return session.fail(state, result.error());
        if (counts.queries != 1800 || counts.hits != 600)
            return session.fail(state, "Cooldown expired early");
        if (auto result = manager.update(1.f); !result)
            return session.fail(state, result.error());
        if (counts.queries != 2700 || counts.hits != 1200)
            return session.fail(state, "Cooldown did not expire");
        state.counters["cooldowns"] = 600;
        return;
    }
    if (counts.queries != state.iterations() * emitters * (paired ? 2 : 1) ||
        counts.hits != ((state.iterations() + 1) / 2) * std::min<std::int64_t>(100, emitters))
        return session.fail(state, "Unexpected damage query or cooldown count");
    state.counters["sources"] = double(counts.sources) / state.iterations();
    state.counters["queries"] = double(counts.queries) / state.iterations();
    state.counters["hits"] = double(counts.hits) / state.iterations();
}

// Reconcile the same real server objects with and without a valid publication
// cursor. Position changes, world generation and verification are untimed.
void benchmark_tile_footprints(benchmark::State& state, BenchmarkSession& session, bool force) {
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto created = WorldServer::create(session.root, {256, 256}, std::move(*file));
    if (!created)
        return session.fail(state, created.error());
    auto& world = **created;
    auto close = make_scope_exit([&] {
        if (auto result = world.close(); !result)
            session.fail(state, result.error());
    });
    world.set_tile_protection_enabled(false);
    if (auto ready = world.generate_region(RectI(60, 60, 160, 160)); !ready)
        return session.fail(state, ready.error());
    auto config = std::make_shared<ObjectConfig>();
    config->name = "footprint-benchmark";
    config->path = "/";
    config->config = JsonObject();
    config->health = 1;
    auto orientation = std::make_shared<ObjectOrientation>();
    orientation->config = JsonObject();
    orientation->spaces = {{0, 0}, {0, 1}};
    orientation->boundBox = RectI(0, 0, 0, 1);
    orientation->materialSpaces = {{{0, 0}, OBJECT_SOLID_MATERIAL_ID},
                                   {{0, 1}, OBJECT_SOLID_MATERIAL_ID}};
    config->orientations.push_back(orientation);
    auto& map = *WorldServerTestAccess::world_storage(world).entity_map();
    std::array<EntityHandle, 100> handles;
    auto position = [](int i, bool shifted) {
        return Vec2I(64 + 6 * (i % 10) + (shifted ? 3 : 0), 64 + 6 * (i / 10));
    };
    for (int i = 0; i < int(handles.size()); ++i) {
        auto object = Object::create(session.root, config);
        if (!object)
            return session.fail(state, object.error());
        if (auto placed = (*object)->set_tile_position(position(i, false)); !placed)
            return session.fail(state, placed.error());
        if (auto added = world.add_entity(*object); !added)
            return session.fail(state, added.error());
        handles[i] = map.handle((*object)->entity_id());
    }
    auto& registry = map.registry();
    bool shifted = false;
    std::size_t visits = 0;
    for (auto _ : state) {
        state.PauseTiming();
        if (state.range(0)) {
            shifted = !shifted;
            auto& moving = registry.get<TileEntity::Activity>(handles.front())->get().owner.get();
            if (auto moved = moving.set_tile_position(position(0, shifted)); !moved)
                return session.fail(state, moved.error());
        }
        if (force)
            for (auto h : handles)
                registry.get<TileEntity::Activity>(h)->get().published.invalidate();
        state.ResumeTiming();
        for (auto h : handles) {
            auto& activity = registry.get<TileEntity::Activity>(h)->get();
            if (activity.pending()) {
                ++visits;
                if (auto applied =
                        world.update_tile_entity_tiles(activity.owner.get(), false, false);
                    !applied)
                    return session.fail(state, applied.error());
            }
        }
    }
    for (int i = 0; i < int(handles.size()); ++i)
        for (bool offset : {false, true})
            for (int y : {0, 1}) {
                auto tile = world.get_server_tile(position(i, offset) + Vec2I(0, y));
                auto expected =
                    offset == (i == 0 && shifted) ? CollisionKind::Block : CollisionKind::None;
                if (!tile || tile->get().get_collision() != expected)
                    return session.fail(state, "Static tile collision mismatch");
            }
    state.counters["published_checks"] = double(visits) / state.iterations();
    state.SetItemsProcessed(state.iterations() * handles.size());
}

enum class ComponentAccess {
    TreeScan,
    DenseScan,
    TreeLookup,
    SparseLookup,
    Join,
    Churn,
    LiveLookup,
    Registered
};

void benchmark_components(benchmark::State& state, BenchmarkSession& session,
                          ComponentAccess access) {
    auto storage = File::ephemeral_file(session.root.random());
    if (!storage)
        return session.fail(state, storage.error());
    auto world = WorldServer::create(session.root, Vec2U(2048, 2048), std::move(*storage));
    if (!world)
        return session.fail(state, world.error());
    auto close = make_scope_exit([&] {
        if (auto result = (*world)->close(); !result)
            session.fail(state, result.error());
    });
    auto count = static_cast<EntityId>(state.range(0));
    EntityMap map({2048, 2048}, 1, count);
    auto& registry = map.registry();
    std::vector<EntityHandle> handles;
    auto cleanup = make_scope_exit([&] {
        for (auto handle : handles)
            if (auto result = map.remove_entity(handle)->uninit(); !result)
                session.fail(state, result.error());
    });
    struct Pose {
        std::uint64_t epoch;
        Vec2F previous;
        Vec2F current;
    };
    Map<EntityId, Pose> tree;
    std::uint64_t expected = 0;
    for (EntityId id = 1; id <= count; ++id) {
        auto entity = std::make_shared<ComponentEntity>(session.root);
        if (auto init = entity->init(**world, id, EntityMode::Master); !init)
            return session.fail(state, init.error());
        if (auto added = map.add_entity(entity); !added)
            return session.fail(state, added.error());
        handles.push_back(map.handle(id));
        Pose pose{static_cast<std::uint64_t>(id), {}, {}};
        tree[id] = pose;
        if (auto row = registry.ensure<Pose>(handles.back(), pose); !row)
            return session.fail(state, row.error());
        expected += pose.epoch;
    }
    std::mt19937 random(42);
    std::shuffle(handles.begin(), handles.end(), random);
    struct Epoch {
        std::uint64_t value;
    };
    auto joined = registry.query<Pose, Epoch>();
    if (access == ComponentAccess::Join || access == ComponentAccess::Churn) {
        for (auto handle : handles)
            if (auto row = registry.ensure<Epoch>(handle, Epoch{std::uint64_t(handle.id)}); !row)
                return session.fail(state, row.error());
    }
    if (access == ComponentAccess::Churn) {
        for (auto _ : state) {
            for (auto handle : handles) {
                if (auto erased = registry.erase<Epoch>(handle); !erased)
                    return session.fail(state, erased.error());
                if (auto row = registry.ensure<Epoch>(handle, Epoch{std::uint64_t(handle.id)});
                    !row)
                    return session.fail(state, row.error());
            }
        }
        std::uint64_t restored = 0;
        joined([&](EntityHandle, Pose& pose, Epoch const& epoch) {
            if (pose.epoch == epoch.value)
                restored += epoch.value;
        });
        if (restored != expected)
            return session.fail(state, "Component migration lost matching rows");
        state.SetItemsProcessed(state.iterations() * count);
        return;
    }
    auto sum = [&] {
        std::uint64_t total = 0;
        switch (access) {
            case ComponentAccess::Churn:
                std::unreachable();
            case ComponentAccess::Join:
                joined([&](EntityHandle, Pose& pose, Epoch const& epoch) {
                    if (pose.epoch == epoch.value)
                        total += epoch.value;
                });
                break;
            case ComponentAccess::LiveLookup:
                {
                    auto result = map.for_each_live(
                        [&](EntityHandle handle,
                            auto const& entity) -> std::expected<void, StarException> {
                            auto row = registry.ensure<Pose>(handle);
                            if (!row)
                                return std::unexpected(std::move(row.error()));
                            if (row->get().epoch == std::uint64_t(entity->entity_id()))
                                total += row->get().epoch;
                            return {};
                        });
                    if (!result)
                        session.fail(state, result.error());
                    break;
                }
            case ComponentAccess::Registered:
                {
                    auto result = registry.each_registered<Pose>([&](Entity& entity, Pose& pose) {
                        if (pose.epoch == std::uint64_t(entity.entity_id()))
                            total += pose.epoch;
                    });
                    if (!result)
                        session.fail(state, result.error());
                    break;
                }
            case ComponentAccess::TreeScan:
                for (auto const& entry : tree)
                    total += entry.second.epoch;
                break;
            case ComponentAccess::DenseScan:
                registry.each<Pose>([&](EntityHandle, Pose const& pose) { total += pose.epoch; });
                break;
            case ComponentAccess::TreeLookup:
                for (auto handle : handles)
                    total += tree.find_ref(handle.id)->get().epoch;
                break;
            case ComponentAccess::SparseLookup:
                for (auto handle : handles)
                    total += registry.get<Pose>(handle)->get().epoch;
                break;
        }
        return total;
    };
    if (sum() != expected)
        return session.fail(state, "Component checksum mismatch");
    for (auto _ : state) {
        benchmark::ClobberMemory();
        auto total = sum();
        benchmark::DoNotOptimize(total);
    }
    state.SetItemsProcessed(state.iterations() * count);
    state.SetLabel(std::format("checksum={}; registration and shuffle untimed", expected));
}

// Read identical physical columns in all layouts. Only the projection is
// timed, never entity construction, transposition or output validation.
struct MotionFixture {
    std::shared_ptr<WorldServer> world;

    std::expected<void, StarException> prepare(Root& root, std::size_t count) {
        if (!world) {
            auto file = File::ephemeral_file(root.random());
            if (!file)
                return std::unexpected(std::move(file.error()));
            auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*file));
            if (!created)
                return std::unexpected(std::move(created.error()));
            world = std::move(*created);
            world->set_spawning_enabled(false);
        }
        auto db = root.content().get<ProjectileDatabase>();
        if (!db)
            return std::unexpected(std::move(db.error()));
        auto const& motion = storage();
        for (auto i = motion.handles().size(); i < count; ++i) {
            auto entity = (*db)->create_projectile("grenade");
            if (!entity)
                return std::unexpected(std::move(entity.error()));
            (*entity)->set_initial_position({float(500 + i % 128), float(500 + i / 128)});
            (*entity)->set_initial_velocity({float(i % 11 + 1), -float(i % 7)});
            if (auto result = world->add_entity(*entity); !result)
                return result;
        }
        return {};
    }
    MotionStorage const& storage() const {
        return WorldServerTestAccess::world_storage(*world).entity_map()->registry().motion();
    }
};

// Compare candidate selection on the same map, not AI scripts or path search.
void benchmark_actor_perception(benchmark::State& state, BenchmarkSession& session, bool indexed) {
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto world = WorldServer::create(session.root, {2048, 2048}, std::move(*file));
    if (!world)
        return session.fail(state, world.error());
    auto close = make_scope_exit([&] {
        if (auto closed = (*world)->close(); !closed)
            session.fail(state, closed.error());
    });
    auto monsters = session.root.content().get<MonsterDatabase>();
    auto projectiles = session.root.content().get<ProjectileDatabase>();
    if (!monsters)
        return session.fail(state, monsters.error());
    if (!projectiles)
        return session.fail(state, projectiles.error());
    Json options = JsonObject{{"scripts", JsonArray{}}};
    auto monster = (*monsters)->monster_variant("poptop", 1234, options);
    if (!monster)
        return session.fail(state, monster.error());
    constexpr int TOTAL = 128;
    for (int i = 0; i != TOTAL; ++i) {
        Vec2F position(1020.f + i % 8, 1016.f + i / 8);
        if (i % (TOTAL / state.range(0)) == 0) {
            auto target = (*monsters)->create_monster(*monster, 1);
            if (!target)
                return session.fail(state, target.error());
            (*target)->set_position(position);
            if (auto added = (*world)->add_entity(*target); !added)
                return session.fail(state, added.error());
        } else {
            auto shot = (*projectiles)->create_projectile("grenade", options);
            if (!shot)
                return session.fail(state, shot.error());
            (*shot)->set_initial_position(position);
            if (auto added = (*world)->add_entity(*shot); !added)
                return session.fail(state, added.error());
        }
    }
    auto& map = *WorldServerTestAccess::world_storage(**world).entity_map();
    auto bounds = RectF::with_center({1024, 1024}, {32, 32});
    struct Result {
        std::uint64_t digest = 0;
        unsigned count = 0;
        bool operator==(Result const&) const = default;
    };
    auto scan = [&]<bool Indexed>() {
        Result result;
        auto collect = [&](auto const& entity) -> std::expected<void, StarException> {
            if (Indexed || is_actor_type(entity->entity_type())) {
                ++result.count;
                result.digest = result.digest * 31 + entity->entity_id();
            }
            return {};
        };
        auto visited =
            Indexed ? map.for_each_actor(bounds, collect) : map.for_each_entity(bounds, collect);
        if (!visited)
            session.fail(state, visited.error());
        return result;
    };
    auto exhaustive = scan.template operator()<false>();
    if (exhaustive.count != state.range(0) || scan.template operator()<true>() != exhaustive)
        return session.fail(state, "Actor order or membership differs from the spatial query");
    for (auto _ : state) {
        auto result =
            indexed ? scan.template operator()<true>() : scan.template operator()<false>();
        benchmark::DoNotOptimize(result);
    }
    state.counters["actors"] = exhaustive.count;
}

// Same registered projectiles, owner ordering, motion preparation and spatial
// publication. Stop at removal selection, before damage or destroy playback.
void benchmark_flight(benchmark::State& state, BenchmarkSession& session, bool native) {
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto world = WorldServer::create(session.root, Vec2U(2048, 2048), std::move(*file));
    if (!world)
        return session.fail(state, world.error());
    auto close = make_scope_exit([&] {
        if (auto result = (*world)->close(); !result)
            session.fail(state, result.error());
    });
    auto database = session.root.content().get<ProjectileDatabase>();
    if (!database)
        return session.fail(state, database.error());
    auto& map = *WorldServerTestAccess::world_storage(**world).entity_map();
    constexpr unsigned COUNT = 512;
    constexpr float DT = 1.0f / 64;
    Json options = JsonObject{{"scripts", JsonArray{}},
                              {"timeToLive", 1},
                              {"periodicActions", JsonArray{}},
                              {"acceleration", 4},
                              {"movementSettings", JsonObject{{"collisionEnabled", false},
                                                              {"gravityEnabled", false},
                                                              {"frictionEnabled", false}}}};
    std::shared_ptr<Projectile> first;
    for (unsigned i = 0; i < COUNT; ++i) {
        auto shot = (*database)->create_projectile("grenade", options);
        if (!shot)
            return session.fail(state, shot.error());
        (*shot)->set_initial_position({500.f + i % 32, 500.f + i / 32});
        (*shot)->set_initial_velocity({float(state.range(0)), 0});
        if (auto result = (*world)->add_entity(*shot); !result)
            return session.fail(state, result.error());
        if (!i)
            first = *shot;
    }
    auto geometry = (*world)->geometry();
    EntityMap::MotionUpdate motion{DT, {}, geometry};
    std::pmr::vector<EntityHandle> removals;
    removals.reserve(COUNT);
    if (native)
        motion.removals = std::ref(removals);
    unsigned tick = 0;
    auto update = [&](EntityHandle handle,
                      auto const& entity) -> std::expected<void, StarException> {
        if (auto result = entity->update(DT, tick); !result)
            return result;
        if (!map.contains(handle))
            return {};
        auto dead = entity->should_destroy();
        if (!dead)
            return std::unexpected(std::move(dead.error()));
        if (*dead && entity->is_master())
            removals.push_back(handle);
        return {};
    };
    for (auto _ : state) {
        auto result = map.update_by_type(update, motion);
        if (!result)
            return session.fail(state, result.error());
        if (removals.size() != (++tick == 64 ? COUNT : 0u))
            return session.fail(state, "Unexpected flight expiry");
    }
    if (state.range(0) && first->position()[0] <= 508.0f)
        return session.fail(state, "Flight acceleration not applied");
    state.SetItemsProcessed(state.iterations() * COUNT);
}

enum class DiagnosticWork { Receive, Dispatch, Snapshot };

template <DiagnosticWork work>
void benchmark_entity_diagnostic(benchmark::State& state, BenchmarkSession& session,
                                 MotionFixture& fixture) {
    if (auto ready = fixture.prepare(session.root, 1); !ready)
        return session.fail(state, ready.error());
    auto entity = fixture.world->entity(fixture.storage().handles().front().id);
    if (!entity || entity->entity_type() != EntityType::Projectile)
        return session.fail(state, "Expected a registered projectile");
    String const message = "probe";
    JsonArray const args;
    auto measure = [&](auto&& operation) {
        // Do not count setup, Benchmark's timer, counter storage or reporting.
        if (performance::ENABLED) {
            constexpr unsigned SAMPLES = 1024;
            auto before = performance::gAllocations;
            for (unsigned i = 0; i < SAMPLES; ++i) {
                auto result = operation();
                benchmark::DoNotOptimize(result);
            }
            auto calls = performance::gAllocations - before;
            state.counters["allocs_per_op"] = double(calls) / SAMPLES;
        }
        for (auto _ : state) {
            auto result = operation();
            benchmark::DoNotOptimize(result);
        }
    };
    if constexpr (work == DiagnosticWork::Snapshot) {
        auto snapshot = [&] {
            EntityTraceScope owner(*entity, "update");
            EntityTraceScope call(*entity, "message", message.utf8());
            return capture_entity_trace();
        };
        auto check = snapshot();
        if (!check || check->frames.size() != 2 || check->frames.back().id != entity->entity_id())
            return session.fail(state, "Lost projectile trigger identity");
        // Live object storage only, excluding the allocator and shared control block.
        state.counters["snapshot_bytes"] =
            sizeof(*check) + check->frames.capacity() * sizeof(ExceptionSummary::Trigger);
        measure(snapshot);
    } else {
        auto invoke = [&] {
            if constexpr (work == DiagnosticWork::Dispatch)
                return entity->dispatch_message(SERVER_CONNECTION_ID, message, args);
            else
                return entity->receive_message(SERVER_CONNECTION_ID, message, args);
        };
        auto check = invoke();
        if (!check || *check)
            return session.fail(state, "Expected an unhandled projectile message");
        measure(invoke);
    }
    state.counters["scope_bytes"] = sizeof(EntityTraceScope);
    state.counters["handle_bytes"] = sizeof(EntityTrace);
}

void benchmark_lua_positions(benchmark::State& state, BenchmarkSession& session,
                             MotionFixture& fixture, bool batch) {
    auto count = static_cast<std::size_t>(state.range(0));
    if (auto ready = fixture.prepare(session.root, count); !ready)
        return session.fail(state, ready.error());
    auto lua = LuaRoot::create(session.root);
    if (!lua)
        return session.fail(state, lua.error());
    auto context = (*lua)->create_context(StringList{});
    if (!context)
        return session.fail(state, context.error());
    auto callbacks =
        lua_bindings::make_world_callbacks(session.root.spatial_logger(), *fixture.world);
    if (!callbacks)
        return session.fail(state, callbacks.error());
    if (auto installed = context->set_callbacks("world", *callbacks); !installed)
        return session.fail(state, installed.error());
    List<EntityId> ids;
    ids.reserve(count);
    auto handles = fixture.storage().handles();
    int expected = 0;
    for (std::size_t i = 0; i < count; ++i) {
        ids.push_back(handles[i].id);
        expected += static_cast<int>((i + 1) * (500 + i % 128) + 500 + i / 128);
    }
    if (auto set = context->set_path("ids", ids); !set)
        return session.fail(state, set.error());
    if (auto set = context->set_path("batch", batch); !set)
        return session.fail(state, set.error());
    auto run = context->eval<LuaFunction>(R"LUA(
        local position, positions = world.entityPosition, world.entityPositions
        local ids, batch = ids, batch
        return function()
          local total = 0
          local points = batch and positions(ids)
          for i = 1, #ids do
            local p
            if batch then p = points[i] else p = position(ids[i]) end
            total = total + i * p[1] + p[2]
          end
          return total
        end
    )LUA");
    if (!run)
        return session.fail(state, run.error());
    for (auto _ : state) {
        auto sum = run->invoke<int>();
        if (!sum)
            return session.fail(state, sum.error());
        if (*sum != expected)
            return session.fail(state, "Lua position checksum mismatch");
    }
    state.SetItemsProcessed(state.iterations() * count);
}

// Two pose passes and two fractional frames on the same client history.
void benchmark_presentation_idle(benchmark::State& state, BenchmarkSession& session, bool tracked) {
    struct Tile final : TileEntity {
        Tile(Root& root, bool tracked, std::int64_t& reads) : Entity(root), reads(reads) {
            if (tracked)
                track_footprint();
        }
        EntityType entity_type() const override {
            return EntityType::Object;
        }
        Vec2I tile_position() const override {
            ++reads;
            return origin;
        }
        std::expected<void, StarException> set_tile_position(Vec2I const& next) override {
            origin = next;
            footprint_changed();
            return {};
        }
        RectF meta_bound_box() const override {
            return {0, 0, 1, 1};
        }
        std::expected<bool, StarException> check_broken() override {
            return false;
        }
        std::int64_t& reads;
        Vec2I origin{100, 100};
    };
    auto file = File::ephemeral_file(session.root.random());
    if (!file)
        return session.fail(state, file.error());
    auto world = WorldServer::create(session.root, {2048, 2048}, std::move(*file));
    if (!world)
        return session.fail(state, world.error());
    constexpr EntityId COUNT = 1000;
    EntityMap map({2048, 2048}, 1, COUNT);
    auto cleanup = make_scope_exit([&] {
        for (auto id : map.entity_ids())
            if (auto result = map.remove_entity(id)->uninit(); !result)
                session.fail(state, result.error());
        if (auto result = (*world)->close(); !result)
            session.fail(state, result.error());
    });
    WorldClientTestAccess::Presentation display(session.root);
    if (auto ready =
            display.configure_timers(JsonObject{{"worldDimTime", 1}, {"parallaxFadeTime", 1}});
        !ready)
        return session.fail(state, ready.error());
    auto const& geometry = (*world)->geometry();
    auto moving = state.range(0) * COUNT / 100;
    std::int64_t reads = 0;
    std::vector<std::reference_wrapper<Tile>> movers;
    for (EntityId id = 1; id <= COUNT; ++id) {
        auto tile = std::make_shared<Tile>(session.root, tracked, reads);
        if (auto init = tile->init(**world, id, EntityMode::Slave); !init)
            return session.fail(state, init.error());
        if (auto added = map.add_entity(tile); !added)
            return session.fail(state, added.error());
        if (id <= moving)
            movers.push_back(*tile);
    }
    constexpr float DT = 1.f / 60;
    if (auto ready = display.begin_update(map, DT); !ready)
        return session.fail(state, ready.error());
    if (auto ready = display.finish_update(map, geometry, DT, {}); !ready)
        return session.fail(state, ready.error());
    reads = 0;
    bool shifted = false;
    double travel = 0;
    std::int64_t samples = 0;
    for (auto _ : state) {
        if (auto started = display.begin_update(map, DT); !started)
            return session.fail(state, started.error());
        shifted = !shifted;
        for (auto tile : movers)
            if (auto result = tile.get().set_tile_position({shifted ? 102 : 100, 100}); !result)
                return session.fail(state, result.error());
        if (auto done = display.finish_update(map, geometry, DT, {}); !done)
            return session.fail(state, done.error());
        for (float alpha : {0.25f, 0.75f}) {
            EntityId previous = 0;
            auto sample = [&](EntityHandle h,
                              auto const& owner) -> std::expected<void, StarException> {
                auto pose = display.visible_sample(geometry, map.registry(), h, *owner,
                                                   PresentationContext(alpha));
                if (!pose || h.id <= previous || pose->context.interpolation() != alpha)
                    return std::unexpected(StarException("Invalid presentation order or interval"));
                previous = h.id;
                travel += std::abs(pose->offset.x());
                ++samples;
                return {};
            };
            if (auto frame =
                    map.for_each_checked(std::ref(sample), EntityMap::Capability::Drawables);
                !frame)
                return session.fail(state, frame.error());
        }
    }
    if (travel != double(2 * moving * state.iterations()) ||
        samples != 2 * COUNT * state.iterations())
        return session.fail(state, "Presentation sample mismatch");
    state.counters["position_reads"] = double(reads) / state.iterations();
    state.counters["travel"] = travel / state.iterations();
}

// Time the client speed join without including simulation or rendering.
void benchmark_speeds(benchmark::State& state, BenchmarkSession& session, MotionFixture& fixture,
                      bool parallel) {
    auto count = static_cast<std::size_t>(state.range(1));
    if (auto ready = fixture.prepare(session.root, count); !ready)
        return session.fail(state, ready.error());
    struct Display {
        float speed = 0;
    };
    auto& registry = WorldServerTestAccess::world_storage(*fixture.world).entity_map()->registry();
    auto handles = registry.motion().handles();
    for (auto handle : handles)
        if (auto attached = registry.ensure<Display>(handle); !attached)
            return session.fail(state, attached.error());
    registry.refresh_speeds<Display, &Display::speed>();
    auto stride = static_cast<std::size_t>(state.range(0));
    float velocity = 3;
    auto batches = parallel ? session.root.simulation_batches() : SimulationBatches{};
    for (auto _ : state) {
        state.PauseTiming();
        velocity = velocity == 3 ? 5 : 3;
        for (std::size_t i = 0; i < count; i += stride) {
            auto shot = fixture.world->get<Projectile>(handles[i].id);
            if (!shot)
                return session.fail(state, "Missing speed fixture projectile");
            shot->movement_controller().set_velocity({velocity, 0});
        }
        state.ResumeTiming();
        registry.refresh_speeds<Display, &Display::speed>(batches);
        benchmark::ClobberMemory();
    }
    for (std::size_t i = 0; i < count; i += stride)
        if (registry.get<Display>(handles[i])->get().speed != velocity)
            return session.fail(state, "Stale presentation speed");
}

enum class Layout { AoS, SoA, AoSoA, Chunk };

void benchmark_motion(benchmark::State& state, BenchmarkSession& session, MotionFixture& fixture,
                      Layout layout) {
    auto count = static_cast<std::size_t>(state.range(0));
    if (auto ready = fixture.prepare(session.root, count); !ready)
        return session.fail(state, ready.error());
    auto const& motion = fixture.storage();
    if (motion.handles().size() < count)
        return session.fail(state, "Missing physical rows");
    auto x = motion.column<MotionScalar::X>();
    auto y = motion.column<MotionScalar::Y>();
    auto vx = motion.column<MotionScalar::Vx>();
    auto vy = motion.column<MotionScalar::Vy>();
    struct Body {
        float x, y, vx, vy, angle, mass, gravity, limit, step;
    };
    constexpr std::size_t LANES = 16;
    struct alignas(64) Block {
        std::array<float, LANES> x, y, vx, vy, angle, mass, gravity, limit, step;
    };
    std::vector<float> flatX(count), flatY(count), flatVx(count), flatVy(count);
    std::vector<Body> bodies(count);
    std::vector<Block> blocks((count + LANES - 1) / LANES);
    std::vector<float> output(count);
    for (std::size_t i = 0; i < count; ++i) {
        bodies[i] = {x[i], y[i], vx[i], vy[i], 0, 0, 0, 0, 0};
        flatX[i] = x[i];
        flatY[i] = y[i];
        flatVx[i] = vx[i];
        flatVy[i] = vy[i];
        auto& block = blocks[i / LANES];
        block.x[i % LANES] = x[i];
        block.y[i % LANES] = y[i];
        block.vx[i % LANES] = vx[i];
        block.vy[i % LANES] = vy[i];
    }
    constexpr auto project = [](float x, float y, float vx, float vy) {
        return (x + vx * 0.125f) + (y + vy * 0.125f);
    };
    for (auto _ : state) {
        (void)_;
        switch (layout) {
            case Layout::AoS:
                for (std::size_t i = 0; i < count; ++i) {
                    auto const& b = bodies[i];
                    output[i] = project(b.x, b.y, b.vx, b.vy);
                }
                break;
            case Layout::SoA:
                for (std::size_t i = 0; i < count; ++i)
                    output[i] = project(flatX[i], flatY[i], flatVx[i], flatVy[i]);
                break;
            case Layout::Chunk:
                motion.each_chunk<MotionScalar::X, MotionScalar::Y, MotionScalar::Vx,
                                  MotionScalar::Vy>(
                    [&](std::size_t base, auto px, auto py, auto u, auto v) {
                        if (base >= count)
                            return;
                        for (std::size_t j = 0; j < std::min(px.size(), count - base); ++j)
                            output[base + j] = project(px[j], py[j], u[j], v[j]);
                    });
                break;
            case Layout::AoSoA:
                for (std::size_t i = 0; i < count; i += LANES) {
                    auto const& b = blocks[i / LANES];
                    for (std::size_t j = 0; j < std::min(LANES, count - i); ++j)
                        output[i + j] = project(b.x[j], b.y[j], b.vx[j], b.vy[j]);
                }
                break;
        }
        benchmark::DoNotOptimize(output.data());
        benchmark::ClobberMemory();
    }
    for (std::size_t i = 0; i < count; ++i)
        if (output[i] != project(x[i], y[i], vx[i], vy[i]))
            return session.fail(state, "Layout changed predicted position");
    state.SetItemsProcessed(state.iterations() * count);
}

// Fixed steps keep every nonzero delta active. Setup, the initial sleep
// pass and final balance validation are outside the measured interval.
void benchmark_status(benchmark::State& state, BenchmarkSession& session, bool edit) {
    StatSet stats;
    constexpr int ROWS = 128;
    int active = int(state.range(0));
    for (int i = 0; i < ROWS; ++i) {
        String name(std::to_string(i));
        if (auto result = stats.add_stat(name, i < active ? 1.f : 0.f); !result)
            return session.fail(state, result.error());
        if (auto result = stats.add_resource(name, {}, name); !result)
            return session.fail(state, result.error());
    }
    stats.advance_resources(0.125f);
    auto group = stats.add_stat_modifier_group();
    if (!group)
        return session.fail(state, group.error());
    List<StatModifier> choices[] = {{StatValueModifier{"0", 1.f}}, {StatValueModifier{"0", 3.f}}};
    unsigned step = 0;
    auto before = performance::gAllocations;
    if (performance::ENABLED)
        performance::gMetricTotals.emplace();
    for (auto _ : state) {
        if (edit) {
            auto changed = stats.set_stat_modifier_group(*group, choices[step++ % 2]);
            if (!changed || !*changed) {
                session.fail(state, "Status edit was not applied");
                break;
            }
        }
        stats.advance_resources(0.125f);
    }
    if (performance::ENABLED) {
        auto allocations = performance::gAllocations - before;
        auto const& work = performance::gMetricTotals->status;
        state.counters["active_rows"] = double(work.awake);
        state.counters["batched_rows"] = double(work.batched);
        state.counters["allocations"] = double(allocations);
        performance::gMetricTotals.reset();
    }
    if (state.skipped())
        return;
    for (int i = 0; i < ROWS; ++i) {
        auto increments = i < active ? state.iterations() + 1 : 0;
        if (i == 0 && edit)
            increments += 4 * (step / 2) + step % 2;
        if (stats.resource_value(String(std::to_string(i))) != float(increments) * 0.125f)
            return session.fail(state, "Status balance diverged from the cumulative rate");
    }
    state.SetItemsProcessed(state.iterations() * active);
}

namespace platformer_benchmarks {

struct Fixture {
    std::shared_ptr<WorldServer> world;
    ActorMovementParameters movement;
    platformer_a_star::Parameters parameters;
    Vec2F start;
    unsigned steps;
    unsigned budget;
    bool flying;
    MaterialId floorMaterial;
};

void fingerprint(std::uint64_t& value, std::uint64_t word) {
    for (unsigned shift = 0; shift != 64; shift += 8) {
        value ^= (word >> shift) & 255;
        value *= 1099511628211ULL;
    }
}

void fingerprint_float(std::uint64_t& value, float number) {
    fingerprint(value, std::bit_cast<std::uint32_t>(number));
}

void fingerprint_vector(std::uint64_t& value, Vec2F const& vector) {
    fingerprint_float(value, vector[0]);
    fingerprint_float(value, vector[1]);
}

void fingerprint_node(std::uint64_t& value, platformer_a_star::Node const& node) {
    fingerprint_vector(value, node.position);
    fingerprint(value, node.velocity.has_value());
    if (node.velocity)
        fingerprint_vector(value, *node.velocity);
}

std::expected<Fixture, StarException> prepare_fixture(Root& root,
                                                      std::shared_ptr<WorldServer> world,
                                                      bool flying, unsigned steps,
                                                      unsigned budget) {
    world->set_spawning_enabled(false);
    world->set_tile_protection_enabled(false);
    auto generated = world->generate_region(RectI::with_size(Vec2I(1016, 1016), Vec2I(56, 24)));
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    for (auto dungeon : {NO_DUNGEON_ID, CONSTRUCTION_DUNGEON_ID}) {
        auto gravity = world->set_dungeon_gravity(dungeon, flying ? 0.0f : 60.0f);
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
    }
    MaterialId floorMaterial = EMPTY_MATERIAL_ID;
    if (!flying) {
        auto materials = root.content().get<MaterialDatabase>();
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto dirt = (*materials)->material_id("dirt");
        if (!dirt)
            return std::unexpected(std::move(dirt.error()));
        floorMaterial = *dirt;
        for (int x = 1018; x < 1066; ++x) {
            Vec2I position(x, 1024);
            auto tile = world->modify_server_tile(position, true);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (!*tile)
                return std::unexpected(
                    StarException("Platformer benchmark floor tile is unavailable"));
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
            auto placed = world->force_modify_tile(position,
                                                   PlaceMaterial{TileLayer::Foreground,
                                                                 floorMaterial, MaterialHue(0),
                                                                 TileCollisionOverride::Block},
                                                   true);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
            if (!*placed)
                return std::unexpected(
                    StarException("Platformer benchmark floor placement was rejected"));
        }
    }
    ActorMovementParameters movement;
    movement.mass = 1.0f;
    movement.gravityEnabled = true;
    movement.gravityMultiplier = 1.0f;
    movement.airBuoyancy = 0.0f;
    movement.minimumLiquidPercentage = 0.5f;
    movement.walkSpeed = 4.0f;
    movement.runSpeed = 8.0f;
    movement.airJumpProfile.jumpSpeed.reset();
    platformer_a_star::Parameters parameters;
    parameters.boundBox = RectF(-0.25f, -0.25f, 0.25f, 0.25f);
    parameters.standingBoundBox = parameters.boundBox;
    parameters.droppingBoundBox = parameters.boundBox;
    parameters.mustEndOnGround = !flying;
    parameters.maxDistance = 48.0f;
    parameters.maxNodesToSearch = 512;
    return Fixture{std::move(world),
                   std::move(movement),
                   std::move(parameters),
                   Vec2F(1024.0f, 1025.25f),
                   steps,
                   budget,
                   flying,
                   floorMaterial};
}

std::expected<void, StarException> validate_world(Fixture const& fixture) {
    // Independent terrain checks, not PathFinder's own collision predicates.
    CollisionSet collisions{CollisionKind::Null, CollisionKind::Block, CollisionKind::Slippery,
                            CollisionKind::Platform, CollisionKind::Dynamic};
    auto blocked = fixture.world->rect_tile_collision(RectI(1018, 1025, 1066, 1032), collisions);
    if (!blocked)
        return std::unexpected(std::move(blocked.error()));
    if (*blocked)
        return std::unexpected(
            StarException("Platformer benchmark requires a completely clear air corridor"));
    auto liquid = fixture.world->liquid_level(RectF(1018.0f, 1025.0f, 1066.0f, 1032.0f));
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    if (liquid->level != 0.0f)
        return std::unexpected(StarException("Platformer benchmark requires a dry air corridor"));
    for (int x = 1018; x < 1066; ++x) {
        auto floor = fixture.world->rect_tile_collision(RectI(x, 1024, x + 1, 1025), collisions);
        if (!floor)
            return std::unexpected(std::move(floor.error()));
        if (*floor == fixture.flying)
            return std::unexpected(
                StarException("Platformer benchmark floor presence differs from its oracle"));
        auto gravity = fixture.world->gravity(Vec2F(static_cast<float>(x), fixture.start[1]));
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
        if (*gravity != (fixture.flying ? 0.0f : 60.0f))
            return std::unexpected(
                StarException("Platformer benchmark world gravity differs from its oracle"));
    }
    return {};
}

std::uint64_t input_fingerprint(Fixture const& fixture) {
    std::uint64_t value = 14695981039346656037ULL;
    // Fixed setup/config is part of the input fingerprint, not the ephemeral
    // filename or WorldServer RNG. Terrain is checked independently pre/post.
    for (unsigned char byte : std::string_view(
             "platformer-v1;world=2048x2048;region=1016,1016,56,24;floor=1018:1066,1024;"
             "air=1018,1025,1066,1032;mass=1;gravityEnabled=1;gravityMultiplier=1;airBuoyancy=0;"
             "minimumLiquidPercentage=.5;walkSpeed=4;runSpeed=8;jumpSpeed=none;"
             "allBoxes=-.25,-.25,.25,.25;maxDistance=48;maxNodesToSearch=512;otherSearchOptions="
             "default"))
        fingerprint(value, byte);
    fingerprint_vector(value, fixture.start);
    fingerprint(value, fixture.steps);
    fingerprint(value, fixture.budget);
    fingerprint(value, fixture.flying);
    fingerprint(value, fixture.floorMaterial);
    fingerprint_float(value, fixture.flying ? 0.0f : 60.0f);
    return value;
}

std::expected<void, StarException> run_search(Fixture const& fixture, bool checkOutput,
                                              std::uint64_t& output) {
    auto target = fixture.start + Vec2F(static_cast<float>(fixture.steps), 0.0f);
    auto finder = platformer_a_star::PathFinder::create(*fixture.world, fixture.start, target,
                                                        fixture.movement, fixture.parameters);
    if (!finder)
        return std::unexpected(std::move(finder.error()));
    for (unsigned call = 0; call < 514; ++call) {
        auto status = (*finder)->explore(fixture.budget ? std::optional<unsigned>(fixture.budget)
                                                        : std::nullopt);
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (!status->has_value())
            continue;
        if (!**status)
            return std::unexpected(
                StarException("Platformer benchmark failed to find its unobstructed route"));
        auto const& path = (*finder)->result();
        benchmark::DoNotOptimize(path);
        if (!checkOutput)
            return {};
        if (!path || path->size() != fixture.steps)
            return std::unexpected(StarException(
                "Platformer path size differs from independent straight-line oracle"));
        fingerprint(output, **status);
        fingerprint(output, path.has_value());
        fingerprint(output, path->size());
        platformer_a_star::Node previous{fixture.start, {}};
        for (unsigned index = 0; index < fixture.steps; ++index) {
            auto const& edge = (*path)[index];
            platformer_a_star::Node expectedTarget{fixture.start +
                                                       Vec2F(static_cast<float>(index + 1), 0.0f),
                                                   {}};
            auto expectedAction =
                fixture.flying ? platformer_a_star::Action::Fly : platformer_a_star::Action::Walk;
            if (edge.source != previous || edge.target != expectedTarget ||
                edge.action != expectedAction || edge.cost != 1.0f ||
                edge.jumpVelocity != Vec2F(0.0f, 0.0f))
                return std::unexpected(StarException(
                    "Platformer complete edge differs from independent straight-line oracle"));
            fingerprint_float(output, edge.cost);
            fingerprint(output, static_cast<std::uint64_t>(edge.action));
            fingerprint_vector(output, edge.jumpVelocity);
            fingerprint_node(output, edge.source);
            fingerprint_node(output, edge.target);
            previous = edge.target;
        }
        if (previous.position != target || previous.velocity)
            return std::unexpected(
                StarException("Platformer endpoint differs from independent straight-line oracle"));
        return {};
    }
    return std::unexpected(
        StarException("Platformer benchmark exceeded its bounded exploration calls"));
}

enum class ActorPath { Search, Mixed, Scripted, Combat, CombatWarm, GuardBattle, Interaction };

void benchmark_npc_wave(benchmark::State& state, BenchmarkSession& session, Fixture& fixture,
                        unsigned count, bool mixed, ActorPath path) {
    bool const combat = path == ActorPath::Combat || path == ActorPath::CombatWarm;
    bool const battle = path == ActorPath::GuardBattle;
    if (path == ActorPath::CombatWarm || battle) {
        if (auto catalog = session.root.content().get<DamageDatabase>(); !catalog)
            return session.fail(state, catalog.error());
    }
    bool const scripted = combat || battle || path == ActorPath::Scripted;
    auto database = session.root.content().get<NpcDatabase>();
    if (!database)
        return session.fail(state, database.error());
    struct Request {
        std::reference_wrapper<ActorMovementController> controller;
        Vec2F start;
        PathController path;
        Vec2F target;
    };
    std::vector<Request> requests;
    std::vector<EntityHandle> actors;
    if (path == ActorPath::Search)
        requests.reserve(count);
    else
        actors.reserve(count);
    auto& entities = WorldServerTestAccess::world_storage(*fixture.world).entity_map();
    ActorMovementParameters movement;
    movement.gravityEnabled = battle;
    movement.pathExploreRate = fixture.budget;
    auto add = [&](auto actor, unsigned i) -> std::expected<void, StarException> {
        auto start = fixture.start + Vec2F((battle ? 14.f : 0.f) + float(i % 8), 3.0f);
        actor->set_position(start);
        if (auto added = fixture.world->add_entity(actor); !added)
            return std::unexpected(std::move(added.error()));
        auto& controller = actor->movement_controller();
        if (auto applied = controller.update_base_parameters(movement); !applied)
            return std::unexpected(std::move(applied.error()));
        if (combat || battle) {
            // Contact attacks remain live, but must not shrink the measured wave.
            auto& status = actor->status_controller();
            if (auto buff = status.add_persistent_effect("benchmark",
                                                         StatModifier{StatValueModifier{"maxHealth",
                                                                                        10000.f}});
                !buff)
                return std::unexpected(std::move(buff.error()));
            if (auto healed = status.set_resource("health", 10000.f); !healed)
                return std::unexpected(std::move(healed.error()));
        }
        if (path != ActorPath::Search) {
            auto handle = entities->handle(actor->entity_id());
            auto& registry = entities->registry();
            if (!registry.get<ActorEntity::Activity>(handle))
                return std::unexpected(StarException("Unbound benchmark actor"));
            actors.push_back(handle);
            return {};
        }
        auto& request =
            requests.emplace_back(std::ref(controller), start, PathController(*fixture.world),
                                  start + Vec2F(float(fixture.steps), 0.0f));
        request.path.set_parameters(fixture.parameters);
        return {};
    };
    for (unsigned i = 0; i < count; ++i) {
        if ((combat || battle) && i == count / 2) {
            for (int step = 0; step < 3; ++step)
                if (auto result = fixture.world->update(1.f / 60); !result)
                    return session.fail(state, result.error());
        }
        if (mixed && i % 2) {
            auto monsters = session.root.content().get<MonsterDatabase>();
            if (!monsters)
                return session.fail(state, monsters.error());
            JsonObject overrides;
            if (!scripted)
                overrides.emplace("scripts", JsonArray{});
            String kind = (combat || battle) && i % 4 == 3 ? String("gleap") : String("poptop");
            auto variant = (*monsters)->monster_variant(kind, 1234 + i, overrides);
            if (!variant)
                return session.fail(state, variant.error());
            auto monster = (*monsters)->create_monster(std::move(*variant), 1);
            if (!monster)
                return session.fail(state, monster.error());
            if (auto added = add(*monster, i); !added)
                return session.fail(state, added.error());
        } else {
            auto variant =
                (*database)->generate_npc_variant("human",
                                                  battle ? String("guard") : String("villager"),
                                                  1.0f, 1234 + i, JsonObject{});
            if (!variant)
                return session.fail(state, variant.error());
            // Villager init enables interaction; don't benchmark only rejected candidates.
            if (!scripted && path != ActorPath::Interaction)
                variant->scripts.clear();
            auto npc = (*database)->create_npc(std::move(*variant));
            if (!npc)
                return session.fail(state, npc.error());
            if (auto added = add(*npc, i); !added)
                return session.fail(state, added.error());
        }
    }
    if (path == ActorPath::Interaction) {
        auto origin = fixture.start + Vec2F(0, 3);
        std::uint64_t hits = 0;
        for (auto _ : state) {
            for (unsigned i = 0; i < 8; ++i) {
                auto target = entities->interactive_entity_near(origin + Vec2F(float(i), 0));
                if (!target)
                    return session.fail(state, target.error());
                hits += bool(*target);
            }
        }
        if (!hits)
            return session.fail(state, "No interactive villagers in lookup wave");
        state.SetItemsProcessed(state.iterations() * 8);
        state.counters["hits"] = double(hits);
        return;
    }
    if (path != ActorPath::Search) {
        std::vector<float> before;
        if (battle) {
            for (unsigned step = 0; step < 60; ++step)
                if (auto result = fixture.world->update(1.f / 60); !result)
                    return session.fail(state, result.error());
            before.reserve(count);
            for (auto handle : actors) {
                auto binding = entities->registry().get<ActorEntity::Activity>(handle);
                if (!binding)
                    return session.fail(state, "Guard battle lost an actor during warmup");
                before.push_back(binding->get().status.resources().actor_resource(
                    StatCollection::ActorResource::Health));
            }
        }
        std::vector<double> ticks;
        std::vector<performance::MetricTotals> samples;
        bool profile = scripted && performance::ENABLED;
        if (profile)
            samples.reserve(120);
        auto reset = make_scope_exit([&] {
            if (profile)
                performance::gMetricTotals.reset();
        });
        if (scripted)
            ticks.reserve(120);
        unsigned damaged = 0;
        double burstUs = 0;
        for (auto _ : state) {
            using Clock = std::chrono::steady_clock;
            if (profile)
                performance::gMetricTotals.emplace();
            auto start = scripted ? Clock::now() : Clock::time_point{};
            if (combat && ticks.size() == 12) {
                DamageRequest hit;
                hit.damage = 1.f;
                hit.damageSourceKind = "lash";
                for (std::size_t i = 1; i < actors.size(); i += 2) {
                    auto target = fixture.world->entity(actors[i].id);
                    if (!target || !entities->contains(actors[i]))
                        return session.fail(state, "Missing combat target");
                    hit.sourceEntityId = actors[i - 1].id;
                    auto events = target->apply_damage(hit);
                    if (!events)
                        return session.fail(state, events.error());
                    if (std::ranges::any_of(*events,
                                            [](auto const& e) { return e.healthLost > 0; }))
                        ++damaged;
                }
                burstUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            }
            if (auto result = fixture.world->update(1.f / 60); !result)
                return session.fail(state, result.error());
            if (scripted)
                ticks.push_back(
                    std::chrono::duration<double, std::micro>(Clock::now() - start).count());
            if (profile)
                samples.push_back(*performance::gMetricTotals);
        }
        if (combat) {
            if (damaged != count / 2)
                return session.fail(state, "Not all combat targets lost health");
            state.counters["damaged"] = damaged;
            state.counters["burst_us"] = burstUs;
            state.counters["hit_tick_us"] = ticks[12];
        }
        if (profile) {
            using enum performance::Metric;
            std::fprintf(stderr,
                         "actor_tick,index,wall_us,npc_calls,monster_calls,npc_us,monster_us,"
                         "search_us,query_us,solve_us,status_us,refresh_us,lua_us,"
                         "entity_queries,candidates,results,tile_rays,line_rays,"
                         "entity_query_us,tile_ray_us,line_ray_us,"
                         "geometry_us,sort_us,table_us,damage_requests,actor_hooks,"
                         "damage_catalog_us,damage_status_us,damage_hook_us,"
                         "actor_masters,behavior_nodes,board_reads,board_writes,actions,decorators,"
                         "threads,resumes,validations,path_requests,path_reused,searches,nodes,"
                         "collision_queries,solves,lua_allocations,lua_growth_bytes,"
                         "action_us,decorator_us,parameters_us,thread_us,resume_us,validation_us,"
                         "motion_us,gc_step_us,gc_full_us,timers_us,entities_us,scripts_us,"
                         "damage_us,environment_us,blocks_us,storage_us,removal_us,replies_us,"
                         "replication_us,finish_us,status_rows,status_awake,status_batched,"
                         "status_effects,status_timers,status_scripts,status_sleeping_effects,"
                         "status_polls,status_sources,status_allocations,status_env_allocations,"
                         "status_primary_allocations,status_effect_allocations,"
                         "combat_emitters,combat_sources,combat_candidates,combat_eligible,"
                         "combat_queries,combat_bodies,combat_batches,combat_hits,combat_cooldowns,"
                         "combat_admitted,combat_applied,combat_notifications,combat_allocations,"
                         "combat_lookups,request_allocations,stat_recomputes,request_recomputes,"
                         "actor_decisions,actor_services,actor_sleeps,actor_knockouts,"
                         "actor_replicas,actor_animations\n");
            for (std::size_t i = 0; i < samples.size(); ++i) {
                auto const& sample = samples[i];
                std::fprintf(stderr, "actor_tick,%zu,%.3f,%u,%u", i, ticks[i],
                             sample.calls[std::size_t(NpcAI)],
                             sample.calls[std::size_t(MonsterAI)]);
                for (auto metric : {NpcAI, MonsterAI, NavigationSearch, CollisionQuery,
                                    CollisionSolve, StatusUpdate, EntityRefresh, LuaCall})
                    std::fprintf(stderr, ",%.3f", sample.values[std::size_t(metric)] / 1000.);
                auto calls = [&](auto metric) { return sample.calls[std::size_t(metric)]; };
                auto value = [&](auto metric) { return sample.values[std::size_t(metric)]; };
                std::fprintf(stderr, ",%u,%lld,%lld,%u,%u,%.3f,%.3f,%.3f", calls(LuaEntityQuery),
                             static_cast<long long>(value(LuaQueryCandidates)),
                             static_cast<long long>(value(LuaQueryResults)),
                             calls(LuaLineTileCollision), calls(LuaLineCollision),
                             value(LuaEntityQuery) / 1000., value(LuaLineTileCollision) / 1000.,
                             value(LuaLineCollision) / 1000.);
                std::fprintf(stderr, ",%.3f,%.3f,%.3f,%u,%u,%.3f,%.3f,%.3f",
                             value(LuaQueryGeometry) / 1000., value(LuaQuerySort) / 1000.,
                             value(LuaQueryTable) / 1000., calls(DamageRequestStatus),
                             calls(DamageActorHook), value(DamageCatalog) / 1000.,
                             value(DamageRequestStatus) / 1000., value(DamageActorHook) / 1000.);
                auto countValue = [&](auto metric) {
                    std::fprintf(stderr, ",%lld", static_cast<long long>(value(metric)));
                };
                for (auto metric : {ActorMasters, BehaviorNodes, BoardReads, BoardWrites})
                    countValue(metric);
                for (auto metric : {BehaviorAction, BehaviorDecorator, BehaviorThread,
                                    BehaviorResume, TargetValidation})
                    std::fprintf(stderr, ",%u", calls(metric));
                countValue(ActorPathRequests);
                countValue(ActorPathReused);
                std::fprintf(stderr, ",%u", calls(NavigationSearch));
                countValue(NavigationNodes);
                std::fprintf(stderr, ",%u,%u", calls(CollisionQuery), calls(CollisionSolve));
                countValue(LuaAllocations);
                countValue(LuaGrowthBytes);
                for (auto metric : {BehaviorAction,
                                    BehaviorDecorator,
                                    BehaviorParameters,
                                    BehaviorThread,
                                    BehaviorResume,
                                    TargetValidation,
                                    ActorMotion,
                                    LuaGCStep,
                                    LuaGCFull,
                                    Timers,
                                    Entities,
                                    Scripts,
                                    Damage,
                                    Environment,
                                    Blocks,
                                    Storage,
                                    Removal,
                                    Replies,
                                    Replication,
                                    Finish})
                    std::fprintf(stderr, ",%.3f", value(metric) / 1000.);
                auto const& work = sample.status;
                for (auto n :
                     {work.rows, work.awake, work.batched, work.effects, work.timers, work.scripts,
                      work.sleepingEffects, work.environmentPolls, work.sources, work.allocations,
                      work.environmentAllocations, work.primaryAllocations, work.effectAllocations})
                    std::fprintf(stderr, ",%llu", static_cast<unsigned long long>(n));
                auto const& combat = sample.combat;
                for (auto n :
                     {combat.emitters, combat.sources, combat.candidates, combat.eligible,
                      combat.queries, combat.bodies, combat.batches, combat.hits, combat.cooldowns,
                      combat.admitted, combat.applied, combat.notifications, combat.allocations,
                      combat.lookups, combat.requestAllocations, combat.statRecomputes,
                      combat.requestRecomputes})
                    std::fprintf(stderr, ",%llu", static_cast<unsigned long long>(n));
                auto const& actors = sample.actors;
                for (auto n : {actors.decisions, actors.services, actors.sleeps, actors.knockouts,
                               actors.replicas, actors.animations})
                    std::fprintf(stderr, ",%llu", static_cast<unsigned long long>(n));
                std::fputc('\n', stderr);
            }
        }
        if (!ticks.empty()) {
            std::ranges::sort(ticks);
            state.counters["p50_us"] = ticks[(ticks.size() - 1) / 2];
            state.counters["p99_us"] = ticks[(ticks.size() * 99 - 1) / 100];
        }
        std::uint64_t digest = 14695981039346656037ULL;
        unsigned guardsHit = 0, monstersHit = 0;
        std::size_t index = 0;
        for (auto handle : actors) {
            if (!entities->contains(handle) ||
                !entities->registry().get<ActorEntity::Activity>(handle))
                return session.fail(state, "Actor retired or lost movement binding");
            auto owner = fixture.world->entity(handle.id);
            fingerprint_vector(digest, owner->position());
            if (auto npc = as_ref<Npc>(*owner)) {
                fingerprint_float(digest, npc->get().health());
                guardsHit += battle && npc->get().health() < before[index];
            } else if (auto monster = as_ref<Monster>(*owner)) {
                fingerprint_float(digest, monster->get().health());
                monstersHit += battle && monster->get().health() < before[index];
            } else
                return session.fail(state, "Unexpected actor type");
            ++index;
        }
        if (battle) {
            if (!guardsHit || !monstersHit)
                return session.fail(state, "Guard battle requires damage on both sides");
            state.counters["guards_hit"] = guardsHit;
            state.counters["monsters_hit"] = monstersHit;
        }
        state.SetLabel(std::format("state={:016x}", digest));
        state.SetItemsProcessed(state.iterations() * count);
        return;
    }

    // One wave starts together. Advance each active NPC once per round on the world owner,
    // without timing unrelated AI, physics or entity registration.
    auto wave = [&]() -> std::expected<unsigned, StarException> {
        for (auto& request : requests)
            request.path.reset();
        unsigned remaining = count;
        for (unsigned round = 1; round <= 514; ++round) {
            for (auto& request : requests) {
                if (!request.path.pathfinding())
                    continue;
                if (mixed) {
                    auto nearby =
                        entities->entity_query(RectF::with_center(request.start, {24, 24}));
                    if (!nearby)
                        return std::unexpected(std::move(nearby.error()));
                    if (nearby->size() < count)
                        return std::unexpected(StarException("Missing actor in perception window"));
                }
                auto result = request.path.find_path(request.controller.get(), request.target);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                if (result->has_value())
                    return std::unexpected(StarException("NPC failed to acquire a nonempty path"));
                if (!request.path.pathfinding()) {
                    if (request.path.current_action() != platformer_a_star::Action::Fly ||
                        request.path.target_position() != request.target)
                        return std::unexpected(StarException("NPC acquired an unexpected route"));
                    --remaining;
                }
            }
            if (!remaining)
                return round;
        }
        return std::unexpected(StarException("NPC search wave failed to finish"));
    };
    auto rounds = wave();
    if (!rounds)
        return session.fail(state, rounds.error());
    if (*rounds < 2)
        return session.fail(state, "NPC searches did not overlap across rounds");
    state.SetLabel(std::format("{}; fly{}; budget={}; rounds={}",
                               mixed ? "NPCs + monsters with perception" : "WorldServer NPCs",
                               fixture.steps, fixture.budget, *rounds));
    for (auto _ : state) {
        auto completed = wave();
        if (!completed)
            return session.fail(state, completed.error());
        if (*completed != *rounds)
            return session.fail(state, "NPC search round count changed");
    }
    state.SetItemsProcessed(state.iterations() * count);
    if (auto checked = validate_world(fixture); !checked)
        session.fail(state, checked.error());
}

void benchmark_platformer(benchmark::State& state, BenchmarkSession& session, bool flying,
                          unsigned steps, unsigned budget, unsigned npcs = 0, bool mixed = false,
                          ActorPath path = ActorPath::Search) {
    auto storage = File::ephemeral_file(session.root.random());
    if (!storage) {
        session.fail(state, storage.error());
        return;
    }
    auto world = WorldServer::create(session.root, Vec2U(2048, 2048), std::move(*storage));
    if (!world) {
        session.fail(state, world.error());
        return;
    }
    auto closeWorld = make_scope_exit([&] {
        if (auto closed = (*world)->close(); !closed)
            session.fail(state, closed.error());
    });
    auto fixture = prepare_fixture(session.root, *world, flying, steps, budget);
    if (!fixture) {
        session.fail(state, fixture.error());
        return;
    }
    auto terrain = validate_world(*fixture);
    if (!terrain) {
        session.fail(state, terrain.error());
        return;
    }
    if (npcs)
        return benchmark_npc_wave(state, session, *fixture, npcs, mixed, path);
    auto input = input_fingerprint(*fixture);
    std::uint64_t output = 14695981039346656037ULL;
    if (auto checked = run_search(*fixture, true, output); !checked) {
        session.fail(state, checked.error());
        return;
    }
    state.SetLabel(std::format("real WorldServer; steps={}; budget={} (0=unlimited); "
                               "input={:016x}; output={:016x}",
                               steps, budget, input, output));
    // World/file/terrain/parameters and complete pre/post checks are untimed.
    // Each timed iteration creates one real PathFinder, explores to the first
    // terminal answer and destroys the finder and its owned complete result.
    // Axis-aligned dry routes have an independent exact unit-edge oracle; no
    // platformer neighbor/arc solver is duplicated in this benchmark.
    for (auto _ : state) {
        (void)_;
        std::uint64_t unusedOutput = 0;
        if (auto result = run_search(*fixture, false, unusedOutput); !result) {
            session.fail(state, result.error());
            return;
        }
    }
    std::uint64_t checkedOutput = 14695981039346656037ULL;
    if (auto checked = run_search(*fixture, true, checkedOutput); !checked)
        session.fail(state, checked.error());
    else if (checkedOutput != output || input_fingerprint(*fixture) != input)
        session.fail(state,
                     "Platformer fixture or complete output fingerprint changed after timing");
    if (auto checked = validate_world(*fixture); !checked)
        session.fail(state, checked.error());
    state.SetItemsProcessed(state.iterations());
}

}  // namespace platformer_benchmarks

namespace world_storage_benchmarks {

constexpr Vec2U WORLD_SIZE{2048, 2048};
constexpr std::uint64_t FIXTURE_SEED = 0x574f524c4453544fULL;

std::expected<std::shared_ptr<WorldServer>, StarException>
create_world(Root& root, std::unique_ptr<IODevice> storage) {
    auto worldTemplate = WorldTemplate::create(root, WORLD_SIZE);
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    auto stored = (*worldTemplate)->store();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    auto seeded = stored->set("seed", Json(FIXTURE_SEED));
    if (!seeded)
        return std::unexpected(std::move(seeded.error()));
    auto deterministic = WorldTemplate::create(root, *seeded);
    if (!deterministic)
        return std::unexpected(std::move(deterministic.error()));
    auto world = WorldServer::create(root, *deterministic, std::move(storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    (*world)->set_spawning_enabled(false);
    (*world)->set_tile_protection_enabled(false);
    return std::move(*world);
}

Vec2I sector_center(WorldStorage::Sector const& sector) {
    return Vec2I(static_cast<int>(sector[0] * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2),
                 static_cast<int>(sector[1] * WORLD_SECTOR_SIZE + WORLD_SECTOR_SIZE / 2));
}

std::optional<WorldStorage::Sector>
far_fresh_sector(WorldStorage& storage, List<WorldStorage::Sector> const& occupied,
                 std::optional<WorldStorage::Sector> avoid = std::nullopt) {
    auto tiles = storage.tile_array();
    if (!tiles)
        return std::nullopt;
    auto size = tiles->size();
    auto columns = (size[0] + WORLD_SECTOR_SIZE - 1) / WORLD_SECTOR_SIZE;
    auto rows = (size[1] + WORLD_SECTOR_SIZE - 1) / WORLD_SECTOR_SIZE;
    auto horizontal_distance = [columns](WorldStorage::Sector const& left,
                                         WorldStorage::Sector const& right) {
        auto lx = static_cast<std::uint64_t>(left[0]);
        auto rx = static_cast<std::uint64_t>(right[0]);
        auto dx = lx > rx ? lx - rx : rx - lx;
        return static_cast<unsigned>(
            std::min<std::uint64_t>(dx, static_cast<std::uint64_t>(columns) - dx));
    };
    auto distance_squared = [&](WorldStorage::Sector const& left,
                                WorldStorage::Sector const& right) {
        auto dx = horizontal_distance(left, right);
        auto ly = static_cast<std::uint64_t>(left[1]);
        auto ry = static_cast<std::uint64_t>(right[1]);
        auto dy = ly > ry ? ly - ry : ry - ly;
        return dx * dx + static_cast<unsigned>(dy * dy);
    };
    std::optional<WorldStorage::Sector> best;
    unsigned bestDistance = 0;
    for (unsigned y = 0; y < rows; ++y) {
        for (unsigned x = 0; x < columns; ++x) {
            WorldStorage::Sector sector{x, y};
            if (std::ranges::find(occupied, sector) != occupied.end())
                continue;
            unsigned nearest = std::numeric_limits<unsigned>::max();
            for (auto const& other : occupied)
                nearest = std::min(nearest, distance_squared(sector, other));
            if (avoid)
                nearest = std::min(nearest, distance_squared(sector, *avoid));
            if (!best || nearest > bestDistance) {
                best = sector;
                bestDistance = nearest;
            }
        }
    }
    return best;
}

std::expected<std::uint64_t, StarException> sector_digest(WorldStorage const& storage,
                                                          WorldStorage::Sector sector) {
    auto tiles = storage.tile_array();
    if (!tiles)
        return std::unexpected(StarException("World storage benchmark has no tile array"));
    auto array = tiles->sector_array(sector);
    if (!array)
        return std::unexpected(StarException("World storage benchmark sector is not loaded"));
    auto const& block = array->get();
    std::uint64_t hash = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t value) {
        for (unsigned shift = 0; shift != 64; shift += 8) {
            hash ^= (value >> shift) & 0xffu;
            hash *= 1099511628211ULL;
        }
    };
    for (unsigned y = 0; y != WORLD_SECTOR_SIZE; ++y) {
        for (unsigned x = 0; x != WORLD_SECTOR_SIZE; ++x) {
            auto const& tile = block(x, y);
            mix(tile.foreground);
            mix(tile.background);
            mix(tile.foregroundHueShift);
            mix(tile.backgroundHueShift);
            mix(tile.foregroundMod);
            mix(tile.backgroundMod);
            mix(tile.foregroundModHueShift);
            mix(tile.backgroundModHueShift);
            mix(tile.foregroundColorVariant);
            mix(tile.backgroundColorVariant);
            mix(static_cast<std::uint64_t>(tile.dungeonId));
            mix(static_cast<std::uint64_t>(tile.blockBiomeIndex));
            mix(static_cast<std::uint64_t>(tile.environmentBiomeIndex));
            mix(tile.biomeTransition ? 1u : 0u);
            mix(static_cast<std::uint64_t>(std::to_underlying(tile.collision)));
            mix(tile.liquid.liquid);
            mix(std::bit_cast<std::uint32_t>(tile.liquid.level));
            mix(tile.liquid.source ? 1u : 0u);
            mix(tile.rootSource ? 1u : 0u);
            if (tile.rootSource) {
                mix(static_cast<std::uint64_t>((*tile.rootSource)[0]));
                mix(static_cast<std::uint64_t>((*tile.rootSource)[1]));
            }
        }
    }
    return hash;
}

void benchmark_generate_sector(benchmark::State& state, BenchmarkSession& session) {
    state.SetLabel("real WorldStorage activate_sector; fresh deterministic WorldServer per "
                   "iteration; world setup and close untimed");
    state.counters["sector_tiles"] = WORLD_SECTOR_SIZE * WORLD_SECTOR_SIZE;
    std::optional<std::uint64_t> expected;
    std::string error;
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto file = File::ephemeral_file(session.root.random());
        if (!file) {
            error = file.error().what();
            state.ResumeTiming();
            break;
        }
        auto world = create_world(session.root, std::move(*file));
        if (!world) {
            error = world.error().what();
            state.ResumeTiming();
            break;
        }
        auto& storage = WorldServerTestAccess::world_storage(**world);
        auto target = far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
        if (!target) {
            error = "No ungenerated sector available in deterministic benchmark world";
            state.ResumeTiming();
            (void)(*world)->close();
            break;
        }
        state.ResumeTiming();
        auto activated = storage.activate_sector(*target);
        benchmark::DoNotOptimize(activated.has_value());
        state.PauseTiming();
        if (!activated) {
            error = activated.error().what();
        } else if (!storage.sector_active(*target)) {
            error = "Generated benchmark sector is not active";
        } else if (auto level = storage.sector_generation_level(*target);
                   !level || *level != SectorGenerationLevel::Complete) {
            error = "Generated benchmark sector did not reach Complete";
        } else if (auto digest = sector_digest(storage, *target); !digest) {
            error = digest.error().what();
        } else if (!expected) {
            expected = *digest;
        } else if (*expected != *digest) {
            error = "Sequential deterministic sector generation digest changed";
        }
        if (auto closed = (*world)->close(); !closed && error.empty())
            error = closed.error().what();
        state.ResumeTiming();
        if (!error.empty())
            break;
    }
    if (!error.empty()) {
        session.fail(state, error);
        return;
    }
    state.SetItemsProcessed(state.iterations());
}

void benchmark_load_saved_sector(benchmark::State& state, BenchmarkSession& session) {
    state.SetLabel("real saved WorldServer reopened per iteration; WorldStorage load_sector timed; "
                   "world open/close and validation untimed");
    state.counters["sector_tiles"] = WORLD_SECTOR_SIZE * WORLD_SECTOR_SIZE;
    auto directory = File::temporary_directory(session.root.random());
    if (!directory) {
        session.fail(state, directory.error());
        return;
    }
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    auto path = File::relative_to(*directory, "world");
    auto file = File::create_new_read_write(path);
    if (!file) {
        session.fail(state, file.error());
        return;
    }
    auto worldResult = create_world(session.root, std::move(*file));
    if (!worldResult) {
        session.fail(state, worldResult.error());
        return;
    }
    auto prepared = std::move(*worldResult);
    auto preparedClose = make_scope_exit([&] {
        if (prepared)
            (void)prepared->close();
    });
    auto& storage = WorldServerTestAccess::world_storage(*prepared);
    auto target = far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
    if (!target) {
        session.fail(state, "No fresh sector available for saved load benchmark");
        return;
    }
    auto activated = storage.activate_sector(*target);
    if (!activated) {
        session.fail(state, activated.error());
        return;
    }
    auto expected = sector_digest(storage, *target);
    if (!expected) {
        session.fail(state, expected.error());
        return;
    }
    if (auto closed = prepared->close(); !closed) {
        session.fail(state, closed.error());
        return;
    }
    prepared.reset();

    std::string error;
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto device = File::open(path, IOMode::ReadWrite);
        if (!device) {
            error = device.error().what();
            state.ResumeTiming();
            break;
        }
        auto opened = WorldServer::create(session.root, std::move(*device));
        if (!opened) {
            error = opened.error().what();
            state.ResumeTiming();
            break;
        }
        auto current = *opened;
        auto& currentStorage = WorldServerTestAccess::world_storage(*current);
        state.ResumeTiming();
        auto loaded = currentStorage.load_sector(*target);
        benchmark::DoNotOptimize(loaded.has_value());
        state.PauseTiming();
        if (!loaded) {
            error = loaded.error().what();
        } else if (!currentStorage.tile_array()->is_sector_loaded(*target)) {
            error = "Loaded benchmark sector has no resident tile array";
        } else if (currentStorage.sector_load_level(*target) != SectorLoadLevel::Loaded) {
            error = "Loaded benchmark sector did not reach Loaded level";
        } else if (!currentStorage.sector_active(*target)) {
            error = "Loaded benchmark sector is not active";
        } else if (auto digest = sector_digest(currentStorage, *target); !digest) {
            error = digest.error().what();
        } else if (*digest != *expected) {
            error = "Reopened benchmark sector tiles differ from saved generation";
        }
        if (auto closed = current->close(); !closed && error.empty())
            error = closed.error().what();
        state.ResumeTiming();
        if (!error.empty())
            break;
    }
    if (!error.empty()) {
        session.fail(state, error);
        return;
    }
    state.SetItemsProcessed(state.iterations());
}

void benchmark_save_changed_sector(benchmark::State& state, BenchmarkSession& session) {
    state.SetLabel("real WorldServer sync() with metadata and loaded sector commit; tile edit and "
                   "reopen validation untimed");
    state.counters["sector_tiles"] = WORLD_SECTOR_SIZE * WORLD_SECTOR_SIZE;
    auto directory = File::temporary_directory(session.root.random());
    if (!directory) {
        session.fail(state, directory.error());
        return;
    }
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    auto path = File::relative_to(*directory, "world");
    auto file = File::create_new_read_write(path);
    if (!file) {
        session.fail(state, file.error());
        return;
    }
    auto worldResult = create_world(session.root, std::move(*file));
    if (!worldResult) {
        session.fail(state, worldResult.error());
        return;
    }
    auto world = std::move(*worldResult);
    auto worldClose = make_scope_exit([&] {
        if (world)
            (void)world->close();
    });
    auto& storage = WorldServerTestAccess::world_storage(*world);
    auto target = far_fresh_sector(storage, storage.tile_array()->loaded_sectors());
    if (!target) {
        session.fail(state, "No fresh sector available for save benchmark");
        return;
    }
    if (auto activated = storage.activate_sector(*target); !activated) {
        session.fail(state, activated.error());
        return;
    }
    if (auto unloaded = storage.unload_all(true); !unloaded) {
        session.fail(state, unloaded.error());
        return;
    }
    if (auto loaded = storage.load_sector(*target); !loaded) {
        session.fail(state, loaded.error());
        return;
    }
    auto probe = sector_center(*target);
    auto initial = world->modify_server_tile(probe, false);
    if (!initial) {
        session.fail(state, initial.error());
        return;
    }
    if (!*initial) {
        session.fail(state, "Save benchmark probe tile is not loaded");
        return;
    }
    (*initial)->get().foregroundHueShift = 0;
    if (auto synced = world->sync(); !synced) {
        session.fail(state, synced.error());
        return;
    }

    std::string error;
    bool toggle = false;
    unsigned expectedHue = 0;
    for (auto _ : state) {
        state.PauseTiming();
        auto edited = world->modify_server_tile(probe, false);
        if (!edited) {
            error = edited.error().what();
            state.ResumeTiming();
            break;
        }
        if (!*edited) {
            error = "Save benchmark probe tile became unloaded";
            state.ResumeTiming();
            break;
        }
        toggle = !toggle;
        expectedHue = toggle ? 1u : 0u;
        (*edited)->get().foregroundHueShift = static_cast<MaterialHue>(expectedHue);
        state.ResumeTiming();
        auto synced = world->sync();
        benchmark::DoNotOptimize(synced.has_value());
        if (!synced) {
            error = synced.error().what();
            break;
        }
    }

    state.PauseTiming();
    if (error.empty()) {
        if (auto closed = world->close(); !closed) {
            error = closed.error().what();
        } else {
            world.reset();
            if (auto device = File::open(path, IOMode::ReadWrite); !device) {
                error = device.error().what();
            } else {
                auto reopened = WorldServer::create(session.root, std::move(*device));
                if (!reopened) {
                    error = reopened.error().what();
                } else {
                    auto current = *reopened;
                    auto reopenedClose = make_scope_exit([&] { (void)current->close(); });
                    auto& restored = WorldServerTestAccess::world_storage(*current);
                    if (auto unloaded = restored.unload_all(true); !unloaded) {
                        error = unloaded.error().what();
                    } else if (auto loaded = restored.load_sector(*target); !loaded) {
                        error = loaded.error().what();
                    } else if (restored.tile_array()->tile(probe).foregroundHueShift !=
                               static_cast<MaterialHue>(expectedHue)) {
                        error = "Saved benchmark tile hue did not persist through sync and reopen";
                    }
                }
            }
        }
    }
    state.ResumeTiming();
    if (!error.empty()) {
        session.fail(state, error);
        return;
    }
    state.SetItemsProcessed(state.iterations());
}

}  // namespace world_storage_benchmarks

std::expected<void, StarException> require_private_storage(String const& storage) {
    // A benchmark bootconfig must point at private storage, never a save tree.
    for (std::string_view name : {"player", "universe"}) {
        auto exists = File::exists(File::relative_to(storage, name));
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists)
            return std::unexpected(StarException("Game benchmarks require private bootconfig "
                                                 "storage without player/universe directories"));
    }
    return {};
}

struct ObjectFixture {
    std::shared_ptr<ObjectDatabase> database;
    std::vector<String> names;
    std::vector<std::shared_ptr<ObjectConfig>> configs;
    std::string label;
};

std::expected<ObjectFixture, StarException> prepare_objects(Root& root) {
    auto database = root.content().construct<ObjectDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto catalogNames = (*database)->all_objects();
    std::vector<String> names(catalogNames.begin(), catalogNames.end());
    std::ranges::sort(names);
    if (names.empty())
        return std::unexpected(StarException("Real asset object catalog is empty"));
    ObjectFixture fixture{std::move(*database), {}, {}, {}};
    std::array<std::size_t, 2> selected{};
    for (auto const& name : names) {
        auto config = fixture.database->get_config(name);
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (!*config || (*config)->name != name || (*config)->path.empty() ||
            (*config)->orientations.empty())
            return std::unexpected(
                StarException("Real object config failed identity/orientation validation"));
        bool scripted = !(*config)->scripts.empty() || !(*config)->animationScripts.empty();
        if (selected[scripted] == 4)
            continue;
        ++selected[scripted];
        auto jsonName = (*config)->config.get<String>("objectName");
        if (!jsonName)
            return std::unexpected(std::move(jsonName.error()));
        if (*jsonName != name)
            return std::unexpected(
                StarException("Object config JSON disagrees with catalog identity"));
        auto cached = fixture.database->get_config(name);
        if (!cached)
            return std::unexpected(std::move(cached.error()));
        if (cached->get() != config->get())
            return std::unexpected(
                StarException("Object catalog did not retain the warmed config"));
        fixture.names.push_back(name);
        fixture.configs.push_back(std::move(*config));
        if (!fixture.label.empty())
            fixture.label += ",";
        fixture.label += name.utf8();
        if (selected[0] == 4 && selected[1] == 4)
            break;
    }
    fixture.label += std::format("; plain={} scripted={}", selected[0], selected[1]);
    return fixture;
}

void object_cold_parse(benchmark::State& state, BenchmarkSession& session) {
    // Validation warms the shared Assets JSON/image caches. Each measured batch
    // has a fresh ObjectDatabase config cache, not cold disk or cold Assets.
    auto fixture = prepare_objects(session.root);
    if (!fixture) {
        session.fail(state, fixture.error());
        return;
    }
    state.SetLabel(fixture->label);
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto database = session.root.content().construct<ObjectDatabase>();
        if (!database) {
            session.fail(state, database.error());
            break;
        }
        state.ResumeTiming();
        bool parsed = true;
        for (auto const& name : fixture->names) {
            auto config = (*database)->get_config(name);
            if (!config) {
                session.fail(state, config.error());
                parsed = false;
                break;
            }
            benchmark::DoNotOptimize(config->get());
        }
        if (!parsed)
            break;
        state.PauseTiming();
        database->reset();
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(fixture->names.size()));
}

void object_warm_lookup(benchmark::State& state, BenchmarkSession& session) {
    auto fixture = prepare_objects(session.root);
    if (!fixture) {
        session.fail(state, fixture.error());
        return;
    }
    state.SetLabel(fixture->label);
    for (auto _ : state) {
        (void)_;
        for (auto const& name : fixture->names) {
            auto config = fixture->database->get_config(name);
            if (!config) {
                session.fail(state, config.error());
                return;
            }
            benchmark::DoNotOptimize(config->get());
        }
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(fixture->names.size()));
}

// Count logical occurrences and container slots, not RSS or allocator bytes.
struct JsonLayout {
    std::size_t nodes = 0, objects = 0, smallObjects = 0, members = 0, smallMembers = 0;
    std::size_t arrays = 0, elements = 0, slots = 0, strings = 0, shortStrings = 0;

    void observe(Json const& value) {
        ++nodes;
        if (value.type() == Json::Type::Object) {
            auto const& object = value.object_ref()->get();
            ++objects;
            smallObjects += object.size() <= 8;
            members += object.size();
            if (object.size() <= 8)
                smallMembers += object.size();
            for (auto const& entry : object)
                observe(entry.second);
        } else if (value.type() == Json::Type::Array) {
            auto const& array = value.array_ref()->get();
            ++arrays;
            elements += array.size();
            slots += array.capacity();
            for (auto const& element : array)
                observe(element);
        } else if (value.type() == Json::Type::String) {
            ++strings;
            shortStrings += value.string_ref()->get().utf8_size() <= std::string().capacity();
        }
    }
};

// Keep raw inputs resident. No asset patches, file reads or factory work in
// the timed loop; the separate catalog benchmark covers the effective configs.
void projectile_json_parse(benchmark::State& state, BenchmarkSession& session) {
    auto assets = session.root.assets();
    if (!assets) {
        session.fail(state, assets.error());
        return;
    }
    auto files = (*assets)->scan_extension("projectile");
    if (!files) {
        session.fail(state, files.error());
        return;
    }
    std::vector<String> inputs;
    inputs.reserve(files->get().size());
    for (auto const& file : files->get())
        inputs.emplace_back(file.string());
    if (inputs.empty()) {
        session.fail(state, "Empty projectile corpus");
        return;
    }
    std::ranges::sort(inputs);
    JsonLayout layout;
    std::uint64_t fingerprint = 14695981039346656037ull;
    std::int64_t bytes = 0;
    for (auto& input : inputs) {
        auto raw = (*assets)->bytes(input);
        if (!raw) {
            session.fail(state, raw.error());
            return;
        }
        auto data = (*raw)->span();
        input = String(std::string_view(data.data(), data.size()));
        bytes += data.size();
        auto parsed = Json::parse_json(input);
        if (!parsed) {
            session.fail(state, parsed.error());
            return;
        }
        auto name = parsed->get<String>("projectileName");
        if (!name) {
            session.fail(state, name.error());
            return;
        }
        auto text = parsed->repr(0, true);
        if (!text) {
            session.fail(state, text.error());
            return;
        }
        for (auto const& str : {std::cref(input), std::cref(*text)})
            for (unsigned char byte : str.get().utf8())
                fingerprint = (fingerprint ^ byte) * 1099511628211ull;
        layout.observe(*parsed);
    }
    state.SetLabel(std::format("input+output-fnv1a={:016x}; files={}; bytes={}", fingerprint,
                               inputs.size(), bytes));
    for (auto _ : state) {
        (void)_;
        for (auto const& input : inputs) {
            auto value = Json::parse_json(input);
            if (!value) {
                session.fail(state, value.error());
                return;
            }
            benchmark::DoNotOptimize(*value);
        }
    }
    state.SetBytesProcessed(state.iterations() * bytes);
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(inputs.size()));
    state.counters["nodes"] = layout.nodes;
    state.counters["objects"] = layout.objects;
    state.counters["objects_le8"] = layout.smallObjects;
    state.counters["members"] = layout.members;
    state.counters["members_in_small_objects"] = layout.smallMembers;
    state.counters["arrays"] = layout.arrays;
    state.counters["elements"] = layout.elements;
    state.counters["slots"] = layout.slots;
    state.counters["strings"] = layout.strings;
    state.counters["short_strings"] = layout.shortStrings;
    state.counters["short_bytes"] = std::string().capacity();
    state.counters["node_bytes"] = sizeof(Json);
    using InlineVariant =
        std::variant<std::monostate, double, bool, std::int64_t, String,
                     std::shared_ptr<JsonArray const>, std::shared_ptr<JsonObject const>>;
    state.counters["inline_variant_bytes"] = sizeof(InlineVariant);
}

void projectile_cold_catalog_parse(benchmark::State& state, BenchmarkSession& session) {
    // readConfig is private and construction eagerly parses the entire catalog.
    // Measure the honest public factory, not projectileConfig's cached JSON copy.
    auto reference = session.root.content().construct<ProjectileDatabase>();
    if (!reference) {
        session.fail(state, reference.error());
        return;
    }
    auto names = (*reference)->all_projectile_types();
    std::ranges::sort(names);
    if (names.empty()) {
        session.fail(state, "Real asset projectile catalog is empty");
        return;
    }
    auto assets = session.root.assets();
    if (!assets) {
        session.fail(state, assets.error());
        return;
    }
    auto files = (*assets)->scan_extension("projectile");
    if (!files) {
        session.fail(state, files.error());
        return;
    }
    if (files->get().size() != names.size()) {
        session.fail(state, "Projectile factory skipped or duplicated a real asset input");
        return;
    }
    for (auto const& file : files->get()) {
        auto input = (*assets)->json(file.string());
        if (!input) {
            session.fail(state, input.error());
            return;
        }
        auto name = input->get<String>("projectileName");
        if (!name) {
            session.fail(state, name.error());
            return;
        }
        auto parsed = (*reference)->projectile_config(*name);
        if (!parsed) {
            session.fail(state, parsed.error());
            return;
        }
        if (*parsed != *input) {
            session.fail(state, "Projectile factory changed or discarded a real asset input");
            return;
        }
    }
    state.SetLabel("entire catalog; warm Assets JSON cache");
    for (auto _ : state) {
        (void)_;
        auto database = session.root.content().construct<ProjectileDatabase>();
        if (!database) {
            session.fail(state, database.error());
            break;
        }
        benchmark::DoNotOptimize(database->get());
        state.PauseTiming();
        auto actualNames = (*database)->all_projectile_types();
        std::ranges::sort(actualNames);
        if (actualNames != names) {
            session.fail(state, "Fresh projectile catalog changed during benchmark");
            break;
        }
        database->reset();
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(names.size()));
}

std::expected<String, StarException> choose_world_key(Json const& config, String const& group,
                                                      String const& preferred) {
    auto entries = config.get<JsonObject>(group);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    auto keys = entries->keys();
    if (keys.empty())
        return std::unexpected(StarException("Real terrestrial world catalog is empty"));
    std::ranges::sort(keys);
    for (auto const& key : keys) {
        if (key == preferred)
            return key;
    }
    return keys[0];
}

void world_layout_to_json(benchmark::State& state, BenchmarkSession& session) {
    auto assets = session.root.assets();
    if (!assets) {
        session.fail(state, assets.error());
        return;
    }
    auto catalog = (*assets)->json("/terrestrial_worlds.config");
    if (!catalog) {
        session.fail(state, catalog.error());
        return;
    }
    auto type = choose_world_key(*catalog, "planetTypes", "garden");
    auto size = choose_world_key(*catalog, "planetSizes", "small");
    if (!type || !size) {
        session.fail(state, !type ? type.error() : size.error());
        return;
    }
    constexpr std::uint64_t SEED = 0x4f534242454e4348ULL;
    auto parameters = generate_terrestrial_world_parameters(session.root, *type, *size, SEED);
    if (!parameters) {
        session.fail(state, parameters.error());
        return;
    }
    // Generate only an in-memory layout. No WorldServer, save file or universe
    // is opened, and generation/round-trip checks are outside the timed loop.
    auto layout = WorldLayout::build_terrestrial_layout(session.root, **parameters, SEED);
    if (!layout) {
        session.fail(state, layout.error());
        return;
    }
    auto reference = layout->to_json();
    if (!reference) {
        session.fail(state, reference.error());
        return;
    }
    auto loaded = WorldLayout::create(session.root, *reference);
    if (!loaded) {
        session.fail(state, loaded.error());
        return;
    }
    auto roundTrip = (*loaded)->to_json();
    if (!roundTrip) {
        session.fail(state, roundTrip.error());
        return;
    }
    // Biomes contain unordered spawn/plant sets; their serialized array order
    // need not survive loading. Compare geometry, indices and noise, not that
    // incidental set iteration order. create() above validates biome payloads.
    for (std::string_view field : {"worldSize", "terrainSelectors", "layers", "regionBlending",
                                   "blockNoise", "blendNoise", "playerStartSearchRegions"}) {
        auto original = reference->get(field);
        auto restored = roundTrip->get(field);
        if (!original || !restored || *original != *restored) {
            session.fail(state, "WorldLayout geometry/selectors/noise changed after loading");
            return;
        }
    }
    state.SetLabel(
        Star::format("{}/{}; seed={}; toJson only, no text encoding", *type, *size, SEED));
    for (auto _ : state) {
        (void)_;
        auto stored = layout->to_json();
        if (!stored) {
            session.fail(state, stored.error());
            break;
        }
        benchmark::DoNotOptimize(*stored);
    }
    state.SetItemsProcessed(state.iterations());
}

String nested_profile_program() {
    std::string source;
    for (unsigned branch = 0; branch != 8; ++branch) {
        for (unsigned leaf = 0; leaf != 8; ++leaf) {
            source += std::format("function leaf_{}_{}()\n  local sum = 0\n  for i = 1, 128 do sum "
                                  "= sum + i end\n  return sum\nend\n",
                                  branch, leaf);
        }
        source += std::format("function branch_{}()\n  local sum = 0\n", branch);
        for (unsigned leaf = 0; leaf != 8; ++leaf)
            source += std::format("  sum = sum + leaf_{}_{}()\n", branch, leaf);
        source += "  return sum\nend\n";
    }
    source += "function benchmarkEntry()\n  local sum = 0\n";
    for (unsigned branch = 0; branch != 8; ++branch)
        source += std::format("  sum = sum + branch_{}()\n", branch);
    source += "  return sum\nend\n";
    return String(std::move(source));
}

std::expected<std::shared_ptr<LuaRoot>, StarException> prepare_profile(Root& root,
                                                                       String const& program) {
    auto lua = LuaRoot::create(root);
    if (!lua)
        return std::unexpected(std::move(lua.error()));
    auto& engine = (*lua)->lua_engine();
    engine.set_profiling_enabled(true);
    engine.set_instruction_measure_interval(100);
    auto executed = [&]() -> std::expected<void, StarException> {
        auto context = (*lua)->create_context();
        if (!context)
            return std::unexpected(std::move(context.error()));
        if (auto loaded = context->load(program, "game_benchmarks_nested_profile"); !loaded)
            return std::unexpected(std::move(loaded.error()));
        auto result = context->eval<int>("benchmarkEntry()");
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result != 64 * (128 * 129 / 2))
            return std::unexpected(
                StarException("Nested profile Lua computation returned incorrect result"));
        return {};
    }();
    if (!executed) {
        // Finish partial engines explicitly too; the caller cleans any output.
        if (auto stopped = (*lua)->shutdown(); !stopped)
            return std::unexpected(std::move(stopped.error()));
        return std::unexpected(std::move(executed.error()));
    }
    return std::move(*lua);
}

struct ProfileShape {
    std::size_t nodes = 0;
    std::size_t depth = 0;
    std::array<bool, 64> leaves{};
};

std::expected<void, StarException> inspect_profile(Json const& entries, std::size_t depth,
                                                   ProfileShape& shape) {
    auto array = entries.iterate_array();
    if (!array)
        return std::unexpected(std::move(array.error()));
    for (auto const& entry : *array) {
        auto name = entry.get<String>("function");
        auto source = entry.get<String>("source");
        auto self = entry.get<std::int64_t>("self");
        auto total = entry.get<std::int64_t>("total");
        auto calls = entry.get("calls");
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (!source)
            return std::unexpected(std::move(source.error()));
        if (!self)
            return std::unexpected(std::move(self.error()));
        if (!total)
            return std::unexpected(std::move(total.error()));
        if (!calls)
            return std::unexpected(std::move(calls.error()));
        if (source->empty() || *self < 0 || *total < *self)
            return std::unexpected(
                StarException("Lua profile contains invalid timing/source data"));
        ++shape.nodes;
        shape.depth = std::max(shape.depth, depth);
        for (unsigned branch = 0; branch != 8; ++branch) {
            for (unsigned leaf = 0; leaf != 8; ++leaf) {
                if (*name == Star::format("leaf_{}_{}", branch, leaf))
                    shape.leaves[branch * 8 + leaf] = true;
            }
        }
        if (auto inspected = inspect_profile(*calls, depth + 1, shape); !inspected)
            return std::unexpected(std::move(inspected.error()));
    }
    return {};
}

std::expected<void, StarException> require_empty_profile_directory(String const& directory) {
    auto link = File::is_symlink(directory);
    if (!link)
        return std::unexpected(std::move(link.error()));
    if (*link)
        return std::unexpected(
            StarException("Benchmark Lua profile directory must not be a symlink"));
    auto exists = File::exists(directory);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (!*exists) {
        if (auto made = File::create_directory(directory); !made)
            return std::unexpected(std::move(made.error()));
    }
    auto entries = File::directory_entries(directory);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    if (!entries->empty())
        return std::unexpected(StarException("Lua export benchmark requires an empty storage/lua "
                                             "directory in private bootconfig storage"));
    return {};
}

std::expected<void, StarException> consume_profiles(String const& directory, bool validate) {
    auto entries = File::directory_entries(directory);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    std::optional<StarException> error;
    std::size_t profiles = 0;
    for (auto const& [name, isDirectory] : *entries) {
        // The directory was empty before this owned run. Never recurse or delete
        // unrelated files, even if another process unexpectedly writes here.
        if (isDirectory || !name.ends_with(".luaprofile")) {
            if (!error)
                error = StarException("Unexpected entry in private benchmark Lua directory");
            continue;
        }
        ++profiles;
        auto path = File::relative_to(directory, name);
        if (validate) {
            auto checked = [&]() -> std::expected<void, StarException> {
                auto text = File::read_file_string(path);
                if (!text)
                    return std::unexpected(std::move(text.error()));
                auto json = Json::parse_json(*text);
                if (!json)
                    return std::unexpected(std::move(json.error()));
                ProfileShape shape;
                if (auto inspected = inspect_profile(*json, 1, shape); !inspected)
                    return std::unexpected(std::move(inspected.error()));
                if (shape.depth < 3 || shape.nodes < 73 ||
                    !std::ranges::all_of(shape.leaves, [](bool present) { return present; }))
                    return std::unexpected(StarException(
                        "LuaRoot did not export the expected complete nested profile"));
                benchmark::DoNotOptimize(shape.nodes);
                return {};
            }();
            if (!checked && !error)
                error = std::move(checked.error());
        }
        // Cleanup is outside timing and still runs when validation fails.
        if (auto removed = File::remove(path); !removed && !error)
            error = std::move(removed.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    if (validate && profiles != 1)
        return std::unexpected(
            StarException("LuaRoot shutdown must export exactly one profile per iteration"));
    return {};
}

void lua_nested_profile_export(benchmark::State& state, BenchmarkSession& session) {
    auto directory = session.root.to_storage_path("lua");
    if (auto empty = require_empty_profile_directory(directory); !empty) {
        session.fail(state, empty.error());
        return;
    }
    auto program = nested_profile_program();
    auto validate = [&]() -> std::expected<void, StarException> {
        auto lua = prepare_profile(session.root, program);
        if (!lua)
            return std::unexpected(std::move(lua.error()));
        return (*lua)->shutdown();
    }();
    auto consumed = consume_profiles(directory, static_cast<bool>(validate));
    if (!validate || !consumed) {
        session.fail(state, !validate ? validate.error() : consumed.error());
        return;
    }
    state.SetLabel(
        "64 leaves / 8 branches; shutdown + nested JSON + file export; Lua/setup/cleanup untimed");
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        auto lua = prepare_profile(session.root, program);
        if (!lua) {
            session.fail(state, lua.error());
            if (auto cleaned = consume_profiles(directory, false); !cleaned)
                session.fail(state, cleaned.error());
            break;
        }
        state.ResumeTiming();
        auto stopped = (*lua)->shutdown();
        benchmark::DoNotOptimize(stopped.has_value());
        state.PauseTiming();
        lua->reset();
        auto exported = consume_profiles(directory, static_cast<bool>(stopped));
        if (!stopped || !exported) {
            session.fail(state, !stopped ? stopped.error() : exported.error());
            break;
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}

enum class CollectionProbe { Generic, Item, Cold, Duplicate };

void benchmark_collection(benchmark::State& state, BenchmarkSession& session,
                          CollectionProbe probe) {
    auto directory = File::temporary_directory(session.root.random());
    if (!directory)
        return session.fail(state, directory.error());
    auto cleanup = make_scope_exit([&] {
        if (auto removed = File::remove_all(*directory); !removed)
            session.fail(state, removed.error());
    });
    auto put = [&](String const& file, String const& text) {
        return File::write_file(text, File::relative_to(*directory, file));
    };
    auto settings = session.root.settings();
    settings.assetSources.push_back(*directory);
    String group = probe == CollectionProbe::Item || probe == CollectionProbe::Cold
                       ? String("benchitems")
                       : String("benchgeneric");
    JsonObject entries;
    for (unsigned i = 0; i != 128; ++i)
        entries.emplace(Star::format("entry{}", i), JsonObject{{"item", "collectionprobeitem"},
                                                               {"title", "Probe"},
                                                               {"order", i}});
    auto text = Json(JsonObject{{"name", group},
                                {"type", group == "benchitems" ? Json("item") : Json("generic")},
                                {"collectables", std::move(entries)}})
                    .repr();
    if (!text)
        return session.fail(state, text.error());
    if (auto saved = put("probe.collection", *text); !saved)
        return session.fail(state, saved.error());
    if (auto saved = put(
            "probe.item",
            R"({"itemName":"collectionprobeitem","shortdescription":"Probe","rarity":"Common","inventoryIcon":"/assetmissing.png","builder":"/collectionprobe.lua"})");
        !saved)
        return session.fail(state, saved.error());
    if (auto saved = put("collectionprobe.lua",
                         "function build(d,c,p) c.shortdescription='Built probe'; return c,p end");
        !saved)
        return session.fail(state, saved.error());
    auto root = Root::create(std::move(settings));
    if (!root)
        return session.fail(state, root.error());
    auto db = (*root)->content().get<CollectionDatabase>();
    if (!db)
        return session.fail(state, db.error());
    if (probe == CollectionProbe::Duplicate) {
        auto factory = (*root)->content().get<PlayerFactory>();
        if (!factory)
            return session.fail(state, factory.error());
        auto player = (*factory)->create();
        if (!player)
            return session.fail(state, player.error());
        String id = "entry0";
        auto added = (*player)->add_collectable(group, id);
        if (!added || !*added)
            return session.fail(state, "Initial unlock failed");
        for (auto _ : state) {
            auto duplicate = (*player)->add_collectable(group, id);
            if (!duplicate || *duplicate)
                return session.fail(state, "Duplicate unlock changed progress");
            benchmark::DoNotOptimize(*duplicate);
        }
    } else if (probe == CollectionProbe::Cold) {
        auto items = (*root)->content().get<ItemDatabase>();
        if (!items)
            return session.fail(state, items.error());
        for (auto _ : state) {
            auto entry = (*db)->collectable(group, "entry0");
            if (!entry || entry->title != "Built probe")
                return session.fail(state, "Cold item resolution failed");
            benchmark::DoNotOptimize(*entry);
        }
    } else {
        auto warm = (*db)->collectables(group);
        if (!warm || warm->size() != 128)
            return session.fail(state, "Incomplete collection fixture");
        for (auto _ : state) {
            auto list = (*db)->collectables(group);
            if (!list)
                return session.fail(state, list.error());
            benchmark::DoNotOptimize(*list);
        }
    }
}

enum class CodexProbe { StablePoll, AllRead, ChangedOrder };

void benchmark_player_codexes(benchmark::State& state, BenchmarkSession& session,
                              CodexProbe probe) {
    auto catalog = session.root.content().get<CodexDatabase>();
    if (!catalog)
        return session.fail(state, catalog.error());
    auto ids = (*catalog)->entries().keys();
    std::ranges::sort(ids);
    if (ids.empty())
        return session.fail(state, "Empty codex benchmark catalog");
    auto factory = session.root.content().get<PlayerFactory>();
    if (!factory)
        return session.fail(state, factory.error());
    auto player = (*factory)->create();
    if (!player)
        return session.fail(state, player.error());
    auto library = (*player)->codexes();
    std::uint64_t fixture = 14695981039346656037ULL;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        auto const& id = ids[i];
        bool read = probe == CodexProbe::AllRead || i % 2 != 0;
        auto learned = library->learn(id, read);
        if (!learned)
            return session.fail(state, learned.error());
        if (*learned == CodexLearnResult::NotFound)
            return session.fail(state, "Catalog codex was not found");
        if (*learned == CodexLearnResult::AlreadyKnown)
            (void)library->set_read(id, read);
        for (unsigned char byte : id.utf8())
            fixture = (fixture ^ byte) * 1099511628211ULL;
        fixture = (fixture ^ (256u + read)) * 1099511628211ULL;
    }
    auto const& initial = library->entries();
    if (initial.size() != ids.size())
        return session.fail(state, "Incomplete player codex fixture");
    state.SetLabel(std::to_string(fixture));
    state.counters["codices"] = static_cast<double>(ids.size());
    if (probe == CodexProbe::StablePoll) {
        // Time the pane's poll across the actual native/Lua boundary, not widget work.
        auto lua = LuaRoot::create(session.root);
        if (!lua)
            return session.fail(state, lua.error());
        auto context = (*lua)->create_context();
        if (!context)
            return session.fail(state, context.error());
        auto callbacks = lua_bindings::make_player_callbacks(session.root, **player);
        if (!callbacks)
            return session.fail(state, callbacks.error());
        auto installed = context->set_callbacks("player", *callbacks);
        if (!installed)
            return session.fail(state, installed.error());
        auto poll = context->get_path<LuaFunction>("player.codexRevision");
        if (!poll)
            return session.fail(state, poll.error());
        for (auto _ : state) {
            auto result = poll->invoke<LuaValue>();
            if (!result)
                return session.fail(state, result.error());
            benchmark::DoNotOptimize(*result);
        }
    } else if (probe == CodexProbe::AllRead) {
        for (auto _ : state) {
            auto unread = library->first_unread();
            if (unread)
                return session.fail(state, "All-read library reported an unread codex");
            benchmark::DoNotOptimize(unread);
        }
    } else {
        // Alternate real state transitions; include sorted list retrieval, not Lua rendering.
        bool read = false;
        for (auto _ : state) {
            read = !read;
            if (!library->set_read(ids.front(), read))
                return session.fail(state, "Expected a codex read-state transition");
            auto const& ordered = library->entries();
            benchmark::DoNotOptimize(ordered);
        }
    }
}

void benchmark_cold_codex_items(benchmark::State& state, BenchmarkSession& session) {
    // One fresh Root per repetition; asset source indexing and object database setup are untimed.
    // ItemDatabase construction includes normal items, recipes and blueprints, not just codex items.
    auto root = Root::create(session.root.settings());
    if (!root)
        return session.fail(state, root.error());
    auto objects = (*root)->content().get<ObjectDatabase>();
    if (!objects)
        return session.fail(state, objects.error());
    for (auto _ : state) {
        auto catalog = (*root)->content().get<CodexDatabase>();
        if (!catalog)
            return session.fail(state, catalog.error());
        auto items = (*root)->content().get<ItemDatabase>();
        if (!items)
            return session.fail(state, items.error());
        benchmark::DoNotOptimize(*items);
    }
    auto catalog = (*root)->content().get<CodexDatabase>();
    if (!catalog)
        return session.fail(state, catalog.error());
    auto items = (*root)->content().get<ItemDatabase>();
    if (!items)
        return session.fail(state, items.error());
    auto const& entries = (*catalog)->entries();
    std::size_t generated = 0;
    for (auto const& [id, book] : entries) {
        auto type = (*items)->item_type(Star::format("{}-codex", id));
        if (!type)
            return session.fail(state, type.error());
        generated += *type == ItemType::Codex;
    }
    if (!generated)
        return session.fail(state, "No generated codex items");
    state.counters["codices"] = static_cast<double>(entries.size());
    state.counters["codex_items"] = static_cast<double>(generated);
}

}  // namespace

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    if (!nativeRuntime) {
        if (!Star::print(*stderr, "{}\n", nativeRuntime.error().what()))
            return 1;
        return 1;
    }
    // Recognized Google Benchmark flags are removed first. Remaining -bootconfig
    // and RootLoader flags retain their normal parser and error handling.
    Star::BenchmarkLifetime benchmarkLifetime(argc, argv);
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
    if (!loader) {
        if (!Star::print(*stderr, "{}\n", loader.error().what()))
            return 1;
        return 1;
    }
    auto parsed = loader->command_parse_or_die(Star::native_arguments(argc, argv));
    if (!parsed) {
        if (!Star::print(*stderr, "{}\n", parsed.error().what()))
            return 1;
        return 1;
    }
    auto& settings = parsed->first;
    if (auto storage = require_private_storage(settings.storageDirectory); !storage) {
        if (!Star::print(*stderr, "{}\n", storage.error().what()))
            return 1;
        return 1;
    }
    // Never persist configuration or rotate logs, even if extra RootLoader flags
    // requested them. Writes are owned transient Lua profiles/ephemeral worlds.
    settings.runtimeConfigFile.reset();
    settings.logFile.reset();
    auto root = Root::create(std::move(settings));
    if (!root) {
        if (!Star::print(*stderr, "{}\n", root.error().what()))
            return 1;
        return 1;
    }
    BenchmarkSession session{**root};
    MotionFixture motionFixture;
    MotionFixture presentationFixture;
    MotionFixture largePresentationFixture;
    for (bool native : {false, true})
        benchmark::RegisterBenchmark(native ? "Game/ProjectileTick/Native"
                                            : "Game/ProjectileTick/Callback",
                                     [&, native](benchmark::State& state) {
                                         benchmark_flight(state, session, native);
                                     })
            ->Arg(0)
            ->Arg(8)
            ->Iterations(64);

    MotionFixture luaFixture;
    benchmark::RegisterBenchmark("Game/EntityDiagnostic/Receive", [&](benchmark::State& state) {
        benchmark_entity_diagnostic<DiagnosticWork::Receive>(state, session, motionFixture);
    });
    benchmark::RegisterBenchmark("Game/EntityDiagnostic/Dispatch", [&](benchmark::State& state) {
        benchmark_entity_diagnostic<DiagnosticWork::Dispatch>(state, session, motionFixture);
    });
    benchmark::RegisterBenchmark("Game/EntityDiagnostic/Snapshot", [&](benchmark::State& state) {
        benchmark_entity_diagnostic<DiagnosticWork::Snapshot>(state, session, motionFixture);
    });
    for (bool batch : {false, true})
        benchmark::RegisterBenchmark(batch ? "Game/Lua/BatchPositions" : "Game/Lua/ScalarPositions",
                                     [&, batch](benchmark::State& state) {
                                         benchmark_lua_positions(state, session, luaFixture, batch);
                                     })
            ->Arg(8)
            ->Arg(128)
            ->MinTime(0.05)
            ->UseRealTime();
    for (bool parallel : {false, true})
        benchmark::RegisterBenchmark(parallel ? "Game/Presentation/ChangedSpeed"
                                              : "Game/Presentation/SerialSpeed",
                                     [&, parallel](benchmark::State& state) {
                                         auto& fixture = state.range(1) == 10000
                                                             ? presentationFixture
                                                             : largePresentationFixture;
                                         benchmark_speeds(state, session, fixture, parallel);
                                     })
            ->Args({1, 10000})
            ->Args({100, 10000})
            ->Args({1, 32768})
            ->Iterations(32)
            ->UseRealTime();
    for (auto [name, layout] : {std::pair{"AoS", Layout::AoS},
                                {"SoA", Layout::SoA},
                                {"AoSoA", Layout::AoSoA},
                                {"Chunk", Layout::Chunk}})
        benchmark::RegisterBenchmark(std::format("Game/Motion/{}", name),
                                     [&, layout](benchmark::State& state) {
                                         benchmark_motion(state, session, motionFixture, layout);
                                     })
            ->Arg(100)
            ->Arg(1000)
            ->Arg(10000);
    for (bool tracked : {false, true})
        benchmark::RegisterBenchmark(tracked ? "Game/PresentationIdle/Tracked"
                                             : "Game/PresentationIdle/Untracked",
                                     [&, tracked](benchmark::State& state) {
                                         benchmark_presentation_idle(state, session, tracked);
                                     })
            ->Arg(0)
            ->Arg(1)
            ->Arg(100)
            ->Iterations(128);
    for (bool filtered : {false, true})
        benchmark::RegisterBenchmark(filtered ? "Game/DamageDensity/Filtered"
                                              : "Game/DamageDensity/Exhaustive",
                                     [&, filtered](benchmark::State& state) {
                                         benchmark_damage_density(state, session, filtered);
                                     })
            ->Arg(0)
            ->Arg(1)
            ->Arg(10)
            ->Arg(50)
            ->Iterations(64);
    for (bool filtered : {false, true})
        benchmark::RegisterBenchmark(filtered ? "Game/DamageBattle/Filtered"
                                              : "Game/DamageBattle/Exhaustive",
                                     [&, filtered](benchmark::State& state) {
                                         benchmark_damage_density(state, session, filtered,
                                                                  DamageWorkload::Battle);
                                     })
            ->Arg(10)
            ->Arg(90)
            ->Iterations(64);
    benchmark::RegisterBenchmark("Game/DamageCooldown/Idle",
                                 [&](benchmark::State& state) {
                                     benchmark_damage_density(state, session, true,
                                                              DamageWorkload::Cooldown);
                                 })
        ->Arg(90)
        ->Iterations(512);
    benchmark::RegisterBenchmark("Game/DamageRegion/Churn",
                                 [&](benchmark::State& state) {
                                     benchmark_damage_density(state, session, true,
                                                              DamageWorkload::Churn);
                                 })
        ->Arg(50)
        ->Iterations(64);
    benchmark::RegisterBenchmark("Game/DamageDensity/Paired",
                                 [&](benchmark::State& state) {
                                     benchmark_damage_density(state, session, true,
                                                              DamageWorkload::Paired);
                                 })
        ->Arg(10)
        ->Arg(50)
        ->Iterations(64);
    for (bool force : {false, true})
        benchmark::RegisterBenchmark(force ? "Game/TileFootprint/Rescan"
                                           : "Game/TileFootprint/Tracked",
                                     [&, force](benchmark::State& state) {
                                         benchmark_tile_footprints(state, session, force);
                                     })
            ->Arg(0)
            ->Arg(1)
            ->Iterations(201);
    for (bool indexed : {false, true})
        benchmark::RegisterBenchmark(indexed ? "Game/ActorPerception/Indexed"
                                             : "Game/ActorPerception/Exhaustive",
                                     [&, indexed](benchmark::State& state) {
                                         benchmark_actor_perception(state, session, indexed);
                                     })
            ->Arg(8)
            ->Arg(64)
            ->Iterations(4096);
    for (bool parallel : {false, true})
        benchmark::RegisterBenchmark(parallel ? "Game/SystemWave/Shared" : "Game/SystemWave/Serial",
                                     [&, parallel](benchmark::State& state) {
                                         benchmark_system_wave(state, session, parallel);
                                     })
            ->Arg(2048)
            ->Arg(8192)
            ->Iterations(12)
            ->UseRealTime();
    for (bool indexed : {false, true})
        benchmark::RegisterBenchmark(indexed ? "Game/Activity/Indexed" : "Game/Activity/Exhaustive",
                                     [&, indexed](benchmark::State& state) {
                                         benchmark_activity(state, session, indexed);
                                     })
            ->Args({1024, 0})
            ->Args({1024, 8})
            ->Args({1024, 256});
    for (auto [name, access] : {std::pair{"TreeScan", ComponentAccess::TreeScan},
                                {"DenseScan", ComponentAccess::DenseScan},
                                {"TreeLookup", ComponentAccess::TreeLookup},
                                {"SparseLookup", ComponentAccess::SparseLookup},
                                {"Join", ComponentAccess::Join},
                                {"Churn", ComponentAccess::Churn},
                                {"LiveLookup", ComponentAccess::LiveLookup},
                                {"Registered", ComponentAccess::Registered}})
        benchmark::RegisterBenchmark(std::format("Game/Components/{}", name),
                                     [&, access](benchmark::State& state) {
                                         benchmark_components(state, session, access);
                                     })
            ->Arg(256)
            ->Arg(4096);
    for (auto [name, probe] :
         {std::pair<std::string_view, CollectionProbe>{"GenericBulk128", CollectionProbe::Generic},
          {"ItemBulk128", CollectionProbe::Item},
          {"FirstBuilderItem", CollectionProbe::Cold},
          {"DuplicateUnlock", CollectionProbe::Duplicate}}) {
        auto& registered =
            *benchmark::RegisterBenchmark(std::format("Game/Collection/{}", name),
                                          [&, probe](benchmark::State& state) {
                                              benchmark_collection(state, session, probe);
                                          });
        if (probe == CollectionProbe::Cold)
            registered.Iterations(1);
    }
    benchmark::RegisterBenchmark("Game/Codex/StablePanePoll", [&](benchmark::State& state) {
        benchmark_player_codexes(state, session, CodexProbe::StablePoll);
    });
    benchmark::RegisterBenchmark("Game/Codex/FirstUnreadAllRead", [&](benchmark::State& state) {
        benchmark_player_codexes(state, session, CodexProbe::AllRead);
    });
    benchmark::RegisterBenchmark("Game/Codex/ChangedListOrder", [&](benchmark::State& state) {
        benchmark_player_codexes(state, session, CodexProbe::ChangedOrder);
    });
    benchmark::RegisterBenchmark("Game/Codex/ColdCatalogAndItemDatabase",
                                 [&](benchmark::State& state) {
                                     benchmark_cold_codex_items(state, session);
                                 })
        ->Iterations(1)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    for (bool changed : {false, true}) {
        benchmark::RegisterBenchmark(changed ? "Game/ClientContext/DiffChange4Of128"
                                             : "Game/ClientContext/DiffUnchanged128",
                                     [&, changed](benchmark::State& state) {
                                         WorldChunks previous;
                                         for (unsigned i = 0; i != 128; ++i)
                                             previous[ByteArray::from_string(std::to_string(i))] =
                                                 ByteArray(16384, static_cast<char>(i));
                                         WorldChunks current = previous;
                                         if (changed) {
                                             for (unsigned i = 0; i != 4; ++i)
                                                 current[ByteArray::from_string(
                                                             std::to_string(i * 32))]
                                                     ->span()
                                                     .back() ^= 1;
                                         }
                                         for (auto _ : state) {
                                             auto delta =
                                                 WorldStorage::get_world_chunks_update(previous,
                                                                                       current);
                                             if (delta.size() != (changed ? 4u : 0u))
                                                 return session.fail(state,
                                                                     "Incorrect world chunk delta");
                                             benchmark::DoNotOptimize(delta);
                                         }
                                     });
    }
    for (bool idle : {true, false}) {
        benchmark::
            RegisterBenchmark(idle ? "Game/ClientContext/Idle128Worlds"
                                   : "Game/ClientContext/HasCapability",
                              [&, idle](benchmark::State& state) {
                                  auto const rules = NetCompatibilityRules(15u);
                                  auto server =
                                      ServerClientContext::create(session.root, 1, {}, rules,
                                                                  Uuid::nil(), "benchmark", "human",
                                                                  false, {}, {}, {});
                                  if (!server)
                                      return session.fail(state, server.error());
                                  ShipUpgrades upgrades;
                                  for (unsigned i = 0; i != 16; ++i)
                                      upgrades.capabilities.add(Star::format("capability-{}", i));
                                  upgrades.capabilities.add("teleport");
                                  (*server)->set_ship_upgrades(std::move(upgrades));
                                  if (idle) {
                                      for (unsigned i = 0; i != 128; ++i) {
                                          auto added =
                                              (*server)
                                                  ->custom_world_received(Star::format("world-{}",
                                                                                       i),
                                                                          {});
                                          if (!added)
                                              return session.fail(state, added.error());
                                      }
                                  }
                                  std::shared_ptr<ClientContextUpdatePacket> initial;
                                  auto sent = (*server)->send_update(
                                      [&](std::shared_ptr<ClientContextUpdatePacket> const& packet)
                                          -> std::expected<void, StarException> {
                                          initial = packet;
                                          return {};
                                      });
                                  if (!sent)
                                      return session.fail(state, sent.error());
                                  if (!initial)
                                      return session.fail(state, "Missing initial context update");
                                  if (idle) {
                                      for (auto _ : state) {
                                          auto update = (*server)->send_update(
                                              [](std::shared_ptr<ClientContextUpdatePacket> const&)
                                                  -> std::expected<void, StarException> {
                                                  return std::unexpected(
                                                      StarException("Unexpected idle update"));
                                              });
                                          if (!update)
                                              return session.fail(state, update.error());
                                      }
                                  } else {
                                      auto client =
                                          ClientContext::create(session.root.logger(), Uuid::nil(),
                                                                Uuid::nil(), 1, rules);
                                      if (!client)
                                          return session.fail(state, client.error());
                                      auto received =
                                          (*client)->read_update(initial->updateData.span());
                                      if (!received)
                                          return session.fail(state, received.error());
                                      String const ability("teleport");
                                      for (auto _ : state) {
                                          bool found = (*client)->has_ship_capability(ability);
                                          if (!found)
                                              return session.fail(state,
                                                                  "Missing replicated capability");
                                          benchmark::DoNotOptimize(found);
                                      }
                                  }
                              });
    }
    for (std::string_view scenario : {"BroadcastDrain32", "ChannelChurn32", "PollPending64"}) {
        benchmark::RegisterBenchmark(std::string("Game/Chat/").append(scenario).c_str(),
                                     [&, scenario](benchmark::State& state) {
                                         ChatProcessor processor;
                                         for (ConnectionId id = 1; id <= 32; ++id) {
                                             auto added = processor.connect_client(id);
                                             if (!added)
                                                 return session.fail(state, added.error());
                                         }
                                         for (ConnectionId id = 1; id <= 32; ++id) {
                                             auto drained = processor.pull_pending_messages(id);
                                             if (!drained)
                                                 return session.fail(state, drained.error());
                                         }
                                         if (scenario == "PollPending64") {
                                             processor.set_command_handler(
                                                 [](ConnectionId, String,
                                                    String) -> std::expected<ServerCommandResult,
                                                                             StarException> {
                                                     return RpcPromise<String>::make_pair().first;
                                                 });
                                             for (unsigned i = 0; i != 64; ++i) {
                                                 auto sent = processor.broadcast(1, "/pending");
                                                 if (!sent)
                                                     return session.fail(state, sent.error());
                                             }
                                             for (auto _ : state) {
                                                 auto result = processor.update_promises();
                                                 if (!result)
                                                     return session.fail(state, result.error());
                                             }
                                         } else if (scenario == "ChannelChurn32") {
                                             std::array<String, 32> channels;
                                             for (unsigned i = 0; i != channels.size(); ++i)
                                                 channels[i] = Star::format("channel-{}", i);
                                             for (auto _ : state) {
                                                 for (auto const& channel : channels)
                                                     processor.join_channel(1, channel);
                                                 for (auto const& channel : channels)
                                                     processor.leave_channel(1, channel);
                                             }
                                         } else {
                                             String const text(
                                                 "The quick brown fox jumps over the lazy dog.");
                                             for (auto _ : state) {
                                                 auto sent = processor.broadcast(1, text);
                                                 if (!sent)
                                                     return session.fail(state, sent.error());
                                                 for (ConnectionId id = 1; id <= 32; ++id) {
                                                     auto result =
                                                         processor.pull_pending_messages(id);
                                                     if (!result)
                                                         return session.fail(state, result.error());
                                                     benchmark::DoNotOptimize(*result);
                                                 }
                                             }
                                         }
                                     });
    }
    for (std::string_view scenario : {"ColdFourChunks", "HotSatelliteName", "LoadedSlaveScan"}) {
        benchmark::
            RegisterBenchmark(std::string("Game/Celestial/").append(scenario).c_str(),
                              [&, scenario](benchmark::State& state) {
                                  auto master = CelestialMasterDatabase::create(session.root);
                                  if (!master)
                                      return session.fail(state, master.error());
                                  auto base = (*master)->base_information();
                                  int const side = base.chunkSize;
                                  RectI region(Vec2I(-side, -side), Vec2I(side, side));
                                  auto systems = (*master)->scan_systems(region);
                                  if (!systems)
                                      return session.fail(state, systems.error());
                                  std::optional<CelestialCoordinate> moon;
                                  std::uint64_t fingerprint = 14695981039346656037ull;
                                  auto mix = [&](std::uint64_t v) {
                                      fingerprint = (fingerprint ^ v) * 1099511628211ull;
                                  };
                                  auto record = [&](CelestialCoordinate const& coord)
                                      -> std::expected<void, StarException> {
                                      auto p = (*master)->parameters(coord);
                                      if (!p)
                                          return std::unexpected(std::move(p.error()));
                                      if (!*p)
                                          return std::unexpected(
                                              StarException("Missing generated body"));
                                      mix((**p).seed());
                                      for (auto const& s : {coord.id(), (**p).name()}) {
                                          for (unsigned char c : s.utf8())
                                              mix(c);
                                          mix(256);
                                      }
                                      return {};
                                  };
                                  for (auto const& system : *systems) {
                                      if (auto r = record(system); !r)
                                          return session.fail(state, r.error());
                                      auto planets = (*master)->children(system);
                                      if (!planets)
                                          return session.fail(state, planets.error());
                                      for (auto const& planet : *planets) {
                                          if (auto r = record(planet); !r)
                                              return session.fail(state, r.error());
                                          auto satellites = (*master)->children(planet);
                                          if (!satellites)
                                              return session.fail(state, satellites.error());
                                          for (auto const& satellite : *satellites) {
                                              if (!moon)
                                                  moon = satellite;
                                              if (auto r = record(satellite); !r)
                                                  return session.fail(state, r.error());
                                          }
                                      }
                                  }
                                  if (!moon)
                                      return session
                                          .fail(state,
                                                "Expected a moon in the fixed four-chunk fixture");
                                  auto lines = (*master)->scan_constellation_lines(region);
                                  if (!lines)
                                      return session.fail(state, lines.error());
                                  for (auto const& [from, to] : *lines) {
                                      mix(from[0]);
                                      mix(from[1]);
                                      mix(to[0]);
                                      mix(to[1]);
                                  }
                                  state.SetLabel(std::to_string(fingerprint));
                                  if (scenario == "ColdFourChunks") {
                                      for (auto _ : state) {
                                          state.PauseTiming();
                                          auto fresh =
                                              CelestialMasterDatabase::create(session.root);
                                          if (!fresh) {
                                              state.ResumeTiming();
                                              return session.fail(state, fresh.error());
                                          }
                                          state.ResumeTiming();
                                          auto found = (*fresh)->scan_systems(region);
                                          if (!found)
                                              return session.fail(state, found.error());
                                          benchmark::DoNotOptimize(*found);
                                          state.PauseTiming();
                                          fresh->reset();
                                          state.ResumeTiming();
                                      }
                                  } else if (scenario == "HotSatelliteName") {
                                      for (auto _ : state) {
                                          auto name = (*master)->name(*moon);
                                          if (!name)
                                              return session.fail(state, name.error());
                                          benchmark::DoNotOptimize(*name);
                                      }
                                  } else {
                                      auto assets = session.root.assets();
                                      if (!assets)
                                          return session.fail(state, assets.error());
                                      auto slave =
                                          CelestialSlaveDatabase::create(*assets,
                                                                         session.root.random(),
                                                                         base);
                                      if (!slave)
                                          return session.fail(state, slave.error());
                                      auto signaled = (*slave)->signal_region(region);
                                      if (!signaled)
                                          return session.fail(state, signaled.error());
                                      List<CelestialResponse> responses;
                                      for (auto const& request : (*slave)->pull_requests()) {
                                          auto response = (*master)->respond_to_request(request);
                                          if (!response)
                                              return session.fail(state, response.error());
                                          responses.push_back(std::move(*response));
                                      }
                                      auto pushed = (*slave)->push_responses(std::move(responses));
                                      if (!pushed)
                                          return session.fail(state, pushed.error());
                                      auto loaded = (*slave)->scan_systems(region);
                                      if (!loaded)
                                          return session.fail(state, loaded.error());
                                      if (*loaded != *systems)
                                          return session
                                              .fail(state, "Slave and master system scans differ");
                                      for (auto _ : state) {
                                          auto found = (*slave)->scan_systems(region);
                                          if (!found)
                                              return session.fail(state, found.error());
                                          benchmark::DoNotOptimize(*found);
                                      }
                                  }
                              });
    }
    for (std::string_view scenario : {"FirstTree", "Build16", "Sample128", "RandomSample128"}) {
        benchmark::
            RegisterBenchmark(std::string("Game/Biome/").append(scenario).c_str(),
                              [&, scenario](benchmark::State& state) {
                                  auto plants = session.root.content().get<PlantDatabase>();
                                  if (!plants)
                                      return session.fail(state, plants.error());
                                  auto stems = (*plants)->tree_stem_names();
                                  if (!stems)
                                      return session.fail(state, stems.error());
                                  auto leaves = (*plants)->tree_foliage_names();
                                  std::ranges::sort(*stems);
                                  std::ranges::sort(leaves);
                                  if (stems->empty())
                                      return session.fail(state, "No tree stems");
                                  JsonArray stemNames, leafNames{""};
                                  for (auto const& stem : *stems | std::views::take(8))
                                      stemNames.emplace_back(stem);
                                  for (auto const& leaf : leaves | std::views::take(8))
                                      leafNames.emplace_back(leaf);
                                  bool const random = scenario == "RandomSample128";
                                  Json config =
                                      JsonObject{{"type", "tree"},
                                                 {"variants", 16},
                                                 {"treeStemList", std::move(stemNames)},
                                                 {"treeFoliageList", std::move(leafNames)},
                                                 {"treeStemHueShiftMax", 90},
                                                 {"treeFoliageHueShiftMax", 60},
                                                 {"distribution",
                                                  random ? JsonObject{{"type", "random"},
                                                                      {"blockProbability", 0.375}}
                                                         : JsonObject{{"type", "periodic"},
                                                                      {"modulus", 3},
                                                                      {"modulusVariance", 0.5}}}};
                                  constexpr std::uint64_t SEED = 0xfedcba9876543210ULL;
                                  auto built =
                                      BiomeItemDistribution::create(session.root, config, SEED);
                                  if (!built)
                                      return session.fail(state, built.error());
                                  BiomePlaceables placeables;
                                  placeables.itemDistributions.push_back(std::move(*built));
                                  auto const& distribution = placeables.itemDistributions.front();
                                  std::uint64_t hash = 14695981039346656037ull;
                                  auto mix = [&](std::uint32_t value) {
                                      hash = (hash ^ value) * 1099511628211ull;
                                  };
                                  auto mixTree = [&](TreeVariant const& tree) {
                                      for (auto const& name : {std::cref(tree.stemName),
                                                               std::cref(tree.foliageName)}) {
                                          for (unsigned char c : name.get().utf8())
                                              mix(c);
                                          mix(256);
                                      }
                                      mix(std::bit_cast<std::uint32_t>(tree.stemHueShift));
                                      mix(std::bit_cast<std::uint32_t>(tree.foliageHueShift));
                                  };
                                  auto store = distribution.to_json();
                                  if (!store)
                                      return session.fail(state, store.error());
                                  auto candidates = store->get<JsonArray>(
                                      random ? String("randomItems") : String("weightedItems"));
                                  if (!candidates)
                                      return session.fail(state, candidates.error());
                                  auto assets = session.root.assets();
                                  if (!assets)
                                      return session.fail(state, assets.error());
                                  for (auto const& entry : *candidates) {
                                      auto payload = random
                                                         ? std::expected<Json, StarException>(entry)
                                                         : entry.get(0);
                                      if (!payload)
                                          return session.fail(state, payload.error());
                                      auto item = variant_to_biome_item(**assets, *payload);
                                      if (!item)
                                          return session.fail(state, item.error());
                                      auto const& trees = std::get<TreePair>(*item);
                                      mixTree(trees.first);
                                      mixTree(trees.second);
                                  }
                                  for (int x = -64; x < 64; ++x) {
                                      auto item = distribution.item_at(x, 17);
                                      if (!item)
                                          return session.fail(state, item.error());
                                      mix(item->has_value());
                                      if (*item)
                                          mixTree(std::get<TreePair>((*item)->get()).first);
                                  }
                                  state.SetLabel(std::to_string(hash));
                                  for (auto _ : state) {
                                      if (scenario == "FirstTree") {
                                          auto first = placeables.first_tree();
                                          benchmark::DoNotOptimize(first);
                                      } else if (scenario == "Build16") {
                                          auto result = BiomeItemDistribution::create(session.root,
                                                                                      config, SEED);
                                          if (!result)
                                              return session.fail(state, result.error());
                                          benchmark::DoNotOptimize(*result);
                                      } else {
                                          for (int x = -64; x < 64; ++x) {
                                              auto result = distribution.item_at(x, 17);
                                              if (!result)
                                                  return session.fail(state, result.error());
                                              benchmark::DoNotOptimize(*result);
                                          }
                                      }
                                  }
                              });
    }
    for (std::string_view scenario : {"WideEarlyExit", "Notify32", "Resume"}) {
        benchmark::RegisterBenchmark(std::string("Game/Behavior/").append(scenario).c_str(),
                                     [&, scenario](benchmark::State& state) {
                                         auto lua = LuaRoot::create(session.root);
                                         if (!lua)
                                             return session.fail(state, lua.error());
                                         auto context = (*lua)->create_context();
                                         if (!context)
                                             return session.fail(state, context.error());
                                         std::string_view program =
                                             scenario == "Resume"
                                                 ? "function probe() while true do "
                                                   "coroutine.yield(nil) end end"
                                             : scenario == "Notify32"
                                                 ? "function probe() return true end"
                                                 : "function probe() return false end";
                                         auto loaded =
                                             context->load(String(program), "behavior_probe");
                                         if (!loaded)
                                             return session.fail(state, loaded.error());
                                         auto env = context->eval<LuaTable>("_ENV");
                                         if (!env)
                                             return session.fail(state, env.error());
                                         List<std::shared_ptr<BehaviorNode const>> children;
                                         for (unsigned i = 0; i != 32; ++i) {
                                             StringMap<NodeParameter> parameters;
                                             parameters.set("input", {NodeParameterType::Number,
                                                                      String("source")});
                                             children.push_back(std::make_shared<BehaviorNode>(
                                                 ActionNode("probe", std::move(parameters), {})));
                                         }
                                         auto tree = std::make_shared<BehaviorTree>();
                                         tree->root = std::make_shared<BehaviorNode>(
                                             CompositeNode(SequenceNode(std::move(children))));
                                         tree->functions.add("probe");
                                         auto behavior =
                                             BehaviorState::create(std::move(tree), *env);
                                         if (!behavior)
                                             return session.fail(state, behavior.error());
                                         auto warm = (*behavior)->run(1.f / 60);
                                         if (!warm)
                                             return session.fail(state, warm.error());
                                         auto expected = scenario == "Resume" ? NodeStatus::Running
                                                         : scenario == "Notify32"
                                                             ? NodeStatus::Success
                                                             : NodeStatus::Failure;
                                         if (*warm != expected)
                                             return session.fail(state,
                                                                 "Unexpected behavior node status");
                                         auto board = (*behavior)->blackboard().lock();
                                         String const key = "source";
                                         for (auto _ : state) {
                                             if (scenario == "Notify32") {
                                                 auto set = board->set(NodeParameterType::Number,
                                                                       key, LuaInt{42});
                                                 if (!set)
                                                     return session.fail(state, set.error());
                                             } else {
                                                 auto status = (*behavior)->run(1.f / 60);
                                                 if (!status)
                                                     return session.fail(state, status.error());
                                                 if (*status != expected)
                                                     return session
                                                         .fail(state,
                                                               "Behavior node status changed");
                                             }
                                         }
                                     });
    }
    for (bool changing : {false, true}) {
        benchmark::RegisterBenchmark(changing ? "Game/Sprite/AdvanceFrame"
                                              : "Game/Sprite/SameFrame",
                                     [&, changing](benchmark::State& state) {
                                         auto animation =
                                             Animation::create(session.root,
                                                               JsonObject{{"mode", "LoopForever"},
                                                                          {"frameNumber", 8},
                                                                          {"frames",
                                                                           "/sprite.png:<index>"}});
                                         if (!animation)
                                             return session.fail(state, animation.error());
                                         for (auto _ : state) {
                                             animation->update(changing ? 0.125f : 0.0f);
                                             benchmark::DoNotOptimize(*animation);
                                         }
                                     });
    }
    for (bool processed : {false, true}) {
        benchmark::
            RegisterBenchmark(processed ? "Game/Sprite/CenteredBorder"
                                        : "Game/Sprite/TaggedDrawable",
                              [&, processed](benchmark::State& state) {
                                  auto animation = Animation::
                                      create(session.root,
                                             JsonObject{{"frames",
                                                         "/<image>.png?multiply=ffffff0<index>"},
                                                        {"centered", processed},
                                                        {"processing",
                                                         processed ? Json("?border=1;ffffffff")
                                                                   : Json("")}});
                                  if (!animation)
                                      return session.fail(state, animation.error());
                                  animation->set_tag("image", "assetmissing");
                                  auto warm = animation->drawable(1.0f);
                                  if (!warm)
                                      return session.fail(state, warm.error());
                                  for (auto _ : state) {
                                      auto frame = animation->drawable(1.0f);
                                      if (!frame)
                                          return session.fail(state, frame.error());
                                      benchmark::DoNotOptimize(*frame);
                                  }
                              });
    }
    benchmark::RegisterBenchmark("Game/Ambient/StablePlayback16", [&](benchmark::State& state) {
        AmbientManager manager(session.root);
        auto description = std::make_shared<AmbientNoisesDescription>();
        for (int i = 0; i < 16; ++i)
            description->daySounds.tracks.push_back("/sfx/interface/voice_on.ogg");
        auto assets = session.root.assets();
        if (!assets)
            return session.fail(state, assets.error());
        auto loaded = (*assets)->audio("/sfx/interface/voice_on.ogg");
        if (!loaded)
            return session.fail(state, loaded.error());
        auto initial = manager.update_ambient(description, true);
        if (!initial || !*initial)
            return session.fail(state, "Ambient fixture did not start");
        for (auto _ : state) {
            auto next = manager.update_ambient(description, true);
            if (!next || *next)
                return session.fail(state, "Stable ambient unexpectedly changed");
            benchmark::DoNotOptimize(next);
        }
    });
    benchmark::RegisterBenchmark("Game/Ambient/NoWeather", [&](benchmark::State& state) {
        AmbientManager manager(session.root);
        for (auto _ : state) {
            auto next = manager.update_weather({});
            if (!next || *next)
                return session.fail(state, "Unexpected weather track");
            benchmark::DoNotOptimize(next);
        }
    });
    benchmark::RegisterBenchmark("Game/Ambient/FloatingOverrides", [&](benchmark::State& state) {
        auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
        parameters->worldSize = {256, 256};
        parameters->dayAmbientNoises = "/sfx/interface/voice_on.ogg";
        parameters->nightMusicTrack = "/music/arctic-constellation1.ogg";
        auto world = WorldTemplate::create(session.root, parameters->worldSize);
        if (!world)
            return session.fail(state, world.error());
        auto configured = (*world)->set_world_parameters(std::move(parameters));
        if (!configured)
            return session.fail(state, configured.error());
        for (auto _ : state) {
            auto ambient = (*world)->ambient_noises(128, 128);
            auto music = (*world)->music_track(128, 128);
            if (!ambient || !*ambient || !music || !*music)
                return session.fail(state, "Missing floating override");
            benchmark::DoNotOptimize(ambient);
            benchmark::DoNotOptimize(music);
        }
    });
    benchmark::RegisterBenchmark("Game/AiState/ReadMissionLists", [](benchmark::State& state) {
        JsonArray missions;
        for (unsigned i = 0; i < 64; ++i)
            missions.emplace_back(Star::format("mission_with_nontrivial_name_{}", i));
        Json config =
            JsonObject{{"availableMissions", missions}, {"completedMissions", std::move(missions)}};
        for (auto _ : state) {
            auto decoded = AiState::create(config);
            if (!decoded) {
                state.SkipWithError(decoded.error().what());
                break;
            }
            benchmark::DoNotOptimize(decoded);
        }
    });
    benchmark::RegisterBenchmark("Warp/LongEntityTargetToJson", [](benchmark::State& state) {
        SpawnTarget const target{SpawnTargetUniqueEntity(String(std::string(512, 'x')))};
        for (auto _ : state) {
            auto json = spawn_target_to_json(target);
            benchmark::DoNotOptimize(json);
        }
    });
    benchmark::RegisterBenchmark("ObjectDatabase/ColdConfigParse_WarmAssets",
                                 [&](benchmark::State& state) {
                                     object_cold_parse(state, session);
                                 })
        ->Iterations(8)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("ObjectDatabase/WarmConfigLookup",
                                 [&](benchmark::State& state) {
                                     object_warm_lookup(state, session);
                                 })
        ->MinTime(0.1)
        ->UseRealTime();
    benchmark::RegisterBenchmark("Json/ProjectileFilesParseDestroy",
                                 [&](benchmark::State& state) {
                                     projectile_json_parse(state, session);
                                 })
        ->Iterations(5)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    benchmark::RegisterBenchmark("ProjectileDatabase/ColdEntireCatalogParse_WarmAssets",
                                 [&](benchmark::State& state) {
                                     projectile_cold_catalog_parse(state, session);
                                 })
        ->Iterations(3)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    benchmark::RegisterBenchmark("WorldLayout/GeneratedTerrestrialToJson",
                                 [&](benchmark::State& state) {
                                     world_layout_to_json(state, session);
                                 })
        ->Iterations(64)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("LuaRoot/NestedProfileShutdownAndExport",
                                 [&](benchmark::State& state) {
                                     lua_nested_profile_export(state, session);
                                 })
        ->Iterations(8)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/flat_walk8",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 false, 8, 0);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/flat_walk32_budget4",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 false, 32, 4);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/fly8",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 true, 8, 0);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/fly32_budget4",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 true, 32, 4);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    for (auto path :
         {platformer_benchmarks::ActorPath::Combat, platformer_benchmarks::ActorPath::CombatWarm}) {
        auto name = path == platformer_benchmarks::ActorPath::Combat ? "Game/ActorTick/Combat"
                                                                     : "Game/ActorTick/CombatWarm";
        benchmark::RegisterBenchmark(name,
                                     [&, path](benchmark::State& state) {
                                         platformer_benchmarks::
                                             benchmark_platformer(state, session, true, 32, 4,
                                                                  unsigned(state.range(0)), true,
                                                                  path);
                                     })
            ->Arg(64)
            ->Iterations(120)
            ->Unit(benchmark::kMicrosecond);
    }
    for (bool edit : {false, true})
        benchmark::RegisterBenchmark(edit ? "Game/Status/EditRate" : "Game/Status/Regenerate",
                                     [&, edit](benchmark::State& state) {
                                         benchmark_status(state, session, edit);
                                     })
            ->Arg(1)
            ->Arg(128)
            ->Iterations(4096);
    benchmark::RegisterBenchmark("Game/ActorTick/GuardBattle",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::
                                         benchmark_platformer(state, session, false, 32, 4,
                                                              unsigned(state.range(0)), true,
                                                              platformer_benchmarks::ActorPath::
                                                                  GuardBattle);
                                 })
        ->Arg(32)
        ->Arg(64)
        ->Arg(128)
        ->Arg(256)
        ->Iterations(120)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::
        RegisterBenchmark("Game/ActorTick/Scripted",
                          [&](benchmark::State& state) {
                              platformer_benchmarks::
                                  benchmark_platformer(state, session, true, 32, 4,
                                                       unsigned(state.range(0)), true,
                                                       platformer_benchmarks::ActorPath::Scripted);
                          })
            ->Arg(32)
            ->Iterations(120)
            ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/Interaction/Near",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::
                                         benchmark_platformer(state, session, true, 32, 4,
                                                              unsigned(state.range(0)), true,
                                                              platformer_benchmarks::ActorPath::
                                                                  Interaction);
                                 })
        ->Arg(32)
        ->Arg(256)
        ->Iterations(256)
        ->Unit(benchmark::kMicrosecond);
    benchmark::
        RegisterBenchmark("Game/ActorTick/Mixed",
                          [&](benchmark::State& state) {
                              platformer_benchmarks::
                                  benchmark_platformer(state, session, true, 32, 4,
                                                       unsigned(state.range(0)), true,
                                                       platformer_benchmarks::ActorPath::Mixed);
                          })
            ->Arg(32)
            ->Arg(64)
            ->Arg(128)
            ->Arg(256)
            ->Iterations(60)
            ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/NpcWave",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 true, 32, 4,
                                                                                 unsigned(
                                                                                     state.range(
                                                                                         0)));
                                 })
        ->Arg(8)
        ->Arg(32)
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/AStar/MixedWave",
                                 [&](benchmark::State& state) {
                                     platformer_benchmarks::benchmark_platformer(state, session,
                                                                                 true, 32, 4,
                                                                                 unsigned(
                                                                                     state.range(
                                                                                         0)),
                                                                                 true);
                                 })
        ->Arg(32)
        ->Arg(128)
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/WorldStorage/GenerateSector",
                                 [&](benchmark::State& state) {
                                     world_storage_benchmarks::benchmark_generate_sector(state,
                                                                                         session);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/WorldStorage/LoadSavedSector",
                                 [&](benchmark::State& state) {
                                     world_storage_benchmarks::benchmark_load_saved_sector(state,
                                                                                           session);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("Game/WorldStorage/SaveChangedSector",
                                 [&](benchmark::State& state) {
                                     world_storage_benchmarks::
                                         benchmark_save_changed_sector(state, session);
                                 })
        ->MinTime(0.1)
        ->UseRealTime()
        ->Unit(benchmark::kMicrosecond);
    register_player_storage_benchmarks(**root, session.failed);
    auto result = Star::run_registered_benchmarks(true, false);
    // Remove callbacks borrowing session/Root before those owners leave scope.
    benchmark::ClearRegisteredBenchmarks();
    for (auto& fixture : {std::ref(motionFixture), std::ref(presentationFixture),
                          std::ref(largePresentationFixture), std::ref(luaFixture)}) {
        if (!fixture.get().world)
            continue;
        if (auto closed = fixture.get().world->close(); !closed) {
            (void)Star::print(*stderr, "{}\n", closed.error().what());
            return 1;
        }
    }
    return session.failed || result != 0 ? 1 : 0;
}
