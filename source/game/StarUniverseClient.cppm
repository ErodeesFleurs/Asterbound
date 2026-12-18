module;
import star.type_identity;
import star.xx_hash;
import star.json;
import star.format;
import star.game_types;
import star.message_types;
import star.string;
import star.vector;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.ordered_set;
import star.io_device;
import star.byte_array;
import star.data_stream_devices;

import std;
using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
import star.zstd_compression;
import star.net_compatibility;
import star.lua;
import star.id_map;
import star.ordered_map;
import star.casting;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.btree_database;
import star.rpc_promise;
import star.image;
import star.audio;
import star.map;

import star.host_address;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.chat_types;
import star.uuid;
import star.warping;
import star.item_descriptor;
import star.quest_descriptor;
import star.ai_types;
import star.socket;
import star.tcp;
import star.p2p_networking_service;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.world_geometry;
import star.wiring;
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
import star.net_packet_socket;
import star.universe_connection;
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.mixer;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.world_client_thread;
import star.universe;
// TODO: make this more thread safe

namespace Star {

class Root;
class ContentSnapshot;
class WorldTemplate;
class ClientContext;
class Sky;
struct Packet;
class WorldClient;
class SystemWorldClient;
class Player;
class PlayerStorage;
class Statistics;
class Clock;
class CelestialSlaveDatabase;
class CelestialDatabase;
class JsonRpcInterface;
class TeamClient;
class QuestManager;
class LuaRoot;

class UniverseClient : public Universe {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<UniverseClient, Universe>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<UniverseClient>();
    }

    using ScriptComponent = LuaMessageScript;

    [[nodiscard]] static std::expected<std::shared_ptr<UniverseClient>, StarException>
    create(Root& root, std::shared_ptr<PlayerStorage> playerStorage,
           std::shared_ptr<Statistics> statistics, String const& customWorldStorageDir);
    ~UniverseClient() override;

    Root& root() const;

    [[nodiscard]] std::expected<void, StarException>
    set_main_player(std::shared_ptr<Player> player);
    std::shared_ptr<Player> main_player() const;

    // Returns error if connection failed
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    connect(UniverseConnection connection, bool allowAssetsMismatch, String const& account = "",
            String const& password = "", bool const& forceLegacy = false);
    bool is_connected() const;
    [[nodiscard]] std::expected<void, StarException> disconnect();
    std::optional<String> disconnect_reason() const;

    [[nodiscard]] std::expected<unsigned, StarException> connection_version();

    // WorldClient may be null if the UniverseClient is not connected.
    std::shared_ptr<WorldClient> world_client() const;
    std::shared_ptr<SystemWorldClient> system_world_client() const;

    // Updates internal world client in addition to handling universe level
    // commands.
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    std::optional<BeamUpRule> beam_up_rule() const;
    [[nodiscard]] std::expected<bool, StarException> can_beam_up() const;
    [[nodiscard]] std::expected<bool, StarException> can_beam_down(bool deploy = false) const;
    [[nodiscard]] std::expected<bool, StarException> can_beam_to_team_ship() const;
    [[nodiscard]] std::expected<bool, StarException> can_teleport() const;

    [[nodiscard]] std::expected<void, StarException>
    warp_player(WarpAction const& warpAction, bool animate = true,
                String const& animationType = "default", bool deploy = false);
    [[nodiscard]] std::expected<void, StarException>
    fly_ship(Vec3I const& system, SystemLocation const& destination, Json const& settings = {});

    std::shared_ptr<CelestialDatabase> celestial_database() override;

    CelestialCoordinate ship_coordinate() const;

    bool player_on_own_ship() const;
    [[nodiscard]] std::expected<bool, StarException> player_is_original() const;

    WorldId player_world() const;
    bool is_admin() const;
    // If the player is in a multi person team returns the team uuid, or if the
    // player is by themselves returns the player uuid.
    Uuid team_uuid() const;

    std::shared_ptr<WorldTemplate const> current_template() const;
    std::shared_ptr<Sky const> current_sky() const;
    bool flying() const;

    [[nodiscard]] std::expected<void, StarException> send_chat(String const& text,
                                                               ChatSendMode sendMode,
                                                               std::optional<bool> speak = {},
                                                               std::optional<JsonObject> data = {});
    List<ChatReceivedMessage> pull_chat_messages();

    std::uint16_t players();
    std::uint16_t max_players();

    [[nodiscard]] std::expected<void, StarException>
    set_lua_callbacks(String const& groupName, LuaCallbacks const& callbacks);
    [[nodiscard]] std::expected<void, StarException> restart_lua();
    [[nodiscard]] std::expected<void, StarException> start_lua_scripts();
    [[nodiscard]] std::expected<void, StarException> stop_lua();
    std::shared_ptr<LuaRoot> lua_root();

    [[nodiscard]] std::expected<bool, StarException> reload_player(Json const& data,
                                                                   Uuid const& uuid,
                                                                   bool resetInterfaces = false,
                                                                   bool showIndicator = false);
    [[nodiscard]] std::expected<bool, StarException> switch_player(Uuid const& uuid);
    [[nodiscard]] std::expected<bool, StarException> switch_player(std::size_t index);
    [[nodiscard]] std::expected<bool, StarException> switch_player(String const& name);

    enum class CharacterOperation { Add, Control, Remove, Replace };
    [[nodiscard]] std::expected<JsonArray, StarException> characters() const;
    RpcPromise<Json> request_character(CharacterOperation operation, Uuid uuid,
                                       std::stop_token lifetime = {});
    RpcPromise<Json> request_create_character(Json identity, Json properties = {},
                                              std::optional<StringMap<String>> scriptContexts = {},
                                              std::stop_token lifetime = {});
    std::span<std::shared_ptr<Player> const> secondary_players() const noexcept;

    using Callback = std::function<void()>;
    using ReloadPlayerCallback = std::function<std::expected<void, StarException>(bool)>;
    ReloadPlayerCallback& player_reload_pre_callback();
    ReloadPlayerCallback& player_reload_callback();

    std::shared_ptr<Clock const> universe_clock() const;
    std::shared_ptr<JsonRpcInterface> rpc_interface() const;
    std::shared_ptr<ClientContext> client_context() const;
    std::shared_ptr<TeamClient> team_client() const;
    std::shared_ptr<QuestManager> quest_manager() const;
    std::shared_ptr<PlayerStorage> player_storage() const;
    std::shared_ptr<Statistics> statistics() const;

    std::shared_ptr<UniverseClient::ScriptComponent> script_context(String const& contextName);

    [[nodiscard]] std::expected<void, StarException> create_custom_world(String const& name,
                                                                         Json templateData);

    [[nodiscard]] std::expected<ClientSubWorldId, StarException> create_sub_world();
    [[nodiscard]] std::expected<void, StarException>
    set_sub_world_world(ClientSubWorldId subWorldId, WorldId worldId = WorldId());
    bool sub_world_exists_on_world(WorldId worldId) const;
    [[nodiscard]] std::expected<ClientSubWorldId, StarException>
    get_sub_world_on_world(WorldId worldId);
    [[nodiscard]] std::expected<void, StarException> destroy_sub_world_on_world(WorldId worldId);

    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_sub_world_on_world_message(WorldId const& worldId, String const& message,
                                    JsonArray const& args = {});
    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_main_world_message(String const& message, JsonArray const& args = {});

    bool paused() const;

    [[nodiscard]] std::expected<void, StarException>
    pass_message(Universe::Message&& message) override;
    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_universe_message(ConnectionId const& connectionId, String const& message,
                          JsonArray const& args = {}) override;

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool const& local,
                                                        JsonArray const& args) override;
private:
    explicit UniverseClient(Root& root);

    struct ServerInfo {
        std::uint16_t players;
        std::uint16_t maxPlayers;
    };

    void set_pause_(bool pause);

    [[nodiscard]] std::expected<void, StarException>
    handle_packets_(ContentSnapshot const& content, List<std::shared_ptr<Packet>> const& packets);
    [[nodiscard]] std::expected<void, StarException> retire_sub_world_(ClientSubWorldId id,
                                                                       bool serverFinished = false);
    [[nodiscard]] std::expected<void, StarException> handle_sub_world_reject_(ClientSubWorldId id);
    [[nodiscard]] std::expected<void, StarException>
    route_sub_world_packets_(ClientSubWorldId id, std::span<std::shared_ptr<Packet> const> packets);
    void stop_sub_world_admission_();
    [[nodiscard]] std::expected<void, StarException>
    persist_context_updates_(ClientContext& clientContext);
    [[nodiscard]] std::expected<void, StarException> reset_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    active_character_(Uuid const& uuid) const;
    [[nodiscard]] std::expected<Json, StarException>
    character_state_(std::shared_ptr<Player> const& player, bool loaded,
                     bool includeIdentity = false) const;
    Json character_state_(std::shared_ptr<Player> const& player, Uuid const& id, bool loaded,
                          bool includeIdentity) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    add_character_(Uuid const& uuid);
    struct CharacterCreation {
        Json identity;
        Json properties;
        std::optional<StringMap<String>> scriptContexts;
    };
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    create_character_(ContentSnapshot const& content, CharacterCreation creation);
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    join_secondary_character_(std::shared_ptr<Player> player);
    [[nodiscard]] std::expected<void, StarException>
    remove_character_(std::shared_ptr<Player> const& player, bool replacing = false);
    [[nodiscard]] std::expected<void, StarException>
    control_character_(std::shared_ptr<Player> const& player, bool replace);
    struct CharacterSelection {
        CharacterOperation operation;
        Uuid uuid;
    };
    using CharacterAction = std::variant<CharacterSelection, CharacterCreation>;
    RpcPromise<Json> queue_character_request_(CharacterAction action, std::stop_token lifetime);
    [[nodiscard]] std::expected<Json, StarException>
    execute_character_request_(ContentSnapshot const& content, CharacterAction action);
    [[nodiscard]] std::expected<void, StarException>
    process_character_requests_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> save_characters_();

    struct CharacterRequest {
        CharacterAction action;
        std::stop_token lifetime;
        std::uint64_t worldGeneration;
        RpcPromiseKeeper<Json> keeper;
    };

    Root& root_;

    mutable std::recursive_mutex mutex_;

    std::shared_ptr<PlayerStorage> playerStorage_;
    std::shared_ptr<Statistics> statistics_;
    std::shared_ptr<Player> mainPlayer_;
    List<std::shared_ptr<Player>> secondaryPlayers_;
    List<std::shared_ptr<Player>> unsavedCharacters_;
    List<CharacterRequest> characterRequests_;
    std::uint64_t characterWorldGeneration_ = 0;
    bool changingCharacter_ = false;
    bool retiringSession_ = false;
    bool warpRequestPending_ = false;
    bool warpResultReceived_ = false;
    std::uint64_t warpRequestWorldGeneration_ = 0;

    String customWorldStorageDirectory_;

    std::shared_ptr<std::atomic<bool>> pause_;
    std::shared_ptr<Clock> universeClock_;
    std::shared_ptr<WorldClient> worldClient_;
    std::shared_ptr<SystemWorldClient> systemWorldClient_;
    std::optional<UniverseConnection> connection_;
    bool mainWorldBatch_ = false;
    std::optional<ServerInfo> serverInfo_;

    std::shared_ptr<CelestialSlaveDatabase> celestialDatabase_;
    std::shared_ptr<ClientContext> clientContext_;
    std::shared_ptr<ClientContext> unsavedContext_;
    std::shared_ptr<TeamClient> teamClient_;

    WarpAction pendingWarp_;
    GameTimer warpDelay_;
    std::optional<GameTimer> warpCinemaCancelTimer_;

    std::optional<WarpAction> warping_;
    bool respawnWarped_;
    bool respawning_;
    GameTimer respawnTimer_;

    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        storageTriggerDeadline_;

    List<ChatReceivedMessage> pendingMessages_;

    std::optional<String> disconnectReason_;

    std::shared_ptr<LuaRoot> luaRoot_;

    StringMap<std::shared_ptr<UniverseClient::ScriptComponent>> scriptContexts_;

    enum class SubWorldPhase {
        Reserved,
        Pending,
        Started,  // The worker opens its mailbox only after applying WorldStart.
        Closing,
        AwaitingRetirementAck,
        LegacyAwaitingStart,
        LegacyAwaitingStop
    };
    struct SubWorldSlot {
        SubWorldPhase phase = SubWorldPhase::Reserved;
        std::shared_ptr<WorldClientThread> thread;
    };
    BiMap<ClientSubWorldId, WorldId> subWorlds_;
    IdMap<ClientSubWorldId, SubWorldSlot> subWorldSlots_ =
        decltype(subWorldSlots_)::with_range<MIN_CLIENT_SUB_WORLD_ID, MAX_CLIENT_SUB_WORLD_ID>();

    ReloadPlayerCallback playerReloadPreCallback_;
    ReloadPlayerCallback playerReloadCallback_;

    mutable std::recursive_mutex messageMutex_;
    List<Universe::Message> universeMessages_;

    HashMap<Uuid, RpcPromiseKeeper<Json>> universeMessageResponses_;
    HashMap<Uuid, RpcPromise<Json>> universeMessagePromises_;
};

}  // namespace Star

export module star.universe_client;

export namespace Star {
using ::Star::WorldTemplate;
using ::Star::ClientContext;
using ::Star::Sky;
using ::Star::Packet;
using ::Star::WorldClient;
using ::Star::SystemWorldClient;
using ::Star::Player;
using ::Star::PlayerStorage;
using ::Star::Statistics;
using ::Star::Clock;
using ::Star::CelestialSlaveDatabase;
using ::Star::CelestialDatabase;
using ::Star::JsonRpcInterface;
using ::Star::TeamClient;
using ::Star::QuestManager;
using ::Star::UniverseClient;
using ::Star::LuaRoot;
}  // namespace Star
