module;
import star.type_identity;
import star.xx_hash;
import star.json;
import star.id_map;
import star.game_types;
import star.message_types;
import star.entity_message_promise_queue;
import star.material_types;
import star.image;
import star.list;
import star.bi_map;
import star.vector;
import star.lua;
import star.format;
import star.color;
import star.string;
import star.data_stream;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.audio;
import star.map;
import star.set;
import star.rpc_promise;
import star.ordered_map;
import star.net_compatibility;
import std;
import star.worker_pool;
import star.curve25519;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;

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
import star.simulation_boundary;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.logging;

namespace Star {

class Root;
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
    WorldGeometry geometry() const override;
    std::uint64_t current_step() const override;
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

    [[nodiscard]] std::expected<bool, StarException> wait_for_lighting(
        std::optional<std::reference_wrapper<WorldRenderData>> renderData = std::nullopt);

    using BroadcastCallback =
        std::function<std::expected<bool, StarException>(std::shared_ptr<Player>, StringView)>;
    BroadcastCallback& broadcast_callback();

    bool should_expire();

    bool pull_requested_destroy();
    void request_destroy();
private:
    explicit WorldClient(Root& root, UniverseClient& universe);
    [[nodiscard]] std::expected<void, StarException> initialize_config_();
    [[nodiscard]] std::expected<void, StarException> initialize_(std::shared_ptr<Player> mainPlayer,
                                                                 std::shared_ptr<LuaRoot> luaRoot,
                                                                 UniverseClient& universe);
    [[nodiscard]] std::expected<void, StarException> initialize_(ClientSubWorldId subWorldId,
                                                                 UniverseClient& universe);
    std::shared_ptr<VisitableWorldParameters const> directive_parameters_() const;
    bool verify_broadcast_signature_(std::shared_ptr<Player> const& player, bool legacy,
                                     std::span<char const> publicKey,
                                     std::span<char const> signature,
                                     std::span<char const> message);

    static const float DROP_DIST;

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
        [[nodiscard]] std::expected<void, StarException> add_particle(Particle&& particle) override;
        [[nodiscard]] std::expected<void, StarException>
        add_audio(std::shared_ptr<AudioInstance> audio) override;
        [[nodiscard]] std::expected<void, StarException>
        add_tile_preview(PreviewTile preview) override;
        [[nodiscard]] std::expected<void, StarException> add_overhead_bar(OverheadBar bar) override;

        std::optional<std::reference_wrapper<FrameLayers<Drawable>>> drawableTarget;
        List<LightSource> lightSources;
        List<Particle> particles;
        List<std::shared_ptr<AudioInstance>> audios;
        List<PreviewTile> previewTiles;
        List<OverheadBar> overheadBars;
    };

    struct EntityPresentation {
        std::weak_ptr<Entity> instance;
        std::uint64_t epoch = 0;
        PresentationPosition position;
        bool continuous = false;
    };

    struct HiddenEntityAudio {
        std::weak_ptr<Entity> instance;
        List<std::shared_ptr<AudioInstance>> loops;
    };

    struct DetachedPlantEffects {
        // Only the collector is used after uninit; the entity is no longer in
        // the map and never receives another update, query, or draw.
        std::shared_ptr<Entity> source;
        EntityId id;
        std::uint64_t detachedStep;
        bool hidden;
        Directives directive;
    };

    [[nodiscard]] std::expected<void, StarException> collect_detached_plant_effects_();

    struct DetachedProjectileEffects {
        // Detached from lookup/presentation immediately, initialized until its
        // already-started death dispatch and output drain finish.
        std::shared_ptr<Entity> source;
        EntityId id;
        std::uint64_t detachedStep;
        bool hidden;
        bool collectLive;
        Directives directive;
    };

    void publish_entity_events_(ClientRenderCallback& events,
                                std::optional<std::reference_wrapper<Directives const>> directive);
    [[nodiscard]] std::expected<void, StarException> collect_detached_projectile_effects_();
    [[nodiscard]] std::expected<void, StarException>
    report_projectile_effect_failure_(EntityId id, StarException const& error);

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
    };

    // Only the owner prepares frames. The worker leases a complete calculator
    // and has no access to the live world, even while a world is being retired.
    class LightingPipeline {
    public:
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
        bool pendingReady_ = false;
        bool stopping_ = false;
        std::uint64_t generation_ = 0;
        std::uint64_t publication_ = 0;
        LightingFrame pending_;
        ClientLightingResult completed_;
        std::optional<StarException> error_;
        // Used by the worker, or by the owner after the worker has joined.
        Lightmap output_;
        ThreadFunction<void> worker_;
    };

    void refresh_lighting_generation_();
    [[nodiscard]] std::expected<void, StarException>
    lighting_tile_gather_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException>
    prepare_lighting_(ContentSnapshot const& content, RectI const& lightRange,
                      List<LightSource> const& lights, WorldRenderData& renderData);

    [[nodiscard]] std::expected<void, StarException> init_world_(WorldStartPacket const& packet);
    [[nodiscard]] std::expected<void, StarException>
    initialize_world_(WorldStartPacket const& packet);
    [[nodiscard]] std::expected<void, StarException> clear_world_();
    void sync_main_player_id_();
    bool secondary_respawn_allowed_() const;
    [[nodiscard]] std::expected<void, StarException> apply_world_tech_(Player& player) const;
    [[nodiscard]] std::expected<void, StarException>
    spawn_player_(std::shared_ptr<Player> const& player, Vec2F const& footPosition);
    [[nodiscard]] std::expected<void, StarException> revive_secondary_players_();
    [[nodiscard]] std::expected<void, StarException>
    give_player_item_(Player& player, std::shared_ptr<Item> item, bool silent = false);

    using TileEditKey = std::pair<Vec2I, std::size_t>;
    struct TileEditBatch {
        std::uint64_t sequence;
        std::shared_ptr<Player> owner;
        ItemDescriptor refund;
    };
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
    void queue_ping_(bool measureLatency);
    void receive_pong_(std::int64_t timestamp);

    [[nodiscard]] std::expected<void, StarException>
    notify_entity_create_(std::shared_ptr<Entity> const& entity,
                          std::shared_ptr<EntityFactory const>& entityFactory);

    // Queues pending (step based) updates to server,
    [[nodiscard]] std::expected<void, StarException> queue_update_packets_(bool sendEntityUpdates);
    [[nodiscard]] std::expected<void, StarException>
    handle_damage_notifications_(ContentSnapshot const& content);

    [[nodiscard]] std::expected<void, StarException>
    spark_damaged_blocks_(ContentSnapshot const& content);

    Vec2I environment_biome_track_position_() const;
    [[nodiscard]] std::expected<std::reference_wrapper<std::optional<String> const>, StarException>
    current_weather_domain_() const;
    [[nodiscard]] std::expected<void, StarException>
    update_weather_parallax_(Assets const& assets,
                             std::optional<std::reference_wrapper<String const>> asset,
                             std::shared_ptr<Biome const> const& biome);

    void play_alt_music_(StringList tracks, float fadeTime, int loops);
    void stop_alt_music_(float fadeTime);

    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    main_environment_biome_() const;

    CollisionKind effective_collision_(Vec2I const& pos, ClientTile const& tile) const;
    void invalidate_prediction_change_(Vec2I const& pos, std::optional<CollisionKind> before,
                                       std::optional<CollisionKind> after);
    [[nodiscard]] std::expected<void, StarException> render_collision_debug_();

    [[nodiscard]] std::expected<void, StarException>
    inform_tile_prediction_(Vec2I const& pos, TileModification const& modification,
                            std::optional<PredictedTile>& previous);

    void set_tile_protection_(DungeonId dungeonId, bool isProtected);

    [[nodiscard]] std::expected<void, StarException> setup_force_regions_();

    Json clientConfig_;
    std::shared_ptr<WorldTemplate> worldTemplate_;
    WorldStructure centralStructure_;
    Vec2F playerStart_;
    bool respawnInWorld_ = false;
    JsonObject worldProperties_;

    std::shared_ptr<EntityMap> entityMap_;
    Map<EntityId, EntityPresentation> entityPresentation_;
    Map<EntityId, HiddenEntityAudio> hiddenEntityAudio_;
    std::vector<DetachedPlantEffects> detachedPlantEffects_;
    std::vector<DetachedProjectileEffects> detachedProjectileEffects_;
    float inspectionFlickerMultiplier_ = 1.0f;
    float presentationTimestep_ = 0.0f;
    ClientRenderCallback eventRenderCallback_{std::nullopt};
    std::shared_ptr<ClientTileSectorArray> tileArray_;
    ClientTileGetter tileGetterFunction_;
    std::shared_ptr<DamageManager> damageManager_;
    std::shared_ptr<LuaRoot> luaRoot_;

    WorldState worldState_;
    double currentTime_;
    bool fullBright_ = false;
    bool asyncLighting_ = false;
    std::uint64_t lightingContentPublication_ = 0;
    LightingFrame gatherLighting_;
    LightingPipeline lighting_;
    mutable CellularLightIntensityCalculator lightIntensityCalculator_;
    List<LightSource> gatherLights_;
    List<PreviewTile> previewTiles_;

    std::shared_ptr<Sky> sky_;

    CollisionGenerator collisionGenerator_;

    std::shared_ptr<WorldClientState> clientState_;
    std::uint64_t clientStateUpdatePeriod_ = 0;  // Validated on first send.
    bool mainPlayerStatePending_ = false;
    std::optional<ConnectionId> clientId_;

    std::shared_ptr<Player> mainPlayer_;

    bool collisionDebug_ = false;

    // Client side entity updates are not done until inWorld_ is true, which is
    // set to true after we have entered a world *and* the first batch of updates
    // are received.
    bool inWorld_ = false;

    bool headless_ = false;

    ClientSubWorldId subWorldId_;
    bool requestedDestroy_ = false;

    GameTimer worldDimTimer_;
    float worldDimLevel_;
    Vec3B worldDimColor_;

    bool interactiveHighlightMode_ = false;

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

    HighlightSettings<2> interactivePulseSettings_;
    HighlightSettings<1> inspectionFlickerSettings_;

    GameTimer parallaxFadeTimer_;
    std::shared_ptr<Parallax const> currentParallax_;
    std::shared_ptr<Parallax const> nextParallax_;
    struct WeatherParallax {
        std::optional<String> asset;
        std::shared_ptr<Biome const> biome;
        std::shared_ptr<Parallax const> overlay;
    };
    WeatherParallax weatherParallax_;
    std::optional<String> weatherDomain_;
    ParallaxWindTime parallaxWindTime_;

    std::optional<float> overrideGravity_;

    std::shared_ptr<ClientWeather> weather_;
    std::shared_ptr<ParticleManager> particles_;

    List<std::shared_ptr<AudioInstance>> samples_;
    List<std::shared_ptr<AudioInstance>> music_;

    HashMap<EntityId, std::uint64_t> masterEntitiesNetVersion_;

    InterpolationTracker interpolationTracker_;
    GameTimer entityUpdateTimer_;

    List<std::shared_ptr<Packet>> outgoingPackets_;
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
    std::uint64_t itemRequestSequence_ = 0;
    std::uint64_t acknowledgedItemRequests_ = 0;
    bool drainingItemRequests_ = false;
    HashMap<TileEditKey, std::shared_ptr<TileEditBatch const>> pendingTileEdits_;
    std::chrono::milliseconds latency_;

    Set<EntityId> requestedDrops_;

    Particle blockDamageParticle_;
    Particle blockDamageParticleVariance_;
    float blockDamageParticleProbability_;

    Particle blockDingParticle_;
    Particle blockDingParticleVariance_;
    float blockDingParticleProbability_;

    HashSet<Vec2I> damagedBlocks_;

    AmbientManager ambientSounds_;
    AmbientManager musicTrack_;
    AmbientManager altMusicTrack_;

    List<std::pair<float, WorldAction>> timers_;

    std::map<DamageNumberKey, DamageNumber, std::less<>> damageNumbers_;
    std::chrono::duration<float> damageNotificationBatchDuration_;

    std::shared_ptr<AudioInstance> spaceSound_;
    String activeSpaceSound_;

    std::shared_ptr<AmbientNoisesDescription const> altMusicDescription_;

    HashMap<Vec2I, PredictedTile> predictedTiles_;
    HashSet<EntityId> startupHiddenEntities_;

    HashMap<DungeonId, float> dungeonIdGravity_;
    HashMap<DungeonId, bool> dungeonIdBreathable_;
    StableHashSet<DungeonId> protectedDungeonIds_;

    HashMap<String, List<RpcPromiseKeeper<Vec2F>>> findUniqueEntityResponses_;
    HashMap<Uuid, RpcPromiseKeeper<Json>> entityMessageResponses_;
    EntityMessagePromiseQueue<Uuid> entityMessagePromises_;
    HashMap<Uuid, RpcPromiseKeeper<InteractAction>> entityInteractionResponses_;

    List<PhysicsForceRegion> forceRegions_;

    BroadcastCallback broadcastCallback_;
    struct BroadcastVerifiers {
        std::weak_ptr<Player> player;
        std::optional<curve25519::Verifier> modern;
        curve25519::PublicKey modernKey{};
        std::optional<curve25519::Verifier> legacy;
        curve25519::PublicKey legacyKey{};
    };
    // Entries exist only for current player entities and are erased on removal.
    std::unordered_map<EntityId, BroadcastVerifiers> broadcastVerifiers_;
    String const broadcastPublicKey_;

    // used to keep track of already-printed stack traces caused by remote entities, so they don't clog the log
    HashSet<std::uint64_t> entityExceptionsLogged_;

    StringMap<std::shared_ptr<WorldClient::ScriptComponent>> scriptContexts_;

    GameTimer expiryTimer_;

    std::reference_wrapper<UniverseClient> universe_;

    StringMap<LuaCallbacks> luaThreadCallbacks_;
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
