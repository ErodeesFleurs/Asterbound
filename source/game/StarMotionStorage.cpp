import std;
import star.motion_storage;
import star.simulation_batches;
import star.performance;
import star.format;
import star.math_common;
import star.simulation_boundary;
import star.poly;
import star.rect;
import star.vector;
import star.world_geometry;

namespace Star {

void ProjectileRow::advance_lifetime(float dt) {
    // Lifetime can change between staging and the owner's turn. One subtract
    // here is cheaper than staging and validating a second copy of each life.
    auto& state = get();
    state.lifetime = std::max(state.lifetime - dt, 0.0f);
}

// Stage values only. The owner commits at the original turn, after earlier
// scripts, hits and removals have had their chance to invalidate a result.
std::expected<void, StarException> MotionStorage::prepare(float dt, SimulationBatches batches,
                                                        WorldGeometry const& geometry) {
    reusedPredictions_ = 0;
    acceptedPredictions_ = 0;
    auto const moving = std::exchange(directCommits_, 0);
    // Avoid staging a world of non-projectile controllers just to compute
    // their step counts. An empty executor explicitly selects scalar motion.
    if (!worth_staging_() || !batches.parallel(flights_.size(), 512)) {
        trackChanges_ = false;
        predictions_.clear();
        return {};
    }
    Performance::Span planning(Performance::Metric::MotionPlan);
    // Direct commits are already counted by the owner. Above the sparse
    // crossover stop recording dirty bits. Re-enter through a full rebuild
    // so changes during the untracked interval cannot look like cache hits.
    bool const tracked = std::exchange(trackChanges_, moving <= rows_.size() / 4);
    bool const sameStep = tracked && trackChanges_ && !predictions_.empty() &&
                          predictionGeometry_ == geometry &&
                          std::bit_cast<std::uint32_t>(predictionDt_) == std::bit_cast<std::uint32_t>(dt);
    predictions_.resize(rows_.size());
    predictionDt_ = dt;
    predictionGeometry_ = geometry;
    // Only integration inputs can sleep. World collision, liquids, forces,
    // callbacks and lifetime remain live on every owner's original turn.
    std::size_t active = 0;
    if (sameStep) {
        for (auto const& word : activity_) {
            active += std::popcount(word.changed | word.accelerated);
            if (active > rows_.size() / 4) {
                // Do not infer sustained motion from a burst of contact
                // publication on the first update of a stationary world.
                break;
            }
        }
        if (active <= rows_.size() / 4) {
            reusedPredictions_ = rows_.size() - active;
            for (std::size_t w = 0; w < activity_.size() && active; ++w) {
                auto& word = activity_[w];
                auto bits = std::exchange(word.changed, 0) | word.accelerated;
                while (bits) {
                    auto offset = std::countr_zero(bits);
                    auto length = std::countr_one(bits >> offset);
                    auto first = w * 64 + offset;
                    (void)prepare_range_(first, first + length, true);
                    active -= length;
                    bits = length + offset == 64 ? 0 : bits & (~std::uint64_t{} << (offset + length));
                }
            }
            return {};
        }
    }
    if (trackChanges_)
        for (auto& word : activity_)
            word.changed = 0;
    // Sample a bounded number of strata, not the entire column. One unusual
    // projectile must not turn a mostly coasting world into eight jobs.
    std::size_t grain = 8192;
    if (rows_.size() >= 2048) {
        constexpr std::size_t SAMPLES = 32;
        auto collisions = column<MotionFlag::CollisionEnabled>();
        std::size_t heavy = 0;
        for (std::size_t i = 0; i < SAMPLES; ++i) {
            auto const& flight = flights_[((2 * i + 1) * flights_.size()) / (2 * SAMPLES)];
            heavy += flight.state.acceleration != 0 || collisions[flight.row];
        }
        // Interpolate work in units of coasting rows. Round partitions to
        // whole packets; only scheduling changes, never the integration rule.
        grain = (8192 * SAMPLES / (SAMPLES + 7 * heavy) + 3) & ~std::size_t{3};
    }
    auto result = batches.run(rows_.size(), grain,
        [&](std::size_t first, std::size_t end, std::size_t) -> std::expected<void, StarException> {
            (void)prepare_range_(first, end, true);
            return {};
        });
    if (!result)
        predictions_.clear();
    return result;
}

namespace {
using Float4 = float __attribute__((vector_size(16)));

Float4 load4(std::span<float const> column, std::size_t i) {
    Float4 lanes;
    std::memcpy(&lanes, column.subspan(i, 4).data(), sizeof(lanes));
    return lanes;
}

// Keep sqrt, division and the boundary decision scalar. An approximate
// reciprocal in a vector division can add or remove a whole substep.
unsigned step_count(Vec2F velocity, float dt, float limit) {
    if (!(limit > 0))
        return 1;
    float count = std::floor(vmag(velocity) * dt / limit) + 1;
    if (!is_finite(count) || count < 1 ||
        static_cast<double>(count) > std::numeric_limits<unsigned>::max())
        return 0;
    return static_cast<unsigned>(count);
}
}  // namespace

std::size_t MotionStorage::prepare_range_(std::size_t first, std::size_t end, bool packed) {
    auto const dt = predictionDt_;
    auto const& geometry = predictionGeometry_;
    auto vx = column<MotionScalar::Vx>();
    auto vy = column<MotionScalar::Vy>();
    auto limit = column<MotionScalar::MaxStep>();
    auto x = column<MotionScalar::X>();
    auto y = column<MotionScalar::Y>();
    auto collisions = column<MotionFlag::CollisionEnabled>();
    auto rotation = column<MotionScalar::Rotation>();
    auto correction = column<MotionScalar::MaxCorrection>();

    // Four adjacent SoA lanes, never beyond a worker's range. Mixed groups
    // and the tail use the same scalar path as a detached controller.
    auto coast = [&](std::size_t i) {
        for (auto j = i; j != i + 4; ++j) {
            auto index = rows_[j].flight;
            if (index == ABSENT || collisions[j] || flights_[index].state.acceleration != 0)
                return false;
        }
        auto u = load4(vx, i);
        auto v = load4(vy, i);
        // Non-finite or overflowing magnitudes need the original normalization
        // and validation at their own turn, not a speculative conversion.
        using Bits = std::uint32_t __attribute__((vector_size(16)));
        auto absU = std::bit_cast<Bits>(u) & 0x7fffffffu;
        auto absV = std::bit_cast<Bits>(v) & 0x7fffffffu;
        constexpr auto TOO_LARGE = std::bit_cast<std::uint32_t>(0x1p63f);
        if (__builtin_reduce_or((absU >= TOO_LARGE) | (absV >= TOO_LARGE)))
            return false;
        auto steps = step_count({u[0], v[0]}, dt, limit[i]);
        if (!steps || steps > 64)
            return false;
        for (unsigned j = 1; j < 4; ++j)
            if (step_count({u[j], v[j]}, dt, limit[i + j]) != steps)
                return false;

        float stepDt = dt / steps;
        Float4 dx = u * stepDt, dy = v * stepDt;
        Float4 px = load4(x, i), py = load4(y, i);
        auto width = static_cast<float>(geometry.width());
        auto height = static_cast<float>(geometry.height());
        // Preserve every intermediate world limit and leave the final limit
        // to the position setter, just as for the scalar integration.
        for (unsigned step = 1; step < steps; ++step) {
            px += dx;
            py += dy;
            // Near the seam use the original floor-based modulus, including
            // rounding at the upper edge. The interior needs no division.
            if (__builtin_reduce_or((px < 0.f) | (px >= width - 1.f) |
                                    (py < 0.f) | (py >= height))) {
                for (unsigned j = 0; j < 4; ++j) {
                    auto p = geometry.limit({px[j], py[j]});
                    px[j] = p[0];
                    py[j] = p[1];
                }
            }
        }
        px += dx;
        py += dy;
        for (unsigned j = 0; j < 4; ++j) {
            auto k = i + j;
            predictions_[k] = {handles_[k], revisions_[k].version, {u[j], v[j]},
                               {steps, {dx[j], dy[j]}, Vec2F(px[j], py[j])}};
        }
        return true;
    };

    std::size_t packedRows = 0;
    packed = packed && dt >= 0 && is_finite(dt);
    for (auto i = first; i < end;) {
        if (packed && end - i >= 4 && coast(i)) {
            packedRows += 4;
            i += 4;
            continue;
        }
        auto const& row = rows_[i];
        Vec2F velocity(vx[i], vy[i]);
        if (row.flight != ABSENT) {
            auto& flight = flights_[row.flight];
            auto acceleration = flight.state.acceleration;
            if (acceleration != 0)
                flight.velocityPending = true;
            velocity += (velocity.normalized() * acceleration) * dt;
        }
        unsigned steps = step_count(velocity, dt, limit[i]);
        if (!steps) {
            predictions_[i++] = {};
            continue;
        }
        auto& prediction = predictions_[i];
        prediction = {handles_[i], revisions_[i].version, velocity,
                      {steps, velocity * (dt / steps), {}}};
        auto& plan = prediction.integration;
        if (row.flight != ABSENT) {
            Vec2F position(x[i], y[i]);
            if (collisions[i] && !row.owner.get().shape_.empty()) {
                // The worker exclusively owns this row. Translation changes
                // the sweep, not the shape's rotated local extents.
                auto region = row.owner.get().local_bounds_(rotation[i])
                                  .translated(position).padded(correction[i]);
                region.combine(region.translated(plan.movement));
                plan.path = region;
            } else if (steps <= 64) {
                for (unsigned j = 1; j < steps; ++j)
                    position = geometry.limit(position + plan.movement);
                plan.path = position + plan.movement;
            }
        }
        ++i;
    }
    return packedRows;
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
    if (i % 64 == 0)
        activity_.emplace_back();
    track_(i);
}

void MotionStorage::track_(std::uint32_t i) {
    auto& word = activity_[i / 64];
    auto bit = bit_(i);
    if (trackChanges_)
        word.changed |= bit;
    auto const& row = rows_[i];
    if (row.owner.get().boundsDirty_) {
        word.bounds |= bit;
        dirtyBounds_ = true;
    }
    // Acceleration is fixed at projectile setup. Even an unchanged velocity
    // requires a fresh pending impulse on the next step.
    if (row.flight != ABSENT && flights_[row.flight].state.acceleration != 0)
        word.accelerated |= bit;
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
    auto forget = [&](std::size_t index) {
        auto& word = activity_[index / 64];
        auto keep = ~bit_(index);
        word.changed &= keep;
        word.bounds &= keep;
        word.accelerated &= keep;
    };
    forget(rows_.size());
    if (rows_.size() % 64 == 0)
        activity_.pop_back();
    if (i < rows_.size()) {
        sparse_[handles_[i].slot] = i;
        std::get<MotionRow::Bound>(rows_[i].owner.get().location_).index = i;
        if (auto index = rows_[i].flight; index != ABSENT)
            flights_[index].row = i;
        forget(i);
        track_(i);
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
    for (std::size_t w = 0; w < activity_.size(); ++w) {
        auto bits = std::exchange(activity_[w].bounds, 0);
        for (; bits; bits &= bits - 1) {
            auto& owner = rows_[w * 64 + std::countr_zero(bits)].owner.get();
            if (owner.boundsDirty_)
                owner.local_bounds_(owner.scalar_(MotionScalar::Rotation));
        }
    }
    dirtyBounds_ = false;
}

}  // namespace Star
