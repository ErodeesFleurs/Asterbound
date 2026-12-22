#include "gtest/gtest-spi.h"

import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.client_context;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.encode;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.io_device;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.lua_components;
import star.lua_root;
import star.map;
import star.net_compatibility;
import star.net_packet_socket;
import star.net_packets;
import star.player;
import star.player_factory;
import star.player_types;
import star.random;
import star.root;
import star.rpc_promise;
import star.status_controller;
import star.status_types;
import star.string;
import star.string_view;
import star.test_universe;
import star.thread;
import star.unicode;
import star.universe_client;
import star.universe_connection;
import star.universe_server;
import star.uuid;
import star.vector;
import star.version;
import star.warping;
import star.world_client;
import star.world_client_state;
import star.world_server;
import star.world_storage;

#include "gtest/gtest.h"

using namespace Star;

TEST(GameTypesTest, EntityConnectionBoundaries) {
    struct Range {
        ConnectionId connection;
        EntityId first;
        EntityId last;
    };
    constexpr Range RANGES[] = {
        {0, 1, std::numeric_limits<EntityId>::max()},
        {1, -65536, -1},
        {2, -131072, -65537},
        {16383, -1073676288, -1073610753},
        {16384, -1073741824, -1073676289},
        {32766, -2147352576, -2147287041},
    };
    for (auto [connection, first, last] : RANGES) {
        SCOPED_TRACE(connection);
        auto space = connection_entity_space(connection);
        ASSERT_TRUE(space) << space.error().what();
        EXPECT_EQ(space->first, first);
        EXPECT_EQ(space->second, last);
        for (auto id : {first, last}) {
            EXPECT_EQ(connection_for_entity(id), connection);
            EXPECT_EQ(entity_id_in_space(id, connection), true);
        }
        EXPECT_EQ(entity_id_in_space(first - 1, connection), false);
        if (last < std::numeric_limits<EntityId>::max())
            EXPECT_EQ(entity_id_in_space(last + 1, connection), false);
    }
    for (auto id : {NULL_ENTITY_ID, EntityId{-2147352577}, std::numeric_limits<EntityId>::min()}) {
        EXPECT_FALSE(connection_for_entity(id));
        EXPECT_EQ(entity_id_in_space(id, MIN_CLIENT_CONNECTION_ID), false);
        EXPECT_EQ(entity_id_in_space(id, MAX_CLIENT_SUB_WORLD_CONNECTION_ID), false);
    }
    for (auto invalid : {ConnectionId{32767}, std::numeric_limits<ConnectionId>::max()}) {
        EXPECT_FALSE(connection_entity_space(invalid).has_value());
        EXPECT_FALSE(entity_id_in_space(-1, invalid).has_value());
    }
}

static_assert(main_to_sub_world_connection_id(MIN_CLIENT_CONNECTION_ID) == 16384);
static_assert(main_to_sub_world_connection_id(MAX_CLIENT_CONNECTION_ID) == 32766);
static_assert(sub_world_to_main_connection_id(MIN_CLIENT_SUB_WORLD_CONNECTION_ID) == 1);
static_assert(sub_world_to_main_connection_id(MAX_CLIENT_SUB_WORLD_CONNECTION_ID) == 16383);

TEST(HandshakeDigestTest, Utf8CredentialsAndBinarySalt) {
    auto digest = HandshakeResponsePacket::password_digest("páss", "用户", hex_decode("00ff"));
    EXPECT_EQ(digest,
              hex_decode("90b7b1151a80bd041027d8838ae3c9f5dc07549c44684afc75b86ffbbbabf199"));
}

TEST(StepUpdateWire, LegacyQuantizesSecondsToUnsignedSixtieths) {
    struct Fixture {
        double seconds;
        std::uint64_t steps;
        std::string_view hex;
    };
    constexpr Fixture FIXTURES[]{
        {-0.0, 0, "00"},      {0x1.fffffffffffffp-4, 7, "07"},  // Just below 7.5 steps.
        {0.375, 23, "17"},                                      // 22.5 rounds up, not to even.
        {2.125, 128, "8100"}, {0x1.1111111111110p58, 0xfffffffffffff000ULL, "81ffffffffffffffe000"},
    };
    StepUpdatePacket target(-1.0);
    for (auto const& fixture : FIXTURES) {
        SCOPED_TRACE(fixture.hex);
        auto bytes = hex_decode(fixture.hex);
        DataStreamBuffer encoded;
        encoded.set_stream_compatibility_version(LEGACY_VERSION);
        ASSERT_TRUE(StepUpdatePacket(fixture.seconds).write(encoded));
        EXPECT_EQ(encoded.data(), bytes);
        DataStreamReader input(bytes.span());
        input.set_stream_compatibility_version(LEGACY_VERSION);
        ASSERT_TRUE(target.read(input));
        EXPECT_EQ(target.remoteTime, static_cast<double>(fixture.steps) / 60.0);
        EXPECT_EQ(input.remaining(), 0u);
    }

    // The largest received VLQ is valid even though binary64 cannot represent
    // all its ticks: decoding is not subject to the outgoing range check.
    auto maximum = hex_decode("81ffffffffffffffff7f");
    DataStreamReader input(maximum.span());
    input.set_stream_compatibility_version(LEGACY_VERSION);
    ASSERT_TRUE(target.read(input));
    EXPECT_EQ(target.remoteTime, 0x1p64 / 60.0);
}

TEST(StepUpdateWire, ModernPreservesFiniteBinary64Bits) {
    for (auto bits :
         {0ULL, 0x8000000000000000ULL, 1ULL, 0xbff123456789abcdULL, 0x7fefffffffffffffULL}) {
        SCOPED_TRACE(bits);
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write(static_cast<std::uint64_t>(bits)));
        for (auto version : {VersionNumber{1}, OPEN_PROTOCOL_VERSION}) {
            DataStreamReader input(bytes.span());
            input.set_stream_compatibility_version(version);
            StepUpdatePacket target;
            ASSERT_TRUE(target.read(input));
            EXPECT_EQ(std::bit_cast<std::uint64_t>(target.remoteTime), bits);
            EXPECT_EQ(input.remaining(), 0u);
            DataStreamBuffer encoded;
            encoded.set_stream_compatibility_version(version);
            ASSERT_TRUE(target.write(encoded));
            EXPECT_EQ(encoded.data(), bytes.data());
        }
    }
}

TEST(StepUpdateWire, RejectsInvalidValuesBeforeWritingOrReplacingTime) {
    StepUpdatePacket target(13.25);
    for (auto bits : {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000001ULL}) {
        SCOPED_TRACE(bits);
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write(static_cast<std::uint64_t>(bits)));
        DataStreamReader input(bytes.span());
        EXPECT_FALSE(target.read(input));
        EXPECT_EQ(target.remoteTime, 13.25);

        // Materialize nonfinite binary64 inputs even with Release FP flags.
        volatile std::uint64_t runtimeBits = bits;
        StepUpdatePacket packet(std::bit_cast<double>(static_cast<std::uint64_t>(runtimeBits)));
        for (auto version : {LEGACY_VERSION, OPEN_PROTOCOL_VERSION}) {
            DataStreamBuffer output;
            output.set_stream_compatibility_version(version);
            EXPECT_FALSE(packet.write(output));
            EXPECT_TRUE(output.empty());
        }
    }
    for (double seconds :
         {-0.001, 0x1.1111111111111p58, 0x1p64, std::numeric_limits<double>::max()}) {
        SCOPED_TRACE(seconds);
        DataStreamBuffer output;
        output.set_stream_compatibility_version(LEGACY_VERSION);
        EXPECT_FALSE(StepUpdatePacket(seconds).write(output));
        EXPECT_TRUE(output.empty());
    }
}

TEST(StepUpdateWire, TruncatedPayloadsPreservePreviousTime) {
    StepUpdatePacket target(13.25);
    for (auto version : {LEGACY_VERSION, OPEN_PROTOCOL_VERSION}) {
        auto bytes =
            hex_decode(version == LEGACY_VERSION ? "81ffffffffffffffe000" : "bff123456789abcd");
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            SCOPED_TRACE(n);
            DataStreamReader input(bytes.span().first(n));
            input.set_stream_compatibility_version(version);
            EXPECT_FALSE(target.read(input));
            EXPECT_EQ(target.remoteTime, 13.25);
        }
    }
}

namespace {

const GameTestRegistration
    HANDSHAKE_VERSION_RANGE("UniverseConnections", "HandshakeVersionRange", [](GameTest&) {
        EXPECT_EQ(read_open_protocol_version(JsonObject{}, 1), 1u);
        EXPECT_EQ(read_open_protocol_version(JsonObject{{"openProtocolVersion", Json()}},
                                             LEGACY_VERSION),
                  LEGACY_VERSION);
        auto readVersion = [](Json version) {
            return read_open_protocol_version(JsonObject{{"openProtocolVersion",
                                                          std::move(version)}},
                                              1);
        };
        constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
        EXPECT_EQ(readVersion(0), LEGACY_VERSION);
        EXPECT_EQ(readVersion(MAX_VERSION), MAX_VERSION);
        for (auto invalid : {std::int64_t(MAX_VERSION) + 1, std::int64_t(-1)}) {
            auto version = readVersion(invalid);
            ASSERT_FALSE(version);
            EXPECT_TRUE(version.error().is<UniverseConnectionException>());
        }
        auto malformed = readVersion("18");
        ASSERT_FALSE(malformed);
        EXPECT_TRUE(malformed.error().is<JsonException>());
    });

const GameTestRegistration LOCAL_LEGACY_HANDSHAKE(
    "UniverseConnections", "LocalForcedLegacyHandshake", [](GameTest& fixture) {
        auto legacy = TestUniverse::create(fixture.root(), Vec2U(100, 100), true);
        ASSERT_TRUE(legacy) << legacy.error().what();
        auto context = (*legacy)->client()->client_context();
        fixture.check(context &&
                          !context->net_compatibility_rules().supports_sub_world_retirement() &&
                          !context->net_compatibility_rules().supports_status_effect_names() &&
                          !(*legacy)
                               ->world_client()
                               ->client_state()
                               .net_compatibility_rules()
                               .supports_status_effect_names(),
                      "force-legacy never enables negotiated Open protocol capabilities");
        ASSERT_TRUE((*legacy)->close());

        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto settings = (*config)->get("connectionSettings");
        ASSERT_TRUE(settings);
        auto strict = settings->set("requireLatestVersion", true);
        ASSERT_TRUE(strict);
        ASSERT_TRUE((*config)->set("connectionSettings", *strict));
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("connectionSettings", *settings)); });
        testing::TestPartResultArray errors;
        auto rejected = [&] {
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
            return TestUniverse::create(fixture.root(), Vec2U(100, 100), true);
        }();
        ASSERT_EQ(errors.size(), 1);
        auto const& logged = errors.GetTestPartResult(0);
        EXPECT_EQ(logged.type(), testing::TestPartResult::kNonFatalFailure);
        EXPECT_TRUE(std::string_view(logged.message())
                        .contains("UniverseClient: Join failed: OpenStarbound protocol"));
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(std::string_view(rejected.error().what()).contains("or later is required"));
        auto current = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        ASSERT_TRUE(current) << current.error().what();
        ASSERT_TRUE((*current)->close());
    });

const GameTestRegistration LOCAL_STATUS_EFFECT_NAMES_HANDSHAKE(
    "UniverseConnections", "LocalStatusEffectNamesHandshake", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), Vec2U(100, 100));
        if (!fixture.check(bool(universe),
                           universe ? "open the local universe" : universe.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*universe)->close()), "close the negotiated connection"); });
        auto& client = *(*universe)->client();
        auto context = client.client_context();
        if (!fixture.check(context &&
                               context->net_compatibility_rules().supports_status_effect_names() &&
                               (*universe)
                                   ->world_client()
                                   ->client_state()
                                   .net_compatibility_rules()
                                   .supports_status_effect_names(),
                           "the negotiated capability reaches both the client context and its "
                           "primary world"))
            return;

        auto headless = WorldClient::create(fixture.root(), MIN_CLIENT_SUB_WORLD_ID, client);
        if (!fixture.check(bool(headless), "create a headless world for the same connection"))
            return;
        fixture.check((*headless)->client_state().net_compatibility_rules() ==
                          context->net_compatibility_rules(),
                      "headless world inherits the same negotiated rules");
        if (!fixture.check(bool((*headless)->close()), "close the unused headless world"))
            return;

        auto player = client.main_player();
        auto uuid = player->uuid();
        if (!fixture.check(uuid && (*universe)->warp_player(ClientShipWorldId(*uuid)),
                           "enter the local player's ship"))
            return;
        String const effect = "ghostlyglow";
        if (!fixture.check(player->status_controller().add_ephemeral_effect({effect, 60.0f}) &&
                               player->status_controller().unique_status_effect_active(effect),
                           "apply a native effect to the outbound player entity"))
            return;
        bool serverHasName = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!serverHasName && std::chrono::steady_clock::now() < deadline) {
            if (!fixture.check(bool((*universe)->update()), "publish the owned entity update"))
                return;
            auto checked =
                (*universe)
                    ->server()
                    ->execute_for_client(context->connection_id(),
                                         [&](WorldServer&, std::shared_ptr<Player> replica)
                                             -> std::expected<void, StarException> {
                                             serverHasName =
                                                 replica->status_controller()
                                                     .unique_status_effect_active(effect);
                                             return {};
                                         });
            if (!fixture.check(bool(checked),
                               "inspect the server-owned player replica under the world lock"))
                return;
        }
        fixture.check(serverHasName,
                      "the server negotiated and decoded the same named player status effect");
    });

const GameTestRegistration PACKET_NAMES_PRESERVE_WIRE_AND_LUA_SPELLING(
    "UniverseConnections", "PacketNamesPreserveWireAndLuaSpelling", [](GameTest& fixture) {
        for (unsigned wire = 0; wire <= std::to_underlying(PacketType::UniverseMessageResponse);
             ++wire) {
            auto type = static_cast<PacketType>(wire);
            auto name = packet_type_name(type);
            if (!fixture.check(bool(name), name ? "look up wire packet name" : name.error().what()))
                return;
            fixture.check(packet_type_from_name(*name) == type, *name);
            auto decoded = create_packet(type);
            if (!fixture.check(bool(decoded), decoded ? *name : decoded.error().what()))
                return;
            fixture.check((*decoded)->type() == type, *name);
        }

        // The public spelling is intentionally not the C++ enumerator name.
        auto alias = packet_type_from_name("eNTiTyUPdAtE");
        if (!fixture.check(bool(alias), alias ? "resolve EntityUpdate" : alias.error().what()))
            return;
        fixture.check(std::to_underlying(*alias) == 51u, "EntityUpdate remains wire ID 51");
        auto packet = create_packet(*alias);
        if (!fixture.check(bool(packet), packet ? "construct EntityUpdate" : packet.error().what()))
            return;
        fixture.check(is<EntityUpdateSetPacket>(*packet), "query reaches the concrete packet type");
        fixture.check(is<PacketBase<PacketType::EntityUpdateSet>>(*packet),
                      "query reaches its wire-typed base");
        fixture.check(is<Packet>(*packet), "query reaches the Packet root");
        fixture.check(!is<PacketBase<PacketType::EntityCreate>>(*packet),
                      "query rejects another packet's wire-typed base");
        fixture.check((*packet)->dynamic_type_name().ends_with("EntityUpdateSetPacket"),
                      "report the concrete type name");
        auto name = packet_type_name((*packet)->type());
        if (!fixture.check(bool(name), name ? "look up EntityUpdate name" : name.error().what()))
            return;
        fixture.check(Star::format("on{}Packet", *name) == "onEntityUpdatePacket",
                      "preserve the Lua event name");

        for (std::string_view miss : {"EntityUpdateSet", "日本語"}) {
            auto result = packet_type_from_name(miss);
            fixture.check(!result && result.error().is<MapException>() &&
                              std::string_view(result.error().what()).contains(miss),
                          miss);
        }
        auto invalid = packet_type_from_name(std::string_view("Ping\xff", 5));
        fixture.check(!invalid && invalid.error().is<UnicodeException>(),
                      "reject malformed UTF-8 names");
        RandomService random(473);
        RandomService reference(473);
        for (unsigned wire : {std::to_underlying(PacketType::UniverseMessageResponse) + 1u, 255u}) {
            auto type = static_cast<PacketType>(wire);
            auto unnamed = packet_type_name(type);
            fixture.check(!unnamed && unnamed.error().is<MapException>(),
                          "invalid wire ID has no name");
            auto decoded = create_packet(type);
            fixture.check(!decoded && decoded.error().is<StarPacketException>(),
                          "invalid wire ID cannot be decoded");
            auto outgoing = create_packet(random, type, std::nullopt);
            fixture.check(!outgoing && outgoing.error().is<StarPacketException>(),
                          "invalid wire ID cannot be sent");
        }
        fixture.check(random.next_u64() == reference.next_u64(),
                      "invalid wire IDs consume no random draws");
    });

const GameTestRegistration PACKET_FACTORY_OUTGOING_IDENTITY(
    "UniverseConnections", "PacketFactoryPreservesOutgoingIdentityDraws", [](GameTest& fixture) {
        RandomService random(241);
        RandomService reference(241);
        auto checkIdentity = [&]<std::derived_from<Packet> T>(std::invocable<T const&> auto
                                                                  identity,
                                                              std::optional<Json> const& args =
                                                                  std::nullopt) {
            auto staged = create_packet(T::PACKET_TYPE);
            if (!fixture.check(bool(staged),
                               staged ? "stage packet for decoding" : staged.error().what()))
                return;
            auto stagedPacket = as<T>(*staged);
            if (!fixture.check(bool(stagedPacket), "staging constructs the requested packet type"))
                return;
            fixture.check(std::invoke(identity, std::as_const(*stagedPacket)) == Uuid::nil(),
                          "wire staging leaves identity unset");

            auto outgoing = create_packet(random, T::PACKET_TYPE, args);
            if (!fixture.check(bool(outgoing),
                               outgoing ? "construct outgoing packet" : outgoing.error().what()))
                return;
            auto outgoingPacket = as<T>(*outgoing);
            if (!fixture.check(bool(outgoingPacket),
                               "outgoing factory constructs the requested packet type"))
                return;
            fixture.check(std::invoke(identity, std::as_const(*outgoingPacket)) == Uuid(reference),
                          "outgoing factory generates the next identity from the supplied stream");
        };

        checkIdentity.operator()<ConnectSuccessPacket>(&ConnectSuccessPacket::serverUuid);
        checkIdentity.operator()<ClientConnectPacket>(&ClientConnectPacket::playerUuid);
        checkIdentity.operator()<EntityInteractPacket>(&EntityInteractPacket::requestId);
        checkIdentity.operator()<EntityInteractResultPacket>(
            &EntityInteractResultPacket::requestId);
        checkIdentity.operator()<EntityMessagePacket>(&EntityMessagePacket::uuid);
        checkIdentity.operator()<EntityMessageResponsePacket>(&EntityMessageResponsePacket::uuid);
        checkIdentity.operator()<SystemWorldStartPacket>(
            [](SystemWorldStartPacket const& packet) -> Uuid const& {
                return packet.clientShip.first;
            });
        checkIdentity.operator()<SystemObjectDestroyPacket>(&SystemObjectDestroyPacket::objectUuid);
        checkIdentity.operator()<SystemShipDestroyPacket>(&SystemShipDestroyPacket::shipUuid);
        checkIdentity.operator()<SystemObjectSpawnPacket>(&SystemObjectSpawnPacket::uuid);
        checkIdentity.operator()<UniverseMessage>(&UniverseMessage::uuid);
        checkIdentity.operator()<UniverseMessageResponse>(&UniverseMessageResponse::uuid, Json{});

        auto noIdentity = create_packet(random, PacketType::Ping, std::nullopt);
        fixture.check(bool(noIdentity), "construct outgoing Ping");
        fixture.check(random.next_u64() == reference.next_u64(), "Ping consumes no random draws");

        auto explicitUuid = Uuid::nil();
        auto parsed = create_packet(random, PacketType::EntityMessage,
                                    JsonObject{{"entityId", 42},
                                               {"message", "example"},
                                               {"args", JsonArray{}},
                                               {"uuid", explicitUuid.hex()},
                                               {"fromConnection", 0}});
        if (!fixture.check(bool(parsed),
                           parsed ? "construct EntityMessage from JSON" : parsed.error().what()))
            return;
        auto message = as<EntityMessagePacket>(*parsed);
        fixture.check(message && message->uuid == explicitUuid,
                      "explicit JSON identity replaces the generated identity");
        static_cast<void>(Uuid(reference));
        fixture.check(random.next_u64() == reference.next_u64(),
                      "explicit identity still consumes the historical draw");

        auto invalidJson = create_packet(random, PacketType::EntityMessage, JsonObject{});
        fixture.check(!invalidJson && invalidJson.error().is<JsonException>(),
                      "invalid JSON is rejected");
        static_cast<void>(Uuid(reference));
        fixture.check(random.next_u64() == reference.next_u64(),
                      "invalid JSON still consumes the historical draw");
    });

const GameTestRegistration SUBWORLD_PACKET_REPLACEMENT(
    "UniverseConnections", "SubworldPacketReadReplacesOnlyCompleteGroup", [](GameTest& fixture) {
        ClientSubWorldPackets target(7, {std::make_shared<StepUpdatePacket>(3.0)});
        ClientSubWorldPackets replacement(11, {std::make_shared<StepUpdatePacket>(0.249)});
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(LEGACY_VERSION);
        if (!fixture.check(bool(replacement.write(wire)), "encode legacy subworld group"))
            return;
        if (!fixture.check(wire.size() == 8 && wire.span().back() == 15,
                           "write one legacy 15-step child"))
            return;
        DataStreamReader first(wire.span());
        first.set_stream_compatibility_version(LEGACY_VERSION);
        if (!fixture.check(bool(target.read(first)) && target.subWorldId == 11 &&
                               target.packets.size() == 1,
                           "replace old group and identity"))
            return;
        auto step = as<StepUpdatePacket>(target.packets.front());
        if (!fixture.check(step && step->remoteTime == 0.25,
                           "children inherit legacy time encoding"))
            return;

        ClientSubWorldPackets incomplete(17, {std::make_shared<StepUpdatePacket>(1.0),
                                              std::make_shared<StepUpdatePacket>(2.0)});
        DataStreamBuffer next;
        if (!fixture.check(bool(incomplete.write(next)), "encode two children"))
            return;
        DataStreamReader truncated(next.span().first(next.size() - 1));
        if (!fixture.check(!target.read(truncated), "reject truncated final child"))
            return;
        if (!fixture.check(target.subWorldId == 11 && target.packets.size() == 1 &&
                               target.packets.front() == step,
                           "failed group preserves previously published child and identity"))
            return;

        DataStreamBuffer empty;
        if (!fixture.check(bool(ClientSubWorldPackets(23, {}).write(empty)), "encode empty group"))
            return;
        DataStreamReader last(empty.span());
        fixture.check(bool(target.read(last)) && target.subWorldId == 23 && target.packets.empty(),
                      "empty group clears the previous generation");
    });

struct SubworldTransmission {
    ClientSubWorldId id;
    bool detach;
    List<String> lookups;

    bool operator==(SubworldTransmission const&) const = default;
};

// Observe the client end of a real server connection. Snapshot the data before
// forwarding: the server takes ownership of each group's child packets.
class SubworldPacketObserver final : public PacketSocket {
public:
    SubworldPacketObserver(std::unique_ptr<LocalPacketSocket> socket,
                           List<SubworldTransmission>& transmissions)
        : socket_(std::move(socket)),
          transmissions_(transmissions) {}

    bool is_open() const override {
        return socket_->is_open();
    }
    void close() override {
        socket_->close();
    }
    std::expected<void, StarException>
    send_packets(List<std::shared_ptr<Packet>> packets) override {
        List<SubworldTransmission> sent;
        for (auto const& packet : packets) {
            if (auto group = as_ref<ClientSubWorldPackets>(*packet)) {
                auto& transmission =
                    sent.emplace_back(group->get().subWorldId, false, List<String>{});
                for (auto const& child : group->get().packets)
                    if (auto lookup = as_ref<FindUniqueEntityPacket>(*child))
                        transmission.lookups.push_back(lookup->get().uniqueEntityId);
            } else if (auto request = as_ref<ClientSubWorldRequest>(*packet);
                       request && std::holds_alternative<std::monostate>(request->get().worldId)) {
                sent.emplace_back(request->get().subWorldId, true, List<String>{});
            }
        }
        if (auto forwarded = socket_->send_packets(std::move(packets)); !forwarded)
            return std::unexpected(std::move(forwarded.error()));
        transmissions_.append_range(std::move(sent));
        return {};
    }
    std::expected<List<std::shared_ptr<Packet>>, StarException> receive_packets() override {
        return socket_->receive_packets();
    }
    bool sent_packets_pending() const override {
        return socket_->sent_packets_pending();
    }
    std::expected<bool, StarException> write_data() override {
        return socket_->write_data();
    }
    std::expected<bool, StarException> read_data() override {
        return socket_->read_data();
    }
    std::expected<void, StarException>
    wait_for_data(bool writable, std::chrono::steady_clock::time_point deadline) override {
        return socket_->wait_for_data(writable, deadline);
    }
    void set_net_rules(NetCompatibilityRules rules) override {
        socket_->set_net_rules(rules);
    }
    NetCompatibilityRules net_rules() const override {
        return socket_->net_rules();
    }
private:
    std::unique_ptr<LocalPacketSocket> socket_;
    List<SubworldTransmission>& transmissions_;
};

class SubworldUpdateFailureSink final : public LogSink {
public:
    SubworldUpdateFailureSink() {
        set_level(LogLevel::Info);
    }
    std::expected<void, StarException> log(std::string_view message, LogLevel level) override {
        if (level == LogLevel::Info && message == "subworld fixture update") {
            ++failures;
            return std::unexpected(StarException("Subworld fixture log sink failure"));
        }
        if (level == LogLevel::Error && message.starts_with("WorldClientThread error:"))
            ++reports;
        return {};
    }

    std::atomic<unsigned> failures{};
    std::atomic<unsigned> reports{};
};

const GameTestRegistration SUBWORLD_RETIREMENT(
    "UniverseConnections", "SubworldRetirementFencesMailboxAndIdReuse", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/universeScriptContexts","value":{"subWorldFence":["/subworld_universe.lua"]}},
    {"op":"add","path":"/subWorldScriptContexts","value":{"subWorldFence":["/subworld_mailbox.lua"]}}
  ])"),
                                     File::relative_to(overlay, "client.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"(
    function init()
      message.setHandler("subworldDeferredReply", subWorldFence.deferReply)
      message.setHandler("subworldMainSessionEcho", function(_, _, payload)
        return payload
      end)
    end
    function onClientSubWorldRejectPacket()
      subWorldFence.interceptRejection()
    end
    function subWorldRejected(id)
      subWorldFence.recordRejection(id)
    end
    function uninit()
      subWorldFence.testShutdownAdmission()
    end
  )"),
                                     File::relative_to(overlay, "subworld_universe.lua")));
        ASSERT_TRUE(File::write_file(String(R"(
    local steps = 0
    function init()
      script.setUpdateDelta(1)
      message.setHandler("subworldSteps", function()
        return steps
      end)
      local generation = root.getConfiguration("subWorldTestGeneration") + 1
      root.setConfiguration("subWorldTestGeneration", generation)
      message.setHandler("subworldObserve", function(_, _, tag)
        return {generation, tag}
      end)
      message.setHandler("subworldDeferred", function()
        local pending = universe.sendOwnUniverseMessage("subworldDeferredReply")
        root.setConfiguration("subWorldTestDeferredDispatched", true)
        return pending
      end)
      message.setHandler("subworldQueueLookup", function(_, _, uniqueId)
        world.findUniqueEntity(uniqueId)
        return true
      end)
      message.setHandler("subworldNaturalRetire", function()
        world.findUniqueEntity("subworldFenceFirst")
        world.findUniqueEntity("subworldFenceLast")
        world.unload()
        return true
      end)
    end
    function update()
      steps = steps + 1
      if root.getConfiguration("subWorldTestFault") then
        sb.logInfo("subworld fixture update")
      end
    end
  )"),
                                     File::relative_to(overlay, "subworld_mailbox.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto config = (*root)->configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE((*config)->set("disallowClientSubWorlds", true));
        ASSERT_TRUE((*config)->set("subWorldTestGeneration", 0));
        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        ASSERT_TRUE((*config)->set("subWorldTestFault", false));

        bool cancelAtRejection = true;
        bool staleRejectionSeen = false;
        bool rejectedDuringShutdown = false;
        WorldId ship;
        List<ClientSubWorldId> reportedRejections;
        auto deferredReply = RpcPromise<Json>::make_pair();
        List<SubworldTransmission> transmissions;
        auto universe = TestUniverse::create(**root, Vec2U(100, 100));
        ASSERT_TRUE(universe) << universe.error().what();
        auto& client = *(*universe)->client();
        auto& server = *(*universe)->server();
        auto waitUntil = [&](auto&& condition, bool updateClient = true) {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!condition()) {
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                if (updateClient) {
                    auto updated = (*universe)->update();
                    if (!updated) {
                        ADD_FAILURE() << updated.error().what();
                        return false;
                    }
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            return true;
        };

        // Reconnect the fixture's real client through the observing socket;
        // the server side remains an ordinary unmodified local connection.
        auto player = client.main_player();
        ASSERT_TRUE(client.disconnect());
        ASSERT_TRUE(waitUntil([&] { return server.number_of_clients() == 0; }, false));
        // The observed session needs a live main world, not a freshly generated intro mission.
        player->log().set_intro_complete(true);
        ASSERT_TRUE(client.set_main_player(std::move(player)));
        auto pair = LocalPacketSocket::open_pair();
        ASSERT_TRUE(server.add_client(UniverseConnection(std::move(pair.first))));
        auto connected =
            client.connect(UniverseConnection(
                               std::make_unique<SubworldPacketObserver>(std::move(pair.second),
                                                                        transmissions)),
                           true, "", "", false);
        ASSERT_TRUE(connected) << connected.error().what();
        ASSERT_FALSE(*connected) << (*connected)->utf8();
        ASSERT_TRUE(
            client.client_context()->net_compatibility_rules().supports_sub_world_retirement());
        auto uuid = client.main_player()->uuid();
        ASSERT_TRUE(uuid);
        ship = ClientShipWorldId(*uuid);
        auto id = client.create_sub_world();
        ASSERT_TRUE(id) << id.error().what();
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("interceptRejection",
                                                [&]() -> std::expected<void, StarException> {
                                                    if (!std::exchange(cancelAtRejection, false))
                                                        return {};
                                                    staleRejectionSeen = true;
                                                    return client.destroy_sub_world_on_world(ship);
                                                }));
        ASSERT_TRUE(callbacks.register_callback("recordRejection", [&](ClientSubWorldId rejected) {
            reportedRejections.push_back(rejected);
        }));
        ASSERT_TRUE(callbacks.register_callback("deferReply", [&] { return deferredReply.first; }));
        ASSERT_TRUE(
            callbacks
                .register_callback("testShutdownAdmission",
                                   [&]() -> std::expected<void, StarException> {
                                       auto message =
                                           client
                                               .send_sub_world_on_world_message(ship,
                                                                                "subworldObserve");
                                       if (!message)
                                           return std::unexpected(std::move(message.error()));
                                       auto failed = message->failed();
                                       if (!failed)
                                           return std::unexpected(std::move(failed.error()));
                                       rejectedDuringShutdown =
                                           *failed && !client.create_sub_world() &&
                                           !client.sub_world_exists_on_world(ship);
                                       return {};
                                   }));
        ASSERT_TRUE(client.set_lua_callbacks("subWorldFence", callbacks));
        ASSERT_TRUE(client.start_lua_scripts());
        auto script = client.script_context("subWorldFence");
        ASSERT_TRUE(script && script->context()) << "load the isolated universe script";
        auto hook = script->context()->get<LuaFunction>("onClientSubWorldRejectPacket");
        ASSERT_TRUE(hook) << hook.error().what();

        ASSERT_TRUE(waitUntil([&] {
            return client.is_connected() && client.world_client()->in_world();
        })) << "connected="
            << client.is_connected()
            << ", disconnect reason=" << client.disconnect_reason().value_or("<none>").utf8();
        std::weak_ptr<WorldClient> const mainWorld = client.world_client();
        auto const connectionId = client.client_context()->connection_id();
        auto isFinished = [](RpcPromise<Json> const& promise) {
            auto status = promise.finished();
            EXPECT_TRUE(status);
            return status && *status;
        };
        auto awaitDeferredDispatch = [&] {
            return waitUntil(
                [&] { return (*config)->get("subWorldTestDeferredDispatched") == Json(true); });
        };
        auto const detached = List<SubworldTransmission>{{*id, true, {}}};

        ASSERT_TRUE(client.set_sub_world_world(*id, ship));
        auto old = client.send_sub_world_on_world_message(ship, "subworldObserve", {"discard"});
        ASSERT_TRUE(old);
        EXPECT_FALSE(isFinished(*old));
        EXPECT_TRUE(client.sub_world_exists_on_world(ship));
        // The real server rejected the request. The Lua packet interceptor
        // retires it before native dispatch of that same ID-only rejection.
        ASSERT_TRUE(waitUntil([&] { return staleRejectionSeen || isFinished(*old); }))
            << "the server never rejected the disallowed subworld";
        ASSERT_TRUE(staleRejectionSeen) << "the packet interceptor did not retire the assignment";
        EXPECT_EQ(old->status(), RpcPromiseStatus::Failed);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));
        EXPECT_TRUE(reportedRejections.empty());
        EXPECT_FALSE(client.set_sub_world_world(*id, ship))
            << "the old rejection cannot release a slot awaiting the detach acknowledgment";

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        auto denied = client.send_sub_world_on_world_message(ship, "subworldObserve", {"denied"});
        ASSERT_TRUE(denied);
        ASSERT_TRUE(waitUntil([&] { return !reportedRejections.empty(); }));
        EXPECT_EQ(reportedRejections, (List<ClientSubWorldId>{*id}));
        EXPECT_EQ(denied->status(), RpcPromiseStatus::Failed);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));

        ASSERT_TRUE((*config)->set("disallowClientSubWorlds", false));
        ASSERT_TRUE(client.set_sub_world_world(*id, ship));
        auto first = client.send_sub_world_on_world_message(ship, "subworldObserve", {"first"});
        ASSERT_TRUE(first);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*first); }));
        EXPECT_EQ(first->result(), Json(JsonArray{1, "first"}));

        auto readWorkerSteps = [&]() -> std::expected<std::uint64_t, StarException> {
            auto sample = client.send_sub_world_on_world_message(ship, "subworldSteps");
            if (!sample)
                return std::unexpected(std::move(sample.error()));
            if (!waitUntil([&] { return isFinished(*sample); }, false))
                return std::unexpected(
                    StarException("Subworld did not answer a step-count request"));
            auto result = sample->result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (!*result)
                return std::unexpected(StarException("Subworld step-count request had no reply"));
            return (**result).as<std::uint64_t>();
        };
        // This local server and client share a Root. Change its live scale
        // without pumping the owner; the worker must still answer at scale zero.
        ASSERT_TRUE(server.set_timescale(0.0f));
        ASSERT_TRUE(readWorkerSteps());  // Allow a step already in progress.
        auto pausedSteps = readWorkerSteps();
        ASSERT_TRUE(pausedSteps) << pausedSteps.error().what();
        auto stillPaused = readWorkerSteps();
        ASSERT_TRUE(stillPaused) << stillPaused.error().what();
        EXPECT_EQ(*stillPaused, *pausedSteps);
        ASSERT_TRUE(server.set_timescale(1.0f));
        ASSERT_TRUE(readWorkerSteps());  // Allow the last zero-scale step.
        auto resumedSteps = readWorkerSteps();
        ASSERT_TRUE(resumedSteps) << resumedSteps.error().what();
        EXPECT_GT(*resumedSteps, *stillPaused);

        auto deferred = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(deferred);
        ASSERT_TRUE(awaitDeferredDispatch())
            << "the ready worker never dispatched the deferred message";
        EXPECT_FALSE(isFinished(*deferred));
        transmissions.clear();
        auto discard = client.send_sub_world_on_world_message(ship, "subworldQueueLookup",
                                                              {"subworldFenceDiscard"});
        ASSERT_TRUE(discard);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*discard); }, false));
        ASSERT_EQ(discard->result(), Json(true));
        // The next mailbox dispatch runs after the previous tick has published
        // its lookup. Leave it unread by the owner, then explicitly stop.
        auto afterDiscard =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"after discard"});
        ASSERT_TRUE(afterDiscard);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterDiscard); }, false));
        ASSERT_EQ(afterDiscard->result(), Json(JsonArray{1, "after discard"}));
        ASSERT_TRUE(client.destroy_sub_world_on_world(ship));
        EXPECT_EQ(deferred->status(), RpcPromiseStatus::Cancelled);
        EXPECT_FALSE(client.sub_world_exists_on_world(ship));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship));

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        EXPECT_EQ(transmissions, detached) << "explicit stop must not forward the old world batch";
        auto second = client.send_sub_world_on_world_message(ship, "subworldObserve", {"second"});
        ASSERT_TRUE(second);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*second); }));
        EXPECT_EQ(second->result(), Json(JsonArray{2, "second"}));

        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        auto naturalPending = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(naturalPending);
        ASSERT_TRUE(awaitDeferredDispatch());
        EXPECT_FALSE(isFinished(*naturalPending));
        transmissions.clear();
        auto natural = client.send_sub_world_on_world_message(ship, "subworldNaturalRetire");
        ASSERT_TRUE(natural);
        // Do not advance the owner. Cancellation of an already-dispatched
        // deferred reply witnesses worker exit after the final batch was published.
        ASSERT_TRUE(waitUntil([&] { return isFinished(*naturalPending); }, false));
        ASSERT_EQ(naturalPending->status(), RpcPromiseStatus::Cancelled);
        ASSERT_EQ(natural->result(), Json(true));
        ASSERT_TRUE(client.sub_world_exists_on_world(ship));
        ASSERT_TRUE(transmissions.empty());
        ASSERT_TRUE(waitUntil([&] { return !client.sub_world_exists_on_world(ship); }));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship)) << "detach needs the server's fence";
        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        ASSERT_FALSE(transmissions.empty());
        EXPECT_EQ(transmissions.back(), detached.front());
        List<SubworldTransmission> naturalTail;
        for (auto const& transmission : transmissions)
            if (transmission.detach || !transmission.lookups.empty())
                naturalTail.push_back(transmission);
        EXPECT_EQ(naturalTail,
                  (List<SubworldTransmission>{{*id,
                                               false,
                                               {"subworldFenceFirst", "subworldFenceLast"}},
                                              {*id, true, {}}}));

        ASSERT_TRUE((*config)->set("subWorldTestDeferredDispatched", false));
        auto faultPending = client.send_sub_world_on_world_message(ship, "subworldDeferred");
        ASSERT_TRUE(faultPending);
        ASSERT_TRUE(awaitDeferredDispatch());
        EXPECT_FALSE(isFinished(*faultPending));
        auto failureSink = std::make_shared<SubworldUpdateFailureSink>();
        (*root)->logger().add_sink(failureSink);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(failureSink); });
        // Park the owner so this marked group cannot already be in the connection.
        auto faultLookup = client.send_sub_world_on_world_message(ship, "subworldQueueLookup",
                                                                  {"subworldFenceFault"});
        ASSERT_TRUE(faultLookup);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*faultLookup); }, false));
        ASSERT_EQ(faultLookup->result(), Json(true));
        auto afterLookup =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"queued"});
        ASSERT_TRUE(afterLookup);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterLookup); }, false));
        ASSERT_EQ(afterLookup->result(), Json(JsonArray{3, "queued"}));
        ASSERT_TRUE((*config)->set("subWorldTestFault", true));
        ASSERT_TRUE(waitUntil([&] { return isFinished(*faultPending); }, false));
        ASSERT_EQ(faultPending->status(), RpcPromiseStatus::Cancelled);
        ASSERT_EQ(failureSink->failures.load(), 1u);
        ASSERT_TRUE((*config)->set("subWorldTestFault", false));
        transmissions.clear();
        ASSERT_TRUE(waitUntil([&] { return !client.sub_world_exists_on_world(ship); }));
        EXPECT_FALSE(client.set_sub_world_world(*id, ship));

        auto echo = server.send_universe_message(connectionId, "subworldMainSessionEcho",
                                                 {"main session survived"});
        ASSERT_TRUE(echo);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*echo); }));
        EXPECT_EQ(echo->result(), Json("main session survived"));
        ASSERT_TRUE(client.is_connected());
        EXPECT_EQ(client.client_context()->connection_id(), connectionId);
        ASSERT_EQ(client.world_client(), mainWorld.lock());
        EXPECT_TRUE(client.world_client()->in_world());

        ASSERT_TRUE(waitUntil([&] { return bool(client.set_sub_world_world(*id, ship)); }));
        ASSERT_FALSE(transmissions.empty());
        EXPECT_EQ(transmissions.back(), detached.front());
        EXPECT_EQ(std::ranges::count(transmissions, true, &SubworldTransmission::detach), 1);
        for (auto const& transmission : transmissions)
            EXPECT_FALSE(transmission.lookups.contains("subworldFenceFault"))
                << "the faulted worker must discard groups not yet handed to the connection";
        EXPECT_EQ(failureSink->reports.load(), 1u);
        auto afterFault =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"after fault"});
        ASSERT_TRUE(afterFault);
        ASSERT_TRUE(waitUntil([&] { return isFinished(*afterFault); }));
        EXPECT_EQ(afterFault->result(), Json(JsonArray{4, "after fault"}));
        ASSERT_TRUE(client.destroy_sub_world_on_world(ship));
        auto replacement = client.get_sub_world_on_world(ship);
        ASSERT_TRUE(replacement);
        EXPECT_NE(*replacement, *id);
        auto disconnected =
            client.send_sub_world_on_world_message(ship, "subworldObserve", {"disconnect"});
        ASSERT_TRUE(disconnected);
        ASSERT_TRUE((*universe)->close());
        EXPECT_EQ(disconnected->status(), RpcPromiseStatus::Failed);
        EXPECT_TRUE(rejectedDuringShutdown);
    });

}  // namespace

namespace {

template <typename ResponsePacket>
void message_response_wire_compatibility() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);

    ResponsePacket defaultPacket;
    ASSERT_FALSE(defaultPacket.response.has_value());
    EXPECT_TRUE(defaultPacket.response.error().empty());
    DataStreamBuffer defaultWire;
    ASSERT_TRUE(defaultPacket.write(defaultWire));
    DataStreamBuffer expectedDefault;
    ASSERT_TRUE(expectedDefault.write<std::uint8_t>(1));
    ASSERT_TRUE(expectedDefault.write(String{}));
    ASSERT_TRUE(expectedDefault.write(defaultPacket.uuid));
    EXPECT_EQ(defaultWire.data(), expectedDefault.data());

    std::array<std::expected<Json, String>, 4> responses{std::unexpected(String{}),
                                                         std::unexpected(String("message failed")),
                                                         Json(),
                                                         Json(JsonObject{{"answer", 42},
                                                                         {"message", "received"}})};
    for (auto const& response : responses) {
        ResponsePacket packet(response, *uuid);
        DataStreamBuffer wire;
        ASSERT_TRUE(packet.write(wire));

        // These are the pre-migration domain bytes, not a generic expected codec.
        DataStreamBuffer legacyWire;
        ASSERT_TRUE(legacyWire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(legacyWire.write(*response));
        else
            ASSERT_TRUE(legacyWire.write(response.error()));
        ASSERT_TRUE(legacyWire.write(*uuid));
        EXPECT_EQ(wire.data(), legacyWire.data());

        ResponsePacket decoded;
        ASSERT_TRUE(wire.seek(0));
        ASSERT_TRUE(decoded.read(wire));
        EXPECT_EQ(decoded.response, response);
        EXPECT_EQ(decoded.uuid, *uuid);
        auto atEnd = wire.at_end();
        ASSERT_TRUE(atEnd);
        EXPECT_TRUE(*atEnd);
    }
}

template <typename ResponsePacket>
void message_response_unknown_tags() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    std::array<std::expected<Json, String>, 3> previousResponses{std::unexpected(String{}),
                                                                 std::unexpected(
                                                                     String("previous error")),
                                                                 Json("previous success")};
    for (std::uint8_t tag : {0, 3, 255}) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write(tag));
        ASSERT_TRUE(wire.write(*uuid));
        for (auto const& previous : previousResponses) {
            ResponsePacket decoded(previous, Uuid::nil());
            ASSERT_TRUE(wire.seek(0));
            ASSERT_TRUE(decoded.read(wire));
            EXPECT_EQ(decoded.response, previous);
            EXPECT_EQ(decoded.uuid, *uuid);
            auto atEnd = wire.at_end();
            ASSERT_TRUE(atEnd);
            EXPECT_TRUE(*atEnd);

            for (std::size_t length = 0; length < wire.size(); ++length) {
                SCOPED_TRACE(length);
                DataStreamExternalBuffer truncated(wire.span().first(length));
                ResponsePacket failed(previous, Uuid::nil());
                EXPECT_FALSE(failed.read(truncated));
                EXPECT_EQ(failed.response, previous);
                EXPECT_EQ(failed.uuid, Uuid::nil());
            }
        }
    }
}

template <typename ResponsePacket>
void message_response_decode_failures() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    std::array<std::expected<Json, String>, 2> responses{std::unexpected(String("new error")),
                                                         Json(JsonObject{
                                                             {"new", JsonArray{1, 2, 3}}})};
    std::array<std::expected<Json, String>, 3> previousResponses{std::unexpected(String{}),
                                                                 std::unexpected(
                                                                     String("previous error")),
                                                                 Json("previous success")};
    for (auto const& response : responses) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(wire.write(*response));
        else
            ASSERT_TRUE(wire.write(response.error()));
        auto payloadEnd = wire.size();
        ASSERT_TRUE(wire.write(*uuid));

        for (auto const& previous : previousResponses) {
            for (std::size_t length = 0; length < wire.size(); ++length) {
                SCOPED_TRACE(length);
                DataStreamExternalBuffer truncated(wire.span().first(length));
                ResponsePacket decoded(previous, Uuid::nil());
                EXPECT_FALSE(decoded.read(truncated));
                // Payload failure leaves the response intact; a complete payload is
                // committed even when the following UUID fails to decode.
                EXPECT_EQ(decoded.response, length < payloadEnd ? previous : response);
                EXPECT_EQ(decoded.uuid, Uuid::nil());
            }
        }
    }
}

}  // namespace

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_WIRE_COMPATIBILITY(
    "MessageResponsePackets", "EntityWireCompatibility",
    [](GameTest&) { message_response_wire_compatibility<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_WIRE_COMPATIBILITY(
    "MessageResponsePackets", "UniverseWireCompatibility",
    [](GameTest&) { message_response_wire_compatibility<UniverseMessageResponse>(); });

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_UNKNOWN_TAGS(
    "MessageResponsePackets", "EntityUnknownTags",
    [](GameTest&) { message_response_unknown_tags<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_UNKNOWN_TAGS(
    "MessageResponsePackets", "UniverseUnknownTags",
    [](GameTest&) { message_response_unknown_tags<UniverseMessageResponse>(); });

const GameTestRegistration ENTITY_MESSAGE_RESPONSE_DECODE_FAILURES(
    "MessageResponsePackets", "EntityDecodeFailures",
    [](GameTest&) { message_response_decode_failures<EntityMessageResponsePacket>(); });

const GameTestRegistration UNIVERSE_MESSAGE_RESPONSE_DECODE_FAILURES(
    "MessageResponsePackets", "UniverseDecodeFailures",
    [](GameTest&) { message_response_decode_failures<UniverseMessageResponse>(); });

namespace {

template <typename T>
bool check_route_result(std::expected<T, StarException> const& result,
                        std::source_location at = std::source_location::current()) {
    return GameTest::check(bool(result), result ? "" : result.error().what(), at);
}

std::expected<EntityId, StarException> add_route_replica(Root& root, WorldServer& world,
                                                         ConnectionId owner) {
    auto factory = root.content().get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto ready = (*player)->finalize_creation(); !ready)
        return std::unexpected(std::move(ready.error()));

    NetCompatibilityRules rules;
    auto store = (*player)->net_store(rules);
    if (!store)
        return std::unexpected(std::move(store.error()));
    auto state = (*player)->write_net_state(0, rules);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto space = connection_entity_space(owner);
    if (!space)
        return std::unexpected(std::move(space.error()));
    auto entity = space->first;
    auto accepted =
        world.handle_incoming_packets(owner,
                                      {std::make_shared<EntityCreatePacket>(EntityType::Player,
                                                                            std::move(*store),
                                                                            std::move(state->first),
                                                                            entity)});
    if (!accepted)
        return std::unexpected(std::move(accepted.error()));
    if (auto replica = world.entity(entity); !replica || !replica->is_slave())
        return std::unexpected(
            StarException("EntityCreate did not publish the reply owner's replica"));
    return entity;
}

template <typename PacketType>
std::shared_ptr<PacketType>
drain_route_packet(WorldServer& world, ConnectionId client, bool expected = true,
                   std::source_location at = std::source_location::current()) {
    auto outgoing = world.get_outgoing_packets(client);
    if (!check_route_result(outgoing, at))
        return {};
    std::shared_ptr<PacketType> found;
    for (auto const& packet : *outgoing) {
        if (auto candidate = as<PacketType>(packet)) {
            GameTest::check(!found, "The client queued more than one packet of the tested type",
                            at);
            found = std::move(candidate);
        }
    }
    GameTest::check(bool(found) == expected,
                    expected ? "Missing entity route packet" : "Unexpected entity route packet",
                    at);
    return found;
}

const GameTestRegistration ENTITY_REPLY_ROUTES(
    "EntityReplyRoutes", "OwnerValidationUuidIsolationAndDisconnect", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!check_route_result(storage))
            return;
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!check_route_result(created))
            return;
        auto& world = **created;
        auto close = make_scope_exit([&] { check_route_result(world.close()); });

        constexpr ConnectionId REQUESTER = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId SECOND_REQUESTER = REQUESTER + 1;
        constexpr ConnectionId RESPONDER = REQUESTER + 2;
        auto attach = [&](ConnectionId client) {
            auto added = world.add_client(client, SpawnTargetPosition(1024, 1024), true);
            return check_route_result(added) &&
                   fixture.check(*added, "Client should join the test world") &&
                   check_route_result(
                       world.handle_incoming_packets(client, {std::make_shared<
                                                                 WorldStartAcknowledgePacket>()}));
        };
        if (!attach(REQUESTER) || !attach(SECOND_REQUESTER) || !attach(RESPONDER))
            return;
        auto target = add_route_replica(root, world, RESPONDER);
        auto otherTarget = add_route_replica(root, world, SECOND_REQUESTER);
        if (!check_route_result(target) || !check_route_result(otherTarget))
            return;

        auto request = [&](ConnectionId client, EntityId entity, Uuid uuid) {
            return check_route_result(
                world.handle_incoming_packets(client,
                                              {std::make_shared<
                                                  EntityMessagePacket>(entity,
                                                                       "entityReplyLifecycle",
                                                                       JsonArray{}, uuid)}));
        };
        auto respond = [&](ConnectionId client, Uuid uuid, Json result) {
            return check_route_result(
                world.handle_incoming_packets(client,
                                              {std::make_shared<
                                                  EntityMessageResponsePacket>(std::move(result),
                                                                               uuid)}));
        };
        auto expectResponse = [&](ConnectionId client, Uuid uuid,
                                  std::expected<Json, String> const& result,
                                  std::source_location at = std::source_location::current()) {
            if (auto reply =
                    drain_route_packet<EntityMessageResponsePacket>(world, client, true, at)) {
                fixture.check(reply->uuid == uuid,
                              "Response should use the original requester's UUID", at);
                fixture.check(reply->response == result, "Unexpected entity response outcome", at);
            }
        };

        // The requester UUID is local to each client, even when both ask the same owner.
        auto sharedUuid = Uuid::nil();
        if (!request(REQUESTER, *target, sharedUuid))
            return;
        auto firstRoute = drain_route_packet<EntityMessagePacket>(world, RESPONDER);
        if (!request(SECOND_REQUESTER, *target, sharedUuid))
            return;
        auto secondRoute = drain_route_packet<EntityMessagePacket>(world, RESPONDER);
        if (!firstRoute || !secondRoute ||
            !fixture.check(firstRoute->uuid != secondRoute->uuid,
                           "Concurrent forwards must have distinct route UUIDs"))
            return;
        fixture.check(firstRoute->fromConnection == REQUESTER &&
                          secondRoute->fromConnection == SECOND_REQUESTER,
                      "Forwarding must preserve each requester's connection");

        // Exercise the transport's native ownership check without relying on wire timing.
        if (!respond(SECOND_REQUESTER, firstRoute->uuid, Json("wrong owner")))
            return;
        drain_route_packet<EntityMessageResponsePacket>(world, REQUESTER, false);
        if (!respond(RESPONDER, secondRoute->uuid, Json("second response")) ||
            !respond(RESPONDER, firstRoute->uuid, Json()))
            return;
        expectResponse(SECOND_REQUESTER, sharedUuid, Json("second response"));
        expectResponse(REQUESTER, sharedUuid, Json());

        // This client is the owner of one outstanding request and the requester of another.
        auto survivingUuid = Uuid(root.random());
        if (!request(REQUESTER, *target, sharedUuid) ||
            !request(RESPONDER, *otherTarget, sharedUuid))
            return;
        auto abandonedRoute = drain_route_packet<EntityMessagePacket>(world, SECOND_REQUESTER);
        if (!request(REQUESTER, *otherTarget, survivingUuid))
            return;
        auto survivingRoute = drain_route_packet<EntityMessagePacket>(world, SECOND_REQUESTER);
        auto serverCall = world.send_entity_message(*target, "entityReplyLifecycle", JsonArray{});
        if (!abandonedRoute || !survivingRoute || !check_route_result(serverCall) ||
            !fixture.check(serverCall->finished() == false,
                           "Server call should wait for the owning client"))
            return;

        if (!check_route_result(world.remove_client(RESPONDER)))
            return;
        expectResponse(REQUESTER, sharedUuid, std::unexpected(String("Client disconnected")));
        auto serverError = serverCall->error();
        if (check_route_result(serverError))
            fixture.check(*serverError == String("Client disconnected"),
                          "Server call should fail when its owner leaves");

        // Reusing a connection ID must not resurrect a departed requester's route.
        if (!attach(RESPONDER) ||
            !respond(SECOND_REQUESTER, abandonedRoute->uuid, Json("departed")) ||
            !respond(SECOND_REQUESTER, survivingRoute->uuid, Json("still connected")))
            return;
        drain_route_packet<EntityMessageResponsePacket>(world, RESPONDER, false);
        expectResponse(REQUESTER, survivingUuid, Json("still connected"));
    });

}  // namespace
