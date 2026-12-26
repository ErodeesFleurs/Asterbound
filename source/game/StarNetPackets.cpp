import star.json_extra;
import star.sha256;
import star.xx_hash;
import star.json;
import star.json_schema;
import star.id_map;
import star.data_stream;
import star.list;
import star.bi_map;
import star.game_types;
import star.math_common;
import star.vector;
import star.string;
import star.map;
import star.format;
import star.version;
import star.ordered_map;
import star.color;
import star.random;
import star.weighted_pool;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.strong_typedef;
import star.net_compatibility;
import std;
import star.set;
import star.worker_pool;
import star.simulation_batches;
import star.vlq;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.data_stream_extra;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;

import star.byte_array;
import star.bytes;
namespace Star {

extern VersionNumber const STAR_PROTOCOL_VERSION = 747;

namespace {
std::expected<Uuid, StarException> read_message_uuid(Json const& value) {
    auto text = value.string_ref();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return Uuid::from_hex(text->get().utf8());
}

using namespace json_fields;
// Preserve the packet protocol's unsigned conversion followed by narrowing.
constexpr auto PACKET_U16 =
    converted(json_decode<std::uint64_t>, [](std::uint16_t value) { return Json(value); });
constexpr auto PAUSE_SCHEMA = json_schema(required("pause", &PausePacket::pause),
                                          defaulted("timescale", &PausePacket::timescale, 1.0f));
constexpr auto SERVER_INFO_SCHEMA =
    json_schema(required("players", &ServerInfoPacket::players, PACKET_U16),
                required("maxPlayers", &ServerInfoPacket::maxPlayers, PACKET_U16));
constexpr auto PROTECTION_SCHEMA =
    json_schema(required("dungeonId", &UpdateTileProtectionPacket::dungeonId, PACKET_U16),
                required("isProtected", &UpdateTileProtectionPacket::isProtected));
constexpr auto GRAVITY_SCHEMA =
    json_schema(required("dungeonId", &SetDungeonGravityPacket::dungeonId, PACKET_U16),
                optional("gravity", &SetDungeonGravityPacket::gravity));
constexpr auto BREATHABLE_SCHEMA =
    json_schema(required("dungeonId", &SetDungeonBreathablePacket::dungeonId, PACKET_U16),
                optional("breathable", &SetDungeonBreathablePacket::breathable));
constexpr auto UNIVERSE_MESSAGE_SCHEMA =
    json_schema(required("connection", &UniverseMessage::connection, PACKET_U16),
                required("message", &UniverseMessage::message),
                required("args", &UniverseMessage::args),
                required("uuid", &UniverseMessage::uuid,
                         converted(read_message_uuid, [](Uuid const& id) { return id.hex(); })),
                required("fromConnection", &UniverseMessage::fromConnection, PACKET_U16));

using PacketRandomSource = std::optional<std::reference_wrapper<RandomService>>;

struct PacketRegistration {
    // The type/name pair also serves as the fixed enum-name table.
    using first_type = PacketType;
    using Factory = std::shared_ptr<Packet>(PacketRandomSource);

    PacketType first;
    std::string_view second;
    std::reference_wrapper<Factory> factory;
};

template <typename T>
concept registered_packet =
    std::default_initializable<T> && std::derived_from<T, PacketBase<T::PACKET_TYPE>>;

template <typename T, auto identity>
concept packet_identity = std::same_as<decltype(identity), std::nullptr_t> || requires(T& packet) {
    { std::invoke(identity, packet) } -> std::same_as<Uuid&>;
};

template <registered_packet T, auto identity>
requires packet_identity<T, identity>
std::shared_ptr<Packet> construct_registered_packet(PacketRandomSource random) {
    auto packet = std::make_shared<T>();
    if constexpr (!std::same_as<decltype(identity), std::nullptr_t>) {
        if (random)
            std::invoke(identity, *packet) = Uuid(random->get());
    }
    return packet;
}

template <registered_packet T, auto identity = nullptr>
requires packet_identity<T, identity>
constexpr PacketRegistration register_packet(std::string_view name) {
    return {T::PACKET_TYPE, name, construct_registered_packet<T, identity>};
}

constexpr auto PACKET_REGISTRATIONS = std::to_array<PacketRegistration>(
    {register_packet<ProtocolRequestPacket>("ProtocolRequest"),
     register_packet<ProtocolResponsePacket>("ProtocolResponse"),
     register_packet<ServerDisconnectPacket>("ServerDisconnect"),
     register_packet<ConnectSuccessPacket,
                     [](ConnectSuccessPacket& packet) -> Uuid& { return packet.serverUuid; }>(
         "ConnectSuccess"),
     register_packet<ConnectFailurePacket>("ConnectFailure"),
     register_packet<HandshakeChallengePacket>("HandshakeChallenge"),
     register_packet<ChatReceivePacket>("ChatReceive"),
     register_packet<UniverseTimeUpdatePacket>("UniverseTimeUpdate"),
     register_packet<CelestialResponsePacket>("CelestialResponse"),
     register_packet<PlayerWarpResultPacket>("PlayerWarpResult"),
     register_packet<PlanetTypeUpdatePacket>("PlanetTypeUpdate"),
     register_packet<PausePacket>("Pause"), register_packet<ServerInfoPacket>("ServerInfo"),
     register_packet<ClientConnectPacket,
                     [](ClientConnectPacket& packet) -> Uuid& { return packet.playerUuid; }>(
         "ClientConnect"),
     register_packet<ClientDisconnectRequestPacket>("ClientDisconnectRequest"),
     register_packet<HandshakeResponsePacket>("HandshakeResponse"),
     register_packet<PlayerWarpPacket>("PlayerWarp"), register_packet<FlyShipPacket>("FlyShip"),
     register_packet<ChatSendPacket>("ChatSend"),
     register_packet<CelestialRequestPacket>("CelestialRequest"),
     register_packet<ClientContextUpdatePacket>("ClientContextUpdate"),
     register_packet<WorldStartPacket>("WorldStart"), register_packet<WorldStopPacket>("WorldStop"),
     register_packet<WorldLayoutUpdatePacket>("WorldLayoutUpdate"),
     register_packet<WorldParametersUpdatePacket>("WorldParametersUpdate"),
     register_packet<CentralStructureUpdatePacket>("CentralStructureUpdate"),
     register_packet<TileArrayUpdatePacket>("TileArrayUpdate"),
     register_packet<TileUpdatePacket>("TileUpdate"),
     register_packet<TileLiquidUpdatePacket>("TileLiquidUpdate"),
     register_packet<TileDamageUpdatePacket>("TileDamageUpdate"),
     register_packet<TileModificationFailurePacket>("TileModificationFailure"),
     register_packet<GiveItemPacket>("GiveItem"),
     register_packet<EnvironmentUpdatePacket>("EnvironmentUpdate"),
     register_packet<UpdateTileProtectionPacket>("UpdateTileProtection"),
     register_packet<SetDungeonGravityPacket>("SetDungeonGravity"),
     register_packet<SetDungeonBreathablePacket>("SetDungeonBreathable"),
     register_packet<SetPlayerStartPacket>("SetPlayerStart"),
     register_packet<FindUniqueEntityResponsePacket>("FindUniqueEntityResponse"),
     register_packet<PongPacket>("Pong"), register_packet<ModifyTileListPacket>("ModifyTileList"),
     register_packet<DamageTileGroupPacket>("DamageTileGroup"),
     register_packet<CollectLiquidPacket>("CollectLiquid"),
     register_packet<RequestDropPacket>("RequestDrop"),
     register_packet<SpawnEntityPacket>("SpawnEntity"),
     register_packet<ConnectWirePacket>("ConnectWire"),
     register_packet<DisconnectAllWiresPacket>("DisconnectAllWires"),
     register_packet<WorldClientStateUpdatePacket>("WorldClientStateUpdate"),
     register_packet<FindUniqueEntityPacket>("FindUniqueEntity"),
     register_packet<WorldStartAcknowledgePacket>("WorldStartAcknowledge"),
     register_packet<PingPacket>("Ping"), register_packet<EntityCreatePacket>("EntityCreate"),
     register_packet<EntityUpdateSetPacket>("EntityUpdate"),
     register_packet<EntityDestroyPacket>("EntityDestroy"),
     register_packet<EntityInteractPacket,
                     [](EntityInteractPacket& packet) -> Uuid& { return packet.requestId; }>(
         "EntityInteract"),
     register_packet<EntityInteractResultPacket,
                     [](EntityInteractResultPacket& packet) -> Uuid& { return packet.requestId; }>(
         "EntityInteractResult"),
     register_packet<HitRequestPacket>("HitRequest"),
     register_packet<DamageRequestPacket>("DamageRequest"),
     register_packet<DamageNotificationPacket>("DamageNotification"),
     register_packet<EntityMessagePacket,
                     [](EntityMessagePacket& packet) -> Uuid& { return packet.uuid; }>(
         "EntityMessage"),
     register_packet<EntityMessageResponsePacket,
                     [](EntityMessageResponsePacket& packet) -> Uuid& { return packet.uuid; }>(
         "EntityMessageResponse"),
     register_packet<UpdateWorldPropertiesPacket>("UpdateWorldProperties"),
     register_packet<StepUpdatePacket>("StepUpdate"),
     register_packet<SystemWorldStartPacket,
                     [](SystemWorldStartPacket& packet) -> Uuid& {
                         return packet.clientShip.first;
                     }>("SystemWorldStart"),
     register_packet<SystemWorldUpdatePacket>("SystemWorldUpdate"),
     register_packet<SystemObjectCreatePacket>("SystemObjectCreate"),
     register_packet<SystemObjectDestroyPacket,
                     [](SystemObjectDestroyPacket& packet) -> Uuid& { return packet.objectUuid; }>(
         "SystemObjectDestroy"),
     register_packet<SystemShipCreatePacket>("SystemShipCreate"),
     register_packet<SystemShipDestroyPacket,
                     [](SystemShipDestroyPacket& packet) -> Uuid& { return packet.shipUuid; }>(
         "SystemShipDestroy"),
     register_packet<SystemObjectSpawnPacket,
                     [](SystemObjectSpawnPacket& packet) -> Uuid& { return packet.uuid; }>(
         "SystemObjectSpawn"),
     // OpenStarbound packets
     register_packet<ReplaceTileListPacket>("ReplaceTileList"),
     register_packet<UpdateWorldTemplatePacket>("UpdateWorldTemplate"),
     register_packet<ClientCustomWorldRequest>("ClientCustomWorldRequest"),
     register_packet<ClientCustomWorldResponse>("ClientCustomWorldResponse"),
     register_packet<ClientCustomWorldCreate>("ClientCustomWorldCreate"),
     register_packet<ClientSubWorldPackets>("ClientSubWorldPackets"),
     register_packet<ClientSubWorldRequest>("ClientSubWorldRequest"),
     register_packet<ClientSubWorldReject>("ClientSubWorldReject"),
     register_packet<NotifyWorldLoad>("NotifyWorldLoad"),
     register_packet<LogMapUpdate>("LogMapUpdate"),
     register_packet<UniverseMessage, [](UniverseMessage& packet) -> Uuid& { return packet.uuid; }>(
         "UniverseMessage"),
     register_packet<UniverseMessageResponse,
                     [](UniverseMessageResponse& packet) -> Uuid& { return packet.uuid; }>(
         "UniverseMessageResponse"),
     register_packet<WorldPermissionsUpdate>("WorldPermissionsUpdate")});

static_assert(std::to_underlying(PacketType::EntityUpdateSet) == 51);
static_assert(
    [] {
        if (PACKET_REGISTRATIONS.size() !=
            std::to_underlying(PacketType::WorldPermissionsUpdate) + 1u)
            return false;
        for (std::size_t i = 0; i < PACKET_REGISTRATIONS.size(); ++i) {
            if (std::to_underlying(PACKET_REGISTRATIONS[i].first) != i)
                return false;
        }
        return true;
    }(),
    "Packet registrations must cover the wire IDs in order");

std::expected<std::shared_ptr<Packet>, StarException>
construct_packet(PacketType type, PacketRandomSource random = {}) {
    auto wireId = std::to_underlying(type);
    if (wireId >= PACKET_REGISTRATIONS.size())
        return std::unexpected(StarPacketException::format("Unrecognized packet type {}",
                                                           static_cast<unsigned int>(wireId)));
    return PACKET_REGISTRATIONS[wireId].factory(random);
}
}  // namespace

std::expected<std::string_view, StarException> packet_type_name(PacketType type) {
    return enum_name<PACKET_REGISTRATIONS>(type);
}

std::expected<PacketType, StarException> packet_type_from_name(StringView name) {
    return enum_value<PACKET_REGISTRATIONS>(name);
}

Packet::~Packet() = default;

std::expected<void, StarException> Packet::read(DataStream&) {
    return {};
}
std::expected<void, StarException> Packet::write(DataStream&) const {
    return {};
}
std::expected<void, StarException> Packet::read_json(Json const&) {
    return {};
}
std::expected<Json, StarException> Packet::write_json() const {
    return JsonObject{};
}

PacketCompressionMode Packet::compression_mode() const {
    return compressionModeSetting;
}
void Packet::set_compression_mode(PacketCompressionMode compressionMode) {
    compressionModeSetting = compressionMode;
}

namespace {
template <stream_readable... Fields>
std::expected<void, StarException> read_packet_fields(DataStream& ds, Fields&... fields) {
    auto references = std::tie(fields...);
    return ds.read(references);
}

template <stream_writable... Fields>
std::expected<void, StarException> write_packet_fields(DataStream& ds, Fields const&... fields) {
    return ds.write(std::tie(fields...));
}

// Empty packet construction stages a subsequent wire/JSON read, not an identity.
// Sending code supplies IDs or uses the explicit random-source factory below.
Uuid unfilled_packet_uuid() {
    return Uuid::nil();
}

// Message responses retain their historical error/success tags, independently
// of the in-memory expected representation. Unknown tags consume no payload.
std::expected<void, StarException> read_message_response(DataStream& ds,
                                                         std::expected<Json, String>& response) {
    auto tag = ds.read<std::uint8_t>();
    if (!tag)
        return std::unexpected(std::move(tag.error()));
    if (*tag == 1) {
        auto error = ds.read<String>();
        if (!error)
            return std::unexpected(std::move(error.error()));
        response = std::unexpected(std::move(*error));
    } else if (*tag == 2) {
        auto value = ds.read<Json>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        response = std::move(*value);
    }
    return {};
}

std::expected<void, StarException>
write_message_response(DataStream& ds, std::expected<Json, String> const& response) {
    auto tag = ds.write<std::uint8_t>(response.has_value() ? 2 : 1);
    if (!tag)
        return std::unexpected(std::move(tag.error()));
    return response.has_value() ? ds.write(*response) : ds.write(response.error());
}
}  // namespace

std::expected<std::shared_ptr<Packet>, StarException> create_packet(PacketType type) {
    return construct_packet(type);
}

std::expected<std::shared_ptr<Packet>, StarException>
create_packet(RandomService& random, PacketType type, std::optional<Json> const& args) {
    // Omitted JSON fields retain the generated identities. Even explicit fields
    // or a failing JSON read consume the historical draw before parsing.
    auto created = construct_packet(type, std::ref(random));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto packet = std::move(*created);

    if (args && !args->is_null()) {
        auto read = packet->read_json(*args);
        if (!read)
            return std::unexpected(std::move(read.error()));
    }

    return packet;
}

ProtocolRequestPacket::ProtocolRequestPacket() : requestProtocolVersion(0) {}

ProtocolRequestPacket::ProtocolRequestPacket(VersionNumber requestProtocolVersion)
    : requestProtocolVersion(requestProtocolVersion) {}

std::expected<void, StarException> ProtocolRequestPacket::read(DataStream& ds) {
    return ds.read(requestProtocolVersion);
}

std::expected<void, StarException> ProtocolRequestPacket::write(DataStream& ds) const {
    return ds.write(requestProtocolVersion);
}

ProtocolResponsePacket::ProtocolResponsePacket() : ProtocolResponsePacket(false, {}) {}

ProtocolResponsePacket::ProtocolResponsePacket(bool allowed, Json info)
    : allowed(allowed),
      info(std::move(info)) {}

std::expected<void, StarException> ProtocolResponsePacket::read(DataStream& ds) {
    if (auto result = ds.read(allowed); !result)
        return std::unexpected(std::move(result.error()));
    if (compression_mode() != PacketCompressionMode::Enabled)
        return {};

    // Older OpenStarbound compressed replies may omit the info field.
    if (auto externalBuffer = as_ref<DataStreamExternalBuffer>(ds)) {
        auto ended = externalBuffer->get().at_end();
        if (!ended)
            return std::unexpected(std::move(ended.error()));
        if (*ended)
            return {};
    }
    return ds.read(info);
}

std::expected<void, StarException> ProtocolResponsePacket::write(DataStream& ds) const {
    if (auto result = ds.write(allowed); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.write(info);
    return {};
}

ConnectSuccessPacket::ConnectSuccessPacket() : serverUuid(unfilled_packet_uuid()) {}

ConnectSuccessPacket::ConnectSuccessPacket(ConnectionId clientId, Uuid serverUuid,
                                           CelestialBaseInformation celestialInformation)
    : clientId(clientId),
      serverUuid(std::move(serverUuid)),
      celestialInformation(std::move(celestialInformation)) {}

std::expected<void, StarException> ConnectSuccessPacket::read(DataStream& ds) {
    if (auto result = ds.vuread(clientId); !result)
        return std::unexpected(std::move(result.error()));
    return read_packet_fields(ds, serverUuid, celestialInformation);
}

std::expected<void, StarException> ConnectSuccessPacket::write(DataStream& ds) const {
    if (auto result = ds.vuwrite(clientId); !result)
        return std::unexpected(std::move(result.error()));
    return write_packet_fields(ds, serverUuid, celestialInformation);
}

ConnectFailurePacket::ConnectFailurePacket() = default;

ConnectFailurePacket::ConnectFailurePacket(String reason) : reason(std::move(reason)) {}

std::expected<void, StarException> ConnectFailurePacket::read(DataStream& ds) {
    return ds.read(reason);
}

std::expected<void, StarException> ConnectFailurePacket::write(DataStream& ds) const {
    return ds.write(reason);
}

HandshakeChallengePacket::HandshakeChallengePacket() = default;

HandshakeChallengePacket::HandshakeChallengePacket(ByteArray const& passwordSalt)
    : passwordSalt(passwordSalt) {}

std::expected<void, StarException> HandshakeChallengePacket::read(DataStream& ds) {
    return ds.read(passwordSalt);
}

std::expected<void, StarException> HandshakeChallengePacket::write(DataStream& ds) const {
    return ds.write(passwordSalt);
}

ChatReceivePacket::ChatReceivePacket() = default;

ChatReceivePacket::ChatReceivePacket(ChatReceivedMessage receivedMessage)
    : receivedMessage(std::move(receivedMessage)) {}

std::expected<void, StarException> ChatReceivePacket::read(DataStream& ds) {
    return ds.read(receivedMessage);
}

std::expected<void, StarException> ChatReceivePacket::write(DataStream& ds) const {
    return ds.write(receivedMessage);
}

std::expected<void, StarException> ChatReceivePacket::read_json(Json const& json) {
    auto data = json.get("receivedMessage");
    if (!data)
        return std::unexpected(std::move(data.error()));
    auto decoded = ChatReceivedMessage::create(*data);
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    receivedMessage = std::move(*decoded);
    return {};
}

std::expected<Json, StarException> ChatReceivePacket::write_json() const {
    auto encoded = receivedMessage.to_json();
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    return JsonObject{{"receivedMessage", std::move(*encoded)}};
}

UniverseTimeUpdatePacket::UniverseTimeUpdatePacket() {
    universeTime = 0;
}

UniverseTimeUpdatePacket::UniverseTimeUpdatePacket(double universeTime)
    : universeTime(universeTime) {}

std::expected<void, StarException> UniverseTimeUpdatePacket::read(DataStream& ds) {
    return ds.vfread(universeTime, 0.05);
}

std::expected<void, StarException> UniverseTimeUpdatePacket::write(DataStream& ds) const {
    return ds.vfwrite(universeTime, 0.05);
}

CelestialResponsePacket::CelestialResponsePacket() = default;

CelestialResponsePacket::CelestialResponsePacket(List<CelestialResponse> responses)
    : responses(std::move(responses)) {}

std::expected<void, StarException> CelestialResponsePacket::read(DataStream& ds) {
    return ds.read(responses);
}

std::expected<void, StarException> CelestialResponsePacket::write(DataStream& ds) const {
    return ds.write(responses);
}

PlayerWarpResultPacket::PlayerWarpResultPacket() : warpActionInvalid(false) {}

PlayerWarpResultPacket::PlayerWarpResultPacket(bool success, WarpAction warpAction,
                                               bool warpActionInvalid)
    : success(success),
      warpAction(std::move(warpAction)),
      warpActionInvalid(warpActionInvalid) {}

std::expected<void, StarException> PlayerWarpResultPacket::read(DataStream& ds) {
    return read_packet_fields(ds, success, warpAction, warpActionInvalid);
}

std::expected<void, StarException> PlayerWarpResultPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, success, warpAction, warpActionInvalid);
}

PlanetTypeUpdatePacket::PlanetTypeUpdatePacket() = default;

PlanetTypeUpdatePacket::PlanetTypeUpdatePacket(CelestialCoordinate coordinate)
    : coordinate(coordinate) {}

std::expected<void, StarException> PlanetTypeUpdatePacket::read(DataStream& ds) {
    return ds.read(coordinate);
}

std::expected<void, StarException> PlanetTypeUpdatePacket::write(DataStream& ds) const {
    return ds.write(coordinate);
}

PausePacket::PausePacket() = default;

PausePacket::PausePacket(bool pause, float timescale) : pause(pause), timescale(timescale) {}

std::expected<void, StarException> PausePacket::read(DataStream& ds) {
    if (auto result = ds.read(pause); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.read(timescale);
    timescale = 1.0f;
    return {};
}

std::expected<void, StarException> PausePacket::write(DataStream& ds) const {
    if (auto result = ds.write(pause); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.write(timescale);
    return {};
}

std::expected<void, StarException> PausePacket::read_json(Json const& json) {
    return PAUSE_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> PausePacket::write_json() const {
    return PAUSE_SCHEMA.encode(*this);
}

ServerInfoPacket::ServerInfoPacket() = default;

ServerInfoPacket::ServerInfoPacket(std::uint16_t players, std::uint16_t maxPlayers)
    : players(players),
      maxPlayers(maxPlayers) {}

std::expected<void, StarException> ServerInfoPacket::read(DataStream& ds) {
    return read_packet_fields(ds, players, maxPlayers);
}

std::expected<void, StarException> ServerInfoPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, players, maxPlayers);
}

std::expected<void, StarException> ServerInfoPacket::read_json(Json const& json) {
    return SERVER_INFO_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> ServerInfoPacket::write_json() const {
    return SERVER_INFO_SCHEMA.encode(*this);
}

ClientConnectPacket::ClientConnectPacket() : playerUuid(unfilled_packet_uuid()) {}

ClientConnectPacket::ClientConnectPacket(ByteArray assetsDigest, bool allowAssetsMismatch,
                                         Uuid playerUuid, String playerName, String shipSpecies,
                                         WorldChunks shipChunks, ShipUpgrades shipUpgrades,
                                         bool introComplete, String account, Json info)
    : assetsDigest(std::move(assetsDigest)),
      allowAssetsMismatch(allowAssetsMismatch),
      playerUuid(std::move(playerUuid)),
      playerName(std::move(playerName)),
      shipSpecies(std::move(shipSpecies)),
      shipChunks(std::move(shipChunks)),
      shipUpgrades(std::move(shipUpgrades)),
      introComplete(std::move(introComplete)),
      account(std::move(account)),
      info(std::move(info)) {}

std::expected<void, StarException> ClientConnectPacket::read(DataStream& ds) {
    if (auto result =
            read_packet_fields(ds, assetsDigest, allowAssetsMismatch, playerUuid, playerName,
                               shipSpecies, shipChunks, shipUpgrades, introComplete, account);
        !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.read(info);
    return {};
}

std::expected<void, StarException> ClientConnectPacket::write(DataStream& ds) const {
    if (auto result =
            write_packet_fields(ds, assetsDigest, allowAssetsMismatch, playerUuid, playerName,
                                shipSpecies, shipChunks, shipUpgrades, introComplete, account);
        !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.write(info);
    return {};
}

ClientDisconnectRequestPacket::ClientDisconnectRequestPacket() = default;

std::expected<void, StarException> ClientDisconnectRequestPacket::read(DataStream& ds) {
    // Packets cannot be empty due to the way packet serialization is handled.
    if (auto result = ds.read<std::uint8_t>(); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> ClientDisconnectRequestPacket::write(DataStream& ds) const {
    // Packets cannot be empty due to the way packet serialization is handled.
    return ds.write<std::uint8_t>(0);
}

ByteArray HandshakeResponsePacket::password_digest(String const& password, String const& account,
                                                   ByteArray const& salt) {
    Sha256Hasher digest;
    digest.push(password);
    digest.push(account);
    digest.push(salt);
    return digest.compute();
}

HandshakeResponsePacket::HandshakeResponsePacket() = default;

HandshakeResponsePacket::HandshakeResponsePacket(ByteArray const& passHash) : passHash(passHash) {}

std::expected<void, StarException> HandshakeResponsePacket::read(DataStream& ds) {
    return ds.read(passHash);
}

std::expected<void, StarException> HandshakeResponsePacket::write(DataStream& ds) const {
    return ds.write(passHash);
}

PlayerWarpPacket::PlayerWarpPacket() = default;

PlayerWarpPacket::PlayerWarpPacket(WarpAction action, bool deploy)
    : action(std::move(action)),
      deploy(std::move(deploy)) {}

std::expected<void, StarException> PlayerWarpPacket::read(DataStream& ds) {
    return read_packet_fields(ds, action, deploy);
}

std::expected<void, StarException> PlayerWarpPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, action, deploy);
}

FlyShipPacket::FlyShipPacket() = default;

FlyShipPacket::FlyShipPacket(Vec3I system, SystemLocation location, Json settings)
    : system(std::move(system)),
      location(std::move(location)),
      settings(std::move(settings)) {}

std::expected<void, StarException> FlyShipPacket::read(DataStream& ds) {
    if (auto result = read_packet_fields(ds, system, location); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() >= 3)
        return ds.read(settings);
    return {};
}

std::expected<void, StarException> FlyShipPacket::write(DataStream& ds) const {
    if (auto result = write_packet_fields(ds, system, location); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() >= 3)
        return ds.write(settings);
    return {};
}

ChatSendPacket::ChatSendPacket() : sendMode(ChatSendMode::Broadcast) {}

ChatSendPacket::ChatSendPacket(String text, ChatSendMode sendMode)
    : text(std::move(text)),
      sendMode(sendMode) {}

ChatSendPacket::ChatSendPacket(String text, ChatSendMode sendMode, JsonObject data)
    : text(std::move(text)),
      sendMode(sendMode),
      data(std::move(data)) {}

std::expected<void, StarException> ChatSendPacket::read(DataStream& ds) {
    String decodedText;
    ChatSendMode decodedMode;
    JsonObject decodedData;
    if (auto result = read_packet_fields(ds, decodedText, decodedMode); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() >= 5) {
        if (auto result = ds.read(decodedData); !result)
            return std::unexpected(std::move(result.error()));
    }
    text = std::move(decodedText);
    sendMode = decodedMode;
    data = std::move(decodedData);
    return {};
}

std::expected<void, StarException> ChatSendPacket::write(DataStream& ds) const {
    if (auto result = write_packet_fields(ds, text, sendMode); !result)
        return std::unexpected(std::move(result.error()));
    if (ds.stream_compatibility_version() >= 5)
        return ds.write(data);
    return {};
}

CelestialRequestPacket::CelestialRequestPacket() = default;

CelestialRequestPacket::CelestialRequestPacket(List<CelestialRequest> requests)
    : requests(std::move(requests)) {}

std::expected<void, StarException> CelestialRequestPacket::read(DataStream& ds) {
    return ds.read(requests);
}

std::expected<void, StarException> CelestialRequestPacket::write(DataStream& ds) const {
    return ds.write(requests);
}

ClientContextUpdatePacket::ClientContextUpdatePacket() = default;

ClientContextUpdatePacket::ClientContextUpdatePacket(ByteArray updateData)
    : updateData(std::move(updateData)) {}

std::expected<void, StarException> ClientContextUpdatePacket::read(DataStream& ds) {
    return ds.read(updateData);
}

std::expected<void, StarException> ClientContextUpdatePacket::write(DataStream& ds) const {
    return ds.write(updateData);
}

WorldStartPacket::WorldStartPacket() : clientId(), localInterpolationMode() {}

std::expected<void, StarException> WorldStartPacket::read(DataStream& ds) {
    if (auto result = read_packet_fields(ds, templateData, skyData, weatherData, playerStart,
                                         playerRespawn, respawnInWorld, worldProperties,
                                         dungeonIdGravity, dungeonIdBreathable, protectedDungeonIds,
                                         clientId, localInterpolationMode);
        !result)
        return result;
    if (ds.stream_compatibility_version() >= 20) {
        std::uint8_t build, interact, containers;
        if (auto result = read_packet_fields(ds, build, interact, containers); !result)
            return result;
        if (build > 1 || interact > 1 || containers > 1)
            return std::unexpected(StarPacketException("Invalid WorldStart permission flag"));
        permissions = {build != 0, interact != 0, containers != 0};
    } else {
        permissions = {};
    }
    return {};
}

namespace {
std::expected<void, StarException> write_world_start(DataStream& ds, WorldStartPacket const& start,
                                                      auto writeProperties) {
    if (auto result = write_packet_fields(ds, start.templateData, start.skyData, start.weatherData,
                                          start.playerStart, start.playerRespawn, start.respawnInWorld);
        !result)
        return result;
    if (auto result = writeProperties(); !result)
        return result;
    if (auto result = write_packet_fields(ds, start.dungeonIdGravity, start.dungeonIdBreathable,
                                          start.protectedDungeonIds, start.clientId,
                                          start.localInterpolationMode);
        !result)
        return result;
    if (ds.stream_compatibility_version() >= 20)
        return write_packet_fields(ds, start.permissions.build, start.permissions.interact,
                                   start.permissions.containers);
    return {};
}

auto entry_too_large(std::size_t limit) {
    return std::unexpected(
        StarPacketException::format("World entry exceeds the {} byte transfer limit", limit));
}

std::expected<List<ByteArray>, StarException> native_entry_frames(WorldStartPacket const& start,
                                                                  NetCompatibilityRules rules,
                                                                  std::size_t chunkBytes,
                                                                  std::size_t totalLimit) {
    using Header = std::array<std::uint32_t, 2>;
    List<ByteArray> frames;
    std::size_t total = 0;
    std::size_t available = 0;
    DataStreamFunctions stream({}, [&](std::span<char const> bytes)
                                       -> std::expected<std::size_t, StarException> {
        if (bytes.size() > totalLimit - total)
            return entry_too_large(totalLimit);
        auto const size = bytes.size();
        while (!bytes.empty()) {
            if (!available) {
                available = chunkBytes;
                if (frames.empty()) {
                    frames.emplace_back();
                } else {
                    // Leave the common unfragmented packet headerless.
                    if (frames.size() == 1)
                        frames.front().write_from(frames.front().span(), sizeof(Header));
                    auto& next = frames.emplace_back();
                    next.reserve(sizeof(Header) + std::min(chunkBytes, totalLimit - total));
                    next.resize(sizeof(Header));
                }
            }
            auto length = std::min(available, bytes.size());
            frames.back().append(bytes.first(length));
            available -= length;
            total += length;
            bytes = bytes.subspan(length);
        }
        return size;
    });
    stream.set_stream_compatibility_version(rules);
    if (auto result = start.write(stream); !result)
        return std::unexpected(std::move(result.error()));
    if (frames.size() > 1) {
        std::uint32_t offset = 0;
        for (auto& frame : frames) {
            Header header{to_big_endian(static_cast<std::uint32_t>(total)), to_big_endian(offset)};
            std::memcpy(frame.span().data(), header.data(), sizeof(header));
            offset += static_cast<std::uint32_t>(frame.size() - sizeof(header));
        }
    }
    return frames;
}
}  // namespace

std::expected<void, StarException> WorldStartPacket::write(DataStream& ds) const {
    return write_world_start(ds, *this, [&] { return ds.write(worldProperties); });
}

std::expected<List<ByteArray>, StarException>
WorldStartPacket::entry_frames(NetCompatibilityRules rules, bool native, std::size_t chunkBytes,
                               std::size_t totalLimit, std::size_t frameLimit) const {
    if (!chunkBytes)
        return std::unexpected(StarPacketException("World entry chunk size must be positive"));
    if (native)
        return native_entry_frames(
            *this, rules, chunkBytes,
            std::min<std::size_t>(totalLimit, std::numeric_limits<std::uint32_t>::max()));

    // Serialize each property once. Its one-byte count slot lets an indivisible
    // value become an update by moving its buffer, even above the chunk target.
    List<ByteArray> frames;
    ByteArray data;
    auto remaining = totalLimit;
    auto bound = frameLimit;
    bool writingProperty = false;
    DataStreamFunctions stream({}, [&](std::span<char const> bytes)
                                       -> std::expected<std::size_t, StarException> {
        if (bytes.size() > bound - data.size())
            return std::unexpected(StarPacketException::format(
                "{} exceeds the {} byte legacy frame limit",
                writingProperty ? "One world property" : "WorldStart template and fixed fields",
                frameLimit));
        if (bytes.size() > remaining)
            return entry_too_large(totalLimit);
        remaining -= bytes.size();
        data.append(bytes);
        return bytes.size();
    });
    stream.set_stream_compatibility_version(rules);
    if (!worldProperties.is_type(Json::Type::Object)) {
        if (auto result = write(stream); !result)
            return std::unexpected(std::move(result.error()));
        frames.push_back(std::move(data));
        return frames;
    }

    // Write the ordinary JSON object header and save its count slot. The
    // versioned fields after the map must fit even if all properties move out.
    auto base = write_world_start(stream, *this, [&] {
        auto result = stream.write(Json(JsonObject{}));
        if (result) {
            bound -= data.size();
            frames.push_back(std::move(data));
        }
        return result;
    });
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto suffix = std::move(data);
    auto const countPosition = frames.front().size() - 1;
    bound = frameLimit;
    writingProperty = true;
    chunkBytes = std::min(chunkBytes, frameLimit);
    // The template alone can exceed the target on ordinary planets. Keep
    // room for small initialization properties even in that case.
    auto const startupTarget = std::min(
        frameLimit, std::max(chunkBytes, frames.front().size() + suffix.size() + chunkBytes / 4));

    // Charge the extra count bytes only when the map closes. A larger VLQ
    // shifts at most one frame, never the other updates or the template.
    auto finishMap = [&](ByteArray& frame, std::size_t position,
                         std::size_t count) -> std::expected<void, StarException> {
        std::array<char, MAX_VLQ_BYTES> encoded;
        auto width = write_vlq_u(count, std::span(encoded));
        if (width - 1 > remaining)
            return entry_too_large(totalLimit);
        remaining -= width - 1;
        if (width > 1)
            frame.write_from(frame.span().subspan(position + 1), position + width);
        frame.write_from(std::span(encoded).first(width), position);
        // Do not retain geometric growth slack across a long queue of frames.
        if (frame.capacity() > chunkBytes)
            frame.shrink_to_fit();
        return {};
    };
    std::size_t updates = 0;
    auto appendUpdate = [&](ByteArray& entry) -> std::expected<void, StarException> {
        if (updates && frames.back().size() - 1 + entry.size() - 1 + vlq_u_size(updates + 1)
                           <= chunkBytes) {
            frames.back().append(entry.span().subspan(1));
            ++updates;
            return {};
        }
        if (updates) {
            if (auto result = finishMap(frames.back(), 0, updates); !result)
                return result;
        }
        if (!remaining)
            return entry_too_large(totalLimit);
        --remaining;
        frames.push_back(std::move(entry));
        updates = 1;
        return {};
    };

    // Keep original map order while it fits. On overflow, a max heap retains
    // only the smallest properties that fit in the first frame. Nulls cannot
    // be updates (that would erase them), so fold them directly into the base.
    std::vector<ByteArray> selected;
    std::size_t selectedBytes = 0;
    std::size_t nulls = 0;
    auto initialSize = [&] {
        return frames.front().size() - 1 + suffix.size() + selectedBytes +
               vlq_u_size(nulls + selected.size());
    };
    auto properties = worldProperties.object_ref();
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    for (auto const& [key, value] : properties->get()) {
        data.clear();
        data.push_back(value.is_null() ? 0 : 1);
        if (auto result = write_packet_fields(stream, key, value); !result)
            return std::unexpected(std::move(result.error()));
        // Once full, equally large or larger entries can go straight to the
        // current update without churning the heap or replacing its buffer.
        if (updates && !value.is_null() && initialSize() + data.size() - 1 > startupTarget &&
            (selected.empty() || data.size() >= selected.front().size())) {
            if (auto result = appendUpdate(data); !result)
                return std::unexpected(std::move(result.error()));
            continue;
        }
        selectedBytes += data.size() - 1;
        selected.push_back(std::move(data));
        if (!updates && initialSize() <= startupTarget)
            continue;

        auto retainNull = [&](ByteArray const& entry) {
            if (entry[0])
                return false;
            frames.front().append(entry.span().subspan(1));
            selectedBytes -= entry.size() - 1;
            ++nulls;
            return true;
        };
        if (!updates) {
            std::erase_if(selected, retainNull);
            std::ranges::make_heap(selected, {}, &ByteArray::size);
        } else if (retainNull(selected.back())) {
            selected.pop_back();
        } else {
            std::ranges::push_heap(selected, {}, &ByteArray::size);
        }
        while (!selected.empty() && initialSize() > startupTarget) {
            std::ranges::pop_heap(selected, {}, &ByteArray::size);
            data = std::move(selected.back());
            selected.pop_back();
            selectedBytes -= data.size() - 1;
            if (auto result = appendUpdate(data); !result)
                return std::unexpected(std::move(result.error()));
        }
        if (initialSize() > frameLimit)
            return std::unexpected(StarPacketException::format(
                "WorldStart fixed fields and null properties exceed the {} byte legacy frame limit",
                frameLimit));
    }
    if (updates) {
        if (auto result = finishMap(frames.back(), 0, updates); !result)
            return std::unexpected(std::move(result.error()));
    }
    auto& first = frames.front();
    for (auto const& entry : selected)
        first.append(entry.span().subspan(1));
    first.append(suffix);
    if (auto result = finishMap(first, countPosition, nulls + selected.size()); !result)
        return std::unexpected(std::move(result.error()));
    return frames;
}

WorldStopPacket::WorldStopPacket() = default;

WorldStopPacket::WorldStopPacket(String const& reason) : reason(reason) {}

std::expected<void, StarException> WorldStopPacket::read(DataStream& ds) {
    return ds.read(reason);
}

std::expected<void, StarException> WorldStopPacket::write(DataStream& ds) const {
    return ds.write(reason);
}

WorldLayoutUpdatePacket::WorldLayoutUpdatePacket() = default;

WorldLayoutUpdatePacket::WorldLayoutUpdatePacket(Json const& layoutData) : layoutData(layoutData) {}

std::expected<void, StarException> WorldLayoutUpdatePacket::read(DataStream& ds) {
    return ds.read(layoutData);
}

std::expected<void, StarException> WorldLayoutUpdatePacket::write(DataStream& ds) const {
    return ds.write(layoutData);
}

WorldParametersUpdatePacket::WorldParametersUpdatePacket() = default;

WorldParametersUpdatePacket::WorldParametersUpdatePacket(ByteArray parametersData)
    : parametersData(std::move(parametersData)) {}

std::expected<void, StarException> WorldParametersUpdatePacket::read(DataStream& ds) {
    return ds.read(parametersData);
}

std::expected<void, StarException> WorldParametersUpdatePacket::write(DataStream& ds) const {
    return ds.write(parametersData);
}

CentralStructureUpdatePacket::CentralStructureUpdatePacket() = default;

CentralStructureUpdatePacket::CentralStructureUpdatePacket(Json structureData)
    : structureData(std::move(structureData)) {}

std::expected<void, StarException> CentralStructureUpdatePacket::read(DataStream& ds) {
    return ds.read(structureData);
}

std::expected<void, StarException> CentralStructureUpdatePacket::write(DataStream& ds) const {
    return ds.write(structureData);
}

TileArrayUpdatePacket::TileArrayUpdatePacket() = default;

std::expected<void, StarException> TileArrayUpdatePacket::read(DataStream& ds) {
    if (auto result = ds.viread(min[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viread(min[1]); !result)
        return std::unexpected(std::move(result.error()));

    std::size_t width, height;
    if (auto result = ds.vuread(width); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.vuread(height); !result)
        return std::unexpected(std::move(result.error()));
    auto resized = array.set_size(width, height);
    if (!resized)
        return std::unexpected(std::move(resized.error()));
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (auto result = ds.read(array(x, y)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> TileArrayUpdatePacket::write(DataStream& ds) const {
    if (auto result = ds.viwrite(min[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(min[1]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.vuwrite(array.extent(0)); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.vuwrite(array.extent(1)); !result)
        return std::unexpected(std::move(result.error()));
    for (std::size_t y = 0; y < array.extent(1); ++y) {
        for (std::size_t x = 0; x < array.extent(0); ++x) {
            if (auto result = ds.write(array(x, y)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<void, StarException> TileUpdatePacket::read(DataStream& ds) {
    if (auto result = ds.viread(position[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viread(position[1]); !result)
        return std::unexpected(std::move(result.error()));
    return ds.read(tile);
}

std::expected<void, StarException> TileUpdatePacket::write(DataStream& ds) const {
    if (auto result = ds.viwrite(position[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(position[1]); !result)
        return std::unexpected(std::move(result.error()));
    return ds.write(tile);
}

TileLiquidUpdatePacket::TileLiquidUpdatePacket() = default;

TileLiquidUpdatePacket::TileLiquidUpdatePacket(Vec2I const& position, LiquidNetUpdate liquidUpdate)
    : position(position),
      liquidUpdate(liquidUpdate) {}

std::expected<void, StarException> TileLiquidUpdatePacket::read(DataStream& ds) {
    if (auto result = ds.viread(position[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viread(position[1]); !result)
        return std::unexpected(std::move(result.error()));
    return read_packet_fields(ds, liquidUpdate.liquid, liquidUpdate.level);
}

std::expected<void, StarException> TileLiquidUpdatePacket::write(DataStream& ds) const {
    if (auto result = ds.viwrite(position[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(position[1]); !result)
        return std::unexpected(std::move(result.error()));
    return write_packet_fields(ds, liquidUpdate.liquid, liquidUpdate.level);
}

TileDamageUpdatePacket::TileDamageUpdatePacket() : layer(TileLayer::Foreground) {}

TileDamageUpdatePacket::TileDamageUpdatePacket(Vec2I const& position, TileLayer layer,
                                               TileDamageStatus const& tileDamage)
    : position(position),
      layer(layer),
      tileDamage(tileDamage) {}

std::expected<void, StarException> TileDamageUpdatePacket::read(DataStream& ds) {
    return read_packet_fields(ds, position, layer, tileDamage);
}

std::expected<void, StarException> TileDamageUpdatePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, position, layer, tileDamage);
}

TileModificationFailurePacket::TileModificationFailurePacket() = default;

TileModificationFailurePacket::TileModificationFailurePacket(TileModificationList modifications)
    : modifications(std::move(modifications)) {}

std::expected<void, StarException> TileModificationFailurePacket::read(DataStream& ds) {
    return ds.read_container(modifications);
}

std::expected<void, StarException> TileModificationFailurePacket::write(DataStream& ds) const {
    return ds.write_container(modifications);
}

GiveItemPacket::GiveItemPacket() = default;

GiveItemPacket::GiveItemPacket(ItemDescriptor const& item) : item(item) {}

std::expected<void, StarException> GiveItemPacket::read(DataStream& ds) {
    return ds.read(item);
}

std::expected<void, StarException> GiveItemPacket::write(DataStream& ds) const {
    return ds.write(item);
}

std::expected<void, StarException> GiveItemPacket::read_json(Json const& json) {
    auto data = json.get("item");
    if (!data)
        return std::unexpected(std::move(data.error()));
    auto decoded = ItemDescriptor::create(*data);
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    item = std::move(*decoded);
    return {};
}

std::expected<Json, StarException> GiveItemPacket::write_json() const {
    return JsonObject{{"item", item.to_json()}};
}

EnvironmentUpdatePacket::EnvironmentUpdatePacket() = default;

EnvironmentUpdatePacket::EnvironmentUpdatePacket(ByteArray skyDelta, ByteArray weatherDelta)
    : skyDelta(std::move(skyDelta)),
      weatherDelta(std::move(weatherDelta)) {}

std::expected<void, StarException> EnvironmentUpdatePacket::read(DataStream& ds) {
    return read_packet_fields(ds, skyDelta, weatherDelta);
}

std::expected<void, StarException> EnvironmentUpdatePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, skyDelta, weatherDelta);
}

ModifyTileListPacket::ModifyTileListPacket() : allowEntityOverlap() {}

ModifyTileListPacket::ModifyTileListPacket(TileModificationList modifications,
                                           bool allowEntityOverlap)
    : modifications(std::move(modifications)),
      allowEntityOverlap(allowEntityOverlap) {}

std::expected<void, StarException> ModifyTileListPacket::read(DataStream& ds) {
    if (auto result = ds.read_container(modifications); !result)
        return std::unexpected(std::move(result.error()));
    return ds.read(allowEntityOverlap);
}

std::expected<void, StarException> ModifyTileListPacket::write(DataStream& ds) const {
    if (auto result = ds.write_container(modifications); !result)
        return std::unexpected(std::move(result.error()));
    return ds.write(allowEntityOverlap);
}

ReplaceTileListPacket::ReplaceTileListPacket() : applyDamage() {}

ReplaceTileListPacket::ReplaceTileListPacket(TileModificationList modifications,
                                             TileDamage tileDamage, bool applyDamage)
    : modifications(std::move(modifications)),
      tileDamage(std::move(tileDamage)),
      applyDamage(applyDamage) {}

std::expected<void, StarException> ReplaceTileListPacket::read(DataStream& ds) {
    if (auto result = ds.read_container(modifications); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(tileDamage); !result)
        return std::unexpected(std::move(result.error()));
    if (NetCompatibilityRules{ds.stream_compatibility_version()}.supports_tile_replacement_damage())
        return ds.read(applyDamage);
    applyDamage = false;
    return {};
}

std::expected<void, StarException> ReplaceTileListPacket::write(DataStream& ds) const {
    if (auto result = ds.write_container(modifications); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(tileDamage); !result)
        return std::unexpected(std::move(result.error()));
    if (NetCompatibilityRules{ds.stream_compatibility_version()}.supports_tile_replacement_damage())
        return ds.write(applyDamage);
    return {};
}

DamageTileGroupPacket::DamageTileGroupPacket() : layer(TileLayer::Foreground) {}

DamageTileGroupPacket::DamageTileGroupPacket(List<Vec2I> tilePositions, TileLayer layer,
                                             Vec2F sourcePosition, TileDamage tileDamage,
                                             std::optional<EntityId> sourceEntity)
    : tilePositions(std::move(tilePositions)),
      layer(layer),
      sourcePosition(sourcePosition),
      tileDamage(std::move(tileDamage)),
      sourceEntity(std::move(sourceEntity)) {}

std::expected<void, StarException> DamageTileGroupPacket::read(DataStream& ds) {
    if (auto result = ds.read_container(tilePositions); !result)
        return std::unexpected(std::move(result.error()));
    return read_packet_fields(ds, layer, sourcePosition, tileDamage, sourceEntity);
}

std::expected<void, StarException> DamageTileGroupPacket::write(DataStream& ds) const {
    if (auto result = ds.write_container(tilePositions); !result)
        return std::unexpected(std::move(result.error()));
    return write_packet_fields(ds, layer, sourcePosition, tileDamage, sourceEntity);
}

CollectLiquidPacket::CollectLiquidPacket() = default;

CollectLiquidPacket::CollectLiquidPacket(List<Vec2I> tilePositions, LiquidId liquidId)
    : tilePositions(std::move(tilePositions)),
      liquidId(liquidId) {}

std::expected<void, StarException> CollectLiquidPacket::read(DataStream& ds) {
    if (auto result = ds.read_container(tilePositions); !result)
        return std::unexpected(std::move(result.error()));
    return ds.read(liquidId);
}

std::expected<void, StarException> CollectLiquidPacket::write(DataStream& ds) const {
    if (auto result = ds.write_container(tilePositions); !result)
        return std::unexpected(std::move(result.error()));
    return ds.write(liquidId);
}

RequestDropPacket::RequestDropPacket() {
    dropEntityId = NULL_ENTITY_ID;
}

RequestDropPacket::RequestDropPacket(EntityId dropEntityId) : dropEntityId(dropEntityId) {}

std::expected<void, StarException> RequestDropPacket::read(DataStream& ds) {
    return ds.viread(dropEntityId);
}

std::expected<void, StarException> RequestDropPacket::write(DataStream& ds) const {
    return ds.viwrite(dropEntityId);
}

SpawnEntityPacket::SpawnEntityPacket() = default;

SpawnEntityPacket::SpawnEntityPacket(EntityType entityType, ByteArray storeData,
                                     ByteArray firstNetState)
    : entityType(entityType),
      storeData(std::move(storeData)),
      firstNetState(std::move(firstNetState)) {}

std::expected<void, StarException> SpawnEntityPacket::read(DataStream& ds) {
    return read_packet_fields(ds, entityType, storeData, firstNetState);
}

std::expected<void, StarException> SpawnEntityPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, entityType, storeData, firstNetState);
}

EntityInteractPacket::EntityInteractPacket(InteractRequest interactRequest, Uuid requestId)
    : interactRequest(interactRequest),
      requestId(requestId) {}

std::expected<void, StarException> EntityInteractPacket::read(DataStream& ds) {
    auto request = ds.read<InteractRequest>();
    if (!request)
        return std::unexpected(std::move(request.error()));
    auto id = ds.read<Uuid>();
    if (!id)
        return std::unexpected(std::move(id.error()));
    interactRequest = *request;
    requestId = *id;
    return {};
}

std::expected<void, StarException> EntityInteractPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, interactRequest, requestId);
}

EntityInteractResultPacket::EntityInteractResultPacket(InteractAction action, Uuid requestId,
                                                       EntityId sourceEntityId)
    : action(std::move(action)),
      requestId(requestId),
      sourceEntityId(sourceEntityId) {}

std::expected<void, StarException> EntityInteractResultPacket::read(DataStream& ds) {
    auto decoded = ds.read<InteractAction>();
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    auto id = ds.read<Uuid>();
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto source = ds.read<EntityId>();
    if (!source)
        return std::unexpected(std::move(source.error()));
    action = std::move(*decoded);
    requestId = *id;
    sourceEntityId = *source;
    return {};
}

std::expected<void, StarException> EntityInteractResultPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, action, requestId, sourceEntityId);
}

EntityCreatePacket::EntityCreatePacket() {
    entityId = NULL_ENTITY_ID;
}

ServerDisconnectPacket::ServerDisconnectPacket() = default;

ServerDisconnectPacket::ServerDisconnectPacket(String reason) : reason(std::move(reason)) {}

std::expected<void, StarException> ServerDisconnectPacket::read(DataStream& ds) {
    return ds.read(reason);
}

std::expected<void, StarException> ServerDisconnectPacket::write(DataStream& ds) const {
    return ds.write(reason);
}

ConnectWirePacket::ConnectWirePacket() = default;

ConnectWirePacket::ConnectWirePacket(WireConnection outputConnection,
                                     WireConnection inputConnection)
    : outputConnection(outputConnection),
      inputConnection(inputConnection) {}

std::expected<void, StarException> ConnectWirePacket::read(DataStream& ds) {
    WireConnection output;
    WireConnection input;
    if (auto result = read_packet_fields(ds, output, input); !result)
        return std::unexpected(std::move(result.error()));
    outputConnection = output;
    inputConnection = input;
    return {};
}

std::expected<void, StarException> ConnectWirePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, outputConnection, inputConnection);
}

DisconnectAllWiresPacket::DisconnectAllWiresPacket() = default;

DisconnectAllWiresPacket::DisconnectAllWiresPacket(Vec2I entityPosition, WireNode wireNode)
    : entityPosition(entityPosition),
      wireNode(wireNode) {}

std::expected<void, StarException> DisconnectAllWiresPacket::read(DataStream& ds) {
    Vec2I position;
    WireNode node;
    if (auto result = ds.viread(position[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viread(position[1]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(node); !result)
        return std::unexpected(std::move(result.error()));
    entityPosition = position;
    wireNode = node;
    return {};
}

std::expected<void, StarException> DisconnectAllWiresPacket::write(DataStream& ds) const {
    if (auto result = ds.viwrite(entityPosition[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(entityPosition[1]); !result)
        return std::unexpected(std::move(result.error()));
    return ds.write(wireNode);
}

WorldClientStateUpdatePacket::WorldClientStateUpdatePacket() = default;

WorldClientStateUpdatePacket::WorldClientStateUpdatePacket(ByteArray worldClientStateDelta)
    : worldClientStateDelta(std::move(worldClientStateDelta)) {}

std::expected<void, StarException> WorldClientStateUpdatePacket::read(DataStream& ds) {
    return ds.read(worldClientStateDelta);
}

std::expected<void, StarException> WorldClientStateUpdatePacket::write(DataStream& ds) const {
    return ds.write(worldClientStateDelta);
}

FindUniqueEntityPacket::FindUniqueEntityPacket() = default;

FindUniqueEntityPacket::FindUniqueEntityPacket(String uniqueEntityId)
    : uniqueEntityId(std::move(uniqueEntityId)) {}

std::expected<void, StarException> FindUniqueEntityPacket::read(DataStream& ds) {
    return ds.read(uniqueEntityId);
}

std::expected<void, StarException> FindUniqueEntityPacket::write(DataStream& ds) const {
    return ds.write(uniqueEntityId);
}

WorldStartAcknowledgePacket::WorldStartAcknowledgePacket() = default;

std::expected<void, StarException> WorldStartAcknowledgePacket::read(DataStream& ds) {
    // Packets can't be empty, read the trash data
    if (auto result = ds.read<bool>(); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<void, StarException> WorldStartAcknowledgePacket::write(DataStream& ds) const {
    // Packets can't be empty, write some trash data
    return ds.write<bool>(false);
}

PingPacket::PingPacket() = default;
PingPacket::PingPacket(std::int64_t time) : time(time) {}

std::expected<void, StarException> PingPacket::read(DataStream& ds) {
    if (ds.stream_compatibility_version() == LEGACY_VERSION) {
        // Packets can't be empty, read the trash data
        if (auto result = ds.read<bool>(); !result)
            return std::unexpected(std::move(result.error()));
        time = 0;
    } else {
        if (auto result = ds.read_vlq_i(time); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<void, StarException> PingPacket::write(DataStream& ds) const {
    if (ds.stream_compatibility_version() == LEGACY_VERSION) {
        // Packets can't be empty, write some trash data
        if (auto result = ds.write<bool>(false); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        if (auto result = ds.write_vlq_i(time); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

EntityCreatePacket::EntityCreatePacket(EntityType entityType, ByteArray storeData,
                                       ByteArray firstNetState, EntityId entityId)
    : entityType(entityType),
      storeData(std::move(storeData)),
      firstNetState(std::move(firstNetState)),
      entityId(entityId) {}

std::expected<void, StarException> EntityCreatePacket::read(DataStream& ds) {
    if (auto result = read_packet_fields(ds, entityType, storeData, firstNetState); !result)
        return std::unexpected(std::move(result.error()));
    return ds.viread(entityId);
}

std::expected<void, StarException> EntityCreatePacket::write(DataStream& ds) const {
    if (auto result = write_packet_fields(ds, entityType, storeData, firstNetState); !result)
        return std::unexpected(std::move(result.error()));
    return ds.viwrite(entityId);
}

EntityUpdateSetPacket::EntityUpdateSetPacket() : EntityUpdateSetPacket(SERVER_CONNECTION_ID) {}

EntityUpdateSetPacket::EntityUpdateSetPacket(ConnectionId forConnection)
    : forConnection(forConnection) {}

void EntityUpdateSetPacket::prepare_snapshot(SimulationBatches const& batches) {
    snapshot_.reset();
    auto const count = deltas.size();
    if (!count)
        return;  // The ordinary heartbeat only writes the owner and a zero count.

    // The map's iteration order is the wire order. Locate each lane and its byte
    // offset in one pass; no vector of entries or per-lane output buffers.
    constexpr std::size_t GRAIN = 1024;
    auto const lanes = batches.parallel(count, GRAIN)
                           ? SimulationBatches::partition_count(count, GRAIN)
                           : std::size_t{1};
    auto cursor = std::as_const(deltas).begin();
    struct Boundary {
        decltype(cursor) entry;
        std::size_t offset;
    };
    std::array<Boundary, SimulationBatches::MAX_PARTITIONS + 1> boundaries;
    auto size = vlq_u_size(forConnection) + vlq_u_size(count);
    for (std::size_t lane = 0; lane < lanes; ++lane) {
        boundaries[lane] = {cursor, size};
        auto width = count / lanes + (lane < count % lanes);
        for (; width; --width, ++cursor) {
            auto const& [id, delta] = *cursor;
            size += vlq_u_size(zigzag_encode(id)) + vlq_u_size(delta.size()) + delta.size();
        }
    }
    boundaries[lanes] = {cursor, size};

    // Only the VLQ prefix actually written is touched. Leave enough unpublished
    // tail for the last fixed-extent output span, even for a zero-length delta.
    auto bytes = ByteArray::with_reserve(size + MAX_VLQ_BYTES - 1);
    auto output = bytes.spare_capacity();
    auto put = [](std::span<char>& dest, std::uint64_t value) {
        dest = dest.subspan(write_vlq_u(value, dest.first<MAX_VLQ_BYTES>()));
    };
    auto header = output;
    put(header, forConnection);
    put(header, count);
    auto encoded =
        batches.run(lanes, 1,
                    [&](std::size_t first, std::size_t last,
                        std::size_t) -> std::expected<void, StarException> {
                        auto dest = output.subspan(boundaries[first].offset);
                        for (auto it = boundaries[first].entry; it != boundaries[last].entry;
                             ++it) {
                            auto const& [id, delta] = *it;
                            put(dest, zigzag_encode(id));
                            put(dest, delta.size());
                            if (!delta.empty()) {
                                std::memcpy(dest.data(), delta.span().data(), delta.size());
                                dest = dest.subspan(delta.size());
                            }
                        }
                        return {};
                    });
    // The world has already advanced its replication cursors. If the execution
    // domain is retiring, discard every lane and let write() encode normally.
    if (!encoded)
        return;
    bytes.resize(size);
    snapshot_ = std::make_shared<ByteArray const>(std::move(bytes));
}

std::expected<void, StarException> EntityUpdateSetPacket::read(DataStream& ds) {
    snapshot_.reset();
    {
        auto result = ds.vuread(forConnection);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto decoded =
        ds.read_map_container(deltas,
                              [](DataStream& ds, EntityId& entityId,
                                 ByteArray& delta) -> std::expected<void, StarException> {
                                  auto id = ds.viread(entityId);
                                  if (!id)
                                      return std::unexpected(std::move(id.error()));
                                  return ds.read(delta);
                              });
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    return {};
}

std::expected<void, StarException> EntityUpdateSetPacket::write(DataStream& ds) const {
    if (snapshot_)
        return ds.write_bytes(*snapshot_);
    {
        auto result = ds.vuwrite(forConnection);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto encoded =
        ds.write_map_container(deltas,
                               [](DataStream& ds, EntityId const& entityId,
                                  ByteArray const& delta) -> std::expected<void, StarException> {
                                   auto id = ds.viwrite(entityId);
                                   if (!id)
                                       return std::unexpected(std::move(id.error()));
                                   return ds.write(delta);
                               });
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    return {};
}

EntityDestroyPacket::EntityDestroyPacket() {
    entityId = NULL_ENTITY_ID;
    death = false;
}

EntityDestroyPacket::EntityDestroyPacket(EntityId entityId, ByteArray finalNetState, bool death)
    : entityId(entityId),
      finalNetState(std::move(finalNetState)),
      death(death) {}

std::expected<void, StarException> EntityDestroyPacket::read(DataStream& ds) {
    if (auto result = ds.viread(entityId); !result)
        return std::unexpected(std::move(result.error()));
    return read_packet_fields(ds, finalNetState, death);
}

std::expected<void, StarException> EntityDestroyPacket::write(DataStream& ds) const {
    if (auto result = ds.viwrite(entityId); !result)
        return std::unexpected(std::move(result.error()));
    return write_packet_fields(ds, finalNetState, death);
}

HitRequestPacket::HitRequestPacket() = default;

HitRequestPacket::HitRequestPacket(RemoteHitRequest remoteHitRequest)
    : remoteHitRequest(std::move(remoteHitRequest)) {}

std::expected<void, StarException> HitRequestPacket::read(DataStream& ds) {
    return ds.read(remoteHitRequest);
}

std::expected<void, StarException> HitRequestPacket::write(DataStream& ds) const {
    return ds.write(remoteHitRequest);
}

DamageRequestPacket::DamageRequestPacket() = default;

DamageRequestPacket::DamageRequestPacket(RemoteDamageRequest remoteDamageRequest)
    : remoteDamageRequest(std::move(remoteDamageRequest)) {}

std::expected<void, StarException> DamageRequestPacket::read(DataStream& ds) {
    return ds.read(remoteDamageRequest);
}

std::expected<void, StarException> DamageRequestPacket::write(DataStream& ds) const {
    return ds.write(remoteDamageRequest);
}

DamageNotificationPacket::DamageNotificationPacket() = default;

DamageNotificationPacket::DamageNotificationPacket(
    RemoteDamageNotification remoteDamageNotification)
    : remoteDamageNotification(std::move(remoteDamageNotification)) {}

std::expected<void, StarException> DamageNotificationPacket::read(DataStream& ds) {
    return ds.read(remoteDamageNotification);
}

std::expected<void, StarException> DamageNotificationPacket::write(DataStream& ds) const {
    return ds.write(remoteDamageNotification);
}

EntityMessagePacket::EntityMessagePacket() : uuid(unfilled_packet_uuid()) {}

EntityMessagePacket::EntityMessagePacket(std::variant<EntityId, String> entityId, String message,
                                         JsonArray args, Uuid uuid, ConnectionId fromConnection)
    : entityId(std::move(entityId)),
      message(std::move(message)),
      args(std::move(args)),
      uuid(uuid),
      fromConnection(fromConnection) {}

std::expected<void, StarException> EntityMessagePacket::read(DataStream& ds) {
    return read_packet_fields(ds, entityId, message, args, uuid, fromConnection);
}

std::expected<void, StarException> EntityMessagePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, entityId, message, args, uuid, fromConnection);
}

std::expected<void, StarException> EntityMessagePacket::read_json(Json const& json) {
    auto jsonEntityId = json.get("entityId");
    if (!jsonEntityId)
        return std::unexpected(std::move(jsonEntityId.error()));
    if (jsonEntityId->can_convert(Json::Type::Int)) {
        auto id = jsonEntityId->as<std::int64_t>();
        if (!id)
            return std::unexpected(std::move(id.error()));
        entityId = static_cast<EntityId>(*id);
    } else {
        auto id = jsonEntityId->as<String>();
        if (!id)
            return std::unexpected(std::move(id.error()));
        entityId = std::move(*id);
    }
    using namespace json_fields;
    return read_fields(json, required("message", message), required("args", args),
                       required("uuid", uuid, read_message_uuid),
                       required("fromConnection", fromConnection, json_decode<std::uint64_t>));
}

std::expected<Json, StarException> EntityMessagePacket::write_json() const {
    return JsonObject{{"entityId", std::holds_alternative<EntityId>(entityId)
                                       ? Json(std::get<EntityId>(entityId))
                                       : Json(std::get<String>(entityId))},
                      {"message", message},
                      {"args", args},
                      {"uuid", uuid.hex()},
                      {"fromConnection", fromConnection}};
}

EntityMessageResponsePacket::EntityMessageResponsePacket()
    : response(std::unexpected(String{})),
      uuid(unfilled_packet_uuid()) {}

EntityMessageResponsePacket::EntityMessageResponsePacket(std::expected<Json, String> response,
                                                         Uuid uuid)
    : response(std::move(response)),
      uuid(uuid) {}

std::expected<void, StarException> EntityMessageResponsePacket::read(DataStream& ds) {
    if (auto decoded = read_message_response(ds, response); !decoded)
        return std::unexpected(std::move(decoded.error()));
    return ds.read(uuid);
}

std::expected<void, StarException> EntityMessageResponsePacket::write(DataStream& ds) const {
    if (auto encoded = write_message_response(ds, response); !encoded)
        return std::unexpected(std::move(encoded.error()));
    return ds.write(uuid);
}

UpdateWorldPropertiesPacket::UpdateWorldPropertiesPacket() = default;

UpdateWorldPropertiesPacket::UpdateWorldPropertiesPacket(JsonObject const& updatedProperties)
    : updatedProperties(updatedProperties) {}

std::expected<void, StarException> UpdateWorldPropertiesPacket::read(DataStream& ds) {
    return ds.read_map_container(updatedProperties);
}

std::expected<void, StarException> UpdateWorldPropertiesPacket::write(DataStream& ds) const {
    return ds.write_map_container(updatedProperties);
}

std::expected<void, StarException> UpdateWorldPropertiesPacket::read_json(Json const& json) {
    {
        auto result = json.get<JsonObject>("updatedProperties");
        if (!result)
            return std::unexpected(std::move(result.error()));
        updatedProperties = std::move(*result);
    }
    return {};
}

std::expected<Json, StarException> UpdateWorldPropertiesPacket::write_json() const {
    return JsonObject{
        {"updatedProperties", updatedProperties},
    };
}

UpdateTileProtectionPacket::UpdateTileProtectionPacket() = default;

UpdateTileProtectionPacket::UpdateTileProtectionPacket(DungeonId dungeonId, bool isProtected)
    : dungeonId(dungeonId),
      isProtected(isProtected) {}

std::expected<void, StarException> UpdateTileProtectionPacket::read(DataStream& ds) {
    return read_packet_fields(ds, dungeonId, isProtected);
}

std::expected<void, StarException> UpdateTileProtectionPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, dungeonId, isProtected);
}

std::expected<void, StarException> UpdateTileProtectionPacket::read_json(Json const& json) {
    return PROTECTION_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> UpdateTileProtectionPacket::write_json() const {
    return PROTECTION_SCHEMA.encode(*this);
}

SetDungeonGravityPacket::SetDungeonGravityPacket() = default;

SetDungeonGravityPacket::SetDungeonGravityPacket(DungeonId dungeonId, std::optional<float> gravity)
    : dungeonId(std::move(dungeonId)),
      gravity(std::move(gravity)) {}

std::expected<void, StarException> SetDungeonGravityPacket::read(DataStream& ds) {
    return read_packet_fields(ds, dungeonId, gravity);
}

std::expected<void, StarException> SetDungeonGravityPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, dungeonId, gravity);
}

std::expected<void, StarException> SetDungeonGravityPacket::read_json(Json const& json) {
    return GRAVITY_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> SetDungeonGravityPacket::write_json() const {
    return GRAVITY_SCHEMA.encode(*this);
}

SetDungeonBreathablePacket::SetDungeonBreathablePacket() = default;

SetDungeonBreathablePacket::SetDungeonBreathablePacket(DungeonId dungeonId,
                                                       std::optional<bool> breathable)
    : dungeonId(std::move(dungeonId)),
      breathable(std::move(breathable)) {}

std::expected<void, StarException> SetDungeonBreathablePacket::read(DataStream& ds) {
    return read_packet_fields(ds, dungeonId, breathable);
}

std::expected<void, StarException> SetDungeonBreathablePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, dungeonId, breathable);
}

std::expected<void, StarException> SetDungeonBreathablePacket::read_json(Json const& json) {
    return BREATHABLE_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> SetDungeonBreathablePacket::write_json() const {
    return BREATHABLE_SCHEMA.encode(*this);
}

SetPlayerStartPacket::SetPlayerStartPacket() = default;

SetPlayerStartPacket::SetPlayerStartPacket(Vec2F playerStart, bool respawnInWorld)
    : playerStart(playerStart),
      respawnInWorld(respawnInWorld) {}

std::expected<void, StarException> SetPlayerStartPacket::read(DataStream& ds) {
    return read_packet_fields(ds, playerStart, respawnInWorld);
}

std::expected<void, StarException> SetPlayerStartPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, playerStart, respawnInWorld);
}

std::expected<void, StarException> SetPlayerStartPacket::read_json(Json const& json) {
    auto startData = json.get("playerStart");
    if (!startData)
        return std::unexpected(std::move(startData.error()));
    auto start = startData->as<Vec2F>();
    if (!start)
        return std::unexpected(std::move(start.error()));
    playerStart = *start;
    {
        auto result = json.get<bool>("respawnInWorld");
        if (!result)
            return std::unexpected(std::move(result.error()));
        respawnInWorld = std::move(*result);
    }
    return {};
}

std::expected<Json, StarException> SetPlayerStartPacket::write_json() const {
    return JsonObject{{"playerStart", json_from_vec2f(playerStart)},
                      {"respawnInWorld", respawnInWorld}};
}

FindUniqueEntityResponsePacket::FindUniqueEntityResponsePacket() = default;

FindUniqueEntityResponsePacket::FindUniqueEntityResponsePacket(String uniqueEntityId,
                                                               std::optional<Vec2F> entityPosition)
    : uniqueEntityId(std::move(uniqueEntityId)),
      entityPosition(std::move(entityPosition)) {}

std::expected<void, StarException> FindUniqueEntityResponsePacket::read(DataStream& ds) {
    return read_packet_fields(ds, uniqueEntityId, entityPosition);
}

std::expected<void, StarException> FindUniqueEntityResponsePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, uniqueEntityId, entityPosition);
}

PongPacket::PongPacket() = default;
PongPacket::PongPacket(std::int64_t time) : time(time) {}

std::expected<void, StarException> PongPacket::read(DataStream& ds) {
    if (ds.stream_compatibility_version() == LEGACY_VERSION) {
        // Packets can't be empty, read the trash data
        if (auto result = ds.read<bool>(); !result)
            return std::unexpected(std::move(result.error()));
        time = 0;
    } else {
        if (auto result = ds.read_vlq_i(time); !result)
            return std::unexpected(std::move(result.error()));
    }

    return {};
}

std::expected<void, StarException> PongPacket::write(DataStream& ds) const {
    if (ds.stream_compatibility_version() == LEGACY_VERSION) {
        // Packets can't be empty, write some trash data
        if (auto result = ds.write<bool>(false); !result)
            return std::unexpected(std::move(result.error()));
    } else {
        if (auto result = ds.write_vlq_i(time); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

namespace {
constexpr double LEGACY_STEPS_PER_SECOND = 60.0;
}

StepUpdatePacket::StepUpdatePacket(double remoteTime) : remoteTime(remoteTime) {}

std::expected<void, StarException> StepUpdatePacket::read(DataStream& ds) {
    if (ds.stream_compatibility_version() == LEGACY_VERSION) {
        auto steps = ds.read_vlq_u();
        if (!steps)
            return std::unexpected(std::move(steps.error()));
        remoteTime = static_cast<double>(*steps) / LEGACY_STEPS_PER_SECOND;
    } else {
        auto seconds = ds.read<double>();
        if (!seconds)
            return std::unexpected(std::move(seconds.error()));
        if (!is_finite(*seconds))
            return std::unexpected(StarPacketException("StepUpdate time must be finite"));
        remoteTime = *seconds;
    }
    return {};
}

std::expected<void, StarException> StepUpdatePacket::write(DataStream& ds) const {
    if (!is_finite(remoteTime))
        return std::unexpected(StarPacketException("StepUpdate time must be finite"));
    if (ds.stream_compatibility_version() != LEGACY_VERSION)
        return ds.write(remoteTime);

    // This binary64 boundary scales to 2^64, while its predecessor scales
    // to 2^64 - 4096. Check before multiplication and the unsigned cast.
    if (remoteTime < 0.0 || remoteTime >= 0x1p64 / LEGACY_STEPS_PER_SECOND)
        return std::unexpected(
            StarPacketException("StepUpdate time is outside the legacy step range"));
    return ds.vuwrite(static_cast<std::uint64_t>(std::round(remoteTime * LEGACY_STEPS_PER_SECOND)));
}

SystemWorldStartPacket::SystemWorldStartPacket()
    : clientShip(unfilled_packet_uuid(), SystemLocation()) {}

SystemWorldStartPacket::SystemWorldStartPacket(Vec3I location, List<ByteArray> objectStores,
                                               List<ByteArray> shipStores,
                                               std::pair<Uuid, SystemLocation> clientShip)
    : location(std::move(location)),
      objectStores(std::move(objectStores)),
      shipStores(std::move(shipStores)),
      clientShip(std::move(clientShip)) {}

std::expected<void, StarException> SystemWorldStartPacket::read(DataStream& ds) {
    return read_packet_fields(ds, location, objectStores, shipStores, clientShip);
}

std::expected<void, StarException> SystemWorldStartPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, location, objectStores, shipStores, clientShip);
}

SystemWorldUpdatePacket::SystemWorldUpdatePacket() = default;

SystemWorldUpdatePacket::SystemWorldUpdatePacket(HashMap<Uuid, ByteArray> objectUpdates,
                                                 HashMap<Uuid, ByteArray> shipUpdates)
    : objectUpdates(std::move(objectUpdates)),
      shipUpdates(std::move(shipUpdates)) {}

std::expected<void, StarException> SystemWorldUpdatePacket::read(DataStream& ds) {
    return read_packet_fields(ds, objectUpdates, shipUpdates);
}

std::expected<void, StarException> SystemWorldUpdatePacket::write(DataStream& ds) const {
    return write_packet_fields(ds, objectUpdates, shipUpdates);
}

SystemObjectCreatePacket::SystemObjectCreatePacket() = default;

SystemObjectCreatePacket::SystemObjectCreatePacket(ByteArray objectStore)
    : objectStore(std::move(objectStore)) {}

std::expected<void, StarException> SystemObjectCreatePacket::read(DataStream& ds) {
    return ds.read(objectStore);
}

std::expected<void, StarException> SystemObjectCreatePacket::write(DataStream& ds) const {
    return ds.write(objectStore);
}

SystemObjectDestroyPacket::SystemObjectDestroyPacket() : objectUuid(unfilled_packet_uuid()) {}

SystemObjectDestroyPacket::SystemObjectDestroyPacket(Uuid objectUuid)
    : objectUuid(std::move(objectUuid)) {}

std::expected<void, StarException> SystemObjectDestroyPacket::read(DataStream& ds) {
    return ds.read(objectUuid);
}

std::expected<void, StarException> SystemObjectDestroyPacket::write(DataStream& ds) const {
    return ds.write(objectUuid);
}

SystemShipCreatePacket::SystemShipCreatePacket() = default;

SystemShipCreatePacket::SystemShipCreatePacket(ByteArray shipStore)
    : shipStore(std::move(shipStore)) {}

std::expected<void, StarException> SystemShipCreatePacket::read(DataStream& ds) {
    return ds.read(shipStore);
}

std::expected<void, StarException> SystemShipCreatePacket::write(DataStream& ds) const {
    return ds.write(shipStore);
}

SystemShipDestroyPacket::SystemShipDestroyPacket() : shipUuid(unfilled_packet_uuid()) {}

SystemShipDestroyPacket::SystemShipDestroyPacket(Uuid shipUuid) : shipUuid(std::move(shipUuid)) {}

std::expected<void, StarException> SystemShipDestroyPacket::read(DataStream& ds) {
    return ds.read(shipUuid);
}

std::expected<void, StarException> SystemShipDestroyPacket::write(DataStream& ds) const {
    return ds.write(shipUuid);
}

SystemObjectSpawnPacket::SystemObjectSpawnPacket() : uuid(unfilled_packet_uuid()) {}

SystemObjectSpawnPacket::SystemObjectSpawnPacket(String typeName, Uuid uuid,
                                                 std::optional<Vec2F> position,
                                                 JsonObject parameters)
    : typeName(std::move(typeName)),
      uuid(std::move(uuid)),
      position(std::move(position)),
      parameters(std::move(parameters)) {}

std::expected<void, StarException> SystemObjectSpawnPacket::read(DataStream& ds) {
    return read_packet_fields(ds, typeName, uuid, position, parameters);
}

std::expected<void, StarException> SystemObjectSpawnPacket::write(DataStream& ds) const {
    return write_packet_fields(ds, typeName, uuid, position, parameters);
}

UpdateWorldTemplatePacket::UpdateWorldTemplatePacket() = default;

UpdateWorldTemplatePacket::UpdateWorldTemplatePacket(Json templateData)
    : templateData(std::move(templateData)) {}

std::expected<void, StarException> UpdateWorldTemplatePacket::read(DataStream& ds) {
    return ds.read(templateData);
}

std::expected<void, StarException> UpdateWorldTemplatePacket::write(DataStream& ds) const {
    return ds.write(templateData);
}

ClientCustomWorldRequest::ClientCustomWorldRequest() = default;

ClientCustomWorldRequest::ClientCustomWorldRequest(String name) : name(std::move(name)) {}

std::expected<void, StarException> ClientCustomWorldRequest::read(DataStream& ds) {
    return ds.read(name);
}

std::expected<void, StarException> ClientCustomWorldRequest::write(DataStream& ds) const {
    return ds.write(name);
}

ClientCustomWorldResponse::ClientCustomWorldResponse() = default;

ClientCustomWorldResponse::ClientCustomWorldResponse(String name, WorldChunks chunks)
    : name(std::move(name)),
      chunks(std::move(chunks)) {}

std::expected<void, StarException> ClientCustomWorldResponse::read(DataStream& ds) {
    return read_packet_fields(ds, name, chunks);
}

std::expected<void, StarException> ClientCustomWorldResponse::write(DataStream& ds) const {
    return write_packet_fields(ds, name, chunks);
}

ClientCustomWorldCreate::ClientCustomWorldCreate() = default;

ClientCustomWorldCreate::ClientCustomWorldCreate(String name, Json templateData)
    : name(std::move(name)),
      templateData(std::move(templateData)) {}

std::expected<void, StarException> ClientCustomWorldCreate::read(DataStream& ds) {
    return read_packet_fields(ds, name, templateData);
}

std::expected<void, StarException> ClientCustomWorldCreate::write(DataStream& ds) const {
    return write_packet_fields(ds, name, templateData);
}

ClientSubWorldPackets::ClientSubWorldPackets() = default;

ClientSubWorldPackets::ClientSubWorldPackets(ClientSubWorldId const& subWorldId,
                                             List<std::shared_ptr<Packet>> packets)
    : subWorldId(subWorldId),
      packets(std::move(packets)) {}

std::expected<void, StarException> ClientSubWorldPackets::read(DataStream& ds) {
    auto decodedId = ds.read<ClientSubWorldId>();
    if (!decodedId)
        return std::unexpected(std::move(decodedId.error()));
    auto count = ds.read<std::uint32_t>();
    if (!count)
        return std::unexpected(std::move(count.error()));
    List<std::shared_ptr<Packet>> decoded;
    if (auto buffered = as_ref<DataStreamExternalBuffer>(ds)) {
        auto available = buffered->get().remaining();
        if (!available)
            return std::unexpected(std::move(available.error()));
        // Every child has at least a type byte. Never allocate from count alone.
        if (*count > *available)
            return std::unexpected(
                StarPacketException("Subworld packet count exceeds remaining bytes"));
        decoded.reserve(
            std::min<std::size_t>(*count, *available / sizeof(std::shared_ptr<Packet>)));
    }
    for (std::uint32_t i = 0; i < *count; ++i) {
        auto packetType = ds.read<PacketType>();
        if (!packetType)
            return std::unexpected(std::move(packetType.error()));
        auto packet = create_packet(*packetType);
        if (!packet)
            return std::unexpected(std::move(packet.error()));
        if (auto result = (*packet)->read(ds); !result)
            return std::unexpected(std::move(result.error()));
        decoded.push_back(std::move(*packet));
    }
    subWorldId = *decodedId;
    packets = std::move(decoded);
    return {};
}

std::expected<void, StarException> ClientSubWorldPackets::write(DataStream& ds) const {
    if (!std::in_range<std::uint32_t>(packets.size()))
        return std::unexpected(StarPacketException("Subworld packet count exceeds wire range"));
    if (auto result = ds.write(subWorldId); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(static_cast<std::uint32_t>(packets.size())); !result)
        return std::unexpected(std::move(result.error()));
    for (auto const& packet : packets) {
        if (auto result = ds.write(packet->type()); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = packet->write(ds); !result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

ClientSubWorldRequest::ClientSubWorldRequest() = default;

ClientSubWorldRequest::ClientSubWorldRequest(ClientSubWorldId const& subWorldId, WorldId worldId)
    : subWorldId(subWorldId),
      worldId(std::move(worldId)) {}

std::expected<void, StarException> ClientSubWorldRequest::read(DataStream& ds) {
    return read_packet_fields(ds, subWorldId, worldId);
}

std::expected<void, StarException> ClientSubWorldRequest::write(DataStream& ds) const {
    return write_packet_fields(ds, subWorldId, worldId);
}

ClientSubWorldReject::ClientSubWorldReject() = default;

ClientSubWorldReject::ClientSubWorldReject(ClientSubWorldId const& subWorldId)
    : subWorldId(subWorldId) {}

std::expected<void, StarException> ClientSubWorldReject::read(DataStream& ds) {
    return ds.read(subWorldId);
}

std::expected<void, StarException> ClientSubWorldReject::write(DataStream& ds) const {
    return ds.write(subWorldId);
}

NotifyWorldLoad::NotifyWorldLoad() = default;

NotifyWorldLoad::NotifyWorldLoad(WorldId worldId) : worldId(std::move(worldId)) {}

std::expected<void, StarException> NotifyWorldLoad::read(DataStream& ds) {
    return ds.read(worldId);
}

std::expected<void, StarException> NotifyWorldLoad::write(DataStream& ds) const {
    return ds.write(worldId);
}

LogMapUpdate::LogMapUpdate() = default;

LogMapUpdate::LogMapUpdate(Map<String, String> map) : map(std::move(map)) {}

std::expected<void, StarException> LogMapUpdate::read(DataStream& ds) {
    return ds.read(map);
}

std::expected<void, StarException> LogMapUpdate::write(DataStream& ds) const {
    return ds.write(map);
}

UniverseMessage::UniverseMessage() : uuid(unfilled_packet_uuid()) {}

UniverseMessage::UniverseMessage(ConnectionId connection, String message, JsonArray args, Uuid uuid,
                                 ConnectionId fromConnection)
    : connection(connection),
      message(std::move(message)),
      args(std::move(args)),
      uuid(uuid),
      fromConnection(fromConnection) {}

std::expected<void, StarException> UniverseMessage::read(DataStream& ds) {
    return read_packet_fields(ds, connection, message, args, uuid, fromConnection);
}

std::expected<void, StarException> UniverseMessage::write(DataStream& ds) const {
    return write_packet_fields(ds, connection, message, args, uuid, fromConnection);
}

std::expected<void, StarException> UniverseMessage::read_json(Json const& json) {
    return UNIVERSE_MESSAGE_SCHEMA.read_into(json, *this);
}

std::expected<Json, StarException> UniverseMessage::write_json() const {
    return UNIVERSE_MESSAGE_SCHEMA.encode(*this);
}

UniverseMessageResponse::UniverseMessageResponse()
    : response(std::unexpected(String{})),
      uuid(unfilled_packet_uuid()) {}

UniverseMessageResponse::UniverseMessageResponse(std::expected<Json, String> response, Uuid uuid)
    : response(std::move(response)),
      uuid(uuid) {}

std::expected<void, StarException> UniverseMessageResponse::read(DataStream& ds) {
    if (auto decoded = read_message_response(ds, response); !decoded)
        return std::unexpected(std::move(decoded.error()));
    return ds.read(uuid);
}

std::expected<void, StarException> UniverseMessageResponse::write(DataStream& ds) const {
    if (auto encoded = write_message_response(ds, response); !encoded)
        return std::unexpected(std::move(encoded.error()));
    return ds.write(uuid);
}

WorldPermissionsUpdate::WorldPermissionsUpdate(WorldPermissionType permission, bool hasPermission)
    : permission(permission),
      hasPermission(hasPermission) {}

std::expected<void, StarException> WorldPermissionsUpdate::read(DataStream& ds) {
    if (ds.stream_compatibility_version() < 20)
        return std::unexpected(StarPacketException("WorldPermissionsUpdate requires protocol 20"));
    WorldPermissionType decoded;
    std::uint8_t granted;
    if (auto result = read_packet_fields(ds, decoded, granted); !result)
        return result;
    if (decoded > WorldPermissionType::Interact || granted > 1)
        return std::unexpected(StarPacketException("Invalid WorldPermissionsUpdate payload"));
    permission = decoded;
    hasPermission = granted != 0;
    return {};
}

std::expected<void, StarException> WorldPermissionsUpdate::write(DataStream& ds) const {
    if (ds.stream_compatibility_version() < 20)
        return std::unexpected(StarPacketException("WorldPermissionsUpdate requires protocol 20"));
    if (permission > WorldPermissionType::Interact)
        return std::unexpected(StarPacketException("Invalid WorldPermissionsUpdate permission"));
    return write_packet_fields(ds, permission, hasPermission);
}

}  // namespace Star
