import std;
import star.algorithm;
import star.byte_array;
import star.casting;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.encode;
import star.entity;
import star.format;
import star.game_types;
import star.io_device;
import star.json;
import star.list;
import star.map;
import star.net_compatibility;
import star.net_packets;
import star.player_types;
import star.random;
import star.rpc_promise;
import star.string;
import star.string_view;
import star.test_check;
import star.unicode;
import star.universe_connection;
import star.uuid;
import star.vector;
import star.version;
import star.warping;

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

TEST(UniverseConnections, HandshakeVersionRange) {
    EXPECT_EQ(read_open_protocol_version(JsonObject{}, 1), 1u);
    EXPECT_EQ(read_open_protocol_version(JsonObject{{"openProtocolVersion", Json()}},
                                         LEGACY_VERSION),
              LEGACY_VERSION);
    auto readVersion = [](Json version) {
        return read_open_protocol_version(JsonObject{{"openProtocolVersion", std::move(version)}},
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
}

TEST(UniverseConnections, PacketNamesPreserveWireAndLuaSpelling) {
    for (unsigned wire = 0; wire <= std::to_underlying(PacketType::WorldPermissionsUpdate);
         ++wire) {
        auto type = static_cast<PacketType>(wire);
        auto name = packet_type_name(type);
        if (!test_check(bool(name), name ? "look up wire packet name" : name.error().what()))
            return;
        test_check(packet_type_from_name(*name) == type, *name);
        auto decoded = create_packet(type);
        if (!test_check(bool(decoded), decoded ? *name : decoded.error().what()))
            return;
        test_check((*decoded)->type() == type, *name);
    }

    // The public spelling is intentionally not the C++ enumerator name.
    auto alias = packet_type_from_name("eNTiTyUPdAtE");
    if (!test_check(bool(alias), alias ? "resolve EntityUpdate" : alias.error().what()))
        return;
    test_check(std::to_underlying(*alias) == 51u, "EntityUpdate remains wire ID 51");
    auto packet = create_packet(*alias);
    if (!test_check(bool(packet), packet ? "construct EntityUpdate" : packet.error().what()))
        return;
    test_check(is<EntityUpdateSetPacket>(*packet), "query reaches the concrete packet type");
    test_check(is<PacketBase<PacketType::EntityUpdateSet>>(*packet),
               "query reaches its wire-typed base");
    test_check(is<Packet>(*packet), "query reaches the Packet root");
    test_check(!is<PacketBase<PacketType::EntityCreate>>(*packet),
               "query rejects another packet's wire-typed base");
    test_check((*packet)->dynamic_type_name().ends_with("EntityUpdateSetPacket"),
               "report the concrete type name");
    auto name = packet_type_name((*packet)->type());
    if (!test_check(bool(name), name ? "look up EntityUpdate name" : name.error().what()))
        return;
    test_check(Star::format("on{}Packet", *name) == "onEntityUpdatePacket",
               "preserve the Lua event name");

    for (std::string_view miss : {"EntityUpdateSet", "日本語"}) {
        auto result = packet_type_from_name(miss);
        test_check(!result && result.error().is<MapException>() &&
                       std::string_view(result.error().what()).contains(miss),
                   miss);
    }
    auto invalid = packet_type_from_name(std::string_view("Ping\xff", 5));
    test_check(!invalid && invalid.error().is<UnicodeException>(), "reject malformed UTF-8 names");
    RandomService random(473);
    RandomService reference(473);
    for (unsigned wire : {std::to_underlying(PacketType::WorldPermissionsUpdate) + 1u, 255u}) {
        auto type = static_cast<PacketType>(wire);
        auto unnamed = packet_type_name(type);
        test_check(!unnamed && unnamed.error().is<MapException>(), "invalid wire ID has no name");
        auto decoded = create_packet(type);
        test_check(!decoded && decoded.error().is<StarPacketException>(),
                   "invalid wire ID cannot be decoded");
        auto outgoing = create_packet(random, type, std::nullopt);
        test_check(!outgoing && outgoing.error().is<StarPacketException>(),
                   "invalid wire ID cannot be sent");
    }
    test_check(random.next_u64() == reference.next_u64(),
               "invalid wire IDs consume no random draws");
}

TEST(UniverseConnections, PacketFactoryPreservesOutgoingIdentityDraws) {
    RandomService random(241);
    RandomService reference(241);
    auto checkIdentity = [&]<std::derived_from<Packet> T>(std::invocable<T const&> auto identity,
                                                          std::optional<Json> const& args =
                                                              std::nullopt) {
        auto staged = create_packet(T::PACKET_TYPE);
        if (!test_check(bool(staged), staged ? "stage packet for decoding" : staged.error().what()))
            return;
        auto stagedPacket = as<T>(*staged);
        if (!test_check(bool(stagedPacket), "staging constructs the requested packet type"))
            return;
        test_check(std::invoke(identity, std::as_const(*stagedPacket)) == Uuid::nil(),
                   "wire staging leaves identity unset");

        auto outgoing = create_packet(random, T::PACKET_TYPE, args);
        if (!test_check(bool(outgoing),
                        outgoing ? "construct outgoing packet" : outgoing.error().what()))
            return;
        auto outgoingPacket = as<T>(*outgoing);
        if (!test_check(bool(outgoingPacket),
                        "outgoing factory constructs the requested packet type"))
            return;
        test_check(std::invoke(identity, std::as_const(*outgoingPacket)) == Uuid(reference),
                   "outgoing factory generates the next identity from the supplied stream");
    };

    checkIdentity.operator()<ConnectSuccessPacket>(&ConnectSuccessPacket::serverUuid);
    checkIdentity.operator()<ClientConnectPacket>(&ClientConnectPacket::playerUuid);
    checkIdentity.operator()<EntityInteractPacket>(&EntityInteractPacket::requestId);
    checkIdentity.operator()<EntityInteractResultPacket>(&EntityInteractResultPacket::requestId);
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
    test_check(bool(noIdentity), "construct outgoing Ping");
    test_check(random.next_u64() == reference.next_u64(), "Ping consumes no random draws");

    auto explicitUuid = Uuid::nil();
    auto parsed = create_packet(random, PacketType::EntityMessage,
                                JsonObject{{"entityId", 42},
                                           {"message", "example"},
                                           {"args", JsonArray{}},
                                           {"uuid", explicitUuid.hex()},
                                           {"fromConnection", 0}});
    if (!test_check(bool(parsed),
                    parsed ? "construct EntityMessage from JSON" : parsed.error().what()))
        return;
    auto message = as<EntityMessagePacket>(*parsed);
    test_check(message && message->uuid == explicitUuid,
               "explicit JSON identity replaces the generated identity");
    static_cast<void>(Uuid(reference));
    test_check(random.next_u64() == reference.next_u64(),
               "explicit identity still consumes the historical draw");

    auto invalidJson = create_packet(random, PacketType::EntityMessage, JsonObject{});
    test_check(!invalidJson && invalidJson.error().is<JsonException>(), "invalid JSON is rejected");
    static_cast<void>(Uuid(reference));
    test_check(random.next_u64() == reference.next_u64(),
               "invalid JSON still consumes the historical draw");
}

TEST(PacketWire, WorldStartAppendsPermissionsOnlyFromProtocol20) {
    WorldStartPacket start;
    start.respawnInWorld = true;
    start.clientId = 0x1234;
    start.localInterpolationMode = true;
    DataStreamBuffer legacy;
    legacy.set_stream_compatibility_version(LEGACY_VERSION);
    ASSERT_TRUE(start.write(legacy));
    ASSERT_GE(legacy.size(), 3u);
    auto legacySuffix = hex_decode("123401");
    EXPECT_TRUE(std::ranges::equal(legacy.span().last(3), legacySuffix.span()));

    WorldStartPacket decoded;
    for (VersionNumber version : {20u, 18u, 21u, 19u, 0u}) {
        SCOPED_TRACE(version);
        start.permissions = {false, version == 20, true};
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(version);
        ASSERT_TRUE(start.write(wire));
        auto prefixSize = legacy.size();
        ASSERT_EQ(wire.size(), prefixSize + (version >= 20 ? 3u : 0u));
        EXPECT_TRUE(std::ranges::equal(wire.span().first(prefixSize), legacy.span()));
        if (version >= 20) {
            auto suffix = hex_decode(version == 20 ? "000101" : "000001");
            EXPECT_TRUE(std::ranges::equal(wire.span().last(3), suffix.span()));
            for (std::size_t count = 0; count < 3; ++count) {
                DataStreamReader truncated(wire.span().first(prefixSize + count));
                truncated.set_stream_compatibility_version(version);
                EXPECT_FALSE(decoded.read(truncated));
            }
        }
        DataStreamReader input(wire.span());
        input.set_stream_compatibility_version(version);
        ASSERT_TRUE(decoded.read(input));
        EXPECT_EQ(input.remaining(), 0u);
        EXPECT_EQ(decoded.clientId, 0x1234);
        EXPECT_TRUE(decoded.localInterpolationMode);
        EXPECT_EQ(decoded.permissions.build, version < 20);
        EXPECT_EQ(decoded.permissions.interact, version != 21);
        EXPECT_TRUE(decoded.permissions.containers);
    }

    legacy.set_stream_compatibility_version(20);
    ASSERT_TRUE(legacy.write<std::uint8_t>(1));
    ASSERT_TRUE(legacy.write<std::uint8_t>(2));
    ASSERT_TRUE(legacy.write<std::uint8_t>(0));
    ASSERT_TRUE(legacy.seek(0));
    EXPECT_FALSE(decoded.read(legacy));
}

TEST(PacketWire, ProgressiveWorldEntryPreflightsEveryIndivisibleProperty) {
    WorldStartPacket start;
    start.respawnInWorld = false;
    start.worldProperties = JsonObject{{"one", std::string(411, 'a')}, {"small", true}};
    DataStreamBuffer update;
    ASSERT_TRUE(UpdateWorldPropertiesPacket(JsonObject{{"one", std::string(411, 'a')}}).write(update));
    auto rejected = start.legacy_entry({}, 64, update.size() - 1);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<StarPacketException>());
    auto entry = start.legacy_entry({}, 64, update.size());
    ASSERT_TRUE(entry) << entry.error().what();
    ASSERT_TRUE(entry->next);
    EXPECT_EQ(entry->largestUpdate, update.size());
    start.worldProperties = JsonObject{};
    auto frame = entry->next();
    ASSERT_TRUE(frame) << frame.error().what();
    EXPECT_TRUE(frame->second);
    EXPECT_EQ(frame->first, update.data());
}

TEST(PacketWire, ProgressiveWorldEntryRetainsNullAndSmallPropertiesAtStartup) {
    WorldStartPacket start;
    start.respawnInWorld = true;
    start.clientId = 34;
    start.permissions = {false, true, false};
    start.templateData = JsonObject{{"seed", 17}};
    start.skyData = hex_decode("010203");
    start.weatherData = hex_decode("040506");
    start.worldProperties = JsonObject{{"record", std::string(222, 'r')},
                                       {"a", std::string(62, 'a')},
                                       {"b", std::string(62, 'b')},
                                       {"flag", true},
                                       {"missing", Json()},
                                       {"state", JsonArray{12, Json()}}};
    for (VersionNumber version : {0u, 16u, 21u}) {
        SCOPED_TRACE(version);
        NetCompatibilityRules rules(version);
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(rules);
        ASSERT_TRUE(start.write(wire));
        auto size = wire.size();
        auto single = start.legacy_entry(rules, size, size);
        ASSERT_TRUE(single);
        EXPECT_FALSE(single->next);
        EXPECT_EQ(single->largestUpdate, 0u);
        EXPECT_EQ(single->first, wire.data());

        auto frames = start.legacy_entry(rules, 104, 256);
        ASSERT_TRUE(frames) << frames.error().what();
        ASSERT_TRUE(frames->next);
        EXPECT_LE(frames->largestUpdate, 256u);
        auto const& first = frames->first;
        EXPECT_LE(first.size(), 104u);
        DataStreamReader input(first.span());
        input.set_stream_compatibility_version(rules);
        WorldStartPacket initial;
        ASSERT_TRUE(initial.read(input));
        EXPECT_EQ(input.remaining(), 0u);
        EXPECT_EQ(initial.clientId, start.clientId);
        EXPECT_EQ(initial.permissions.build, version < 20);
        EXPECT_EQ(initial.templateData, start.templateData);
        EXPECT_EQ(initial.skyData, start.skyData);
        EXPECT_EQ(initial.weatherData, start.weatherData);
        EXPECT_EQ(initial.worldProperties, Json(JsonObject{{"flag", true},
                                                          {"missing", Json()},
                                                          {"state", JsonArray{12, Json()}}}));
        auto combined = initial.worldProperties.as<JsonObject>();
        ASSERT_TRUE(combined);
        for (int i = 0; i < 3; ++i) {
            auto frame = frames->next();
            ASSERT_TRUE(frame) << frame.error().what();
            ASSERT_EQ(frame->second, i == 2);
            auto const& bytes = frame->first;
            EXPECT_LE(bytes.size(), frames->largestUpdate);
            DataStreamReader update(bytes.span());
            update.set_stream_compatibility_version(rules);
            UpdateWorldPropertiesPacket decoded;
            ASSERT_TRUE(decoded.read(update));
            EXPECT_EQ(update.remaining(), 0u);
            ASSERT_FALSE(decoded.updatedProperties.empty());
            if (bytes.size() > 104)
                EXPECT_EQ(decoded.updatedProperties.size(), 1u);
            for (auto const& [key, value] : decoded.updatedProperties) {
                EXPECT_FALSE(value.is_null());
                EXPECT_FALSE(combined->contains(key));
                (*combined)[key] = value;
            }
        }
        EXPECT_EQ(Json(std::move(*combined)), start.worldProperties);
    }
}

TEST(PacketWire, ProgressiveWorldEntryPacksVariableWidthMapCounts) {
    WorldStartPacket start;
    start.respawnInWorld = false;
    JsonObject properties;
    for (int i = 10000; i < 10300; ++i)
        properties[String(std::to_string(i))] = true;
    start.worldProperties = std::move(properties);
    auto frames = start.legacy_entry({}, 1300, 1500);
    ASSERT_TRUE(frames) << frames.error().what();
    ASSERT_TRUE(frames->next);
    WorldStartPacket initial;
    DataStreamReader input(frames->first.span());
    ASSERT_TRUE(initial.read(input));
    EXPECT_EQ(input.remaining(), 0u);
    auto combined = initial.worldProperties.as<JsonObject>();
    ASSERT_TRUE(combined);
    EXPECT_GE(combined->size(), 128u);
    UpdateWorldPropertiesPacket update;
    auto frame = frames->next();
    ASSERT_TRUE(frame) << frame.error().what();
    ASSERT_TRUE(frame->second);
    EXPECT_LE(frame->first.size(), frames->largestUpdate);
    DataStreamReader tail(frame->first.span());
    ASSERT_TRUE(update.read(tail));
    EXPECT_EQ(tail.remaining(), 0u);
    EXPECT_GE(update.updatedProperties.size(), 128u);
    for (auto const& [key, value] : update.updatedProperties)
        (*combined)[key] = value;
    EXPECT_EQ(Json(std::move(*combined)), start.worldProperties);
}

TEST(PacketWire, ProgressiveWorldEntryCannotDeferTemplateOrNulls) {
    WorldStartPacket start;
    start.respawnInWorld = false;
    start.templateData = std::string(120, 't');
    start.worldProperties = JsonObject{{"null", Json()}, {"late", 42}};
    EXPECT_FALSE(start.legacy_entry({}, 64, 120));
    auto frames = start.legacy_entry({}, 64, 256);
    ASSERT_TRUE(frames) << frames.error().what();
    EXPECT_FALSE(frames->next);
    auto firstSize = frames->first.size();
    ASSERT_GT(firstSize, 120u);
    WorldStartPacket initial;
    DataStreamReader input(frames->first.span());
    ASSERT_TRUE(initial.read(input));
    EXPECT_EQ(initial.templateData, start.templateData);
    EXPECT_EQ(initial.worldProperties, start.worldProperties);
    auto constrained = start.legacy_entry({}, 64, firstSize - 1);
    ASSERT_TRUE(constrained);
    ASSERT_TRUE(constrained->next);
    DataStreamReader smaller(constrained->first.span());
    ASSERT_TRUE(initial.read(smaller));
    EXPECT_EQ(initial.worldProperties, Json(JsonObject{{"null", Json()}}));
    EXPECT_FALSE(start.legacy_entry({}, 64, constrained->first.size() - 1));
}

TEST(PacketWire, WorldPermissionsUpdateUsesOrderedByteIdsInSubworlds) {
    auto build = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, false);
    auto containers =
        std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Containers, true);
    auto interact = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Interact, false);
    ClientSubWorldPackets group(7, {build, containers, interact});
    auto bytes = hex_decode("000700000003510000510101510200");
    for (VersionNumber version : {20u, 21u}) {
        SCOPED_TRACE(version);
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(version);
        ASSERT_TRUE(group.write(wire));
        EXPECT_EQ(wire.data(), bytes);
        DataStreamReader input(bytes.span());
        input.set_stream_compatibility_version(version);
        ClientSubWorldPackets decoded;
        ASSERT_TRUE(decoded.read(input));
        EXPECT_EQ(input.remaining(), 0u);
        EXPECT_EQ(decoded.subWorldId, 7u);
        ASSERT_EQ(decoded.packets.size(), group.packets.size());
        for (std::size_t i = 0; i < decoded.packets.size(); ++i) {
            auto update = as<WorldPermissionsUpdate>(decoded.packets[i]);
            ASSERT_TRUE(update);
            auto original = as<WorldPermissionsUpdate>(group.packets[i]);
            EXPECT_EQ(update->permission, original->permission);
            EXPECT_EQ(update->hasPermission, original->hasPermission);
        }
    }
    for (VersionNumber version : {0u, 18u, 19u}) {
        SCOPED_TRACE(version);
        DataStreamReader input(bytes.span());
        input.set_stream_compatibility_version(version);
        ClientSubWorldPackets decoded;
        EXPECT_FALSE(decoded.read(input));
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(version);
        EXPECT_FALSE(build->write(wire));
        EXPECT_TRUE(wire.empty());
    }
}

TEST(PacketWire, WorldPermissionsUpdateRejectsInvalidFieldsBeforePublishing) {
    WorldPermissionsUpdate update(WorldPermissionType::Interact, true);
    for (auto hex : {"", "00", "0301", "ff00", "0002"}) {
        SCOPED_TRACE(hex);
        auto bytes = hex_decode(hex);
        DataStreamReader input(bytes.span());
        input.set_stream_compatibility_version(20);
        EXPECT_FALSE(update.read(input));
        EXPECT_EQ(update.permission, WorldPermissionType::Interact);
        EXPECT_TRUE(update.hasPermission);
    }
    update.permission = static_cast<WorldPermissionType>(3);
    DataStreamBuffer wire;
    wire.set_stream_compatibility_version(21);
    EXPECT_FALSE(update.write(wire));
    EXPECT_TRUE(wire.empty());
}

TEST(UniverseConnections, SubworldPacketReadReplacesOnlyCompleteGroup) {
    ClientSubWorldPackets target(7, {std::make_shared<StepUpdatePacket>(3.0)});
    ClientSubWorldPackets replacement(11, {std::make_shared<StepUpdatePacket>(0.249)});
    DataStreamBuffer wire;
    wire.set_stream_compatibility_version(LEGACY_VERSION);
    if (!test_check(bool(replacement.write(wire)), "encode legacy subworld group"))
        return;
    if (!test_check(wire.size() == 8 && wire.span().back() == 15, "write one legacy 15-step child"))
        return;
    DataStreamReader first(wire.span());
    first.set_stream_compatibility_version(LEGACY_VERSION);
    if (!test_check(bool(target.read(first)) && target.subWorldId == 11 &&
                        target.packets.size() == 1,
                    "replace old group and identity"))
        return;
    auto step = as<StepUpdatePacket>(target.packets.front());
    if (!test_check(step && step->remoteTime == 0.25, "children inherit legacy time encoding"))
        return;

    ClientSubWorldPackets incomplete(17, {std::make_shared<StepUpdatePacket>(1.0),
                                          std::make_shared<StepUpdatePacket>(2.0)});
    DataStreamBuffer next;
    if (!test_check(bool(incomplete.write(next)), "encode two children"))
        return;
    DataStreamReader truncated(next.span().first(next.size() - 1));
    if (!test_check(!target.read(truncated), "reject truncated final child"))
        return;
    if (!test_check(target.subWorldId == 11 && target.packets.size() == 1 &&
                        target.packets.front() == step,
                    "failed group preserves previously published child and identity"))
        return;

    DataStreamBuffer empty;
    if (!test_check(bool(ClientSubWorldPackets(23, {}).write(empty)), "encode empty group"))
        return;
    DataStreamReader last(empty.span());
    test_check(bool(target.read(last)) && target.subWorldId == 23 && target.packets.empty(),
               "empty group clears the previous generation");
}

namespace {

template <typename ResponsePacket>
void message_response_wire_compatibility(Uuid const& uuid) {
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
        ResponsePacket packet(response, uuid);
        DataStreamBuffer wire;
        ASSERT_TRUE(packet.write(wire));

        // These are the pre-migration domain bytes, not a generic expected codec.
        DataStreamBuffer legacyWire;
        ASSERT_TRUE(legacyWire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(legacyWire.write(*response));
        else
            ASSERT_TRUE(legacyWire.write(response.error()));
        ASSERT_TRUE(legacyWire.write(uuid));
        EXPECT_EQ(wire.data(), legacyWire.data());

        ResponsePacket decoded;
        ASSERT_TRUE(wire.seek(0));
        ASSERT_TRUE(decoded.read(wire));
        EXPECT_EQ(decoded.response, response);
        EXPECT_EQ(decoded.uuid, uuid);
        auto atEnd = wire.at_end();
        ASSERT_TRUE(atEnd);
        EXPECT_TRUE(*atEnd);
    }
}

template <typename ResponsePacket>
void message_response_unknown_tags(Uuid const& uuid,
                                   std::span<std::expected<Json, String> const> previousResponses) {
    for (std::uint8_t tag : {0, 3, 255}) {
        SCOPED_TRACE(static_cast<unsigned>(tag));
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write(tag));
        ASSERT_TRUE(wire.write(uuid));
        for (auto const& previous : previousResponses) {
            ResponsePacket decoded(previous, Uuid::nil());
            ASSERT_TRUE(wire.seek(0));
            ASSERT_TRUE(decoded.read(wire));
            EXPECT_EQ(decoded.response, previous);
            EXPECT_EQ(decoded.uuid, uuid);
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
void message_response_decode_failures(
    Uuid const& uuid, std::span<std::expected<Json, String> const> previousResponses) {
    std::array<std::expected<Json, String>, 2> responses{std::unexpected(String("new error")),
                                                         Json(JsonObject{
                                                             {"new", JsonArray{1, 2, 3}}})};
    for (auto const& response : responses) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write<std::uint8_t>(response.has_value() ? 2 : 1));
        if (response.has_value())
            ASSERT_TRUE(wire.write(*response));
        else
            ASSERT_TRUE(wire.write(response.error()));
        auto payloadEnd = wire.size();
        ASSERT_TRUE(wire.write(uuid));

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

template <typename ResponsePacket>
void check_message_response() {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    std::expected<Json, String> const previous[]{std::unexpected(String{}),
                                                 std::unexpected(String("previous error")),
                                                 Json("previous success")};
    message_response_wire_compatibility<ResponsePacket>(*uuid);
    message_response_unknown_tags<ResponsePacket>(*uuid, previous);
    message_response_decode_failures<ResponsePacket>(*uuid, previous);
}

}  // namespace

TEST(MessageResponsePackets, EntityWireCompatibility) {
    check_message_response<EntityMessageResponsePacket>();
}

TEST(MessageResponsePackets, UniverseWireCompatibility) {
    check_message_response<UniverseMessageResponse>();
}

TEST(PacketWire, JsonSchemaKeepsDefaultsNullsAndCommittedPrefix) {
    PausePacket pause(false, 3.0f);
    ASSERT_TRUE(pause.read_json(JsonObject{{"pause", true}}));
    EXPECT_EQ(pause.write_json(), (Json(JsonObject{{"pause", true}, {"timescale", 1.0f}})));
    ASSERT_FALSE(pause.read_json(JsonObject{{"pause", false}, {"timescale", "invalid"}}));
    EXPECT_FALSE(pause.pause);
    EXPECT_EQ(pause.timescale, 1.0f);

    ServerInfoPacket info;
    ASSERT_TRUE(info.read_json(JsonObject{{"players", 65537}, {"maxPlayers", 30}}));
    EXPECT_EQ(info.write_json(), (Json(JsonObject{{"players", 1}, {"maxPlayers", 30}})));
    SetDungeonGravityPacket gravity(7, 3.0f);
    ASSERT_TRUE(gravity.read_json(JsonObject{{"dungeonId", 4}}));
    EXPECT_EQ(gravity.write_json(), (Json(JsonObject{{"dungeonId", 4}, {"gravity", Json()}})));
    SetDungeonBreathablePacket breathable(7, true);
    ASSERT_TRUE(breathable.read_json(JsonObject{{"dungeonId", 9}, {"breathable", false}}));
    EXPECT_EQ(breathable.write_json(), (Json(JsonObject{{"dungeonId", 9}, {"breathable", false}})));
    UpdateTileProtectionPacket protection;
    Json update = JsonObject{{"dungeonId", 4}, {"isProtected", true}};
    ASSERT_TRUE(protection.read_json(update));
    EXPECT_EQ(protection.write_json(), update);
}

TEST(PacketWire, ChatJsonDefaultsAndStrictSenderAreAtomic) {
    ChatReceivePacket packet;
    Json context = JsonObject{{"mode", "Party"}, {"channelName", Json()}};
    Json input = JsonObject{{"context", context}, {"fromConnection", Json()}, {"data", Json()}};
    ASSERT_TRUE(packet.read_json(JsonObject{{"receivedMessage", input}}));
    Json expected = JsonObject{{"receivedMessage", JsonObject{{"context", context},
                                                              {"fromConnection", SERVER_CONNECTION_ID},
                                                              {"fromNick", Json()},
                                                              {"portrait", Json()},
                                                              {"text", ""},
                                                              {"data", JsonObject{}}}}};
    EXPECT_EQ(packet.write_json(), expected);
    for (double sender : {-1.0, 0.5, 65537.0, std::numeric_limits<double>::denorm_min()}) {
        Json invalid = JsonObject{{"context", JsonObject{{"mode", "Local"}}},
                                  {"fromConnection", sender},
                                  {"data", false}};
        auto result = packet.read_json(JsonObject{{"receivedMessage", invalid}});
        ASSERT_FALSE(result);
        ASSERT_TRUE(result.error().diagnostic_summary()->json);
        EXPECT_EQ(result.error().diagnostic_summary()->json->path(), "receivedMessage.fromConnection");
        EXPECT_EQ(packet.write_json(), expected);
    }
}

TEST(PacketWire, EntityMessageJsonKeepsTargetKindAndNarrowsSenderAfterUuid) {
    EntityMessagePacket packet;
    Json source = JsonObject{{"entityId", "target"},
                             {"message", "event"},
                             {"args", JsonArray{}},
                             {"uuid", "00112233445566778899aabbccddeeff"},
                             {"fromConnection", 65537}};
    ASSERT_TRUE(packet.read_json(source));
    auto normalized = source.set_all({{"fromConnection", 1}});
    ASSERT_TRUE(normalized);
    EXPECT_EQ(packet.write_json(), *normalized);
    auto malformed = source.set_all({{"entityId", -42}, {"uuid", "bad"}, {"fromConnection", 7}});
    ASSERT_TRUE(malformed);
    ASSERT_FALSE(packet.read_json(*malformed));
    auto prefix = normalized->set_all({{"entityId", -42}});
    ASSERT_TRUE(prefix);
    EXPECT_EQ(packet.write_json(), *prefix);
}

TEST(PacketWire, ItemAndWorldJsonPreserveNestedDataAndPlayerStartPrefix) {
    GiveItemPacket give;
    Json parameters = JsonObject{{"custom", false}};
    ASSERT_TRUE(give.read_json(JsonObject{{"item", JsonArray{"stone", 2, parameters}}}));
    Json item = JsonObject{{"name", "stone"}, {"count", 2}, {"parameters", parameters}};
    ASSERT_FALSE(give.read_json(JsonObject{{"item", JsonArray{"other", 3, false}}}));
    EXPECT_EQ(give.write_json(), (Json(JsonObject{{"item", item}})));

    UpdateWorldPropertiesPacket properties;
    Json update = JsonObject{{"updatedProperties", JsonObject{{"removed", Json()}}}};
    ASSERT_TRUE(properties.read_json(update));
    ASSERT_FALSE(properties.read_json(JsonObject{{"updatedProperties", Json()}}));
    EXPECT_EQ(properties.write_json(), update);

    SetPlayerStartPacket start(Vec2F(0, 0), true);
    Json position = JsonArray{1.5f, -2.5f};
    ASSERT_FALSE(start.read_json(JsonObject{{"playerStart", position}, {"respawnInWorld", "bad"}}));
    EXPECT_EQ(start.write_json(), (Json(JsonObject{{"playerStart", position}, {"respawnInWorld", true}})));
}

TEST(PacketWire, UniverseMessageJsonPreservesUuidAndStopsBeforeSenderOnError) {
    Json source = JsonObject{{"connection", 3},
                             {"message", "event"},
                             {"args", JsonArray{1, false}},
                             {"uuid", "00112233445566778899aabbccddeeff"},
                             {"fromConnection", 5}};
    UniverseMessage message;
    ASSERT_TRUE(message.read_json(source));
    EXPECT_EQ(message.write_json(), source);
    auto malformed = source.set_all({{"uuid", "invalid"}, {"fromConnection", 6}});
    ASSERT_TRUE(malformed);
    auto failed = message.read_json(*malformed);
    ASSERT_FALSE(failed);
    ASSERT_TRUE(failed.error().diagnostic_summary()->json);
    EXPECT_EQ(failed.error().diagnostic_summary()->json->path(), "uuid");
    EXPECT_EQ(message.fromConnection, 5);
}

TEST(PacketWire, PauseUsesStreamVersionThroughBaseInterface) {
    PausePacket original(true, 0.5f);
    Packet const& source = original;
    for (auto version : {LEGACY_VERSION, OPEN_PROTOCOL_VERSION}) {
        DataStreamBuffer wire;
        wire.set_stream_compatibility_version(version);
        ASSERT_TRUE(source.write(wire));
        DataStreamBuffer expected;
        ASSERT_TRUE(expected.write(true));
        if (version != LEGACY_VERSION)
            ASSERT_TRUE(expected.write(0.5f));
        ASSERT_EQ(wire.data(), expected.data());

        ASSERT_TRUE(wire.seek(0));
        PausePacket decoded(false, 0.0f);
        Packet& destination = decoded;
        ASSERT_TRUE(destination.read(wire));
        EXPECT_TRUE(decoded.pause);
        EXPECT_EQ(decoded.timescale, version == LEGACY_VERSION ? 1.0f : 0.5f);
        auto ended = wire.at_end();
        ASSERT_TRUE(ended);
        EXPECT_TRUE(*ended);
    }
}
