module;
import std;
import star.simulation_boundary;
import star.performance;
import star.simulation_batches;
import star.format;
import star.poly;
import star.line;
import star.rect;
import star.vector;
import star.world_geometry;
import star.collision_block;
import star.physics_entity;

namespace Star {

// The controller operates on the very same scalars as the column reader. Only
// unregistered controllers (construction, rejection, teardown) use inline values.
enum class MotionScalar : std::uint8_t {
    X,
    Y,
    Rotation,
    Vx,
    Vy,
    Mass,
    GravityMultiplier,
    SpeedLimit,
    MaxStep,
    MaxCorrection,
    AirBuoyancy,
    LiquidBuoyancy,
    AirFriction,
    LiquidFriction,
    Left,
    Bottom,
    Right,
    Top,
    Count
};
enum class MotionFlag : std::uint8_t {
    Colliding,
    Stuck,
    NullColliding,
    Grounded,
    ZeroG,
    CollisionEnabled,
    GravityEnabled,
    FrictionEnabled,
    Count
};

enum class MotionChange : std::uint8_t {
    Position = 1,
    Rotation = 2,
    Velocity = 4,
    Physics = 8,
    Contact = 16,
    Shape = 32,
    All = 63
};

struct MotionRevision {
    std::uint64_t version = 0;
    std::uint8_t mask = 0;
    bool changed(MotionChange field) const {
        return (mask & std::to_underlying(field)) != 0;
    }
};

class MotionRow;
class EntityMap;
class EntityRegistry;
class MovementController;

class MotionStorage;

// Only scriptless masters enter the dense pool. Detached owners (including
// delayed destroy actions) retain their last committed state, not a slot ID.
class ProjectileRow {
    friend class MotionStorage;
public:
    enum class Phase : std::uint8_t {
        Live,
        Collisions,
        Reap,
        Hit,
        Timeout,
        Render,
        Script,
        Complete
    };
    enum class Effects : std::uint8_t { Pending, Published, Collecting };

    struct State {
        float elapsed = 0;
        float power = 0;
        float multiplier = 1;
        float acceleration = 0;
        int bounces = 0;
        Phase phase = Phase::Live;
        Effects effects = Effects::Pending;
        bool touching = false;
        bool collided = false;
        Line2F travel;

        void publish_motion(Vec2F position, float dt) {
            travel.min() = travel.max();
            travel.max() = position;
            elapsed += dt;
        }
        bool contact_edge(bool solid) {
            return !std::exchange(touching, solid) && solid;
        }
        void invalidate_effects() {
            if (effects == Effects::Published)
                effects = Effects::Pending;
        }
    };

    ProjectileRow() = default;
    ProjectileRow(ProjectileRow const&) = delete;
    ProjectileRow& operator=(ProjectileRow const&) = delete;
    template <typename Self>
    auto& get(this Self& self);
    float lifetime() const;
    void set_lifetime(float value);
    void advance_lifetime(float dt);
private:
    struct Bound {
        MotionStorage& storage;
        std::uint32_t index;
    };
    struct Local {
        State state;
        float lifetime;
    };
    std::variant<Local, Bound> location_{Local{}};
};

class MotionStorage {
public:
    struct Sample {
        float gravity;
        float immersion;

        float effective_gravity(float multiplier, float liquid, float air) const {
            float buoyancy = liquid * immersion + air * (1.f - immersion);
            return gravity * multiplier * (1.f - buoyancy);
        }

        static float drag(float wet, float liquid, float air, std::optional<float> ground,
                          float mass, float dt) {
            float friction = wet * liquid + (1.f - wet) * air;
            if (ground)
                friction = std::max(friction, *ground);
            return std::clamp(friction / mass * dt, 0.f, 1.f);
        }
    };
    using Sampler = std::function<std::optional<Sample>(Vec2F, RectF)>;
private:
    friend class MovementController;
    friend class MotionRow;
    friend class ProjectileRow;
    friend class EntityMap;
    friend class EntityRegistry;
    friend struct WorldServerTestAccess;
    static constexpr auto SCALARS = std::to_underlying(MotionScalar::Count);
    static constexpr auto FLAGS = std::to_underlying(MotionFlag::Count);
    static constexpr auto ABSENT = std::numeric_limits<std::uint32_t>::max();
    // A byte per flag, not vector<bool>: network fields borrow a real bool.
    struct Flag {
        bool value = false;
    };
    // One tile per activity word. Appending a page never relocates existing
    // network fields. Dense indices, unlike page addresses, can still move.
    struct alignas(64) Tile {
        std::array<std::array<float, 64>, SCALARS> scalars;
        std::array<std::array<Flag, 64>, FLAGS> flags;
    };
    using Page = std::array<Tile, 4>;
    std::vector<std::unique_ptr<Page>> pages_;
    Tile& tile_(std::size_t i) {
        return (*pages_[i / 256])[i / 64 % 4];
    }
    Tile const& tile_(std::size_t i) const {
        return (*pages_[i / 256])[i / 64 % 4];
    }
    std::vector<MotionRevision> revisions_;
    std::vector<EntityHandle> handles_;
    // The two pools are packed independently. Keep both swap-removal
    // indices here so free flight never chases a pointer into an entity.
    enum class Role : std::uint8_t { Controller, Script, Replica, Flight };
    struct Row {
        std::reference_wrapper<MotionRow> owner;
        std::uint32_t flight;
        Role role;
    };
    std::vector<Row> rows_;
    std::vector<std::uint32_t> sparse_;
    // Independent consumers: presentation acknowledgements must not put a
    // pending physics update to sleep. One bit per dense row in each set.
    struct Activity {
        std::uint64_t changed = 0;
        std::uint64_t accelerated = 0;
        std::uint64_t flights = 0;
        std::uint64_t collision = 0;
        std::uint64_t passive = 0;
        mutable std::uint64_t bounds = 0;
        std::uint64_t velocity = 0;
        std::uint64_t moving = 0;
    };
    std::vector<Activity> activity_;
    // Indexed like predictions, not live rows. Only the owner consumes bits
    // after staged_ validates the row's handle, revision and time step.
    std::vector<std::uint64_t> pendingImpulses_;
    // Keep the collision-only scan off the common 64-byte activity rows.
    std::vector<std::uint64_t> islandCandidates_;
    bool trackChanges_ = false;
    static constexpr std::uint64_t bit_(std::size_t i) {
        return std::uint64_t{1} << (i % 64);
    }
    void track_velocity_(std::uint32_t i) {
        auto const& scalars = tile_(i).scalars;
        bool moving = scalars[std::to_underlying(MotionScalar::Vx)][i % 64] != 0 ||
                      scalars[std::to_underlying(MotionScalar::Vy)][i % 64] != 0;
        auto& word = activity_[i / 64];
        auto bit = bit_(i);
        word.moving = (word.moving & ~bit) | (moving ? bit : 0);
    }
    void track_(std::uint32_t i);
    void classify_(std::uint32_t i);
    mutable bool dirtyBounds_ = false;
    struct Flight {
        std::reference_wrapper<ProjectileRow> owner;
        std::reference_wrapper<MovementController> controller;
        std::uint32_t row;
    };
    std::vector<Flight> flights_;
    // One authoritative column. Debit only at commit, after earlier hits.
    std::vector<float> lifetimes_;
    std::vector<ProjectileRow::State> flightStates_;
    // Only this value crosses the controller's callback boundary. Never borrow
    // a prediction across a world query that may grow or repack the storage.
    struct Integration {
        unsigned steps;
        Vec2F movement;
        // A free path stores the final world-limited target; collision paths
        // store the first swept broad-phase region. Never cache world hits.
        std::variant<std::monostate, Vec2F, RectF> path;
    };
    struct Prediction {
        EntityHandle handle;
        std::uint64_t version;
        Vec2F velocity;
        Integration integration;
    };
    static_assert(sizeof(Prediction) <= 64);
    std::vector<Prediction> predictions_;
    struct Passive {
        Vec2F position;
        Sample input;
        float gravity;
        float friction;
    };
    // Packed side streams have an independent rank directory per 64 rows.
    // A single wet shot no longer initializes an optional for every entity.
    struct BatchWord {
        std::uint64_t mask = 0;
        std::uint32_t first = 0;

        void append(std::size_t i, std::size_t index) {
            if (!mask)
                first = static_cast<std::uint32_t>(index);
            mask |= bit_(i);
        }
        std::optional<std::size_t> lookup(std::size_t i) const {
            auto bit = bit_(i);
            if (!(mask & bit))
                return {};
            return first + std::popcount(mask & (bit - 1));
        }
    };
    std::uint64_t preparation_ = 0;
    std::vector<BatchWord> sampled_;
    struct SampleRow {
        std::uint32_t row;
        Passive value;
    };
    std::vector<SampleRow> passive_;
    bool sampledReady_ = false;
    bool sample_(Sampler const& sample);
    [[nodiscard]] std::expected<void, StarException> apply_samples_(SimulationBatches batches);

    struct CollisionResult {
        Vec2F movement;
        Vec2F correction;
        std::optional<MovingCollisionId> surfaceMovingCollisionId;
        bool isStuck = false;
        bool onGround = false;
        Vec2F groundSlope;
        CollisionKind collisionKind = CollisionKind::Null;
    };
    struct CollisionPoly {
        PolyF poly;
        RectF polyBounds;
        Vec2F sortPosition;
        std::optional<MovingCollisionId> movingCollisionId;
        CollisionKind collisionKind = CollisionKind::Null;
        float sortDistance = 0;
        std::uint32_t ordinal = 0;
    };
    // The shape and previous terrain are frozen only between gather and join.
    // No controller or world access is needed by the range solver.
    struct IslandInput {
        std::reference_wrapper<PolyF const> shape;
        std::span<CollisionPoly const> terrain;
        Vec2F position;
        float rotation;
        Vec2F movement;
        float dt;
        float correction;
        std::size_t offset;
    };
    struct TerrainIsland {
        PolyF body;
        Vec2F movement;
        float dt;
        float correction;
        std::size_t offset;
        std::size_t count;
        std::optional<CollisionResult> result;
    };
    std::vector<IslandInput> islandInputs_;
    std::vector<BatchWord> islandIndex_;
    std::vector<CollisionPoly> islandTerrain_;
    std::vector<TerrainIsland> islands_;
    std::size_t reusedPredictions_ = 0;
    std::size_t acceptedPredictions_ = 0;
    std::size_t directCommits_ = 0;
    std::size_t movingCommits_ = 0;
    std::size_t acceptedIslands_ = 0;
    static constexpr std::size_t COAST_GRAIN = 8192;
    bool worth_staging_() const {
        // Each plan touches a whole motion row, even if it has no flight.
        if (flights_.size() < 1024 || flights_.size() * 2 < rows_.size())
            return false;
        if (SimulationBatches::partition_count(rows_.size(), COAST_GRAIN) > 1)
            return true;
        // Single-partition free flight cannot amortize a plan per moving row.
        // Keep sparse reuse and contact/environment staging. Velocity dirty
        // bits are acknowledged independently and cannot indicate motion.
        std::size_t moving = 0;
        for (auto const& word : activity_) {
            if (word.accelerated || word.collision || word.passive)
                return true;
            moving += std::popcount(word.moving & word.flights);
        }
        return moving <= rows_.size() / 4;
    }
    float predictionDt_ = 0;
    WorldGeometry predictionGeometry_;

    [[nodiscard]] std::size_t prepare_range_(std::size_t first, std::size_t end, bool packed);
    struct FlightBinding {
        ProjectileRow& owner;
        MovementController& controller;
    };
    void bind_(EntityHandle handle, MotionRow& row, std::optional<FlightBinding> projectile,
               Role role);
    void release_(EntityHandle handle);
    void detach_(std::uint32_t index);
    void refresh_bounds_() const;
public:
    MotionStorage() = default;
    MotionStorage(MotionStorage const&) = delete;
    MotionStorage& operator=(MotionStorage const&) = delete;
    ~MotionStorage();
    [[nodiscard]] std::expected<void, StarException> prepare(float dt, SimulationBatches batches,
                                                             WorldGeometry const& geometry);

    // These read-only views are owner-thread borrows, invalidated by structural
    // edits. Pose is the physical pose, not the actor's temporary seat override.
    std::span<EntityHandle const> handles() const& {
        return handles_;
    }
    std::span<MotionRevision const> revisions() const& {
        return revisions_;
    }
    template <MotionScalar field>
    requires(field < MotionScalar::Count)
    auto column() const& {
        if constexpr (field >= MotionScalar::Left)
            refresh_bounds_();
        return std::views::iota(std::size_t{}, rows_.size()) |
               std::views::transform([this](std::size_t i) -> float const& {
                   return tile_(i).scalars[std::to_underlying(field)][i % 64];
               });
    }
    template <MotionFlag field>
    requires(field < MotionFlag::Count)
    auto column() const& {
        return std::views::iota(std::size_t{}, rows_.size()) |
               std::views::transform([this](std::size_t i) {
                   return tile_(i).flags[std::to_underlying(field)][i % 64].value;
               });
    }

    template <MotionScalar... fields, typename Visit>
    requires(sizeof...(fields) > 0 && ((fields < MotionScalar::Count) && ...))
    void each_chunk(Visit&& visit) const& {
        if constexpr (((fields >= MotionScalar::Left) || ...))
            refresh_bounds_();
        for (std::size_t i = 0; i < rows_.size(); i += 64) {
            auto const& tile = tile_(i);
            auto n = std::min<std::size_t>(64, rows_.size() - i);
            std::invoke(visit, i, std::span(tile.scalars[std::to_underlying(fields)]).first(n)...);
        }
    }

    std::optional<std::uint32_t> index(EntityHandle handle) const {
        if (handle.slot >= sparse_.size())
            return {};
        auto i = sparse_[handle.slot];
        if (i == ABSENT || handles_[i] != handle)
            return {};
        return i;
    }
    // The owner may commit a consumed batch after callbacks. A late commit
    // must not clear newer writes, or writes to a replacement in the same slot.
    bool acknowledge(EntityHandle handle, std::uint64_t version, MotionChange consumed) {
        auto i = index(handle);
        if (!i || revisions_[*i].version != version)
            return false;
        revisions_[*i].mask &= ~std::to_underlying(consumed);
        if (std::to_underlying(consumed) & std::to_underlying(MotionChange::Velocity))
            activity_[*i / 64].velocity &= ~bit_(*i);
        return true;
    }
};

template <typename Self>
auto& ProjectileRow::get(this Self& self) {
    if (self.location_.index() == 0)
        return std::get<Local>(self.location_).state;
    auto const& link = std::get<Bound>(self.location_);
    auto& state = link.storage.flightStates_[link.index];
    if constexpr (std::is_const_v<Self>)
        return std::as_const(state);
    else
        return state;
}

inline float ProjectileRow::lifetime() const {
    if (auto local = std::get_if<Local>(&location_))
        return local->lifetime;
    auto const& [storage, i] = std::get<Bound>(location_);
    return storage.lifetimes_[i];
}

inline void ProjectileRow::set_lifetime(float value) {
    if (auto local = std::get_if<Local>(&location_)) {
        local->lifetime = value;
        return;
    }
    auto const& [storage, i] = std::get<Bound>(location_);
    storage.lifetimes_[i] = value;
}

inline void ProjectileRow::advance_lifetime(float dt) {
    set_lifetime(std::max(lifetime() - dt, 0.0f));
}

class MotionRow {
    friend class MotionStorage;
    friend class MovementController;
    struct Local {
        std::array<float, MotionStorage::SCALARS> scalars{};
        std::array<MotionStorage::Flag, MotionStorage::FLAGS> flags{};
    };
    struct Bound {
        Bound(MotionStorage& storage, std::uint32_t index) : storage(storage), index(index) {}
        MotionStorage& storage;
        std::uint32_t index;
    };
    std::variant<Local, Bound> location_{Local{}};
    PolyF shape_;
    bool boundsDirty_ = true;
    bool islandCandidate_ = false;
    void set_island_candidate_(bool eligible) {
        if (islandCandidate_ == eligible)
            return;
        islandCandidate_ = eligible;
        if (auto link = std::get_if<Bound>(&location_)) {
            auto& word = link->storage.islandCandidates_[link->index / 64];
            auto bit = MotionStorage::bit_(link->index);
            word = (word & ~bit) | (eligible ? bit : 0);
        }
    }
    std::uint64_t positionVersion_ = 1;

    void changed_(MotionChange change) {
        if (change == MotionChange::Position)
            ++positionVersion_;
        bool const geometry = change == MotionChange::Rotation || change == MotionChange::Shape;
        if (geometry)
            boundsDirty_ = true;
        if (location_.index() == 1) {
            auto& row = std::get<Bound>(location_);
            if (row.storage.trackChanges_)
                row.storage.activity_[row.index / 64].changed |= MotionStorage::bit_(row.index);
            if (geometry) {
                row.storage.activity_[row.index / 64].bounds |= MotionStorage::bit_(row.index);
                row.storage.dirtyBounds_ = true;
            }
            if (change == MotionChange::Velocity) {
                row.storage.activity_[row.index / 64].velocity |= MotionStorage::bit_(row.index);
                auto const& moving = row.storage.activity_[row.index / 64].moving;
                auto bit = MotionStorage::bit_(row.index);
                bool idle = performance::ENABLED && !(moving & bit);
                row.storage.track_velocity_(row.index);
                if (idle && (moving & bit))
                    ++performance::gEntityWork.woken;
            }
            if (change == MotionChange::Physics)
                row.storage.classify_(row.index);
            auto& revision = row.storage.revisions_[row.index];
            revision.mask |= std::to_underlying(change);
            ++revision.version;
        }
    }

    // Resolve a packed row once per read. Return values only: world calls
    // can repack the pool before the next publication.
    template <MotionScalar x, MotionScalar y>
    Vec2F pair_() const {
        constexpr auto X = std::to_underlying(x);
        constexpr auto Y = std::to_underlying(y);
        if (auto local = std::get_if<Local>(&location_))
            return {local->scalars[X], local->scalars[Y]};
        auto const& [storage, i] = std::get<Bound>(location_);
        auto const& columns = storage.tile_(i).scalars;
        return {columns[X][i % 64], columns[Y][i % 64]};
    }

    struct Contacts {
        bool colliding;
        bool stuck;
        bool nullColliding;
        bool grounded;
    };
    Contacts contacts_() const {
        using enum MotionFlag;
        auto read = [](auto flag) -> Contacts {
            return {flag(Colliding), flag(Stuck), flag(NullColliding), flag(Grounded)};
        };
        if (auto local = std::get_if<Local>(&location_))
            return read([&](MotionFlag f) { return local->flags[std::to_underlying(f)].value; });
        auto const& [storage, i] = std::get<Bound>(location_);
        auto const& columns = storage.tile_(i).flags;
        return read([&](MotionFlag f) { return columns[std::to_underlying(f)][i % 64].value; });
    }

    float& scalar_(MotionScalar field) {
        auto i = std::to_underlying(field);
        if (location_.index() == 0)
            return std::get<Local>(location_).scalars[i];
        auto& row = std::get<Bound>(location_);
        return row.storage.tile_(row.index).scalars[i][row.index % 64];
    }
    bool& flag_(MotionFlag field) {
        auto i = std::to_underlying(field);
        if (location_.index() == 0)
            return std::get<Local>(location_).flags[i].value;
        auto& row = std::get<Bound>(location_);
        return row.storage.tile_(row.index).flags[i][row.index % 64].value;
    }

    RectF local_bounds_(float angle);
    bool native_flight_() const {
        auto link = std::get_if<Bound>(&location_);
        return link && link->storage.rows_[link->index].role == MotionStorage::Role::Flight;
    }
    void record_direct_commit_(bool moving) {
        auto& storage = std::get<Bound>(location_).storage;
        ++storage.directCommits_;
        storage.movingCommits_ += moving;
    }
    std::optional<std::reference_wrapper<MotionStorage::Prediction>> staged_(float dt) {
        if (!bound())
            return {};
        auto const& [storage, i] = std::get<Bound>(location_);
        if (i >= storage.predictions_.size() || storage.predictionDt_ != dt)
            return {};
        auto& prediction = storage.predictions_[i];
        if (!prediction.integration.steps || prediction.handle != storage.handles_[i] ||
            prediction.version != storage.revisions_[i].version)
            return {};
        return prediction;
    }

    std::optional<MotionStorage::Passive> passive_() const {
        auto const& [storage, i] = std::get<Bound>(location_);
        if (storage.sampledReady_ && i / 64 < storage.sampled_.size())
            if (auto index = storage.sampled_[i / 64].lookup(i))
                return storage.passive_[*index].value;
        return {};
    }

    // The velocity setter only updates controller fields; no callback or
    // structural edit may intervene before accepting its new revision.
    bool apply_flight_velocity_(float dt, auto&& setVelocity) {
        auto staged = staged_(dt);
        if (!staged)
            return false;
        auto const& [storage, i] = std::get<Bound>(location_);
        auto& pending = storage.pendingImpulses_[i / 64];
        auto bit = MotionStorage::bit_(i);
        if (!(pending & bit))
            return false;
        pending &= ~bit;
        auto& prediction = staged->get();
        setVelocity(prediction.velocity);
        prediction.version = storage.revisions_[i].version;
        return true;
    }

    std::optional<MotionStorage::Integration> prediction_(float dt, WorldGeometry const& geometry,
                                                          Vec2F velocity) {
        auto staged = staged_(dt);
        if (!staged || std::get<Bound>(location_).storage.predictionGeometry_ != geometry)
            return {};
        auto& prediction = staged->get();
        if (prediction.velocity != velocity)
            return {};
        ++std::get<Bound>(location_).storage.acceptedPredictions_;
        return prediction.integration;
    }
public:
    MotionRow() = default;
    MotionRow(MotionRow const&) = delete;
    MotionRow& operator=(MotionRow const&) = delete;
    ~MotionRow();
    bool bound() const {
        return location_.index() == 1;
    }

    template <MotionScalar field>
    struct Scalar {
        MotionRow& row;
        float const& get() const {
            return row.scalar_(field);
        }
        void set(float value) const {
            auto& target = row.scalar_(field);
            if (std::bit_cast<std::uint32_t>(target) == std::bit_cast<std::uint32_t>(value))
                return;
            target = value;
            using enum MotionScalar;
            constexpr auto CHANGE = field == X || field == Y     ? MotionChange::Position
                                    : field == Rotation          ? MotionChange::Rotation
                                    : field == Vx || field == Vy ? MotionChange::Velocity
                                                                 : MotionChange::Physics;
            row.changed_(CHANGE);
        }
    };
    template <MotionFlag field>
    struct Flag {
        MotionRow& row;
        bool const& get() const {
            return row.flag_(field);
        }
        void set(bool value) const {
            auto& target = row.flag_(field);
            if (target == value)
                return;
            target = value;
            row.changed_(field >= MotionFlag::CollisionEnabled ? MotionChange::Physics
                                                               : MotionChange::Contact);
        }
    };
    struct Shape {
        MotionRow& row;
        PolyF const& get() const {
            return row.shape_;
        }
        void set(PolyF value) const {
            row.shape_ = std::move(value);
            row.changed_(MotionChange::Shape);
        }
    };
};

}  // namespace Star

export module star.motion_storage;
export namespace Star {
using ::Star::MotionScalar;
using ::Star::MotionFlag;
using ::Star::MotionChange;
using ::Star::MotionRevision;
using ::Star::MotionRow;
using ::Star::ProjectileRow;
using ::Star::MotionStorage;
}  // namespace Star
