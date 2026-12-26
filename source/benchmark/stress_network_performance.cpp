#include <benchmark/benchmark.h>

import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.casting;
import star.collision_block;
import star.data_stream;
import star.data_stream_devices;
import star.engine_kernel;
import star.entity;
import star.entity_factory;
import star.entity_map;
import star.entity_registry;
import star.execution;
import star.file;
import star.format;
import star.game_types;
import star.host_address;
import star.json;
import star.liquid_types;
import star.list;
import star.logging;
import star.lua;
import star.map;
import star.material_database;
import star.material_types;
import star.motion_storage;
import star.net_compatibility;
import star.net_packets;
import star.net_packet_socket;
import star.npc;
import star.npc_database;
import star.particle;
import star.particle_manager;
import star.performance;
import star.performance_benchmarks;
import star.projectile;
import star.projectile_database;
import star.rect;
import star.root;
import star.stress_benchmarks;
import star.simulation_batches;
import star.string;
import star.tcp;
import star.tile_modification;
import star.tile_sector_array;
import star.universe_connection;
import star.vector;
import star.warping;
import star.world_client_state;
import star.world_generation;
import star.world_geometry;
import star.world_server;
import star.world_simulation;
import star.world_template;
import star.world_tiles;

void benchmark_spatial_trace(benchmark::State& state, std::span<Star::RectF const> trace, int count,
                             bool hybrid);

namespace Star {
struct WorldServerTestAccess {
    static std::size_t accepted_islands(WorldServer const& world) {
        return WorldReplayAccess::entities(world).registry().motion().acceptedIslands_;
    }
    static void serial_motion(WorldServer& world) {
        world.motionBatches_ = {};
    }
    static void schedule(WorldServer& world, ExecutionRuntime& runtime) {
        world.motionBatches_ = SimulationBatches(runtime).shared_world();
    }
    static auto motion_counts(WorldServer const& world) {
        auto const& motion = WorldReplayAccess::entities(world).registry().motion();
        return std::tuple{motion.predictions_.size(), motion.acceptedPredictions_,
                          motion.directCommits_, motion.reusedPredictions_};
    }
    static void motion_plan(benchmark::State& state, PerformanceBenchmarkSession& session,
                            WorldServer& world, float dt, bool packed) {
        auto& motion = world.worldState_.entities->registry().motion();
        auto count = motion.handles().size();
        // Exercise both kernels even when whole-world dispatch would use the
        // owner path. This fixture never commits the scratch predictions.
        motion.predictionDt_ = dt;
        motion.predictionGeometry_ = world.geometry();
        motion.predictions_.resize(count);
        // Same staging storage and inputs on one thread; exclude dispatch and
        // validation. The full EntityTick rows separately include both owners.
        (void)motion.prepare_range_(0, count, false);
        auto reference = motion.predictions_;
        std::size_t lanes = 0;
        for (auto _ : state) {
            (void)_;
            lanes = motion.prepare_range_(0, count, packed);
            benchmark::ClobberMemory();
        }
        for (std::size_t i = 0; i < count; ++i) {
            auto const& a = reference[i];
            auto const& b = motion.predictions_[i];
            if (a.handle != b.handle || a.version != b.version || a.velocity != b.velocity ||
                a.integration.steps != b.integration.steps ||
                a.integration.movement != b.integration.movement ||
                a.integration.path != b.integration.path)
                return session.fail(state, "Packed and scalar flight plans differ");
        }
        if (packed && !lanes)
            return session.fail(state, "No packed flights in free-flight fixture");
        state.counters["packed_rows"] = double(lanes);
        state.SetItemsProcessed(state.iterations() * count);
    }
};

struct ParticleBenchmarkAccess {
    static std::expected<void, StarException> update(ParticleManager& manager, float dt,
                                                     RectF const& view, SimulationBatches batches,
                                                     std::size_t grain) {
        return manager.update_(dt, view, 0, batches, grain);
    }
};
namespace {

constexpr float STRESS_DT = 1.0f / 60.0f;
constexpr unsigned STRESS_TICKS = 8;
constexpr std::uint64_t STRESS_WORLD_SEED = 0x5354524553534e57ULL;

enum class StressNetworkMode {
    Clients,
    Entities,
    FastMovement,
    SlowPeer,
    Congestion,
    Reconnection,
    CpuContention
};

struct NetworkStressConfig {
    StressNetworkMode mode = StressNetworkMode::Clients;
    unsigned clients = 4;
    unsigned entities = 64;
    unsigned backgroundFlights = 64;
    unsigned movingStride = 1;
    unsigned sweepTicks = 100;
    bool accelerated = false;
};

bool is_backpressured(StressNetworkMode mode) {
    return mode == StressNetworkMode::SlowPeer || mode == StressNetworkMode::Congestion;
}

std::string_view mode_label(StressNetworkMode mode) {
    switch (mode) {
        case StressNetworkMode::Clients:
            return "snapshot clients";
        case StressNetworkMode::Entities:
            return "visible moving entities";
        case StressNetworkMode::FastMovement:
            return "600 tiles/s entities and sweeping windows";
        case StressNetworkMode::SlowPeer:
            return "one blocked peer, healthy peers drained";
        case StressNetworkMode::Congestion:
            return "all peers blocked behind send watermarks";
        case StressNetworkMode::Reconnection:
            return "one disconnect/reconnect per tick";
        case StressNetworkMode::CpuContention:
            return "shared CPU scheduler with background world load";
    }
    return "network stress";
}

using PacketList = List<std::shared_ptr<Packet>>;

struct IncomingQueues {
    std::mutex mutex;
    std::condition_variable changed;
    std::unordered_map<ConnectionId, PacketList> queues;
};

struct ThrottleControl {
    std::atomic<bool> blockWrites{false};
    std::atomic<std::uint64_t> blockedCalls{0};
};

class ThrottledPacketSocket final : public PacketSocket {
public:
    ThrottledPacketSocket(std::unique_ptr<PacketSocket> inner,
                          std::shared_ptr<ThrottleControl> control)
        : inner_(std::move(inner)),
          control_(std::move(control)) {}

    bool is_open() const override {
        return inner_->is_open();
    }

    void close() override {
        inner_->close();
    }

    std::expected<void, StarException> send_packets(PacketList packets) override {
        return inner_->send_packets(std::move(packets));
    }

    bool supports_prepared_send() const noexcept override {
        return inner_->supports_prepared_send();
    }

    std::expected<PreparedPacketBatch, StarException> prepare_packets(PacketList packets) override {
        return inner_->prepare_packets(std::move(packets));
    }

    std::expected<void, StarException> send_prepared(PreparedPacketBatch const& batch,
                                                     bool encodeStreamNow = false) override {
        return inner_->send_prepared(batch, encodeStreamNow);
    }

    std::size_t pending_send_bytes() const override {
        return inner_->pending_send_bytes();
    }

    std::expected<List<std::shared_ptr<Packet>>, StarException> receive_packets() override {
        return inner_->receive_packets();
    }

    bool sent_packets_pending() const override {
        return inner_->sent_packets_pending();
    }

    std::expected<bool, StarException> write_data() override {
        if (blocked_())
            return false;
        return inner_->write_data();
    }

    std::expected<bool, StarException> write_data_bounded(std::size_t byteBudget) override {
        if (blocked_())
            return false;
        return inner_->write_data_bounded(byteBudget);
    }

    std::expected<bool, StarException> read_data() override {
        return inner_->read_data();
    }

    std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override {
        return inner_->wait_for_data(writable, deadline);
    }

    std::optional<PacketStats> incoming_stats() const override {
        return inner_->incoming_stats();
    }

    std::optional<PacketStats> outgoing_stats() const override {
        return inner_->outgoing_stats();
    }

    void set_net_rules(NetCompatibilityRules rules) override {
        inner_->set_net_rules(rules);
    }

    NetCompatibilityRules net_rules() const override {
        return inner_->net_rules();
    }
private:
    bool blocked_() const {
        if (!control_->blockWrites.load(std::memory_order_acquire))
            return false;
        control_->blockedCalls.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    std::unique_ptr<PacketSocket> inner_;
    std::shared_ptr<ThrottleControl> control_;
};

struct StressClient {
    ConnectionId id = 0;
    NetCompatibilityRules rules;
    std::shared_ptr<WorldClientState> state;
    std::unique_ptr<UniverseConnection> connection;
    std::shared_ptr<ThrottleControl> throttle;
    std::unordered_map<EntityId, std::shared_ptr<Entity>> entities;
    std::uint64_t pendingPackets = 0;
    unsigned index = 0;
};

struct CpuLoad {
    struct Gate {
        std::mutex mutex;
        std::condition_variable changed;
        bool go = false;
        bool stop = false;
    };

    CpuLoad() = default;
    CpuLoad(CpuLoad const&) = delete;
    CpuLoad& operator=(CpuLoad const&) = delete;

    ~CpuLoad() {
        stop_and_join();
        for (auto& world : worlds)
            if (world)
                (void)world->close();
    }

    std::expected<std::shared_ptr<WorldServer>, StarException> make_world(Root& root,
                                                                          unsigned flights) {
        auto file = File::ephemeral_file(root.random());
        if (!file)
            return std::unexpected(std::move(file.error()));
        auto worldTemplate = WorldTemplate::create(root, Vec2U(2048, 2048));
        if (!worldTemplate)
            return std::unexpected(std::move(worldTemplate.error()));
        auto stored = (*worldTemplate)->store();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        auto seeded = stored->set("seed", Json(std::uint64_t(STRESS_WORLD_SEED)));
        if (!seeded)
            return std::unexpected(std::move(seeded.error()));
        auto deterministic = WorldTemplate::create(root, *seeded);
        if (!deterministic)
            return std::unexpected(std::move(deterministic.error()));
        auto world = WorldServer::create(root, *deterministic, std::move(*file));
        if (!world)
            return std::unexpected(std::move(world.error()));
        (*world)->set_spawning_enabled(false);
        (*world)->set_tile_protection_enabled(false);
        auto generated = (*world)->generate_region(RectI(960, 960, 1024, 1024));
        if (!generated) {
            (void)(*world)->close();
            return std::unexpected(std::move(generated.error()));
        }
        auto database = root.content().get<ProjectileDatabase>();
        if (!database) {
            (void)(*world)->close();
            return std::unexpected(std::move(database.error()));
        }
        auto projectileConfig = Json::parse(
            R"({"timeToLive":3600,"power":0,"onlyHitTerrain":true,"scripts":[],"periodicActions":[],"actionOnCollide":[],"actionOnReap":[],"actionOnHit":[],"actionOnTimeout":[],"movementSettings":{"collisionEnabled":false,"gravityEnabled":false,"frictionEnabled":false}})");
        if (!projectileConfig) {
            (void)(*world)->close();
            return std::unexpected(std::move(projectileConfig.error()));
        }
        if (flights > 64) {
            projectileConfig = projectileConfig->set("acceleration", Json(1.0f));
            if (!projectileConfig) {
                (void)(*world)->close();
                return std::unexpected(std::move(projectileConfig.error()));
            }
        }
        for (unsigned i = 0; i < flights; ++i) {
            auto projectile = (*database)->create_projectile("grenade", *projectileConfig);
            if (!projectile) {
                (void)(*world)->close();
                return std::unexpected(std::move(projectile.error()));
            }
            auto position =
                flights > 64
                    ? Vec2F(961.0f + float(i % 64) * 0.875f, 961.0f + float(i / 64) * 0.875f)
                    : Vec2F(970.0f + float(i % 8) * 2.0f, 972.0f + float(i / 8) * 2.0f);
            (*projectile)->set_initial_position(position);
            (*projectile)->set_initial_velocity(Vec2F(8.0f, 0.0f));
            (*projectile)->set_source_entity(NULL_ENTITY_ID, false);
            auto added = (*world)->add_entity(*projectile);
            if (!added) {
                (void)(*world)->close();
                return std::unexpected(std::move(added.error()));
            }
        }
        return *world;
    }

    std::expected<void, StarException> start(Root& root, unsigned count, unsigned flights) {
        completed.resize(count);
        for (unsigned i = 0; i < count; ++i) {
            auto world = make_world(root, flights);
            if (!world)
                return std::unexpected(std::move(world.error()));
            worlds.push_back(std::move(*world));
        }
        threads.reserve(worlds.size());
        for (auto const& world : worlds) {
            threads.emplace_back([this, world, index = threads.size(),
                                  &budget = root.kernel().execution().world_budget()] {
                {
                    std::unique_lock lock(gate.mutex);
                    gate.changed.wait(lock, [&] { return gate.go || gate.stop; });
                    if (gate.stop)
                        return;
                }
                for (;;) {
                    {
                        std::unique_lock lock(gate.mutex);
                        if (gate.stop)
                            return;
                    }
                    WorldBudget::Turn turn(budget, false, {});
                    auto updated = world->update(STRESS_DT);
                    if (!updated) {
                        std::lock_guard lock(errorMutex);
                        if (error.empty())
                            error = updated.error().what();
                        {
                            std::lock_guard gateLock(gate.mutex);
                            gate.stop = true;
                        }
                        gate.changed.notify_all();
                        return;
                    }
                    ++completed[index];
                }
            });
        }
        return {};
    }

    void start_measured() {
        {
            std::lock_guard lock(gate.mutex);
            gate.go = true;
        }
        gate.changed.notify_all();
    }

    void stop_and_join() {
        {
            std::lock_guard lock(gate.mutex);
            gate.stop = true;
        }
        gate.changed.notify_all();
        for (auto& thread : threads)
            if (thread.joinable())
                thread.join();
        threads.clear();
    }

    std::string take_error() {
        std::lock_guard lock(errorMutex);
        return error;
    }

    std::vector<std::shared_ptr<WorldServer>> worlds;
    std::vector<std::thread> threads;
    Gate gate;
    // Each world owns one counter until join. No hot shared atomic.
    std::vector<std::uint64_t> completed;
    std::mutex errorMutex;
    std::string error;
};

struct NetworkFixture {
    std::shared_ptr<WorldServer> world;
    std::vector<StressClient> clients;
    std::shared_ptr<UniverseConnectionServer> connections;
    std::shared_ptr<IncomingQueues> incoming;
    std::shared_ptr<EntityFactory const> factory;
    std::vector<EntityId> presence;
    std::unique_ptr<CpuLoad> cpuLoad;
    std::uint64_t packets = 0;
    std::uint64_t delivered = 0;
    std::uint64_t creates = 0;
    std::uint64_t destroys = 0;
    std::uint64_t deltas = 0;
    std::uint64_t deltaBytes = 0;
    std::uint64_t sectors = 0;
    std::uint64_t liquids = 0;
    std::uint64_t stepPackets = 0;
    std::uint64_t entityUpdatePackets = 0;
    std::uint64_t tileUpdatePackets = 0;
    std::uint64_t otherPackets = 0;
    std::uint64_t clientPackets = 0;
    std::uint64_t reconnectCount = 0;
    std::uint64_t maxPendingBytes = 0;
    std::uint64_t pausedObservations = 0;
};

std::uint64_t blocked_write_calls(NetworkFixture const& fixture) {
    std::uint64_t result = 0;
    for (auto const& client : fixture.clients)
        result += client.throttle->blockedCalls.load(std::memory_order_relaxed);
    return result;
}

unsigned grid_size(unsigned count) {
    unsigned width = 1;
    while (width * width < count)
        ++width;
    return width;
}

RectI stress_window(StressNetworkMode mode, unsigned index, unsigned tick) {
    if (mode == StressNetworkMode::Entities)
        return RectI::with_size(Vec2I(896, 896), Vec2I(192, 192));
    if (mode == StressNetworkMode::FastMovement) {
        unsigned phase = (tick + index % 4) % 4;
        return RectI::with_size(Vec2I(960 + static_cast<int>(phase) * 192, 960), Vec2I(128, 96));
    }
    int offset = tick % 2 ? 512 : 0;
    return RectI::with_size(Vec2I(960 + offset + static_cast<int>(index % 4) * 8, 960),
                            Vec2I(128, 96));
}

constexpr unsigned ENTITY_TICKS = 100;

RectI stress_region(StressNetworkMode mode, unsigned count, unsigned sweepTicks) {
    if (mode == StressNetworkMode::Entities) {
        // Keep every swept lane inside generated sectors. WorldStorage
        // retires nonpersistent entities that enter unloaded sectors.
        int end = 910 + static_cast<int>(grid_size(count));
        int travel = static_cast<int>(std::ceil(40.f * STRESS_DT * sweepTicks));
        return RectI(864, 864, std::max(1088, end + travel + 4), std::max(1088, end + 4));
    }
    if (mode == StressNetworkMode::FastMovement)
        return RectI(896, 896, 1728, 1152);
    return RectI(896, 896, 1664, 1152);
}

Vec2F stress_entity_position(StressNetworkMode mode, unsigned index, unsigned count) {
    if (mode == StressNetworkMode::Entities) {
        unsigned const grid = grid_size(count);
        return Vec2F(910.0f + static_cast<float>(index % grid),
                     910.0f + static_cast<float>(index / grid));
    }
    if (mode == StressNetworkMode::FastMovement)
        return Vec2F(964.0f + static_cast<float>(index % 16) * 10.0f,
                     972.0f + static_cast<float>(index / 16) * 16.0f);
    unsigned const grid = grid_size(count);
    float const spacing = grid <= 8 ? 4.0f : grid <= 16 ? 2.0f : 1.0f;
    float const startX = 1024.0f - float(grid - 1) * spacing * 0.5f;
    float const startY = 1004.0f - float(grid - 1) * spacing * 0.5f;
    return Vec2F(startX + float(index % grid) * spacing, startY + float(index / grid) * spacing);
}

Vec2F stress_entity_velocity(StressNetworkMode mode) {
    if (mode == StressNetworkMode::FastMovement)
        return Vec2F(600.0f, 0.0f);
    if (mode == StressNetworkMode::Entities)
        return Vec2F(40.0f, 0.0f);
    return Vec2F(8.0f, 0.0f);
}

std::expected<PacketList, StarException>
take_incoming(NetworkFixture& fixture, ConnectionId id, std::size_t expected,
              std::chrono::steady_clock::time_point deadline) {
    std::unique_lock lock(fixture.incoming->mutex);
    bool ready = fixture.incoming->changed.wait_until(lock, deadline, [&] {
        auto found = fixture.incoming->queues.find(id);
        return found != fixture.incoming->queues.end() && found->second.size() >= expected;
    });
    if (!ready)
        return std::unexpected(
            StarException("Stress network fixture timed out waiting for client packets"));
    auto found = fixture.incoming->queues.find(id);
    auto packets = std::move(found->second);
    fixture.incoming->queues.erase(found);
    if (packets.size() != expected)
        return std::unexpected(
            StarException("Stress network fixture received an unexpected packet count"));
    return packets;
}

std::expected<void, StarException> send_client_packets(UniverseConnection& connection,
                                                       PacketList packets) {
    auto pushed = connection.push(std::move(packets));
    if (!pushed)
        return std::unexpected(std::move(pushed.error()));
    auto sent = connection.send_all(5000);
    if (!sent)
        return std::unexpected(std::move(sent.error()));
    if (!*sent)
        return std::unexpected(StarException("Stress client packet send timed out"));
    return {};
}

struct ConnectionEnds {
    std::unique_ptr<UniverseConnection> server;
    std::unique_ptr<UniverseConnection> client;
};

std::expected<ConnectionEnds, StarException>
open_stress_connection(Root& root, NetCompatibilityRules rules,
                       std::shared_ptr<ThrottleControl> throttle) {
    auto listener = TcpSocket::listen(root.logger(), {HostAddress::localhost(), 0});
    if (!listener)
        return std::unexpected(std::move(listener.error()));
    auto nonblocking = (*listener)->set_non_blocking(true);
    if (!nonblocking)
        return std::unexpected(std::move(nonblocking.error()));
    auto outgoing = TcpSocket::connect_to((*listener)->local_address());
    if (!outgoing)
        return std::unexpected(std::move(outgoing.error()));
    auto ready = (*listener)->wait_for_data(false, std::chrono::steady_clock::now() +
                                                       std::chrono::seconds(5));
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto incoming = (*listener)->accept(root.logger());
    if (!incoming)
        return std::unexpected(std::move(incoming.error()));
    if (!*incoming)
        return std::unexpected(
            StarException("Stress benchmark loopback connection was not accepted"));
    auto serverSocket = TcpPacketSocket::open(root.logger(), std::move(*incoming));
    if (!serverSocket)
        return std::unexpected(std::move(serverSocket.error()));
    auto clientSocket = TcpPacketSocket::open(root.logger(), std::move(*outgoing));
    if (!clientSocket)
        return std::unexpected(std::move(clientSocket.error()));
    (*serverSocket)->set_net_rules(rules);
    (*clientSocket)->set_net_rules(rules);
    std::unique_ptr<PacketSocket> wrapped =
        std::make_unique<ThrottledPacketSocket>(std::move(*serverSocket), std::move(throttle));
    return ConnectionEnds{std::make_unique<UniverseConnection>(std::move(wrapped)),
                          std::make_unique<UniverseConnection>(std::move(*clientSocket))};
}

std::expected<void, StarException> apply_incoming(NetworkFixture& fixture, ConnectionId id,
                                                  PacketList packets) {
    auto handled = fixture.world->handle_incoming_packets(id, packets);
    if (!handled)
        return std::unexpected(std::move(handled.error()));
    fixture.clientPackets += packets.size();
    return {};
}

std::expected<void, StarException> decode_delivered(StressClient& client, NetworkFixture& fixture,
                                                    PacketList const& packets) {
    for (auto const& packet : packets) {
        if (client.pendingPackets == 0)
            return std::unexpected(
                StarException("Stress network client received an untracked packet"));
        --client.pendingPackets;
        ++fixture.delivered;
        if (auto create = as<EntityCreatePacket>(packet)) {
            if (client.entities.contains(create->entityId))
                return std::unexpected(
                    StarException("Stress network client received a duplicate entity create"));
            auto entity = fixture.factory->net_load_entity(create->entityType, create->storeData,
                                                           client.rules);
            if (!entity)
                return std::unexpected(std::move(entity.error()));
            auto read = (*entity)->read_net_state(create->firstNetState, 0.0f, client.rules);
            if (!read)
                return std::unexpected(std::move(read.error()));
            client.entities.emplace(create->entityId, std::move(*entity));
            ++fixture.creates;
        } else if (auto update = as<EntityUpdateSetPacket>(packet)) {
            ++fixture.entityUpdatePackets;
            for (auto const& [id, delta] : update->deltas) {
                auto found = client.entities.find(id);
                if (found == client.entities.end())
                    return std::unexpected(
                        StarException("Stress network delta arrived before entity creation"));
                auto read = found->second->read_net_state(delta, 0.0f, client.rules);
                if (!read)
                    return std::unexpected(std::move(read.error()));
                ++fixture.deltas;
                fixture.deltaBytes += delta.size();
            }
        } else if (auto destroy = as<EntityDestroyPacket>(packet)) {
            if (client.entities.erase(destroy->entityId) != 1)
                return std::unexpected(
                    StarException("Stress network destroy arrived for an unknown entity"));
            ++fixture.destroys;
        } else if (packet->type() == PacketType::TileArrayUpdate) {
            ++fixture.sectors;
        } else if (packet->type() == PacketType::TileLiquidUpdate) {
            ++fixture.liquids;
        } else if (packet->type() == PacketType::StepUpdate) {
            ++fixture.stepPackets;
        } else if (packet->type() == PacketType::TileUpdate) {
            ++fixture.tileUpdatePackets;
        } else {
            ++fixture.otherPackets;
        }
    }
    return {};
}

std::expected<void, StarException> consume_client(StressClient& client, NetworkFixture& fixture,
                                                  std::chrono::steady_clock::time_point deadline) {
    while (client.pendingPackets != 0) {
        auto received = client.connection->receive();
        if (!received)
            return std::unexpected(std::move(received.error()));
        bool got = *received;
        if (got) {
            auto pulled = client.connection->pull();
            if (!pulled)
                return std::unexpected(std::move(pulled.error()));
            auto decoded = decode_delivered(client, fixture, *pulled);
            if (!decoded)
                return std::unexpected(std::move(decoded.error()));
        }
        if (client.pendingPackets == 0)
            break;
        if (!client.connection->is_open())
            return std::unexpected(
                StarException::format("Client {} disconnected with {} packets outstanding",
                                      client.id, client.pendingPackets));
        if (std::chrono::steady_clock::now() >= deadline)
            return std::unexpected(
                StarException("Stress network client timed out draining packets"));
        if (!got) {
            auto ready = client.connection->receive_any(1);
            if (!ready)
                return std::unexpected(std::move(ready.error()));
            if (*ready) {
                auto pulled = client.connection->pull();
                if (!pulled)
                    return std::unexpected(std::move(pulled.error()));
                auto decoded = decode_delivered(client, fixture, *pulled);
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
            }
        }
    }
    return {};
}

std::expected<StressClient, StarException> create_stress_client(NetworkFixture& fixture, Root& root,
                                                                NetworkStressConfig const& config,
                                                                unsigned index, ConnectionId id,
                                                                RectI initialWindow) {
    NetCompatibilityRules rules(index % 2 ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION);
    auto throttle = std::make_shared<ThrottleControl>();
    auto ends = open_stress_connection(root, rules, throttle);
    if (!ends)
        return std::unexpected(std::move(ends.error()));
    auto connectionAdded = fixture.connections->add_connection(id, std::move(*ends->server));
    if (!connectionAdded)
        return std::unexpected(std::move(connectionAdded.error()));
    auto added =
        fixture.world->add_client(id, SpawnTargetPosition(Vec2F(1024, 1024)), false, false, rules);
    if (!added)
        return std::unexpected(std::move(added.error()));
    if (!*added)
        return std::unexpected(
            StarException("Stress network client could not be added to the world"));

    auto stateResult = WorldClientState::create(root);
    if (!stateResult)
        return std::unexpected(std::move(stateResult.error()));
    auto state = *stateResult;
    state->set_net_compatibility_rules(rules);
    state->set_player(fixture.presence[0]);
    List<EntityId> presence;
    for (auto id : fixture.presence)
        presence.push_back(id);
    state->set_client_presence_entities(std::move(presence));
    state->set_window(initialWindow);
    auto delta = state->write_delta();
    if (!delta)
        return std::unexpected(std::move(delta.error()));

    StressClient client;
    client.id = id;
    client.rules = rules;
    client.state = state;
    client.connection = std::move(ends->client);
    client.throttle = throttle;
    client.index = index;
    client.entities.reserve(static_cast<std::size_t>(config.entities) * 2 + 8);

    PacketList initial;
    initial.push_back(std::make_shared<WorldStartAcknowledgePacket>());
    initial.push_back(std::make_shared<WorldClientStateUpdatePacket>(std::move(*delta)));
    auto sent = send_client_packets(*client.connection, std::move(initial));
    if (!sent)
        return std::unexpected(std::move(sent.error()));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    auto packets = take_incoming(fixture, id, 2, deadline);
    if (!packets)
        return std::unexpected(std::move(packets.error()));
    fixture.clientPackets += packets->size();
    auto handled = fixture.world->handle_incoming_packets(id, *packets);
    if (!handled)
        return std::unexpected(std::move(handled.error()));
    return client;
}

std::expected<void, StarException> prepare_client_states(NetworkFixture& fixture, Root& root,
                                                         NetworkStressConfig const& config) {
    for (unsigned i = 0; i < config.clients; ++i) {
        ConnectionId id = MIN_CLIENT_CONNECTION_ID + i;
        auto window = stress_window(config.mode, i, 0);
        auto client = create_stress_client(fixture, root, config, i, id, window);
        if (!client)
            return std::unexpected(std::move(client.error()));
        fixture.clients.push_back(std::move(*client));
    }
    return {};
}

std::expected<void, StarException> push_world_outgoing(NetworkFixture& fixture) {
    for (auto& client : fixture.clients) {
        auto outgoing = fixture.world->get_outgoing_packets(client.id);
        if (!outgoing)
            return std::unexpected(std::move(outgoing.error()));
        std::uint64_t const count = outgoing->size();
        if (count == 0)
            continue;
        auto sent = fixture.connections->send_packets(client.id, std::move(*outgoing));
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        client.pendingPackets += count;
        fixture.packets += count;
    }
    return {};
}

void observe_connections(NetworkFixture& fixture) {
    for (auto const& client : fixture.clients) {
        auto status = fixture.connections->connection_status(client.id);
        if (!status)
            continue;
        fixture.maxPendingBytes =
            std::max(fixture.maxPendingBytes, static_cast<std::uint64_t>(status->pendingSendBytes));
        if (status->sendPaused)
            ++fixture.pausedObservations;
    }
}

std::expected<void, StarException> prepare_empty_stress_world(NetworkFixture& fixture, Root& root,
                                                              StressNetworkMode mode,
                                                              unsigned count = 0,
                                                              unsigned sweepTicks = ENTITY_TICKS) {
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto worldTemplate = WorldTemplate::create(root, Vec2U(2048, 2048));
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    auto stored = (*worldTemplate)->store();
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    auto seeded = stored->set("seed", Json(std::uint64_t(STRESS_WORLD_SEED)));
    if (!seeded)
        return std::unexpected(std::move(seeded.error()));
    auto deterministic = WorldTemplate::create(root, *seeded);
    if (!deterministic)
        return std::unexpected(std::move(deterministic.error()));
    auto world = WorldServer::create(root, *deterministic, std::move(*storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    fixture.world = std::move(*world);
    fixture.world->set_spawning_enabled(false);
    fixture.world->set_tile_protection_enabled(false);
    auto fidelity = fixture.world->set_fidelity(WorldServerFidelity::High);
    if (!fidelity)
        return std::unexpected(std::move(fidelity.error()));
    auto generated = fixture.world->generate_region(stress_region(mode, count, sweepTicks));
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    return {};
}

std::expected<void, StarException> prepare_stress_world(NetworkFixture& fixture, Root& root,
                                                        NetworkStressConfig const& config) {
    if (auto prepared = prepare_empty_stress_world(fixture, root, config.mode, config.entities,
                                                   config.sweepTicks);
        !prepared)
        return prepared;
    auto projectiles = root.content().get<ProjectileDatabase>();
    if (!projectiles)
        return std::unexpected(std::move(projectiles.error()));
    auto projectileConfig = Json::parse(
        R"({"timeToLive":3600,"power":0,"onlyHitTerrain":true,"scripts":[],"periodicActions":[],"actionOnCollide":[],"actionOnReap":[],"actionOnHit":[],"actionOnTimeout":[],"movementSettings":{"collisionEnabled":false,"gravityEnabled":false,"frictionEnabled":false}})");
    if (!projectileConfig)
        return std::unexpected(std::move(projectileConfig.error()));
    if (config.accelerated) {
        projectileConfig = projectileConfig->set("acceleration", 4.f);
        if (!projectileConfig)
            return std::unexpected(std::move(projectileConfig.error()));
    }
    for (unsigned i = 0; i < config.entities; ++i) {
        auto projectile = (*projectiles)->create_projectile("grenade", *projectileConfig);
        if (!projectile)
            return std::unexpected(std::move(projectile.error()));
        auto position = stress_entity_position(config.mode, i, config.entities);
        // Keep large replication sweeps fully inside the same client window
        // without changing the simulation-only benchmark's unit spacing.
        if (config.clients && config.mode == StressNetworkMode::Entities &&
            config.entities > 10000) {
            Vec2F origin(910, 910);
            position = origin + (position - origin) * 0.5f;
        }
        (*projectile)->set_initial_position(position);
        (*projectile)
            ->set_initial_velocity(config.movingStride && i % config.movingStride == 0
                                       ? stress_entity_velocity(config.mode)
                                       : Vec2F{});
        (*projectile)->set_source_entity(NULL_ENTITY_ID, false);
        auto added = fixture.world->add_entity(*projectile);
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (!config.clients || fixture.presence.size() < 4)
            fixture.presence.push_back((*projectile)->entity_id());
    }
    return {};
}

std::expected<void, StarException> prepare_network_fixture(NetworkFixture& fixture, Root& root,
                                                           NetworkStressConfig const& config) {
    if (auto prepared = prepare_stress_world(fixture, root, config); !prepared)
        return prepared;
    auto factory = root.content().get<EntityFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    fixture.factory = std::move(*factory);

    fixture.incoming = std::make_shared<IncomingQueues>();
    auto const incoming = fixture.incoming;
    auto scheduler = root.kernel().execution().scheduler(ExecutionDomain::Cpu);
    if (!scheduler)
        return std::unexpected(std::move(scheduler.error()));
    UniverseConnectionServer::SendLimits limits;
    if (is_backpressured(config.mode)) {
        limits.lowWatermarkBytes = 64;
        limits.highWatermarkBytes = 256;
        limits.hardLimitBytes = 16u << 20;
    }
    unsigned const hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned const workerCount = config.mode == StressNetworkMode::CpuContention
                                     ? std::clamp(hardware, 2u, 8u)
                                     : (config.clients >= 64 ? 4u : 2u);
    auto connections = UniverseConnectionServer::create(
        root.logger(),
        [incoming](UniverseConnectionServer&, ConnectionId id,
                   PacketList packets) -> std::expected<void, StarException> {
            {
                std::lock_guard lock(incoming->mutex);
                auto& queue = incoming->queues[id];
                queue.append_range(std::move(packets));
            }
            incoming->changed.notify_all();
            return {};
        },
        workerCount, limits, *scheduler);
    if (!connections)
        return std::unexpected(std::move(connections.error()));
    fixture.connections = std::move(*connections);

    fixture.clients.reserve(config.clients);
    auto preparedClients = prepare_client_states(fixture, root, config);
    if (!preparedClients)
        return std::unexpected(std::move(preparedClients.error()));

    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    for (;;) {
        auto before = fixture.creates;
        auto updated = fixture.world->update(STRESS_DT);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        auto pushed = push_world_outgoing(fixture);
        if (!pushed)
            return std::unexpected(std::move(pushed.error()));
        for (auto& client : fixture.clients) {
            auto consumed = consume_client(client, fixture, deadline);
            if (!consumed)
                return std::unexpected(std::move(consumed.error()));
        }
        if (config.mode != StressNetworkMode::Entities ||
            std::ranges::all_of(fixture.clients, [&](auto const& client) {
                return client.entities.size() == config.entities;
            }))
            break;
        if (fixture.creates == before || std::chrono::steady_clock::now() >= deadline)
            return std::unexpected(StarException("Initial replica admission stalled"));
    }

    if (config.mode == StressNetworkMode::CpuContention) {
        fixture.cpuLoad = std::make_unique<CpuLoad>();
        unsigned const loadThreads = std::clamp(hardware / 2, 1u, 4u);
        auto started = fixture.cpuLoad->start(root, loadThreads, config.backgroundFlights);
        if (!started)
            return std::unexpected(std::move(started.error()));
    }

    fixture.deltaBytes = 0;
    fixture.packets = fixture.delivered = fixture.creates = fixture.destroys = fixture.deltas =
        fixture.sectors = fixture.liquids = fixture.stepPackets = fixture.entityUpdatePackets =
            fixture.tileUpdatePackets = fixture.otherPackets = fixture.clientPackets =
                fixture.reconnectCount = fixture.maxPendingBytes = fixture.pausedObservations = 0;
    return {};
}

std::expected<void, StarException> send_client_state(StressClient& client, StressNetworkMode mode,
                                                     unsigned tick) {
    client.state->set_window(stress_window(mode, client.index, tick));
    auto delta = client.state->write_delta();
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    PacketList packets;
    packets.push_back(std::make_shared<WorldClientStateUpdatePacket>(std::move(*delta)));
    auto sent = send_client_packets(*client.connection, std::move(packets));
    if (!sent)
        return std::unexpected(std::move(sent.error()));
    return {};
}

std::expected<void, StarException>
disconnect_stress_client(NetworkFixture& fixture, unsigned index,
                         std::chrono::steady_clock::time_point deadline) {
    auto& client = fixture.clients[index];
    ConnectionId const id = client.id;
    auto stopped = fixture.world->remove_client(id);
    if (!stopped)
        return std::unexpected(std::move(stopped.error()));
    std::uint64_t const stopCount = stopped->size();
    if (stopCount != 0) {
        auto sent = fixture.connections->send_packets(id, std::move(*stopped));
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        client.pendingPackets += stopCount;
        fixture.packets += stopCount;
        auto consumed = consume_client(client, fixture, deadline);
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
    }
    auto removed = fixture.connections->remove_connection(id);
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    removed->close();
    client.connection->close();
    return {};
}

std::expected<void, StarException> perform_network_tick(NetworkFixture& fixture, Root& root,
                                                        NetworkStressConfig const& config,
                                                        unsigned tick) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    std::optional<unsigned> skipped;
    if (config.mode == StressNetworkMode::Reconnection && !fixture.clients.empty()) {
        unsigned const index = tick % fixture.clients.size();
        ConnectionId const id = fixture.clients[index].id;
        auto disconnected = disconnect_stress_client(fixture, index, deadline);
        if (!disconnected)
            return std::unexpected(std::move(disconnected.error()));
        auto fresh = create_stress_client(fixture, root, config, index, id,
                                          stress_window(config.mode, index, tick));
        if (!fresh)
            return std::unexpected(std::move(fresh.error()));
        fixture.clients[index] = std::move(*fresh);
        ++fixture.reconnectCount;
        skipped = index;
    }

    for (unsigned i = 0; i < fixture.clients.size(); ++i) {
        if (skipped && *skipped == i)
            continue;
        auto sent = send_client_state(fixture.clients[i], config.mode, tick);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    }
    for (unsigned i = 0; i < fixture.clients.size(); ++i) {
        if (skipped && *skipped == i)
            continue;
        auto& client = fixture.clients[i];
        auto packets = take_incoming(fixture, client.id, 1, deadline);
        if (!packets)
            return std::unexpected(std::move(packets.error()));
        auto applied = apply_incoming(fixture, client.id, std::move(*packets));
        if (!applied)
            return std::unexpected(std::move(applied.error()));
    }

    {
        std::optional<WorldBudget::Turn> turn;
        if (fixture.cpuLoad)
            turn.emplace(root.kernel().execution().world_budget(), true, std::stop_token{});
        if (auto updated = fixture.world->update(STRESS_DT); !updated)
            return std::unexpected(std::move(updated.error()));
    }
    auto pushed = push_world_outgoing(fixture);
    if (!pushed)
        return std::unexpected(std::move(pushed.error()));

    if (config.mode == StressNetworkMode::SlowPeer) {
        for (unsigned i = 1; i < fixture.clients.size(); ++i) {
            auto consumed = consume_client(fixture.clients[i], fixture, deadline);
            if (!consumed)
                return std::unexpected(std::move(consumed.error()));
        }
        observe_connections(fixture);
    } else if (config.mode == StressNetworkMode::Congestion) {
        observe_connections(fixture);
    } else {
        for (auto& client : fixture.clients) {
            auto consumed = consume_client(client, fixture, deadline);
            if (!consumed)
                return std::unexpected(std::move(consumed.error()));
        }
    }
    return {};
}

std::expected<void, StarException> finish_backpressured_ticks(NetworkFixture& fixture) {
    auto waitDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (std::chrono::steady_clock::now() < waitDeadline) {
        observe_connections(fixture);
        if (blocked_write_calls(fixture) != 0 && fixture.pausedObservations != 0)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    observe_connections(fixture);
    for (auto& client : fixture.clients)
        client.throttle->blockWrites.store(false, std::memory_order_release);
    auto drainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (auto& client : fixture.clients) {
        auto consumed = consume_client(client, fixture, drainDeadline);
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
    }
    observe_connections(fixture);
    return {};
}

std::expected<void, StarException> validate_network_fixture(NetworkFixture& fixture,
                                                            NetworkStressConfig const& config) {
    if (fixture.packets == 0)
        return std::unexpected(StarException("Stress network tick produced no packets"));
    if (fixture.delivered != fixture.packets)
        return std::unexpected(StarException::format("Stress network delivered {} of {} packets",
                                                     fixture.delivered, fixture.packets));
    for (auto const& client : fixture.clients)
        if (client.pendingPackets != 0)
            return std::unexpected(
                StarException("Stress network client retained undelivered packet expectations"));
    if (fixture.deltas == 0)
        return std::unexpected(StarException("Stress network tick omitted entity deltas"));
    if (is_backpressured(config.mode)) {
        if (blocked_write_calls(fixture) == 0)
            return std::unexpected(
                StarException("Backpressured stress scenario did not block any socket writes"));
        if (fixture.maxPendingBytes == 0)
            return std::unexpected(StarException(
                "Backpressured stress scenario never accumulated pending send bytes"));
    }
    if (config.mode == StressNetworkMode::Reconnection && fixture.reconnectCount != STRESS_TICKS)
        return std::unexpected(
            StarException("Reconnection stress scenario did not reconnect once per tick"));
    if (config.mode == StressNetworkMode::CpuContention) {
        if (!fixture.cpuLoad || std::ranges::min(fixture.cpuLoad->completed) == 0)
            return std::unexpected(StarException(
                "CPU contention stress scenario did not run background world updates"));
        auto loadError = fixture.cpuLoad->take_error();
        if (!loadError.empty())
            return std::unexpected(StarException(std::move(loadError)));
    }
    return {};
}

std::expected<void, StarException> close_network_fixture(NetworkFixture& fixture) {
    for (auto& client : fixture.clients)
        client.throttle->blockWrites.store(false, std::memory_order_release);
    if (fixture.cpuLoad) {
        fixture.cpuLoad->stop_and_join();
        fixture.cpuLoad.reset();
    }
    std::optional<StarException> error;
    if (fixture.connections) {
        auto closed = fixture.connections->close();
        if (!closed)
            error = std::move(closed.error());
        fixture.connections.reset();
    }
    fixture.clients.clear();
    if (fixture.world) {
        auto closed = fixture.world->close();
        if (!closed) {
            if (error)
                *error = error->with_related(closed.error(), "World close also failed");
            else
                error = std::move(closed.error());
        }
        fixture.world.reset();
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

// Read the owner allocation counter directly. Unlike the bounded trace ring,
// the delta covers the entire timed window, even for Lua-heavy simulations.
struct TickSamples {
    using Clock = std::chrono::steady_clock;
    std::vector<Clock::duration> times;
    std::uint64_t allocations = 0;

    explicit TickSamples(benchmark::State const& state) {
        times.reserve(static_cast<std::size_t>(state.max_iterations));
    }

    std::expected<void, StarException>
    advance(WorldServer& world,
            std::function<std::expected<void, StarException>()> const& beforeTick = {}) {
        auto before = performance::gAllocations;
        auto start = Clock::now();
        if (beforeTick)
            if (auto result = beforeTick(); !result)
                return result;
        auto result = world.update(STRESS_DT);
        times.push_back(Clock::now() - start);
        allocations += performance::gAllocations - before;
        return result;
    }

    void report(benchmark::State& state, std::size_t startup) {
        auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
        auto warm = std::span(times).subspan(startup);
        if (startup)
            state.counters["startup_max_ms"] =
                ms(std::ranges::max(std::span(times).first(startup)));
        std::ranges::sort(warm);
        state.counters["warm_ticks"] = double(warm.size());
        state.counters["warm_p50_ms"] = ms(warm[(warm.size() - 1) / 2]);
        state.counters["warm_p95_ms"] = ms(warm[(warm.size() * 95 - 1) / 100]);
        state.counters["warm_p99_ms"] = ms(warm[(warm.size() * 99 - 1) / 100]);
        state.counters["warm_max_ms"] = ms(warm.back());
        if (performance::ENABLED)
            state.counters["owner_allocations_per_tick"] = double(allocations) / times.size();
    }
};

}  // namespace

std::expected<void, StarException> StressScene::place_floors(Root& root, int left, int width,
                                                             int bottom, int pitch, unsigned rows) {
    auto materials = root.content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto dirt = (*materials)->material_id("dirt");
    if (!dirt)
        return std::unexpected(std::move(dirt.error()));
    PlaceMaterial floor{TileLayer::Foreground, *dirt, MaterialHue(0), TileCollisionOverride::Block};
    for (unsigned row = 0; row < rows; ++row) {
        int y = bottom + int(row) * pitch;
        // Empty worlds need a backing tile before contiguous blocks can attach.
        auto tile = world->modify_server_tile({left, y}, true);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Scene floor tile unavailable"));
        (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        for (int x = left; x < left + width; ++x) {
            auto placed = world->modify_tile({x, y}, floor, false);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
            if (!*placed)
                return std::unexpected(
                    StarException::format("Scene floor rejected at {},{}", x, y));
        }
    }
    return {};
}

namespace {

enum class Population { Villagers, Factory, City, Building, BuildingChurn, Drops };

std::expected<void, StarException> prepare_villagers(StressScene& scene, Root& root,
                                                     unsigned count) {
    if (auto floors = scene.place_floors(root, 936, 112, 944, 12, count / 16); !floors)
        return floors;
    auto npcs = root.content().get<NpcDatabase>();
    if (!npcs)
        return std::unexpected(std::move(npcs.error()));
    scene.region = RectI(928, 928, 1056, 1024);
    auto& world = *scene.world;
    // Four walkable floors; retain the normal human village behavior scripts.
    for (unsigned i = 0; i < count; ++i) {
        int y = 944 + int(i / 16) * 12;
        auto variant =
            (*npcs)->generate_npc_variant("human", "villager", 1, 1234 + i, JsonObject{});
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        if (variant->scripts.empty())
            return std::unexpected(StarException("Villager workload requires AI scripts"));
        auto npc = (*npcs)->create_npc(std::move(*variant));
        if (!npc)
            return std::unexpected(std::move(npc.error()));
        (*npc)->set_position({float(968 + (i % 16) * 3), float(y + 4)});
        if (auto added = world.add_entity(*npc); !added)
            return added;
    }
    return {};
}

std::expected<void, StarException> run_population(benchmark::State& state, StressScene& scene,
                                                  Population population, unsigned count) {
    auto& world = *scene.world;
    world.set_spawning_enabled(false);
    if (auto result = world.set_fidelity(WorldServerFidelity::High); !result)
        return result;
    auto active = world.signal_region(scene.region);
    if (!active)
        return std::unexpected(std::move(active.error()));
    for (unsigned i = 0; i < 32; ++i)
        if (auto result = world.update(STRESS_DT); !result)
            return result;
    TickSamples samples(state);
    unsigned tick = 0;
    for (auto _ : state) {
        if (tick++ % 60 == 0) {
            state.PauseTiming();
            active = world.signal_region(scene.region);
            state.ResumeTiming();
            if (!active)
                return std::unexpected(std::move(active.error()));
        }
        if (auto result = samples.advance(world, scene.beforeTick); !result)
            return result;
    }
    samples.report(state, 0);
    std::size_t npcs = 0, objects = 0;
    auto const& entities = WorldReplayAccess::entities(world);
    auto counted = entities.for_each_live(
        [&](EntityHandle, auto const& owner) -> std::expected<void, StarException> {
            npcs += owner->entity_type() == EntityType::Npc;
            objects += owner->entity_type() == EntityType::Object;
            return {};
        });
    if (!counted)
        return counted;
    state.counters["entities"] = double(entities.size());
    state.counters["npcs"] = double(npcs);
    state.counters["objects"] = double(objects);
    if (population == Population::Villagers) {
        if (npcs != count)
            return std::unexpected(
                StarException::format("Retained {} of {} villagers", npcs, count));
    } else {
        auto validated = scene.validate();
        if (!validated)
            return std::unexpected(std::move(validated.error()));
        auto label = population == Population::City            ? "city_objects"
                     : population == Population::Factory       ? "factory_batches"
                     : population == Population::Drops         ? "drops"
                     : population == Population::BuildingChurn ? "replacements"
                                                               : "building_objects";
        state.counters[label] = double(*validated);
    }
    return {};
}

void benchmark_population(benchmark::State& state, PerformanceBenchmarkSession& session,
                          Population population) {
    StressScene scene;
    auto& root = session.root;
    auto count = population == Population::City ? 0u : static_cast<unsigned>(state.range(0));
    auto prepare = [&]() -> std::expected<void, StarException> {
        if (population == Population::City)
            return prepare_stress_city(scene, root);
        NetworkFixture fixture;
        auto result = prepare_empty_stress_world(fixture, root, StressNetworkMode::Entities);
        scene.world = std::move(fixture.world);
        if (!result)
            return result;
        if (population == Population::Factory)
            return prepare_stress_factory(scene, root, count);
        if (population == Population::Drops)
            return prepare_stress_drops(scene, root, count);
        if (population == Population::Building || population == Population::BuildingChurn)
            return prepare_stress_building(scene, root, count,
                                           population == Population::BuildingChurn);
        return prepare_villagers(scene, root, count);
    };
    auto result =
        prepare().and_then([&] { return run_population(state, scene, population, count); });
    if (!result)
        session.fail(state, result.error());
    if (scene.world)
        if (auto closed = scene.world->close(); !closed)
            session.fail(state, closed.error());
}

// One invocation per scale gives ASTERBOUND_TRACE exactly the measured ticks,
// including the first update but no client bootstrap or replication traffic.
void benchmark_entity_tick(benchmark::State& state, PerformanceBenchmarkSession& session,
                           bool serial = false, unsigned movingStride = 1, unsigned lanes = 0) {
    NetworkStressConfig config{StressNetworkMode::Entities, 0,
                               static_cast<unsigned>(state.range(0))};
    config.movingStride = movingStride;
    config.sweepTicks = static_cast<unsigned>(state.max_iterations);
    // Keep the range partition, arithmetic and preparation policy identical.
    // One admitted lane suppresses helpers, not the motion plan itself.
    std::optional<ExecutionRuntime> runtime;
    std::optional<WorldBudget::Turn> turn;
    if (lanes) {
        runtime.emplace("flight wave", lanes);
        turn.emplace(runtime->world_budget(), true, std::stop_token{});
        config.accelerated = true;
        auto seconds = config.sweepTicks * STRESS_DT;
        config.sweepTicks +=
            unsigned(std::ceil(2 * seconds * (seconds + STRESS_DT) / (40 * STRESS_DT)));
    }
    NetworkFixture fixture;
    fixture.presence.reserve(config.entities);
    auto result = prepare_stress_world(fixture, session.root, config);
    if (result) {
        if (serial)
            WorldServerTestAccess::serial_motion(*fixture.world);
        if (runtime)
            WorldServerTestAccess::schedule(*fixture.world, *runtime);
        std::size_t prepared = 0, accepted = 0, direct = 0, reused = 0;
        TickSamples samples(state);
        for (auto _ : state) {
            (void)_;
            result = samples.advance(*fixture.world);
            if (!result) {
                session.fail(state, result.error());
                break;
            }
            auto [plans, used, committed, cached] =
                WorldServerTestAccess::motion_counts(*fixture.world);
            reused += cached;
            direct += committed;
            prepared += plans;
            accepted += used;
        }
        if (result) {
            // Keep both startup ticks in the end-to-end trace. Sector
            // activation follows the first entity update in this fixture.
            samples.report(state, 2);
            state.counters["planned"] = double(prepared);
            state.counters["reused"] = double(reused);
            if (!serial && movingStride != 1 && !reused)
                session.fail(state, "Stationary plans never slept");
            state.counters["accepted"] = double(accepted);
            state.counters["direct"] = double(direct);
            state.counters["scalar"] = double(state.iterations() * config.entities - accepted);
            if (lanes && !accepted)
                session.fail(state, "Accelerated workload did not consume any plans");
            std::uint64_t digest = 14695981039346656037ull;
            for (unsigned i = 0; i < config.entities; ++i) {
                auto entity = fixture.world->entity(fixture.presence[i]);
                auto start = stress_entity_position(config.mode, i, config.entities);
                bool moving = movingStride && i % movingStride == 0;
                if (!entity ||
                    (moving ? !(entity->position()[0] > start[0]) : entity->position() != start)) {
                    session.fail(state,
                                 StarException(Star::format("Projectile {} from {}: missing or "
                                                            "unexpected motion after {} ticks",
                                                            fixture.presence[i], start,
                                                            state.iterations())));
                    break;
                }
                auto position = entity->position();
                for (auto coordinate : {position[0], position[1]})
                    digest = (digest ^ std::bit_cast<std::uint32_t>(coordinate)) * 1099511628211ull;
            }
            state.SetLabel(std::format("positions={:016x}", digest));
        }
    } else {
        session.fail(state, result.error());
    }
    if (auto closed = close_network_fixture(fixture); !closed)
        session.fail(state, closed.error());
}

struct ProjectileLoad {
    unsigned terrain;
    unsigned scripted;
    unsigned spawnedPerTick;
    bool islands = false;
};

std::expected<void, StarException> place_projectile_wall(Root& root, WorldServer& world) {
    auto materials = root.content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto dirt = (*materials)->material_id("dirt");
    if (!dirt)
        return std::unexpected(std::move(dirt.error()));
    // Extend beyond every firing lane: the exposed ends of a one-tile
    // wall generate sloped collision edges, not a vertical reflector.
    for (int y = 956; y < 996; ++y) {
        Vec2I position(1000, y);
        auto tile = world.modify_server_tile(position, true);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        if (!*tile)
            return std::unexpected(StarException("Projectile wall tile unavailable"));
        (*tile)->get().background = STRUCTURE_MATERIAL_ID;
        auto placed =
            world.force_modify_tile(position,
                                    PlaceMaterial{TileLayer::Foreground, *dirt, MaterialHue(0),
                                                  TileCollisionOverride::Block},
                                    true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
        if (!*placed)
            return std::unexpected(StarException("Projectile wall placement rejected"));
    }
    return {};
}

std::expected<void, StarException> run_projectile_load(benchmark::State& state, Root& root,
                                                       WorldServer& world, ProjectileLoad load) {
    auto database = root.content().get<ProjectileDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto parameters = [](float lifetime, bool scripted, Json movement) -> Json {
        return JsonObject{{"timeToLive", lifetime},
                          {"power", 0},
                          {"onlyHitTerrain", true},
                          {"acceleration", 0},
                          {"bounces", -1},
                          {"scriptDelta", 1},
                          {"scripts", scripted ? JsonArray{"/scripts/util.lua"} : JsonArray{}},
                          {"periodicActions", JsonArray{}},
                          {"actionOnCollide", JsonArray{}},
                          {"actionOnReap", JsonArray{}},
                          {"actionOnHit", JsonArray{}},
                          {"actionOnTimeout", JsonArray{}},
                          {"movementSettings", std::move(movement)}};
    };
    auto spawn = [&](Json const& config, Vec2F position, float speed, std::vector<EntityId>& ids,
                     bool scripted = false) -> std::expected<void, StarException> {
        auto projectile = (*database)->create_projectile("grenade", config);
        if (!projectile)
            return std::unexpected(std::move(projectile.error()));
        (*projectile)->set_initial_position(position);
        (*projectile)->set_initial_velocity({speed, 0});
        (*projectile)->set_source_entity(NULL_ENTITY_ID, false);
        if (auto added = world.add_entity(*projectile); !added)
            return std::unexpected(std::move(added.error()));
        if (scripted) {
            // Install once in the projectile's own Lua context. Only normal entity
            // updates may advance the closure or change the initially zero speed.
            auto installed = (*projectile)->eval_script(R"LUA(
                local step = 0
                function update(dt)
                  step = step + 1
                  mcontroller.setXVelocity(3.75 * step)
                end
                return true
            )LUA");
            if (!installed)
                return std::unexpected(std::move(installed.error()));
            if (!*installed)
                return std::unexpected(StarException("Projectile Lua context unavailable"));
        }
        ids.push_back((*projectile)->entity_id());
        return {};
    };

    std::vector<EntityId> terrain, scripted, current, previous;
    terrain.reserve(load.terrain);
    scripted.reserve(load.scripted);
    current.reserve(load.spawnedPerTick);
    previous.reserve(load.spawnedPerTick);
    auto wallStart = [&](unsigned i) {
        // Marching squares span half-tile to half-tile. Use their centers
        // for singleton islands; the original workload straddles two cells.
        if (load.islands)
            return Vec2F(999.5f, 961.f + float(i % 32));
        return Vec2F(999.625f - float(i / 32) * 0.05f, 960.5f + float(i % 32));
    };
    if (load.terrain) {
        if (auto placed = place_projectile_wall(root, world); !placed)
            return placed;
        // Steps can penetrate farther than the half-width at an internal
        // seam. The wall must still reflect horizontally, not along the seam.
        auto movement = Json::parse(R"({
            "collisionEnabled":true, "gravityEnabled":false, "frictionEnabled":false,
            "stickyCollision":false, "bounceFactor":1, "stopOnFirstBounce":true,
            "maxMovementPerStep":0.25, "maximumCorrection":1,
            "collisionPoly":[[-0.125,-0.125],[0.125,-0.125],[0.125,0.125],[-0.125,0.125]]
        })");
        if (!movement)
            return std::unexpected(std::move(movement.error()));
        if (load.islands) {
            movement = movement->set("enableSurfaceSlopeCorrection", Json(false));
            if (!movement)
                return std::unexpected(std::move(movement.error()));
            movement = movement->set("maximumCorrection", Json(0.2f));
            if (!movement)
                return std::unexpected(std::move(movement.error()));
            movement = movement->set("maxMovementPerStep", Json(0.f));
            if (!movement)
                return std::unexpected(std::move(movement.error()));
        }
        auto config = parameters(10, false, std::move(*movement));
        for (unsigned i = 0; i < load.terrain; ++i)
            if (auto added = spawn(config, wallStart(i), load.islands ? 15 : 30, terrain); !added)
                return added;
    }
    Json freeFlight = JsonObject{{"collisionEnabled", false},
                                 {"gravityEnabled", false},
                                 {"frictionEnabled", false},
                                 {"maxMovementPerStep", 0}};
    auto lane = [](unsigned i, float y) {
        return Vec2F(928.0f + float(i % 32), y + float(i / 32));
    };
    if (load.scripted) {
        auto config = parameters(10, true, freeFlight);
        for (unsigned i = 0; i < load.scripted; ++i)
            if (auto added = spawn(config, lane(i, 928), 0, scripted, true); !added)
                return added;
    }

    // A wave must move on its first tick and be reaped on its second. Keep IDs,
    // not owning references that would defer destruction beyond the measured tick.
    auto shortLived = parameters(1.5f * STRESS_DT, false, std::move(freeFlight));
    std::size_t accepted = 0;
    for (auto _ : state) {
        (void)_;
        for (unsigned i = 0; i < load.spawnedPerTick; ++i)
            if (auto added = spawn(shortLived, lane(i, 944), 15, current); !added)
                return added;
        if (auto updated = world.update(STRESS_DT); !updated)
            return std::unexpected(std::move(updated.error()));
        if (load.islands)
            accepted += WorldServerTestAccess::accepted_islands(world);
        if (load.spawnedPerTick) {
            state.PauseTiming();
            bool valid =
                std::ranges::none_of(previous, [&](auto id) { return bool(world.entity(id)); });
            for (unsigned i = 0; valid && i < current.size(); ++i) {
                auto shot = world.entity(current[i]);
                valid = shot && shot->position() == lane(i, 944) + Vec2F(0.25f, 0);
            }
            previous.swap(current);
            current.clear();
            state.ResumeTiming();
            if (!valid)
                return std::unexpected(
                    StarException("Projectile wave moved or expired off schedule"));
        }
    }
    for (unsigned i = 0; i < terrain.size(); ++i) {
        auto shot = world.get<Projectile>(terrain[i]);
        if (!shot)
            return std::unexpected(StarException::format("Wall projectile {} was removed", i));
        auto velocity = shot->velocity();
        if (!(shot->position()[0] < wallStart(i)[0]) || shot->position()[1] != wallStart(i)[1] ||
            velocity[1] != 0 || !(std::abs(velocity[0] + (load.islands ? 15 : 30)) <= 0.001f))
            return std::unexpected(
                StarException::
                    format("Wall projectile {} failed to rebound: start {}, end {}, velocity {}", i,
                           wallStart(i), shot->position(), velocity));
    }
    // Each Lua update contributes step/16 tiles at 60 Hz.
    float const travel = float(STRESS_TICKS * (STRESS_TICKS + 1)) / 32.0f;
    for (unsigned i = 0; i < scripted.size(); ++i) {
        auto shot = world.entity(scripted[i]);
        if (!shot || shot->position() != lane(i, 928) + Vec2F(travel, 0))
            return std::unexpected(
                StarException("Scripted projectile missed a Lua velocity update"));
    }
    if (load.islands) {
        state.counters["accepted_islands"] = double(accepted);
        if (accepted != load.terrain)
            return std::unexpected(
                StarException::format("Expected one validated terrain solve per shot, got {}",
                                      accepted));
    }
    state.counters["terrain"] = load.terrain;
    state.counters["scripted"] = load.scripted;
    state.counters["spawned_per_tick"] = load.spawnedPerTick;
    return {};
}

void benchmark_projectile_load(benchmark::State& state, PerformanceBenchmarkSession& session,
                               ProjectileLoad load) {
    NetworkFixture fixture;
    auto result = prepare_empty_stress_world(fixture, session.root, StressNetworkMode::Entities);
    if (result)
        result = run_projectile_load(state, session.root, *fixture.world, load);
    if (!result)
        session.fail(state, result.error());
    if (auto closed = close_network_fixture(fixture); !closed)
        session.fail(state, closed.error());
}

void benchmark_particle_batch(benchmark::State& state, PerformanceBenchmarkSession& session,
                              std::optional<std::size_t> grain = {}) {
    auto const count = static_cast<std::size_t>(state.range(0));
    WorldGeometry geometry(128, 128);
    auto tiles = std::make_shared<ClientTileSectorArray>(geometry.size());
    tiles->load_default_sector(tiles->sector_for({41, 20}));
    for (int x = 36; x <= 60; ++x) {
        auto tile = tiles->modify_tile({x, 20});
        if (!tile)
            return session.fail(state, "Particle test lane unavailable");
        tile->get().collision = x == 41 ? CollisionKind::Block : CollisionKind::None;
        tile->get().liquid.level = x == 49 ? 1.0f : 0.0f;
    }
    ParticleManager manager(session.root, geometry, tiles);
    List<Particle> batch;
    batch.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& p = batch.emplace_back();
        p.type = Particle::Type::Ember;
        p.size = p.baseSize = 1;
        p.timeToLive = 2;
        p.destructionTime = 1;
        p.collidesForeground = p.collidesLiquid = true;
        p.velocity = p.finalVelocity = {30, 0};
        // Stagger solid and water contacts across all ticks. Two unobstructed
        // lanes between contacts make compaction order observable.
        float delay = 0.5f * float(i / 4 % STRESS_TICKS);
        float x = i % 4 == 0 ? 40.75f - delay : i % 4 == 1 ? 48.75f - delay : 52.25f + float(i % 4);
        p.position = {x, 20.5f};
    }
    manager.add_particles(std::move(batch));
    RectF const view(0, 0, 128, 128);
    auto batches = grain && *grain ? session.root.simulation_batches() : SimulationBatches{};
    for (auto _ : state) {
        (void)_;
        auto updated = grain ? ParticleBenchmarkAccess::update(manager, STRESS_DT, view, batches,
                                                               *grain ? *grain : count)
                             : manager.update(STRESS_DT, view, 0);
        if (!updated)
            return session.fail(state, updated.error());
    }
    List<ParticleSample> samples;
    manager.sample_particles(1, samples);
    if (samples.size() != 3 * count / 4)
        return session.fail(state, "Water did not remove exactly one particle per group");
    for (std::size_t i = 0; i < samples.size(); i += 3) {
        auto const& stopped = samples[i];
        if (stopped.velocity != Vec2F() || stopped.timeToLive > 0 ||
            !(stopped.position[0] > 40 && stopped.position[0] < 41))
            return session.fail(state, "Particle did not stop at foreground contact");
        for (unsigned j = 1; j <= 2; ++j) {
            float x = 53.25f + float(j) + 0.5f * STRESS_TICKS;
            if (samples[i + j].position != Vec2F(x, 20.5f))
                return session.fail(state, "Surviving particles moved out of order");
        }
    }
    state.counters["survivors"] = double(samples.size());
}

// Capture actual post-step bounds outside timing. Both indexes replay the same
// deterministic movement, without charging either one for world simulation.
void benchmark_spatial_motion(benchmark::State& state, PerformanceBenchmarkSession& session,
                              bool hybrid) {
    constexpr int COUNT = 1024;
    NetworkFixture fixture;
    NetworkStressConfig config{StressNetworkMode::Entities, 0, COUNT};
    auto result = prepare_stress_world(fixture, session.root, config);
    std::vector<RectF> trace;
    trace.reserve(COUNT * (STRESS_TICKS + 1));
    for (unsigned frame = 0; result && frame <= STRESS_TICKS; ++frame) {
        if (frame && !(result = fixture.world->update(STRESS_DT)))
            break;
        for (auto id : fixture.presence) {
            auto entity = fixture.world->entity(id);
            if (!entity) {
                result = std::unexpected(StarException("Lost spatial trace projectile"));
                break;
            }
            trace.push_back(entity->meta_bound_box().translated(entity->position()));
        }
    }
    if (auto closed = close_network_fixture(fixture); !closed)
        return session.fail(state, closed.error());
    if (!result)
        return session.fail(state, result.error());
    if (trace.size() != COUNT * (STRESS_TICKS + 1) || trace.front() == trace[COUNT])
        return session.fail(state, "Incomplete or stationary spatial trace");
    benchmark_spatial_trace(state, trace, COUNT, hybrid);
}

void configure_initial_throttles(NetworkFixture& fixture, NetworkStressConfig const& config) {
    if (config.mode == StressNetworkMode::SlowPeer && !fixture.clients.empty())
        fixture.clients[0].throttle->blockWrites.store(true, std::memory_order_release);
    if (config.mode == StressNetworkMode::Congestion)
        for (auto& client : fixture.clients)
            client.throttle->blockWrites.store(true, std::memory_order_release);
}

void benchmark_network_stress(benchmark::State& state, PerformanceBenchmarkSession& session,
                              NetworkStressConfig config) {
    state.SetLabel(std::string(mode_label(config.mode)));
    std::uint64_t totalDeltaBytes = 0;
    std::uint64_t totalPackets = 0, totalDelivered = 0, totalCreates = 0, totalDestroys = 0,
                  totalDeltas = 0, totalSteps = 0, totalEntityUpdates = 0, totalSectors = 0,
                  totalLiquids = 0, totalTileUpdates = 0, totalOther = 0, totalClientPackets = 0,
                  totalReconnects = 0, totalReconnectMaxPending = 0, totalPaused = 0,
                  totalBlockedWrites = 0, totalCpuUpdates = 0, iterationsRun = 0;
    for (auto _ : state) {
        (void)_;
        state.PauseTiming();
        NetworkFixture fixture;
        auto prepared = prepare_network_fixture(fixture, session.root, config);
        if (!prepared) {
            state.ResumeTiming();
            session.fail(state, prepared.error());
            break;
        }
        configure_initial_throttles(fixture, config);
        state.ResumeTiming();

        if (fixture.cpuLoad)
            fixture.cpuLoad->start_measured();
        std::optional<StarException> apiError;
        using Clock = std::chrono::steady_clock;
        std::array<Clock::duration, STRESS_TICKS> times;
        for (unsigned tick = 0; tick < STRESS_TICKS; ++tick) {
            auto start = Clock::now();
            auto ticked = perform_network_tick(fixture, session.root, config, tick);
            times[tick] = Clock::now() - start;
            if (!ticked) {
                apiError = std::move(ticked.error());
                break;
            }
        }
        state.PauseTiming();
        if (fixture.cpuLoad)
            fixture.cpuLoad->stop_and_join();
        if (!apiError && is_backpressured(config.mode)) {
            auto drained = finish_backpressured_ticks(fixture);
            if (!drained)
                apiError = std::move(drained.error());
        }
        if (!apiError) {
            auto validated = validate_network_fixture(fixture, config);
            if (!validated)
                apiError = std::move(validated.error());
        }
        std::uint64_t const blockedWrites = blocked_write_calls(fixture);
        std::uint64_t const processedCpuUpdates =
            fixture.cpuLoad ? std::accumulate(fixture.cpuLoad->completed.begin(),
                                              fixture.cpuLoad->completed.end(), std::uint64_t{})
                            : 0;
        if (fixture.cpuLoad)
            state.counters["slowest_world_updates"] =
                double(std::ranges::min(fixture.cpuLoad->completed));
        auto closed = close_network_fixture(fixture);
        if (!closed && !apiError)
            apiError = std::move(closed.error());
        if (apiError) {
            state.ResumeTiming();
            session.fail(state, *apiError);
            break;
        }
        std::ranges::sort(times);
        auto ms = [](auto elapsed) {
            return std::chrono::duration<double, std::milli>(elapsed).count();
        };
        state.counters["tick_p50_ms"] = ms(times[(STRESS_TICKS - 1) / 2]);
        state.counters["tick_max_ms"] = ms(times.back());
        for (unsigned rank = 0; rank < STRESS_TICKS; ++rank)
            state.counters["tick_sample_ms_" + std::to_string(rank)] = ms(times[rank]);
        totalPackets += fixture.packets;
        totalDelivered += fixture.delivered;
        totalCreates += fixture.creates;
        totalDestroys += fixture.destroys;
        totalDeltas += fixture.deltas;
        totalDeltaBytes += fixture.deltaBytes;
        totalSteps += fixture.stepPackets;
        totalEntityUpdates += fixture.entityUpdatePackets;
        totalSectors += fixture.sectors;
        totalLiquids += fixture.liquids;
        totalTileUpdates += fixture.tileUpdatePackets;
        totalOther += fixture.otherPackets;
        totalClientPackets += fixture.clientPackets;
        totalReconnects += fixture.reconnectCount;
        totalReconnectMaxPending += fixture.maxPendingBytes;
        totalPaused += fixture.pausedObservations;
        totalBlockedWrites += blockedWrites;
        totalCpuUpdates += processedCpuUpdates;
        ++iterationsRun;
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * STRESS_TICKS * config.clients);
    state.counters["clients"] = double(config.clients);
    state.counters["entities"] = double(config.entities);
    state.counters["ticks"] = double(STRESS_TICKS);
    state.counters["packets"] =
        benchmark::Counter(double(totalPackets), benchmark::Counter::kAvgIterations);
    state.counters["delivered_packets"] =
        benchmark::Counter(double(totalDelivered), benchmark::Counter::kAvgIterations);
    state.counters["client_update_packets"] =
        benchmark::Counter(double(totalClientPackets), benchmark::Counter::kAvgIterations);
    state.counters["entity_creates"] =
        benchmark::Counter(double(totalCreates), benchmark::Counter::kAvgIterations);
    state.counters["entity_destroys"] =
        benchmark::Counter(double(totalDestroys), benchmark::Counter::kAvgIterations);
    state.counters["delta_payload_bytes_per_client_tick"] =
        benchmark::Counter(double(totalDeltaBytes) / (config.clients * STRESS_TICKS),
                           benchmark::Counter::kAvgIterations);
    state.counters["entity_deltas"] =
        benchmark::Counter(double(totalDeltas), benchmark::Counter::kAvgIterations);
    state.counters["step_packets"] =
        benchmark::Counter(double(totalSteps), benchmark::Counter::kAvgIterations);
    state.counters["entity_update_set_packets"] =
        benchmark::Counter(double(totalEntityUpdates), benchmark::Counter::kAvgIterations);
    state.counters["sector_packets"] =
        benchmark::Counter(double(totalSectors), benchmark::Counter::kAvgIterations);
    state.counters["liquid_packets"] =
        benchmark::Counter(double(totalLiquids), benchmark::Counter::kAvgIterations);
    state.counters["tile_update_packets"] =
        benchmark::Counter(double(totalTileUpdates), benchmark::Counter::kAvgIterations);
    state.counters["other_packets"] =
        benchmark::Counter(double(totalOther), benchmark::Counter::kAvgIterations);
    state.counters["reconnects"] =
        benchmark::Counter(double(totalReconnects), benchmark::Counter::kAvgIterations);
    state.counters["pending_bytes_peak"] =
        benchmark::Counter(double(totalReconnectMaxPending), benchmark::Counter::kAvgIterations);
    state.counters["send_paused_observations"] =
        benchmark::Counter(double(totalPaused), benchmark::Counter::kAvgIterations);
    state.counters["blocked_write_calls"] =
        benchmark::Counter(double(totalBlockedWrites), benchmark::Counter::kAvgIterations);
    state.counters["cpu_load_updates"] =
        benchmark::Counter(double(totalCpuUpdates), benchmark::Counter::kAvgIterations);
    state.counters["runs"] = double(iterationsRun);
}

}  // namespace

std::expected<void, StarException>
register_stress_network_benchmarks(PerformanceBenchmarkSession& session) {
    auto population = [&](auto name, Population kind) {
        auto& registered =
            *benchmark::RegisterBenchmark(name, [&session, kind](benchmark::State& state) {
                benchmark_population(state, session, kind);
            });
        if (kind == Population::Building || kind == Population::BuildingChurn ||
            kind == Population::Drops)
            registered.Arg(256)->Arg(1024);
        else if (kind != Population::City)
            registered.Arg(64);
        if (kind == Population::Factory)
            registered.Arg(128);
        registered.Iterations(240)->MeasureProcessCPUTime()->UseRealTime()->Unit(
            benchmark::kMillisecond);
    };
    population("Stress/World/Villagers", Population::Villagers);
    population("Stress/World/Building", Population::Building);
    population("Stress/World/BuildingChurn", Population::BuildingChurn);
    population("Stress/World/Drops", Population::Drops);
    if (auto scene = std::getenv("ASTERBOUND_STRESS_SCENE")) {
        if (std::string_view(scene) == "city")
            population("Stress/World/City", Population::City);
        else if (std::string_view(scene) == "factory")
            population("Stress/World/Factory", Population::Factory);
        else
            return std::unexpected(
                StarException("ASTERBOUND_STRESS_SCENE must be city or factory"));
    }
    auto registerScenario = [&session](auto name, StressNetworkMode mode, unsigned entities,
                                       std::initializer_list<unsigned> clientCounts) {
        auto& registered = *benchmark::RegisterBenchmark(name, [&session, mode,
                                                                entities](benchmark::State& state) {
            NetworkStressConfig const config{mode, static_cast<unsigned>(state.range(0)), entities};
            benchmark_network_stress(state, session, config);
        });
        for (unsigned clients : clientCounts)
            registered.Arg(static_cast<std::int64_t>(clients));
        registered.Iterations(1)->MeasureProcessCPUTime()->UseRealTime()->Unit(
            benchmark::kMillisecond);
    };
    registerScenario("Stress/Network/Clients", StressNetworkMode::Clients, 64, {4, 16, 64, 128});
    registerScenario("Stress/Network/FastMovement", StressNetworkMode::FastMovement, 64,
                     {4, 16, 64, 128});
    registerScenario("Stress/Network/SlowPeer", StressNetworkMode::SlowPeer, 64, {4, 16, 64, 128});
    registerScenario("Stress/Network/Congestion", StressNetworkMode::Congestion, 64,
                     {4, 16, 64, 128});
    registerScenario("Stress/Network/Reconnection", StressNetworkMode::Reconnection, 64,
                     {4, 16, 64, 128});
    registerScenario("Stress/Network/CpuContention", StressNetworkMode::CpuContention, 64,
                     {4, 16, 64, 128});
    benchmark::RegisterBenchmark("Stress/Network/WorldBatches",
                                 [&session](benchmark::State& state) {
                                     benchmark_network_stress(state, session,
                                                              {StressNetworkMode::CpuContention, 4,
                                                               64, 4096});
                                 })
        ->Iterations(1)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    auto& entities =
        *benchmark::RegisterBenchmark("Stress/Network/Entities", [&session](
                                                                     benchmark::State& state) {
            NetworkStressConfig const config{StressNetworkMode::Entities, 4,
                                             static_cast<unsigned>(state.range(0))};
            benchmark_network_stress(state, session, config);
        });
    for (bool hybrid : {false, true})
        benchmark::RegisterBenchmark(hybrid ? "Stress/Spatial/Hybrid" : "Stress/Spatial/Hash",
                                     [&session, hybrid](benchmark::State& state) {
                                         benchmark_spatial_motion(state, session, hybrid);
                                     })
            ->Arg(0)
            ->Arg(1)
            ->Arg(8)
            ->Iterations(8)
            ->Unit(benchmark::kMicrosecond);
    auto registerLoad = [&session](auto name, ProjectileLoad load) {
        benchmark::RegisterBenchmark(name,
                                     [&session, load](benchmark::State& state) {
                                         benchmark_projectile_load(state, session, load);
                                     })
            ->Iterations(STRESS_TICKS)
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);
    };
    registerLoad("Stress/World/TerrainCollision", {1024, 0, 0});
    registerLoad("Stress/World/TerrainIslands", {1024, 0, 0, true});
    registerLoad("Stress/World/LuaProjectile", {0, 128, 0});
    registerLoad("Stress/World/ProjectileChurn", {0, 0, 256});
    registerLoad("Stress/World/MixedProjectiles", {1024, 128, 256});
    benchmark::RegisterBenchmark("Stress/Particles/Batch",
                                 [&session](benchmark::State& state) {
                                     benchmark_particle_batch(state, session);
                                 })
        ->Arg(2048)
        ->Arg(16384)
        ->Iterations(STRESS_TICKS)
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    auto& particles =
        *benchmark::RegisterBenchmark("Stress/Particles/Grain", [&session](
                                                                    benchmark::State& state) {
            benchmark_particle_batch(state, session, static_cast<std::size_t>(state.range(1)));
        });
    for (int count : {512, 1024, 2048, 4096, 8192, 16384, 32768})
        for (int grain : {0, 512, 1024, 2048, 4096})
            if (count >= grain * 2)
                particles.Args({count, grain});
    particles.Iterations(STRESS_TICKS)->UseRealTime()->Unit(benchmark::kMicrosecond);
    for (bool packed : {false, true})
        benchmark::RegisterBenchmark(packed ? "Stress/MotionPlan/Packed"
                                            : "Stress/MotionPlan/Scalar",
                                     [&session, packed](benchmark::State& state) {
                                         NetworkFixture fixture;
                                         NetworkStressConfig config{StressNetworkMode::Entities, 0,
                                                                    static_cast<unsigned>(
                                                                        state.range(0))};
                                         if (auto result =
                                                 prepare_stress_world(fixture, session.root,
                                                                      config);
                                             !result)
                                             session.fail(state, result.error());
                                         else
                                             WorldServerTestAccess::motion_plan(state, session,
                                                                                *fixture.world,
                                                                                STRESS_DT, packed);
                                         if (auto closed = close_network_fixture(fixture); !closed)
                                             session.fail(state, closed.error());
                                     })
            ->Arg(1027)
            ->Arg(10000)
            ->Iterations(128)
            ->Unit(benchmark::kMicrosecond);
    for (auto [name, stride] :
         {std::pair{"Stress/World/Stationary", 0u}, std::pair{"Stress/World/SparseMotion", 100u}})
        benchmark::RegisterBenchmark(name,
                                     [&session, stride](benchmark::State& state) {
                                         benchmark_entity_tick(state, session, false, stride);
                                     })
            ->Arg(10000)
            ->Iterations(100)
            ->MeasureProcessCPUTime()
            ->UseRealTime()
            ->Unit(benchmark::kMillisecond);
    benchmark::RegisterBenchmark("Stress/World/FlightWave",
                                 [&session](benchmark::State& state) {
                                     benchmark_entity_tick(state, session, false, 1,
                                                           static_cast<unsigned>(state.range(1)));
                                 })
        ->Args({10000, 1})
        ->Args({10000, 4})
        ->Iterations(242)
        ->MeasureProcessCPUTime()
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    benchmark::RegisterBenchmark("Stress/World/LongEntityTick",
                                 [&session](benchmark::State& state) {
                                     benchmark_entity_tick(state, session);
                                 })
        ->Arg(10000)
        ->Iterations(502)
        ->MeasureProcessCPUTime()
        ->UseRealTime()
        ->Unit(benchmark::kMillisecond);
    auto& ticks = *benchmark::RegisterBenchmark("Stress/World/EntityTick",
                                                [&session](benchmark::State& state) {
                                                    benchmark_entity_tick(state, session);
                                                });
    auto& scalar = *benchmark::RegisterBenchmark("Stress/World/EntityTickScalar",
                                                 [&session](benchmark::State& state) {
                                                     benchmark_entity_tick(state, session, true);
                                                 });
    scalar.Iterations(ENTITY_TICKS)->UseRealTime()->Unit(benchmark::kMillisecond);
    for (unsigned count : {100u, 1000u, 10000u}) {
        scalar.Arg(static_cast<std::int64_t>(count));
        entities.Arg(static_cast<std::int64_t>(count));
        ticks.Arg(static_cast<std::int64_t>(count));
    }
    for (unsigned count : {50000u, 100000u}) {
        entities.Arg(count);
        ticks.Arg(count);
        scalar.Arg(count);
    }
    entities.Iterations(1)->MeasureProcessCPUTime()->UseRealTime()->Unit(benchmark::kMillisecond);
    ticks.Iterations(ENTITY_TICKS)->UseRealTime()->Unit(benchmark::kMillisecond);
    return {};
}

}  // namespace Star
