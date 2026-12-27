module;
import star.xx_hash;
import star.json;
import star.id_map;
import star.data_stream;
import star.list;
import star.bi_map;
import star.multi_array;
import star.game_types;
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
import star.type_identity;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;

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

import star.byte_array;
namespace Star {

struct StarPacketExceptionTag {
    static constexpr std::string_view name() {
        return "StarPacketException";
    }
};
using StarPacketException = StarError<StarPacketExceptionTag, IOException>;

extern VersionNumber const STAR_PROTOCOL_VERSION;

// Packet types sent between the client and server over a NetSocket.  Does not
// correspond to actual packets, simply logical portions of NetSocket data.
enum class PacketType : std::uint8_t {
    // Packets used as part of the initial handshake
    ProtocolRequest,
    ProtocolResponse,

    // Packets sent universe server -> universe client
    ServerDisconnect,
    ConnectSuccess,
    ConnectFailure,
    HandshakeChallenge,
    ChatReceive,
    UniverseTimeUpdate,
    CelestialResponse,
    PlayerWarpResult,
    PlanetTypeUpdate,
    Pause,
    ServerInfo,

    // Packets sent universe client -> universe server
    ClientConnect,
    ClientDisconnectRequest,
    HandshakeResponse,
    PlayerWarp,
    FlyShip,
    ChatSend,
    CelestialRequest,

    // Packets sent bidirectionally between the universe client and the universe
    // server
    ClientContextUpdate,

    // Packets sent world server -> world client
    WorldStart,
    WorldStop,
    WorldLayoutUpdate,
    WorldParametersUpdate,
    CentralStructureUpdate,
    TileArrayUpdate,
    TileUpdate,
    TileLiquidUpdate,
    TileDamageUpdate,
    TileModificationFailure,
    GiveItem,
    EnvironmentUpdate,
    UpdateTileProtection,
    SetDungeonGravity,
    SetDungeonBreathable,
    SetPlayerStart,
    FindUniqueEntityResponse,
    Pong,

    // Packets sent world client -> world server
    ModifyTileList,
    DamageTileGroup,
    CollectLiquid,
    RequestDrop,
    SpawnEntity,
    ConnectWire,
    DisconnectAllWires,
    WorldClientStateUpdate,
    FindUniqueEntity,
    WorldStartAcknowledge,
    Ping,

    // Packets sent bidirectionally between world client and world server
    EntityCreate,
    EntityUpdateSet,
    EntityDestroy,
    EntityInteract,
    EntityInteractResult,
    HitRequest,
    DamageRequest,
    DamageNotification,
    EntityMessage,
    EntityMessageResponse,
    UpdateWorldProperties,
    StepUpdate,

    // Packets sent system server -> system client
    SystemWorldStart,
    SystemWorldUpdate,
    SystemObjectCreate,
    SystemObjectDestroy,
    SystemShipCreate,
    SystemShipDestroy,

    // Packets sent system client -> system server
    SystemObjectSpawn,

    // Asterbound extension packets
    ReplaceTileList,
    UpdateWorldTemplate,

    ClientCustomWorldRequest,
    ClientCustomWorldResponse,
    ClientCustomWorldCreate,

    ClientSubWorldPackets,
    ClientSubWorldRequest,
    ClientSubWorldReject,
    NotifyWorldLoad,

    LogMapUpdate,

    UniverseMessage,
    UniverseMessageResponse,
    WorldPermissionsUpdate
};
[[nodiscard]] std::expected<std::string_view, StarException> packet_type_name(PacketType type);
[[nodiscard]] std::expected<PacketType, StarException> packet_type_from_name(StringView name);

enum class NetCompressionMode : std::uint8_t { None, Zstd };
inline constexpr auto NET_COMPRESSION_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<NetCompressionMode, std::string_view>>({
        {NetCompressionMode::None, "None"},
        {NetCompressionMode::Zstd, "Zstd"},
    }));

enum class PacketCompressionMode : std::uint8_t { Disabled, Automatic, Enabled };

struct Packet {
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<Packet>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<Packet>();
    }

    virtual ~Packet();

    virtual PacketType type() const = 0;

    [[nodiscard]] virtual std::expected<void, StarException> read(DataStream& ds);
    [[nodiscard]] virtual std::expected<void, StarException> write(DataStream& ds) const;

    [[nodiscard]] virtual std::expected<void, StarException> read_json(Json const& json);
    [[nodiscard]] virtual std::expected<Json, StarException> write_json() const;

    PacketCompressionMode compression_mode() const;
    void set_compression_mode(PacketCompressionMode compressionMode);

    PacketCompressionMode compressionModeSetting = PacketCompressionMode::Automatic;
};

// Stages a packet for wire decoding; identity fields are initially unfilled.
[[nodiscard]] std::expected<std::shared_ptr<Packet>, StarException> create_packet(PacketType type);
// Constructs a raw outgoing packet, generating identity fields before JSON load.
[[nodiscard]] std::expected<std::shared_ptr<Packet>, StarException>
create_packet(RandomService& random, PacketType type, std::optional<Json> const& args);

template <PacketType packetTypeValue>
struct PacketBase : public Packet {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<PacketBase<packetTypeValue>, Packet>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<PacketBase<packetTypeValue>>();
    }

    static PacketType const PACKET_TYPE = packetTypeValue;

    PacketType type() const override {
        return PACKET_TYPE;
    }
};

// The concrete CRTP argument is incomplete until its class body is defined.
template <typename T>
concept packet_class = std::is_class_v<T>;

// Share the concrete query implementation without adding another queryable
// layer between the concrete type, its wire-typed PacketBase, and Packet.
template <packet_class Derived, PacketType packetTypeValue>
struct TypedPacket : PacketBase<packetTypeValue> {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<Derived, PacketBase<packetTypeValue>>(static_cast<Derived const&>(*this),
                                                            query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<Derived>();
    }
protected:
    TypedPacket() = default;
};

struct ProtocolRequestPacket : TypedPacket<ProtocolRequestPacket, PacketType::ProtocolRequest> {
    ProtocolRequestPacket();
    ProtocolRequestPacket(VersionNumber requestProtocolVersion);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    VersionNumber requestProtocolVersion;
};

struct ProtocolResponsePacket : TypedPacket<ProtocolResponsePacket, PacketType::ProtocolResponse> {
    ProtocolResponsePacket();
    ProtocolResponsePacket(bool allowed, Json info = {});

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    bool allowed;
    Json info;
};

struct ServerDisconnectPacket : TypedPacket<ServerDisconnectPacket, PacketType::ServerDisconnect> {
    ServerDisconnectPacket();
    ServerDisconnectPacket(String reason);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String reason;
};

struct ConnectSuccessPacket : TypedPacket<ConnectSuccessPacket, PacketType::ConnectSuccess> {
    ConnectSuccessPacket();
    ConnectSuccessPacket(ConnectionId clientId, Uuid serverUuid,
                         CelestialBaseInformation celestialInformation);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ConnectionId clientId;
    Uuid serverUuid;
    CelestialBaseInformation celestialInformation;
};

struct ConnectFailurePacket : TypedPacket<ConnectFailurePacket, PacketType::ConnectFailure> {
    ConnectFailurePacket();
    ConnectFailurePacket(String reason);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String reason;
};

struct HandshakeChallengePacket
    : TypedPacket<HandshakeChallengePacket, PacketType::HandshakeChallenge> {
    HandshakeChallengePacket();
    HandshakeChallengePacket(ByteArray const& passwordSalt);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray passwordSalt;
};

struct ChatReceivePacket : TypedPacket<ChatReceivePacket, PacketType::ChatReceive> {
    ChatReceivePacket();
    ChatReceivePacket(ChatReceivedMessage receivedMessage);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    ChatReceivedMessage receivedMessage;
};

struct UniverseTimeUpdatePacket
    : TypedPacket<UniverseTimeUpdatePacket, PacketType::UniverseTimeUpdate> {
    UniverseTimeUpdatePacket();
    UniverseTimeUpdatePacket(double universeTime);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    double universeTime;
    float timescale;
};

struct CelestialResponsePacket
    : TypedPacket<CelestialResponsePacket, PacketType::CelestialResponse> {
    CelestialResponsePacket();
    CelestialResponsePacket(List<CelestialResponse> responses);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    List<CelestialResponse> responses;
};

struct PlayerWarpResultPacket : TypedPacket<PlayerWarpResultPacket, PacketType::PlayerWarpResult> {
    PlayerWarpResultPacket();
    PlayerWarpResultPacket(bool success, WarpAction warpAction, bool warpActionInvalid);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    bool success;
    WarpAction warpAction;
    bool warpActionInvalid;
};

struct PlanetTypeUpdatePacket : TypedPacket<PlanetTypeUpdatePacket, PacketType::PlanetTypeUpdate> {
    PlanetTypeUpdatePacket();
    PlanetTypeUpdatePacket(CelestialCoordinate coordinate);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    CelestialCoordinate coordinate;
};

struct PausePacket : TypedPacket<PausePacket, PacketType::Pause> {
    PausePacket();
    PausePacket(bool pause, float timescale = 1.0f);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    bool pause = false;
    float timescale = 1.0f;
};

struct ServerInfoPacket : TypedPacket<ServerInfoPacket, PacketType::ServerInfo> {
    ServerInfoPacket();
    ServerInfoPacket(std::uint16_t players, std::uint16_t maxPlayers);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    std::uint16_t players;
    std::uint16_t maxPlayers;
};

struct ClientConnectPacket : TypedPacket<ClientConnectPacket, PacketType::ClientConnect> {
    ClientConnectPacket();
    ClientConnectPacket(ByteArray assetsDigest, bool allowAssetsMismatch, Uuid playerUuid,
                        String playerName, String shipSpecies, WorldChunks shipChunks,
                        ShipUpgrades shipUpgrades, bool introComplete, String account,
                        Json info = {});

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray assetsDigest;
    bool allowAssetsMismatch;
    Uuid playerUuid;
    String playerName;
    String shipSpecies;
    WorldChunks shipChunks;
    ShipUpgrades shipUpgrades;
    bool introComplete;
    String account;
    Json info;
};

struct ClientDisconnectRequestPacket
    : TypedPacket<ClientDisconnectRequestPacket, PacketType::ClientDisconnectRequest> {
    ClientDisconnectRequestPacket();

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;
};

struct HandshakeResponsePacket
    : TypedPacket<HandshakeResponsePacket, PacketType::HandshakeResponse> {
    [[nodiscard]] static ByteArray password_digest(String const& password, String const& account,
                                                   ByteArray const& salt);

    HandshakeResponsePacket();
    HandshakeResponsePacket(ByteArray const& passHash);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray passHash;
};

struct PlayerWarpPacket : TypedPacket<PlayerWarpPacket, PacketType::PlayerWarp> {
    PlayerWarpPacket();
    PlayerWarpPacket(WarpAction action, bool deploy);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    WarpAction action;
    bool deploy;
};

struct FlyShipPacket : TypedPacket<FlyShipPacket, PacketType::FlyShip> {
    FlyShipPacket();
    FlyShipPacket(Vec3I system, SystemLocation location, Json settings = {});

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec3I system;
    SystemLocation location;
    Json settings;
};

struct ChatSendPacket : TypedPacket<ChatSendPacket, PacketType::ChatSend> {
    ChatSendPacket();
    ChatSendPacket(String text, ChatSendMode sendMode);
    ChatSendPacket(String text, ChatSendMode sendMode, JsonObject data);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String text;
    ChatSendMode sendMode;
    JsonObject data;
};

struct CelestialRequestPacket : TypedPacket<CelestialRequestPacket, PacketType::CelestialRequest> {
    CelestialRequestPacket();
    CelestialRequestPacket(List<CelestialRequest> requests);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    List<CelestialRequest> requests;
};

struct ClientContextUpdatePacket
    : TypedPacket<ClientContextUpdatePacket, PacketType::ClientContextUpdate> {
    ClientContextUpdatePacket();
    ClientContextUpdatePacket(ByteArray updateData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray updateData;
};

struct LegacyWorldEntry {
    ByteArray first;
    std::size_t largestUpdate = 0;
    // Absent for a single WorldStart. Otherwise pull one UpdateWorldProperties
    // payload per call, stopping when the returned final flag is true.
    std::function<std::expected<std::pair<ByteArray, bool>, StarException>()> next;
};

// Sent when a client should initialize themselves on a new world
struct WorldStartPacket : TypedPacket<WorldStartPacket, PacketType::WorldStart> {
    WorldStartPacket();

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<LegacyWorldEntry, StarException>
    legacy_entry(NetCompatibilityRules rules, std::size_t chunkBytes, std::size_t frameLimit) const;

    Json templateData;
    ByteArray skyData;
    ByteArray weatherData;
    Vec2F playerStart;
    Vec2F playerRespawn;
    bool respawnInWorld;
    HashMap<DungeonId, float> dungeonIdGravity;
    HashMap<DungeonId, bool> dungeonIdBreathable;
    StableHashSet<DungeonId> protectedDungeonIds;
    Json worldProperties;
    // Server-side identity for per-connection property snapshots, not a wire field.
    String propertyWorld;
    ConnectionId clientId;
    bool localInterpolationMode;
    WorldPermissions permissions;
};

// Sent when a client is leaving a world
struct WorldStopPacket : TypedPacket<WorldStopPacket, PacketType::WorldStop> {
    WorldStopPacket();
    WorldStopPacket(String const& reason);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String reason;
};

// Sent when the region data for the client's current world changes
struct WorldLayoutUpdatePacket
    : TypedPacket<WorldLayoutUpdatePacket, PacketType::WorldLayoutUpdate> {
    WorldLayoutUpdatePacket();
    WorldLayoutUpdatePacket(Json const& layoutData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Json layoutData;
};

// Sent when the environment status effect list for the client's current world changes
struct WorldParametersUpdatePacket
    : TypedPacket<WorldParametersUpdatePacket, PacketType::WorldParametersUpdate> {
    WorldParametersUpdatePacket();
    WorldParametersUpdatePacket(ByteArray parametersData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray parametersData;
};

struct CentralStructureUpdatePacket
    : TypedPacket<CentralStructureUpdatePacket, PacketType::CentralStructureUpdate> {
    CentralStructureUpdatePacket();
    CentralStructureUpdatePacket(Json structureData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Json structureData;
};

struct TileArrayUpdatePacket : TypedPacket<TileArrayUpdatePacket, PacketType::TileArrayUpdate> {
    using TileArray = MultiArray<NetTile, 2>;

    TileArrayUpdatePacket();

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec2I min;
    TileArray array;
};

struct TileUpdatePacket : TypedPacket<TileUpdatePacket, PacketType::TileUpdate> {
    TileUpdatePacket() {}
    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec2I position;
    NetTile tile;
};

struct TileLiquidUpdatePacket : TypedPacket<TileLiquidUpdatePacket, PacketType::TileLiquidUpdate> {
    TileLiquidUpdatePacket();
    TileLiquidUpdatePacket(Vec2I const& position, LiquidNetUpdate liquidUpdate);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec2I position;
    LiquidNetUpdate liquidUpdate;
};

struct TileDamageUpdatePacket : TypedPacket<TileDamageUpdatePacket, PacketType::TileDamageUpdate> {
    TileDamageUpdatePacket();
    TileDamageUpdatePacket(Vec2I const& position, TileLayer layer,
                           TileDamageStatus const& tileDamage);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec2I position;
    TileLayer layer;

    TileDamageStatus tileDamage;
};

struct TileModificationFailurePacket
    : TypedPacket<TileModificationFailurePacket, PacketType::TileModificationFailure> {
    TileModificationFailurePacket();
    TileModificationFailurePacket(TileModificationList modifications);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    TileModificationList modifications;
};

struct GiveItemPacket : TypedPacket<GiveItemPacket, PacketType::GiveItem> {
    GiveItemPacket();
    GiveItemPacket(ItemDescriptor const& item);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    ItemDescriptor item;
};

struct EnvironmentUpdatePacket
    : TypedPacket<EnvironmentUpdatePacket, PacketType::EnvironmentUpdate> {
    EnvironmentUpdatePacket();
    EnvironmentUpdatePacket(ByteArray skyDelta, ByteArray weatherDelta);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray skyDelta;
    ByteArray weatherDelta;
};

struct UpdateTileProtectionPacket
    : TypedPacket<UpdateTileProtectionPacket, PacketType::UpdateTileProtection> {
    UpdateTileProtectionPacket();
    UpdateTileProtectionPacket(DungeonId dungeonId, bool isProtected);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    DungeonId dungeonId;
    bool isProtected;
};

struct SetDungeonGravityPacket
    : TypedPacket<SetDungeonGravityPacket, PacketType::SetDungeonGravity> {
    SetDungeonGravityPacket();
    SetDungeonGravityPacket(DungeonId dungeonId, std::optional<float> gravity);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    DungeonId dungeonId;
    std::optional<float> gravity;
};

struct SetDungeonBreathablePacket
    : TypedPacket<SetDungeonBreathablePacket, PacketType::SetDungeonBreathable> {
    SetDungeonBreathablePacket();
    SetDungeonBreathablePacket(DungeonId dungeonId, std::optional<bool> breathable);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    DungeonId dungeonId;
    std::optional<bool> breathable;
};

struct SetPlayerStartPacket : TypedPacket<SetPlayerStartPacket, PacketType::SetPlayerStart> {
    SetPlayerStartPacket();
    SetPlayerStartPacket(Vec2F playerStart, bool respawnInWorld);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    Vec2F playerStart;
    bool respawnInWorld;
};

struct FindUniqueEntityResponsePacket
    : TypedPacket<FindUniqueEntityResponsePacket, PacketType::FindUniqueEntityResponse> {
    FindUniqueEntityResponsePacket();
    FindUniqueEntityResponsePacket(String uniqueEntityId, std::optional<Vec2F> entityPosition);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String uniqueEntityId;
    std::optional<Vec2F> entityPosition;
};

struct PongPacket : TypedPacket<PongPacket, PacketType::Pong> {
    PongPacket();
    PongPacket(std::int64_t time);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    std::int64_t time = 0;
};

struct ModifyTileListPacket : TypedPacket<ModifyTileListPacket, PacketType::ModifyTileList> {
    ModifyTileListPacket();
    ModifyTileListPacket(TileModificationList modifications, bool allowEntityOverlap);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    TileModificationList modifications;
    bool allowEntityOverlap;
};

struct ReplaceTileListPacket : TypedPacket<ReplaceTileListPacket, PacketType::ReplaceTileList> {
    ReplaceTileListPacket();
    ReplaceTileListPacket(TileModificationList modifications, TileDamage tileDamage,
                          bool applyDamage);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    TileModificationList modifications;
    TileDamage tileDamage;
    bool applyDamage;
};

struct DamageTileGroupPacket : TypedPacket<DamageTileGroupPacket, PacketType::DamageTileGroup> {
    DamageTileGroupPacket();
    DamageTileGroupPacket(List<Vec2I> tilePositions, TileLayer layer, Vec2F sourcePosition,
                          TileDamage tileDamage, std::optional<EntityId> sourceEntity);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    List<Vec2I> tilePositions;
    TileLayer layer;
    Vec2F sourcePosition;
    TileDamage tileDamage;
    std::optional<EntityId> sourceEntity;
};

struct CollectLiquidPacket : TypedPacket<CollectLiquidPacket, PacketType::CollectLiquid> {
    CollectLiquidPacket();
    CollectLiquidPacket(List<Vec2I> tilePositions, LiquidId liquidId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    List<Vec2I> tilePositions;
    LiquidId liquidId;
};

struct RequestDropPacket : TypedPacket<RequestDropPacket, PacketType::RequestDrop> {
    RequestDropPacket();
    RequestDropPacket(EntityId dropEntityId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    EntityId dropEntityId;
};

struct SpawnEntityPacket : TypedPacket<SpawnEntityPacket, PacketType::SpawnEntity> {
    SpawnEntityPacket();
    SpawnEntityPacket(EntityType entityType, ByteArray storeData, ByteArray firstNetState);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    EntityType entityType;
    ByteArray storeData;
    ByteArray firstNetState;
};

struct ConnectWirePacket : TypedPacket<ConnectWirePacket, PacketType::ConnectWire> {
    ConnectWirePacket();
    ConnectWirePacket(WireConnection outputConnection, WireConnection inputConnection);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    WireConnection outputConnection;
    WireConnection inputConnection;
};

struct DisconnectAllWiresPacket
    : TypedPacket<DisconnectAllWiresPacket, PacketType::DisconnectAllWires> {
    DisconnectAllWiresPacket();
    DisconnectAllWiresPacket(Vec2I entityPosition, WireNode wireNode);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec2I entityPosition;
    WireNode wireNode;
};

struct WorldClientStateUpdatePacket
    : TypedPacket<WorldClientStateUpdatePacket, PacketType::WorldClientStateUpdate> {
    WorldClientStateUpdatePacket();
    WorldClientStateUpdatePacket(ByteArray worldClientStateDelta);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray worldClientStateDelta;
};

struct FindUniqueEntityPacket : TypedPacket<FindUniqueEntityPacket, PacketType::FindUniqueEntity> {
    FindUniqueEntityPacket();
    FindUniqueEntityPacket(String uniqueEntityId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String uniqueEntityId;
};

struct WorldStartAcknowledgePacket
    : TypedPacket<WorldStartAcknowledgePacket, PacketType::WorldStartAcknowledge> {
    WorldStartAcknowledgePacket();

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;
};

struct PingPacket : TypedPacket<PingPacket, PacketType::Ping> {
    PingPacket();
    PingPacket(std::int64_t time);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    std::int64_t time = 0;
};

struct EntityCreatePacket : TypedPacket<EntityCreatePacket, PacketType::EntityCreate> {
    EntityCreatePacket();
    EntityCreatePacket(EntityType entityType, ByteArray storeData, ByteArray firstNetState,
                       EntityId entityId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    EntityType entityType;
    ByteArray storeData;
    ByteArray firstNetState;
    EntityId entityId;
};

class SimulationBatches;

// All entity deltas will be sent at the same time for the same connection
// where they are master, any entities whose master is from that connection can
// be assumed to have produced a blank delta.
struct EntityUpdateSetPacket : TypedPacket<EntityUpdateSetPacket, PacketType::EntityUpdateSet> {
    EntityUpdateSetPacket();
    EntityUpdateSetPacket(ConnectionId forConnection);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    // Freeze the wire image after assembling deltas, before publishing this packet.
    // A producer reusing the packet must prepare it again after editing the fields.
    void prepare_snapshot(SimulationBatches const& batches);
    std::shared_ptr<ByteArray const> const& wire_snapshot() const& noexcept {
        return snapshot_;
    }

    ConnectionId forConnection;
    HashMap<EntityId, ByteArray> deltas;
private:
    std::shared_ptr<ByteArray const> snapshot_;
};

struct EntityDestroyPacket : TypedPacket<EntityDestroyPacket, PacketType::EntityDestroy> {
    EntityDestroyPacket();
    EntityDestroyPacket(EntityId entityId, ByteArray finalNetState, bool death);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    EntityId entityId;
    ByteArray finalNetState;
    // If true, the entity removal is due to death rather simply for example
    // going out of range of the entity monitoring window.
    bool death;
};

struct EntityInteractPacket : TypedPacket<EntityInteractPacket, PacketType::EntityInteract> {
    EntityInteractPacket() = default;
    EntityInteractPacket(InteractRequest interactRequest, Uuid requestId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    InteractRequest interactRequest;
    Uuid requestId = Uuid::nil();
};

struct EntityInteractResultPacket
    : TypedPacket<EntityInteractResultPacket, PacketType::EntityInteractResult> {
    EntityInteractResultPacket() = default;
    EntityInteractResultPacket(InteractAction action, Uuid requestId, EntityId sourceEntityId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    InteractAction action;
    Uuid requestId = Uuid::nil();
    EntityId sourceEntityId = NULL_ENTITY_ID;
};

struct HitRequestPacket : TypedPacket<HitRequestPacket, PacketType::HitRequest> {
    HitRequestPacket();
    HitRequestPacket(RemoteHitRequest remoteHitRequest);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    RemoteHitRequest remoteHitRequest;
};

struct DamageRequestPacket : TypedPacket<DamageRequestPacket, PacketType::DamageRequest> {
    DamageRequestPacket();
    DamageRequestPacket(RemoteDamageRequest remoteDamageRequest);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    RemoteDamageRequest remoteDamageRequest;
};

struct DamageNotificationPacket
    : TypedPacket<DamageNotificationPacket, PacketType::DamageNotification> {
    DamageNotificationPacket();
    DamageNotificationPacket(RemoteDamageNotification remoteDamageNotification);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    RemoteDamageNotification remoteDamageNotification;
};

struct EntityMessagePacket : TypedPacket<EntityMessagePacket, PacketType::EntityMessage> {
    EntityMessagePacket();
    EntityMessagePacket(std::variant<EntityId, String> entityId, String message, JsonArray args,
                        Uuid uuid, ConnectionId fromConnection = SERVER_CONNECTION_ID);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    std::variant<EntityId, String> entityId;
    String message;
    JsonArray args;
    Uuid uuid;
    ConnectionId fromConnection;
};

struct EntityMessageResponsePacket
    : TypedPacket<EntityMessageResponsePacket, PacketType::EntityMessageResponse> {
    EntityMessageResponsePacket();
    EntityMessageResponsePacket(std::expected<Json, String> response, Uuid uuid);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    std::expected<Json, String> response;
    Uuid uuid;
};

struct UpdateWorldPropertiesPacket
    : TypedPacket<UpdateWorldPropertiesPacket, PacketType::UpdateWorldProperties> {
    UpdateWorldPropertiesPacket();
    UpdateWorldPropertiesPacket(JsonObject const& updatedProperties);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    JsonObject updatedProperties;
};

struct StepUpdatePacket : TypedPacket<StepUpdatePacket, PacketType::StepUpdate> {
    StepUpdatePacket() = default;
    StepUpdatePacket(double remoteTime);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    double remoteTime = 0.0;
};

struct SystemWorldStartPacket : TypedPacket<SystemWorldStartPacket, PacketType::SystemWorldStart> {
    SystemWorldStartPacket();
    SystemWorldStartPacket(Vec3I location, List<ByteArray> objectStores, List<ByteArray> shipStores,
                           std::pair<Uuid, SystemLocation> clientShip);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Vec3I location;
    List<ByteArray> objectStores;
    List<ByteArray> shipStores;
    std::pair<Uuid, SystemLocation> clientShip;
};

struct SystemWorldUpdatePacket
    : TypedPacket<SystemWorldUpdatePacket, PacketType::SystemWorldUpdate> {
    SystemWorldUpdatePacket();
    SystemWorldUpdatePacket(HashMap<Uuid, ByteArray> objectUpdates,
                            HashMap<Uuid, ByteArray> shipUpdates);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    HashMap<Uuid, ByteArray> objectUpdates;
    HashMap<Uuid, ByteArray> shipUpdates;
};

struct SystemObjectCreatePacket
    : TypedPacket<SystemObjectCreatePacket, PacketType::SystemObjectCreate> {
    SystemObjectCreatePacket();
    SystemObjectCreatePacket(ByteArray objectStore);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray objectStore;
};

struct SystemObjectDestroyPacket
    : TypedPacket<SystemObjectDestroyPacket, PacketType::SystemObjectDestroy> {
    SystemObjectDestroyPacket();
    SystemObjectDestroyPacket(Uuid objectUuid);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Uuid objectUuid;
};

struct SystemShipCreatePacket : TypedPacket<SystemShipCreatePacket, PacketType::SystemShipCreate> {
    SystemShipCreatePacket();
    SystemShipCreatePacket(ByteArray shipStore);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ByteArray shipStore;
};

struct SystemShipDestroyPacket
    : TypedPacket<SystemShipDestroyPacket, PacketType::SystemShipDestroy> {
    SystemShipDestroyPacket();
    SystemShipDestroyPacket(Uuid shipUuid);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Uuid shipUuid;
};

struct SystemObjectSpawnPacket
    : TypedPacket<SystemObjectSpawnPacket, PacketType::SystemObjectSpawn> {
    SystemObjectSpawnPacket();
    SystemObjectSpawnPacket(String typeName, Uuid uuid, std::optional<Vec2F> position,
                            JsonObject parameters);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String typeName;
    Uuid uuid;
    std::optional<Vec2F> position;
    JsonObject parameters;
};

struct UpdateWorldTemplatePacket
    : TypedPacket<UpdateWorldTemplatePacket, PacketType::UpdateWorldTemplate> {
    UpdateWorldTemplatePacket();
    UpdateWorldTemplatePacket(Json templateData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Json templateData;
};

struct ClientCustomWorldRequest
    : TypedPacket<ClientCustomWorldRequest, PacketType::ClientCustomWorldRequest> {
    ClientCustomWorldRequest();
    ClientCustomWorldRequest(String name);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String name;
};

struct ClientCustomWorldResponse
    : TypedPacket<ClientCustomWorldResponse, PacketType::ClientCustomWorldResponse> {
    ClientCustomWorldResponse();
    ClientCustomWorldResponse(String name, WorldChunks chunks);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String name;
    WorldChunks chunks;
};

struct ClientCustomWorldCreate
    : TypedPacket<ClientCustomWorldCreate, PacketType::ClientCustomWorldCreate> {
    ClientCustomWorldCreate();
    ClientCustomWorldCreate(String name, Json templateData);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    String name;
    Json templateData;
};

// A stop with this reason, alone in a subworld group, fences an explicit
// detach. Only peers that negotiate subworld retirement use it.
inline constexpr std::string_view SUB_WORLD_RETIREMENT_ACK = "asterbound:subworld-retired";

// wrapper packet for client world threads
struct ClientSubWorldPackets
    : TypedPacket<ClientSubWorldPackets, PacketType::ClientSubWorldPackets> {
    ClientSubWorldPackets();
    ClientSubWorldPackets(ClientSubWorldId const& subWorldId,
                          List<std::shared_ptr<Packet>> packets);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ClientSubWorldId subWorldId{};
    List<std::shared_ptr<Packet>> packets;
};

struct ClientSubWorldRequest
    : TypedPacket<ClientSubWorldRequest, PacketType::ClientSubWorldRequest> {
    ClientSubWorldRequest();
    ClientSubWorldRequest(ClientSubWorldId const& subWorldId, WorldId worldId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ClientSubWorldId subWorldId;
    WorldId worldId;
};

struct ClientSubWorldReject : TypedPacket<ClientSubWorldReject, PacketType::ClientSubWorldReject> {
    ClientSubWorldReject();
    ClientSubWorldReject(ClientSubWorldId const& subWorldId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    ClientSubWorldId subWorldId;
};

struct NotifyWorldLoad : TypedPacket<NotifyWorldLoad, PacketType::NotifyWorldLoad> {
    NotifyWorldLoad();
    NotifyWorldLoad(WorldId worldId);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    WorldId worldId;
};

struct LogMapUpdate : TypedPacket<LogMapUpdate, PacketType::LogMapUpdate> {
    LogMapUpdate();
    LogMapUpdate(Map<String, String> map);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    Map<String, String> map;
};

struct UniverseMessage : TypedPacket<UniverseMessage, PacketType::UniverseMessage> {
    UniverseMessage();
    UniverseMessage(ConnectionId connection, String message, JsonArray args, Uuid uuid,
                    ConnectionId fromConnection = SERVER_CONNECTION_ID);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    [[nodiscard]] std::expected<void, StarException> read_json(Json const& json) override;
    [[nodiscard]] std::expected<Json, StarException> write_json() const override;

    ConnectionId connection;
    String message;
    JsonArray args;
    Uuid uuid;
    ConnectionId fromConnection;
};

struct UniverseMessageResponse
    : TypedPacket<UniverseMessageResponse, PacketType::UniverseMessageResponse> {
    UniverseMessageResponse();
    UniverseMessageResponse(std::expected<Json, String> response, Uuid uuid);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    std::expected<Json, String> response;
    Uuid uuid;
};

struct WorldPermissionsUpdate
    : TypedPacket<WorldPermissionsUpdate, PacketType::WorldPermissionsUpdate> {
    WorldPermissionsUpdate() = default;
    WorldPermissionsUpdate(WorldPermissionType permission, bool hasPermission);

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds) override;
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const override;

    WorldPermissionType permission = WorldPermissionType::Build;
    bool hasPermission = true;
};
}  // namespace Star

export module star.net_packets;

export namespace Star {
using ::Star::Packet;
using ::Star::StarPacketExceptionTag;
using ::Star::StarPacketException;
using ::Star::STAR_PROTOCOL_VERSION;
using ::Star::PacketType;
using ::Star::packet_type_name;
using ::Star::packet_type_from_name;
using ::Star::NetCompressionMode;
using ::Star::NET_COMPRESSION_MODE_NAMES;
using ::Star::PacketCompressionMode;
using ::Star::create_packet;
using ::Star::PacketBase;
using ::Star::ProtocolRequestPacket;
using ::Star::ProtocolResponsePacket;
using ::Star::ServerDisconnectPacket;
using ::Star::ConnectSuccessPacket;
using ::Star::ConnectFailurePacket;
using ::Star::HandshakeChallengePacket;
using ::Star::ChatReceivePacket;
using ::Star::UniverseTimeUpdatePacket;
using ::Star::CelestialResponsePacket;
using ::Star::PlayerWarpResultPacket;
using ::Star::PlanetTypeUpdatePacket;
using ::Star::PausePacket;
using ::Star::ServerInfoPacket;
using ::Star::ClientConnectPacket;
using ::Star::ClientDisconnectRequestPacket;
using ::Star::HandshakeResponsePacket;
using ::Star::PlayerWarpPacket;
using ::Star::FlyShipPacket;
using ::Star::ChatSendPacket;
using ::Star::CelestialRequestPacket;
using ::Star::ClientContextUpdatePacket;
using ::Star::LegacyWorldEntry;
using ::Star::WorldStartPacket;
using ::Star::WorldStopPacket;
using ::Star::WorldLayoutUpdatePacket;
using ::Star::WorldParametersUpdatePacket;
using ::Star::CentralStructureUpdatePacket;
using ::Star::TileArrayUpdatePacket;
using ::Star::TileUpdatePacket;
using ::Star::TileLiquidUpdatePacket;
using ::Star::TileDamageUpdatePacket;
using ::Star::TileModificationFailurePacket;
using ::Star::GiveItemPacket;
using ::Star::EnvironmentUpdatePacket;
using ::Star::UpdateTileProtectionPacket;
using ::Star::SetDungeonGravityPacket;
using ::Star::SetDungeonBreathablePacket;
using ::Star::SetPlayerStartPacket;
using ::Star::FindUniqueEntityResponsePacket;
using ::Star::PongPacket;
using ::Star::ModifyTileListPacket;
using ::Star::ReplaceTileListPacket;
using ::Star::DamageTileGroupPacket;
using ::Star::CollectLiquidPacket;
using ::Star::RequestDropPacket;
using ::Star::SpawnEntityPacket;
using ::Star::ConnectWirePacket;
using ::Star::DisconnectAllWiresPacket;
using ::Star::WorldClientStateUpdatePacket;
using ::Star::FindUniqueEntityPacket;
using ::Star::WorldStartAcknowledgePacket;
using ::Star::PingPacket;
using ::Star::EntityCreatePacket;
using ::Star::EntityUpdateSetPacket;
using ::Star::EntityDestroyPacket;
using ::Star::EntityInteractPacket;
using ::Star::EntityInteractResultPacket;
using ::Star::HitRequestPacket;
using ::Star::DamageRequestPacket;
using ::Star::DamageNotificationPacket;
using ::Star::EntityMessagePacket;
using ::Star::EntityMessageResponsePacket;
using ::Star::UpdateWorldPropertiesPacket;
using ::Star::StepUpdatePacket;
using ::Star::SystemWorldStartPacket;
using ::Star::SystemWorldUpdatePacket;
using ::Star::SystemObjectCreatePacket;
using ::Star::SystemObjectDestroyPacket;
using ::Star::SystemShipCreatePacket;
using ::Star::SystemShipDestroyPacket;
using ::Star::SystemObjectSpawnPacket;
using ::Star::UpdateWorldTemplatePacket;
using ::Star::ClientCustomWorldRequest;
using ::Star::ClientCustomWorldResponse;
using ::Star::ClientCustomWorldCreate;
using ::Star::SUB_WORLD_RETIREMENT_ACK;
using ::Star::ClientSubWorldPackets;
using ::Star::ClientSubWorldRequest;
using ::Star::ClientSubWorldReject;
using ::Star::NotifyWorldLoad;
using ::Star::LogMapUpdate;
using ::Star::UniverseMessage;
using ::Star::UniverseMessageResponse;
using ::Star::WorldPermissionsUpdate;
}  // namespace Star
