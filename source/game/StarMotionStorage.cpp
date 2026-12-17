import std;
import star.motion_storage;
import star.simulation_batches;
import star.format;
import star.math_common;
import star.simulation_boundary;
import star.poly;
import star.rect;
import star.vector;
import star.world_geometry;

namespace Star {

void ProjectileRow::advance_lifetime(float dt) {
    if (location_.index() == 1) {
        auto const& link = std::get<Bound>(location_);
        auto& flight = link.storage.flights_[link.index];
        if (std::exchange(flight.ready, false) && !link.storage.predictions_.empty() &&
            link.storage.predictionDt_ == dt && flight.originalLife == flight.state.lifetime) {
            flight.state.lifetime = flight.nextLife;
            return;
        }
    }
    auto& state = get();
    state.lifetime = std::max(state.lifetime - dt, 0.0f);
}

// Stage values only. The owner commits at the original turn, after earlier
// scripts, hits and removals have had their chance to invalidate a result.
std::expected<void, StarException> MotionStorage::prepare(float dt, SimulationBatches batches,
                                                        WorldGeometry const& geometry) {
    acceptedPredictions_ = 0;
    // At 1,000 rows dispatch still costs more than the scalar integration.
    constexpr std::size_t GRAIN = 512;
    if (!batches.parallel(rows_.size(), GRAIN)) {
        predictions_.clear();
        return {};
    }
    auto vx = column<MotionScalar::Vx>();
    auto vy = column<MotionScalar::Vy>();
    auto limit = column<MotionScalar::MaxStep>();
    auto x = column<MotionScalar::X>();
    auto y = column<MotionScalar::Y>();
    auto collisions = column<MotionFlag::CollisionEnabled>();
    auto rotation = column<MotionScalar::Rotation>();
    auto correction = column<MotionScalar::MaxCorrection>();
    predictions_.resize(rows_.size());
    predictionDt_ = dt;
    predictionGeometry_ = geometry;
    auto result = batches.run(rows_.size(), GRAIN,
        [&](std::size_t first, std::size_t end, std::size_t) -> std::expected<void, StarException> {
            for (auto i = first; i < std::min(end, flights_.size()); ++i) {
                auto& flight = flights_[i];
                flight.originalLife = flight.state.lifetime;
                flight.nextLife = std::max(flight.originalLife - dt, 0.0f);
                flight.ready = true;
            }
            for (auto i = first; i < end; ++i) {
                auto const& row = rows_[i];
                Vec2F velocity(vx[i], vy[i]);
                if (row.flight != ABSENT) {
                    auto acceleration = flights_[row.flight].state.acceleration;
                    velocity += (velocity.normalized() * acceleration) * dt;
                }
                unsigned steps = 1;
                if (limit[i] > 0) {
                    auto count = std::floor(vmag(velocity) * dt / limit[i]) + 1;
                    // Invalid inputs must fail at their original turn, not here.
                    if (!is_finite(count) || count < 1 ||
                        static_cast<double>(count) > std::numeric_limits<unsigned>::max()) {
                        predictions_[i] = {};
                        continue;
                    }
                    steps = static_cast<unsigned>(count);
                }
                auto& prediction = predictions_[i];
                prediction = {handles_[i], revisions_[i].version, steps, velocity,
                              velocity * (dt / steps), {}};
                if (row.flight == ABSENT)
                    continue;
                prediction.velocityPending = true;
                Vec2F position(x[i], y[i]);
                if (collisions[i] && !row.owner.get().shape_.empty()) {
                    // Use the same rotate-then-translate order as collision_body.
                    RectF region = RectF::null();
                    float angle = rotation[i];
                    for (auto const& vertex : row.owner.get().shape_)
                        region.combine(vertex.rotate(angle) + position);
                    region = region.padded(correction[i]);
                    region.combine(region.translated(prediction.movement));
                    prediction.path = region;
                } else if (steps <= 64) {
                    // Limit speculative work; very long paths remain ordered.
                    // Wrapping and clamping after every step is observable.
                    for (unsigned j = 1; j < steps; ++j)
                        position = geometry.limit(position + prediction.movement);
                    prediction.path = position + prediction.movement;
                }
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

void MotionStorage::bind_(EntityHandle handle, MotionRow& row,
                          std::optional<std::reference_wrapper<ProjectileRow>> projectile) {
    auto i = static_cast<std::uint32_t>(rows_.size());
    auto index = ABSENT;
    if (projectile) {
        auto& location = projectile->get().location_;
        index = static_cast<std::uint32_t>(flights_.size());
        flights_.push_back({*projectile, std::get<ProjectileRow::State>(location), i});
        location.emplace<ProjectileRow::Bound>(ProjectileRow::Bound{*this, index});
    }
    auto const& local = std::get<MotionRow::Local>(row.location_);
    if (handle.slot >= sparse_.size())
        sparse_.resize(std::size_t(handle.slot) + 1, ABSENT);
    sparse_[handle.slot] = i;
    rows_.push_back({row, index});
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
    auto& row = rows_[i].owner.get();
    if (auto index = rows_[i].flight; index != ABSENT) {
        auto& location = flights_[index].owner.get().location_;
        location.emplace<ProjectileRow::State>(flights_[index].state);
        if (index + 1 != flights_.size()) {
            flights_[index] = flights_.back();
            rows_[flights_[index].row].flight = index;
            auto& moved = flights_[index].owner.get().location_;
            std::get<ProjectileRow::Bound>(moved).index = index;
        }
        flights_.pop_back();
    }
    auto& local = row.location_.emplace<MotionRow::Local>();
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
        std::get<MotionRow::Bound>(rows_[i].owner.get().location_).index = i;
        if (auto index = rows_[i].flight; index != ABSENT)
            flights_[index].row = i;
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
    for (auto const& row : rows_)
        if (row.owner.get().boundsDirty_)
            row.owner.get().local_bounds_(row.owner.get().scalar_(MotionScalar::Rotation));
    dirtyBounds_ = false;
}

}  // namespace Star
