import std;
import star.collision_block;
import star.format;
import star.line;
import star.liquid_types;
import star.list;
import star.particle;
import star.particle_manager;
import star.rect;
import star.root;
import star.simulation_batches;
import star.tile_sector_array;
import star.vector;
import star.world_geometry;
import star.world_tiles;

namespace Star {

ParticleManager::ParticleManager(Root& root, WorldGeometry const& worldGeometry,
                                 std::shared_ptr<ClientTileSectorArray> const& tileSectorArray)
    : root_(root),
      worldGeometry_(worldGeometry),
      tileSectorArray_(tileSectorArray) {}

void ParticleManager::append_particle_(Particle&& particle, std::uint64_t identity) {
    if (!firstUninitializedAnimation_ && particle.type == Particle::Type::Animated &&
        !particle.animation)
        firstUninitializedAnimation_ = particles_.size();
    presentationHistory_.push_back({particle.presentation_state(), 0.0f, identity});
    particles_.emplace_back(std::move(particle));
}

void ParticleManager::add(Particle particle) {
    append_particle_(std::move(particle),
                     gNextPresentationIdentity.fetch_add(1, std::memory_order_relaxed));
}

void ParticleManager::add_particles(List<Particle>&& particles) {
    if (particles.empty())
        return;
    auto identity =
        gNextPresentationIdentity.fetch_add(particles.size(), std::memory_order_relaxed);
    for (auto& particle : particles)
        append_particle_(std::move(particle), identity++);
    particles.clear();
}

std::size_t ParticleManager::count() const {
    return particles_.size();
}

void ParticleManager::clear() {
    particles_.clear();
    nextParticles_.clear();
    presentationHistory_.clear();
    nextPresentationHistory_.clear();
    firstUninitializedAnimation_.reset();
    preparedParticles_.clear();
}

ParticleManager::TileInteraction ParticleManager::tile_interaction_(Particle const& particle,
                                                                    Vec2F const& position) const {
    if (!particle.collidesForeground && !particle.collidesLiquid && !particle.underwaterOnly)
        return TileInteraction::None;

    auto const& tile = tileSectorArray_->tile(Vec2I(position.floor()));
    if (is_solid_colliding(tile.get_collision()))
        return particle.collidesForeground ? TileInteraction::Foreground : TileInteraction::None;
    if (tile.liquid.level > 0.5f)
        return particle.collidesLiquid ? TileInteraction::Kill : TileInteraction::None;
    return particle.underwaterOnly ? TileInteraction::Kill : TileInteraction::None;
}

void ParticleManager::finish_particle_(Particle& particle, PresentationHistory&& history,
                                       TileInteraction tile) {
    if (tile == TileInteraction::Foreground) {
        RectF collisionRect;
        collisionRect.set_x_max(std::ceil(particle.position[0]));
        collisionRect.set_x_min(std::floor(particle.position[0]));
        collisionRect.set_y_max(std::ceil(particle.position[1]));
        collisionRect.set_y_min(std::floor(particle.position[1]));
        Line2F collisionLine(particle.position, particle.position - particle.velocity);
        auto collisionPosition = collisionRect.edge_intersection(collisionLine).point;
        auto center = collisionRect.center();
        for (unsigned axis = 0; axis != 2; ++axis) {
            if (particle.position[axis] > center[axis])
                collisionPosition[axis] += 0.1f;
            else if (particle.position[axis] < center[axis])
                collisionPosition[axis] -= 0.1f;
        }
        particle.collide(collisionPosition);
    } else if (tile == TileInteraction::Kill) {
        particle.destroy(false);
    }

    if (particle.trail && particle.timeToLive >= 0.0f) {
        auto trail = particle;
        trail.trail = false;
        trail.timeToLive = 0;
        trail.velocity = {};
        nextPresentationHistory_.push_back(
            {trail.presentation_state(), 0.0f,
             gNextPresentationIdentity.fetch_add(1, std::memory_order_relaxed)});
        nextParticles_.emplace_back(std::move(trail));
    }

    if (!particle.dead()) {
        nextPresentationHistory_.emplace_back(std::move(history));
        nextParticles_.emplace_back(std::move(particle));
    }
}

std::expected<void, StarException> ParticleManager::update(float dt, RectF const& cullRegion,
                                                           float wind) {
    if (!tileSectorArray_)
        return {};

    auto cullRects = worldGeometry_.split_rect(cullRegion);
    if (!cullRects)
        return std::unexpected(std::move(cullRects.error()));

    auto isVisible = [&](Particle const& particle) {
        auto worldPosition = worldGeometry_.xwrap(particle.position);
        for (auto const& rect : *cullRects)
            if (rect.contains(worldPosition))
                return true;
        return false;
    };
    auto windVelocity = Vec2F(wind, 0);

    // Only added particles can need lazy assets. Decide what would happen to
    // them without moving live particles or drawing animation variants.
    if (firstUninitializedAnimation_) {
        for (auto i = *firstUninitializedAnimation_; i != particles_.size(); ++i) {
            auto const& particle = particles_[i];
            if (particle.type != Particle::Type::Animated || particle.animation)
                continue;

            auto& prepared = preparedParticles_.emplace_back(i);
            if (!isVisible(particle))
                continue;

            auto& motion = prepared.motion.emplace(particle.next_motion_(dt, windVelocity));
            prepared.interaction = tile_interaction_(particle, motion.position);
            bool foregroundCollision = prepared.interaction == TileInteraction::Foreground;
            if (particle.will_use_destruction_image_(motion.timeToLive, foregroundCollision))
                continue;

            float finalLifetime = motion.timeToLive;
            if (prepared.interaction == TileInteraction::Kill)
                finalLifetime = -particle.destructionTime - 1.0f;
            else if (foregroundCollision && finalLifetime >= 0.0f)
                finalLifetime = 0.0f;
            if (finalLifetime < -particle.destructionTime &&
                !(particle.trail && finalLifetime >= 0.0f))
                continue;

            auto animation = particle.prepare_animation_(root_);
            if (!animation) {
                preparedParticles_.clear();
                return std::unexpected(std::move(animation.error()));
            }
            prepared.animation.emplace(std::move(*animation));
        }
    }

    // A lazy asset failure must precede any motion or random animation choice.
    // Workers only read the fixed tile grid and particle inputs during this join.
    constexpr std::size_t GRAIN = 512;
    auto batches = root_.simulation_batches();
    bool bulk = preparedParticles_.empty() && batches.parallel(particles_.size(), GRAIN);
    if (bulk) {
        steps_.resize(particles_.size());
        auto result = batches.run(particles_.size(), GRAIN,
            [&](std::size_t first, std::size_t end, std::size_t) -> std::expected<void, StarException> {
                for (auto i = first; i < end; ++i) {
                    auto const& particle = particles_[i];
                    auto& step = steps_[i];
                    step.visible = isVisible(particle);
                    if (!step.visible)
                        continue;
                    step.motion = particle.next_motion_(dt, windVelocity);
                    step.tile = tile_interaction_(particle, step.motion.position);
                }
                return {};
            });
        if (!result)
            return result;
    }
    nextParticles_.reserve(particles_.size());
    nextPresentationHistory_.reserve(particles_.size());

    auto previousState = [&](std::size_t i) -> PresentationHistory {
        return {particles_[i].presentation_state(), dt, presentationHistory_[i].identity};
    };
    std::size_t i = 0;
    auto advanceReady = [&](std::size_t end) {
        for (; i != end; ++i) {
            auto& particle = particles_[i];
            if (bulk ? !steps_[i].visible : !isVisible(particle))
                continue;
            auto history = previousState(i);
            auto motion = bulk ? steps_[i].motion : particle.next_motion_(dt, windVelocity);
            particle.advance_(dt, motion);
            finish_particle_(particle, std::move(history),
                             bulk ? steps_[i].tile : tile_interaction_(particle, motion.position));
        }
    };

    // Everything below can commit in order without another fallible asset read.
    for (auto& prepared : preparedParticles_) {
        advanceReady(prepared.index);
        if (prepared.motion) {
            auto& particle = particles_[i];
            auto history = previousState(i);
            if (prepared.animation)
                particle.activate_animation_(std::move(*prepared.animation));
            particle.advance_(dt, *prepared.motion);
            finish_particle_(particle, std::move(history), prepared.interaction);
        }
        ++i;
    }
    advanceReady(particles_.size());

    preparedParticles_.clear();
    firstUninitializedAnimation_.reset();
    particles_.clear();
    particles_.swap(nextParticles_);
    presentationHistory_.clear();
    presentationHistory_.swap(nextPresentationHistory_);
    return {};
}

List<Particle> const& ParticleManager::particles() const {
    return particles_;
}

void ParticleManager::sample_particles(float interpolation, List<Particle>& samples) const {
    samples.resize(particles_.size());
    for (std::size_t i = 0; i != particles_.size(); ++i) {
        auto const& history = presentationHistory_[i];
        samples[i].sample_presentation(particles_[i], history.previous, worldGeometry_,
                                       interpolation, history.timestep, history.identity);
    }
}

void ParticleManager::reset_presentation() {
    for (std::size_t i = 0; i != particles_.size(); ++i) {
        presentationHistory_[i].previous = particles_[i].presentation_state();
        presentationHistory_[i].timestep = 0.0f;
    }
}

}  // namespace Star
