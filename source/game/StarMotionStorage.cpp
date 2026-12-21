#include <version>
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
    passive_.clear();
    ++planEpoch_;
    reusedPredictions_ = 0;
    acceptedPredictions_ = 0;
    acceptedIslands_ = 0;
    directCommits_ = 0;
    auto const moving = std::exchange(movingCommits_, 0);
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
    bool const sameStep =
        tracked && trackChanges_ && !predictions_.empty() && predictionGeometry_ == geometry &&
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
                    bits =
                        length + offset == 64 ? 0 : bits & (~std::uint64_t{} << (offset + length));
                }
            }
            return {};
        }
    }
    if (trackChanges_)
        for (auto& word : activity_)
            word.changed = 0;
    // Exact class counts cost one popcount per 64 rows. Scripted masters
    // and replicas stay on their original owner paths.
    std::size_t grain = COAST_GRAIN;
    if (rows_.size() >= 2048) {
        Performance::Span timing(Performance::Metric::MotionClassify);
        std::size_t heavy = 0;
        for (auto const& word : activity_)
            heavy += std::popcount(word.accelerated | word.collision);
        grain =
            (COAST_GRAIN * flights_.size() / (flights_.size() + 7 * heavy) + 3) & ~std::size_t{3};
    }
    auto result = batches.run(rows_.size(), grain,
                              [&](std::size_t first, std::size_t end,
                                  std::size_t) -> std::expected<void, StarException> {
                                  (void)prepare_range_(first, end, true);
                                  return {};
                              });
    if (!result)
        predictions_.clear();
    return result;
}

namespace {
#if defined(__cpp_lib_simd) && __cpp_lib_simd >= 202506L
using Float4 = std::simd::vec<float, 4>;

Float4 load4(auto const& column, std::size_t i) {
    return Float4([&](auto lane) { return column[i + lane]; });
}
#else
using Float4 = float __attribute__((vector_size(16)));

Float4 load4(auto const& column, std::size_t i) {
    Float4 lanes;
    // The four bits selected by prepare_range_ belong to one activity word.
    std::memcpy(&lanes, std::addressof(column[i]), sizeof(lanes));
    return lanes;
}
#endif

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
    auto coast = [&](std::size_t i, bool sweep) {
        auto const& columns = tile_(i).scalars;
        auto lane = i % 64;
        auto load = [&](MotionScalar field) {
            return load4(columns[std::to_underlying(field)], lane);
        };
        auto u = load(MotionScalar::Vx);
        auto v = load(MotionScalar::Vy);
        // Non-finite or overflowing magnitudes need the original normalization
        // and validation at their own turn, not a speculative conversion.
#if defined(__cpp_lib_simd) && __cpp_lib_simd >= 202506L
        for (unsigned j = 0; j < 4; ++j)
            if (!(std::abs(float(u[j])) < 0x1p63f && std::abs(float(v[j])) < 0x1p63f))
                return false;
#else
        using Bits = std::uint32_t __attribute__((vector_size(16)));
        auto absU = std::bit_cast<Bits>(u) & 0x7fffffffu;
        auto absV = std::bit_cast<Bits>(v) & 0x7fffffffu;
        constexpr auto TOO_LARGE = std::bit_cast<std::uint32_t>(0x1p63f);
        if (__builtin_reduce_or((absU >= TOO_LARGE) | (absV >= TOO_LARGE)))
            return false;
#endif
        auto steps = step_count({u[0], v[0]}, dt, limit[i]);
        if (!steps || steps > 64)
            return false;
        for (unsigned j = 1; j < 4; ++j) {
            // Coherent volleys share the same scalar substep decision.
            if (u[j] == u[0] && v[j] == v[0] && limit[i + j] == limit[i])
                continue;
            if (step_count({u[j], v[j]}, dt, limit[i + j]) != steps)
                return false;
        }

        float stepDt = dt / steps;
        Float4 dx = u * stepDt, dy = v * stepDt;
        Float4 px = load(MotionScalar::X), py = load(MotionScalar::Y);
        if (sweep) {
            // The first sweep of each independent body is pure geometry. Do
            // not speculate about terrain, platform state or later corrections.
            for (unsigned j = 0; j < 4; ++j) {
                auto& row = rows_[i + j].owner.get();
                if (row.shape_.empty() || !std::isfinite(rotation[i + j]))
                    return false;
                if (row.boundsDirty_)
                    (void)row.local_bounds_(rotation[i + j]);
            }
            auto pad = load(MotionScalar::MaxCorrection);
            Float4 left = (load(MotionScalar::Left) + px) - pad;
            Float4 right = (load(MotionScalar::Right) + px) + pad;
            Float4 bottom = (load(MotionScalar::Bottom) + py) - pad;
            Float4 top = (load(MotionScalar::Top) + py) + pad;
            Float4 endLeft = left + dx, endRight = right + dx;
            Float4 endBottom = bottom + dy, endTop = top + dy;
            for (unsigned j = 0; j < 4; ++j) {
                auto k = i + j;
                RectF bounds(std::min(float(endLeft[j]), float(left[j])),
                             std::min(float(endBottom[j]), float(bottom[j])),
                             std::max(float(endRight[j]), float(right[j])),
                             std::max(float(endTop[j]), float(top[j])));
                predictions_[k] = {handles_[k],
                                   revisions_[k].version,
                                   {u[j], v[j]},
                                   {steps, {dx[j], dy[j]}, bounds}};
            }
            return true;
        }
        auto width = static_cast<float>(geometry.width());
        auto height = static_cast<float>(geometry.height());
        // Limit the final four positions here too. Both sampling and owner
        // publication consume the same result after geometry validation.
        for (unsigned step = 0; step < steps; ++step) {
            px += dx;
            py += dy;
            // Near the seam use the original floor-based modulus, including
            // rounding at the upper edge. The interior needs no division.
            auto outside = (px < 0.f) | (px >= width - 1.f) | (py < 0.f) | (py >= height);
#if defined(__cpp_lib_simd) && __cpp_lib_simd >= 202506L
            if (std::simd::any_of(outside)) {
#else
            if (__builtin_reduce_or(outside)) {
#endif
                for (unsigned j = 0; j < 4; ++j) {
                    auto p = geometry.limit({px[j], py[j]});
                    px[j] = p[0];
                    py[j] = p[1];
                }
            }
        }
        for (unsigned j = 0; j < 4; ++j) {
            auto k = i + j;
            predictions_[k] = {handles_[k],
                               revisions_[k].version,
                               {u[j], v[j]},
                               {steps, {dx[j], dy[j]}, Vec2F(px[j], py[j])}};
        }
        return true;
    };

    std::size_t packedRows = 0;
    packed = packed && dt >= 0 && is_finite(dt);
    for (auto i = first; i < end;) {
        auto const& word = activity_[i / 64];
        auto offset = i % 64;
        auto lanes = word.flights >> offset;
        if (!lanes) {
            auto next = std::min(end, i + 64 - offset);
            for (; i < next; ++i)
                predictions_[i].integration.steps = 0;
            continue;
        }
        if (!(lanes & 1)) {
            predictions_[i++].integration.steps = 0;
            continue;
        }
        auto collision = word.collision >> offset;
        bool sweep = collision & 1;
        auto coherent = lanes & ~(word.accelerated >> offset) & (sweep ? collision : ~collision);
        if (packed && (coherent & 15) == 15 && end - i >= 4) {
            auto stop = i + std::min<std::size_t>(end - i, std::countr_one(coherent));
            while (stop - i >= 4 && coast(i, sweep)) {
                packedRows += 4;
                i += 4;
            }
            if (i == stop)
                continue;
        }
        auto const& row = rows_[i];
        Vec2F velocity(vx[i], vy[i]);
        auto acceleration = flightStates_[row.flight].acceleration;
        velocity += (velocity.normalized() * acceleration) * dt;
        unsigned steps = step_count(velocity, dt, limit[i]);
        if (!steps) {
            predictions_[i++] = {};
            continue;
        }
        auto& prediction = predictions_[i];
        prediction = {handles_[i],
                      revisions_[i].version,
                      velocity,
                      {steps, velocity * (dt / steps), {}}};
        auto& plan = prediction.integration;
        Vec2F position(x[i], y[i]);
        if (collisions[i] && !row.owner.get().shape_.empty()) {
            auto region = row.owner.get()
                              .local_bounds_(rotation[i])
                              .translated(position)
                              .padded(correction[i]);
            region.combine(region.translated(plan.movement));
            plan.path = region;
        } else if (steps <= 64) {
            for (unsigned j = 0; j < steps; ++j)
                position = geometry.limit(position + plan.movement);
            plan.path = position;
        }
        ++i;
    }
    return packedRows;
}

void MotionStorage::sample_(Sampler const& sample) {
    if (!sample || predictions_.empty())
        return;
    Performance::Span timing(Performance::Metric::MotionEnvironment);
    using enum MotionScalar;
    for (std::size_t w = 0; w < activity_.size(); ++w) {
        auto const& word = activity_[w];
        auto lanes = word.passive & ~word.collision;
        if (lanes && passive_.empty())
            passive_.resize(rows_.size());
        for (; lanes; lanes &= lanes - 1) {
            auto i = w * 64 + std::countr_zero(lanes);
            auto const& plan = predictions_[i].integration;
            auto target = std::get_if<Vec2F>(&plan.path);
            if (!plan.steps || !target || !is_finite((*target)[0]) || !is_finite((*target)[1]))
                continue;
            auto pos = *target;
            auto& row = rows_[i].owner.get();
            auto bounds = row.shape_.empty()
                              ? RectF(pos, pos)
                              : row.local_bounds_(column<Rotation>()[i]).translated(pos);
            auto input = sample(pos, bounds);
            if (!input)
                continue;
            float wet = input->immersion;
            float buoyancy =
                column<LiquidBuoyancy>()[i] * wet + column<AirBuoyancy>()[i] * (1.f - wet);
            float drag = wet * column<LiquidFriction>()[i] + (1.f - wet) * column<AirFriction>()[i];
            passive_[i] =
                Passive{pos, *input,
                        input->gravity * column<GravityMultiplier>()[i] * (1.f - buoyancy),
                        std::clamp(drag / column<Mass>()[i] * predictionDt_, 0.f, 1.f)};
        }
    }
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
                          std::optional<std::reference_wrapper<ProjectileRow>> projectile,
                          Role role) {
    auto i = static_cast<std::uint32_t>(rows_.size());
    auto index = ABSENT;
    if (projectile) {
        auto& location = projectile->get().location_;
        index = static_cast<std::uint32_t>(flights_.size());
        flightStates_.push_back(std::get<ProjectileRow::State>(location));
        flights_.push_back({*projectile, i});
        location.emplace<ProjectileRow::Bound>(ProjectileRow::Bound{*this, index});
    }
    auto const& local = std::get<MotionRow::Local>(row.location_);
    if (handle.slot >= sparse_.size())
        sparse_.resize(std::size_t(handle.slot) + 1, ABSENT);
    sparse_[handle.slot] = i;
    rows_.push_back({row, index, role});
    handles_.push_back(handle);
    revisions_.push_back({1, std::to_underlying(MotionChange::All)});
    if (i % 256 == 0)
        pages_.push_back(std::make_unique_for_overwrite<Page>());
    auto& tile = tile_(i);
    for (std::size_t j = 0; j < SCALARS; ++j)
        tile.scalars[j][i % 64] = local.scalars[j];
    for (std::size_t j = 0; j < FLAGS; ++j)
        tile.flags[j][i % 64] = local.flags[j];
    row.location_.emplace<MotionRow::Bound>(*this, i);
    if (i % 64 == 0)
        activity_.emplace_back();
    track_(i);
}

void MotionStorage::classify_(std::uint32_t i) {
    if (rows_[i].role != Role::Flight)
        return;
    auto& word = activity_[i / 64];
    auto bit = bit_(i);
    word.flights |= bit;
    auto& row = rows_[i].owner.get();
    bool passive = row.flag_(MotionFlag::GravityEnabled) || row.flag_(MotionFlag::FrictionEnabled);
    word.passive = (word.passive & ~bit) | (passive ? bit : 0);
    word.collision = (word.collision & ~bit) | (row.flag_(MotionFlag::CollisionEnabled) ? bit : 0);
}

void MotionStorage::track_(std::uint32_t i) {
    auto& word = activity_[i / 64];
    auto bit = bit_(i);
    if (trackChanges_)
        word.changed |= bit;
    classify_(i);
    track_velocity_(i);
    if (revisions_[i].changed(MotionChange::Velocity))
        word.velocity |= bit;
    auto const& row = rows_[i];
    if (row.owner.get().boundsDirty_) {
        word.bounds |= bit;
        dirtyBounds_ = true;
    }
    // Acceleration is fixed at projectile setup. Even an unchanged velocity
    // requires a fresh pending impulse on the next step.
    if (row.flight != ABSENT && flightStates_[row.flight].acceleration != 0)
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
        location.emplace<ProjectileRow::State>(flightStates_[index]);
        if (index + 1 != flights_.size()) {
            flightStates_[index] = flightStates_.back();
            flights_[index] = flights_.back();
            rows_[flights_[index].row].flight = index;
            auto& moved = flights_[index].owner.get().location_;
            std::get<ProjectileRow::Bound>(moved).index = index;
        }
        flights_.pop_back();
        flightStates_.pop_back();
    }
    auto& local = row.location_.emplace<MotionRow::Local>();
    auto pop = [i](auto& column) {
        auto value = column[i];
        column[i] = column.back();
        column.pop_back();
        return value;
    };
    auto last = rows_.size() - 1;
    auto& dest = tile_(i);
    auto const& source = tile_(last);
    for (std::size_t j = 0; j < SCALARS; ++j) {
        local.scalars[j] = dest.scalars[j][i % 64];
        dest.scalars[j][i % 64] = source.scalars[j][last % 64];
    }
    for (std::size_t j = 0; j < FLAGS; ++j) {
        local.flags[j] = dest.flags[j][i % 64];
        dest.flags[j][i % 64] = source.flags[j][last % 64];
    }
    if (last % 256 == 0)
        pages_.pop_back();
    sparse_[pop(handles_).slot] = ABSENT;
    pop(revisions_);
    pop(rows_);
    auto forget = [&](std::size_t index) {
        auto& word = activity_[index / 64];
        auto keep = ~bit_(index);
        word.changed &= keep;
        word.bounds &= keep;
        word.velocity &= keep;
        word.moving &= keep;
        word.accelerated &= keep;
        word.flights &= keep;
        word.collision &= keep;
        word.passive &= keep;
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
