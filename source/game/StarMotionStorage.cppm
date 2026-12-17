module;
import std;
import star.simulation_boundary;
import star.simulation_batches;
import star.format;
import star.poly;
import star.rect;
import star.vector;

namespace Star {

// The controller operates on the very same scalars as the column reader. Only
// unregistered controllers (construction, rejection, teardown) use inline values.
enum class MotionScalar : std::uint8_t {
    X, Y, Rotation, Vx, Vy, Mass, GravityMultiplier, SpeedLimit, MaxStep,
    Left, Bottom, Right, Top, Count
};
enum class MotionFlag : std::uint8_t {
    Colliding, Stuck, NullColliding, Grounded, ZeroG, CollisionEnabled, GravityEnabled, Count
};

enum class MotionChange : std::uint8_t {
    Position = 1, Rotation = 2, Velocity = 4, Physics = 8, Contact = 16, Shape = 32, All = 63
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

class MotionStorage {
    friend class MotionRow;
    friend class EntityMap;
    friend class EntityRegistry;
    static constexpr auto SCALARS = std::to_underlying(MotionScalar::Count);
    static constexpr auto FLAGS = std::to_underlying(MotionFlag::Count);
    static constexpr auto ABSENT = std::numeric_limits<std::uint32_t>::max();
    // A byte per flag, not vector<bool>: network fields borrow a real bool.
    struct Flag { bool value = false; };
    std::array<std::vector<float>, SCALARS> scalars_;
    std::array<std::vector<Flag>, FLAGS> flags_;
    std::vector<MotionRevision> revisions_;
    std::vector<EntityHandle> handles_;
    std::vector<std::reference_wrapper<MotionRow>> rows_;
    std::vector<std::uint32_t> sparse_;
    mutable bool dirtyBounds_ = false;
    struct Prediction {
        EntityHandle handle;
        std::uint64_t version;
        unsigned steps;
        Vec2F movement;
    };
    std::vector<Prediction> predictions_;
    float predictionDt_ = 0;

    void bind_(EntityHandle handle, MotionRow& row);
    void release_(EntityHandle handle);
    void detach_(std::uint32_t index);
    void refresh_bounds_() const;
public:
    MotionStorage() = default;
    MotionStorage(MotionStorage const&) = delete;
    MotionStorage& operator=(MotionStorage const&) = delete;
    ~MotionStorage();
    [[nodiscard]] std::expected<void, StarException>
    prepare(float dt, SimulationBatches batches);

    // These read-only views are owner-thread borrows, invalidated by structural
    // edits. Pose is the physical pose, not the actor's temporary seat override.
    std::span<EntityHandle const> handles() const& { return handles_; }
    std::span<MotionRevision const> revisions() const& { return revisions_; }
    template <MotionScalar Field>
    requires (Field < MotionScalar::Count)
    std::span<float const> column() const& {
        if constexpr (Field >= MotionScalar::Left)
            refresh_bounds_();
        return scalars_[std::to_underlying(Field)];
    }
    template <MotionFlag Field>
    requires (Field < MotionFlag::Count)
    auto column() const& {
        return std::span<Flag const>(flags_[std::to_underlying(Field)]) |
               std::views::transform(&Flag::value);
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
        return true;
    }
};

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

    void changed_(MotionChange change) {
        if (change == MotionChange::Rotation || change == MotionChange::Shape)
            boundsDirty_ = true;
        if (location_.index() == 1) {
            auto& row = std::get<Bound>(location_);
            if (change == MotionChange::Rotation || change == MotionChange::Shape)
                row.storage.dirtyBounds_ = true;
            auto& revision = row.storage.revisions_[row.index];
            revision.mask |= std::to_underlying(change);
            ++revision.version;
        }
    }

    float& scalar_(MotionScalar field) {
        auto i = std::to_underlying(field);
        if (location_.index() == 0)
            return std::get<Local>(location_).scalars[i];
        auto& row = std::get<Bound>(location_);
        return row.storage.scalars_[i][row.index];
    }
    bool& flag_(MotionFlag field) {
        auto i = std::to_underlying(field);
        if (location_.index() == 0)
            return std::get<Local>(location_).flags[i].value;
        auto& row = std::get<Bound>(location_);
        return row.storage.flags_[i][row.index].value;
    }

    RectF local_bounds_(float angle);
    std::optional<MotionStorage::Prediction> prediction_(float dt) const {
        if (!bound())
            return {};
        auto const& [storage, i] = std::get<Bound>(location_);
        if (i >= storage.predictions_.size() || storage.predictionDt_ != dt)
            return {};
        auto const& prediction = storage.predictions_[i];
        if (!prediction.steps || prediction.handle != storage.handles_[i] ||
            prediction.version != storage.revisions_[i].version)
            return {};
        return prediction;
    }
public:
    MotionRow() = default;
    MotionRow(MotionRow const&) = delete;
    MotionRow& operator=(MotionRow const&) = delete;
    ~MotionRow();
    bool bound() const { return location_.index() == 1; }

    template <MotionScalar Field>
    struct Scalar {
        MotionRow& row;
        float const& get() const { return row.scalar_(Field); }
        void set(float value) const {
            auto& target = row.scalar_(Field);
            if (std::bit_cast<std::uint32_t>(target) == std::bit_cast<std::uint32_t>(value))
                return;
            target = value;
            using enum MotionScalar;
            constexpr auto change = Field == X || Field == Y ? MotionChange::Position
                                  : Field == Rotation ? MotionChange::Rotation
                                  : Field == Vx || Field == Vy ? MotionChange::Velocity
                                  : MotionChange::Physics;
            row.changed_(change);
        }
    };
    template <MotionFlag Field>
    struct Flag {
        MotionRow& row;
        bool const& get() const { return row.flag_(Field); }
        void set(bool value) const {
            auto& target = row.flag_(Field);
            if (target == value)
                return;
            target = value;
            row.changed_(Field >= MotionFlag::CollisionEnabled ? MotionChange::Physics
                                                               : MotionChange::Contact);
        }
    };
    struct Shape {
        MotionRow& row;
        PolyF const& get() const { return row.shape_; }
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
using ::Star::MotionStorage;
}  // namespace Star
