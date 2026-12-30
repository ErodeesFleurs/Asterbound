import std;
import star.format;
import star.logging;
import star.json;
import star.string;
import star.list;
import star.vector;
import star.rect;
import star.map;
import star.set;
import star.hash;
import star.casting;
import star.math_common;
import star.random;
import star.thread;
import star.worker_pool;
import star.execution;
import star.strong_typedef;
import star.bi_map;
import star.string_view;
import star.directives;
import star.audio;
import star.event_isolation;
import star.color;

import star.root;
import star.content_runtime;
import star.game_types;
import star.world_geometry;
import star.world_tiles;
import star.tile_sector_array;
import star.material_types;
import star.material_database;
import star.liquid_types;
import star.collision_block;
import star.tile_damage;
import star.tile_drawer;
import star.game_timers;
import star.entity;
import star.entity_map;
import star.entity_registry;
import star.tile_entity;
import star.world_parameters;
import star.world_template;
import star.world_structure;
import star.damage_manager;
import star.player;
import star.sky;
import star.weather;
import star.world;
import star.world_client_state;
import star.world_services;
import star.world_simulation;
import star.simulation_batches;
import star.simulation_graph;
import star.performance;
import star.assets;
import star.asset_path;
import star.asset_source;
import star.configuration;
import star.liquids_database;
import star.damage_types;
import star.damage;
import star.damage_database;
import star.effect_source_database;
import star.particle;
import star.particle_manager;
import star.particle_database;
import star.plant;
import star.plant_drop;
import star.plant_database;
import star.biome;
import star.biome_placement;
import star.interactive_entity;
import star.inspectable_entity;
import star.tool_user_entity;
import star.motion_storage;
import star.actor_movement_controller;
import star.ambient;
import star.mixer;
import star.drawable;
import star.image_metadata_database;
import star.entity_rendering_types;
import star.algorithm;
import star.entity_rendering;
import star.fault_isolation;
import star.networked_animator;
import star.parallax;
import star.sky_render_data;
import star.stored_functions;
import star.light_source;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_client;

namespace Star {

namespace {
constexpr std::string_view ENTITY_FAILURE = "WorldClient: Exception caught in entity";

enum class DisplayJob { Speeds, Intervals, Count };
constexpr SystemGraph<DisplayJob>
    DISPLAY_GRAPH{{DisplayJob::Speeds, 0, RESOURCES<TickResource::Motion>,
                   RESOURCES<TickResource::DisplaySpeeds>, SystemThread::Worker},
                  {DisplayJob::Intervals, 0, RESOURCES<TickResource::Presentation>,
                   RESOURCES<TickResource::DisplayIntervals>, SystemThread::Worker}};

std::optional<std::reference_wrapper<Directives const>>
select_directive(std::shared_ptr<VisitableWorldParameters const> const& parameters,
                 EntityId entityId) {
    if (!parameters || !parameters->globalDirectives || parameters->globalDirectives->empty())
        return {};
    auto const& options = *parameters->globalDirectives;
    auto const& selected = options[static_cast<unsigned>(entityId) % options.size()];
    if (selected.empty())
        return {};
    return std::cref(selected);
}

bool has_pending_plant_effects(std::shared_ptr<Entity> const& entity) {
    if (auto plant = as<Plant>(entity))
        return plant->has_pending_render_events();
    if (auto drop = as<PlantDrop>(entity))
        return drop->has_pending_render_events();
    return false;
}

// ceil(x) is in the int range iff min - 1 < x <= max. Widen after
// subtracting the legacy float bias so INT_MAX is not rounded up to 2^31.
bool damage_number_in_display_range(float amount) {
    double const adjusted = amount - 0.1f;
    return adjusted > static_cast<double>(std::numeric_limits<int>::min()) - 1.0 &&
           adjusted <= static_cast<double>(std::numeric_limits<int>::max());
}
}  // namespace

WorldClient::WorldPresentation::WorldPresentation(Root& root)
    : lighting(root.simulation_batches().shared_world()),
      ambientSounds_(root),
      musicTrack_(root),
      altMusicTrack_(root) {}

std::expected<void, StarException>
WorldClient::WorldPresentation::configure_timers(Json const& config) {
    auto dimTime = config.get<float>("worldDimTime");
    if (!dimTime)
        return std::unexpected(std::move(dimTime.error()));
    worldDimTimer = GameTimer((std::move(*dimTime)));
    worldDimTimer.set_done();
    worldDimLevel = 0.0f;

    auto fadeTime = config.get<float>("parallaxFadeTime");
    if (!fadeTime)
        return std::unexpected(std::move(fadeTime.error()));
    parallaxFadeTimer = GameTimer((std::move(*fadeTime)));
    parallaxFadeTimer.set_done();
    return {};
}

std::expected<void, StarException>
WorldClient::WorldPresentation::configure_effects(Root& root, Assets const& assets,
                                                  Json const& config) {
    auto damageConfig = config.get<JsonObject>("blockDamageParticle");
    if (!damageConfig)
        return std::unexpected(std::move(damageConfig.error()));
    auto damageParticle = Particle::create(root, (std::move(*damageConfig)));
    if (!damageParticle)
        return std::unexpected(std::move(damageParticle.error()));
    blockDamageParticle = (std::move(*damageParticle));
    auto damageVarianceConfig = config.get<JsonObject>("blockDamageParticleVariance");
    if (!damageVarianceConfig)
        return std::unexpected(std::move(damageVarianceConfig.error()));
    auto damageVariance = Particle::create(root, (std::move(*damageVarianceConfig)));
    if (!damageVariance)
        return std::unexpected(std::move(damageVariance.error()));
    blockDamageParticleVariance = (std::move(*damageVariance));
    auto damageProbability = config.get<float>("blockDamageParticleProbability");
    if (!damageProbability)
        return std::unexpected(std::move(damageProbability.error()));
    blockDamageParticleProbability = (std::move(*damageProbability));

    auto dingConfig = config.get<JsonObject>("blockDingParticle");
    if (!dingConfig)
        return std::unexpected(std::move(dingConfig.error()));
    auto dingParticle = Particle::create(root, (std::move(*dingConfig)));
    if (!dingParticle)
        return std::unexpected(std::move(dingParticle.error()));
    blockDingParticle = (std::move(*dingParticle));
    auto dingVarianceConfig = config.get<JsonObject>("blockDingParticleVariance");
    if (!dingVarianceConfig)
        return std::unexpected(std::move(dingVarianceConfig.error()));
    auto dingVariance = Particle::create(root, (std::move(*dingVarianceConfig)));
    if (!dingVariance)
        return std::unexpected(std::move(dingVariance.error()));
    blockDingParticleVariance = (std::move(*dingVariance));
    auto dingProbability = config.get<float>("blockDingParticleProbability");
    if (!dingProbability)
        return std::unexpected(std::move(dingProbability.error()));
    blockDingParticleProbability = (std::move(*dingProbability));

    auto batchDuration = config.get<float>("damageNotificationBatchDuration");
    if (!batchDuration)
        return std::unexpected(std::move(batchDuration.error()));
    damageNotificationBatchDuration = std::chrono::duration<float>(*batchDuration);

    auto ambientFadeIn = assets.json_as<float>("/interface.config:ambientTrackFadeInTime");
    if (!ambientFadeIn)
        return std::unexpected(std::move(ambientFadeIn.error()));
    ambientSounds_.set_track_fade_in_time(*ambientFadeIn);
    auto ambientSwitchGrace = assets.json_as<float>("/interface.config:ambientTrackSwitchGrace");
    if (!ambientSwitchGrace)
        return std::unexpected(std::move(ambientSwitchGrace.error()));
    ambientSounds_.set_track_switch_grace(*ambientSwitchGrace);

    auto musicSwitchGrace = assets.json_as<float>("/interface.config:musicTrackSwitchGrace");
    if (!musicSwitchGrace)
        return std::unexpected(std::move(musicSwitchGrace.error()));
    musicTrack_.set_track_switch_grace(*musicSwitchGrace);
    auto musicFadeIn = assets.json_as<float>("/interface.config:musicTrackFadeInTime");
    if (!musicFadeIn)
        return std::unexpected(std::move(musicFadeIn.error()));
    musicTrack_.set_track_fade_in_time(*musicFadeIn);
    altMusicTrack_.set_track_fade_in_time(*musicFadeIn);
    // Alternate tracks historically use the fade-in interval as their switch grace.
    altMusicTrack_.set_track_switch_grace(*musicFadeIn);
    return {};
}

void WorldClient::EntityPresentation::acknowledge() {
    if (geometry)
        (void)geometry->get().acknowledge(sampled, geometry->get().version());
}

bool WorldClient::EntityPresentation::continues(Entity const& entity) {
    auto const currentEpoch = entity.presentation_epoch();
    if (epoch == currentEpoch)
        return true;
    if (!epoch)
        if (auto tile = as_ref<TileEntity>(entity))
            geometry = tile->get().tracked_geometry();
    epoch = currentEpoch;
    position.reset(entity.position());
    acknowledge();
    continuous = false;
    return false;
}

std::expected<void, StarException> WorldClient::WorldPresentation::begin_update(EntityMap& entities,
                                                                                float dt) {
    timestep = dt;
    worldDimTimer.tick(dt);
    parallaxFadeTimer.tick(dt);
    if (parallaxFadeTimer.ready() && nextParallax_)
        currentParallax_ = std::move(nextParallax_);
    return entities.registry().each_registered<EntityPresentation>(
        [](Entity& entity, EntityPresentation& state) {
            if (state.continues(entity)) {
                // Even a stationary tick must close the previous moving interval.
                if (state.unchanged())
                    state.position.previous = state.position.current;
                else
                    state.position.advance(entity.position());
                state.continuous = true;
            }
        });
}

std::expected<void, StarException>
WorldClient::WorldPresentation::finish_update(EntityMap& entities, WorldGeometry const& geometry,
                                              float dt, SimulationBatches batches) {
    auto& registry = entities.registry();
    auto publish = [&](std::span<DisplayInterval const> prepared) {
        return registry.each_registered<EntityPresentation>(
            [&](EntityHandle handle, Entity& entity, EntityPresentation& state) {
                if (!state.continues(entity) || state.unchanged())
                    return;
                // Script-authored movement can be continuous. Only unusually large
                // corrections snap, with extra allowance for high-speed entities.
                float limit = std::max(8.0f, 4.0f * dt * state.speed);
                bool continuous;
                if (!prepared.empty() && prepared.front().handle == handle &&
                    prepared.front().epoch == state.epoch) {
                    auto const& interval = prepared.front();
                    prepared = prepared.subspan(1);
                    continuous = !(interval.distanceSquared > limit * limit);
                    state.position.current = interval.current;
                    if (!continuous)
                        state.position.previous = interval.current;
                } else {
                    continuous = state.position.finish(entity.position(), geometry, limit);
                }
                if (!continuous) {
                    entity.reset_presentation();
                    state.epoch = entity.presentation_epoch();
                    state.continuous = false;
                }
                state.acknowledge();
            });
    };

    if (!registry.dense_speeds(batches)) {
        registry.refresh_speeds<EntityPresentation, &EntityPresentation::speed>();
        return publish({});
    }

    // The display pose may differ from the controller (e.g. a seated actor).
    // Sample virtual getters on the owner. Leave tracked tiles, births and
    // discontinuities on the direct path; no geometry cursor is consumed here.
    auto intervals = std::move(intervals_);
    auto release = make_scope_exit([&] { intervals_ = std::move(intervals); });
    intervals.clear();
    auto rows = registry.motion().handles().size();
    if (rows > intervals.capacity())
        intervals.reserve(std::max(rows, 2 * intervals.capacity()));
    registry.each_attached<EntityPresentation>([&](EntityHandle handle, Entity const& entity,
                                                   EntityPresentation const& state) {
        if (!state.geometry && state.epoch && *state.epoch == entity.presentation_epoch())
            intervals.push_back({handle, *state.epoch, state.position.previous, entity.position()});
    });

    auto prepare = [&](std::size_t words, auto& project) {
        auto compute = [&project, words, &geometry, samples = std::span(intervals)](
                           DisplayJob job) -> std::expected<void, StarException> {
            if (job == DisplayJob::Speeds)
                return project(0, words, 0);
            for (auto& sample : samples)
                sample.distanceSquared =
                    geometry.diff(sample.current, sample.previous).magnitude_squared();
            return {};
        };
        // A mass reset or birth may leave little interval work despite a
        // dense velocity mask. Do not wake a helper for that tail.
        if (intervals.size() < 4096) {
            if (auto result = compute(DisplayJob::Speeds); !result)
                return result;
            return compute(DisplayJob::Intervals);
        }
        return DISPLAY_GRAPH.run(batches.shared_world(), compute);
    };
    if (auto result =
            registry.project_speeds<EntityPresentation, &EntityPresentation::speed>(prepare);
        !result)
        return result;
    return publish(intervals);
}

WorldClient::EntityRenderSample
WorldClient::EntityPresentation::sample(WorldGeometry const& world, Entity const& entity,
                                        PresentationContext context) const {
    if (!continuous || epoch != entity.presentation_epoch())
        return {context.current(), {}};
    bool const stable = unchanged();
    if (stable && position.previous == position.current)
        return {context, {}};
    return {context, world.diff(position.sample(world, context.interpolation()),
                                stable ? position.current : entity.position())};
}

std::optional<WorldClient::VisibleSample>
WorldClient::WorldPresentation::visible_sample(WorldGeometry const& geometry,
                                               EntityRegistry const& registry, EntityHandle handle,
                                               Entity const& entity, PresentationContext context) {
    auto state = registry.get<EntityPresentation>(handle);
    if (!state)
        return VisibleSample{{context.current(), {}}, {}};
    if (state->get().hidden)
        return {};
    return VisibleSample{state->get().sample(geometry, entity, context), state->get().faults};
}

std::expected<void, StarException>
WorldClient::VisibleSample::fail(WorldClient& client, EntityHandle handle,
                                 FaultCircuit VisualFaults::* pass, std::uint64_t revision,
                                 StarException const& error) {
    auto& logger = client.services().logger;
    if (!faults) {
        // A callback can retire this registration or move the entire dense pool.
        auto& registry = client.worldState_.entities->registry();
        if (!registry.contains(handle))
            return client.report_entity_failure_(error);
        auto state = registry.ensure<EntityPresentation>(handle);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto& stored = state->get().faults;
        if (!stored)
            stored = std::make_shared<VisualFaults>();
        faults = stored;
        // Initialize the first attempt's revision without allocating on a healthy frame.
        (void)((*faults).*pass).blocked(logger, revision);
    }
    return ((*faults).*pass)
        .failure(logger, ENTITY_FAILURE, ExceptionDiagnostic(error), LogLevel::Error);
}

void WorldClient::WorldPresentation::reset(std::shared_ptr<Sky> const& sky) {
    windTime.reset_presentation();
    if (particles)
        particles->reset_presentation();
    if (sky)
        sky->reset_presentation();
}

WorldClient::EntityRenderSample WorldClient::sample_entity(Entity const& entity,
                                                           PresentationContext presentation) const {
    if (auto const& entities = worldState_.entities) {
        auto handle = entities->handle(entity.entity_id());
        if (entities->matches(handle, entity))
            if (auto state = entities->registry().get<EntityPresentation>(handle))
                return state->get().sample(worldState_.geometry(), entity, presentation);
    }
    return {presentation.current(), {}};
}

void WorldClient::reset_presentation() {
    if (worldState_.entities)
        worldState_.entities->registry().each<EntityPresentation>(
            [](EntityHandle, EntityPresentation& state) {
                state.epoch.reset();
                state.continuous = false;
            });
    presentation_.reset(worldState_.sky);
}

std::expected<void, StarException> WorldClient::remove_entity(EntityId entityId, bool andDie) {
    if (!has_world_permission(WorldPermissionType::Build) && is<TileEntity>(entity(entityId)))
        return {};
    auto binding = services().content.pin();
    return retire_entity_(entityId, andDie);
}

std::expected<void, StarException> WorldClient::retire_entity_(EntityId entityId, bool andDie) {
    replication_.broadcastVerifiers.erase(entityId);
    auto handle = worldState_.entities->handle(entityId);
    auto entity = worldState_.entities->resolve(handle);
    if (!entity)
        return {};

    std::optional<DetachedPlantEffects> detachedEffects;
    std::optional<DetachedProjectileEffects> detachedProjectile;
    std::optional<StarException> projectileFailure;
    if (andDie) {
        EntityTraceScope trace(*entity, "destroy");
        AssetRenderScope rendering(entity_render_context(*entity));
        ClientRenderCallback renderCallback(std::nullopt);
        NullRenderCallback hiddenEvents;
        auto state = worldState_.entities->registry().get<EntityPresentation>(handle);
        bool hidden = state && state->get().hidden;
        RenderCallback& events = hidden ? static_cast<RenderCallback&>(hiddenEvents)
                                        : static_cast<RenderCallback&>(renderCallback);
        bool projectile = entity->entity_type() == EntityType::Projectile;
        // Removal packets can arrive before the next tick's event pass. Drain
        // pending live events before destroy() contributes its final death effects.
        auto collected = entity->collect_render_events(events);
        if (projectile) {
            std::expected<void, StarException> destroyed;
            if (collected)
                destroyed = entity->destroy(std::ref(events));
            // Successful sink submissions were acknowledged individually. Publish
            // them even if a later action/collector failed, before returning/logging.
            auto directive = select_directive(directive_parameters_(), entityId);
            presentation_.publish_events(renderCallback, directive);
            if (!collected || !destroyed) {
                auto error =
                    with_entity_context(collected ? std::move(destroyed.error())
                                                  : std::move(collected.error()),
                                        *entity, collected ? "destroy" : "collectRenderEvents");
                if (entity->is_master())
                    return std::unexpected(std::move(error));
                detachedProjectile.emplace(
                    DetachedProjectileEffects{entity, worldState_.current_step(), hidden,
                                              !collected,
                                              directive ? directive->get() : Directives{}});
                projectileFailure.emplace(std::move(error));
            }
        } else {
            if (!collected) {
                auto error = with_entity_context(std::move(collected.error()), *entity,
                                                 "collectRenderEvents");
                if (entity->is_master())
                    return std::unexpected(std::move(error));
                if (auto logged = report_entity_failure_(error); !logged)
                    return logged;
            }
            if (auto destroyed = entity->destroy(std::ref(events)); !destroyed)
                return std::unexpected(
                    with_entity_context(std::move(destroyed.error()), *entity, "destroy"));

            auto directive = select_directive(directive_parameters_(), entityId);
            if (!headless_ && has_pending_plant_effects(entity))
                detachedEffects.emplace(
                    DetachedPlantEffects{entity, entityId, *entity->entity_mode(),
                                         worldState_.current_step(), hidden,
                                         directive ? directive->get() : Directives{}});
            presentation_.publish_events(renderCallback, directive);
        }
    }

    if (!worldState_.entities->contains(handle))
        return {};
    if (auto notified = replication_.notify_destroy(*entity, handle, andDie); !notified)
        return notified;

    if (!worldState_.entities->remove_entity(handle))
        return {};
    if (detachedProjectile) {
        presentation_.detachedProjectileEffects.push_back(std::move(*detachedProjectile));
        return report_entity_failure_(*projectileFailure);
    }
    if (auto uninitialized = uninit_entity_with_context(*entity); !uninitialized)
        return uninitialized;
    if (detachedEffects)
        presentation_.detachedPlantEffects.push_back(std::move(*detachedEffects));
    return {};
}

void WorldClient::WorldPresentation::publish_events(
    ClientRenderCallback& events,
    std::optional<std::reference_wrapper<Directives const>> directive) {
    if (!events.particles.empty()) {
        if (directive)
            for (auto& particle : events.particles)
                particle.directives.append(directive->get());
        particles->add_particles(std::move(events.particles));
    }
    if (!events.audios.empty())
        samples.append_range(std::move(events.audios));
}

std::expected<void, StarException> WorldClient::report_entity_failure_(StarException const& error) {
    return services().logger.error_exception(ENTITY_FAILURE, ExceptionDiagnostic(error));
}

std::expected<void, StarException> WorldClient::collect_detached_projectile_effects_() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(presentation_.detachedProjectileEffects, [&](DetachedProjectileEffects& pending) {
        if (!result || pending.detachedStep == worldState_.current_step())
            return false;
        presentation_.eventSink.clear();
        RenderCallback& sink = pending.hidden
                                   ? static_cast<RenderCallback&>(hidden)
                                   : static_cast<RenderCallback&>(presentation_.eventSink);
        EntityTraceScope trace(*pending.source, "destroy");
        AssetRenderScope rendering(entity_render_context(*pending.source));
        std::expected<void, StarException> drained;
        if (pending.collectLive) {
            drained = pending.source->collect_render_events(sink);
            if (drained)
                pending.collectLive = false;
        }
        if (drained)
            drained = pending.source->destroy(std::ref(sink));
        if (!pending.hidden)
            presentation_.publish_events(presentation_.eventSink,
                                         pending.directive.empty()
                                             ? std::nullopt
                                             : std::optional{std::cref(pending.directive)});
        if (!drained) {
            result = report_entity_failure_(
                with_entity_context(std::move(drained.error()), *pending.source,
                                    pending.collectLive ? "collectRenderEvents" : "destroy"));
            return false;
        }
        result = uninit_entity_with_context(*pending.source);
        return true;
    });
    return result;
}

std::expected<void, StarException> WorldClient::collect_detached_plant_effects_() {
    std::expected<void, StarException> result;
    NullRenderCallback hidden;
    std::erase_if(presentation_.detachedPlantEffects, [&](DetachedPlantEffects& events) {
        if (!result || events.detachedStep == worldState_.current_step())
            return false;
        presentation_.eventSink.clear();
        auto source = entity_render_context(*events.source);
        source.id = events.id;
        source.master = events.mode == EntityMode::Master;
        AssetRenderScope rendering(std::move(source));
        auto collected = events.source->collect_render_events(
            events.hidden ? static_cast<RenderCallback&>(hidden)
                          : static_cast<RenderCallback&>(presentation_.eventSink));
        if (!events.hidden)
            presentation_.publish_events(presentation_.eventSink,
                                         events.directive.empty()
                                             ? std::nullopt
                                             : std::optional{std::cref(events.directive)});
        if (!collected)
            result = report_entity_failure_(
                with_entity_context(std::move(collected.error()), events.source->entity_type(),
                                    "collectRenderEvents",
                                    {std::ref(*this), events.id, events.mode}));
        return !has_pending_plant_effects(events.source);
    });
    return result;
}

std::expected<void, StarException> WorldClient::collect_entity_events_(
    std::pmr::vector<EntityHandle> const& toRemove,
    std::shared_ptr<VisitableWorldParameters const> const& directives) {
    TickEntitySet retiring(toRemove);
    std::size_t deferred = 0;
    auto report = make_scope_exit(
        [&] { performance::counter(performance::Metric::EventDeferred, deferred); });
    // Entity events are born at this completed tick's state. Unlike weather,
    // they must not integrate/age for the timestep that produced their birth.
    return worldState_.entities->for_each_live(
        [&](EntityHandle handle, auto const& entity) -> std::expected<void, StarException> {
            // The removal path performs the final live-event drain before destroy().
            // Collectors may synthesize effects, so a queued death must not run both.
            if (retiring.contains(handle)) {
                ++deferred;
                return {};
            }
            // Offscreen entities still emit once per tick. Startup-hidden entities
            // consume their queues without exposing effects before their spawn.
            auto& registry = worldState_.entities->registry();
            auto state = registry.get<EntityPresentation>(handle);
            bool const hidden = state && state->get().hidden;
            // Collection can re-enter the world. Never lend a movable dense row to a callback.
            List<std::shared_ptr<AudioInstance>> loops;
            NullRenderCallback hiddenEvents(std::ref(loops));
            presentation_.eventSink.clear();
            AssetRenderScope rendering(entity_render_context(*entity));
            auto collected = entity->collect_render_events(
                hidden ? static_cast<RenderCallback&>(hiddenEvents)
                       : static_cast<RenderCallback&>(presentation_.eventSink));
            if (hidden && !loops.empty() && registry.contains(handle)) {
                auto pending = registry.ensure<HiddenEntityAudio>(handle);
                if (!pending)
                    return std::unexpected(std::move(pending.error()));
                auto& stored = pending->get().loops;
                if (stored.empty())
                    stored = std::move(loops);
                else
                    stored.append_range(std::move(loops));
            }
            auto publish = [&]() -> std::expected<void, StarException> {
                if (hidden)
                    return {};
                if (auto pending = registry.get<HiddenEntityAudio>(handle)) {
                    loops = std::move(pending->get().loops);
                    if (auto erased = registry.erase<HiddenEntityAudio>(handle); !erased)
                        return erased;
                }
                for (auto& audio : loops)
                    if (!audio->finished())
                        presentation_.samples.push_back(std::move(audio));
                auto& output = presentation_.eventSink;
                if (!output.particles.empty() || !output.audios.empty())
                    presentation_.publish_events(output,
                                                 output.particles.empty()
                                                     ? std::nullopt
                                                     : select_directive(directives, handle.id));
                return {};
            };
            if (!collected) {
                auto error = with_entity_context(std::move(collected.error()), *entity,
                                                 "collectRenderEvents");
                bool projectile = entity->entity_type() == EntityType::Projectile;
                if (projectile) {
                    if (auto published = publish(); !published)
                        return published;
                }
                if (entity->is_master())
                    return std::unexpected(std::move(error));
                if (auto logged = report_entity_failure_(error); !logged || projectile)
                    return logged;
            }
            return publish();
        },
        {}, EntityMap::Capability::RenderEvents);
}

std::expected<void, StarException>
WorldClient::handle_damage_notifications_(ContentSnapshot const& content) {
    if (!in_world())
        return {};

    if (headless_) {
        damageManager_->pull_pending_notifications();
        return {};
    }

    // Only validated amounts enter presentation_.damageNumbers or reach this emitter.
    auto emitNumber = [&](Vec2F const& position, float amount,
                          String const& particleKind) -> std::expected<void, StarException> {
        float const rounded = std::ceil(amount - 0.1f);
        if (rounded <= 0)
            return {};

        auto particles = content.get<ParticleDatabase>();
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        auto particle = (*particles)->particle(particleKind);
        if (!particle)
            return std::unexpected(std::move(particle.error()));
        particle->position += position;
        auto text = particle->string.replace("$dmg$", Star::to_string(static_cast<int>(rounded)));
        if (!text)
            return std::unexpected(std::move(text.error()));
        particle->string = std::move(*text);
        presentation_.particles->add(std::move(*particle));
        return {};
    };

    std::expected<void, StarException> loggingStatus;
    auto recordLoggingFailure = [&](std::expected<void, StarException> logged) {
        if (!logged && loggingStatus)
            loggingStatus = std::move(logged);
    };
    for (auto entry = presentation_.damageNumbers.begin();
         entry != presentation_.damageNumbers.end();) {
        if (!(std::chrono::steady_clock::now() - entry->second.timestamp >
              presentation_.damageNotificationBatchDuration)) {
            ++entry;
            continue;
        }
        // Expiry is one-shot, even if the configured particle cannot be made.
        auto expired = presentation_.damageNumbers.extract(entry++);
        auto const& number = expired.mapped();
        auto const& key = expired.key();
        if (auto emitted = emitNumber(number.position, number.amount, key.particleKind); !emitted)
            recordLoggingFailure(
                services()
                    .logger.error("WorldClient: Error expiring damage number '{}' ({} -> {}): {}",
                                  key.particleKind, key.sourceEntityId, key.targetEntityId,
                                  Star::print_exception(emitted.error(), true)));
    }

    if (!damageManager_->has_pending_notifications())
        return loggingStatus;
    // A catalog failure is global. Do not take any records off the queue yet.
    auto catalog = content.get<DamageDatabase>();
    if (!catalog)
        return std::unexpected(std::move(catalog.error()));

    auto present =
        [&](DamageNotification const& notification) -> std::expected<void, StarException> {
        auto kind = (*catalog)->damage_kind(notification.damageSourceKind);
        if (!kind)
            return std::unexpected(std::move(kind.error()));

        float amount = notification.damageDealt;
        if (is_finite(amount) && damage_number_in_display_range(amount)) {
            auto particle =
                kind->get().elementalType.get().damageNumberParticles.get(notification.hitType);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            auto const& particleKind = particle->get();
            DamageNumberKeyView const key{notification.sourceEntityId, notification.targetEntityId,
                                          particleKind.utf8()};
            auto entry = presentation_.damageNumbers.lower_bound(key);
            bool const matched =
                entry != presentation_.damageNumbers.end() && entry->first.view() == key;
            bool const killingHit = notification.hitType == HitType::Kill;
            if (matched) {
                amount += entry->second.amount;
                if (killingHit)
                    presentation_.damageNumbers.erase(entry);
            }
            // Both terms are finite and bounded. Don't add an out-of-range sum
            // to a live cohort or let an overflowing kill reach the integer cast.
            if (!matched || damage_number_in_display_range(amount)) {
                if (killingHit) {
                    if (auto emitted = emitNumber(notification.position, amount, particleKind);
                        !emitted)
                        return emitted;
                } else if (matched) {
                    entry->second.amount = amount;
                    entry->second.position = notification.position;
                } else {
                    presentation_.damageNumbers
                        .emplace_hint(entry,
                                      DamageNumberKey{particleKind, notification.sourceEntityId,
                                                      notification.targetEntityId},
                                      DamageNumber{amount, notification.position,
                                                   std::chrono::steady_clock::now()});
                }
            }
        }

        if (notification.targetMaterialKind.empty())
            return {};
        auto material = kind->get().effects.find_ref(notification.targetMaterialKind);
        if (!material)
            return {};
        auto const& hits = material->get();
        auto effect =
            [&]() -> std::expected<std::reference_wrapper<DamageEffect const>, StarException> {
            if (notification.hitType != HitType::Hit) {
                if (auto exact = hits.find_ref(notification.hitType))
                    return *exact;
            }
            return hits.get(HitType::Hit);
        }();
        if (!effect)
            return std::unexpected(std::move(effect.error()));

        auto sounds = sounds_from_definition(root(), effect->get().sounds, notification.position,
                                             EffectEntryPolicy::SkipInvalid);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        presentation_.samples.append_range(std::move(*sounds));

        auto particles =
            particles_from_definition(root(), effect->get().particles, notification.position,
                                      EffectEntryPolicy::SkipInvalid);
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        if (auto directive = select_directive(directive_parameters_(), notification.targetEntityId))
            for (auto& particle : *particles)
                particle.directives.append(directive->get());
        presentation_.particles->add_particles(std::move(*particles));
        return {};
    };

    for (auto const& notification : damageManager_->pull_pending_notifications()) {
        if (auto presented = present(notification); !presented) {
            if (presented.error().has_related_error()) {
                recordLoggingFailure(std::move(presented));
                continue;
            }
            recordLoggingFailure(
                services().logger.error("WorldClient: Error presenting damage notification '{}' on "
                                        "'{}' ({} -> {}): {}",
                                        notification.damageSourceKind,
                                        notification.targetMaterialKind,
                                        notification.sourceEntityId, notification.targetEntityId,
                                        Star::print_exception(presented.error(), true)));
        }
    }
    return loggingStatus;
}

std::expected<void, StarException>
WorldClient::spark_damaged_blocks_(ContentSnapshot const& content) {
    if (!in_world() || presentation_.damagedBlocks.empty())
        return {};

    auto materialDatabase = content.get<MaterialDatabase>();
    if (!materialDatabase)
        return std::unexpected(std::move(materialDatabase.error()));
    auto& random = services().random;

    auto sparkLayer = [&](Vec2I const& pos, MaterialId material, MaterialHue hue,
                          TileDamageStatus const& damage) -> std::expected<void, StarException> {
        if (is_real_material(material) &&
            damage.damage_effect_percentage() - random.uniform_float() > 0.0f &&
            random.uniform_float() < presentation_.blockDamageParticleProbability) {
            auto particle = presentation_.blockDamageParticle;
            auto color = (*materialDatabase)->material_particle_color(material, hue);
            if (!color)
                return std::unexpected(std::move(color.error()));
            particle.color = *color;

            if (is_tile_protected(pos))
                particle = presentation_.blockDingParticle;

            particle.position += center_of_tile(pos);
            particle.velocity =
                particle.velocity.magnitude() *
                vnorm(worldState_.geometry().diff(damage.source_position(), particle.position));
            particle.apply_variance(root(), presentation_.blockDamageParticleVariance);
            presentation_.particles->add(std::move(particle));
        }
        return {};
    };

    auto it = presentation_.damagedBlocks.begin();
    // Backshift erasure can move an already-visited wrapped prefix to the end.
    // Visit exactly the original entries, without revisiting that prefix.
    for (auto remaining = presentation_.damagedBlocks.size(); remaining != 0; --remaining) {
        auto const pos = *it;
        auto loaded = worldState_.tiles->modify_tile(pos);
        if (!loaded) {
            ++it;
            continue;
        }
        auto const& tile = loaded->get();
        if (tile.backgroundDamage.healthy() && tile.foregroundDamage.healthy())
            it = presentation_.damagedBlocks.erase(it);
        else
            ++it;

        if (auto spark =
                sparkLayer(pos, tile.foreground, tile.foregroundHueShift, tile.foregroundDamage);
            !spark)
            return spark;
        if (auto spark =
                sparkLayer(pos, tile.background, tile.backgroundHueShift, tile.backgroundDamage);
            !spark)
            return spark;
    }
    return {};
}

std::expected<void, StarException> WorldClient::WorldPresentation::update_audio(
    Assets const& assets, ClientScene const& scene, ClientWeather const& weather,
    std::shared_ptr<Player> const& player, Vec2I const& trackPosition, bool weatherInDomain) {
    bool const dayTime = scene.sky->is_day_time();
    {
        auto ambient = scene.worldTemplate->ambient_noises(trackPosition[0], trackPosition[1]);
        if (!ambient)
            return std::unexpected(std::move(ambient.error()));
        auto sample = ambientSounds_.update_ambient(*ambient, dayTime);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        if (*sample)
            samples.push_back(std::move(*sample));
    }
    {
        auto tracks = weatherInDomain ? weather.weather_track_options() : std::span<String const>{};
        auto sample = ambientSounds_.update_weather(tracks);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        if (*sample)
            samples.push_back(std::move(*sample));
    }

    if (scene.sky && scene.sky->in_space()) {
        auto skySounds = scene.sky->pull_sounds();
        if (!skySounds)
            return std::unexpected(std::move(skySounds.error()));
        samples.append_range((std::move(*skySounds)));

        if (spaceSound_ && spaceSound_->finished()) {
            spaceSound_.reset();
            activeSpaceSound_ = "";
        }

        auto skyAmbientNoise = scene.sky->ambient_noise();
        if (!skyAmbientNoise)
            return std::unexpected(std::move(skyAmbientNoise.error()));
        if (*skyAmbientNoise != activeSpaceSound_) {
            if (spaceSound_) {
                spaceSound_->stop(skyAmbientNoise->empty() ? 3.0f : 0.0f);
            } else {
                activeSpaceSound_ = std::move(*skyAmbientNoise);
                if (!activeSpaceSound_.empty()) {
                    auto instance = assets.audio(activeSpaceSound_).and_then([](auto const& audio) {
                        return AudioInstance::create(*audio);
                    });
                    if (instance) {
                        spaceSound_ = std::move(*instance);
                        samples.push_back(spaceSound_);
                    } else {
                        // Keep the rejected path active until the scene changes.
                        auto skipped =
                            recover_event_error(player->root().logger(), "Skipping space ambience",
                                                std::move(instance.error()));
                        if (!skipped) {
                            activeSpaceSound_ = "";
                            return skipped;
                        }
                    }
                }
            }
        }
    }

    if (auto request = player->pull_pending_alt_music()) {
        if (request->tracks)
            play_alt_music_(std::move(*request->tracks), request->fadeTime, request->loops);
        else
            stop_alt_music(request->fadeTime);
    }

    if (altMusicDescription_) {
        auto sample = altMusicTrack_.update_ambient(altMusicDescription_, true);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        if (*sample)
            music.push_back(std::move(*sample));
    }

    {
        auto track = scene.worldTemplate->music_track(trackPosition[0], trackPosition[1]);
        if (!track)
            return std::unexpected(std::move(track.error()));
        auto sample = musicTrack_.update_ambient(*track, dayTime);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        if (*sample)
            music.push_back(std::move(*sample));
    }
    return {};
}

void WorldClient::WorldPresentation::play_alt_music_(StringList tracks, float fadeTime, int loops) {
    if (!altMusicDescription_)
        musicTrack_.set_volume(0.0f, 0.0f, fadeTime);
    altMusicDescription_ =
        std::make_shared<AmbientNoisesDescription const>(AmbientTrackGroup(std::move(tracks)),
                                                         AmbientTrackGroup{}, loops);
}

void WorldClient::WorldPresentation::stop_alt_music(float fadeTime) {
    if (!altMusicDescription_)
        return;
    altMusicDescription_.reset();
    altMusicTrack_.stop_ambient(fadeTime);
    musicTrack_.set_volume(1.0f, 0.0f, fadeTime);
}

void WorldClient::WorldPresentation::clear_audio() {
    ambientSounds_.cancel_all();
    musicTrack_.cancel_all();
    musicTrack_.set_volume(1, 0, 0);
    altMusicTrack_.cancel_all();
    altMusicDescription_.reset();
    music.clear();

    if (spaceSound_) {
        spaceSound_->stop();
        spaceSound_.reset();
    }
    activeSpaceSound_ = "";
}

List<std::shared_ptr<AudioInstance>> WorldClient::pull_pending_audio() {
    return std::exchange(presentation_.samples, {});
}

List<std::shared_ptr<AudioInstance>> WorldClient::pull_pending_music() {
    return std::exchange(presentation_.music, {});
}

void WorldClient::dim_world() {
    presentation_.worldDimTimer.reset();
}

bool WorldClient::interactive_highlight_mode() const {
    return presentation_.interactiveHighlightMode;
}

void WorldClient::set_interactive_highlight_mode(bool enabled) {
    presentation_.interactiveHighlightMode = enabled;
}

void WorldClient::set_parallax(std::shared_ptr<Parallax> const& newParallax) {
    presentation_.set_parallax(newParallax);
}

void WorldClient::WorldPresentation::set_parallax(std::shared_ptr<Parallax> const& newParallax) {
    if (!newParallax)
        return;
    if (!currentParallax_) {
        currentParallax_ = newParallax;
    } else if (parallaxFadeTimer.ready() && newParallax != currentParallax_) {
        nextParallax_ = newParallax;
        parallaxFadeTimer.reset();
    } else if (nextParallax_ && newParallax == currentParallax_) {
        currentParallax_.swap(nextParallax_);
        parallaxFadeTimer.invert();
    }
}

void WorldClient::WorldPresentation::clear_parallax() {
    currentParallax_.reset();
    nextParallax_.reset();
    weatherParallax_ = {};
    windTime = {};
}

std::expected<void, StarException> WorldClient::WorldPresentation::update_weather_parallax(
    Root& root, Assets const& assets, ClientScene const& scene,
    std::optional<std::reference_wrapper<String const>> asset,
    std::shared_ptr<Biome const> const& biome) {
    auto const& cached = weatherParallax_;
    // A live overlay survives reload until its weather or biome changes.
    if (biome == cached.biome &&
        (asset ? cached.asset && asset->get() == *cached.asset : !cached.asset))
        return {};

    WeatherParallax pending{.asset = {}, .biome = biome, .overlay = {}};
    if (asset) {
        auto const& path = asset->get();
        auto exists = assets.asset_exists(path);
        if (!exists)
            return std::unexpected(std::move(exists.error()));

        if (*exists) {
            auto createOverlay = [&]() -> std::expected<std::shared_ptr<Parallax>, StarException> {
                if (biome && biome->parallax)
                    return biome->parallax->create_overlay(path);

                std::optional<TreeVariant> treeVariant;
                if (biome) {
                    if (auto tree = biome->surfacePlaceables.first_tree())
                        treeVariant.emplace(tree->get());
                }
                return Parallax::create(root, path, scene.worldTemplate->world_seed(),
                                        scene.worldTemplate->surface_level(),
                                        biome ? biome->hueShift : 0.0f, std::move(treeVariant));
            };
            auto overlay = createOverlay();
            if (!overlay)
                return std::unexpected(std::move(overlay.error()));
            if (auto faded = (*overlay)->fade_to_sky_color(scene.sky->main_sky_color()); !faded)
                return faded;
            pending.overlay = std::move(*overlay);
        }
        pending.asset.emplace(path);
    }
    weatherParallax_ = std::move(pending);
    return {};
}

std::expected<void, StarException>
WorldClient::WorldPresentation::sample_parallax(ContentSnapshot const& content,
                                                ClientWeather const& weather,
                                                WorldRenderData& renderData) const {
    auto layers = renderData.parallaxLayers.sample_sources(currentParallax_, nextParallax_,
                                                           weatherParallax_.overlay);
    if (!layers.empty()) {
        float const remaining = parallaxFadeTimer.remaining_fraction();
        float const currentAlpha = std::min(1.0f, remaining * 2);
        float const nextAlpha = std::min(1.0f, (1.0f - remaining) * 2);
        float const weatherIntensity = weather.weather_intensity();
        bool const fading = !parallaxFadeTimer.ready();
        auto const& sky = renderData.skyRenderData;
        auto const windTimeSample = windTime.sample(sky.presentationAlpha);
        std::shared_ptr<FunctionDatabase const> functions;
        for (auto& sample : layers) {
            auto const& layer = sample.layer.get();
            if (sample.sourceIndex == 0)
                sample.alpha = fading ? currentAlpha : layer.alpha;
            else if (sample.sourceIndex == 1)
                sample.alpha = nextAlpha;
            else
                sample.alpha = layer.alpha * weatherIntensity;
            sample.parallaxOffset = layer.parallaxOffset;
            sample.speed = layer.speed;

            if (layer.followsWind || layer.windSpeedMultiplier) {
                double layerWindTime;
                float horizontalSpeed = layer.speed[0];
                if (layer.followsWind) {
                    // Texture offsets move imagery in the opposite direction.
                    horizontalSpeed = -std::abs(horizontalSpeed);
                    layerWindTime = layer.windSpeedMultiplier
                                        ? windTimeSample[2] * *layer.windSpeedMultiplier
                                        : windTimeSample[0];
                } else {
                    layerWindTime = windTimeSample[1] * *layer.windSpeedMultiplier;
                }

                double const offset =
                    sample.parallaxOffset[0] + horizontalSpeed * layerWindTime / sky.dayLength;
                if (!is_finite(offset) || std::abs(offset) > std::numeric_limits<float>::max())
                    return std::unexpected(StarException("Parallax wind offset is out of range"));
                sample.parallaxOffset[0] = static_cast<float>(offset);
                sample.speed[0] = 0.0f;
            }

            if (!layer.timeOfDayCorrelation.empty()) {
                if (!functions) {
                    auto database = content.get<FunctionDatabase>();
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    functions = std::move(*database);
                }
                auto correlation = functions->named_function(layer.timeOfDayCorrelation);
                if (!correlation)
                    return std::unexpected(std::move(correlation.error()));
                auto factor = (*correlation)->evaluate(sky.timeOfDay / sky.dayLength);
                if (!factor)
                    return std::unexpected(std::move(factor.error()));
                sample.alpha *= std::clamp(static_cast<float>(*factor), 0.0f, 1.0f);
            }
        }
    }
    return {};
}

template <std::size_t count>
std::expected<std::array<float, count>, StarException>
WorldClient::highlight_settings_(std::shared_ptr<Assets const> const& assets,
                                 HighlightSettings<count>& cached,
                                 std::array<String, count> const& keys) {
    auto const epoch = assets->reload_epoch();
    // Asset identity covers Root reload, and a weak document also lets normal
    // eviction or explicit cache clearing invalidate the parsed values.
    if (cached.epoch == epoch && !cached.assets.owner_before(assets) &&
        !assets.owner_before(cached.assets) && !cached.document.expired())
        return cached.values;

    static String const path = "/highlights.config";
    auto config = assets->json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    std::array<float, count> values;
    for (std::size_t i = 0; i < count; ++i) {
        auto field = config->query(keys[i]);
        if (!field) {
            // Match the former asset subpath lookup's error for missing fields.
            auto error =
                AssetException(Star::format("Could not read JSON value {}:{}", path, keys[i]),
                               field.error());
            auto summary = *error.diagnostic_summary();
            summary.kind = ExceptionSummaryKind::Resource;
            summary.asset = path.utf8();
            return std::unexpected(std::move(error).with_summary(std::move(summary)));
        }
        auto value = field->template as<float>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        values[i] = *value;
    }
    auto document = config->object_ptr();
    if (!document)
        return std::unexpected(std::move(document.error()));
    cached = {.assets = assets, .document = *document, .epoch = epoch, .values = values};
    return values;
}

std::expected<void, StarException>
WorldClient::WorldPresentation::update_flicker(std::shared_ptr<Assets const> const& assets,
                                               RandomService& random) {
    static std::array<String, 1> const flickerKeys{"inspectionFlickerAmount"};
    auto flicker = highlight_settings_(assets, inspectionFlickerSettings_, flickerKeys);
    if (!flicker)
        return std::unexpected(std::move(flicker.error()));
    auto flickerSample = random.uniform_float(1 - (*flicker)[0], 1);
    if (!flickerSample)
        return std::unexpected(std::move(flickerSample.error()));
    inspectionFlickerMultiplier = *flickerSample;
    return {};
}

std::expected<void, StarException>
WorldClient::WorldPresentation::begin_frame(ContentSnapshot const& content,
                                            WorldRenderData& renderData, bool inWorld) {
    refresh_lighting(content.publication());
    if (!asyncLighting) {
        if (auto stopped = lighting.stop(); !stopped)
            return stopped;
    }

    renderData.prepare_frame();
    renderData.isFullbright = fullBright;
    renderData.lightPreviews.clear();
    lighting.validate_display(renderData);
    if (!inWorld) {
        renderData.tiles.clear();
        renderData.parallaxLayers.clear();
        renderData.entityDrawables.clear();
        renderData.particles.clear();
        return {};
    }

    // If we're dimming the world, then that takes priority
    float dimRatio = worldDimTimer.remaining_fraction();

    // Spends 80% of the time at pitch black with 10% ramp up and down

    worldDimColor = {};
    // always reset this to prevent persistent dimming from other sources
    if (dimRatio != 0.0f) {
        if (dimRatio <= 0.1f) {
            worldDimLevel = dimRatio / 0.1f;
        } else if (dimRatio >= 0.9f) {
            worldDimLevel = (1 - dimRatio) / (1 - 0.9f);
        } else {
            worldDimLevel = 1.0f;
        }
    }

    previewTiles.clear();

    return {};
}

std::expected<void, StarException>
WorldClient::render(WorldRenderData& renderData, unsigned bufferTiles,
                    std::optional<std::reference_wrapper<TileDrawer>> tileDrawer,
                    PresentationContext presentation) {
    if (headless_) {
        return {};
    }
    auto binding = services().content.pin();
    auto const& content = binding.snapshot();
    if (auto begun = presentation_.begin_frame(content, renderData, in_world()); !begun)
        return begun;
    if (!in_world())
        return {};
    float const interpolation = presentation.interpolation();
    renderData.geometry = worldState_.geometry();
    if (auto sampled =
            presentation_.particles->sample_particles(interpolation, renderData.particles,
                                                      root().simulation_batches());
        !sampled)
        return sampled;

    RectI window = replication_.clientState->window();
    // Lighting also reads a one-tile halo. Check both endpoints and the
    // signed extent before padding the integer rectangle.
    auto const halo = std::max<std::int64_t>(1, bufferTiles);
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto low = window.min()[axis] - halo;
        auto high = window.max()[axis] + halo;
        if (!std::in_range<int>(low) || !std::in_range<int>(high) ||
            !std::in_range<int>(high - low))
            return std::unexpected(StarException("Render window exceeds tile coordinate range"));
    }
    RectI tileRange = window.padded(static_cast<int>(bufferTiles));
    renderData.tileMinPosition = tileRange.min();

    if (!presentation_.fullBright) {
        if (auto prepared = presentation_.prepare_lighting(*this, content, window, tileDrawer,
                                                           presentation, renderData);
            !prepared)
            return prepared;
    }

    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    static std::array<String, 2> const pulseKeys{"interactivePulseAmount", "interactivePulseRate"};
    auto pulse = highlight_settings_(*assets, presentation_.interactivePulseSettings, pulseKeys);
    if (!pulse)
        return std::unexpected(std::move(pulse.error()));
    auto const& [pulseAmount, pulseRate] = *pulse;
    auto const pulseTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    double const pulseMillis = static_cast<double>(pulseTime.time_since_epoch().count());
    double const phase = 2 * std::numbers::pi * pulseRate * pulseMillis / 1000.0;
    float const pulseLevel = static_cast<float>(1 - pulseAmount * 0.5 * (std::sin(phase) + 1));

    bool inspecting = mainPlayer_->inspecting();

    EntityId playerAimInteractive = NULL_ENTITY_ID;
    {
        auto configuration = this->root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto highlightSetting = (std::move(*configuration))->get("interactiveHighlight");
        if (!highlightSetting)
            return std::unexpected(std::move(highlightSetting.error()));
        auto highlightEnabled = (std::move(*highlightSetting)).as<bool>();
        if (!highlightEnabled)
            return std::unexpected(std::move(highlightEnabled.error()));
        if ((std::move(*highlightEnabled))) {
            {
                auto interactionTarget = mainPlayer_->best_interaction_entity(false);
                if (!interactionTarget)
                    return std::unexpected(std::move(interactionTarget.error()));
                if (auto entity = (std::move(*interactionTarget))) {
                    playerAimInteractive = entity->entity_id();
                }
            }
        }
    }

    auto directives = directive_parameters_();
    std::shared_ptr<ImageMetadataDatabase const> imageMetadata;
    auto acquireMetadata = [&]() -> std::expected<void, StarException> {
        if (!imageMetadata) {
            auto loaded = content.get<ImageMetadataDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            imageMetadata = std::move(*loaded);
        }
        return {};
    };
    std::size_t drawableIndex = 0;
    if (auto processed = worldState_.entities->for_each_checked(
            [&, &self = *this](EntityHandle handle, std::shared_ptr<Entity> const& entity)
                -> std::expected<void, StarException> {
                auto sample =
                    WorldPresentation::visible_sample(renderData.geometry,
                                                      self.worldState_.entities->registry(), handle,
                                                      *entity, presentation);
                if (!sample)
                    return {};

                if (drawableIndex == renderData.entityDrawables.size())
                    renderData.entityDrawables.push_back({});
                auto& ed = renderData.entityDrawables[drawableIndex++];
                auto const type = entity->entity_type();
                ed.castsWaterSpriteShadow = type == EntityType::Player || type == EntityType::Npc ||
                                            type == EntityType::Monster ||
                                            type == EntityType::Plant ||
                                            type == EntityType::PlantDrop;
                ClientRenderCallback renderCallback(tileDrawer, sample->context,
                                                    self.presentation_.timestep, sample->offset);
                renderCallback.drawableTarget = ed.layers;

                AssetRenderScope rendering(entity_render_context(*entity));
                auto& logger = self.services().logger;
                auto const& faults = sample->faults;
                auto const revision = entity->equipment_revision();
                // Drawables are written in place; previews and bars are still local.
                auto discard = [&] {
                    ed.layers.prepare_frame();
                    ed.castsWaterSpriteShadow = false;
                };
                auto markerOnly = [&]() -> std::expected<void, StarException> {
                    // Return directly, never reapply the failing directive to the marker.
                    if (faults && faults->marker.blocked(logger, revision))
                        return {};

                    String image = "/rendering/sprites/error.png";
                    if (auto toolUser = as<ToolUserEntity>(entity)) {
                        auto direction = enum_name<DIRECTION_NAMES>(toolUser->facing_direction());
                        if (!direction)
                            return std::unexpected(with_entity_context(std::move(direction.error()),
                                                                       *entity, "renderFallback"));
                        image = Star::format("/rendering/sprites/error_{}.png", *direction);
                    }
                    auto wave = std::sin(self.worldState_.elapsed() * std::numbers::pi * 2.0);
                    auto color = Color::rgb_f(0.8f + static_cast<float>(wave) * 0.2f, 0.0f, 0.0f);
                    if (auto loaded = acquireMetadata(); !loaded)
                        return std::unexpected(with_entity_context(std::move(loaded.error()),
                                                                   *entity, "renderFallback"));
                    auto marker = Drawable::make_image(*imageMetadata, image, 1.0f / TILE_PIXELS,
                                                       true, entity->position(), color);
                    if (!marker) {
                        bool const skip = recoverable_content_error(marker.error());
                        auto error = with_entity_context(std::move(marker.error()), *entity,
                                                         "renderFallback");
                        if (!skip)
                            return std::unexpected(std::move(error));
                        return sample->fail(self, handle, &VisualFaults::marker, revision, error);
                    }
                    if (faults)
                        faults->marker.success();
                    marker->fullbright = true;
                    return renderCallback.add_drawable(std::move(*marker),
                                                       RENDER_LAYER_MIDDLE_PARTICLE);
                };
                auto failed = [&](StarException failure, std::string_view stage,
                                  FaultCircuit VisualFaults::* pass,
                                  std::uint64_t version) -> std::expected<void, StarException> {
                    discard();
                    bool const skip =
                        recoverable_content_error<NetworkedAnimatorException, MapException>(
                            failure);
                    auto error = with_entity_context(std::move(failure), *entity, stage);
                    if (!skip)
                        return std::unexpected(std::move(error));
                    if (auto logged = sample->fail(self, handle, pass, version, error); !logged)
                        return logged;
                    return markerOnly();
                };
                if (faults && faults->render.blocked(logger, revision)) {
                    discard();
                    return markerOnly();
                }
                if (auto rendered = entity->render(renderCallback); !rendered)
                    return failed(std::move(rendered.error()), "render", &VisualFaults::render,
                                  revision);
                if (faults)
                    faults->render.success();

                if (auto selected = select_directive(directives, entity->entity_id())) {
                    auto directiveRevision = [&] {
                        return hash_of(revision, selected->get().hash());
                    };
                    if (faults && faults->directives.blocked(logger, directiveRevision())) {
                        discard();
                        return markerOnly();
                    }
                    for (auto& layer : ed.layers) {
                        for (auto& d : layer.second) {
                            if (d.is_image()) {
                                if (auto loaded = acquireMetadata(); !loaded)
                                    return std::unexpected(
                                        with_entity_context(std::move(loaded.error()), *entity,
                                                            "render"));
                                auto applied = d.image_part().add_directives(*imageMetadata,
                                                                             selected->get(), true);
                                if (!applied)
                                    return failed(std::move(applied.error()), "renderDirectives",
                                                  &VisualFaults::directives, directiveRevision());
                            }
                        }
                    }
                }
                if (faults)
                    faults->directives.success();

                if (self.presentation_.interactiveHighlightMode ||
                    (!inspecting && entity->entity_id() == playerAimInteractive)) {
                    if (auto interactive = as<InteractiveEntity>(entity)) {
                        if (interactive->is_interactive()) {
                            ed.highlightEffect.type = EntityHighlightEffectType::Interactive;
                            ed.highlightEffect.level = pulseLevel;
                        }
                    }
                } else if (inspecting) {
                    if (auto inspectable = as<InspectableEntity>(entity)) {
                        auto const scanRevision = revision + self.mainPlayer_->equipment_revision();
                        if (!faults || !faults->highlight.blocked(logger, scanRevision)) {
                            auto effect = self.mainPlayer_->inspection_highlight(inspectable);
                            if (!effect) {
                                bool const skip =
                                    recoverable_content_error<MapException>(effect.error());
                                auto error = with_entity_context(std::move(effect.error()), *entity,
                                                                 "inspectionHighlight");
                                if (!skip)
                                    return std::unexpected(std::move(error));
                                if (auto logged =
                                        sample->fail(self, handle, &VisualFaults::highlight,
                                                     scanRevision, error);
                                    !logged)
                                    return logged;
                            } else {
                                if (faults)
                                    faults->highlight.success();
                                ed.highlightEffect = *effect;
                                ed.highlightEffect.level *=
                                    self.presentation_.inspectionFlickerMultiplier;
                            }
                        }
                    }
                }

                self.presentation_.previewTiles.append_range(
                    std::move(renderCallback.previewTiles));
                renderData.overheadBars.append_range(std::move(renderCallback.overheadBars));
                return {};
            },
            EntityMap::Capability::Drawables);
        !processed)
        return processed;
    renderData.entityDrawables.resize(drawableIndex);

    auto workers = services().execution.workers();
    if (!workers)
        return std::unexpected(std::move(workers.error()));
    if (auto copied =
            worldState_.tiles
                ->tile_each_to(workers->get(), renderData.tiles, tileRange,
                               [](RenderTile& renderTile, Vec2I const&,
                                  ClientTile const& clientTile)
                                   -> std::expected<void, StarException> {
                                   renderTile.foreground = clientTile.foreground;
                                   renderTile.foregroundMod = clientTile.foregroundMod;

                                   renderTile.background = clientTile.background;
                                   renderTile.backgroundMod = clientTile.backgroundMod;

                                   renderTile.foregroundHueShift = clientTile.foregroundHueShift;
                                   renderTile.foregroundModHueShift =
                                       clientTile.foregroundModHueShift;
                                   renderTile.foregroundColorVariant =
                                       clientTile.foregroundColorVariant;
                                   renderTile.foregroundDamageType =
                                       clientTile.foregroundDamage.damage_type();
                                   renderTile.foregroundDamageLevel = float_to_byte(
                                       clientTile.foregroundDamage.damage_effect_percentage());

                                   renderTile.backgroundHueShift = clientTile.backgroundHueShift;
                                   renderTile.backgroundModHueShift =
                                       clientTile.backgroundModHueShift;
                                   renderTile.backgroundColorVariant =
                                       clientTile.backgroundColorVariant;
                                   renderTile.backgroundDamageType =
                                       clientTile.backgroundDamage.damage_type();
                                   renderTile.backgroundDamageLevel = float_to_byte(
                                       clientTile.backgroundDamage.damage_effect_percentage());

                                   renderTile.liquidId = clientTile.liquid.liquid;
                                   renderTile.liquidLevel = float_to_byte(clientTile.liquid.level);
                                   return {};
                               });
        !copied)
        return copied;

    for (auto&& pair : predictedTiles_) {
        Vec2I tileArrayPos(worldState_.geometry().pdiff(pair.first[0],
                                                        renderData.tileMinPosition[0]),
                           pair.first[1] - renderData.tileMinPosition[1]);
        if (tileArrayPos[0] >= 0 &&
            tileArrayPos[0] < static_cast<int>(renderData.tiles.extent(0)) &&
            tileArrayPos[1] >= 0 &&
            tileArrayPos[1] < static_cast<int>(renderData.tiles.extent(1))) {
            RenderTile& renderTile = renderData.tiles(tileArrayPos[0], tileArrayPos[1]);
            auto& prediction = pair.second;
            if (prediction.liquidRemainder || prediction.liquidDelta) {
                auto liquid = prediction.effective_liquid(
                    {renderTile.liquidId, byte_to_float(renderTile.liquidLevel)});
                renderTile.liquidId = liquid.liquid;
                renderTile.liquidLevel = float_to_byte(liquid.level, true);
            }

            prediction.apply(renderTile);
        }
    }

    for (auto const& previewTile : presentation_.previewTiles) {
        if (!presentation_.fullBright &&
            (previewTile.updateLight || previewTile.liqId != EMPTY_LIQUID_ID)) {
            renderData.lightPreviews.push_back(
                {previewTile.position,
                 previewTile.updateLight ? std::optional(previewTile.light) : std::nullopt,
                 previewTile.liqId});
        }
        Vec2I tileArrayPos(worldState_.geometry().pdiff(previewTile.position[0],
                                                        renderData.tileMinPosition[0]),
                           previewTile.position[1] - renderData.tileMinPosition[1]);
        if (tileArrayPos[0] >= 0 &&
            tileArrayPos[0] < static_cast<int>(renderData.tiles.extent(0)) &&
            tileArrayPos[1] >= 0 &&
            tileArrayPos[1] < static_cast<int>(renderData.tiles.extent(1))) {
            RenderTile& renderTile = renderData.tiles(tileArrayPos[0], tileArrayPos[1]);

            auto material = previewTile.matId;
            auto hueShift = previewTile.hueShift;
            auto colorVariant = previewTile.colorVariant;
            if (previewTile.updateMatId) {
                if (previewTile.foreground) {
                    renderTile.foreground = material;
                    renderTile.foregroundHueShift = hueShift;
                    renderTile.foregroundColorVariant = colorVariant;
                } else {
                    renderTile.background = material;
                    renderTile.backgroundHueShift = hueShift;
                    renderTile.backgroundColorVariant = colorVariant;
                }
            }

            if (previewTile.liqId != EMPTY_LIQUID_ID) {
                renderTile.liquidId = previewTile.liqId;
                renderTile.liquidLevel = 255;
            }
        }
    }

    services().logMap.set("client_render_particle_count", renderData.particles.size());

    renderData.skyRenderData = worldState_.sky->render_data(interpolation);

    auto biomeResult = main_environment_biome_();
    if (!biomeResult)
        return std::unexpected(std::move(biomeResult.error()));
    auto const& environmentBiome = *biomeResult;

    if (environmentBiome)
        set_parallax(environmentBiome->parallax);

    auto weatherDomain = current_weather_domain_();
    if (!weatherDomain)
        return std::unexpected(std::move(weatherDomain.error()));
    auto weatherAsset =
        weatherDomain->get() == weatherDomain_ ? weather_->weather_parallax() : std::nullopt;
    if (auto updated = presentation_.update_weather_parallax(root(), **assets, worldState_,
                                                             weatherAsset, environmentBiome);
        !updated)
        return updated;
    if (auto sampled = presentation_.sample_parallax(content, *weather_, renderData); !sampled)
        return sampled;

    auto overlayToDrawable =
        [&acquireMetadata, &imageMetadata](
            WorldStructure::Overlay const& overlay) -> std::expected<Drawable, StarException> {
        if (auto loaded = acquireMetadata(); !loaded)
            return std::unexpected(std::move(loaded.error()));
        auto overlayImage = Drawable::make_image(*imageMetadata, overlay.image, 1.0f / TILE_PIXELS,
                                                 false, overlay.min);
        if (!overlayImage)
            return overlayImage;
        Drawable drawable = (std::move(*overlayImage));
        drawable.fullbright = overlay.fullbright;
        return drawable;
    };

    for (auto const& overlay : centralStructure_.background_overlays()) {
        auto drawable = overlayToDrawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        renderData.backgroundOverlays.push_back(std::move(*drawable));
    }
    for (auto const& overlay : centralStructure_.foreground_overlays()) {
        auto drawable = overlayToDrawable(overlay);
        if (!drawable) {
            return std::unexpected(std::move(drawable.error()));
        }
        renderData.foregroundOverlays.push_back(std::move(*drawable));
    }

    renderData.dimLevel = presentation_.worldDimLevel;
    renderData.dimColor = presentation_.worldDimColor;
    return {};
}

bool WorldClient::full_bright() const {
    return presentation_.fullBright;
}

void WorldClient::set_full_bright(bool fullBright) {
    if (presentation_.fullBright != fullBright) {
        presentation_.fullBright = fullBright;
        presentation_.lighting.reset();
    }
}

bool WorldClient::async_lighting() const {
    return presentation_.asyncLighting;
}

void WorldClient::set_async_lighting(bool asyncLighting) {
    if (presentation_.asyncLighting != asyncLighting) {
        presentation_.asyncLighting = asyncLighting;
        presentation_.lighting.reset();
    }
}

void WorldClient::WorldPresentation::refresh_lighting(std::uint64_t publication) {
    // Propagation uses only gathered values. Retire both completed work and
    // any in-flight publication before accepting a map for different content.
    if (publication != lightingContentPublication_) {
        lighting.reset();
        lightingContentPublication_ = publication;
    }
}

std::expected<bool, StarException>
WorldClient::wait_for_lighting(std::optional<std::reference_wrapper<WorldRenderData>> renderData) {
    presentation_.refresh_lighting(services().content.publication());
    return presentation_.lighting.take(renderData);
}

void submit_client_lighting_sources(CellularLightingCalculator& calculator,
                                    WorldGeometry const& geometry,
                                    std::span<LightSource const> lights, bool newLighting) {
    RectI calcRegion = calculator.calculation_region();
    int regionMinX = calcRegion.x_min();
    int regionMinY = calcRegion.y_min();

    for (auto const& light : lights) {
        auto finite = classify_finite(light.position[0], light.position[1]);
        if (!finite[0] || !finite[1])
            continue;  // Skip non-finite coordinates

        double floorX = std::floor(light.position[0]);
        if (floorX < std::numeric_limits<int>::min() || floorX > std::numeric_limits<int>::max())
            continue;  // Skip out-of-range coordinates

        double localX =
            geometry.pdiff(static_cast<int>(floorX), regionMinX) + (light.position[0] - floorX);
        double localY = light.position[1] - static_cast<double>(regionMinY);
        Vec2F localPosition{static_cast<float>(localX), static_cast<float>(localY)};

        bool hybrid = light.type == LightType::PointAsSpread;
        if (light.type == LightType::Spread || (hybrid && !newLighting)) {
            calculator.add_spread_light_local(localPosition, light.color);
            continue;
        }
        if (hybrid)
            calculator.add_spread_light_local(localPosition, light.color * 0.85f);
        calculator.add_point_light_local(localPosition, light.color, light.pointBeam,
                                         light.beamAngle, light.beamAmbience, hybrid);
    }
}

std::expected<void, StarException>
gather_client_lighting_tiles(CellularLightingCalculator& calculator,
                             ClientTileSectorArray const& tiles, WorkerPool& workers,
                             MaterialDatabase const& materials, LiquidsDatabase const& liquids,
                             Vec3F const& environmentLight, float undergroundLevel) {
    // Each column is guaranteed to be no larger than the sector size.
    auto gatherColumn =
        [&](Vec2I const& pos,
            std::span<ClientTile const> column) -> std::expected<void, StarException> {
        std::size_t baseIndex = calculator.base_index_for(pos);
        for (std::size_t y = 0; y < column.size(); ++y) {
            auto& tile = column[y];
            Vec3F light;
            if (tile.foreground != EMPTY_MATERIAL_ID || tile.foregroundMod != NO_MOD_ID)
                light += materials.radiant_light(tile.foreground, tile.foregroundMod);
            if (tile.liquid.liquid != EMPTY_LIQUID_ID && tile.liquid.level != 0.0f)
                light += liquids.radiant_light(tile.liquid);
            if (tile.foregroundLightTransparent) {
                if (tile.background != EMPTY_MATERIAL_ID || tile.backgroundMod != NO_MOD_ID)
                    light += materials.radiant_light(tile.background, tile.backgroundMod);
                if (tile.backgroundLightTransparent &&
                    static_cast<float>(pos[1] + static_cast<int>(y)) > undergroundLevel)
                    light += environmentLight;
            }
            calculator.set_cell_index(baseIndex + y, light, !tile.foregroundLightTransparent);
        }
        return {};
    };

    RectI region = calculator.calculation_region();
    int worldHeight = static_cast<int>(tiles.size()[1]);
    int gatheredRows =
        std::clamp(region.y_max(), 0, worldHeight) - std::clamp(region.y_min(), 0, worldHeight);
    // Real-asset gather measurements put small clipped regions below the useful
    // parallel grain. Keep the larger/interior cases on their existing workers.
    constexpr std::int64_t CALLER_GATHER_CELL_LIMIT = std::int64_t{12} * 1024;
    bool useCaller =
        static_cast<std::int64_t>(region.width()) * gatheredRows <= CALLER_GATHER_CELL_LIMIT;
    constexpr auto MODE = ClientTileSectorArray::WrapMode::Repeat;
    if (useCaller)
        return tiles.tile_each_columns(region, gatherColumn, MODE);
    return tiles.tile_each_columns_parallel(workers, region, gatherColumn, MODE);
}

namespace {
using LightingClock = std::chrono::steady_clock;

void log_lighting_time(LogMap& log, String const& key, LightingClock::duration elapsed) {
    log.set_value(key, String(Star::format("{:05d}\u00b5s",
                                           std::chrono::round<std::chrono::microseconds>(elapsed)
                                               .count())));
}

void collect_surface_lights(WorldRenderData& frame, RectI const& visible,
                            std::span<LightSource const> lights, bool monochrome, bool newLighting,
                            LightParameters const& parameters) {
    // Bound both the ray length and number of sources independently of the
    // number of lamps, held items and emissive particles in the world.
    constexpr float MAX_REACH = 12.0f;
    Vec2F const halfSize = Vec2F(visible.size()) / 2.0f;
    Vec2F const center = Vec2F(visible.min()) + halfSize;
    std::array<float, std::tuple_size_v<decltype(frame.surfaceLightEmitters)>> scores;
    auto& count = frame.surfaceLightEmitterCount;
    for (auto const& light : lights) {
        if (!std::ranges::all_of(classify_finite(light.position.x(), light.position.y(),
                                                 light.color[0], light.color[1], light.color[2],
                                                 light.pointBeam),
                                 std::identity{}))
            continue;
        bool const spread = light.type != LightType::Point;
        auto const& source = parameters.source(spread);
        float const rawPeak = light.color.max();
        float const peak = std::min(rawPeak, source.maxValue.value_or(rawPeak));
        if (peak <= 0.0f)
            continue;

        float const range =
            std::min(MAX_REACH, source.air * (source.maxValue ? peak : std::min(peak, 1.0f)));
        if (range <= 0.0f)
            continue;
        // Distance to the view, not its center: a light near the outer edge
        // may be visible and a source across the wrap seam is a nearby light.
        auto const delta = frame.geometry.diff(light.position, center);
        Vec2F const separation(std::max(0.0f, std::abs(delta.x()) - halfSize.x()),
                               std::max(0.0f, std::abs(delta.y()) - halfSize.y()));
        float const distanceSquared = separation * separation;
        if (distanceSquared >= range * range)
            continue;
        float const score = peak * (1.0f - distanceSquared / (range * range));
        std::size_t slot = count;
        if (count == scores.size()) {
            slot = static_cast<std::size_t>(std::ranges::min_element(scores) - scores.begin());
            if (score <= scores[slot])
                continue;
        }

        bool const beamed =
            light.pointBeam > 0.0f && (light.type == LightType::Point ||
                                       (light.type == LightType::PointAsSpread && newLighting));
        if (beamed && (!is_finite(light.beamAngle) || !is_finite(light.beamAmbience)))
            continue;
        // LightSource has no authored emitter area. Model a small core for
        // point lights and a wider source for spread lights, not a tile box.
        float const radius = spread ? std::clamp(range * 0.10f, 0.35f, 0.85f)
                                    : std::clamp(range * 0.06f, 0.18f, 0.45f);
        Vec3F color = monochrome ? Vec3F::filled(peak) : vmax(light.color, Vec3F{});
        if (!monochrome)
            ColoredLightTraits::limit(color, rawPeak, peak);
        frame.surfaceLightEmitters[slot] =
            {.position = light.position,
             .color = color,
             .range = range,
             .radius = radius,
             .beamDirection = beamed ? Vec2F(1.0f, 0.0f).rotate(light.beamAngle) : Vec2F{},
             .pointBeam = beamed ? light.pointBeam : 0.0f,
             .beamAmbience = beamed ? std::clamp(light.beamAmbience, 0.0f, 1.0f) : 0.0f};
        scores[slot] = score;
        if (slot == count)
            ++count;
    }
}
}  // namespace

std::expected<void, StarException> WorldClient::WorldPresentation::gather_tiles_(
    WorldServices const& services, ContentSnapshot const& content, ClientScene const& scene) {
    auto const start = LightingClock::now();
    Vec3F environmentLight = scene.sky->environment_light().to_rgb_f();
    float undergroundLevel = scene.worldTemplate->underground_level();
    auto resources = content.snapshot<LiquidsDatabase, MaterialDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    auto workers = services.execution.workers();
    if (!workers)
        return std::unexpected(std::move(workers.error()));
    if (auto gathered =
            gather_client_lighting_tiles(gatherLighting.calculator, *scene.tiles, workers->get(),
                                         resources->get<MaterialDatabase>().get(),
                                         resources->get<LiquidsDatabase>().get(), environmentLight,
                                         undergroundLevel);
        !gathered)
        return gathered;
    log_lighting_time(services.logMap, "client_render_world_async_light_gather",
                      LightingClock::now() - start);
    return {};
}

std::expected<void, StarException> WorldClient::WorldPresentation::prepare_lighting(
    WorldClient& client, ContentSnapshot const& content, RectI const& window,
    std::optional<std::reference_wrapper<TileDrawer>> tileDrawer, PresentationContext presentation,
    WorldRenderData& renderData) {
    auto const& services = client.services();
    auto const& scene = client.worldState_;
    auto& log = services.logMap;
    ClientRenderCallback lightingCallback(tileDrawer, presentation, timestep);
    lightingCallback.lightSources = std::move(gatherLights_);
    lightingCallback.lightSources.clear();
    lightingCallback.lightPoses.swap(gatherLightPoses_);
    lightingCallback.lightPoses.clear();
    auto gather = [&](EntityHandle handle,
                      std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
        auto sampled = visible_sample(scene.geometry(), scene.entities->registry(), handle, *entity,
                                      presentation);
        if (!sampled)
            return {};
        auto const revision = entity->equipment_revision();
        if (sampled->faults && sampled->faults->lights.blocked(services.logger, revision))
            return {};
        lightingCallback.positionOffset = sampled->offset;
        lightingCallback.sampleContext = sampled->context;
        AssetRenderScope rendering(entity_render_context(*entity));
        auto const lightsBefore = lightingCallback.lightSources.size();
        auto const posesBefore = lightingCallback.lightPoses.size();
        auto rendered = entity->render_light_sources(lightingCallback);
        if (rendered) {
            if (sampled->faults)
                sampled->faults->lights.success();
            return {};
        }
        lightingCallback.lightSources.resize(lightsBefore);
        lightingCallback.lightPoses.resize(posesBefore);
        bool const skip =
            recoverable_content_error<NetworkedAnimatorException, MapException>(rendered.error());
        auto error =
            with_entity_context(std::move(rendered.error()), *entity, "renderLightSources");
        if (!skip)
            return std::unexpected(std::move(error));
        return sampled->fail(client, handle, &VisualFaults::lights, revision, error);
    };
    auto lights = scene.entities->for_each_checked(std::ref(gather), EntityMap::Capability::Lights);
    if (lights) {
        // Particle lights are spread lights in sampled order, after all entity lights.
        for (auto const& particle : renderData.particles)
            if (particle.light != Color::PALETTE_CLEAR)
                lightingCallback.lightSources.push_back(
                    {.position = particle.position, .color = particle.light.to_rgb_f()});
    }
    gatherLights_.swap(lightingCallback.lightSources);
    gatherLightPoses_.swap(lightingCallback.lightPoses);
    if (!lights)
        return lights;

    // Pad by one tile so lights spread correctly across the frame's edges.
    auto const lightRange = window.padded(1);
    auto const prepStart = LightingClock::now();
    auto configuration = client.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto settings = (*configuration)->current_configuration();
    auto mode = settings.get("newLighting", Json{}).and_then([](Json const& value) {
        return value.opt<bool>();
    });
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    bool newLighting = mode->value_or(true);
    auto monochrome = settings.get("monochromeLighting", Json{}).and_then(&Json::as<bool>);
    if (!monochrome)
        return std::unexpected(std::move(monochrome.error()));
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto rawConfig = (*assets)->json("/lighting.config:lighting");
    if (!rawConfig)
        return std::unexpected(std::move(rawConfig.error()));

    auto& calculator = gatherLighting.calculator;
    if (auto begun = calculator.begin(lightRange, *monochrome, *rawConfig, newLighting); !begun)
        return begun;
    if (!gatherLights_.empty()) {
        auto water = settings.get<bool>("waterEffects", false);
        if (!water)
            return std::unexpected(std::move(water.error()));
        auto enhanced = settings.get<bool>("enhancedLighting", false);
        if (!enhanced)
            return std::unexpected(std::move(enhanced.error()));
        bool collect = *water;
        if (*enhanced && !collect) {
            auto shadows = settings.get<bool>("terrainShadows", true);
            if (!shadows)
                return std::unexpected(std::move(shadows.error()));
            auto bounce = settings.get<bool>("terrainBounce", true);
            if (!bounce)
                return std::unexpected(std::move(bounce.error()));
            collect = *shadows || *bounce;
        }
        if (collect)
            collect_surface_lights(renderData, lightRange, gatherLights_, *monochrome, newLighting,
                                   calculator.parameters());
    }
    if (auto gathered = gather_tiles_(services, content, scene); !gathered)
        return gathered;

    submit_client_lighting_sources(calculator, scene.geometry(), gatherLights_, newLighting);
    gatherLighting.minPosition = lightRange.min();
    // Only discrete changes (including losing the last held light) fence the
    // asynchronous map. Multiple displays of one pose share the same revision.
    if (gatherLightPoses_ != lightPoses_) {
        lightPoses_.swap(gatherLightPoses_);
        ++lightPoseRevision_;
    }
    gatherLighting.pose = lightPoseRevision_;
    log_lighting_time(log, "client_render_world_async_light_prep",
                      LightingClock::now() - prepStart);
    return lighting.submit(gatherLighting, asyncLighting, log);
}

std::expected<void, StarException>
WorldClient::LightingPipeline::submit(LightingFrame& frame, bool asynchronous, LogMap& log) {
    if (!asynchronous) {
        // A mode change retires publication immediately, but the previous
        // generation may still be using the output and propagation cache.
        if (auto stopped = stop(); !stopped)
            return stopped;
        return calculate_(frame, log, {});
    }

    if (!worker_) {
        // An unstarted or joined worker cannot be reading the stop predicate.
        stopping_ = false;
        auto started = Thread::invoke("WorldClient::lightingMain",
                                      [&pipeline = *this, &log] { return pipeline.run_(log); });
        if (!started)
            return std::unexpected(std::move(started.error()));
        worker_ = std::move(*started);
    }

    auto const waitStart = LightingClock::now();
    std::unique_lock lock(mutex_);
    auto const waitEnd = LightingClock::now();
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    // Replacements inherit the pose fence even if the first frame was never claimed.
    requestedPose_ = frame.pose;
    std::swap(frame, pending_);
    pendingReady_ = true;
    lock.unlock();
    ready_.notify_one();
    log_lighting_time(log, "client_render_world_async_light_prep_wait", waitEnd - waitStart);
    return {};
}

void WorldClient::LightingPipeline::validate_display(WorldRenderData& renderData) const {
    // Generation changes and display consumption are both owner operations.
    if (renderData.lightMapRevision && renderData.lightMapRevision->generation != generation_) {
        renderData.lightMapRevision.reset();
        renderData.lightPreviews.clear();
    }
}

std::expected<bool, StarException> WorldClient::LightingPipeline::take(
    std::optional<std::reference_wrapper<WorldRenderData>> renderData) {
    std::unique_lock lock(mutex_);
    if (renderData) {
        validate_display(renderData->get());
        // A missing revision would draw the entire terrain unlit. Only the owner
        // can submit, reset or stop; the worker may still be finishing a retired job.
        if (!renderData->get().lightMapRevision || completedPose_ != requestedPose_) {
            published_.wait(lock, [&] {
                return (completed_.ready && completedPose_ == requestedPose_) || error_ ||
                       (!pendingReady_ && calculatingGeneration_ != generation_);
            });
        }
    }
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    if (!renderData)
        return false;
    auto& display = renderData->get();
    if (!completed_.take(display.lightMap, display.lightMinPosition))
        return false;
    display.lightMapRevision = LightmapRevision{generation_, ++publication_};
    return true;
}

void WorldClient::LightingPipeline::reset() {
    // An identity shared across clients as well as across worlds of one client.
    static std::atomic<std::uint64_t> nextGeneration{1};
    std::lock_guard lock(mutex_);
    generation_ = nextGeneration.fetch_add(1, std::memory_order_relaxed);
    publication_ = 0;
    pendingReady_ = false;
    requestedPose_ = completedPose_ = 0;
    completed_.reset();
    error_.reset();
}

std::expected<void, StarException> WorldClient::LightingPipeline::stop() {
    if (!worker_)
        return {};
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        pendingReady_ = false;
    }
    ready_.notify_one();
    if (auto stopped = worker_.finish(); !stopped)
        return stopped;
    worker_ = {};
    if (auto error = std::exchange(error_, {}))
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException>
WorldClient::LightingPipeline::calculate_(LightingFrame& frame, LogMap& log,
                                          std::optional<std::uint64_t> generation) {
    auto const start = LightingClock::now();
    // Only the consumer touches this cache. Never read the owner's generation
    // outside the lock on the worker; a reset may race a retired calculation.
    auto const current = generation ? *generation : generation_;
    if (current != cacheGeneration_) {
        cache_ = {};
        cacheGeneration_ = current;
    }
    auto calculated = frame.calculator.calculate(output_, cache_, batches_);
    if (!calculated)
        return std::unexpected(std::move(calculated.error()));
    auto const propagationEnd = LightingClock::now();

    std::unique_lock lock(mutex_);
    auto const publicationStart = LightingClock::now();
    if (generation && (*generation != generation_ || stopping_))
        return {};
    if (!generation)
        requestedPose_ = frame.pose;
    completedPose_ = frame.pose;
    completed_.publish(output_, frame.minPosition);
    lock.unlock();
    auto const publicationEnd = LightingClock::now();
    log_lighting_time(log, "client_render_world_async_light_propagation", propagationEnd - start);
    log_lighting_time(log, "client_render_world_async_light_publication_wait",
                      publicationStart - propagationEnd);
    log_lighting_time(log, "client_render_world_async_light_publication",
                      publicationEnd - publicationStart);
    return {};
}

std::expected<void, StarException> WorldClient::LightingPipeline::run_(LogMap& log) {
    LightingFrame frame;
    std::unique_lock lock(mutex_);
    while (true) {
        ready_.wait(lock, [&] { return pendingReady_ || stopping_; });
        if (stopping_)
            return {};

        auto const generation = generation_;
        calculatingGeneration_ = generation;
        std::swap(frame, pending_);
        pendingReady_ = false;
        lock.unlock();

        auto const start = LightingClock::now();
        auto calculated = calculate_(frame, log, generation);
        if (calculated)
            log_lighting_time(log, "client_render_world_async_light_calc",
                              LightingClock::now() - start);
        lock.lock();
        calculatingGeneration_.reset();
        if (!calculated && generation == generation_ && !error_)
            error_.emplace(std::move(calculated.error()));
        published_.notify_one();
    }
}

void WorldClient::ClientRenderCallback::clear() {
    lightSources.clear();
    lightPoses.clear();
    particles.clear();
    audios.clear();
    previewTiles.clear();
    overheadBars.clear();
}

// Submission knows the final layer, including script and vehicle overrides.
// Stamp the outgoing copy, never the shared sprite or the entity's cache.
static AssetRenderContext submitted_render_context(EntityRenderLayer layer) {
    auto context = AssetRenderScope::current();
    if (context.layer != layer) {
        context.layer = layer;
        context.layerName = render_layer_group(layer);
    }
    return context;
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_drawable(Drawable drawable, EntityRenderLayer renderLayer) {
    if (!drawableTarget)
        return {};
    if (positionOffset != Vec2F())
        drawable.translate(positionOffset);
    if (drawable.is_image())
        drawable.image_part().image.render.submit(submitted_render_context(renderLayer));
    drawableTarget->get().append(renderLayer, std::move(drawable));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_drawables(List<Drawable> drawables,
                                                 EntityRenderLayer renderLayer, Vec2F translate) {
    if (!drawableTarget || drawables.empty())
        return {};

    bool const hasTranslation = translate != Vec2F();
    bool const hasPositionOffset = positionOffset != Vec2F();
    auto context = submitted_render_context(renderLayer);
    for (auto& drawable : drawables) {
        if (drawable.is_image())
            drawable.image_part().image.render.submit(context);
        if (hasTranslation)
            drawable.translate(translate);
        if (hasPositionOffset)
            drawable.translate(positionOffset);
    }
    drawableTarget->get().append_range(renderLayer, std::move(drawables));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_light_source(LightSource lightSource) {
    if (positionOffset != Vec2F())
        lightSource.translate(positionOffset);
    lightSources.push_back(lightSource);
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_particle(Particle&& particle) {
    if (particle.type == Particle::Type::Textured || particle.type == Particle::Type::Animated ||
        particle.destructionAction == Particle::DestructionAction::Image) {
        auto layer = particle.layer == Particle::Layer::Front  ? RENDER_LAYER_FRONT_PARTICLE
                     : particle.layer == Particle::Layer::Back ? RENDER_LAYER_BACK_PARTICLE
                                                               : RENDER_LAYER_MIDDLE_PARTICLE;
        auto context = submitted_render_context(layer);
        particle.image.render.submit(context);
        if (particle.destructionAction == Particle::DestructionAction::Image)
            particle.destructionImage.render.submit(context);
    }
    particles.push_back(std::move(particle));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_audio(std::shared_ptr<AudioInstance> audio) {
    audios.push_back(std::move(audio));
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_tile_preview(PreviewTile preview) {
    previewTiles.push_back(preview);
    return {};
}

std::expected<void, StarException>
WorldClient::ClientRenderCallback::add_overhead_bar(OverheadBar bar) {
    if (positionOffset != Vec2F())
        bar.entityPosition += positionOffset;
    overheadBars.push_back(std::move(bar));
    return {};
}

}  // namespace Star
