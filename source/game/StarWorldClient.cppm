module;
import std;
import star.type_identity;
import star.casting;
import star.format;
import star.json;
import star.string;
import star.string_view;
import star.list;
import star.vector;
import star.rect;
import star.thread;
import star.map;
import star.set;
import star.hash;
import star.rpc_promise;
import star.uuid;
import star.random;
import star.curve25519;
import star.worker_pool;
import star.logging;
import star.lua;
import star.net_compatibility;
import star.game_types;
import star.message_types;
import star.entity_message_promise_queue;
import star.material_types;
import star.liquid_types;
import star.collision_block;
import star.tile_damage;
import star.tile_modification;
import star.tile_entity;
import star.collision_generator;
import star.world_tiles;
import star.force_regions;
import star.world_parameters;
import star.item_descriptor;
import star.light_source;
import star.entity;
import star.damage_types;
import star.entity_registry;
import star.interaction_types;
import star.interactive_entity;
import star.world_geometry;
import star.wiring;
import star.lua_components;
import star.world;
import star.world_simulation;
import star.simulation_boundary;
import star.simulation_batches;
import star.simulation_graph;
import star.world_scripts;
import star.world_structure;
import star.game_timers;
import star.interpolation_tracker;
import star.directives;
import star.drawable;
import star.particle;
import star.entity_rendering_types;
import star.entity_rendering;
import star.cellular_lighting;
import star.world_render_data;
import star.chat_action;
import star.ambient;

namespace Star {

class Root;
struct WorldServices;
class Assets;
class ContentSnapshot;

struct Biome;
class WorldTemplate;
class TileDrawer;
class Sky;
class Parallax;
class LuaRoot;
class DamageManager;
class EntityMap;
class EntityFactory;
class ParticleManager;
class UniverseClient;
class Player;
class Item;
class ClientContext;
class PlayerStorage;
struct OverheadBar;

class MaterialDatabase;
class LiquidsDatabase;
class WorldClientState;
class ClientWeather;
struct Packet;
struct WorldStartPacket;
class ItemDatabase;
struct EntityCreatePacket;
struct EntityUpdateSetPacket;
struct EntityDestroyPacket;
struct TileModificationFailurePacket;
struct DamageNotificationPacket;
struct EntityMessagePacket;
struct EntityMessageResponsePacket;
struct EntityInteractResultPacket;
struct FindUniqueEntityResponsePacket;

// Gather a stable client tile snapshot into the calculator's current region.
// The caller excludes tile mutation until all borrowed parallel work completes.
// Wrapped tile images are retained even when the calculation spans a full world.
[[nodiscard]] std::expected<void, StarException>
gather_client_lighting_tiles(CellularLightingCalculator& calculator,
                             ClientTileSectorArray const& tiles, WorkerPool& workers,
                             MaterialDatabase const& materials, LiquidsDatabase const& liquids,
                             Vec3F const& environmentLight, float undergroundLevel);

void submit_client_lighting_sources(CellularLightingCalculator& calculator,
                                    WorldGeometry const& geometry,
                                    std::span<LightSource const> lights, bool newLighting);

struct WorldClientExceptionTag {
    static constexpr std::string_view name() {
        return "WorldClientException";
    }
};
using WorldClientException = StarError<WorldClientExceptionTag, StarException>;

// Tick-owned integrals, ordered as direction, magnitude and signed wind time.
// Display sampling only reads the two fixed-size endpoints.
struct ParallaxWindTime {
    void begin_update(double epoch) {
        previous = current;
        lastEpoch = epoch;
    }

    void update(double epoch, float wind) {
        if (lastEpoch && epoch >= *lastEpoch) {
            double elapsed = epoch - *lastEpoch;
            current += Vec3D(wind > 0.0f ? 1.0 : -1.0, std::abs(wind), wind) * elapsed;
        } else {
            previous = current;
        }
        lastEpoch = epoch;
    }

    Vec3D sample(float alpha) const {
        return previous + std::clamp(static_cast<double>(alpha), 0.0, 1.0) * (current - previous);
    }

    void reset_presentation() {
        previous = current;
    }

    Vec3D previous;
    Vec3D current;
    std::optional<double> lastEpoch;
};

// Pending, completed and displayed maps rotate ownership without copying. A
// recycled completed map is not fresh until publish succeeds again.
// WorldClient protects every operation with its map mutex; display borrowing
// must have ended before take exchanges the previous displayed storage.
struct ClientLightingResult {
    void publish(Lightmap& pending, Vec2I position) {
        lightMap.swap(pending);
        minPosition = position;
        ready = true;
    }

    bool take(Lightmap& output, Vec2I& position) {
        if (!ready)
            return false;
        lightMap.swap(output);
        position = minPosition;
        ready = false;
        return true;
    }

    void reset() {
        ready = false;
    }

    Lightmap lightMap;
    Vec2I minPosition;
    bool ready = false;
};

class WorldClient : public World {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<WorldClient, World>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<WorldClient>();
    }

    using ScriptComponent = LuaEntityScript;

    [[nodiscard]] static std::expected<std::shared_ptr<WorldClient>, StarException>
    create(Root& root, std::shared_ptr<Player> mainPlayer, std::shared_ptr<LuaRoot> luaRoot,
           UniverseClient& universe);
    [[nodiscard]] static std::expected<std::shared_ptr<WorldClient>, StarException>
    create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe);
    [[nodiscard]] std::expected<void, StarException> close();
    ~WorldClient() override;

    ConnectionId connection() const override;
    OperationOrigin connection_origin(ConnectionId clientId) const override;
    WorldGeometry geometry() const override;
    std::uint64_t current_step() const override;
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
    [[nodiscard]] std::expected<TileModificationList, StarException>
    replace_tiles(TileModificationList const& modificationList, TileDamage const& tileDamage,
                  bool applyDamage = false) override;
    [[nodiscard]] std::expected<TileModificationList, StarException>
    apply_tile_modifications(TileModificationList const& modifications, bool allowOverlap,
                             EntityId owner, Item const& consumed);
    [[nodiscard]] std::expected<TileModificationList, StarException>
    replace_tiles(TileModificationList const& modifications, TileDamage const& damage,
                  bool applyDamage, EntityId owner, Item const& consumed);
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
    bool has_world_permission(WorldPermissionType permission) const override;
    bool is_tile_protected(Vec2I const& pos) const override;
    [[nodiscard]] std::expected<StringMap<LuaCallbacks>, StarException>
    lua_thread_callbacks() const override;

    // Is this WorldClient properly initialized in a world
    bool in_world() const;

    bool is_headless() const;
    ClientSubWorldId sub_world_id() const;

    bool in_space() const;
    bool flying() const;

    // Changes focus without respawning either player.
    void set_main_player(std::shared_ptr<Player> player);
    // Hold new item requests until the previous replies have arrived.
    [[nodiscard]] bool main_player_handoff_pending() const;
    [[nodiscard]] bool prepare_main_player_handoff();
    void cancel_main_player_handoff();
    [[nodiscard]] std::expected<void, StarException>
    add_secondary_player(std::shared_ptr<Player> const& player);

    bool main_player_dead() const;
    [[nodiscard]] std::expected<void, StarException> revive_main_player();
    bool respawn_in_world() const;
    void set_respawn_in_world(bool respawnInWorld);

    std::int64_t latency() const;

    [[nodiscard]] std::expected<void, StarException> resend_entity(EntityId entityId);
    [[nodiscard]] std::expected<void, StarException> remove_entity(EntityId entityId, bool andDie);

    std::shared_ptr<WorldTemplate const> current_template() const;
    void set_template(Json newTemplate);
    std::shared_ptr<Sky const> current_sky() const;

    void dim_world();
    bool interactive_highlight_mode() const;
    void set_interactive_highlight_mode(bool enabled);
    void set_parallax(std::shared_ptr<Parallax> const& newParallax);
    void override_gravity(float gravity);
    void reset_gravity();

    List<EntityId> entity_ids() const override;

    // Disable normal client-side lighting algorithm, everything full brightness.
    bool full_bright() const;
    void set_full_bright(bool fullBright);
    // Disable asynchronous client-side lighting algorithm, run on main thread.
    bool async_lighting() const;
    void set_async_lighting(bool asyncLighting);
    // Spatial log generated collision geometry.
    bool collision_debug() const;
    void set_collision_debug(bool collisionDebug);

    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packets(std::span<std::shared_ptr<Packet> const> packets);
    [[nodiscard]] std::expected<void, StarException>
    handle_incoming_packets(std::initializer_list<std::shared_ptr<Packet>> packets) {
        return handle_incoming_packets(std::span<std::shared_ptr<Packet> const>(packets));
    }
    List<std::shared_ptr<Packet>> get_outgoing_packets();

    // Set the rendering window for this client.
    void set_client_window(RectI window);
    // Sets the client window around the position of the main player.
    void center_client_window_on_player(Vec2U const& windowSize);
    void center_client_window_on_player();
    RectI client_window() const;
    WorldClientState& client_state();
    NetCompatibilityRules net_compatibility_rules() const;

    [[nodiscard]] MessageResponseResult
    receive_message(ConnectionId fromConnection, String const& message, JsonArray const& args);

    std::shared_ptr<WorldClient::ScriptComponent> script_context(String const& contextName);

    [[nodiscard]] std::expected<void, StarException> update(float dt);
    // borderTiles here should extend the client window for border tile
    // calculations.  It is not necessary on the light array.
    [[nodiscard]] std::expected<void, StarException>
    render(WorldRenderData& renderData, unsigned borderTiles,
           std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
           PresentationContext presentation);
    struct EntityRenderSample {
        PresentationContext context;
        Vec2F offset;
    };
    EntityRenderSample sample_entity(Entity const& entity, PresentationContext presentation) const;
    void reset_presentation();
    List<std::shared_ptr<AudioInstance>> pull_pending_audio();
    List<std::shared_ptr<AudioInstance>> pull_pending_music();

    [[nodiscard]] std::expected<bool, StarException>
    player_can_reach_entity(EntityId entityId, bool preferInteractive = true) const;

    void disconnect_all_wires(Vec2I wireEntityPosition, WireNode const& node);
    void wire(Vec2I const& outputPosition, std::size_t outputIndex, Vec2I const& inputPosition,
              std::size_t inputIndex);
    void connect_wire(WireConnection const& output, WireConnection const& input);

    // Functions for sending broadcast messages to other players that can receive them,
    // on completely vanilla servers by smuggling it through a DamageNotification.
    // It's cursed as fuck, but it works.
    bool send_secret_broadcast(StringView broadcast, bool raw = false, bool compress = true);
    [[nodiscard]] std::expected<bool, StarException>
    handle_secret_broadcast(std::shared_ptr<Player> player, StringView broadcast);

    [[nodiscard]] std::expected<List<ChatAction>, StarException> pull_pending_chat_actions();

    WorldStructure const& central_structure() const;

    DungeonId dungeon_id(Vec2I const& pos) const;

    [[nodiscard]] std::expected<bool, StarException>
    collect_liquid(List<Vec2I> const& tilePositions, LiquidId liquidId,
                   std::optional<EntityId> collector = {});

    // Poll when the display has a valid map. Otherwise wait only for work already
    // submitted for this generation, never for a future render to submit it.
    [[nodiscard]] std::expected<bool, StarException> wait_for_lighting(
        std::optional<std::reference_wrapper<WorldRenderData>> renderData = std::nullopt);

    using BroadcastCallback =
        std::function<std::expected<bool, StarException>(std::shared_ptr<Player>, StringView)>;
    BroadcastCallback& broadcast_callback();

    bool should_expire();

    bool pull_requested_destroy();
    void request_destroy();
private:
    friend struct WorldClientTestAccess;
    [[nodiscard]] std::expected<void, StarException> reject_replica_(StarException error,
                                                                     EntityHandle active);
    [[nodiscard]] std::expected<void, StarException>
    create_replica_(EntityCreatePacket const& incoming, ContentSnapshot const& content,
                    std::shared_ptr<EntityFactory const>& entityFactory);
    [[nodiscard]] std::expected<void, StarException>
    update_replicas_(EntityUpdateSetPacket const& incoming);
    [[nodiscard]] std::expected<void, StarException>
    destroy_replica_(EntityDestroyPacket const& incoming);
    [[nodiscard]] std::expected<void, StarException>
    refund_tile_edits_(TileModificationFailurePacket const& incoming,
                       ContentSnapshot const& content,
                       std::shared_ptr<MaterialDatabase const>& materialDatabase,
                       std::shared_ptr<ItemDatabase const>& itemDatabase);
    [[nodiscard]] std::expected<void, StarException>
    receive_damage_notification_(DamageNotificationPacket const& incoming);
    explicit WorldClient(Root& root, UniverseClient& universe);
    [[nodiscard]] std::expected<void, StarException> initialize_config_();
    [[nodiscard]] std::expected<void, StarException> initialize_(ContentSnapshot const& content,
                                                                 std::shared_ptr<Player> mainPlayer,
                                                                 std::shared_ptr<LuaRoot> luaRoot,
                                                                 UniverseClient& universe);
    [[nodiscard]] std::expected<void, StarException> initialize_(ClientSubWorldId subWorldId,
                                                                 UniverseClient& universe);
    std::shared_ptr<VisitableWorldParameters const> directive_parameters_() const;

    using ClientScene = WorldScene<ClientTileSectorArray>;

    struct ClientRenderCallback : RenderCallback {
        explicit ClientRenderCallback(std::optional<std::reference_wrapper<TileDrawer>> drawer,
                                      PresentationContext presentation = PresentationContext(),
                                      float dt = 0.0f, Vec2F offset = {})
            : drawerRef(drawer),
              sampleContext(presentation),
              stepDuration(dt),
              positionOffset(offset) {}
        std::optional<std::reference_wrapper<TileDrawer>> tile_drawer() const override {
            return drawerRef;
        }
        PresentationContext presentation() const override {
            return sampleContext;
        }
        float timestep() const override {
            return stepDuration;
        }
        void clear();
        std::optional<std::reference_wrapper<TileDrawer>> drawerRef;
        PresentationContext sampleContext;
        float stepDuration;
        Vec2F positionOffset;
        [[nodiscard]] std::expected<void, StarException>
        add_drawable(Drawable drawable, EntityRenderLayer renderLayer) override;
        [[nodiscard]] std::expected<void, StarException>
        add_drawables(List<Drawable> drawables, EntityRenderLayer renderLayer,
                      Vec2F translate) override;
        [[nodiscard]] std::expected<void, StarException>
        add_light_source(LightSource lightSource) override;
        void track_light_pose(std::uint64_t epoch) override {
            lightPoses.push_back(epoch);
        }
        [[nodiscard]] std::expected<void, StarException> add_particle(Particle&& particle) override;
        [[nodiscard]] std::expected<void, StarException>
        add_audio(std::shared_ptr<AudioInstance> audio) override;
        [[nodiscard]] std::expected<void, StarException>
        add_tile_preview(PreviewTile preview) override;
        [[nodiscard]] std::expected<void, StarException> add_overhead_bar(OverheadBar bar) override;

        std::optional<std::reference_wrapper<FrameLayers<Drawable>>> drawableTarget;
        List<LightSource> lightSources;
        std::vector<std::uint64_t> lightPoses;
        List<Particle> particles;
        List<std::shared_ptr<AudioInstance>> audios;
        List<PreviewTile> previewTiles;
        List<OverheadBar> overheadBars;
    };

    struct VisualFaults {
        FaultCircuit render;
        FaultCircuit directives;
        FaultCircuit marker;
        FaultCircuit lights;
        FaultCircuit highlight;
    };

    struct VisibleSample : EntityRenderSample {
        // Pin only the cold fault state, never a movable registry row, across callbacks.
        std::shared_ptr<VisualFaults> faults;

        [[nodiscard]] std::expected<void, StarException>
        fail(WorldClient& client, EntityHandle handle, FaultCircuit VisualFaults::* pass,
             std::uint64_t revision, StarException const& error);
    };

    struct EntityPresentation {
        bool continues(Entity const& entity);
        bool unchanged() const {
            return geometry && !geometry->get().pending(sampled);
        }
        void acknowledge();
        EntityRenderSample sample(WorldGeometry const& world, Entity const& entity,
                                  PresentationContext context) const;

        // Borrowed from the pinned entity, never from another movable pool.
        std::optional<std::reference_wrapper<EntityChanges const>> geometry;
        EntityChanges::Cursor sampled;
        std::shared_ptr<VisualFaults> faults;
        std::optional<std::uint64_t> epoch;
        PresentationPosition position;
        float speed = 0;
        bool continuous = false;
        bool hidden = false;
    };

    struct HiddenEntityAudio {
        List<std::shared_ptr<AudioInstance>> loops;
    };

    struct DetachedPlantEffects {
        // Only the collector is used after uninit; the entity is no longer in
        // the map and never receives another update, query, or draw.
        std::shared_ptr<Entity> source;
        EntityId id;
        EntityMode mode;
        std::uint64_t detachedStep;
        bool hidden;
        Directives directive;
    };

    [[nodiscard]] std::expected<void, StarException> collect_detached_plant_effects_();

    struct DetachedProjectileEffects {
        // Detached from lookup/presentation immediately, initialized until its
        // already-started death dispatch and output drain finish.
        std::shared_ptr<Entity> source;
        std::uint64_t detachedStep;
        bool hidden;
        bool collectLive;
        Directives directive;
    };

    [[nodiscard]] std::expected<void, StarException> collect_detached_projectile_effects_();
    [[nodiscard]] std::expected<void, StarException>
    report_entity_failure_(StarException const& error);

    struct DamageNumber {
        float amount;
        Vec2F position;
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>> timestamp;
    };

    using DamageNumberKeyView = std::tuple<EntityId, EntityId, std::string_view>;

    struct DamageNumberKey {
        String particleKind;
        EntityId sourceEntityId;
        EntityId targetEntityId;

        DamageNumberKeyView view() const {
            return {sourceEntityId, targetEntityId, particleKind.utf8()};
        }
        auto operator<=>(DamageNumberKey const& other) const {
            return view() <=> other.view();
        }
        auto operator<=>(DamageNumberKeyView const& other) const {
            return view() <=> other;
        }
    };

    using ClientTileGetter =
        std::function<std::expected<std::reference_wrapper<ClientTile const>, StarException>(
            Vec2I)>;

    struct LightingFrame {
        CellularLightingCalculator calculator;
        Vec2I minPosition;
        std::uint64_t pose = 0;
    };

    // Only the owner prepares frames. The worker leases a complete calculator
    // and has no access to the live world, even while a world is being retired.
    class LightingPipeline {
    public:
        explicit LightingPipeline(SimulationBatches batches) : batches_(batches) {}
        [[nodiscard]] std::expected<void, StarException> submit(LightingFrame& frame,
                                                                bool asynchronous, LogMap& log);
        void validate_display(WorldRenderData& renderData) const;
        [[nodiscard]] std::expected<bool, StarException>
        take(std::optional<std::reference_wrapper<WorldRenderData>> renderData);
        [[nodiscard]] std::expected<void, StarException> stop();
        void reset();
    private:
        [[nodiscard]] std::expected<void, StarException> run_(LogMap& log);
        [[nodiscard]] std::expected<void, StarException>
        calculate_(LightingFrame& frame, LogMap& log, std::optional<std::uint64_t> generation);

        std::mutex mutex_;
        std::condition_variable ready_;
        std::condition_variable published_;
        std::optional<std::uint64_t> calculatingGeneration_;
        bool pendingReady_ = false;
        bool stopping_ = false;
        std::uint64_t generation_ = 0;
        std::uint64_t publication_ = 0;
        std::uint64_t requestedPose_ = 0;
        std::uint64_t completedPose_ = 0;
        LightingFrame pending_;
        ClientLightingResult completed_;
        std::optional<StarException> error_;
        // Used by the worker, or by the owner after the worker has joined.
        SimulationBatches batches_;
        std::uint64_t cacheGeneration_ = 0;
        CellularLightingCalculator::Cache cache_;
        Lightmap output_;
        ThreadFunction<void> worker_;
    };

    template <std::size_t count>
    struct HighlightSettings {
        std::weak_ptr<Assets const> assets;
        std::weak_ptr<JsonObject const> document;
        std::uint64_t epoch = 0;
        std::array<float, count> values{};
    };
    template <std::size_t count>
    [[nodiscard]] static std::expected<std::array<float, count>, StarException>
    highlight_settings_(std::shared_ptr<Assets const> const& assets,
                        HighlightSettings<count>& cached, std::array<String, count> const& keys);

    // Display history and events stay on the logic thread. Workers prepare
    // lighting and display intervals without accessing live entities.
    class WorldPresentation {
    public:
        explicit WorldPresentation(Root& root);
        [[nodiscard]] std::expected<void, StarException> configure_timers(Json const& config);
        [[nodiscard]] std::expected<void, StarException>
        configure_effects(Root& root, Assets const& assets, Json const& config);
        [[nodiscard]] std::expected<void, StarException> begin_update(EntityMap& entities,
                                                                      float dt);
        [[nodiscard]] std::expected<void, StarException>
        finish_update(EntityMap& entities, WorldGeometry const& geometry, float dt,
                      SimulationBatches batches);
        void reset(std::shared_ptr<Sky> const& sky);
        static std::optional<VisibleSample>
        visible_sample(WorldGeometry const& geometry, EntityRegistry const& registry,
                       EntityHandle handle, Entity const& entity, PresentationContext context);
        void publish_events(ClientRenderCallback& events,
                            std::optional<std::reference_wrapper<Directives const>> directive);
        [[nodiscard]] std::expected<void, StarException>
        update_flicker(std::shared_ptr<Assets const> const& assets, RandomService& random);
        [[nodiscard]] std::expected<void, StarException>
        update_audio(Assets const& assets, ClientScene const& scene, ClientWeather const& weather,
                     std::shared_ptr<Player> const& player, Vec2I const& trackPosition,
                     bool weatherInDomain);
        void stop_alt_music(float fadeTime);
        void clear_audio();

        void set_parallax(std::shared_ptr<Parallax> const& parallax);
        void clear_parallax();
        [[nodiscard]] std::expected<void, StarException>
        update_weather_parallax(Root& root, Assets const& assets, ClientScene const& scene,
                                std::optional<std::reference_wrapper<String const>> asset,
                                std::shared_ptr<Biome const> const& biome);
        [[nodiscard]] std::expected<void, StarException>
        sample_parallax(ContentSnapshot const& content, ClientWeather const& weather,
                        WorldRenderData& renderData) const;

        void refresh_lighting(std::uint64_t publication);
        [[nodiscard]] std::expected<void, StarException>
        begin_frame(ContentSnapshot const& content, WorldRenderData& renderData, bool inWorld);
        [[nodiscard]] std::expected<void, StarException>
        prepare_lighting(WorldClient& client, ContentSnapshot const& content, RectI const& window,
                         std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                         PresentationContext presentation, WorldRenderData& renderData);

        std::vector<DetachedPlantEffects> detachedPlantEffects;
        std::vector<DetachedProjectileEffects> detachedProjectileEffects;
        float inspectionFlickerMultiplier = 1.0f;
        float timestep = 0.0f;
        ClientRenderCallback eventSink{std::nullopt};
        bool fullBright = false;
        bool asyncLighting = false;
        LightingFrame gatherLighting;
        LightingPipeline lighting;
        List<PreviewTile> previewTiles;
        GameTimer worldDimTimer;
        float worldDimLevel = 0.0f;
        Vec3B worldDimColor;

        bool interactiveHighlightMode = false;
        HighlightSettings<2> interactivePulseSettings;
        GameTimer parallaxFadeTimer;
        ParallaxWindTime windTime;
        std::shared_ptr<ParticleManager> particles;

        List<std::shared_ptr<AudioInstance>> samples;
        List<std::shared_ptr<AudioInstance>> music;

        Particle blockDamageParticle;
        Particle blockDamageParticleVariance;
        float blockDamageParticleProbability;

        Particle blockDingParticle;
        Particle blockDingParticleVariance;
        float blockDingParticleProbability;

        HashSet<Vec2I> damagedBlocks;

        std::map<DamageNumberKey, DamageNumber, std::less<>> damageNumbers;
        std::chrono::duration<float> damageNotificationBatchDuration;
    private:
        void play_alt_music_(StringList tracks, float fadeTime, int loops);
        [[nodiscard]] std::expected<void, StarException>
        gather_tiles_(WorldServices const& services, ContentSnapshot const& content,
                      ClientScene const& scene);

        struct DisplayInterval {
            EntityHandle handle;
            std::uint64_t epoch;
            Vec2F previous;
            Vec2F current;
            float distanceSquared = 0;
        };
        std::vector<DisplayInterval> intervals_;
        std::uint64_t lightingContentPublication_ = 0;
        List<LightSource> gatherLights_;
        std::vector<std::uint64_t> gatherLightPoses_;
        std::vector<std::uint64_t> lightPoses_;
        std::uint64_t lightPoseRevision_ = 0;
        HighlightSettings<1> inspectionFlickerSettings_;

        std::shared_ptr<Parallax const> currentParallax_;
        std::shared_ptr<Parallax const> nextParallax_;
        struct WeatherParallax {
            std::optional<String> asset;
            std::shared_ptr<Biome const> biome;
            std::shared_ptr<Parallax const> overlay;
        };
        WeatherParallax weatherParallax_;
        AmbientManager ambientSounds_;
        AmbientManager musicTrack_;
        AmbientManager altMusicTrack_;

        std::shared_ptr<AudioInstance> spaceSound_;
        String activeSpaceSound_;

        std::shared_ptr<AmbientNoisesDescription const> altMusicDescription_;
    };

    using TileEditKey = std::pair<Vec2I, std::size_t>;
    struct TileEditBatch {
        std::uint64_t sequence;
        std::shared_ptr<Player> owner;
        ItemDescriptor refund;
    };

    // Connection-scoped state survives world switches; reset only stream-local data.
    class ClientReplication {
    public:
        explicit ClientReplication(Root& root);
        [[nodiscard]] std::expected<void, StarException> configure(Root& root, Json const& config,
                                                                   bool localInterpolation);
        void reset_stream();
        void reset_focus();
        void sync_player(EntityId id);
        bool handoff_pending() const;
        [[nodiscard]] bool prepare_handoff();
        void receive_pong(std::int64_t timestamp);
        [[nodiscard]] std::expected<void, StarException>
        request_drops(ClientScene const& scene, Json const& config,
                      std::shared_ptr<Player> const& player);
        [[nodiscard]] std::expected<void, StarException>
        publish_broadcast_key(std::shared_ptr<Player> const& player) const;
        bool verify_signature(std::shared_ptr<Player> const& player, bool legacy,
                              std::span<char const> publicKey, std::span<char const> signature,
                              std::span<char const> message);

        // Resolve the factory only on the first actual birth in this generation.
        struct Births {
            ContentSnapshot const& content;
            std::shared_ptr<EntityFactory const> factory;
        };
        [[nodiscard]] std::expected<void, StarException>
        notify_create(EntityHandle handle, std::shared_ptr<Entity> const& entity, Births& births);
        [[nodiscard]] std::expected<void, StarException>
        notify_destroy(Entity& entity, EntityHandle handle, bool andDie);
        [[nodiscard]] std::expected<void, StarException>
        resend(ContentSnapshot const& content, EntityHandle handle,
               std::shared_ptr<Entity> const& entity);
        [[nodiscard]] std::expected<void, StarException>
        queue_updates(ContentSnapshot const& content, ClientScene const& scene, Json const& config,
                      std::shared_ptr<DamageManager> const& damageManager, float dt);

        [[nodiscard]] RpcPromise<InteractAction> interact(RandomService& random,
                                                          InteractRequest const& request);
        [[nodiscard]] RpcPromise<Vec2F> find_unique(String const& uniqueId);
        [[nodiscard]] RpcPromise<Json> send_message(RandomService& random,
                                                    std::variant<EntityId, String> const& targetId,
                                                    String const& message, JsonArray const& args);
        [[nodiscard]] std::expected<void, StarException>
        deliver(EntityMessagePacket const& request, ClientScene const& scene, Logger& logger);
        [[nodiscard]] std::expected<void, StarException>
        deliver(EntityMessageResponsePacket const& reply, Logger& logger);
        [[nodiscard]] std::expected<void, StarException>
        deliver(EntityInteractResultPacket const& reply);
        [[nodiscard]] std::expected<void, StarException>
        deliver(FindUniqueEntityResponsePacket const& reply);
        bool pending_replies() const {
            return !entityMessagePromises_.empty();
        }
        [[nodiscard]] std::expected<void, StarException> drain_replies(Logger& logger);
        template <typename Remember>
        void cancel_pending(Remember&& remember) {
            for (auto&& response : std::exchange(entityMessageResponses_, {}))
                remember(response.second.cancel("Client world closed"));
            for (auto&& responses : std::exchange(findUniqueEntityResponses_, {})) {
                for (auto& response : responses.second)
                    remember(response.cancel("Client world closed"));
            }
            for (auto&& response : std::exchange(entityInteractionResponses_, {}))
                remember(response.second.cancel("Client world closed"));
        }

        std::shared_ptr<WorldClientState> clientState;
        OperationOrigin origin;
        InterpolationTracker interpolation;
        List<std::shared_ptr<Packet>> packets;
        std::uint64_t requestSequence = 0;
        bool drainingItemRequests = false;
        HashMap<TileEditKey, std::shared_ptr<TileEditBatch const>> pendingTileEdits;
        std::chrono::milliseconds latency{0};

        Set<EntityId> requestedDrops;
        BroadcastCallback broadcastCallback;
        struct BroadcastVerifiers {
            std::weak_ptr<Player> player;
            std::optional<curve25519::Verifier> modern;
            curve25519::PublicKey modernKey{};
            std::optional<curve25519::Verifier> legacy;
            curve25519::PublicKey legacyKey{};
        };
        // Entries exist only for current player entities and are erased on removal.
        std::unordered_map<EntityId, BroadcastVerifiers> broadcastVerifiers;
        String const broadcastPublicKey;
    private:
        void queue_ping_(std::optional<std::uint64_t> probeStep);

        std::uint64_t clientStateUpdatePeriod_ = 0;  // Validated on first send.
        bool mainPlayerStatePending_ = false;
        EntityChanges::Cursor publishedBirths_;
        // Generations are unique across registrations, even when an ID is reused.
        HashMap<std::uint64_t, std::uint64_t> masterVersions_;

        GameTimer entityUpdateTimer_;

        std::optional<std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>>
            pingTime_;
        struct ItemRequestFence {
            std::int64_t token;
            std::uint64_t sequence;
            std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> sentAt;
            bool latencyProbe;
        };
        std::optional<ItemRequestFence> itemRequestFence_;
        std::int64_t nextItemFenceToken_ = -1;
        std::uint64_t acknowledgedItemRequests_ = 0;
        HashMap<String, List<RpcPromiseKeeper<Vec2F>>> findUniqueEntityResponses_;
        HashMap<Uuid, RpcPromiseKeeper<Json>> entityMessageResponses_;
        EntityMessagePromiseQueue<Uuid> entityMessagePromises_;
        HashMap<Uuid, RpcPromiseKeeper<InteractAction>> entityInteractionResponses_;
    };

    [[nodiscard]] std::expected<void, StarException> retire_entity_(EntityId id, bool andDie);
    void expire_predictions_(PredictedTile::Time now);
    [[nodiscard]] std::expected<void, StarException>
    update_entities_(float dt, std::pmr::vector<EntityHandle>& toRemove, RectI& particleRegion);
    [[nodiscard]] std::expected<void, StarException>
    update_effects_(ContentSnapshot const& content, std::shared_ptr<Assets const> const& assets,
                    float dt, RectI const& particleRegion,
                    std::pmr::vector<EntityHandle> const& toRemove);
    [[nodiscard]] std::expected<void, StarException>
    collect_entity_events_(std::pmr::vector<EntityHandle> const& toRemove,
                           std::shared_ptr<VisitableWorldParameters const> const& directives);
    [[nodiscard]] std::expected<void, StarException>
    finish_sectors_(std::pmr::polymorphic_allocator<> scratch);

    [[nodiscard]] std::expected<void, StarException> init_world_(ContentSnapshot const& content,
                                                                 WorldStartPacket const& packet);
    [[nodiscard]] std::expected<void, StarException>
    initialize_world_(ContentSnapshot const& content, WorldStartPacket const& packet);
    [[nodiscard]] std::expected<void, StarException> clear_world_();
    void sync_main_player_id_();
    bool secondary_respawn_allowed_() const;
    [[nodiscard]] std::expected<void, StarException> apply_world_tech_(Player& player) const;
    [[nodiscard]] std::expected<void, StarException>
    spawn_player_(std::shared_ptr<Player> const& player, Vec2F const& footPosition);
    [[nodiscard]] std::expected<void, StarException> revive_secondary_players_();
    [[nodiscard]] std::expected<void, StarException>
    give_player_item_(Player& player, std::shared_ptr<Item> item, bool silent = false);

    [[nodiscard]] TileEditKey tile_edit_key_(Vec2I const& position,
                                             TileModification const& modification) const;
    [[nodiscard]] std::expected<TileModificationList, StarException>
    apply_tile_edits_(TileModificationList const& modifications, bool allowOverlap,
                      std::shared_ptr<Player> const& owner,
                      std::optional<std::reference_wrapper<Item const>> consumed);
    [[nodiscard]] std::expected<TileModificationList, StarException>
    replace_tile_edits_(TileModificationList const& modifications, TileDamage const& damage,
                        bool applyDamage, std::shared_ptr<Player> const& owner,
                        std::optional<std::reference_wrapper<Item const>> consumed);
    [[nodiscard]] std::expected<void, StarException>
    handle_damage_notifications_(ContentSnapshot const& content);

    [[nodiscard]] std::expected<void, StarException>
    spark_damaged_blocks_(ContentSnapshot const& content);

    Vec2I environment_biome_track_position_() const;
    [[nodiscard]] std::expected<std::reference_wrapper<std::optional<String> const>, StarException>
    current_weather_domain_() const;
    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    main_environment_biome_() const;

    CollisionKind effective_collision_(Vec2I const& pos, ClientTile const& tile) const;
    void invalidate_prediction_change_(Vec2I const& pos, std::optional<CollisionKind> before,
                                       std::optional<CollisionKind> after);
    [[nodiscard]] std::expected<void, StarException> render_collision_debug_();

    [[nodiscard]] std::expected<void, StarException>
    inform_tile_prediction_(ContentSnapshot const& content, Vec2I const& pos,
                            TileModification const& modification,
                            std::optional<PredictedTile>& previous);

    void set_tile_protection_(DungeonId dungeonId, bool isProtected);

    [[nodiscard]] std::expected<void, StarException> setup_force_regions_(Assets const& assets);

    Json clientConfig_;
    ClientScene worldState_;
    WorldSimulation simulation_;
    SimulationExecutor executor_;
    WorldScripts scripts_;
    WorldPresentation presentation_;
    ClientReplication replication_;

    WorldStructure centralStructure_;
    Vec2F playerStart_;
    bool respawnInWorld_ = false;
    JsonObject worldProperties_;

    ClientTileGetter tileGetterFunction_;
    std::shared_ptr<DamageManager> damageManager_;
    mutable CellularLightIntensityCalculator lightIntensityCalculator_;
    CollisionGenerator collisionGenerator_;

    std::shared_ptr<Player> mainPlayer_;

    bool collisionDebug_ = false;

    // Client side entity updates are not done until inWorld_ is true, which is
    // set to true after we have entered a world *and* the first batch of updates
    // are received.
    bool inWorld_ = false;

    bool headless_ = false;

    ClientSubWorldId subWorldId_ = MAIN_CLIENT_WORLD_ID;
    bool requestedDestroy_ = false;

    std::optional<String> weatherDomain_;
    std::optional<float> overrideGravity_;

    std::shared_ptr<ClientWeather> weather_;
    HashMap<Vec2I, PredictedTile> predictedTiles_;
    HashMap<DungeonId, float> dungeonIdGravity_;
    HashMap<DungeonId, bool> dungeonIdBreathable_;
    StableHashSet<DungeonId> protectedDungeonIds_;
    WorldPermissions permissions_;

    List<PhysicsForceRegion> forceRegions_;

    GameTimer expiryTimer_;

    std::reference_wrapper<UniverseClient> universe_;
};

}  // namespace Star

export module star.world_client;

export namespace Star {
using ::Star::Biome;
using ::Star::ClientContext;
using ::Star::DamageManager;
using ::Star::ClientLightingResult;
using ::Star::EntityMap;
using ::Star::gather_client_lighting_tiles;
using ::Star::submit_client_lighting_sources;
using ::Star::Item;
using ::Star::LuaRoot;
using ::Star::OverheadBar;
using ::Star::Parallax;
using ::Star::ParallaxWindTime;
using ::Star::ParticleManager;
using ::Star::Player;
using ::Star::PlayerStorage;
using ::Star::Sky;
using ::Star::UniverseClient;
using ::Star::WorldClient;
using ::Star::WorldClientException;
using ::Star::WorldClientExceptionTag;
using ::Star::WorldTemplate;
}  // namespace Star
