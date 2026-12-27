module;
import std;
import star.type_identity;
import star.asset_path;
import star.string;
import star.list;
import star.format;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.poly;
import star.strong_typedef;
import star.bi_map;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.rect;
import star.algorithm;
namespace Star {

class RenderCallback;
class Root;
class World;
struct DamageNotification;
struct AssetOrigin;

struct EntityExceptionTag {
    static constexpr std::string_view name() {
        return "EntityException";
    }
};
using EntityException = StarError<EntityExceptionTag, StarException>;

// Specifies how the client should treat an entity created on the client,
// whether it should always be sent to the server and be a slave on the client,
// whether it is allowed to be master on the client, and whether client master
// entities should contribute to client presence.
enum class ClientEntityMode {
    // Always a slave on the client
    ClientSlaveOnly,
    // Can be a master on the client
    ClientMasterAllowed,
    // Can be a master on the client, and when it is contributes to client
    // presence.
    ClientPresenceMaster
};
inline constexpr auto CLIENT_ENTITY_MODE_NAMES =
    sorted_enum_names(std::to_array<std::pair<ClientEntityMode, std::string_view>>({
        {ClientEntityMode::ClientSlaveOnly, "ClientSlaveOnly"},
        {ClientEntityMode::ClientMasterAllowed, "ClientMasterAllowed"},
        {ClientEntityMode::ClientPresenceMaster, "ClientPresenceMaster"},
    }));

// The top-level entity type.  The enum order is intended to be in the order in
// which entities should be updated every tick
enum class EntityType : std::uint8_t {
    Plant,
    Object,
    Vehicle,
    ItemDrop,
    PlantDrop,
    Projectile,
    Stagehand,
    Monster,
    Npc,
    Player
};
constexpr bool is_actor_type(EntityType type) noexcept {
    return type == EntityType::Monster || type == EntityType::Npc || type == EntityType::Player;
}
inline constexpr auto ENTITY_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<EntityType, std::string_view>>({
        {EntityType::Plant, "plant"},
        {EntityType::Object, "object"},
        {EntityType::Vehicle, "vehicle"},
        {EntityType::ItemDrop, "itemDrop"},
        {EntityType::PlantDrop, "plantDrop"},
        {EntityType::Projectile, "projectile"},
        {EntityType::Stagehand, "stagehand"},
        {EntityType::Monster, "monster"},
        {EntityType::Npc, "npc"},
        {EntityType::Player, "player"},
    }));

using EntityTrace = std::shared_ptr<ExceptionSummary::TriggerChain const>;

// A connection admission and each of its player registrations own distinct
// identities. Descendants share the identity, never the entity or its world.
// An empty identity denotes autonomous server work, not a disconnected client.
class OperationOrigin {
public:
    OperationOrigin() = default;
    static OperationOrigin client(ConnectionId connection);
    OperationOrigin for_player(EntityId player) const;
    ConnectionId connection() const;
    EntityId player() const;
    bool same_session(OperationOrigin const& other) const;
    bool operator==(OperationOrigin const&) const = default;
private:
    struct Identity;
    explicit OperationOrigin(std::shared_ptr<Identity const> identity)
        : identity_(std::move(identity)) {}
    std::shared_ptr<Identity const> identity_;
};

class Entity {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<Entity>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<Entity>();
    }

    virtual ~Entity();

    Root& root() const;

    virtual EntityType entity_type() const = 0;
    // Fixed for a registration. Opt out only if the callbacks are always empty;
    // a temporarily idle script or an empty event queue is not an opt-out.
    struct TickActivity {
        bool damage = true;  // Includes self_damage_notifications, not hit eligibility.
        bool renderEvents = true;
        bool hitTarget = true;  // query_hit and hit_poly, independent of damage emission.
        bool lights = true;
        bool drawables = true;
    };
    virtual TickActivity tick_activity() const noexcept {
        return {};
    }
    // Error path only. Read live identity, never serialize state or run scripts.
    virtual void describe_entity(ExceptionSummary::EntityDetail&) const {}
    // Only definition identifiers, never player display names or serialized state.
    virtual std::string_view trace_name() const noexcept {
        return {};
    }
    OperationOrigin const& operation_origin() const {
        return operationOrigin_;
    }
    EntityTrace const& spawn_trace() const {
        return spawnTrace_;
    }
    void set_spawn_trace(EntityTrace trace) {
        spawnTrace_ = std::move(trace);
    }

    // Called when an entity is first inserted into a World.  Calling base class
    // init binds the world, entityId, and entityMode.
    [[nodiscard]] virtual std::expected<void, StarException> init(World& world, EntityId entityId,
                                                                  EntityMode mode);

    // Should do whatever steps necessary to take an entity out of a world,
    // default implementation clears the world binding, entityMode, and entityId.
    [[nodiscard]] virtual std::expected<void, StarException> uninit();

    // Write state data that changes over time, and is used to keep slaves in
    // sync.  Can return empty and this is the default.  May be called
    // uninitalized.  Should return the delta to be written to the slave, along
    // with the version to pass into writeDeltaState on the next call.  The first
    // delta written to a slave entity will always be the delta starting with 0.
    [[nodiscard]] virtual std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {});
    // Synchronously reads a delta from write_net_state, even if empty. The bytes
    // are borrowed only for this call. An empty delta still drives interpolation.
    [[nodiscard]] virtual std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {});

    [[nodiscard]] virtual std::expected<void, StarException>
    enable_interpolation(float extrapolationHint);
    [[nodiscard]] virtual std::expected<void, StarException> disable_interpolation();

    // Base position of this entity, bound boxes, drawables, and other entity
    // positions are relative to this.
    virtual Vec2F position() const = 0;

    // Largest bounding-box of this entity.  Any damage boxes / drawables / light
    // or sound *sources* must be contained within this bounding box.  Used for
    // all top-level spatial queries.
    virtual RectF meta_bound_box() const = 0;

    // Zero requests a full refresh. Opt in only when every change to position
    // or local bounds (including network writes) advances this revision.
    virtual std::uint64_t spatial_version() const noexcept {
        return 0;
    }
    std::uint64_t unique_id_version() const noexcept {
        return uniqueIdVersion_;
    }

    // By default returns a null rect, if non-null, it defines the area around
    // this entity where it is likely for the entity to physically collide with
    // collision geometry.
    virtual RectF collision_area() const;

    // Should this entity allow object / block placement over it, and can the
    // entity immediately be despawned without terribly bad effects?
    virtual bool ephemeral() const;

    // How should this entity be treated if created on the client?  Defaults to
    // ClientSlave.
    virtual ClientEntityMode client_entity_mode() const;
    // Should this entity only exist on the master side?
    virtual bool master_only() const;

    [[nodiscard]] virtual std::expected<String, StarException> name() const;
    [[nodiscard]] virtual std::expected<String, StarException> description() const;

    // Gameplay affecting light sources (separate from light sources added during
    // rendering)
    [[nodiscard]] virtual std::expected<List<LightSource>, StarException> light_sources() const;

    // All damage sources for this frame.
    [[nodiscard]] virtual std::expected<List<DamageSource>, StarException> damage_sources() const;

    // Return the damage that would result from being hit by the given damage
    // source.  Will be called on master and slave entities.  Culling based on
    // team damage and self damage will be done outside of this query.
    [[nodiscard]] virtual std::expected<std::optional<HitType>, StarException>
    query_hit(DamageSource const& source) const;

    // Return the polygonal area in which the entity can be hit. Not used for
    // actual hit computation, only for determining more precisely where a
    // hit intersection occurred (e.g. by projectiles)
    [[nodiscard]] virtual std::expected<std::optional<PolyF>, StarException> hit_poly() const;

    // Apply a request to damage this entity. Will only be called on Master
    // entities. DamageRequest might be adjusted based on protection and other
    // effects
    [[nodiscard]] virtual std::expected<List<DamageNotification>, StarException>
    apply_damage(DamageRequest const& damage);

    // Pull any pending damage notifications applied internally, only called on
    // Master entities.
    [[nodiscard]] virtual std::expected<List<DamageNotification>, StarException>
    self_damage_notifications();

    // Called on master entities when a DamageRequest has been generated due to a
    // DamageSource from this entity being applied to another entity.  Will be
    // called on the *causing* entity of the damage.
    [[nodiscard]] virtual std::expected<void, StarException>
    hit_other(EntityId targetEntityId, DamageRequest const& damageRequest);

    // Called on master entities when this entity has damaged another entity.
    // Only called on the *source entity* of the damage, which may be different
    // than the causing entity.
    [[nodiscard]] virtual std::expected<void, StarException>
    damaged_other(DamageNotification const& damage);

    // Returning true here indicates that this entity should be removed from the
    // world, default returns false.
    [[nodiscard]] virtual std::expected<bool, StarException> should_destroy() const;
    // Will be called once before removing the entity from the World on both
    // master and slave entities. The callback is absent on the server.
    [[nodiscard]] virtual std::expected<void, StarException>
    destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback);

    // Entities can send other entities potentially remote messages and get
    // responses back from them, and should implement this to receive and respond
    // to messages.  If the message is NOT handled, should return Nothing,
    // otherwise should return some Json value.
    // This will only ever be called on master entities.
    [[nodiscard]] MessageResponseResult
    dispatch_message(ConnectionId sendingConnection, String const& message, JsonArray const& args);
    [[nodiscard]] virtual MessageResponseResult
    receive_message(ConnectionId sendingConnection, String const& message, JsonArray const& args);

    [[nodiscard]] virtual std::expected<void, StarException> update(float dt,
                                                                    std::uint64_t currentStep);

    // Once-only client presentation effects, collected after each fixed tick even
    // when the entity is outside the display window.
    [[nodiscard]] virtual std::expected<void, StarException>
    collect_render_events(RenderCallback& renderer);

    virtual std::uint64_t presentation_epoch() const;
    void reset_presentation();

    // Equipment changes invalidate failing visual work, not motion interpolation.
    virtual std::uint64_t equipment_revision() const noexcept {
        return 0;
    }

    [[nodiscard]] virtual std::expected<void, StarException> render(RenderCallback& renderer);

    [[nodiscard]] virtual std::expected<void, StarException>
    render_light_sources(RenderCallback& renderer);

    EntityId entity_id() const;

    EntityDamageTeam get_team() const;

    // Unlike TickActivity these values can change during another entity's turn.
    // Read at the point of use, never copy them into a spatial snapshot.
    struct DamageState {
        EntityDamageTeam team;
        bool emitter = true;
        bool selfNotifications = true;
        bool active() const noexcept {
            return emitter || selfNotifications;
        }
    };
    DamageState const& damage_state() const& noexcept {
        return damageState_;
    }

    // Returns true if an entity is initialized in a world, and thus has a valid
    // world binding, entity id, and entity mode.
    bool in_world() const;

    // Reports an error if not currently in a world.
    [[nodiscard]] std::expected<std::reference_wrapper<World>, StarException> world() const;
    // Returns empty if not currently in a world.
    std::optional<std::reference_wrapper<World>> maybe_world() const;

    // Specifies if the entity is to be saved to disk alongside the sector or
    // despawned.
    bool persistent() const;

    // Entity should keep any sector it is in alive.  Default implementation
    // returns false.
    bool keep_alive() const;

    // If set, then the entity will be discoverable by its unique id and will be
    // indexed in the stored world.  Unique ids must be different across all
    // entities in a single world.
    std::optional<String> unique_id() const;

    // EntityMode will only be set if the entity is initialized, if the entity is
    // uninitialized then isMaster and isSlave will both return false.
    std::optional<EntityMode> entity_mode() const;
    bool is_master() const;
    bool is_slave() const;
protected:
    explicit Entity(Root& root);
    // Only entities that draw their controller rotation need these endpoints.
    // An immediate network update can already have changed the controller
    // before the next tick starts. Keep the last completed pose in that case.
    struct PresentationRotation {
        std::uint64_t epoch = std::numeric_limits<std::uint64_t>::max();
        float previous = 0;
        float current = 0;

        void advance(std::uint64_t tickEpoch, float initial, float next) {
            previous = epoch == tickEpoch ? current : initial;
            current = next;
            epoch = tickEpoch;
        }
        float sample(float interpolation, std::optional<float> travel = {}) const;
    };

    void set_operation_origin(OperationOrigin origin) {
        operationOrigin_ = std::move(origin);
    }
    void set_persistent(bool persistent);
    void set_keep_alive(bool keepAlive);
    void set_unique_id(std::optional<String> uniqueId);
    void set_team(EntityDamageTeam newTeam);
    void set_damage_emitter(bool active) noexcept {
        if (damageState_.emitter != active) {
            damageState_.emitter = active;
            publish_damage_activity_();
        }
    }
    void disable_self_damage_notifications() noexcept {
        damageState_.selfNotifications = false;
        publish_damage_activity_();
    }
private:
    friend class EntityMap;
    // Bound only after the ordered view is built. Borrow the vector, not a
    // word: the next membership rebuild can relocate its backing storage.
    using ActivityWords = std::vector<std::uint64_t>;
    std::optional<std::reference_wrapper<ActivityWords>> damageWords_;
    std::uint32_t damageOrdinal_ = 0;
    void publish_damage_activity_() const noexcept {
        if (!damageWords_)
            return;
        auto& word = damageWords_->get()[damageOrdinal_ / 64];
        auto bit = std::uint64_t{1} << (damageOrdinal_ % 64);
        word = (word & ~bit) | (damageState_.active() ? bit : 0);
    }
    Root& root_;
    EntityTrace spawnTrace_;
    OperationOrigin operationOrigin_;
    EntityId entityId_;
    std::optional<EntityMode> entityMode_;
    bool persistent_;
    bool keepAlive_;
    std::optional<String> uniqueId_;
    std::uint64_t uniqueIdVersion_ = 0;
    std::optional<std::reference_wrapper<World>> world_;
    DamageState damageState_;
    std::uint64_t presentationEpoch_ = 0;
};

// Explicit handoffs (packets, timers, script workers) override synchronous
// entity ownership. Context is a value and can safely cross threads.
class OperationScope {
public:
    struct Context {
        std::uint64_t domain = 0;
        OperationOrigin origin;
    };

    OperationScope(World const& world, OperationOrigin origin);
    explicit OperationScope(Entity const& entity);
    explicit OperationScope(Context context);
    ~OperationScope();
    OperationScope(OperationScope const&) = delete;
    OperationScope& operator=(OperationScope const&) = delete;

    static Context capture();
private:
    friend class World;
    static Context current_(std::uint64_t domain);
    using Link = std::optional<std::reference_wrapper<OperationScope const>>;
    static thread_local Link gCurrent;
    Link previous_;
    Context context_;
};

// Synchronous frames borrow the owner and labels. Only capture at a failure or
// handoff; a restored trace is a boundary, not a child of the draining thread.
class EntityTraceScope {
public:
    EntityTraceScope(Entity const& entity, std::string_view operation,
                     std::string_view detail = {});
    EntityTraceScope(EntityId id, std::string_view operation, std::string_view detail = {});
    explicit EntityTraceScope(std::string_view operation, std::string_view detail = {});
    explicit EntityTraceScope(EntityTrace saved);
    ~EntityTraceScope();
    EntityTraceScope(EntityTraceScope const&) = delete;
    EntityTraceScope& operator=(EntityTraceScope const&) = delete;

    [[nodiscard]] static EntityTrace capture(EntityTrace const& prefix = {});
private:
    friend class OperationScope;
    using Link = std::optional<std::reference_wrapper<EntityTraceScope const>>;
    static thread_local Link gCurrent;
    Link previous_;
    std::optional<std::reference_wrapper<Entity const>> entity_;
    EntityId id_ = NULL_ENTITY_ID;
    std::string_view operation_;
    std::string_view detail_;
    EntityTrace saved_;
};

[[nodiscard]] inline EntityTrace capture_entity_trace() {
    return EntityTraceScope::capture();
}
[[nodiscard]] StarException with_entity_trace(StarException error);

// Borrowed only during the call. A packet or a failed init may have an assigned
// ID before an Entity exists or after it has already rolled its binding back.
struct EntityDiagnosticBinding {
    std::optional<std::reference_wrapper<World>> world;
    EntityId id = NULL_ENTITY_ID;
    std::optional<EntityMode> mode;
};

AssetRenderContext entity_render_context(Entity const& entity,
                                         std::optional<std::uint32_t> layer = {});

void add_entity_asset(ExceptionSummary::EntityDetail& detail,
                      std::shared_ptr<AssetOrigin const> const& origin);
void add_entity_image(ExceptionSummary::EntityDetail& detail, Root& root, String const& basePath);

[[nodiscard]] StarException with_entity_context(StarException error, EntityType type,
                                                std::string_view stage,
                                                EntityDiagnosticBinding binding = {});
[[nodiscard]] StarException with_entity_context(StarException error, Entity const& entity,
                                                std::string_view stage,
                                                std::string_view worldId = {});
[[nodiscard]] std::expected<void, StarException>
init_entity_with_context(Entity& entity, World& world, EntityId id, EntityMode mode);
[[nodiscard]] std::expected<void, StarException> uninit_entity_with_context(Entity& entity);

template <typename EntityT>
using EntityCallbackOf =
    std::function<std::expected<void, StarException>(std::shared_ptr<EntityT> const&)>;

template <typename EntityT>
using EntityFilterOf =
    std::function<std::expected<bool, StarException>(std::shared_ptr<EntityT> const&)>;

using EntityCallback = EntityCallbackOf<Entity>;

// Applied only to actor registrations, never cached with the spatial window.
struct ActorFilter {
    using Types = std::bitset<std::to_underlying(ENTITY_TYPE_NAMES.back().first) + 1>;
    Types types = ~Types{};
    EntityId excluded = NULL_ENTITY_ID;

    bool accepts(EntityType type, EntityId id) const noexcept {
        return id != excluded && types[std::to_underlying(type)];
    }
};
using EntityFilter = EntityFilterOf<Entity>;

// Filters based first on dynamic casting to the given type, then optionally on
// the given derived type filter.
template <typename EntityT>
EntityFilter entity_type_filter(EntityFilterOf<EntityT> filter = {}) {
    return [filter](std::shared_ptr<Entity> const& e) -> std::expected<bool, StarException> {
        if (auto entity = as<EntityT>(e)) {
            if (!filter)
                return true;
            return filter(entity);
        } else {
            return false;
        }
    };
}
}  // namespace Star

export module star.entity;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::World;
using ::Star::DamageNotification;
using ::Star::Entity;
using ::Star::with_entity_context;
using ::Star::entity_render_context;
using ::Star::add_entity_asset;
using ::Star::add_entity_image;
using ::Star::EntityDiagnosticBinding;
using ::Star::OperationOrigin;
using ::Star::OperationScope;
using ::Star::EntityTrace;
using ::Star::EntityTraceScope;
using ::Star::capture_entity_trace;
using ::Star::with_entity_trace;
using ::Star::init_entity_with_context;
using ::Star::uninit_entity_with_context;
using ::Star::EntityExceptionTag;
using ::Star::EntityException;
using ::Star::ClientEntityMode;
using ::Star::CLIENT_ENTITY_MODE_NAMES;
using ::Star::EntityType;
using ::Star::is_actor_type;
using ::Star::ENTITY_TYPE_NAMES;
using ::Star::EntityCallbackOf;
using ::Star::EntityFilterOf;
using ::Star::EntityCallback;
using ::Star::ActorFilter;
using ::Star::EntityFilter;
using ::Star::entity_type_filter;
}  // namespace Star
