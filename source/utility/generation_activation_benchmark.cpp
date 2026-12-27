#include <cstdio>
import std;
import star.algorithm;
import star.actor_movement_controller;
import star.movement_controller;
import star.player;
import star.player_factory;
import star.assets;
import star.byte_array;
import star.casting;
import star.collision_block;
import star.entity;
import star.file;
import star.format;
import star.game_types;
import star.generation_profile;
import star.io_device;
import star.json;
import star.json_codec;
import star.list;
import star.logging;
import star.material_types;
import star.native_runtime;
import star.net_compatibility;
import star.net_packets;
import star.npc;
import star.numeric_option;
import star.option_parser;
import star.output_proxy;
import star.random;
import star.rect;
import star.root;
import star.root_loader;
import star.sky_parameters;
import star.string;
import star.vector;
import star.version_option_parser;
import star.warping;
import star.world;
import star.world_client_state;
import star.world_generation;
import star.world_parameters;
import star.world_server;
import star.world_storage;
import star.world_template;
import star.world_tiles;

using namespace Star;

namespace Star {
struct WorldServerTestAccess {
    static WorldStorage& world_storage(WorldServer& world) {
        return *world.persistence_.storage;
    }
};
}  // namespace Star

namespace {
using generation::Clock;
using generation::Stage;
using Result = std::expected<void, StarException>;
constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
constexpr int LEFT = 512, FLOOR = 1024, SECTORS = 3, WIDTH = SECTORS * WORLD_SECTOR_SIZE;
constexpr unsigned RESIDENTS = 24;
constexpr int DESTINATION = LEFT + WIDTH / 2, START = DESTINATION - 192;

std::expected<std::shared_ptr<WorldServer>, StarException>
create_world(Root& root, bool forest, std::uint64_t seed, std::optional<String> const& savePath) {
    auto storage = savePath ? File::create_new_read_write(*savePath)
                            : File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    root.random().seed(seed);
    if (!forest)
        return WorldServer::create(root, Vec2U{2048, 2048}, std::move(*storage));
    auto parameters = generate_terrestrial_world_parameters(root, "forest", "small", seed);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    root.random().seed(seed);
    auto planet = WorldTemplate::create(root, *parameters, SkyParameters(), seed);
    if (!planet)
        return std::unexpected(std::move(planet.error()));
    return WorldServer::create(root, *planet, std::move(*storage));
}

Result populate(WorldServer& world, std::uint64_t seed) {
    // Finalize the row below the village. Its dependencies load the three rooms' tiles
    // without running their Finalize stage. Enclose the floor so villagers cannot fall out.
    if (auto made = world.generate_region(RectI(LEFT, FLOOR - 3, LEFT + WIDTH, FLOOR - 1)); !made)
        return made;
    for (int x = LEFT; x < LEFT + WIDTH; ++x) {
        for (int y = FLOOR - 1; y <= FLOOR + 10; ++y) {
            if (x != LEFT && x != LEFT + WIDTH - 1 && y != FLOOR - 1 && y != FLOOR + 10)
                continue;
            auto tile = world.modify_server_tile({x, y});
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (!*tile)
                return std::unexpected(StarException("Missing village boundary tile"));
            (*tile)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*tile)->get().update_collision(CollisionKind::Block);
        }
    }
    DungeonGeneratorWorld dungeon(world, true, DungeonGeneratorWorld::Actors::OnActivation);
    for (unsigned i = 0; i < RESIDENTS; ++i) {
        Vec2F feet{float(LEFT + 2 + 4 * i), FLOOR + 0.5f};
        if (auto added = dungeon.spawn_npc(feet, JsonObject{{"kind", "npc"},
                                                            {"typeName", "villager"},
                                                            {"species", "human"},
                                                            {"seed", seed + i}});
            !added)
            return added;
    }
    if (generation::gDetails->deferredActors != RESIDENTS)
        return std::unexpected(StarException("Expected 24 deferred vanilla villagers"));
    return {};
}

struct Viewer {
    ConnectionId client{};
    std::shared_ptr<WorldClientState> state;
    std::shared_ptr<Player> player;
    std::uint64_t version{};

    Result move(WorldServer& world, Vec2I position, float speed) {
        auto& movement = player->movement_controller();
        movement.set_position(Vec2F(position));
        movement.set_velocity({speed, 0.f});
        auto network = player->write_net_state(version, {});
        if (!network)
            return std::unexpected(std::move(network.error()));
        version = network->second;
        auto update = std::make_shared<EntityUpdateSetPacket>(client);
        update->deltas[state->player_id()] = std::move(network->first);
        if (auto received = world.handle_incoming_packets(client, {update}); !received)
            return received;

        auto view = RectI::with_center(position, {112, 64});
        if (state->window() == view)
            return {};
        state->set_window(view);
        auto delta = state->write_delta();
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        auto packet = std::make_shared<WorldClientStateUpdatePacket>(std::move(*delta));
        return world.handle_incoming_packets(client, {packet});
    }

    std::expected<bool, StarException> ready(WorldServer& world) const {
        if (auto packets = world.get_outgoing_packets(client); !packets)
            return std::unexpected(std::move(packets.error()));
        auto replica = world.client_player(client);
        auto view = state->window();
        if (!replica || !replica->is_slave() || replica->entity_id() != state->player_id() ||
            world.client_window(client) != RectF(view))
            return std::unexpected(StarException("Lost observer replica or camera"));
        return world.region_active(view);
    }
};

std::expected<Viewer, StarException> join(Root& root, WorldServer& world, ConnectionId client,
                                          Vec2I start, std::optional<std::uint64_t> village = {}) {
    auto joined = world.add_client(client, SpawnTargetPosition(Vec2F(start)), true);
    if (!joined)
        return std::unexpected(std::move(joined.error()));
    if (!*joined)
        return std::unexpected(StarException("Observer admission failed"));
    if (auto packets = world.get_outgoing_packets(client); !packets)
        return std::unexpected(std::move(packets.error()));
    auto state = WorldClientState::create(root);
    if (!state)
        return std::unexpected(std::move(state.error()));
    if (auto ack = world.handle_incoming_packets(client,
                                                 {std::make_shared<WorldStartAcknowledgePacket>()});
        !ack)
        return std::unexpected(std::move(ack.error()));
    if (village) {
        if (auto placed = populate(world, *village); !placed)
            return std::unexpected(std::move(placed.error()));
    }
    // Publish a genuine slave player so terrain prioritization and velocity
    // prediction see the same traveller as the client window.
    auto space = connection_entity_space(client);
    if (!space)
        return std::unexpected(std::move(space.error()));
    auto id = space->first;
    auto factory = root.content().get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto created = (*player)->finalize_creation(); !created)
        return std::unexpected(std::move(created.error()));
    (*player)->movement_controller().set_position(Vec2F(start));
    auto store = (*player)->net_store({});
    auto initial = (*player)->write_net_state(0, {});
    if (!store || !initial)
        return std::unexpected(!store ? store.error() : initial.error());
    auto spawn = std::make_shared<EntityCreatePacket>(EntityType::Player, std::move(*store),
                                                      std::move(initial->first), id);
    if (auto received = world.handle_incoming_packets(client, {spawn}); !received)
        return std::unexpected(std::move(received.error()));
    (*state)->set_player(id);
    return Viewer{client, std::move(*state), std::move(*player), initial->second};
}

struct AsyncTotals {
    struct PositiveRange {
        std::uint64_t low{}, high{};

        void add(std::uint64_t value) {
            if (!value)
                return;
            if (!low || value < low)
                low = value;
            high = std::max(high, value);
        }
    };

    std::uint64_t submitted{}, committed{}, cancelled{}, repairedCells{}, fallback{}, pendingPeak{},
        yielded{};
    std::uint64_t abandoned{}, stale{}, evicted{}, bypassed{}, denied{};
    std::uint64_t cpuNs{}, lostCpuNs{}, timed{}, reused{}, splits{}, shared{};
    PositiveRange budgetUs, slots;
    std::uint64_t pendingLast{}, drainCancelled{};

    void add(generation::Profile const& tick) {
        submitted += tick.asyncSubmitted;
        committed += tick.asyncCommitted;
        cancelled += tick.asyncCancelled;
        repairedCells += tick.asyncRepaired;
        fallback += tick.asyncFallback;
        pendingPeak = std::max(pendingPeak, tick.asyncPendingPeak);
        yielded += tick.asyncYielded;
        abandoned += tick.asyncAbandoned;
        stale += tick.asyncStale;
        evicted += tick.asyncEvicted;
        bypassed += tick.asyncBypassed;
        denied += tick.asyncDenied;
        cpuNs += tick.asyncCpuNs;
        lostCpuNs += tick.asyncLostCpuNs;
        timed += tick.asyncTimed;
        reused += tick.asyncReused;
        splits += tick.asyncSplits;
        shared += tick.asyncShared;
        budgetUs.add(tick.asyncBudgetUs);
        slots.add(tick.asyncSlots);
    }

    std::uint64_t classified() const {
        return committed + cancelled + reused;
    }

    Result drain(WorldServer& world) {
        // Stopping may join workers. Count their outcomes but keep the wait out of wall_ms.
        auto before = classified();
        auto& finalProfile = generation::gProfile.emplace();
        WorldServerTestAccess::world_storage(world).stop_planning();
        drainCancelled = finalProfile.asyncCancelled;
        add(finalProfile);
        if (classified() != submitted ||
            cancelled != abandoned + stale + evicted + bypassed + denied ||
            timed > classified() || lostCpuNs > cpuNs)
            return std::unexpected(StarException::format(
                "Inconsistent async generation accounting after drain: {}", fields()));
        pendingLast = submitted - before;
        return {};
    }

    String fields() const {
        return Star::format("async_submitted,{},async_committed,{},async_cancelled,{},"
                            "async_repaired_cells,{},async_fallback,{},async_pending_peak,{},"
                            "async_yielded,{},async_abandoned,{},async_stale,{},async_evicted,{},"
                            "async_bypassed,{},async_denied,{},async_cpu_ns,{},async_lost_cpu_ns,{},"
                            "async_timed,{},async_reused,{},async_splits,{},async_shared,{},"
                            "async_budget_us_min,{},async_budget_us_max,{},async_slots_min,{},"
                            "async_slots_max,{},async_pending_last,{},async_drain_cancelled,{},"
                            "async_classified,{}",
                            submitted, committed, cancelled, repairedCells, fallback, pendingPeak,
                            yielded, abandoned, stale, evicted, bypassed, denied, cpuNs, lostCpuNs,
                            timed, reused, splits, shared, budgetUs.low, budgetUs.high, slots.low,
                            slots.high, pendingLast, drainCancelled, classified());
    }
};

constexpr std::string_view OWNER_COLUMNS =
    "base_self_ms,micro_self_ms,liquid_self_ms,finalize_self_ms,dungeons_self_ms,"
    "spawn_search_self_ms,spawn_region_self_ms,async_budget_us,async_slots";

using Ms = std::chrono::duration<double, std::milli>;

double self_ms(generation::Profile const& profile, Stage stage) {
    return Ms(profile.timings[std::size_t(stage)].self).count();
}

struct Visit {
    int visible = -1;
    int ready = -1;
};

Result measure(Root& root, WorldServer& world, String const& route, std::uint64_t seed) {
    bool forest = route == "forest";
    int y = forest ? int(world.world_template()->surface_level()) : FLOOR + 4;
    int start = forest ? 0 : START;
    auto viewer = join(root, world, CLIENT, {start, y}, forest ? std::nullopt : std::optional(seed));
    if (!viewer)
        return std::unexpected(std::move(viewer.error()));
    auto const& setup = *generation::gDetails;
    if (auto row = Star::print("setup,deferred,{},activated,{},y,{}\n", setup.deferredActors,
                               setup.activatedActors, y);
        !row)
        return row;
    // Fixed camera trace. The teleport changes interest, not the synchronous join position.
    int travel = forest                ? int(world.world_template()->size()[0] / 4)
                 : route == "teleport" ? 8
                                       : 2 * (DESTINATION - START);
    std::array<Visit, SECTORS> visits{};
    AsyncTotals async;
    std::uint64_t activated = 0;
    int wait = 0, maxWait = 0;
    auto dt = root.timing().server_time_step() * root.timing().time_scale();
    if (auto row = Star::print("columns,tick,x,wall_ms,population_self_ms,activated,base,micro,"
                               "finalize,view_active,{}\n", OWNER_COLUMNS);
        !row)
        return row;
    // Allow queued terrain to catch up after an abrupt jump. Report every
    // waiting tick and fail if the destination never becomes ready.
    for (int tick = 0; tick <= travel + 900; ++tick) {
        auto& profile = generation::gProfile.emplace();
        int x = forest                ? std::min(tick, travel) * 4
                : route == "teleport" ? (tick < travel ? START : DESTINATION)
                                      : std::min(START + tick / 2, DESTINATION);
        if (tick <= travel) {
            float speed = tick == travel || route == "teleport" ? 0.f : (forest ? 4.f : 0.5f) / dt;
            if (auto sent = viewer->move(world, {x, y}, speed); !sent)
                return sent;
        }
        auto view = viewer->state->window();
        auto& details = generation::gDetails.emplace();
        auto before = Clock::now();
        auto updated = world.update(dt);
        auto elapsed = Clock::now() - before;
        if (!updated)
            return updated;
        auto active = viewer->ready(world);
        if (!active)
            return std::unexpected(std::move(active.error()));
        wait = *active ? 0 : wait + 1;
        maxWait = std::max(maxWait, wait);
        if (!forest) {
            for (int i = 0; i < SECTORS; ++i) {
                auto& visit = visits[i];
                int left = LEFT + i * int(WORLD_SECTOR_SIZE);
                if (visit.visible < 0 && view.x_max() > left)
                    visit.visible = tick;
                if (visit.ready < 0) {
                    auto ready = world.region_active(RectI::with_size({left, FLOOR}, {1, 1}));
                    if (!ready)
                        return std::unexpected(std::move(ready.error()));
                    if (*ready)
                        visit.ready = tick;
                }
            }
        }
        async.add(profile);
        activated += details.activatedActors;
        if (auto row =
                Star::print("tick,{},{},{},{},{},{},{},{},{},"
                            "{},{},{},{},{},{},{},{},{}\n",
                            tick, x, Ms(elapsed).count(), self_ms(profile, Stage::Population),
                            details.activatedActors, profile.timings[std::size_t(Stage::Base)].calls,
                            profile.timings[std::size_t(Stage::Micro)].calls,
                            profile.timings[std::size_t(Stage::Finalize)].calls, int(*active),
                            self_ms(profile, Stage::Base), self_ms(profile, Stage::Micro),
                            self_ms(profile, Stage::Liquid), self_ms(profile, Stage::Finalize),
                            self_ms(profile, Stage::Dungeons), self_ms(profile, Stage::SpawnSearch),
                            self_ms(profile, Stage::SpawnRegion), profile.asyncBudgetUs,
                            profile.asyncSlots);
            !row)
            return row;
        if (tick >= travel + 60 && *active)
            break;
    }
    if (auto drained = async.drain(world); !drained)
        return drained;

    // Disk variants retain the brush seeds even after movement or a sector reload.
    unsigned live = 0, duplicates = 0, preheated = 0;
    std::bitset<RESIDENTS> seen;
    for (auto id : world.entity_ids()) {
        auto npc = world.get<Npc>(id);
        if (!npc || npc->health() <= 0)
            continue;
        ++live;
        if (forest)
            continue;
        auto stored = npc->disk_store();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        auto identity = stored->query<std::uint64_t>("npcVariant.seed");
        if (!identity)
            return std::unexpected(std::move(identity.error()));
        auto index = *identity - seed;
        if (index >= RESIDENTS || npc->npc_type() != "villager" || npc->species() != "human")
            return std::unexpected(StarException("Unexpected village resident"));
        duplicates += seen.test(index);
        seen.set(index);
    }
    bool complete = !wait;
    if (!forest) {
        complete = complete && seen.all() && !duplicates && activated == RESIDENTS;
        for (int i = 0; i < SECTORS; ++i) {
            auto [visible, ready] = visits[i];
            complete = complete && ready >= 0 && visible >= 0;
            preheated += ready >= 0 && ready < visible;
            if (auto row =
                    Star::print("sector,{},visible_tick,{},ready_tick,{}\n", i, visible, ready);
                !row)
                return row;
        }
        if (auto row = Star::print("village,unique,{},duplicates,{},preheated_sectors,{}\n",
                                   seen.count(), duplicates, preheated);
            !row)
            return row;
    }
    if (auto row = Star::print("summary,activated,{},live_npcs,{},max_view_wait_ticks,{},"
                               "{},complete,{}\n",
                               activated, live, maxWait, async.fields(), int(complete));
        !row)
        return row;
    if (!complete)
        return std::unexpected(StarException("Incomplete activation route"));
    return {};
}

constexpr int TRAVELLERS = 4;

Result verify_reload(Root& root, WorldServer& world, String const& path,
                     std::span<Viewer const, TRAVELLERS> viewers) {
    // A regenerated sector could look identical. Mark one cell in every settled view.
    std::array<ServerTile::Snapshot, TRAVELLERS> probes;
    for (int i = 0; i < TRAVELLERS; ++i) {
        auto tile = world.modify_server_tile(viewers[i].state->window().center(), false);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Missing stress route probe tile"));
        auto& cell = (*tile)->get();
        cell.foregroundHueShift ^= 0x80;
        probes[i] = cell.snapshot();
    }
    if (auto saved = world.sync(); !saved)
        return saved;

    // Read the committed file before close() gets a second chance to save the edits.
    auto chunks = WorldStorage::get_world_chunks_from_file(root.logger(), path);
    if (!chunks)
        return std::unexpected(std::move(chunks.error()));
    auto loaded = WorldServer::create(root, *chunks);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto check = [&]() -> Result {
        for (int i = 0; i < TRAVELLERS; ++i) {
            auto view = viewers[i].state->window();
            if (auto generated = (*loaded)->generate_region(view); !generated)
                return generated;
            auto tile = (*loaded)->get_server_tile(view.center());
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (tile->get().snapshot() != probes[i])
                return std::unexpected(StarException::format(
                    "Stress route tile changed after reload at {}", view.center()));
        }
        return {};
    };
    auto result = check();
    if (auto closed = (*loaded)->close(); !closed && result)
        return closed;
    if (!result)
        return result;
    return Star::print("reload,verified_tiles,{}\n", TRAVELLERS);
}

Result measure_multi(Root& root, WorldServer& world, std::optional<String> const& savePath) {
    constexpr int REVERSE = 48, JUMP = 72, LEAVE = 76, INTERVAL = 8, WAVES = 4;
    int const observers = TRAVELLERS + (savePath ? WAVES : 1);
    int const finalJump = JUMP + (savePath ? WAVES * INTERVAL : 0);
    auto width = int(world.world_template()->size()[0]);
    auto y = int(world.world_template()->surface_level());
    auto dt = root.timing().server_time_step() * root.timing().time_scale();
    std::array<Viewer, TRAVELLERS + WAVES> viewers;
    // Only admission at the common origin may synchronously generate terrain.
    for (int i = 0; i < observers; ++i) {
        auto viewer = join(root, world, ConnectionId(CLIENT + i), {0, y});
        if (!viewer)
            return std::unexpected(std::move(viewer.error()));
        viewers[i] = std::move(*viewer);
    }

    struct Readiness {
        int centerMisses{}, viewMisses{}, wait{}, maxWait{};
        int centerReady = -1, viewReady = -1;
        double catchupMs{};
    };
    std::array<Readiness, TRAVELLERS + WAVES> stats{};
    if (auto row = Star::print("setup,width,{},y,{},reverse_tick,{},jump_tick,{},leave_tick,{}\n",
                               width, y, REVERSE, finalJump, LEAVE);
        !row)
        return row;
    if (auto row = Star::print("columns,tick,live,wall_ms,base_tiles,border_tiles,micro,finalize,"
                               "activated,center_ready_mask,view_ready_mask,population_self_ms,{}\n",
                               OWNER_COLUMNS);
        !row)
        return row;

    AsyncTotals async;
    int ticks = 0, peakWaiting = 0, live = observers;
    double totalMs = 0, peakMs = 0;
    bool complete = false;
    for (int tick = 0; tick <= finalJump + 900; ++tick) {
        auto& profile = generation::gProfile.emplace();
        if (live > TRAVELLERS && tick >= LEAVE && (tick - LEAVE) % INTERVAL == 0) {
            auto const& churn = viewers[--live];
            if (auto removed = world.remove_client(churn.client); !removed)
                return std::unexpected(std::move(removed.error()));
            if (world.has_client(churn.client) || world.entity(churn.state->player_id()))
                return std::unexpected(StarException("Disconnected observer still present"));
        }
        for (int i = 0; i < live; ++i) {
            auto& viewer = viewers[i];
            if (i >= TRAVELLERS) {
                // Keep abandoning underground interest while the surface views settle.
                if (tick % INTERVAL == 0) {
                    int x = ((tick / INTERVAL + 2 * (i - TRAVELLERS)) % 7) * width / 7;
                    if (auto sent = viewer.move(world, {x, y / 2}, 0.f); !sent)
                        return sent;
                }
            } else if (tick < JUMP) {
                // Two counter-moving pairs, including westward travel across the seam.
                int direction = i % 2 ? -1 : 1;
                int distance = 4 * (tick < REVERSE ? tick : 2 * REVERSE - tick);
                int x = (width + i / 2 * (width / 2) + direction * distance) % width;
                float speed = direction * (tick < REVERSE ? 4.f : -4.f) / dt;
                if (auto sent = viewer.move(world, {x, y}, speed); !sent)
                    return sent;
            } else if (tick < finalJump && (tick - JUMP) % INTERVAL == 0) {
                // Stress: abandon four disjoint views at each depth before settling.
                int wave = (tick - JUMP) / INTERVAL;
                int x = ((2 * i + wave) % (2 * TRAVELLERS)) * width / (2 * TRAVELLERS);
                int depth = (wave + 1) * y / (WAVES + 1);
                if (auto sent = viewer.move(world, {x, depth}, 0.f); !sent)
                    return sent;
            } else if (tick == finalJump) {
                int x = (i + 1 + i / 2) * width / 6;
                if (auto sent = viewer.move(world, {x, y}, 0.f); !sent)
                    return sent;
            }
        }

        auto& details = generation::gDetails.emplace();
        auto before = Clock::now();
        auto updated = world.update(dt);
        double ms = Ms(Clock::now() - before).count();
        if (!updated)
            return updated;
        ++ticks;
        totalMs += ms;
        peakMs = std::max(peakMs, ms);

        unsigned centers = 0, views = 0;
        int waiting = 0;
        for (int i = 0; i < live; ++i) {
            auto const& viewer = viewers[i];
            auto active = viewer.ready(world);
            if (!active)
                return std::unexpected(std::move(active.error()));
            auto& stat = stats[i];
            bool center = *active;
            if (*active) {
                views |= 1u << i;
                stat.wait = 0;
            } else {
                ++waiting;
                ++stat.viewMisses;
                stat.maxWait = std::max(stat.maxWait, ++stat.wait);
                auto tile = viewer.state->window().center();
                auto ready = world.region_active(RectI::with_size(tile, {1, 1}));
                if (!ready)
                    return std::unexpected(std::move(ready.error()));
                center = *ready;
            }
            if (center)
                centers |= 1u << i;
            else
                ++stat.centerMisses;
            if (i < TRAVELLERS && tick >= finalJump && stat.viewReady < 0) {
                stat.catchupMs += ms;
                if (center && stat.centerReady < 0)
                    stat.centerReady = tick;
                if (*active)
                    stat.viewReady = tick;
            }
        }
        async.add(profile);
        peakWaiting = std::max(peakWaiting, waiting);
        if (auto row =
                Star::print("tick,{},{},{},{},{},{},{},{},{},{},{},"
                            "{},{},{},{},{},{},{},{},{}\n",
                            tick, live, ms, profile.baseTiles, profile.borderTiles,
                            profile.timings[std::size_t(Stage::Micro)].calls,
                            profile.timings[std::size_t(Stage::Finalize)].calls,
                            details.activatedActors, centers, views,
                            self_ms(profile, Stage::Population),
                            self_ms(profile, Stage::Base), self_ms(profile, Stage::Micro),
                            self_ms(profile, Stage::Liquid), self_ms(profile, Stage::Finalize),
                            self_ms(profile, Stage::Dungeons), self_ms(profile, Stage::SpawnSearch),
                            self_ms(profile, Stage::SpawnRegion), profile.asyncBudgetUs,
                            profile.asyncSlots);
            !row)
            return row;
        if (tick >= finalJump + 60 && waiting == 0) {
            complete = true;
            break;
        }
    }
    if (auto drained = async.drain(world); !drained)
        return drained;
    for (int i = 0; i < observers; ++i) {
        auto const& stat = stats[i];
        auto const& viewer = viewers[i];
        if (auto row = Star::print("viewer,{},slot,{},live,{},last_x,{},center_misses,{},"
                                   "view_misses,{},max_view_wait_ticks,{},center_ready_tick,{},"
                                   "view_ready_tick,{},catchup_ms,{}\n",
                                   viewer.client, i, int(i < TRAVELLERS),
                                   viewer.state->window().center()[0], stat.centerMisses,
                                   stat.viewMisses, stat.maxWait, stat.centerReady, stat.viewReady,
                                   stat.catchupMs);
            !row)
            return row;
    }
    if (complete && savePath) {
        if (auto verified = verify_reload(root, world, *savePath,
                                          std::span(viewers).first<TRAVELLERS>());
            !verified)
            return verified;
    }
    if (auto row = Star::print("summary,ticks,{},wall_ms,{},peak_ms,{},peak_waiting_views,{},"
                               "{},complete,{}\n",
                               ticks, totalMs, peakMs, peakWaiting, async.fields(), int(complete));
        !row)
        return row;
    if (!complete)
        return std::unexpected(StarException("Not all live observers reached complete views"));
    return {};
}

Result run(std::span<String const> argv) {
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
    if (!loader)
        return std::unexpected(std::move(loader.error()));
    using Parameter = std::pair<std::string_view, std::string_view>;
    for (auto [key, help] :
         {Parameter{"budget", "actor budget in us (default 2000, 0 synchronous)"},
          {"terrain", "generation budget in us (default 6000, 0 fixed cadence)"},
          {"async", "asynchronous sector generation (default 1, 0 disabled)"},
          {"route", "walk (default), teleport, forest, multi or stress"},
          {"seed", "world and villager seed (default 1234)"}}) {
        if (auto added = loader->add_parameter(key, key, OptionParser::Optional, help); !added)
            return added;
    }
    auto parsed = loader->command_parse_or_die(argv);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto& [settings, options] = *parsed;
    auto budget =
        numeric_option(options, "budget", std::uint64_t{2000}, EmptyParameterList::Reject);
    auto seed = numeric_option(options, "seed", std::uint64_t{1234}, EmptyParameterList::Reject);
    auto terrain = numeric_option(options, "terrain", std::uint64_t{6000}, EmptyParameterList::Reject);
    if (!terrain)
        return std::unexpected(std::move(terrain.error()));
    if (!std::in_range<unsigned>(*terrain))
        return std::unexpected(StarException("Terrain budget exceeds worldserver.config range"));
    if (!budget || !seed)
        return std::unexpected(!budget ? budget.error() : seed.error());
    if (!std::in_range<unsigned>(*budget))
        return std::unexpected(StarException("Actor budget exceeds worldserver.config range"));
    auto async = numeric_option(options, "async", 1u, EmptyParameterList::Reject);
    if (!async)
        return std::unexpected(std::move(async.error()));
    if (*async > 1)
        return std::unexpected(StarException("Expected -async 0 or 1"));
    auto selected = options.first_parameter("route");
    String route = selected ? selected->get() : String("walk");
    bool multi = route == "multi" || route == "stress";
    if (route != "walk" && route != "teleport" && route != "forest" && !multi)
        return std::unexpected(
            StarException("Expected -route walk, teleport, forest, multi or stress"));

    auto random = RandomService::create();
    if (!random)
        return std::unexpected(std::move(random.error()));
    auto temp = File::temporary_directory(**random);
    if (!temp)
        return std::unexpected(std::move(temp.error()));
    auto cleanup = make_scope_exit([&] { (void)File::remove_all(*temp); });
    auto overlay = File::relative_to(*temp, "assets");
    if (auto created = File::create_directory(overlay); !created)
        return created;
    String patch = Star::format(
        R"({{"dungeonActorBudgetUs":{},"worldGenerationBudgetUs":{},"asyncSectorGeneration":{}}})",
        *budget, *terrain, *async != 0);
    if (auto write =
            File::write_file(patch, File::relative_to(overlay, "worldserver.config.patch"));
        !write)
        return write;
    settings.assetSources.push_back(std::move(overlay));
    settings.storageDirectory = File::relative_to(*temp, "storage");
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    settings.runtimeConfigFile.reset();
    settings.logFile.reset();
    auto created = Root::create(std::move(settings));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto& root = **created;
    if (auto loaded = root.fully_load(); !loaded)
        return loaded;
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto effective = (*assets)->json("/worldserver.config:dungeonActorBudgetUs");
    if (!effective)
        return std::unexpected(std::move(effective.error()));
    if (*effective != Json(*budget))
        return std::unexpected(StarException("Private actor budget override did not take effect"));
    auto configured = (*assets)->json("/worldserver.config:worldGenerationBudgetUs");
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    if (*configured != Json(*terrain))
        return std::unexpected(StarException("Private terrain budget override did not take effect"));
    auto enabled = (*assets)->json("/worldserver.config:asyncSectorGeneration");
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    if (*enabled != Json(*async != 0))
        return std::unexpected(StarException("Private async sector override did not take effect"));
    if (auto row = Star::print("route,{},seed,{},budget_us,{},terrain_us,{},async,{}\n", route,
                               *seed, *budget, *terrain, *async);
        !row)
        return row;
    generation::gProfile.emplace();
    generation::gDetails.emplace();
    std::optional<String> savePath;
    if (route == "stress")
        savePath = File::relative_to(*temp, "stress.world");
    auto server = create_world(root, route == "forest" || multi, *seed, savePath);
    if (!server)
        return std::unexpected(std::move(server.error()));
    (*server)->set_spawning_enabled(false);
    auto result = multi ? measure_multi(root, **server, savePath)
                        : measure(root, **server, route, *seed);
    generation::gDetails.reset();
    generation::gProfile.reset();
    for (auto client : (*server)->client_ids()) {
        if (auto removed = (*server)->remove_client(client); !removed && result)
            result = std::unexpected(std::move(removed.error()));
    }
    if (auto closed = (*server)->close(); !closed && result)
        return closed;
    return result;
}
}  // namespace

int main(int argc, char** argv) {
    auto runtime = NativeRuntime::create();
    auto result =
        runtime ? run(native_arguments(argc, argv)) : std::unexpected(std::move(runtime.error()));
    if (!result) {
        (void)Star::print(*stderr, "{}\n",
                          Star::output_exception(ExceptionDiagnostic(result.error()), true));
        return 1;
    }
    return 0;
}
