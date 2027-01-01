module;
import std;
import star.bi_map;
import star.byte_array;
import star.casting;
import star.format;
import star.hash;
import star.io_device;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.map;
import star.net_compatibility;
import star.ordered_map;
import star.random;
import star.rect;
import star.rpc_promise;
import star.set;
import star.string;
import star.type_identity;
import star.uuid;
import star.vector;

import star.biome_placement;
import star.cellular_lighting;
import star.cellular_liquid;
import star.collision_block;
import star.collision_generator;
import star.entity;
import star.damage_types;
import star.entity_message_promise_queue;
import star.force_regions;
import star.game_timers;
import star.game_types;
import star.interaction_types;
import star.interactive_entity;
import star.interpolation_tracker;
import star.item_descriptor;
import star.liquid_types;
import star.lua_root;
import star.material_types;
import star.sky;
import star.weather;
import star.message_types;
import star.simulation_boundary;
import star.tile_damage;
import star.tile_entity;
import star.tile_modification;
import star.tile_sector_array;
import star.warping;
import star.wire_processor;
import star.world;
import star.platformer_astar;
import star.world_geometry;
import star.world_scripts;
import star.world_simulation;
import star.simulation_graph;
import star.simulation_batches;
import star.falling_blocks_agent;
import star.json_extra;
import star.world_storage;
import star.world_structure;
import star.world_template;
import star.world_tiles;

namespace Star {

class Root;
class ContentSnapshot;
class Clock;
class LuaEntityScript;
class Spawner;
class WorldClientState;
struct Packet;
struct RemoteDamageNotification;
struct TileArrayUpdatePacket;
struct WorldStartPacket;

class Player;
class Sky;
class ServerWeather;
struct SkyParameters;
class DamageManager;
class EntityMap;
class EntityFactory;
class WorldStorage;
class FallingBlocksAgent;
class MaterialDatabase;
class LiquidsDatabase;
class DungeonDefinition;
class TileEntity;
class UniverseSettings;
class UniverseServer;

struct WorldServerExceptionTag {
    static constexpr std::string_view name() {
        return "WorldServerException";
    }
};
using WorldServerException = StarError<WorldServerExceptionTag, StarException>;

// Describes the amount of optional processing that a call to update() in
// WorldServer performs for things like liquid simulation, wiring, sector
// generation etc.
enum class WorldServerFidelity { Minimum, Low, Medium, High };
inline constexpr auto WORLD_SERVER_FIDELITY_NAMES =
    sorted_enum_names(std::to_array<std::pair<WorldServerFidelity, std::string_view>>({
        {WorldServerFidelity::Minimum, "minimum"},
        {WorldServerFidelity::Low, "low"},
        {WorldServerFidelity::Medium, "medium"},
        {WorldServerFidelity::High, "high"},
    }));

struct EntityCreatePacket;
struct EntityMessagePacket;
struct EntityMessageResponsePacket;
class WorldServer : public World {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldServer, World>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldServer>();
    }

    using ScriptComponent = LuaEntityScript;
    using WorldPropertyListener = std::function<std::expected<void, StarException>(Json const&)>;

    // For all factories, a catalog source borrows this Root's live universe
    // snapshot. Without one, construction reads this Root's current assets.
    // Both paths start with fresh flag state; attaching live settings is separate.
    //
    // Create a new world with the given template, writing new storage file.
    // Failure discards uncommitted storage; only fully initialized worlds escape.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldServer>, StarException> create(
        Root& root, std::shared_ptr<WorldTemplate> const& worldTemplate,
        std::unique_ptr<IODevice> storage,
        std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource = std::nullopt);
    // Creates the default world template for the given size.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldServer>, StarException> create(
        Root& root, Vec2U const& size, std::unique_ptr<IODevice> storage,
        std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource = std::nullopt);
    // Load an existing world from the given storage files
    [[nodiscard]] static std::expected<std::shared_ptr<WorldServer>, StarException> create(
        Root& root, std::unique_ptr<IODevice> storage,
        std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource = std::nullopt);
    // Load an existing world from the given in-memory chunks
    [[nodiscard]] static std::expected<std::shared_ptr<WorldServer>, StarException> create(
        Root& root, WorldChunks const& chunks,
        std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource = std::nullopt);
    ~WorldServer() override;
    // Final save and teardown; idempotent, including after a reported failure.
    [[nodiscard]] std::expected<void, StarException> close();

    void set_world_id(String worldId);
    String const& world_id() const;

    void set_universe_settings(std::shared_ptr<UniverseSettings> universeSettings);
    std::shared_ptr<UniverseSettings> universe_settings() const;

    void set_pause(bool pause);
    void set_reference_clock(std::shared_ptr<Clock> clock);

    [[nodiscard]] std::expected<void, StarException> init_lua(UniverseServer& universe);

    // Give this world a central structure. Validate its spawn before removing
    // the previous structure, and anchor the new structure at the world center.
    [[nodiscard]] std::expected<void, StarException>
    set_central_structure(WorldStructure centralStructure);
    WorldStructure const& central_structure() const;
    // If there is an active central structure, it is removed and all unmodified
    // objects and blocks associated with the structure are removed.
    [[nodiscard]] std::expected<void, StarException> remove_central_structure();

    void set_player_start(Vec2F const& startPosition, bool respawnInWorld = false);

    [[nodiscard]] std::expected<bool, StarException>
    spawn_target_valid(SpawnTarget const& spawnTarget) const;

    // A cold warp queues once, then only observes the destination. Immediate
    // callers also cover direct admissions and a stalled or paused simulation.
    enum class SpawnMode { Queue, Poll, Immediate };
    struct SpawnRegion {
        Vec2F position;
        RectF region;
        bool ready;
    };
    [[nodiscard]] std::expected<std::optional<SpawnRegion>, StarException>
    prepare_spawn(SpawnTarget const& spawnTarget, SpawnMode mode);

    // Returns false if the client id already exists, or the spawn target is
    // invalid.
    [[nodiscard]] std::expected<bool, StarException>
    add_client(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal,
               bool isAdmin = false, NetCompatibilityRules netRules = {},
               ClientSubWorldId subWorldId = MAIN_CLIENT_WORLD_ID);

    // Removes client, sends the WorldStopPacket, and returns any pending packets
    // for that client
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    remove_client(ConnectionId clientId);

    List<ConnectionId> client_ids() const;
    bool has_clients() const {
        return !replication_.clients.empty();
    }
    [[nodiscard]] std::uint64_t membership_revision() const {
        return replication_.membershipRevision;
    }
    bool has_client(ConnectionId clientId) const;
    RectF client_window(ConnectionId clientId) const;
    // May return null if a Player is not available or if the client id is not
    // valid.
    std::shared_ptr<Player> client_player(ConnectionId clientId) const;
    [[nodiscard]] std::expected<std::optional<Json>, StarException>
    player_sync_size(EntityId entityId) const;

    ClientSubWorldId client_sub_world(ConnectionId clientId) const;

    List<EntityId> players() const;

    // Only a verified peer fault is safe to discard during a disconnect drain.
    enum class PacketFailure { Unknown, World, Peer };
    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packets(ConnectionId clientId, List<std::shared_ptr<Packet>> const& packets) {
        PacketFailure failure;
        return handle_incoming_packets(clientId, packets, failure);
    }
    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packets(ConnectionId clientId, List<std::shared_ptr<Packet>> const& packets,
                            PacketFailure& failure);
    [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
    get_outgoing_packets(ConnectionId clientId);
    bool send_packet(ConnectionId clientId, std::shared_ptr<Packet> const& packet);

    [[nodiscard]] MessageResponseResult
    receive_message(ConnectionId fromConnection, String const& message, JsonArray const& args);

    [[nodiscard]] std::expected<void, StarException>
    start_flying_sky(bool enterHyperspace, bool startInWarp, Json settings = {});
    [[nodiscard]] std::expected<void, StarException>
    stop_flying_sky_at(SkyParameters const& destination);
    [[nodiscard]] std::expected<void, StarException>
    set_orbital_sky(SkyParameters const& destination);

    // Defaults to Medium
    WorldServerFidelity fidelity() const;
    [[nodiscard]] std::expected<void, StarException> set_fidelity(WorldServerFidelity fidelity);

    bool should_expire();
    void set_expiry_time(float expiryTime);
    float expiry_time();

    [[nodiscard]] std::expected<void, StarException> update(float dt);

    ConnectionId connection() const override;
    OperationOrigin connection_origin(ConnectionId clientId) const override;
    bool has_world_permission(WorldPermissionType permission) const override;
    bool can_interact_with(Entity const& target) const override;
    bool connection_has_permission(ConnectionId clientId, WorldPermissionType permission) const;
    void set_connection_has_permission(ConnectionId clientId, WorldPermissionType permission,
                                       bool granted);
    WorldGeometry geometry() const override;
    std::uint64_t current_step() const override;
    std::optional<std::reference_wrapper<platformer_a_star::NavigationQueue>>
    navigation_queue() override {
        if (navigation_)
            return std::ref(*navigation_);
        return {};
    }
    TickTrace last_tick() const noexcept {
        return executor_.last_tick();
    }
    WorldSnapshot snapshot() const override;
    MaterialId material(Vec2I const& position, TileLayer layer) const override;
    MaterialHue material_hue_shift(Vec2I const& position, TileLayer layer) const override;
    ModId mod(Vec2I const& position, TileLayer layer) const override;
    MaterialHue mod_hue_shift(Vec2I const& position, TileLayer layer) const override;
    MaterialColorVariant color_variant(Vec2I const& position, TileLayer layer) const override;
    LiquidLevel liquid_level(Vec2I const& pos) const override;
    [[nodiscard]] std::expected<LiquidLevel, StarException>
    liquid_level(RectF const& region) const override;

    [[nodiscard]] std::expected<bool, StarException>
    can_modify_tile(Vec2I const& pos, TileModification const& modification,
                    bool allowEntityOverlap) const override;
    [[nodiscard]] std::expected<TileModificationList, StarException>
    valid_tile_modifications(TileModificationList const& modificationList,
                             bool allowEntityOverlap) const override;
    [[nodiscard]] std::expected<TileModificationList, StarException>
    apply_tile_modifications(TileModificationList const& modificationList,
                             bool allowEntityOverlap) override;
    [[nodiscard]] std::expected<bool, StarException>
    replace_tile(Vec2I const& pos, TileModification const& modification,
                 TileDamage const& tileDamage);
    [[nodiscard]] std::expected<TileModificationList, StarException>
    replace_tiles(TileModificationList const& modificationList, TileDamage const& tileDamage,
                  bool applyDamage = false) override;
    [[nodiscard]] std::expected<bool, StarException>
    damage_would_destroy(Vec2I const& pos, TileLayer layer,
                         TileDamage const& tileDamage) const override;
    std::shared_ptr<Entity> entity(EntityId entityId) const override;
    [[nodiscard]] std::expected<void, StarException>
    add_entity(std::shared_ptr<Entity> const& entity, EntityId entityId = NULL_ENTITY_ID) override;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    closest_entity(Vec2F const& center, float radius,
                   EntityFilter selector = EntityFilter()) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_all_entities(EntityCallback entityCallback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity(RectF const& boundBox, EntityCallback callback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_status_source(RectF const& bounds, EntityCallback callback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_actor(std::optional<RectF> const& bounds, EntityCallback callback,
                   ActorFilter filter = {}) const override;
    std::optional<EntityDamageTeam> entity_damage_team(EntityId id) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity_line(Vec2F const& begin, Vec2F const& end,
                         EntityCallback callback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_entity_at_tile(Vec2I const& pos,
                            EntityCallbackOf<TileEntity> entityCallback) const override;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity(RectF const& boundBox, EntityFilter entityFilter) const override;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_line(Vec2F const& begin, Vec2F const& end,
                     EntityFilter entityFilter) const override;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    find_entity_at_tile(Vec2I const& pos, EntityFilterOf<TileEntity> entityFilter) const override;
    [[nodiscard]] std::expected<bool, StarException>
    tile_is_occupied(Vec2I const& pos, TileLayer layer, bool includeEphemeral = false,
                     bool checkCollision = false) const override;
    [[nodiscard]] std::expected<CollisionKind, StarException>
    tile_collision_kind(Vec2I const& pos) const override;
    [[nodiscard]] std::expected<bool, StarException> collision_blocks_satisfy(
        RectI const& region,
        std::function<std::expected<bool, StarException>(CollisionBlock const&)> const& predicate)
        const override;
    [[nodiscard]] std::expected<bool, StarException>
    is_tile_connectable(Vec2I const& pos, TileLayer layer, bool tilesOnly = false) const override;
    [[nodiscard]] std::expected<bool, StarException>
    point_tile_collision(Vec2F const& point,
                         CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const override;
    [[nodiscard]] std::expected<bool, StarException>
    line_tile_collision(Vec2F const& begin, Vec2F const& end,
                        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const override;
    [[nodiscard]] std::expected<bool, StarException> line_tile_collision_excluding(
        Vec2F const& begin, Vec2F const& end, Vec2I const& excludedPosition,
        Set<Vec2I> const& excludedSpaces,
        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const override;
    [[nodiscard]] std::expected<std::optional<std::pair<Vec2F, Vec2I>>, StarException>
    line_tile_collision_point(
        Vec2F const& begin, Vec2F const& end,
        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const override;
    [[nodiscard]] std::expected<List<Vec2I>, StarException>
    colliding_tiles_along_line(Vec2F const& begin, Vec2F const& end,
                               CollisionSet const& collisionSet = DEFAULT_COLLISION_SET,
                               int maxSize = -1, bool includeEdges = true) const override;
    [[nodiscard]] std::expected<bool, StarException>
    rect_tile_collision(RectI const& region,
                        CollisionSet const& collisionSet = DEFAULT_COLLISION_SET) const override;
    [[nodiscard]] std::expected<TileDamageResult, StarException>
    damage_tiles(List<Vec2I> const& pos, TileLayer layer, Vec2F const& sourcePosition,
                 TileDamage const& tileDamage, std::optional<EntityId> sourceEntity = {}) override;
    [[nodiscard]] std::expected<std::shared_ptr<InteractiveEntity>, StarException>
    get_interactive_in_range(Vec2F const& targetPosition, Vec2F const& sourcePosition,
                             float maxRange) const override;
    [[nodiscard]] std::expected<bool, StarException>
    can_reach_entity(Vec2F const& position, float radius, EntityId targetEntity,
                     bool preferInteractive = true) const override;
    [[nodiscard]] std::expected<RpcPromise<InteractAction>, StarException>
    interact(InteractRequest const& request) override;
    [[nodiscard]] std::expected<float, StarException> gravity(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<float, StarException> wind_level(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<float, StarException> light_level(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<bool, StarException> breathable(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<float, StarException> threat_level() const override;
    [[nodiscard]] std::expected<StringList, StarException>
    environment_status_effects(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<StringList, StarException>
    weather_status_effects(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<bool, StarException>
    exposed_to_weather(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    active_weather(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<bool, StarException>
    is_underground(Vec2F const& pos) const override;
    [[nodiscard]] std::expected<bool, StarException> disable_death_drops() const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_physics_candidate(RectF const& bounds, EntityCallback callback) const override;
    [[nodiscard]] std::span<PhysicsForceRegion const> force_regions() const override;
    [[nodiscard]] std::expected<Json, StarException>
    get_property(String const& propertyName, Json const& def = Json()) const override;
    [[nodiscard]] std::expected<void, StarException> set_property(String const& propertyName,
                                                                  Json const& property) override;
    [[nodiscard]] std::expected<Json, StarException> mod_data(String const& key, Json const& def);
    [[nodiscard]] std::expected<bool, StarException> set_mod_data(String const& key,
                                                                  Json const& value);
    void timer(float delay, WorldAction worldAction) override;
    double epoch_time() const override;
    std::uint32_t day() const override;
    float day_length() const override;
    float time_of_day() const override;
    std::shared_ptr<LuaRoot> lua_root() override;
    [[nodiscard]] std::expected<RpcPromise<Vec2F>, StarException>
    find_unique_entity(String const& uniqueId) override;
    [[nodiscard]] std::expected<RpcPromise<Json>, StarException>
    send_entity_message(std::variant<EntityId, String> const& entity, String const& message,
                        JsonArray const& args = {}) override;
    bool is_tile_protected(Vec2I const& pos) const override;

    [[nodiscard]] std::expected<StringMap<LuaCallbacks>, StarException>
    lua_thread_callbacks() const override;

    [[nodiscard]] std::expected<void, StarException> wire(Vec2I const& outputPosition,
                                                          std::size_t outputIndex,
                                                          Vec2I const& inputPosition,
                                                          std::size_t inputIndex);

    bool get_tile_protection(DungeonId dungeonId) const;
    [[nodiscard]] std::expected<void, StarException> set_tile_protection(DungeonId dungeonId,
                                                                         bool isProtected);
    // sets a provided list of DungeonIds all at once and returns how many were changed
    [[nodiscard]] std::expected<std::size_t, StarException>
    set_tile_protection(List<DungeonId> const& dungeonIds, bool isProtected);
    // used to globally, temporarily disable protection for certain operations
    void set_tile_protection_enabled(bool enabled);

    [[nodiscard]] std::expected<void, StarException>
    set_dungeon_gravity(DungeonId dungeonId, std::optional<float> gravity);
    [[nodiscard]] std::expected<void, StarException>
    set_dungeon_breathable(DungeonId dungeonId, std::optional<bool> breathable);

    [[nodiscard]] std::expected<void, StarException> set_dungeon_id(RectI const& tileRegion,
                                                                    DungeonId dungeonId);

    // Signal a region to load / generate, returns true if it is now fully loaded
    // and generated
    [[nodiscard]] std::expected<bool, StarException> signal_region(RectI const& region);
    // Immediately generate a given region
    [[nodiscard]] std::expected<void, StarException> generate_region(RectI const& region);
    // Returns true if a region is fully active without signaling it.
    [[nodiscard]] std::expected<bool, StarException> region_active(RectI const& region);

    std::shared_ptr<WorldServer::ScriptComponent> script_context(String const& contextName);

    List<EntityId> entity_ids() const override;

    // Queues a microdungeon for placement
    [[nodiscard]] std::expected<RpcPromise<Vec2I>, StarException>
    enqueue_placement(List<BiomeItemDistribution> distributions, std::optional<DungeonId> id);

    [[nodiscard]] std::expected<std::reference_wrapper<ServerTile const>, StarException>
    get_server_tile(Vec2I const& position, bool withSignal = false);
    // Borrows a loaded mutable server tile and marks it as needing updates to all
    // clients.
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<ServerTile>>, StarException>
    modify_server_tile(Vec2I const& position, bool withSignal = false);

    [[nodiscard]] std::expected<EntityId, StarException> load_unique_entity(String const& uniqueId);

    std::shared_ptr<WorldTemplate> world_template() const;
    [[nodiscard]] std::expected<void, StarException>
    set_template(std::shared_ptr<WorldTemplate> newTemplate);
    std::shared_ptr<Sky> sky() const;
    [[nodiscard]] std::expected<void, StarException>
    modify_liquid(Vec2I const& pos, LiquidId liquid, float quantity, bool additive = false);
    [[nodiscard]] std::expected<void, StarException> set_liquid(Vec2I const& pos, LiquidId liquid,
                                                                float level, float pressure);
    [[nodiscard]] std::expected<List<ItemDescriptor>, StarException>
    destroy_block(TileLayer layer, Vec2I const& pos, bool genItems, bool destroyModFirst,
                  bool updateNeighbors = true);
    [[nodiscard]] std::expected<void, StarException> remove_entity(EntityId entityId, bool andDie);

    [[nodiscard]] std::expected<void, StarException>
    update_tile_entity_tiles(TileEntity& entity, bool removing = false, bool checkBreaks = true);

    [[nodiscard]] std::expected<bool, StarException>
    is_visible_to_player(RectF const& region) const;
    [[nodiscard]] std::expected<std::vector<std::uint8_t>, StarException>
    visible_to_players(std::span<RectF const> regions) const;
    [[nodiscard]] std::expected<void, StarException> activate_liquid_region(RectI const& region);
    [[nodiscard]] std::expected<void, StarException>
    activate_liquid_location(Vec2I const& location);

    // if blocks cascade, we'll need to do a break check across all tile entities
    // when the timer next ticks
    void request_global_break_check();

    void set_spawning_enabled(bool spawningEnabled);

    void set_property_listener(String const& propertyName, WorldPropertyListener listener);

    // Periodic saves capture on the world thread; explicit sync remains a barrier.
    [[nodiscard]] std::expected<void, StarException> request_save();
    [[nodiscard]] std::expected<bool, StarException> poll_save();
    // Write all active sectors to disk without unloading them
    [[nodiscard]] std::expected<void, StarException> sync();
    // Unload all sectors
    [[nodiscard]] std::expected<void, StarException> unload_all(bool force = false);
    // Copy full world to in memory representation
    [[nodiscard]] std::expected<WorldChunks, StarException> read_chunks();

    [[nodiscard]] std::expected<bool, StarException>
    force_modify_tile(Vec2I const& pos, TileModification const& modification,
                      bool allowEntityOverlap);
    [[nodiscard]] std::expected<TileModificationList, StarException>
    force_apply_tile_modifications(TileModificationList const& modificationList,
                                   bool allowEntityOverlap);

    DungeonId dungeon_id(Vec2I const& pos) const;

    [[nodiscard]] std::expected<bool, StarException> is_player_modified(RectI const& region) const;

    [[nodiscard]] std::expected<ItemDescriptor, StarException>
    collect_liquid(List<Vec2I> const& tilePositions, LiquidId liquidId);

    [[nodiscard]] std::expected<bool, StarException>
    place_dungeon(String const& dungeonName, Vec2I const& position,
                  std::optional<DungeonId> dungeonId = {}, bool forcePlacement = true);

    [[nodiscard]] std::expected<void, StarException>
    add_biome_region(Vec2I const& position, String const& biomeName, String const& subBlockSelector,
                     int width);
    [[nodiscard]] std::expected<void, StarException> expand_biome_region(Vec2I const& position,
                                                                         int newWidth);

    // queue generation of the sectors that will be needed to insert or
    // expand a biome region in order to spread processing over time
    [[nodiscard]] std::expected<bool, StarException> pregenerate_add_biome(Vec2I const& position,
                                                                           int width);
    [[nodiscard]] std::expected<bool, StarException> pregenerate_expand_biome(Vec2I const& position,
                                                                              int newWidth);

    // set the biome at the given position to be the environment biome for the layer
    [[nodiscard]] std::expected<void, StarException>
    set_layer_environment_biome(Vec2I const& position);

    // for terrestrial worlds only. updates the planet type in the celestial as well as local
    // world parameters along with the primary biome and the weather pool
    [[nodiscard]] std::expected<void, StarException>
    set_planet_type(String const& planetType, String const& primaryBiomeName);

    // Force the current weather to a specific index from the world's weather pool
    [[nodiscard]] std::expected<void, StarException> set_weather_index(std::size_t weatherIndex,
                                                                       bool force = false);
    // Force the current weather to a specific weather type by name
    [[nodiscard]] std::expected<void, StarException> set_weather(String const& weatherName,
                                                                 bool force = false);
    [[nodiscard]] std::expected<void, StarException>
    set_weather(Vec2F const& position, String const& weatherName, bool force = false);

    // Returns the list of weather names available in this world
    [[nodiscard]] std::expected<StringList, StarException> weather_list() const;
    [[nodiscard]] std::expected<StringList, StarException>
    weather_list(Vec2F const& position) const;

    // used to notify the universe server that the celestial planet type has changed
    std::optional<std::pair<String, String>> pull_new_planet_type();
private:
    friend struct WorldReplayAccess;
    friend struct WorldServerTestAccess;
    friend class LiquidWorld;
    friend class FallingBlocksWorld;
    friend class DungeonPlacementMap;
    friend class DungeonGeneratorWorld;
    friend class WorldGenerator;

    enum class UpdateTiming {
        Wiring,
        Liquid,
        FallingBlocks,
        BlockDamage,
        StorageTick,
        StorageGenerate,
        Environment,
        Count
    };
    enum class ProcessingLimit { Liquid, StorageGenerate, Count };

    explicit WorldServer(Root& root);
    [[nodiscard]] std::expected<void, StarException> refresh_physics_();
    void set_liquid_rates_();

    struct DungeonActor {
        Vec2F position;
        bool npc;
        Json variant;
    };
    struct DungeonPopulation {
        std::list<DungeonActor> waiting;
        bool activating = false;
    };
    [[nodiscard]] std::expected<void, StarException>
    activate_dungeon_actors_(WorldStorage::Sector const& sector, bool single);

    struct Metadata {
        WorldStructure centralStructure;
        Vec2F playerStart;
        bool adjustPlayerStart = false;
        bool respawnInWorld = false;
        JsonObject worldProperties;
        HashMap<DungeonId, float> dungeonIdGravity;
        HashMap<DungeonId, bool> dungeonIdBreathable;
        StableHashSet<DungeonId> protectedDungeonIds;
        // Ordered for replay and save snapshots; nodes stay stable across nested generation.
        std::map<WorldStorage::Sector, DungeonPopulation> dungeonActors;
        JsonArray stored_actors() const;
    };

    struct WorldPersistence {
        std::unique_ptr<WorldStorage> storage;
        std::chrono::microseconds actorBudget{};
        std::chrono::microseconds generationBudget{};
        bool asyncGeneration = true;
        std::size_t firstViewer = 0;
        bool saveRequested = false;

        void mark_ready() {
            initialized_ = true;
        }
        bool begin_close() {
            return !std::exchange(closeAttempted_, true);
        }
        bool closing() const {
            return closeAttempted_;
        }
        [[nodiscard]] std::expected<void, StarException>
        finish_close(WorldServer const& world, ContentSnapshot const& content,
                     std::optional<StarException> error);
        [[nodiscard]] std::expected<void, StarException>
        read_metadata(Root& root, ContentSnapshot const& content, Metadata& state,
                      std::shared_ptr<WorldTemplate>& worldTemplate, Spawner& spawner);
        [[nodiscard]] std::expected<void, StarException>
        write_metadata(ContentSnapshot const& content, Metadata const& state,
                       WorldTemplate const& worldTemplate, Spawner const& spawner,
                       bool autosave = false);
        [[nodiscard]] std::expected<void, StarException> sync(WorldServer const& world,
                                                              ContentSnapshot const& content);
        [[nodiscard]] std::expected<WorldChunks, StarException>
        read_chunks(WorldServer const& world, ContentSnapshot const& content);

        bool adaptive_generation() const {
            return asyncGeneration && generationBudget.count() != 0;
        }
        void observe_tick(std::chrono::steady_clock::duration elapsed,
                          std::chrono::duration<double> interval);
        [[nodiscard]] std::chrono::steady_clock::duration
        terrain_allowance(std::chrono::steady_clock::duration headroom) const;
        [[nodiscard]] std::expected<void, StarException>
        update(WorldServer& world, std::chrono::steady_clock::time_point tickStart,
               std::chrono::duration<double> interval);
        [[nodiscard]] std::expected<bool, StarException>
        signal_region(RectI const& region, bool generatingDungeon,
                      WorldStorage::Interest interest = WorldStorage::Interest::Required);
        [[nodiscard]] std::expected<void, StarException> generate_region(RectI const& region);
        [[nodiscard]] std::expected<bool, StarException> region_active(RectI const& region);
    private:
        static constexpr int FULL_SHARE = 16;
        int terrainShare_ = FULL_SHARE;
        bool closeAttempted_ = false;
        bool initialized_ = false;
    };

    struct WorldReplication {
        using Sector = ServerTileSectorArray::Sector;
        struct Changes {
            HashSet<Vec2I> tiles;
            HashSet<Vec2I> liquids;
            HashSet<std::pair<Vec2I, TileLayer>> damage;
            bool sealed = false;
        };
        struct Subscription {
            HashSet<ConnectionId> observers;
            std::weak_ptr<Changes> open;
        };
        // Retain identities, never entities, between simulation steps.
        struct Window {
            RectI region;
            std::uint64_t revision;
            std::vector<EntityHandle> handles;
        };
        struct Visibility {
            SmallList<std::shared_ptr<Window const>, 2> windows;
            std::vector<EntityHandle> merged;

            std::vector<EntityHandle> const& handles() const {
                return windows.size() == 1 ? windows.front()->handles : merged;
            }
        };
        struct ClientInfo {
            [[nodiscard]] static std::expected<std::shared_ptr<ClientInfo>, StarException>
            create(Root& root, ConnectionId clientId, InterpolationTracker const& tracker);
            ClientInfo(ConnectionId clientId, InterpolationTracker const& tracker);

            bool needs_damage_notification(RemoteDamageNotification const& rdn) const;
            bool masks_protection(DungeonId dungeonId) const;
            void start_permissions(WorldStartPacket& packet) const;
            void set_permission(WorldPermissionType permission, bool granted,
                                StableHashSet<DungeonId> const& protectedIds);

            ConnectionId clientId;
            OperationOrigin const origin;
            ClientSubWorldId subWorldId;
            std::uint64_t skyNetVersion;
            std::uint64_t weatherNetVersion;
            std::optional<String> weatherDomain;
            std::shared_ptr<WorldClientState> clientState;
            bool pendingForward;
            bool started;
            bool detached = false;
            bool invalidPlayer = false;
            bool local;
            bool admin;
            WorldPermissions permissions;
            bool allows(WorldPermissionType permission) const {
                return admin || permissions.allows(permission);
            }

            List<std::shared_ptr<Packet>> outgoingPackets;

            // All slave entities for which the player should be knowledgable about.
            HashMap<EntityId, std::uint64_t> clientSlavesNetVersion;
            void forget_replica(EntityId id);
            bool admit_delta(std::size_t bytes);
            std::size_t queuedDeltaBytes = 0;
            HashMap<EntityId, std::chrono::steady_clock::time_point> oversizedRetries;
            std::shared_ptr<Visibility const> visibility;

            // One reference per dirty sector and subscription epoch, not per edit.
            List<std::shared_ptr<Changes>> pendingChanges;
            HashSet<ServerTileSectorArray::Sector> pendingSectors;
            HashSet<ServerTileSectorArray::Sector> activeSectors;

            InterpolationTracker interpolationTracker;
        };

        struct ClientEntityReply {
            ConnectionId requester;
            Uuid requestUuid;
        };
        struct PendingEntityReply {
            ConnectionId expectedSender;
            std::variant<ClientEntityReply, RpcPromiseKeeper<Json>> destination;
        };

        // One completed simulation step, shared by all observers. Never retained on error.
        struct Batch {
            struct Delta {
                std::shared_ptr<Packet> packet;
                std::optional<ConnectionId> lastObserver;
            };
            HashMap<Vec2I, Delta> tiles;
            HashMap<Vec2I, Delta> liquids;
            HashMap<std::pair<Vec2I, TileLayer>, Delta> damage;
            SimulationBatches batches;
            struct Candidates {
                std::shared_ptr<Visibility const> visibility;
                std::vector<std::shared_ptr<Entity>> live;
                std::uint64_t checked = 0;
            };
            using WindowKey = std::pair<Vec2I, Vec2I>;
            HashMap<WindowKey, std::shared_ptr<Window const>> windows;
            HashMap<SmallList<WindowKey, 2>, Candidates> views;
            struct DepartureQuery {
                HashMap<EntityId, std::uint64_t> const& versions;
                HashSet<EntityId>& ids;
            };
            [[nodiscard]] std::expected<std::reference_wrapper<Candidates const>, StarException>
            visible_entities(EntityMap& entities, List<RectI> const& regions,
                             std::shared_ptr<Visibility const> const& previous,
                             std::optional<DepartureQuery> departures = {});
            using Cursor = std::pair<EntityId, std::uint64_t>;
            struct Advance {
                EntityId id;
                std::size_t bytes;
                std::uint64_t from;
                std::uint64_t to;
            };
            struct OwnerUpdates {
                // The first observer's ordered writes, including empty deltas.
                std::vector<Advance> advances;
                std::shared_ptr<Packet> first;
                HashMap<List<Cursor>, std::shared_ptr<Packet>> groups;
            };
            struct Protocol {
                HashMap<EntityId, std::pair<std::shared_ptr<EntityCreatePacket>, std::uint64_t>>
                    creates;
                HashMap<Cursor, std::pair<ByteArray, std::uint64_t>> states;
                OwnerUpdates server;
                HashMap<ConnectionId, OwnerUpdates> forwarded;
            };
            HashMap<NetCompatibilityRules, Protocol> protocols;
            List<ConnectionId> forwarding;
            std::shared_ptr<Packet> step;
            HashMap<ServerTileSectorArray::Sector, std::shared_ptr<TileArrayUpdatePacket>> sectors;
            std::shared_ptr<EntityFactory const> entityFactory;
        };

        OrderedHashMap<ConnectionId, std::shared_ptr<ClientInfo>> clients;
        HashMap<Sector, Subscription> subscriptions;
        [[nodiscard]] std::expected<void, StarException>
        update_interest(ClientInfo& client, ByteArray const& delta, EntityMap const& entities,
                        ServerTileSectorArray const& tiles, PacketFailure& failure);
        std::uint64_t membershipRevision = 0;
        GameTimer entityUpdateTimer;
        HashMap<Uuid, PendingEntityReply> replies;
        EntityMessagePromiseQueue<std::pair<ConnectionId, Uuid>> promises;

        [[nodiscard]] std::expected<bool, StarException>
        admit(WorldServer& world, ConnectionId clientId, Vec2F const& playerStart, bool isLocal,
              bool isAdmin, NetCompatibilityRules netRules, ClientSubWorldId subWorldId,
              WorldPermissions permissions);
        [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
        disconnect(ConnectionId clientId, ClientInfo& info);
        [[nodiscard]] std::expected<List<std::shared_ptr<Packet>>, StarException>
        take_packets(WorldServer& world, ConnectionId clientId);
        Uuid register_reply(RandomService& random, PendingEntityReply reply);
        [[nodiscard]] std::expected<void, StarException> drain_replies(Logger& logger);
        [[nodiscard]] std::expected<void, StarException> queue_damage(DamageManager& damage);
        [[nodiscard]] std::expected<void, StarException> retire_entity(Entity& entity, bool andDie);
        void queue_tile(ServerTileSectorArray const& tiles, Vec2I const& pos);
        void queue_tile_damage(ServerTileSectorArray const& tiles, Vec2I const& pos,
                               TileLayer layer);
        void queue_liquid(ServerTileSectorArray const& tiles, Vec2I const& pos);
        [[nodiscard]] std::expected<void, StarException>
        flush(WorldServer& world, ContentSnapshot const& content, float dt);
        [[nodiscard]] std::expected<void, StarException>
        queue_update(WorldServer& world, ContentSnapshot const& content, ConnectionId clientId,
                     bool sendRemoteUpdates, List<RectI> const& monitoringRegions, Batch& batch);
    private:
        void unsubscribe_(ConnectionId client, Sector sector);
        std::optional<std::reference_wrapper<Changes>> changes_(Sector sector);
        [[nodiscard]] static std::expected<void, StarException>
        queue_tiles_(ClientInfo& client, WorldStorage const& storage,
                     ServerTileSectorArray const& tiles, Batch& batch);
        [[nodiscard]] std::expected<void, StarException>
        queue_entities_(ClientInfo& client, ContentSnapshot const& content, EntityMap& entities,
                        bool sendRemoteUpdates, List<RectI> const& monitoringRegions, Batch& batch);
    };

    struct IncomingBatch;
    [[nodiscard]] std::expected<void, StarException>
    receive_entity_create_(IncomingBatch& batch, EntityCreatePacket const& incoming);
    [[nodiscard]] std::expected<void, StarException>
    receive_entity_message_(IncomingBatch& batch,
                            std::shared_ptr<EntityMessagePacket> entityMessagePacket);
    [[nodiscard]] std::expected<void, StarException>
    receive_entity_response_(IncomingBatch& batch,
                             std::shared_ptr<EntityMessageResponsePacket> responsePacket);

    OperationOrigin client_operation_(WorldReplication::ClientInfo const& client,
                                      EntityId playerId) const;
    std::optional<std::reference_wrapper<WorldReplication::ClientInfo const>>
    origin_client_(OperationOrigin const& origin) const;
    [[nodiscard]] std::expected<bool, StarException>
    add_client_(ConnectionId clientId, SpawnTarget const& spawnTarget, bool isLocal, bool isAdmin,
                NetCompatibilityRules netRules, ClientSubWorldId subWorldId,
                WorldPermissions permissions);

    using ServerTileGetter =
        std::function<std::expected<std::reference_wrapper<ServerTile const>, StarException>(
            Vec2I)>;

    [[nodiscard]] std::expected<void, StarException> init_universe_settings_(
        std::optional<std::reference_wrapper<UniverseSettings const>> catalogSource);
    [[nodiscard]] std::expected<void, StarException> init_(ContentSnapshot const& content,
                                                           bool firstTime);

    // Parse each field on first actual use, retaining the configured interval as
    // the elapsed tick count when this step matches its interval and offset.
    [[nodiscard]] std::expected<std::optional<unsigned>, StarException>
    should_run_this_step_(UpdateTiming timingConfiguration);
    bool timing_matches_step_(Vec2U const& timing) const;
    [[nodiscard]] std::expected<std::optional<std::uint64_t>, StarException>
    processing_limit_(ProcessingLimit limitConfiguration);

    [[nodiscard]] std::expected<TileModificationList, StarException> do_apply_tile_modifications_(
        ContentSnapshot const& content, TileModificationList const& modificationList,
        bool allowEntityOverlap, bool ignoreTileProtection = false, bool updateNeighbors = true);

    struct PreparedMaterialInstallation {
        MaterialHue hue{};
        CollisionKind collision{CollisionKind::None};
        bool blocksLiquid{};
    };
    [[nodiscard]] std::expected<PreparedMaterialInstallation, StarException>
    prepare_material_installation_(ServerTile const& tile, PlaceMaterial const& placement,
                                   MaterialDatabase const& materials) const;
    void install_material_(ServerTile& tile, Vec2I const& pos, PlaceMaterial const& placement,
                           PreparedMaterialInstallation const& prepared);

    enum class TileSwapResult { Rejected, DamageOnly, Replaced };
    [[nodiscard]] std::expected<TileSwapResult, StarException>
    replace_tile_(ContentSnapshot const& content, Vec2I pos, PlaceMaterial const& placement,
                  TileDamage const& tileDamage, bool applyDamage);

    enum class LiquidModificationResult { Blocked, ProtectedSource, Applied };
    [[nodiscard]] std::expected<LiquidModificationResult, StarException>
    modify_liquid_(ServerTile& tile, Vec2I const& pos, LiquidId liquid, float quantity,
                   bool additive, MaterialDatabase const& materials);
    void update_liquid_(ServerTile& tile, Vec2I const& pos, LiquidId liquid, float level,
                        float pressure);

    [[nodiscard]] std::expected<void, StarException>
    update_entities_(float dt, std::pmr::vector<EntityHandle>& toRemove);
    [[nodiscard]] std::expected<void, StarException> discard_replica_(EntityHandle handle);
    [[nodiscard]] std::expected<void, StarException> commit_removal_(EntityHandle handle,
                                                                     bool andDie);
    [[nodiscard]] std::expected<void, StarException> update_damage_and_wiring_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_environment_(float dt);
    [[nodiscard]] std::expected<void, StarException> update_blocks_(ContentSnapshot const& content,
                                                                    float dt);
    [[nodiscard]] std::expected<void, StarException>
    update_damaged_blocks_(ContentSnapshot const& content, float dt);

    // Check for any newly broken entities in this rect
    [[nodiscard]] std::expected<void, StarException> check_entity_breaks_(RectF const& rect);

    [[nodiscard]] std::expected<Vec2F, StarException>
    find_player_start_(std::optional<Vec2F> firstTry = {});
    [[nodiscard]] std::expected<Vec2F, StarException> find_player_space_start_(float targetX);
    [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
    unique_spawn_position_(SpawnTargetUniqueEntity const& uniqueId) const;
    [[nodiscard]] std::expected<float, StarException>
    gravity_from_tile_(ServerTile const& tile) const;

    bool is_floating_dungeon_world_() const;
    [[nodiscard]] std::expected<void, StarException>
    trigger_terraform_regions_(List<RectI> const& regions);
    [[nodiscard]] std::expected<bool, StarException>
    signal_biome_regions_(List<RectI> const& regions);

    [[nodiscard]] std::expected<void, StarException> setup_force_regions_();
    struct WeatherDomains {
        StringMap<std::shared_ptr<ServerWeather>> domains;
        std::shared_ptr<ServerWeather> empty;
    };
    [[nodiscard]] std::expected<WeatherDomains, StarException>
    prepare_weather_domains_(List<WorldTemplate::WeatherDomain> const& definitions,
                             bool preserveNonSurface) const;
    void commit_weather_domains_(WeatherDomains&& weather);
    std::shared_ptr<ServerWeather> weather_for_domain_(std::optional<String> const& domain) const;
    [[nodiscard]] std::expected<std::shared_ptr<ServerWeather>, StarException>
    weather_at_(Vec2F const& position) const;
    std::shared_ptr<ServerWeather> surface_weather_() const;

    Json serverConfig_;

    WorldScene<ServerTileSectorArray> worldState_;
    Metadata metadata_;
    StringMap<WorldPropertyListener> worldPropertyListeners_;

    std::optional<std::pair<String, String>> newPlanetType_;

    std::shared_ptr<UniverseSettings> universeSettings_;

    ServerTileGetter tileGetterFunction_;
    WorldPersistence persistence_;
    WorldServerFidelity fidelity_ = WorldServerFidelity::Medium;
    Json fidelityConfig_;
    // Json objects are immutable; identity detects replacement without comparing
    // the full configuration on every WorldServerThread tick.
    std::optional<std::reference_wrapper<JsonObject const>> fidelityConfigIdentity_;
    std::array<std::optional<Vec2U>, static_cast<std::size_t>(UpdateTiming::Count)> updateTimings_;
    std::array<std::optional<std::optional<std::uint64_t>>,
               static_cast<std::size_t>(ProcessingLimit::Count)>
        processingLimits_;

    HashSet<Vec2I> damagedBlocks_;
    // Only lethal client hits awaiting the block recovery tick, never every tile.
    HashMap<std::pair<Vec2I, TileLayer>, OperationOrigin> lethalOrigins_;
    struct Repair {
        MaterialId material;
        ModId mod;
        std::expected<TileDamageStatus, StarException> status;
    };
    std::vector<Repair> repairScratch_;
    std::shared_ptr<DamageManager> damageManager_;
    WireProcessor wireProcessor_;
    WorldScripts scripts_;

    mutable CellularLightIntensityCalculator lightIntensityCalculator_;

    StringMap<std::shared_ptr<ServerWeather>> weatherDomains_;
    std::shared_ptr<ServerWeather> emptyWeather_;

    std::shared_ptr<Clock> referenceClock_;

    CollisionGenerator collisionGenerator_;

    WorldReplication replication_;
    GameTimer tileEntityBreakCheckTimer_;

    // Both physics facades use this pair, including when called outside a tick.
    std::uint64_t physicsPublication_ = 0;
    std::shared_ptr<MaterialDatabase const> physicsMaterials_;
    std::shared_ptr<LiquidsDatabase const> physicsLiquids_;
    std::shared_ptr<LiquidCellEngine<LiquidId>> liquidEngine_;
    std::shared_ptr<FallingBlocksAgent> fallingBlocksAgent_;
    std::shared_ptr<Spawner> spawner_;

    WorldSimulation simulation_;
    SimulationBatches motionBatches_;
    std::optional<platformer_a_star::NavigationQueue> navigation_;
    SimulationExecutor executor_;

    bool needsGlobalBreakCheck_ = false;

    bool generatingDungeon_ = false;
    bool tileProtectionEnabled_ = true;

    List<PhysicsForceRegion> forceRegions_;

    String worldId_;

    GameTimer expiryTimer_;
};

// Narrow inspection boundary for deterministic replay. It exposes only
// checkpointable state and rejects a world with externally owned live work.
struct WorldReplayAccess {
    // Wall time cannot decide which entities exist at a replay checkpoint.
    static std::expected<void, StarException> update(WorldServer& world, float dt) {
        auto& budget = world.persistence_.actorBudget;
        auto previous = std::exchange(budget, std::chrono::microseconds{});
        auto& generation = world.persistence_.generationBudget;
        auto previousGeneration = std::exchange(generation, std::chrono::microseconds{});
        auto result = world.update(dt);
        generation = previousGeneration;
        budget = previous;
        return result;
    }
    static ServerTileSectorArray const& tiles(WorldServer const& world) {
        return *world.worldState_.tiles;
    }
    static EntityMap const& entities(WorldServer const& world) {
        return *world.worldState_.entities;
    }
    static Sky const& sky(WorldServer const& world) {
        return *world.worldState_.sky;
    }
    static Sky& sky(WorldServer& world) {
        return *world.worldState_.sky;
    }
    static std::uint64_t step(WorldServer const& world) {
        return world.worldState_.current_step();
    }
    static double elapsed(WorldServer const& world) {
        return world.worldState_.elapsed();
    }
    static void restore_clock(WorldServer& world, std::uint64_t step, double elapsed) {
        world.worldState_.reset_clock(step, elapsed);
    }
    static std::uint64_t publication(WorldServer const& world);
    static bool spawning_enabled(WorldServer const& world);
    static bool tile_protection_enabled(WorldServer const& world) {
        return world.tileProtectionEnabled_;
    }
    static std::size_t client_count(WorldServer const& world) {
        return world.replication_.clients.size();
    }
    static std::size_t script_context_count(WorldServer const& world) {
        return world.scripts_.contexts.size();
    }
    static std::size_t script_callback_count(WorldServer const& world) {
        return world.scripts_.callbacks.size();
    }
    static bool has_pending_timers(WorldServer const& world) {
        return world.simulation_.has_pending_timers();
    }
    static std::vector<float> timer_remaining(WorldServer const& world) {
        return world.simulation_.timer_remaining();
    }
    static std::vector<std::pair<std::uint32_t, std::uint32_t>>
    loaded_sectors(WorldServer const& world) {
        auto sectors = world.worldState_.tiles->loaded_sectors();
        std::sort(sectors.begin(), sectors.end(), [](auto const& a, auto const& b) {
            if (a[0] != b[0])
                return a[0] < b[0];
            return a[1] < b[1];
        });
        std::vector<std::pair<std::uint32_t, std::uint32_t>> result;
        result.reserve(sectors.size());
        for (auto const& sector : sectors)
            result.emplace_back(static_cast<std::uint32_t>(sector[0]),
                                static_cast<std::uint32_t>(sector[1]));
        return result;
    }
    static std::expected<ByteArray, StarException> capture_storage(WorldServer const& world) {
        if (!world.persistence_.storage)
            return std::unexpected(WorldServerException("World storage is unavailable"));
        return world.persistence_.storage->capture_replay_state();
    }
    static std::expected<void, StarException>
    restore_storage(WorldServer& world,
                    std::vector<std::pair<std::uint32_t, std::uint32_t>> const& sectors,
                    ByteArray const& state) {
        if (!world.persistence_.storage)
            return std::unexpected(WorldServerException("World storage is unavailable"));
        List<Vec2S> target;
        target.reserve(sectors.size());
        for (auto const& [x, y] : sectors)
            target.emplace_back(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
        return world.persistence_.storage->restore_replay_sectors(target, state);
    }
    static std::expected<ByteArray, StarException> capture_liquid(WorldServer const& world) {
        if (!world.liquidEngine_)
            return std::unexpected(WorldServerException("Liquid engine is unavailable"));
        return world.liquidEngine_->capture_replay_state();
    }
    static std::expected<void, StarException> restore_liquid(WorldServer& world,
                                                             ByteArray const& state) {
        if (!world.liquidEngine_)
            return std::unexpected(WorldServerException("Liquid engine is unavailable"));
        return world.liquidEngine_->restore_replay_state(state);
    }
    static std::expected<ByteArray, StarException> capture_falling(WorldServer const& world) {
        if (!world.fallingBlocksAgent_)
            return std::unexpected(WorldServerException("Falling blocks agent is unavailable"));
        return world.fallingBlocksAgent_->capture_replay_state();
    }
    static std::expected<void, StarException> restore_falling(WorldServer& world,
                                                              ByteArray const& state) {
        if (!world.fallingBlocksAgent_)
            return std::unexpected(WorldServerException("Falling blocks agent is unavailable"));
        return world.fallingBlocksAgent_->restore_replay_state(state);
    }
    static std::expected<Json, StarException> metadata(WorldServer const& world) {
        auto central = world.metadata_.centralStructure.store();
        if (!central)
            return central;
        JsonArray protectedDungeons;
        auto protectedIds = world.metadata_.protectedDungeonIds.values();
        std::sort(protectedIds.begin(), protectedIds.end());
        protectedDungeons.reserve(protectedIds.size());
        for (auto id : protectedIds)
            protectedDungeons.push_back(Json(static_cast<unsigned>(id)));
        auto gravityPairs = world.metadata_.dungeonIdGravity.pairs();
        std::sort(gravityPairs.begin(), gravityPairs.end(),
                  [](auto const& a, auto const& b) { return a.first < b.first; });
        JsonArray gravity;
        gravity.reserve(gravityPairs.size());
        for (auto const& [id, value] : gravityPairs)
            gravity.push_back(
                JsonArray{Json(static_cast<unsigned>(id)), Json(static_cast<double>(value))});
        auto breathablePairs = world.metadata_.dungeonIdBreathable.pairs();
        std::sort(breathablePairs.begin(), breathablePairs.end(),
                  [](auto const& a, auto const& b) { return a.first < b.first; });
        JsonArray breathable;
        breathable.reserve(breathablePairs.size());
        for (auto const& [id, value] : breathablePairs)
            breathable.push_back(JsonArray{Json(static_cast<unsigned>(id)), Json(value)});
        JsonObject snapshot{
            {"playerStart", json_from_vec2f(world.metadata_.playerStart)},
            {"respawnInWorld", world.metadata_.respawnInWorld},
            {"adjustPlayerStart", world.metadata_.adjustPlayerStart},
            {"centralStructure", std::move(*central)},
            {"protectedDungeonIds", std::move(protectedDungeons)},
            {"worldProperties", world.metadata_.worldProperties},
            {"spawningEnabled", spawning_enabled(world)},
            {"tileProtectionEnabled", tile_protection_enabled(world)},
            {"dungeonIdGravity", std::move(gravity)},
            {"dungeonIdBreathable", std::move(breathable)},
        };
        if (!world.metadata_.dungeonActors.empty())
            snapshot.set("dungeonActors", world.metadata_.stored_actors());
        return Json(std::move(snapshot));
    }
    static std::expected<Json, StarException> weather(WorldServer const& world) {
        auto describe = [](ServerWeather& weather) -> std::expected<Json, StarException> {
            auto active = weather.active_weather();
            if (!active)
                return std::unexpected(std::move(active.error()));
            return Json(
                JsonObject{{"active", *active ? Json(**active) : Json()},
                           {"intensity", Json(static_cast<double>(weather.weather_intensity()))},
                           {"wind", Json(static_cast<double>(weather.wind()))}});
        };
        JsonObject result;
        for (auto const& [name, domain] : world.weatherDomains_) {
            if (!domain)
                continue;
            auto described = describe(*domain);
            if (!described)
                return described;
            result[name] = std::move(*described);
        }
        if (world.emptyWeather_) {
            auto described = describe(*world.emptyWeather_);
            if (!described)
                return described;
            result[""] = std::move(*described);
        }
        return Json(result);
    }
    static bool weather_pristine(WorldServer const& world) {
        auto check = [](std::shared_ptr<ServerWeather> const& domain) {
            if (!domain)
                return true;
            auto active = domain->active_weather();
            return active && !*active && domain->weather_intensity() == 0.0f &&
                   domain->wind() == 0.0f;
        };
        for (auto const& [name, domain] : world.weatherDomains_) {
            if (!check(domain))
                return false;
        }
        return check(world.emptyWeather_);
    }
};

}  // namespace Star

export module star.world_server;

export namespace Star {
using ::Star::Player;
using ::Star::WorldTemplate;
using ::Star::Sky;
using ::Star::ServerWeather;
using ::Star::SkyParameters;
using ::Star::DamageManager;
using ::Star::WireProcessor;
using ::Star::EntityMap;
using ::Star::WorldStorage;
using ::Star::FallingBlocksAgent;
using ::Star::DungeonDefinition;
using ::Star::WorldServer;
using ::Star::TileEntity;
using ::Star::UniverseSettings;
using ::Star::UniverseServer;
using ::Star::WorldServerExceptionTag;
using ::Star::WorldServerException;
using ::Star::WorldServerFidelity;
using ::Star::WORLD_SERVER_FIDELITY_NAMES;
using ::Star::WorldReplayAccess;
}  // namespace Star
