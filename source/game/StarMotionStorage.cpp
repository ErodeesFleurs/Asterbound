import std;
import star.motion_storage;
import star.simulation_batches;
import star.format;
import star.math_common;
import star.simulation_boundary;
import star.poly;
import star.rect;
import star.vector;

namespace Star {

// Only predict free motion. Scripts, seat overrides, platform carry and
// contact resolution still observe the original ordered world.
std::expected<void, StarException> MotionStorage::prepare(float dt, SimulationBatches batches) {
    // At 1,000 rows dispatch still costs more than the scalar integration.
    constexpr std::size_t GRAIN = 512;
    if (!batches.parallel(rows_.size(), GRAIN)) {
        predictions_.clear();
        return {};
    }
    auto vx = column<MotionScalar::Vx>();
    auto vy = column<MotionScalar::Vy>();
    auto limit = column<MotionScalar::MaxStep>();
    predictions_.resize(rows_.size());
    predictionDt_ = dt;
    auto result = batches.run(rows_.size(), GRAIN,
        [&](std::size_t first, std::size_t end, std::size_t) -> std::expected<void, StarException> {
            for (auto i = first; i < end; ++i) {
                Vec2F velocity(vx[i], vy[i]);
                unsigned steps = 1;
                if (limit[i] > 0) {
                    auto count = std::floor(vmag(velocity) * dt / limit[i]) + 1;
                    // Invalid inputs must fail at their original turn, not here.
                    if (!is_finite(count) || count < 1 ||
                        static_cast<double>(count) > std::numeric_limits<unsigned>::max()) {
                        predictions_[i].steps = 0;
                        continue;
                    }
                    steps = static_cast<unsigned>(count);
                }
                predictions_[i] = {handles_[i], revisions_[i].version, steps, velocity * (dt / steps)};
            }
            return {};
        });
    if (!result)
        predictions_.clear();
    return result;
}

MotionStorage::~MotionStorage() {
    // An entity can outlive its world through a script, player or effect owner.
    while (!rows_.empty())
        detach_(static_cast<std::uint32_t>(rows_.size() - 1));
}

MotionRow::~MotionRow() {
    if (bound()) {
        auto& row = std::get<Bound>(location_);
        row.storage.detach_(row.index);
    }
}

void MotionStorage::bind_(EntityHandle handle, MotionRow& row) {
    auto const& local = std::get<MotionRow::Local>(row.location_);
    auto i = static_cast<std::uint32_t>(rows_.size());
    if (handle.slot >= sparse_.size())
        sparse_.resize(std::size_t(handle.slot) + 1, ABSENT);
    sparse_[handle.slot] = i;
    rows_.push_back(std::ref(row));
    handles_.push_back(handle);
    revisions_.push_back({1, std::to_underlying(MotionChange::All)});
    for (std::size_t j = 0; j < SCALARS; ++j)
        scalars_[j].push_back(local.scalars[j]);
    for (std::size_t j = 0; j < FLAGS; ++j)
        flags_[j].push_back(local.flags[j]);
    row.location_.emplace<MotionRow::Bound>(*this, i);
    dirtyBounds_ |= row.boundsDirty_;
}

void MotionStorage::release_(EntityHandle handle) {
    if (auto i = index(handle))
        detach_(*i);
}

void MotionStorage::detach_(std::uint32_t i) {
    auto& local = rows_[i].get().location_.emplace<MotionRow::Local>();
    auto pop = [i](auto& column) {
        auto value = column[i];
        column[i] = column.back();
        column.pop_back();
        return value;
    };
    for (std::size_t j = 0; j < SCALARS; ++j)
        local.scalars[j] = pop(scalars_[j]);
    for (std::size_t j = 0; j < FLAGS; ++j)
        local.flags[j] = pop(flags_[j]);
    sparse_[pop(handles_).slot] = ABSENT;
    pop(revisions_);
    pop(rows_);
    if (i < rows_.size()) {
        sparse_[handles_[i].slot] = i;
        std::get<MotionRow::Bound>(rows_[i].get().location_).index = i;
    }
}

RectF MotionRow::local_bounds_(float angle) {
    using enum MotionScalar;
    // An actor's seat can override the physical angle. Never publish that
    // transient transform into the controller's physical shape cache.
    bool physical = angle == scalar_(Rotation);
    if (!physical || boundsDirty_) {
        auto bounds = RectF::null();
        for (auto const& vertex : shape_)
            bounds.combine(vertex.rotate(angle));
        if (physical) {
            scalar_(Left) = bounds.x_min();
            scalar_(Bottom) = bounds.y_min();
            scalar_(Right) = bounds.x_max();
            scalar_(Top) = bounds.y_max();
            boundsDirty_ = false;
        }
        return bounds;
    }
    return RectF(scalar_(Left), scalar_(Bottom), scalar_(Right), scalar_(Top));
}

void MotionStorage::refresh_bounds_() const {
    if (!dirtyBounds_)
        return;
    for (auto row : rows_)
        if (row.get().boundsDirty_)
            row.get().local_bounds_(row.get().scalar_(MotionScalar::Rotation));
    dirtyBounds_ = false;
}

}  // namespace Star
