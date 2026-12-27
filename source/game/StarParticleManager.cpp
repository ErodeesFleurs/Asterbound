import std;
import star.animation;
import star.asset_path;
import star.collision_block;
import star.color;
import star.format;
import star.event_isolation;
import star.string;
import star.line;
import star.liquid_types;
import star.list;
import star.particle;
import star.particle_manager;
import star.rect;
import star.root;
import star.simulation_batches;
import star.simd;
import star.tile_sector_array;
import star.vector;
import star.world_geometry;
import star.world_tiles;

namespace Star {

namespace {

// Two adjacent XY rows fill a register without transposing the columns.
// Keep the exact branch order of approach(), including equality at the goal.
using Pair = simd::RawFloat4;

Pair load_pair(std::span<Vec2F const> column, std::size_t i) {
    return std::bit_cast<Pair>(std::array{column[i], column[i + 1]});
}

Pair approach_pair(Pair goal, Pair current, Pair rate) {
    auto down = current - rate;
    auto up = current + rate;
    return goal < current   ? (down < goal ? goal : down)
           : goal > current ? (goal < up ? goal : up)
                            : current;
}

Vec2F collision_position(Vec2F const& position, Vec2F const& velocity) {
    RectF collisionRect;
    collisionRect.set_x_max(std::ceil(position[0]));
    collisionRect.set_x_min(std::floor(position[0]));
    collisionRect.set_y_max(std::ceil(position[1]));
    collisionRect.set_y_min(std::floor(position[1]));
    Line2F collisionLine(position, position - velocity);
    auto collisionPosition = collisionRect.edge_intersection(collisionLine).point;
    auto center = collisionRect.center();
    for (unsigned axis = 0; axis != 2; ++axis) {
        if (position[axis] > center[axis])
            collisionPosition[axis] += 0.1f;
        else if (position[axis] < center[axis])
            collisionPosition[axis] -= 0.1f;
    }
    return collisionPosition;
}

}  // namespace

ParticleManager::ParticleManager(Root& root, WorldGeometry const& worldGeometry,
                                 std::shared_ptr<ClientTileSectorArray> const& tileSectorArray)
    : root_(root),
      worldGeometry_(worldGeometry),
      tileSectorArray_(tileSectorArray) {}

void ParticleManager::Columns::ensure(std::size_t count) {
    if (count <= position.size())
        return;
    position.resize(count);
    velocity.resize(count);
    finalVelocity.resize(count);
    approach.resize(count);
    lifetime.resize(count);
    rotation.resize(count);
    angularVelocity.resize(count);
    size.resize(count);
    fade.resize(count);
    color.resize(count);
    light.resize(count);
    destruction.resize(count);
    flags.resize(count);
    payload.resize(count);
    history.resize(count);
}

Particle::PresentationState ParticleManager::Columns::state(std::size_t i) const {
    return {position[i], velocity[i],   rotation[i],
            size[i],     color[i],      light[i],
            lifetime[i], flags[i].type, flags[i].destructionSet,
            std::nullopt};
}

void ParticleManager::Columns::sample_pose(std::size_t i, ParticleSample& output,
                                           WorldGeometry const& geometry, float alpha) const {
    auto const& previous = history[i].previous;
    if (!simd::NATIVE_128 || !flags[i].visualOnly || !std::isfinite(alpha)) {
        output.sample_pose_(state(i), previous, destruction[i], geometry, alpha);
        return;
    }

    // Interpolate XY and velocity together. Only displacement wraps; the
    // position itself stays in the previous endpoint's coordinate system.
    auto delta = geometry.diff(position[i], previous.position);
    Pair start{previous.position[0], previous.position[1], previous.velocity[0],
               previous.velocity[1]};
    Pair change{delta[0], delta[1], velocity[i][0] - previous.velocity[0],
                velocity[i][1] - previous.velocity[1]};
    auto pose = start + change * alpha;
    output.position = {pose[0], pose[1]};
    output.velocity = {pose[2], pose[3]};
    output.rotation = previous.rotation + (rotation[i] - previous.rotation) * alpha;
    output.timeToLive = previous.timeToLive + (lifetime[i] - previous.timeToLive) * alpha;
    output.size = previous.size + (size[i] - previous.size) * alpha;
    output.color = previous.color;
    output.light = previous.light;
}

Particle::PresentationState ParticleManager::previous_state_(std::size_t i) const {
    auto state = current_.state(i);
    if (state.type == Particle::Type::Animated) {
        auto const& animation = payloads_[current_.payload[i]]->display.animation;
        if (animation)
            state.animation = animation->playback_state();
    }
    return state;
}

std::size_t ParticleManager::acquire_payload_() {
    if (freePayloads_.empty()) {
        payloads_.emplace_back();
        return payloads_.size() - 1;
    }
    auto slot = freePayloads_.back();
    freePayloads_.pop_back();
    return slot;
}

void ParticleManager::append_particle_(Particle&& particle, std::uint64_t identity) {
    auto i = count_++;
    if (!firstUninitializedAnimation_ && particle.type == Particle::Type::Animated &&
        !particle.animation)
        firstUninitializedAnimation_ = i;
    current_.position[i] = particle.position;
    current_.velocity[i] = particle.velocity;
    current_.finalVelocity[i] = particle.finalVelocity;
    current_.approach[i] = particle.approach;
    current_.lifetime[i] = particle.timeToLive;
    current_.rotation[i] = particle.rotation;
    current_.angularVelocity[i] = particle.angularVelocity;
    current_.size[i] = particle.size;
    current_.fade[i] = particle.fade;
    current_.color[i] = particle.color;
    current_.light[i] = particle.light;
    current_.destruction[i] = {particle.destructionAction, particle.destructionTime,
                               particle.baseSize};
    bool visualOnly = !particle.collidesForeground && !particle.collidesLiquid &&
                      !particle.underwaterOnly && !particle.trail &&
                      particle.type != Particle::Type::Animated &&
                      particle.destructionAction == Particle::DestructionAction::None &&
                      particle.light == Color::PALETTE_CLEAR &&
                      std::ranges::all_of(particle.color.to_rgba_f(),
                                          [](float value) { return std::isfinite(value); });
    current_.flags[i] = {particle.type,
                         particle.destructionSet,
                         particle.collidesForeground,
                         particle.collidesLiquid,
                         particle.underwaterOnly,
                         particle.ignoreWind,
                         particle.trail,
                         visualOnly};
    current_.history[i] = {particle.presentation_state(), 0.0f, identity};
    auto slot = acquire_payload_();
    current_.payload[i] = slot;
    payloads_[slot].emplace(std::move(particle), std::move(particle.destructionImage));
}

void ParticleManager::add(Particle particle) {
    current_.ensure(count_ + 1);
    append_particle_(std::move(particle),
                     gNextPresentationIdentity.fetch_add(1, std::memory_order_relaxed));
}

void ParticleManager::add_particles(List<Particle>&& particles) {
    if (particles.empty())
        return;
    current_.ensure(count_ + particles.size());
    if (count_ + particles.size() > payloads_.capacity())
        payloads_.reserve(std::max(count_ + particles.size(), payloads_.capacity() * 2));
    auto identity =
        gNextPresentationIdentity.fetch_add(particles.size(), std::memory_order_relaxed);
    for (auto& particle : particles)
        append_particle_(std::move(particle), identity++);
    particles.clear();
}

std::size_t ParticleManager::count() const {
    return count_;
}

void ParticleManager::clear() {
    count_ = 0;
    payloads_.clear();
    freePayloads_.clear();
    firstUninitializedAnimation_.reset();
    preparedParticles_.clear();
}

ParticleManager::TileInteraction ParticleManager::tile_interaction_(Flags flags,
                                                                    Vec2F const& position) const {
    if (!flags.collidesForeground && !flags.collidesLiquid && !flags.underwaterOnly)
        return TileInteraction::None;

    auto const& tile = tileSectorArray_->tile(Vec2I(position.floor()));
    if (is_solid_colliding(tile.get_collision()))
        return flags.collidesForeground ? TileInteraction::Foreground : TileInteraction::None;
    if (tile.liquid.level > 0.5f)
        return flags.collidesLiquid ? TileInteraction::Kill : TileInteraction::None;
    return flags.underwaterOnly ? TileInteraction::Kill : TileInteraction::None;
}

std::expected<void, StarException> ParticleManager::update(float dt, RectF const& cullRegion,
                                                           float wind) {
    constexpr std::size_t GRAIN = 1024;
    return update_(dt, cullRegion, wind, root_.simulation_batches(), GRAIN);
}

std::expected<void, StarException> ParticleManager::update_(float dt, RectF const& cullRegion,
                                                            float wind,
                                                            SimulationBatches const& batches,
                                                            std::size_t grain) {
    if (!tileSectorArray_)
        return {};
    auto cullRects = worldGeometry_.split_rect(cullRegion);
    if (!cullRects)
        return std::unexpected(std::move(cullRects.error()));
    if (!count_)
        return {};

    // Only numeric columns and fixed tiles are read during the join. No asset
    // requests, animation state, identity allocation or RNG on worker threads.
    struct Counts {
        std::size_t survivors;
        std::size_t trails;
    };
    steps_.resize(count_);
    auto windVelocity = Vec2F(wind, 0);
    auto plan = [&](std::size_t first, std::size_t end) {
        Counts total{};
        auto visible = [&](std::size_t i) {
            auto position = worldGeometry_.xwrap(current_.position[i]);
            if (std::ranges::any_of(*cullRects,
                                    [&](auto const& rect) { return rect.contains(position); }))
                return true;
            steps_[i].keep = steps_[i].trail = false;
            return false;
        };
        auto finish = [&](std::size_t i) {
            auto& step = steps_[i];
            auto flags = current_.flags[i];
            float lifetime = step.motion.timeToLive;
            float duration = current_.destruction[i].time;
            if (flags.visualOnly) {
                step.tile = TileInteraction::None;
                step.trail = false;
                step.keep = !(lifetime < -duration);
                total.survivors += step.keep;
                return;
            }
            step.tile = tile_interaction_(flags, step.motion.position);
            if (step.tile == TileInteraction::Foreground) {
                step.motion.position =
                    collision_position(step.motion.position, step.motion.velocity);
                step.motion.velocity = {};
                if (lifetime >= 0.0f)
                    lifetime = 0.0f;
            } else if (step.tile == TileInteraction::Kill) {
                lifetime = -duration - 1.0f;
            }
            // Destruction lasts through the exact endpoint. A trail is emitted
            // before testing its parent's death, including at lifetime zero.
            step.keep = !(lifetime < -duration);
            step.trail = flags.trail && lifetime >= 0.0f;
            total.survivors += step.keep;
            total.trails += step.trail;
        };
        auto single = [&](std::size_t i) {
            auto target = current_.finalVelocity[i];
            if (!current_.flags[i].ignoreWind)
                target += windVelocity;
            steps_[i].motion = Particle::next_motion_({current_.velocity[i], current_.position[i],
                                                       current_.lifetime[i]},
                                                      target, current_.approach[i], dt);
            finish(i);
        };
        auto i = first;
        for (; simd::NATIVE_128 && i + 1 < end; i += 2) {
            bool a = visible(i), b = visible(i + 1);
            if (!a || !b) {
                if (a)
                    single(i);
                if (b)
                    single(i + 1);
                continue;
            }
            auto velocity = load_pair(current_.velocity, i);
            Pair drift{current_.flags[i].ignoreWind ? 0.f : wind, 0.f,
                       current_.flags[i + 1].ignoreWind ? 0.f : wind, 0.f};
            auto next = approach_pair(load_pair(current_.finalVelocity, i) + drift, velocity,
                                      load_pair(current_.approach, i) * dt);
            auto position = load_pair(current_.position, i) + (velocity + next) * 0.5f * dt;
            steps_[i].motion = {{next[0], next[1]},
                                {position[0], position[1]},
                                current_.lifetime[i] - dt};
            steps_[i + 1].motion = {{next[2], next[3]},
                                    {position[2], position[3]},
                                    current_.lifetime[i + 1] - dt};
            finish(i);
            finish(i + 1);
        }
        for (; i < end; ++i)
            if (visible(i))
                single(i);
        return total;
    };
    // Lazy inputs stay on the owner: a missing asset must not be masked by a
    // scheduler error or consume a variant before the whole tick is ready.
    Counts total{};
    if (firstUninitializedAnimation_ || !batches.parallel(count_, grain)) {
        total = plan(0, count_);
    } else {
        std::array<Counts, SimulationBatches::MAX_PARTITIONS> counts;
        if (auto planned = batches.run(count_, grain,
                                       [&](std::size_t first, std::size_t end,
                                           std::size_t slot) -> std::expected<void, StarException> {
                                           counts[slot] = plan(first, end);
                                           return {};
                                       });
            !planned)
            return planned;
        auto const slots = SimulationBatches::partition_count(count_, grain);
        for (std::size_t slot = 0; slot != slots; ++slot) {
            total.survivors += counts[slot].survivors;
            total.trails += counts[slot].trails;
        }
    }
    if (firstUninitializedAnimation_) {
        for (auto i = *firstUninitializedAnimation_; i != count_; ++i) {
            auto& step = steps_[i];
            auto flags = current_.flags[i];
            if ((!step.keep && !step.trail) || flags.type != Particle::Type::Animated)
                continue;
            auto const& payload = payloads_[current_.payload[i]]->display;
            if (payload.animation ||
                Particle::will_use_destruction_image_(current_.destruction[i], flags.destructionSet,
                                                      step.motion.timeToLive,
                                                      step.tile == TileInteraction::Foreground))
                continue;
            auto animation = Particle::prepare_animation_(root_, payload);
            if (!animation) {
                auto skipped = recover_event_error(
                    root_.logger(), "Skipping animated particle",
                    std::move(animation.error()).with_context(
                        Star::format("Particle animation '{}'", payload.string)));
                if (!skipped) {
                    preparedParticles_.clear();
                    return skipped;
                }
                // Retire through the normal compaction path. Do not allocate a
                // trail identity or draw a variant for a rejected parent.
                total.survivors -= std::exchange(step.keep, false);
                total.trails -= std::exchange(step.trail, false);
                continue;
            }
            preparedParticles_.emplace_back(i, std::move(*animation));
        }
    }

    commit_(dt, total.survivors + total.trails, total.trails);
    return {};
}

void ParticleManager::commit_(float dt, std::size_t outputCount, std::size_t trailCount) {
    if (!outputCount) {
        clear();
        return;
    }
    // Without births the output cursor cannot overtake unread rows. Compact
    // in place, leaving stable columns untouched until the first removal.
    auto& output = trailCount ? next_ : current_;
    if (trailCount)
        output.ensure(outputCount);
    auto identity =
        trailCount ? gNextPresentationIdentity.fetch_add(trailCount, std::memory_order_relaxed) : 0;
    std::size_t out = 0;
    auto prepared = preparedParticles_.begin();
    for (std::size_t i = 0; i != count_; ++i) {
        auto const& step = steps_[i];
        auto slot = current_.payload[i];
        if (!step.keep && !step.trail) {
            payloads_[slot].reset();
            freePayloads_.push_back(slot);
            continue;
        }

        auto flags = current_.flags[i];
        if (flags.visualOnly && !trailCount && out == i) {
            // No relocation: advance just the changing columns and their
            // history. Keep identity, immutable visuals and payload in place.
            auto& history = current_.history[i];
            history.timestep = dt;
            history.previous.position = std::exchange(current_.position[i], step.motion.position);
            history.previous.velocity = std::exchange(current_.velocity[i], step.motion.velocity);
            history.previous.timeToLive =
                std::exchange(current_.lifetime[i], step.motion.timeToLive);
            history.previous.rotation = current_.rotation[i];
            current_.rotation[i] += current_.angularVelocity[i] * dt;
            ++out;
            continue;
        }

        auto previous = previous_state_(i);
        auto state = previous;
        auto angularVelocity = current_.angularVelocity[i];
        auto destruction = current_.destruction[i];
        state.position = step.motion.position;
        state.velocity = step.motion.velocity;
        state.timeToLive = step.motion.timeToLive;
        state.rotation += angularVelocity * dt;
        if (state.light != Color::PALETTE_CLEAR)
            state.light.fade(current_.fade[i] * dt);
        bool collision = step.tile == TileInteraction::Foreground;
        // Live non-animated rows do not fetch the cold payload. Natural
        // destruction precedes playback, whereas a tile impact follows it.
        if (state.type == Particle::Type::Animated || state.timeToLive < 0.0f || collision) {
            auto& payload = *payloads_[slot];
            if (prepared != preparedParticles_.end() && prepared->index == i) {
                Particle::activate_animation_(payload.display, std::move(prepared->animation));
                ++prepared;
            }
            Particle::Visual visual{state.size,      state.color,    state.type,
                                    angularVelocity, state.rotation, state.destructionSet,
                                    payload.display};
            if (state.timeToLive < 0.0f)
                visual.destroy(destruction, state.timeToLive, payload.destructionImage);
            if (state.type == Particle::Type::Animated && payload.display.animation)
                payload.display.animation->update(dt);
            if (collision && state.timeToLive >= 0.0f) {
                state.timeToLive = 0.0f;
                visual.destroy(destruction, state.timeToLive, payload.destructionImage);
            }
            flags.type = state.type;
            flags.destructionSet = state.destructionSet;
        }
        if (step.tile == TileInteraction::Kill)
            state.timeToLive = -destruction.time - 1.0f;

        // Compact in submission order, writing each output row once.
        auto emit = [&](std::size_t owner, bool trail) {
            auto j = out++;
            if (trailCount || j != i) {
                output.payload[j] = owner;
                output.fade[j] = current_.fade[i];
                output.destruction[j] = destruction;
            }
            if (collision || trailCount || j != i) {
                output.finalVelocity[j] = collision ? Vec2F() : current_.finalVelocity[i];
                output.approach[j] = collision ? Vec2F() : current_.approach[i];
            }
            output.position[j] = state.position;
            output.velocity[j] = trail ? Vec2F() : state.velocity;
            output.lifetime[j] = trail ? 0.0f : state.timeToLive;
            output.rotation[j] = state.rotation;
            output.angularVelocity[j] = angularVelocity;
            output.size[j] = state.size;
            output.color[j] = state.color;
            output.light[j] = state.light;
            output.flags[j] = flags;
            if (trail) {
                output.flags[j].trail = false;
                auto birth = output.state(j);
                if (birth.type == Particle::Type::Animated) {
                    auto const& animation = payloads_[owner]->display.animation;
                    if (animation)
                        birth.animation = animation->playback_state();
                }
                output.history[j] = {birth, 0.0f, identity++};
            } else {
                output.history[j] = {previous, dt, current_.history[i].identity};
            }
        };
        if (step.trail) {
            auto owner = slot;
            if (step.keep) {
                owner = acquire_payload_();
                // Reacquire by index after growing the cold store.
                payloads_[owner].emplace(*payloads_[slot]);
            }
            emit(owner, true);
        }
        if (step.keep)
            emit(slot, false);
    }
    preparedParticles_.clear();
    firstUninitializedAnimation_.reset();
    count_ = out;
    if (trailCount)
        std::swap(current_, next_);
}

Particle ParticleManager::particle(std::size_t index) const {
    auto const& payload = *payloads_[current_.payload[index]];
    auto flags = current_.flags[index];
    Particle result;
    static_cast<Particle::Payload&>(result) = payload.display;
    result.type = flags.type;
    result.position = current_.position[index];
    result.velocity = current_.velocity[index];
    result.finalVelocity = current_.finalVelocity[index];
    result.approach = current_.approach[index];
    result.timeToLive = current_.lifetime[index];
    result.rotation = current_.rotation[index];
    result.angularVelocity = current_.angularVelocity[index];
    result.size = current_.size[index];
    result.fade = current_.fade[index];
    result.color = current_.color[index];
    result.light = current_.light[index];
    result.baseSize = current_.destruction[index].baseSize;
    result.destructionAction = current_.destruction[index].action;
    result.destructionTime = current_.destruction[index].time;
    result.destructionImage = payload.destructionImage;
    result.destructionSet = flags.destructionSet;
    result.collidesForeground = flags.collidesForeground;
    result.collidesLiquid = flags.collidesLiquid;
    result.underwaterOnly = flags.underwaterOnly;
    result.ignoreWind = flags.ignoreWind;
    result.trail = flags.trail;
    return result;
}

void ParticleManager::sample_particles(float interpolation, List<ParticleSample>& samples) const {
    samples.resize(count_);
    auto alpha = std::clamp(interpolation, 0.0f, 1.0f);
    for (std::size_t i = 0; i != count_; ++i) {
        auto const& history = current_.history[i];
        auto const& flags = current_.flags[i];
        auto& output = samples[i];
        if (flags.type == Particle::Type::Animated ||
            !output.matches_payload_(flags.type, flags.destructionSet, history.identity))
            output.sample_payload_(payloads_[current_.payload[i]]->display, flags.type,
                                   flags.destructionSet, history.previous, history.timestep * alpha,
                                   history.identity);
        current_.sample_pose(i, output, worldGeometry_, alpha);
    }
}

std::expected<void, StarException>
ParticleManager::sample_particles(float interpolation, List<ParticleSample>& samples,
                                  SimulationBatches const& batches) const {
    constexpr std::size_t GRAIN = 1024;
    if (!batches.parallel(count_, GRAIN)) {
        sample_particles(interpolation, samples);
        return {};
    }

    samples.resize(count_);
    float const alpha = std::clamp(interpolation, 0.0f, 1.0f);
    // Skip the owner pass for stable, non-animated partitions and trim it
    // around changes elsewhere. Never touch cold payloads on workers.
    struct PayloadRange {
        std::size_t first, end;
    };
    std::array<PayloadRange, SimulationBatches::MAX_PARTITIONS> pending;
    auto sample = [&columns = current_, &geometry = worldGeometry_, &samples, &pending,
                   alpha](std::size_t first, std::size_t end,
                          std::size_t slot) -> std::expected<void, StarException> {
        PayloadRange range{end, end};
        for (auto i = first; i != end; ++i) {
            auto const& history = columns.history[i];
            auto const& flags = columns.flags[i];
            auto& output = samples[i];
            columns.sample_pose(i, output, geometry, alpha);
            if (flags.type == Particle::Type::Animated ||
                !output.matches_payload_(flags.type, flags.destructionSet, history.identity)) {
                range.first = std::min(range.first, i);
                range.end = i + 1;
            }
        }
        pending[slot] = range;
        return {};
    };
    if (auto sampled = batches.run(count_, GRAIN, sample); !sampled)
        return sampled;

    auto const slots = SimulationBatches::partition_count(count_, GRAIN);
    for (std::size_t slot = 0; slot != slots; ++slot) {
        auto const [first, end] = pending[slot];
        for (auto i = first; i < end; ++i) {
            auto const& history = current_.history[i];
            auto const& flags = current_.flags[i];
            samples[i].sample_payload_(payloads_[current_.payload[i]]->display, flags.type,
                                       flags.destructionSet, history.previous,
                                       history.timestep * alpha, history.identity);
        }
    }
    return {};
}

void ParticleManager::reset_presentation() {
    for (std::size_t i = 0; i != count_; ++i) {
        current_.history[i].previous = previous_state_(i);
        current_.history[i].timestep = 0.0f;
    }
}

}  // namespace Star
