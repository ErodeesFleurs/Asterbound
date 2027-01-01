import star.algorithm;
import star.memory;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.poly;
import star.list;
import star.bi_map;
import star.data_stream;
import star.casting;
import star.vector;
import star.game_types;
import star.message_types;
import star.liquid_types;
import star.material_types;
import star.strong_typedef;
import star.rpc_promise;
import star.logging;
import star.data_stream_extra;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.ordered_map;
import star.lua;
import star.color;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;
import star.lru_cache;
import star.time;
import star.random;
import star.ttl_cache;
import star.audio;
import star.map;
import star.set;
import star.string;
import star.a_star;
import star.periodic_function;

import star.collision_block;
import star.item_descriptor;
import star.physics_entity;
import star.mobile_entity;
import star.scripted_entity;
import star.status_effect_entity;
import star.movement_controller;
import star.motion_storage;
import star.performance;
import star.animation;
import star.particle;
import star.lua_components;
import star.effect_emitter;
import star.event_isolation;
import star.projectile;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.world_services;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.entity_rendering;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.animated_part_set;
import star.animation_timing;
import star.networked_animator;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.aggressive_entity;
import star.chat_action;
import star.chatty_entity;
import star.lua_animation_component;
import star.lua_actor_movement_component;
import star.actor_entity;
import star.monster_database;
import star.monster;
import star.item_drop;
import star.stored_functions;

import star.liquids_database;
import star.projectile_database;
import star.config_lua_bindings;
import star.entity_lua_bindings;
import star.movement_controller_lua_bindings;
import star.particle_database;
import star.material_database;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.line;
import star.math_common;
namespace Star {

Projectile::Projectile(ConstructionKey, Root& root, std::shared_ptr<ProjectileConfig const> config)
    : Entity(root),
      config_(std::move(config)),
      hasEmitters_(!config_->emitters.empty()),
      orientationLocked_(config_->orientationLocked) {
    disable_self_damage_notifications();
}

std::expected<std::shared_ptr<Projectile>, StarException>
Projectile::create(Root& root, std::shared_ptr<ProjectileConfig const> const& config,
                   Json const& parameters) {
    auto entity = std::make_shared<Projectile>(ConstructionKey{}, root, config);
    entity->parameters_ = parameters;
    if (auto result = entity->setup_(); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<std::shared_ptr<Projectile>, StarException>
Projectile::create(Root& root, std::shared_ptr<ProjectileConfig const> const& config,
                   DataStream& data, NetCompatibilityRules) {
    auto parameters = data.read<Json>();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto entity = create(root, config, *parameters);
    if (!entity)
        return entity;
    auto source = data.read_vlq_i();
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto trackSource = data.read<bool>();
    if (!trackSource)
        return std::unexpected(std::move(trackSource.error()));
    (*entity)->set_source_entity(*source, *trackSource);
    if (auto result = data.read((*entity)->initialSpeed_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = data.read((*entity)->flight_.get().multiplier); !result)
        return std::unexpected(std::move(result.error()));
    auto team = data.read<EntityDamageTeam>();
    if (!team)
        return std::unexpected(std::move(team.error()));
    (*entity)->set_damage_team(*team);
    return entity;
}

std::expected<ByteArray, StarException> Projectile::net_store(NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);

    if (auto result = ds.write(config_->typeName); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(parameters_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(sourceEntity_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(trackSourceEntity_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(initialSpeed_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(flight_.get().multiplier); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(get_team()); !result)
        return std::unexpected(std::move(result.error()));
    return ds.take_data();
}

EntityType Projectile::entity_type() const {
    return EntityType::Projectile;
}

std::string_view Projectile::trace_name() const noexcept {
    return config_->typeName.utf8();
}

void Projectile::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = config_->typeName.utf8();
    add_entity_asset(detail, config_->origin);
    if (sourceEntity_ != NULL_ENTITY_ID)
        detail.fields.emplace_back("Source entity ID", std::to_string(sourceEntity_));
}

std::expected<Json, StarException> Projectile::config_value(String const& name,
                                                            Json const& def) const {
    auto fallback = config_->config.query(name, def);
    if (!fallback)
        return fallback;
    return parameters_.query(name, *fallback);
}

namespace {

std::expected<std::shared_ptr<AudioInstance>, StarException>
projectile_audio(Assets const& assets, String const& path,
                 std::shared_ptr<AssetOrigin const> origin) {
    AssetReferenceScope reference(std::move(origin));
    auto clip = assets.audio(path);
    if (!clip)
        return std::unexpected(std::move(clip.error()));
    return AudioInstance::create(**clip);
}

}  // namespace

std::expected<void, StarException> Projectile::init(World& world, EntityId entityId,
                                                    EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return initialized;
    spawnerTrace_ = spawn_trace();
    pendingCollisions_ = 0;
    collisionProgress_.reset();
    destroyProgress_.reset();
    periodicRetry_.reset();
    flight_.get().phase = DestroyPhase::Live;
    flight_.get().invalidate_effects();
    presentation_.reset();
    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});

    auto lifetime = parameters_.get<float>("timeToLive", config_->timeToLive);
    if (!lifetime)
        return std::unexpected(std::move(lifetime.error()));
    set_lifetime_(*lifetime);
    resolve_source_(true);

    periodicActions_.clear();
    auto hasPeriodicActions = parameters_.contains("periodicActions");
    if (!hasPeriodicActions)
        return std::unexpected(std::move(hasPeriodicActions.error()));
    periodicActionsFromConfig_ = !*hasPeriodicActions;
    if (!periodicActionsFromConfig_) {
        auto actionList = parameters_.get<JsonArray>("periodicActions", {});
        if (!actionList)
            return std::unexpected(std::move(actionList.error()));
        for (auto const& c : std::move(*actionList)) {
            auto interval = c.get<float>("time");
            if (!interval)
                return std::unexpected(std::move(interval.error()));
            auto repeatResult = c.get<bool>("repeat", true);
            if (!repeatResult)
                return std::unexpected(std::move(repeatResult.error()));
            periodicActions_.push_back(std::make_tuple(GameTimer(*interval), *repeatResult, c));
        }
    } else {
        for (auto const& [time, repeat, action] : config_->periodicActions)
            periodicActions_.push_back(std::make_tuple(GameTimer(time), repeat, action));
    }

    if (is_master()) {
        auto scriptsJson = parameters_.get("scripts", Json());
        if (!scriptsJson)
            return std::unexpected(std::move(scriptsJson.error()));
        auto overrides = scriptsJson->opt<StringList>();
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        if (*overrides ? !(**overrides).empty() : !config_->scripts.empty()) {
            if (!scriptComponent_)
                scriptComponent_ = std::make_unique<LuaEntityScript>(root());
            if (auto result = scriptComponent_->set_scripts(
                    *overrides ? std::move(**overrides) : StringList(config_->scripts));
                !result)
                return result;
            auto delta = config_->config.get<std::uint64_t>("scriptDelta", 1)
                             .and_then([&](std::uint64_t fallback) {
                                 return parameters_.get<std::uint64_t>("scriptDelta", fallback);
                             });
            if (!delta)
                return std::unexpected(std::move(delta.error()));
            scriptComponent_->set_update_delta(*delta);

            auto bind = [&](String group, std::expected<LuaCallbacks, StarException> callbacks)
                -> std::expected<void, StarException> {
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                return scriptComponent_->add_callbacks(std::move(group), std::move(*callbacks));
            };
            if (auto result = bind("projectile", make_projectile_callbacks_()); !result)
                return result;
            if (auto result = bind("config", lua_bindings::make_config_callbacks(
                                                 [this](String const& name, Json const& fallback) {
                                                     return config_value(name, fallback);
                                                 }));
                !result)
                return result;
            if (auto result = bind("entity", lua_bindings::make_entity_callbacks(*this)); !result)
                return result;
            if (auto result = bind("mcontroller", lua_bindings::make_movement_controller_callbacks(
                                                      *movementController_));
                !result)
                return result;
            OperationScope scope(*this);
            if (auto result = recover_lua_script_error(scriptComponent_->init(world, *this));
                !result)
                return result;
        }
    }
    flight_.get().travel = Line2F(position(), position());

    auto velocitySetting = parameters_.get("referenceVelocity", Json());
    if (!velocitySetting)
        return std::unexpected(std::move(velocitySetting.error()));
    auto referenceVelocity = std::move(*velocitySetting);
    if (!referenceVelocity.is_null()) {
        auto velocity = referenceVelocity.as<Vec2F>();
        if (!velocity)
            return std::unexpected(std::move(velocity.error()));
        set_reference_velocity(*velocity);
    }

    auto const& audioFile = persistentAudioFile_ ? *persistentAudioFile_ : config_->persistentAudio;
    if (world.is_client() && !audioFile.empty()) {
        auto assets = root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto audio =
            projectile_audio(**assets, audioFile, persistentAudioFile_ ? nullptr : config_->origin);
        if (!audio)
            return recover_event_error(root().logger(), "Starting projectile persistent audio",
                                       std::move(audio.error()));
        auto& state = presentation_state_();
        state.audio = std::move(*audio);
        state.audio->set_loops(-1);
        state.audio->set_position(position());
        state.pending.push_back(state.audio);
    }
    return {};
}

std::expected<void, StarException> Projectile::uninit() {
    if (presentation_ && presentation_->audio)
        presentation_->audio->stop();
    movementController_->uninit();
    if (is_master() && scriptComponent_ && !scriptComponent_->scripts().empty()) {
        OperationScope scope(*this);
        if (auto result = recover_lua_script_error(scriptComponent_->uninit()); !result)
            return result;
        for (std::string_view group : {"projectile", "config", "entity", "mcontroller"}) {
            if (auto result = scriptComponent_->remove_callbacks(String(group)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return Entity::uninit();
}

std::expected<String, StarException> Projectile::name() const {
    return config_->typeName;
}

std::expected<String, StarException> Projectile::description() const {
    return config_->description;
}

Vec2F Projectile::position() const {
    return movementController_->position();
}

RectF Projectile::meta_bound_box() const {
    return config_->boundBox;
}

Vec2F Projectile::velocity() const {
    return movementController_->velocity();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Projectile::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Projectile::snapshot_net_state(NetCompatibilityRules rules) const {
    return netGroup_.snapshot_net_state(rules);
}

std::expected<void, StarException> Projectile::read_net_state(ByteArray const& data,
                                                              float interpolationTime,
                                                              NetCompatibilityRules rules) {
    flight_.get().invalidate_effects();
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> Projectile::enable_interpolation(float extrapolationHint) {
    flight_.get().invalidate_effects();
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> Projectile::disable_interpolation() {
    flight_.get().invalidate_effects();
    return netGroup_.disable_net_interpolation();
}

std::expected<bool, StarException> Projectile::should_destroy() const {
    if (flight_.get().phase != DestroyPhase::Live)
        return true;
    if (scriptComponent_) {
        OperationScope scope(*this);
        auto decision = recover_lua_script_error(scriptComponent_->invoke<bool>("shouldDestroy"));
        if (!decision)
            return std::unexpected(std::move(decision.error()));
        if (*decision)
            return **decision;
    }
    return flight_.lifetime() <= 0.0f;
}

std::expected<void, StarException>
Projectile::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    OperationScope scope(*this);
    // Reacquire after every action: spawning a child can grow or repack the pool.
    if (flight_.get().phase == DestroyPhase::Live)
        flight_.get().phase = DestroyPhase::Collisions;
    auto drainPrefix =
        [&](std::expected<void, StarException> failed) -> std::expected<void, StarException> {
        if (renderCallback) {
            auto collected = collect_pending_render_events_(renderCallback->get());
            if (!collected)
                return std::unexpected(
                    failed.error()
                        .with_related(collected.error(),
                                      "Also failed collecting projectile presentation events"));
        }
        return failed;
    };
    if (flight_.get().phase == DestroyPhase::Collisions) {
        // A fresh collision edge still belongs to the next tick, if the
        // projectile lives. Only resume an already dispatched occurrence here.
        if (auto result = process_pending_collisions_(); !result)
            return drainPrefix(std::move(result));
        flight_.get().phase = DestroyPhase::Reap;
    }
    if (flight_.get().phase == DestroyPhase::Reap) {
        if (auto result =
                process_action_parameter_("actionOnReap", config_->actionOnReap, destroyProgress_);
            !result)
            return drainPrefix(std::move(result));
        auto& state = flight_.get();
        state.phase = state.collided ? DestroyPhase::Hit : DestroyPhase::Timeout;
    }
    auto phase = flight_.get().phase;
    if (phase == DestroyPhase::Hit || phase == DestroyPhase::Timeout) {
        auto result =
            phase == DestroyPhase::Hit
                ? process_action_parameter_("actionOnHit", config_->actionOnHit, destroyProgress_)
                : process_action_parameter_("actionOnTimeout", config_->actionOnTimeout,
                                            destroyProgress_);
        if (!result)
            return drainPrefix(std::move(result));
        flight_.get().phase = DestroyPhase::Render;
    }
    if (flight_.get().phase == DestroyPhase::Render) {
        if (renderCallback) {
            if (auto result = collect_pending_render_events_(renderCallback->get()); !result)
                return result;
        }
        flight_.get().phase = DestroyPhase::Script;
    }
    if (flight_.get().phase == DestroyPhase::Script) {
        // Lua can perform side effects before failing. Do not replay its destroy hook.
        flight_.get().phase = DestroyPhase::Complete;
        if (scriptComponent_) {
            auto result = recover_lua_script_error(scriptComponent_->invoke("destroy"));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

void Projectile::refresh_damage_window_() {
    if (phasedDamage_)
        set_damage_emitter(
            !(config_->intangibleWindup && flight_.get().elapsed < windupDuration_) &&
            !(config_->intangibleWinddown && flight_.lifetime() < winddownDuration_));
}

void Projectile::set_lifetime_(float value) {
    flight_.set_lifetime(value);
    refresh_damage_window_();
}

void Projectile::impact_() {
    flight_.get().collided = true;
    set_lifetime_(0.0f);
}

std::expected<List<DamageSource>, StarException> Projectile::damage_sources() const {
    List<DamageSource> sources;
    if (auto result = append_damage_sources_(sources); !result)
        return std::unexpected(std::move(result.error()));
    return sources;
}

std::expected<void, StarException>
Projectile::append_damage_sources_(List<DamageSource>& sources) const {
    if (!damage_state().emitter)
        return {};

    auto const& state = flight_.get();

    if (!damageParameters_)
        return std::unexpected(damageParameters_.error());
    auto worldResult = world();
    if (!worldResult)
        return std::unexpected(std::move(worldResult.error()));

    auto const& damageParameters = *damageParameters_;
    auto const& effects = damageParameters.combinedStatusEffects.empty()
                              ? config_->statusEffects
                              : damageParameters.combinedStatusEffects;
    float rotation = movementController_->rotation();
    DamageSource::Knockback knockback = damageParameters.knockback;
    if (damageParameters.knockbackDirectional)
        knockback = Vec2F::with_angle(rotation) * damageParameters.knockback;

    auto sourceTeam = get_team();
    float power = state.power * state.multiplier;
    constexpr float MINIMUM_DAMAGE_LINE_DELTA = 0.1f;
    auto geometry = worldResult->get().geometry();
    auto const& travel = state.travel;
    Vec2F positionDelta = geometry.diff(travel.min(), travel.max());
    bool useDamageLine = positionDelta.magnitude_squared() >= square(MINIMUM_DAMAGE_LINE_DELTA);
    bool useDamagePoly = !config_->damagePoly.empty();

    sources.reserve(1 + (useDamageLine && useDamagePoly));
    auto addSource = [&](DamageSource::DamageArea area) {
        sources.emplace_back(damageType_, std::move(area), power, true, sourceEntity_, sourceTeam,
                             damageRepeatGroup_, damageRepeatTimeout_, damageKind_, effects,
                             knockback, rayCheckToSource_);
    };
    if (useDamageLine)
        addSource(Line2F(positionDelta, Vec2F()));

    if (useDamagePoly) {
        PolyF damagePoly = config_->damagePoly;
        if (config_->flippable) {
            auto [angle, side] = get_angle_side(rotation, true);
            if (side == Direction::Left)
                damagePoly.flip_horizontal(0);
            damagePoly.rotate(angle);
        } else {
            damagePoly.rotate(rotation);
        }
        addSource(std::move(damagePoly));
    } else if (!useDamageLine) {
        addSource(PolyF(RectF::with_center(Vec2F(), Vec2F::filled(MINIMUM_DAMAGE_LINE_DELTA))));
    }

    return {};
}

std::expected<void, StarException> Projectile::hit_other(EntityId entity, DamageRequest const&) {
    if (!piercing_)
        return std::unexpected(piercing_.error());
    if (!*piercing_) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto victimEntity = currentWorld->get().entity(entity);
        if (!victimEntity || (victimEntity->get_team().type != TeamType::Passive &&
                              victimEntity->get_team().type != TeamType::Environment)) {
            if (victimEntity) {
                auto hitPolyResult = victimEntity->hit_poly();
                if (!hitPolyResult)
                    return std::unexpected(std::move(hitPolyResult.error()));
                if (auto hitPoly = std::move(*hitPolyResult)) {
                    auto impactWorld = world();
                    if (!impactWorld)
                        return std::unexpected(std::move(impactWorld.error()));
                    auto geometry = impactWorld->get().geometry();
                    Vec2F checkVec = movementController_->velocity().normalized() * 5;
                    Vec2F nearMin = geometry.nearest_to(hitPoly->center(),
                                                        movementController_->position() - checkVec);
                    if (auto intersection =
                            hitPoly->line_intersection(Line2F(nearMin, nearMin + checkVec * 2)))
                        movementController_->set_position(intersection->point);
                }
            }
            movementController_->set_velocity({0, 0});
            impact_();
        }
    }
    if (scriptComponent_) {
        OperationScope scope(*this);
        auto result = recover_lua_script_error(scriptComponent_->invoke("hit", entity));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<bool, StarException> Projectile::tick_native_(float dt) {
    if (flight_.get().phase != DestroyPhase::Live)
        return true;
    if (auto result = tick_master_<true>(dt); !result)
        return std::unexpected(std::move(result.error()));
    if (auto current = world(); !current)
        return std::unexpected(std::move(current.error()));
    return flight_.get().phase != DestroyPhase::Live || flight_.lifetime() <= 0;
}

template <bool native>
std::expected<void, StarException> Projectile::tick_master_(float dt) {
    movementController_->set_timestep(dt);
    flight_.advance_lifetime(dt);
    // Script and movement callbacks can query damage before motion publishes.
    refresh_damage_window_();
    if (hasEmitters_ && (!native || flight_.get().effects != ProjectileRow::Effects::Published))
        effectEmitter_->add_effect_sources("normal", config_->emitters);

    if (referenceVelocity_)
        movementController_->set_velocity(movementController_->velocity() - *referenceVelocity_);

    if constexpr (!native) {
        if (scriptComponent_) {
            OperationScope scope(*this);
            auto result =
                recover_lua_script_error(scriptComponent_->update(scriptComponent_->update_dt(dt)));
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    float acceleration = flight_.get().acceleration;
    if (referenceVelocity_) {
        movementController_->accelerate(movementController_->velocity().normalized() *
                                        acceleration);
        movementController_->set_velocity(movementController_->velocity() + *referenceVelocity_);
    } else {
        movementController_->accelerate_projectile_(acceleration);
    }

    auto advance = [&]<bool trace>() -> std::expected<void, StarException> {
        auto integrate = [&] { return movementController_->tick_master(dt); };
        if constexpr (trace) {
            performance::Span timing(performance::Metric::FlightMotion);
            if (auto result = integrate(); !result)
                return result;
        } else if (auto result = integrate(); !result) {
            return result;
        }
        if constexpr (trace) {
            performance::Span timing(performance::Metric::FlightShared);
            return tick_shared_<native, true>(dt);
        } else {
            return tick_shared_<native>(dt);
        }
    };
    static thread_local std::uint32_t sequence = 0;
    if (performance::ENABLED && sequence++ % 2053 == 0) [[unlikely]] {
        if (auto result = advance.template operator()<true>(); !result)
            return result;
    } else if (auto result = advance.template operator()<false>(); !result) {
        return result;
    }

    if (trackSourceEntity_) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto source = trackedSource_.lock();
        if (source && source == currentWorld->get().entity(sourceEntity_)) {
            auto next = source->position();
            movementController_->translate(
                currentWorld->get().geometry().diff(next, lastEntityPosition_));
            lastEntityPosition_ = next;
        } else {
            trackedSource_.reset();
            trackSourceEntity_ = false;
        }
    }

    return tick_contacts_();
}

std::expected<void, StarException> Projectile::tick_contacts_() {
    if (movementController_->at_world_limit())
        set_lifetime_(0.0f);

    bool colliding = movementController_->is_colliding();
    bool sticking = movementController_->sticking_direction().has_value();
    bool contact = colliding || sticking;
    bool nullContact = contact && movementController_->is_null_colliding();
    if (flight_.get().contact_edge(contact && !nullContact))
        collisionEvent_.trigger();

    if (colliding) {
        if (nullContact) {
            // Don't trigger collision action, just silently die if we collide with a
            // null block.
            set_lifetime_(0.0f);
        } else if (flight_.get().bounces != 0) {
            if (scriptComponent_) {
                OperationScope scope(*this);
                auto result = recover_lua_script_error(scriptComponent_->invoke("bounce"));
                if (!result)
                    return std::unexpected(std::move(result.error()));
            }
            auto& bounces = flight_.get().bounces;
            if (bounces > 0)
                --bounces;
        } else if (!sticking && (!falldown_ || movementController_->on_ground() ||
                                 movementController_->is_collision_stuck())) {
            impact_();
            // Move slightly less than one tile unit in the direction that the projectile
            // has most recently moved to find the collision tile.  This is *not* perfect by any means.
            auto contact = position();
            auto direction = flight_.get().travel.direction();
            collisionTile_ = Vec2I::floor(contact + direction * 0.9f);
            lastNonCollidingTile_ = Vec2I::floor(contact);
            auto currentWorld = world();
            if (!currentWorld)
                return std::unexpected(std::move(currentWorld.error()));
            for (float i = 0; i < 1.51f; i += 0.5f) {
                auto pos = Vec2I::floor(contact + direction * -i);
                if (currentWorld->get().material(pos, TileLayer::Foreground) == EMPTY_MATERIAL_ID) {
                    lastNonCollidingTile_ = pos;
                    break;
                }
            }
        }
    }

    if (hydrophobic_ && !flight_.get().collided) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto tile = Vec2I::floor(position());
        if (currentWorld->get().liquid_level(tile).level > 0.5f) {
            impact_();
            collisionTile_ = tile;
            lastNonCollidingTile_ = tile;
        }
    }
    return {};
}

std::expected<void, StarException> Projectile::update(float dt, std::uint64_t) {
    if (flight_.get().phase != DestroyPhase::Live)
        return {};
    auto const tickEpoch = presentation_epoch();
    auto const initialRotation = movementController_->rotation();
    auto const initialFrame = frame_;
    auto const initialTime = flight_.get().elapsed;
    auto const initialLifetime = flight_.lifetime();

    if (is_master()) {
        if (auto result = tick_master_<false>(dt); !result)
            return result;
    } else {
        movementController_->set_timestep(dt);
        if (auto result = netGroup_.tick_net_interpolation(dt); !result)
            return result;
        if (auto result = movementController_->tick_slave(dt); !result)
            return result;

        set_lifetime_(flight_.lifetime() - dt);

        if (auto result = tick_shared_<false>(dt); !result)
            return result;
    }

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (currentWorld->get().is_client() && root().spatial_logger().observed()) {
        root().spatial_logger().log_poly("world", movementController_->collision_body(),
                                         Color::PALETTE_RED.to_rgba());
    }
    presentationRotation_.advance(tickEpoch, initialRotation, movementController_->rotation());
    previousFrame_ = initialFrame;
    previousAnimationTime_ = initialTime;
    previousTimeToLive_ = initialLifetime;
    return {};
}

std::uint64_t Projectile::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

Projectile::Presentation& Projectile::presentation_state_() {
    if (!presentation_)
        presentation_ = std::make_unique<Presentation>();
    return *presentation_;
}

void Projectile::set_startup_hidden(bool hidden) {
    if (hidden) {
        presentation_state_().hidden.emplace();
    } else if (presentation_ && presentation_->hidden) {
        auto& state = *presentation_;
        if (!state.hidden->empty()) {
            state.hidden->append_range(std::move(state.pending));
            state.pending = std::move(*state.hidden);
        }
        state.hidden.reset();
    }
}

std::expected<void, StarException>
Projectile::collect_render_events(RenderCallback& renderCallback) {
    if (auto result = collect_pending_render_events_(renderCallback); !result)
        return result;

    if (presentation_ && presentation_->audio)
        presentation_->audio->set_position(position());

    flight_.get().effects = ProjectileRow::Effects::Collecting;
    return effectEmitter_->collect_render_events(renderCallback);
}

std::expected<void, StarException> Projectile::render(RenderCallback& renderCallback) {
    AssetRenderScope rendering(entity_render_context(*this, config_->renderLayer));
    float alpha = renderCallback.presentation().interpolation();
    float rotation = movementController_->rotation();
    int frame = frame_;
    if (alpha != 1.0f && presentationRotation_.epoch == presentation_epoch()) {
        rotation = presentationRotation_.sample(alpha);
        // Spawn and scripted lifetime changes can leave a stored endpoint
        // different from the frame reconstructed from its clocks.
        if (alpha == 0.0f) {
            frame = previousFrame_;
        } else if (!singleFrame_) {
            auto const& state = flight_.get();
            auto const lifetime = flight_.lifetime();
            if (frame == frame_at_(state.elapsed, lifetime))
                frame = frame_at_(std::lerp(previousAnimationTime_, state.elapsed, alpha),
                                  std::lerp(previousTimeToLive_, lifetime, alpha));
        }
    }

    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable =
        Drawable::make_image(**metadata, drawable_frame_path_(frame), 1.0f / TILE_PIXELS, true, {});
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    if (config_->flippable) {
        auto [angle, side] = get_angle_side(rotation, true);
        if (side == Direction::Left)
            drawable->scale(Vec2F(-1, 1));
        drawable->rotate(angle);
    } else {
        drawable->rotate(rotation);
    }
    drawable->fullbright = config_->fullbright;
    drawable->translate(position());
    return renderCallback.add_drawable(std::move(*drawable), config_->renderLayer);
}

std::expected<void, StarException>
Projectile::render_light_sources(RenderCallback& renderCallback) {
    if (presentation_) {
        if (auto added = renderCallback.add_light_sources(presentation_->lights); !added)
            return added;
    }
    return renderCallback.add_light_source(
        {position(), config_->lightColor.to_rgb_f(), config_->lightType});
}

MessageResponseResult Projectile::receive_message(ConnectionId sendingConnection,
                                                  String const& message, JsonArray const& args) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (!scriptComponent_)
        return {};
    return recover_lua_script_error(
        scriptComponent_->handle_message(message,
                                         sendingConnection == currentWorld->get().connection(),
                                         args));
}

std::expected<std::optional<LuaValue>, StarException>
Projectile::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    if (!scriptComponent_)
        return {};
    return recover_lua_script_error(scriptComponent_->invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Projectile::eval_script(String const& code) {
    if (!scriptComponent_)
        return {};
    return recover_lua_script_error(scriptComponent_->eval(code));
}

void Projectile::set_reference_velocity(std::optional<Vec2F> const& velocity) {
    movementController_->set_velocity(movementController_->velocity() -
                                      referenceVelocity_.value_or(Vec2F{}));
    referenceVelocity_ = velocity;
    movementController_->set_velocity(movementController_->velocity() + velocity.value_or(Vec2F{}));
    effectEmitter_->set_base_velocity(velocity.value_or(Vec2F{}));
}

float Projectile::initial_speed() const {
    return initialSpeed_;
}

void Projectile::set_initial_speed(float speed) {
    initialSpeed_ = speed;
}

void Projectile::set_initial_position(Vec2F const& position) {
    reset_presentation();
    movementController_->set_position(position);
}

void Projectile::set_initial_direction(Vec2F const& direction) {
    movementController_->set_velocity(vnorm(direction) * initialSpeed_ +
                                      referenceVelocity_.value_or(Vec2F{}));
    movementController_->set_rotation(direction.angle());
}

void Projectile::set_initial_velocity(Vec2F const& velocity) {
    movementController_->set_velocity(velocity + referenceVelocity_.value_or(Vec2F{}));
    movementController_->set_rotation(velocity.angle());
}

void Projectile::set_source_entity(EntityId source, bool trackSource) {
    sourceEntity_ = source;
    trackSourceEntity_ = trackSource;
    inheritedSource_ = false;
    set_spawn_trace(spawnerTrace_);
    resolve_source_(false);
}

void Projectile::resolve_source_(bool initializing) {
    trackedSource_.reset();
    if (auto world = maybe_world()) {
        if (auto sourceEntity = world->get().entity(sourceEntity_)) {
            if (!inheritedSource_) {
                // Only a new shot can derive its actor from a live shooter. A child
                // already inherited the generator's origin, even for a server shot.
                if (initializing) {
                    auto const& origin = operation_origin();
                    auto const& shooter = sourceEntity->operation_origin();
                    if (origin.connection() == SERVER_CONNECTION_ID ||
                        (origin.player() == NULL_ENTITY_ID && shooter.player() != NULL_ENTITY_ID &&
                         origin.same_session(shooter)))
                        set_operation_origin(shooter);
                }
                EntityTraceScope spawner(spawnerTrace_);
                EntityTraceScope shooter(*sourceEntity, "shooter");
                set_spawn_trace(capture_entity_trace());
            }
            if (trackSourceEntity_)
                trackedSource_ = sourceEntity;
            lastEntityPosition_ = sourceEntity->position();
            if (!damageTeam_)
                set_damage_team(sourceEntity->get_team());
        } else {
            sourceEntity_ = NULL_ENTITY_ID;
            trackSourceEntity_ = false;
        }
    }
}

float Projectile::power_multiplier() const {
    return flight_.get().multiplier;
}

void Projectile::set_power_multiplier(float powerMultiplier) {
    flight_.get().multiplier = powerMultiplier;
}

void Projectile::set_damage_team(EntityDamageTeam team) {
    Entity::set_team(team);
}

EntityId Projectile::source_entity() const {
    return sourceEntity_;
}

bool Projectile::can_apply_status_effects() const {
    return !config_->persistentStatusEffects.empty();
}

std::expected<List<PersistentStatusEffect>, StarException> Projectile::status_effects() const {
    return config_->persistentStatusEffects;
}

PolyF Projectile::status_effect_area() const {
    return config_->statusEffectArea;
}

std::expected<List<PhysicsForceRegion>, StarException> Projectile::force_regions() const {
    auto const& templates = config_->physicsTemplates->forces;
    List<PhysicsForceRegion> forces;
    Vec2F sourcePosition;
    for (std::size_t i = 0; i < templates.size(); ++i) {
        if (!physicsEnabled_[i].get())
            continue;
        if (forces.empty())
            sourcePosition = position();
        auto& force = forces.emplace_back(templates[i].first);
        std::visit([&](physics_force_region auto& region) { region.translate(sourcePosition); },
                   force);
    }
    return forces;
}

bool Projectile::can_affect_motion() const {
    auto const& physics = *config_->physicsTemplates;
    return !physics.forces.empty() || !physics.collisions.empty();
}

std::size_t Projectile::moving_collision_count() const {
    return config_->physicsTemplates->collisions.size();
}

std::expected<std::optional<PhysicsMovingCollision>, StarException>
Projectile::moving_collision(std::size_t index) const {
    auto const& templates = *config_->physicsTemplates;
    if (index >= templates.collisions.size())
        return std::unexpected(
            MapException::format("Projectile moving collision index {} is out of range", index));
    if (!physicsEnabled_[templates.forces.size() + index].get())
        return {};
    PhysicsMovingCollision collision = templates.collisions[index].first;
    collision.translate(position());
    return collision;
}

MovementController& Projectile::movement_controller() {
    return *movementController_;
}

std::expected<List<Particle>, StarException>
Projectile::spark_block_(Root& rootContext, World& world, Assets const& assets,
                         MaterialDatabase const& materials, Vec2I const& position,
                         Vec2F const& damageSource) {
    auto damageParticleConfig = assets.json("/client.config:blockDamageParticle");
    if (!damageParticleConfig)
        return std::unexpected(std::move(damageParticleConfig.error()));
    auto damageParticle = Particle::create(rootContext, *damageParticleConfig);
    if (!damageParticle)
        return std::unexpected(std::move(damageParticle.error()));
    auto blockDamageParticle = std::move(*damageParticle);
    auto varianceConfig = assets.json("/client.config:blockDamageParticleVariance");
    if (!varianceConfig)
        return std::unexpected(std::move(varianceConfig.error()));
    auto variance = Particle::create(rootContext, *varianceConfig);
    if (!variance)
        return std::unexpected(std::move(variance.error()));
    auto blockDamageVariance = std::move(*variance);

    List<Particle> result;
    for (auto layer : {TileLayer::Background, TileLayer::Foreground}) {
        auto material = world.material(position, layer);
        auto hueShift = world.material_hue_shift(position, layer);
        if (is_real_material(material)) {
            auto particle = blockDamageParticle;
            particle.position += center_of_tile(position);
            particle.velocity = particle.velocity.magnitude() *
                                vnorm(world.geometry().diff(damageSource, particle.position));
            auto color = materials.material_particle_color(material, hueShift);
            if (!color) {
                if (auto skipped =
                        recover_event_error(rootContext.logger(), "Reading projectile spark color",
                                            std::move(color.error()));
                    !skipped)
                    return std::unexpected(std::move(skipped.error()));
                continue;
            }
            particle.color = *color;
            particle.apply_variance(rootContext, blockDamageVariance);

            particle.approach += Vec2F(0.0f, 5.0f);
            particle.velocity += Vec2F(rootContext.random().uniform_float() - 0.5f,
                                       5.0f + rootContext.random().uniform_float());
            particle.velocity += 10.0f * Vec2F(1.0f - 2.0f * rootContext.random().uniform_float(),
                                               1.0f - 2.0f * rootContext.random().uniform_float());
            particle.finalVelocity = 0.5f * (particle.finalVelocity +
                                             Vec2F(rootContext.random().uniform_float() - 0.5f,
                                                   -20.0f + rootContext.random().uniform_float()));
            particle.trail = true;

            result.push_back(std::move(particle));
        }
    }
    return result;
}

int Projectile::frame_at_(float animationTime, float timeToLive) const {
    auto const& config = *config_;
    auto frameCount = config.frameNumber;
    if (singleFrame_)
        return 0;

    auto frameInPhase = [this](float elapsed, unsigned count) {
        return animation_frame_index(elapsed / timePerFrame_, count);
    };

    if (!config.animationLoops)
        return static_cast<int>(frameInPhase(animationTime, frameCount));
    if (animationTime < windupDuration_ && config.windupFrames != 0)
        return static_cast<int>(frameInPhase(animationTime, config.windupFrames));

    if (timeToLive < winddownDuration_) {
        unsigned endOfLoop = config.windupFrames + frameCount;
        // A slave can go past zero before removal. With no winddown it holds the
        // last loop frame rather than entering an empty phase.
        if (timeToLive <= 0.0f)
            return static_cast<int>(endOfLoop + config.winddownFrames - 1);
        return static_cast<int>(
            endOfLoop + frameInPhase(winddownDuration_ - timeToLive, config.winddownFrames));
    }

    float timeWithinCycle = animationTime;
    if (timeWithinCycle >= animationCycle_)
        timeWithinCycle =
            is_finite(animationTime) ? std::fmod(animationTime, animationCycle_) : 0.0f;
    return static_cast<int>(config.windupFrames + frameInPhase(timeWithinCycle, frameCount));
}

AssetPath const& Projectile::drawable_frame_path_(int frame) {
    auto& state = presentation_state_();
    if (state.frame != frame) {
        state.framePath = AssetPath(
            std::string_view(Star::format("{}:{}{}", config_->image, frame, imageSuffix_)));
        state.framePath.directives += imageDirectives_;
        state.framePath.referrer = config_->origin;
        state.frame = frame;
    }
    return state.framePath;
}

bool Projectile::ephemeral() const {
    return true;
}

ClientEntityMode Projectile::client_entity_mode() const {
    return config_->clientEntityMode;
}

bool Projectile::master_only() const {
    return config_->masterOnly;
}

std::expected<void, StarException> Projectile::process_action_(Json const& action) {
    OperationScope scope(*this);
    ActionProgress progress;
    ActionStack active;
    return process_action_(action, progress, active);
}

std::expected<void, StarException> Projectile::process_child_action_(Json const& action,
                                                                     ActionProgress& progress,
                                                                     ActionStack& active) {
    ActionProgress fresh;
    auto result = process_action_(action, progress.child ? *progress.child : fresh, active);
    if (result)
        progress.child.reset();
    else if (!progress.child)
        progress.child = std::make_unique<ActionProgress>(std::move(fresh));
    return result;
}

std::expected<void, StarException> Projectile::process_action_list_(JsonArray const& actions,
                                                                    ActionProgress& progress,
                                                                    ActionStack& active) {
    for (; progress.index < actions.size(); ++progress.index) {
        if (auto result = process_child_action_(actions[progress.index], progress, active); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException>
Projectile::process_action_parameter_(String const& name, JsonArray const& defaults,
                                      std::unique_ptr<ActionProgress>& pending) {
    auto value = parameters_.find(name);
    if (!value)
        return std::unexpected(std::move(value.error()));
    std::shared_ptr<JsonArray const> overrideActions;
    if (*value && !(*value)->get().is_null()) {
        auto actions = (*value)->get().array_ptr();
        if (!actions)
            return std::unexpected(std::move(actions.error()));
        overrideActions = std::move(*actions);
    }
    ActionProgress fresh;
    ActionStack active;
    active.fromConfig = !overrideActions;
    auto result = process_action_list_(overrideActions ? *overrideActions : defaults,
                                       pending ? *pending : fresh, active);
    if (result)
        pending.reset();
    else if (!pending)
        pending = std::make_unique<ActionProgress>(std::move(fresh));
    return result;
}

std::expected<void, StarException> Projectile::process_pending_collisions_() {
    while (pendingCollisions_ != 0) {
        if (auto result = process_action_parameter_("actionOnCollide", config_->actionOnCollide,
                                                    collisionProgress_);
            !result)
            return result;
        --pendingCollisions_;
    }
    return {};
}

namespace {

void queue_projectile_world_action(World& world, float delay, WorldAction action) {
    world.timer(delay,
                [action = std::move(action)](
                    World& world) mutable -> std::expected<void, StarException> {
                    auto result = action(world);
                    if (!result)
                        queue_projectile_world_action(world, 0.0f, std::move(action));
                    return result;
                });
}

}  // namespace

std::expected<void, StarException>
Projectile::process_action_(Json const& action, ActionProgress& progress, ActionStack& active) {
    // Prepared world operations own their inputs and any partial progress.
    if (progress.worldAction) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        return progress.worldAction(currentWorld->get());
    }

    bool isObject = action.is_type(Json::Type::Object);
    Json const empty;
    auto const& parameters = isObject ? action : empty;
    auto commandResult = (isObject ? action.get<String>("action") : action.as<String>())
                             .and_then([](String const& name) { return name.to_lower(); });
    if (!commandResult)
        return std::unexpected(std::move(commandResult.error()));
    auto const& command = *commandResult;

    if (command == "tile")
        return action_tile_(parameters, command, progress);
    if (command == "applysurfacemod")
        return action_apply_surface_mod_(parameters, command, progress);
    if (command == "liquid")
        return action_liquid_(parameters, command, progress);
    if (command == "projectile")
        return action_spawn_projectile_(parameters, progress);
    if (command == "spark")
        return action_spark_(action, command, progress);
    if (command == "particle")
        return action_particle_(action, parameters, command, progress, active);
    if (command == "explosion")
        return action_explosion_(parameters, command, progress);
    if (command == "spawnmonster")
        return action_spawn_monster_(action, parameters, command, progress, active);
    if (command == "item")
        return action_item_(parameters, progress);
    if (command == "sound")
        return action_sound_(action, parameters, command, progress, active);
    if (command == "light")
        return action_light_(action, parameters, command, progress);
    if (command == "option")
        return action_option_(parameters, progress, active);
    if (command == "actions")
        return action_sequence_(parameters, progress, active);
    if (command == "loop")
        return action_loop_(parameters, progress, active);
    if (command == "config")
        return action_config_(parameters, progress, active);
    return std::unexpected(
        StarException(Star::format("Unknown projectile reap command {}", command)));
}

template <std::invocable<World&> Operation>
std::expected<void, StarException> Projectile::run_world_action_(ActionProgress& progress,
                                                                 std::uint64_t delaySteps,
                                                                 Operation operation) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (delaySteps != 0) {
        if (!std::in_range<int>(delaySteps))
            return std::unexpected(
                StarException("Projectile delaySteps exceeds the supported tick range"));
        queue_projectile_world_action(currentWorld->get(), static_cast<float>(delaySteps) / 60.0f,
                                      std::move(operation));
        return {};
    }
    auto result = operation(currentWorld->get());
    if (!result) {
        progress.worldAction = [operation = std::move(operation), trace = capture_entity_trace()](
                                   World& world) mutable -> std::expected<void, StarException> {
            EntityTraceScope resume(trace);
            auto retried = operation(world);
            if (!retried)
                return std::unexpected(with_entity_trace(std::move(retried.error())));
            return {};
        };
        return std::unexpected(with_entity_trace(std::move(result.error())));
    }
    return {};
}

// Resolve a nested action file only when it actually emits media. Never
// leave the referrer active across world callbacks or spawned entities.
std::shared_ptr<AssetOrigin const> Projectile::action_origin_(ActionStack& active) {
    if (active.files.empty())
        return active.fromConfig ? config_->origin : nullptr;
    auto& file = active.files.back();
    if (!file.origin)
        file.origin = file.assets.origin(file.path.basePath);
    return file.origin;
}

// A repeating action can mix gameplay and media, and a sound pool can mix
// good and bad clips. Remember only the failed leaf and its actual selection.
bool Projectile::media_rejected_(Json const& action, ActionProgress const& progress) {
    if (!presentation_ || !presentation_->rejectedMedia)
        return false;
    auto& failed = *presentation_->rejectedMedia;
    if (failed.generation != root().assets_generation()) {
        presentation_->rejectedMedia.reset();
        return false;
    }
    return std::ranges::any_of(failed.entries, [&](auto const& entry) {
        return entry.second == progress.selected && entry.first == action;
    });
}

std::expected<void, StarException> Projectile::reject_media_(Json const& action,
                                                             ActionProgress const& progress,
                                                             String const& command,
                                                             StarException error) {
    if (auto skipped = recover_event_error(root().logger(),
                                           Star::format("Projectile '{}' {} action",
                                                        config_->typeName, command),
                                           std::move(error));
        !skipped)
        return skipped;
    auto& failed = presentation_state_().rejectedMedia;
    if (!failed) {
        failed = std::make_unique<RejectedMedia>();
        failed->generation = root().assets_generation();
    }
    // Lua processAction can supply fresh definitions throughout a projectile's life.
    constexpr std::size_t MAX_REJECTED_MEDIA = 32;
    if (failed->entries.size() == MAX_REJECTED_MEDIA)
        failed->entries.erase(failed->entries.begin());
    failed->entries.emplace_back(action, progress.selected);
    return {};
}

std::expected<void, StarException>
Projectile::inherit_projectile_parameters_(Json const& parameters, Json& projectileParameters) {
    std::optional<JsonObject> parameterUpdates;
    auto setParameter = [&](String key, Json value) -> std::expected<void, StarException> {
        if (!parameterUpdates) {
            auto object = projectileParameters.as<JsonObject>();
            if (!object)
                return std::unexpected(std::move(object.error()));
            parameterUpdates.emplace(std::move(*object));
        }
        (*parameterUpdates)[std::move(key)] = std::move(value);
        return {};
    };
    auto hasDamageTeam = projectileParameters.contains("damageTeam");
    if (!hasDamageTeam)
        return std::unexpected(std::move(hasDamageTeam.error()));
    if (!*hasDamageTeam && damageTeam_) {
        if (auto updated = setParameter("damageTeam", damageTeam_); !updated)
            return updated;
    }
    auto inheritsDamage = parameters.contains("inheritDamageFactor");
    if (!inheritsDamage)
        return std::unexpected(std::move(inheritsDamage.error()));
    if (*inheritsDamage) {
        auto hasPower = projectileParameters.contains("power");
        if (!hasPower)
            return std::unexpected(std::move(hasPower.error()));
        if (!*hasPower) {
            auto damageFactor = parameters.get<float>("inheritDamageFactor");
            if (!damageFactor)
                return std::unexpected(std::move(damageFactor.error()));
            if (auto updated = setParameter("power", flight_.get().power * *damageFactor); !updated)
                return updated;
        }
    }
    auto inheritsSpeed = parameters.contains("inheritSpeedFactor");
    if (!inheritsSpeed)
        return std::unexpected(std::move(inheritsSpeed.error()));
    if (*inheritsSpeed) {
        auto speedFactor = parameters.get<float>("inheritSpeedFactor");
        if (!speedFactor)
            return std::unexpected(std::move(speedFactor.error()));
        if (auto updated = setParameter("speed", (movementController_->velocity() -
                                                  referenceVelocity_.value_or(Vec2F{}))
                                                         .magnitude() *
                                                     *speedFactor);
            !updated)
            return updated;
    }
    if (parameterUpdates)
        projectileParameters = Json(std::move(*parameterUpdates));
    return {};
}

std::expected<void, StarException> Projectile::aim_child_projectile_(Json const& parameters,
                                                                     Projectile& child) {
    Vec2F offset;
    auto hasOffset = parameters.contains("offset");
    if (!hasOffset)
        return std::unexpected(std::move(hasOffset.error()));
    if (*hasOffset) {
        auto configured = parameters.get<Vec2F>("offset", Vec2F{});
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        offset = *configured;
    } else {
        auto hasOffsetRange = parameters.contains("offsetRange");
        if (!hasOffsetRange)
            return std::unexpected(std::move(hasOffsetRange.error()));
        if (*hasOffsetRange) {
            auto offsets = parameters.get<Vec4F>("offsetRange");
            if (!offsets)
                return std::unexpected(std::move(offsets.error()));
            auto offsetRange = *offsets;
            auto offsetX = this->root().random().uniform_float(offsetRange[0], offsetRange[2]);
            if (!offsetX)
                return std::unexpected(std::move(offsetX.error()));
            auto offsetY = this->root().random().uniform_float(offsetRange[1], offsetRange[3]);
            if (!offsetY)
                return std::unexpected(std::move(offsetY.error()));
            offset = Vec2F(*offsetX, *offsetY);
        }
    }
    if (referenceVelocity_)
        child.set_reference_velocity(referenceVelocity_);
    child.set_initial_position(position() + offset);
    auto hasDirection = parameters.contains("direction");
    if (!hasDirection)
        return std::unexpected(std::move(hasDirection.error()));
    if (*hasDirection) {
        auto directionValue = parameters.get<Vec2F>("direction");
        if (!directionValue)
            return std::unexpected(std::move(directionValue.error()));
        child.set_initial_direction(*directionValue);
    } else {
        float angle = movementController_->rotation();
        float angleAdjust = 0;
        auto hasAngle = parameters.contains("angle");
        if (!hasAngle)
            return std::unexpected(std::move(hasAngle.error()));
        if (*hasAngle) {
            auto angleValue = parameters.get<float>("angle");
            if (!angleValue)
                return std::unexpected(std::move(angleValue.error()));
            angle = *angleValue * std::numbers::pi / 180.0f;
        }
        auto hasFuzzAngle = parameters.contains("fuzzAngle");
        if (!hasFuzzAngle)
            return std::unexpected(std::move(hasFuzzAngle.error()));
        if (*hasFuzzAngle) {
            auto angleSample = this->root().random().uniform_float(-1, 1);
            if (!angleSample)
                return std::unexpected(std::move(angleSample.error()));
            auto fuzzAngleResult = parameters.get<float>("fuzzAngle");
            if (!fuzzAngleResult)
                return std::unexpected(std::move(fuzzAngleResult.error()));
            angleAdjust += *angleSample * *fuzzAngleResult * std::numbers::pi / 180.0f;
        }
        auto hasAdjust = parameters.contains("angleAdjust");
        if (!hasAdjust)
            return std::unexpected(std::move(hasAdjust.error()));
        if (*hasAdjust) {
            auto adjustment = parameters.get<float>("angleAdjust");
            if (!adjustment)
                return std::unexpected(std::move(adjustment.error()));
            angleAdjust += *adjustment * std::numbers::pi / 180.0f;
        }
        auto hasFlipAdjust = parameters.contains("autoFlipAdjust");
        if (!hasFlipAdjust)
            return std::unexpected(std::move(hasFlipAdjust.error()));
        bool flipAdjustment = static_cast<bool>(*hasFlipAdjust);
        if (flipAdjustment) {
            auto flipAdjustment = parameters.get<bool>("autoFlipAdjust");
            if (!flipAdjustment)
                return std::unexpected(std::move(flipAdjustment.error()));
            flipAdjustment = static_cast<bool>(*flipAdjustment);
        }
        if (flipAdjustment) {
            if (Vec2F::with_angle(movementController_->rotation())[0] < 0)
                angleAdjust = -angleAdjust;
        }
        auto hasFlipAngle = parameters.contains("autoFlipAngle");
        if (!hasFlipAngle)
            return std::unexpected(std::move(hasFlipAngle.error()));
        bool flipAngle = static_cast<bool>(*hasFlipAngle);
        if (flipAngle) {
            auto flipAngle = parameters.get<bool>("autoFlipAngle");
            if (!flipAngle)
                return std::unexpected(std::move(flipAngle.error()));
            flipAngle = static_cast<bool>(*flipAngle);
        }
        if (flipAngle) {
            if (Vec2F::with_angle(movementController_->rotation())[0] < 0)
                angle = -angle;
        }
        angle += angleAdjust;
        child.set_initial_direction(Vec2F::with_angle(angle, 1.0f));
    }
    return {};
}

std::expected<void, StarException>
Projectile::action_tile_(Json const& parameters, String const& command, ActionProgress& progress) {
    if (is_slave())
        return {};

    auto materialDatabaseResult = this->root().content().get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);
    List<MaterialId> tileDrops;
    unsigned totalDrops = 0;
    auto materialSets = parameters.get<JsonArray>("materials");
    if (!materialSets)
        return std::unexpected(std::move(materialSets.error()));
    for (auto const& sets : std::move(*materialSets)) {
        auto quantityResult = sets.get<std::uint64_t>("quantity", 1);
        if (!quantityResult)
            return std::unexpected(std::move(quantityResult.error()));
        unsigned numDrops = *quantityResult;
        auto materialName = sets.get<String>("kind");
        if (!materialName)
            return std::unexpected(std::move(materialName.error()));
        auto materialId = materialDatabase->material_id(*materialName);
        if (!materialId)
            return std::unexpected(std::move(materialId.error()));
        auto mat = *materialId;
        for (unsigned i = 0; i < numDrops; i++)
            tileDrops.push_back(mat);
        totalDrops += numDrops;
    }

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto radiusResult = parameters.get<std::int64_t>("radius", 2);
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    auto emptyTiles =
        currentWorld->get().find_empty_tiles(lastNonCollidingTile_, *radiusResult, totalDrops);
    if (!emptyTiles)
        return std::unexpected(std::move(emptyTiles.error()));
    List<Vec2I> openSpaces = std::move(*emptyTiles);
    if (openSpaces.size() < totalDrops) {
        if (auto logged =
                this->root().logger().debug("Couldn't find a place for all the tile drops. {} "
                                            "drops requested, {} spaces found.",
                                            totalDrops, openSpaces.size());
            !logged)
            return logged;
    }

    auto allowOverlap = parameters.get<bool>("allowEntityOverlap", true);
    if (!allowOverlap)
        return std::unexpected(std::move(allowOverlap.error()));
    bool allowEntityOverlap = *allowOverlap;

    root().random().shuffle(tileDrops);
    EntityTraceScope generator(*this, "projectileAction", command.utf8());
    return run_world_action_(progress, 0,
                             [spaces = std::move(openSpaces), drops = std::move(tileDrops),
                              materialDatabase = std::move(materialDatabase), allowEntityOverlap,
                              index = std::size_t(0), needsDrop = false,
                              pendingDrop = std::shared_ptr<ItemDrop>{}](
                                 World& world) mutable -> std::expected<void, StarException> {
                                 for (; index < std::min(spaces.size(), drops.size()); ++index) {
                                     auto const& position = spaces[index];
                                     auto material = drops[index];
                                     if (!needsDrop) {
                                         auto placed =
                                             world.modify_tile(position,
                                                               PlaceMaterial{TileLayer::Foreground,
                                                                             material,
                                                                             MaterialHue()},
                                                               allowEntityOverlap);
                                         if (!placed) {
                                             // The server can report an error notifying neighbors after placing the tile.
                                             if (world.material(position, TileLayer::Foreground) ==
                                                 material)
                                                 ++index;
                                             return std::unexpected(std::move(placed.error()));
                                         }
                                         if (*placed)
                                             continue;
                                         needsDrop = true;
                                     }
                                     if (!pendingDrop) {
                                         auto descriptor =
                                             materialDatabase->material_item_drop(material);
                                         if (!descriptor)
                                             return std::unexpected(std::move(descriptor.error()));
                                         auto created =
                                             ItemDrop::create_randomized_drop(world.root(),
                                                                              *descriptor,
                                                                              Vec2F(position));
                                         if (!created)
                                             return std::unexpected(std::move(created.error()));
                                         pendingDrop = std::move(*created);
                                     }
                                     if (auto added = world.add_entity(pendingDrop); !added)
                                         return added;
                                     pendingDrop.reset();
                                     needsDrop = false;
                                 }
                                 return {};
                             });
}

std::expected<void, StarException> Projectile::action_apply_surface_mod_(Json const& parameters,
                                                                         String const& command,
                                                                         ActionProgress& progress) {
    if (is_slave())
        return {};

    auto materialDatabaseResult = this->root().content().get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);
    std::optional<ModId> previousMod;
    auto previousModResult = parameters.opt<String>("previousMod");
    if (!previousModResult)
        return std::unexpected(std::move(previousModResult.error()));
    if (auto previousName = std::move(*previousModResult)) {
        auto previousId = materialDatabase->mod_id(*previousName);
        if (!previousId)
            return std::unexpected(std::move(previousId.error()));
        previousMod = *previousId;
    }
    auto newName = parameters.get<String>("newMod");
    if (!newName)
        return std::unexpected(std::move(newName.error()));
    auto newId = materialDatabase->mod_id(*newName);
    if (!newId)
        return std::unexpected(std::move(newId.error()));
    ModId newMod = *newId;
    auto radiusResult = parameters.get<std::int64_t>("radius", 0);
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    int radius = *radiusResult;
    auto chanceResult = parameters.get<float>("chance", 1.0f);
    if (!chanceResult)
        return std::unexpected(std::move(chanceResult.error()));
    float chance = *chanceResult;

    Set<TileLayer> layers;
    auto foregroundResult = parameters.get<bool>("foreground", true);
    if (!foregroundResult)
        return std::unexpected(std::move(foregroundResult.error()));
    if (*foregroundResult)
        layers.add(TileLayer::Foreground);
    auto backgroundResult = parameters.get<bool>("background", false);
    if (!backgroundResult)
        return std::unexpected(std::move(backgroundResult.error()));
    if (*backgroundResult)
        layers.add(TileLayer::Background);

    EntityTraceScope generator(*this, "projectileAction", command.utf8());
    return run_world_action_(progress, 0,
                             [layers = std::move(layers), center = collisionTile_, radius, chance,
                              previousMod, newMod, nextLayer = std::size_t(0),
                              x = collisionTile_[0] - radius, target = std::optional<Vec2I>{}](
                                 World& world) mutable -> std::expected<void, StarException> {
                                 std::size_t layerIndex = 0;
                                 for (auto layer : layers) {
                                     if (layerIndex++ < nextLayer)
                                         continue;
                                     for (; x <= center[0] + radius; ++x) {
                                         if (!target &&
                                             world.material({x, center[1] + radius + 1}, layer) ==
                                                 EMPTY_MATERIAL_ID) {
                                             for (int y = center[1] + radius;
                                                  y >= center[1] - radius; --y) {
                                                 Vec2I position(x, y);
                                                 auto material = world.material(position, layer);
                                                 // Empty cells also consumed a draw in the original scan.
                                                 if (world.services().random.uniform_float() <=
                                                         chance &&
                                                     is_real_material(material) &&
                                                     (!previousMod ||
                                                      *previousMod == world.mod(position, layer)))
                                                     target = position;
                                                 if (material != EMPTY_MATERIAL_ID)
                                                     break;
                                             }
                                         }
                                         if (target) {
                                             auto result =
                                                 world.modify_tile(*target,
                                                                   PlaceMod{layer, newMod, {}},
                                                                   true);
                                             if (!result) {
                                                 if (world.mod(*target, layer) == newMod) {
                                                     target.reset();
                                                     ++x;
                                                 }
                                                 return std::unexpected(std::move(result.error()));
                                             }
                                             target.reset();
                                         }
                                     }
                                     x = center[0] - radius;
                                     ++nextLayer;
                                 }
                                 return {};
                             });
}

std::expected<void, StarException> Projectile::action_liquid_(Json const& parameters,
                                                              String const& command,
                                                              ActionProgress& progress) {
    if (is_slave())
        return {};

    auto quantity = parameters.get<float>("quantity", 1.0f);
    if (!quantity)
        return std::unexpected(std::move(quantity.error()));
    auto liquidsDatabase = this->root().content().get<LiquidsDatabase>();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    auto liquidName = parameters.get<String>("liquid");
    if (!liquidName)
        return std::unexpected(std::move(liquidName.error()));
    auto liquidId = (*liquidsDatabase)->liquid_id(*liquidName);
    if (!liquidId)
        return std::unexpected(std::move(liquidId.error()));
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto radiusResult = parameters.get<std::int64_t>("radius", 5);
    if (!radiusResult)
        return std::unexpected(std::move(radiusResult.error()));
    auto emptyTiles =
        currentWorld->get().find_empty_tiles(lastNonCollidingTile_, *radiusResult, 50);
    if (!emptyTiles)
        return std::unexpected(std::move(emptyTiles.error()));
    auto empty = std::move(*emptyTiles);
    for (Vec2I pos : empty) {
        auto collisionWorld = world();
        if (!collisionWorld)
            return std::unexpected(std::move(collisionWorld.error()));
        auto collision =
            collisionWorld->get().line_tile_collision(Vec2F(pos), Vec2F(lastNonCollidingTile_));
        if (!collision)
            return std::unexpected(std::move(collision.error()));
        if (*collision)
            continue;

        auto spawnWorld = world();
        if (!spawnWorld)
            return std::unexpected(std::move(spawnWorld.error()));
        auto liquidLevel = spawnWorld->get().liquid_level(pos);
        if (liquidLevel.liquid == EMPTY_LIQUID_ID || liquidLevel.liquid == *liquidId) {
            EntityTraceScope generator(*this, "projectileAction", command.utf8());
            return run_world_action_(progress, 0,
                                     [pos, id = *liquidId, amount = *quantity,
                                      committed = false](World& world) mutable
                                         -> std::expected<void, StarException> {
                                         if (committed)
                                             return {};
                                         auto before = world.liquid_level(pos);
                                         auto result =
                                             world.modify_tile(pos, PlaceLiquid{id, amount}, true);
                                         if (!result) {
                                             auto after = world.liquid_level(pos);
                                             committed = after.liquid != before.liquid ||
                                                         after.level != before.level;
                                             return std::unexpected(std::move(result.error()));
                                         }
                                         return {};
                                     });
        }
    }
    return {};
}

std::expected<void, StarException> Projectile::action_spawn_projectile_(Json const& parameters,
                                                                        ActionProgress& progress) {
    if (is_slave())
        return {};

    auto typeResult = parameters.get<String>("type");
    if (!typeResult)
        return std::unexpected(std::move(typeResult.error()));
    String projectileType = std::move(*typeResult);
    auto configResult = parameters.get("config", JsonObject());
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto projectileParameters = std::move(*configResult);
    if (auto inherited = inherit_projectile_parameters_(parameters, projectileParameters);
        !inherited)
        return inherited;

    EntityTraceScope generator(*this, "spawnProjectile", projectileType.utf8());
    auto projectileDatabase = this->root().content().get<ProjectileDatabase>();
    if (!projectileDatabase)
        return std::unexpected(with_entity_trace(std::move(projectileDatabase.error())));
    auto createdProjectile =
        std::move(*projectileDatabase)->create_projectile(projectileType, projectileParameters);
    if (!createdProjectile)
        return std::unexpected(with_entity_trace(std::move(createdProjectile.error())));
    auto projectile = std::move(*createdProjectile);
    if (auto aimed = aim_child_projectile_(parameters, *projectile); !aimed)
        return aimed;
    projectile->set_source_entity(sourceEntity_, false);
    // The generator already carries the original shooter. The gameplay ID can
    // resolve to a different entity by the time a delayed child enters the world.
    projectile->inheritedSource_ = true;
    projectile->set_power_multiplier(flight_.get().multiplier);

    // if the entity no longer exists and no explicit damage team is set, inherit damage team
    bool inheritTeam = !projectile->damageTeam_;
    if (inheritTeam) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        inheritTeam = !currentWorld->get().entity(sourceEntity_);
    }
    if (inheritTeam)
        projectile->set_damage_team(get_team());

    auto delayStepsResult = parameters.get<std::uint64_t>("delaySteps", 0);
    if (!delayStepsResult)
        return std::unexpected(std::move(delayStepsResult.error()));
    return run_world_action_(progress, *delayStepsResult,
                             [projectile = std::move(projectile)](World& world) {
                                 return world.add_entity(projectile);
                             });
}

std::expected<void, StarException>
Projectile::action_spark_(Json const& action, String const& command, ActionProgress& progress) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto& target = currentWorld->get();
    if (!target.is_client() || !flight_.get().collided ||
        target.material(collisionTile_, TileLayer::Foreground) == EMPTY_MATERIAL_ID ||
        media_rejected_(action, progress))
        return {};

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto materials = root().content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto sparks = spark_block_(root(), target, **assets, **materials, collisionTile_, position());
    if (!sparks)
        return reject_media_(action, progress, command, std::move(sparks.error()));
    for (auto& particle : *sparks) {
        // enable trails and such
        particle.approach += Vec2F(0.0f, 5.0f);
        particle.velocity += Vec2F(this->root().random().uniform_float() - 0.5f,
                                   5.0f + this->root().random().uniform_float());
        particle.velocity += 10.0f * Vec2F(1.0f - 2.0f * this->root().random().uniform_float(),
                                           1.0f - 2.0f * this->root().random().uniform_float());
        particle.finalVelocity =
            0.5f * (particle.finalVelocity + Vec2F(this->root().random().uniform_float() - 0.5f,
                                                   -20.0f + this->root().random().uniform_float()));
        particle.trail = true;

        presentation_state_().pending.push_back(std::move(particle));
    }
    return {};
}

std::expected<void, StarException>
Projectile::action_particle_(Json const& action, Json const& parameters, String const& command,
                             ActionProgress& progress, ActionStack& active) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (!currentWorld->get().is_client() || media_rejected_(action, progress))
        return {};

    auto particles = root().content().get<ParticleDatabase>();
    if (!particles)
        return std::unexpected(std::move(particles.error()));
    auto specification = parameters.get("specification");
    if (!specification)
        return reject_media_(action, progress, command, std::move(specification.error()));
    auto rotate = parameters.get<bool>("rotate", false);
    if (!rotate)
        return reject_media_(action, progress, command, std::move(rotate.error()));
    AssetReferenceScope reference(action_origin_(active));
    auto created = (*particles)->particle(*specification);
    if (!created)
        return reject_media_(action, progress, command, std::move(created.error()));
    Particle particle = std::move(*created);
    particle.position = particle.position.rotate(movementController_->rotation());
    if (*rotate) {
        particle.rotation = movementController_->rotation();
        particle.velocity = particle.velocity.rotate(movementController_->rotation());
    }
    particle.translate(position());
    particle.velocity += referenceVelocity_.value_or(Vec2F{});
    presentation_state_().pending.push_back(std::move(particle));
    return {};
}

std::expected<void, StarException> Projectile::action_explosion_(Json const& parameters,
                                                                 String const& command,
                                                                 ActionProgress& progress) {
    if (is_slave())
        return {};

    auto foregroundRadiusResult = parameters.get<float>("foregroundRadius");
    if (!foregroundRadiusResult)
        return std::unexpected(std::move(foregroundRadiusResult.error()));
    float foregroundRadius = *foregroundRadiusResult;
    auto backgroundRadiusResult = parameters.get<float>("backgroundRadius");
    if (!backgroundRadiusResult)
        return std::unexpected(std::move(backgroundRadiusResult.error()));
    float backgroundRadius = *backgroundRadiusResult;
    auto damageAmount = parameters.get<float>("explosiveDamageAmount");
    if (!damageAmount)
        return std::unexpected(std::move(damageAmount.error()));
    float explosiveDamageAmount = *damageAmount;
    auto damageTypeName = parameters.get<String>("tileDamageType", "explosive");
    if (!damageTypeName)
        return std::unexpected(std::move(damageTypeName.error()));
    auto damageTypeResult = enum_value<TILE_DAMAGE_TYPE_NAMES>(*damageTypeName);
    if (!damageTypeResult)
        return std::unexpected(std::move(damageTypeResult.error()));
    auto damageType = *damageTypeResult;
    auto harvestLevelResult = parameters.get<std::uint64_t>("harvestLevel", 0);
    if (!harvestLevelResult)
        return std::unexpected(std::move(harvestLevelResult.error()));
    unsigned harvestLevel = *harvestLevelResult;
    Vec2F explosionPosition = position();

    auto delayStepsResult = parameters.get<std::uint64_t>("delaySteps", 0);
    if (!delayStepsResult)
        return std::unexpected(std::move(delayStepsResult.error()));
    EntityTraceScope generator(*this, "projectileAction", command.utf8());
    return run_world_action_(progress, *delayStepsResult,
                             [foregroundRadius, backgroundRadius, explosionPosition, damageType,
                              explosiveDamageAmount, harvestLevel, sourceEntityId = source_entity(),
                              layer =
                                  0](World& world) mutable -> std::expected<void, StarException> {
                                 for (; layer < 2;) {
                                     bool foreground = layer == 0;
                                     auto result =
                                         world.damage_tiles(tile_area_brush(foreground
                                                                                ? foregroundRadius
                                                                                : backgroundRadius,
                                                                            explosionPosition,
                                                                            false),
                                                            foreground ? TileLayer::Foreground
                                                                       : TileLayer::Background,
                                                            explosionPosition,
                                                            {damageType, explosiveDamageAmount,
                                                             harvestLevel},
                                                            sourceEntityId);
                                     // A server damage group may have mutated an unknown subset before
                                     // returning an error. Never replay that group; resume at the next
                                     // layer. The client validates the group before queueing any packets.
                                     if (result || !world.is_client())
                                         ++layer;
                                     if (!result)
                                         return std::unexpected(std::move(result.error()));
                                 }
                                 return {};
                             });
}

std::expected<void, StarException>
Projectile::action_spawn_monster_(Json const& action, Json const& parameters, String const& command,
                                  ActionProgress& progress, ActionStack& active) {
    if (is_master() && progress.index == 0) {
        EntityTraceScope generator(*this, "spawnMonster");
        if (!progress.pendingSpawn) {
            auto type = parameters.get<String>("type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto arguments = parameters.get<JsonObject>("arguments", JsonObject{});
            if (!arguments)
                return std::unexpected(std::move(arguments.error()));
            auto level = parameters_.get<float>("level", 0.0f).and_then([&](float defaultLevel) {
                return parameters.get<float>("level", defaultLevel);
            });
            if (!level)
                return std::unexpected(std::move(level.error()));
            auto database = root().content().get<MonsterDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto variant = (*database)->random_monster(*type, *arguments);
            if (!variant)
                return std::unexpected(std::move(variant.error()));
            auto created = (*database)->create_monster(std::move(*variant), *level);
            if (!created)
                return std::unexpected(std::move(created.error()));
            auto spawnPosition = position();
            auto offset = parameters.find("offset");
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            if (*offset) {
                auto parsed = json_decode<Vec2F>((*offset)->get());
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                spawnPosition += *parsed;
            }
            (*created)->set_position(spawnPosition);
            progress.pendingSpawn = std::move(*created);
        }
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (auto added = currentWorld->get().add_entity(progress.pendingSpawn); !added)
            return added;
        progress.pendingSpawn.reset();
        progress.index = 1;
    }

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (!currentWorld->get().is_client() || media_rejected_(action, progress))
        return {};
    auto specification = parameters.find("particle");
    if (!specification)
        return reject_media_(action, progress, command, std::move(specification.error()));
    if (*specification) {
        auto object = (*specification)->get().object_ptr();
        if (!object)
            return reject_media_(action, progress, command, std::move(object.error()));
        AssetReferenceScope reference(action_origin_(active));
        auto created = Particle::create(root(), (*specification)->get());
        if (!created)
            return reject_media_(action, progress, command, std::move(created.error()));
        auto particle = std::move(*created);
        particle.translate(position());
        particle.velocity += referenceVelocity_.value_or(Vec2F{});
        presentation_state_().pending.push_back(std::move(particle));
    }
    return {};
}

std::expected<void, StarException> Projectile::action_item_(Json const& parameters,
                                                            ActionProgress& progress) {
    if (is_slave())
        return {};

    auto itemName = parameters.get<String>("name");
    if (!itemName)
        return std::unexpected(std::move(itemName.error()));
    String const name = std::move(*itemName);
    auto itemCount = parameters.get<std::int64_t>("count", 1);
    if (!itemCount)
        return std::unexpected(std::move(itemCount.error()));
    std::size_t count = *itemCount;
    auto itemData = parameters.get<JsonObject>("data", JsonObject{});
    if (!itemData)
        return std::unexpected(std::move(itemData.error()));
    JsonObject data = std::move(*itemData);

    EntityTraceScope generator(*this, "spawnItem", name.utf8());
    auto descriptor = ItemDescriptor::create(name, count, data);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    auto drop = ItemDrop::create_randomized_drop(this->root(), *descriptor, position());
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    auto itemDrop = std::move(*drop);
    return run_world_action_(progress, 0, [itemDrop = std::move(itemDrop)](World& world) {
        return world.add_entity(itemDrop);
    });
}

std::expected<void, StarException>
Projectile::action_sound_(Json const& action, Json const& parameters, String const& command,
                          ActionProgress& progress, ActionStack& active) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (!currentWorld->get().is_client() || media_rejected_(action, progress))
        return {};

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (!progress.selected) {
        auto options =
            parameters.get("options").and_then([](Json const& value) { return value.array_ptr(); });
        if (!options)
            return reject_media_(action, progress, command, std::move(options.error()));
        if ((*options)->empty())
            return reject_media_(action, progress, command,
                                 JsonException("Projectile sound has no options"));
        auto selected = root().random().sample_ref(**options);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        progress.selected.emplace(selected->get());
        if (media_rejected_(action, progress))
            return {};
    }
    auto soundPath = progress.selected->as<String>();
    if (!soundPath)
        return reject_media_(action, progress, command, std::move(soundPath.error()));
    auto sound = projectile_audio(**assets, *soundPath, action_origin_(active));
    if (!sound)
        return reject_media_(action, progress, command, std::move(sound.error()));
    auto volume = parameters.get<float>("volume", 1.0f);
    if (!volume)
        return reject_media_(action, progress, command, std::move(volume.error()));
    auto pitch = parameters.get<float>("pitch", 1.0f);
    if (!pitch)
        return reject_media_(action, progress, command, std::move(pitch.error()));
    (*sound)->set_position(position());
    (*sound)->set_volume(*volume);
    (*sound)->set_pitch_multiplier(*pitch);
    presentation_state_().pending.push_back(std::move(*sound));
    return {};
}

std::expected<void, StarException> Projectile::action_light_(Json const& action,
                                                             Json const& parameters,
                                                             String const& command,
                                                             ActionProgress& progress) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (!currentWorld->get().is_client() || media_rejected_(action, progress))
        return {};

    auto color =
        parameters.get("color").and_then([](Json const& value) { return value.as<Color>(); });
    if (!color)
        return reject_media_(action, progress, command, std::move(color.error()));
    auto point = parameters.get<bool>("pointLight", true);
    if (!point)
        return reject_media_(action, progress, command, std::move(point.error()));
    presentation_state_().pending.push_back(
        LightSource{position(), color->to_rgb_f(), *point ? LightType::Point : LightType::Spread});
    return {};
}

std::expected<void, StarException>
Projectile::action_option_(Json const& parameters, ActionProgress& progress, ActionStack& active) {
    if (!progress.selected) {
        auto options =
            parameters.get("options").and_then([](Json const& value) { return value.array_ptr(); });
        if (!options)
            return std::unexpected(std::move(options.error()));
        if ((*options)->empty())
            return {};
        auto selected = root().random().sample_ref(**options);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        progress.selected.emplace(selected->get());
    }
    return process_child_action_(*progress.selected, progress, active);
}

std::expected<void, StarException> Projectile::action_sequence_(Json const& parameters,
                                                                ActionProgress& progress,
                                                                ActionStack& active) {
    auto actions =
        parameters.get("list").and_then([](Json const& value) { return value.array_ptr(); });
    if (!actions)
        return std::unexpected(std::move(actions.error()));
    return process_action_list_(**actions, progress, active);
}

std::expected<void, StarException>
Projectile::action_loop_(Json const& parameters, ActionProgress& progress, ActionStack& active) {
    auto count = parameters.get<std::int64_t>("count");
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto body =
        parameters.get("body").and_then([](Json const& value) { return value.array_ptr(); });
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto iterations = static_cast<int>(*count);
    if (iterations > 0 && !(*body)->empty()) {
        for (; progress.iteration < static_cast<std::size_t>(iterations); ++progress.iteration) {
            if (auto result = process_action_list_(**body, progress, active); !result)
                return result;
            progress.index = 0;
        }
    }
    return {};
}

std::expected<void, StarException>
Projectile::action_config_(Json const& parameters, ActionProgress& progress, ActionStack& active) {
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto file = parameters.get<String>("file");
    if (!file)
        return std::unexpected(std::move(file.error()));
    // Assets validates the absolute path syntax. Only the filesystem base is
    // case-insensitive; JSON keys and embedded bytes are not.
    auto path = AssetPath::split(*file);
    if (!AssetPath::is_embedded(path.basePath)) {
        auto base = path.basePath.to_lower();
        if (!base)
            return std::unexpected(std::move(base.error()));
        path.basePath = std::move(*base);
    }
    auto loaded = (*assets)->json(AssetPath::join(path));
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    std::shared_ptr<JsonObject const> object;
    if (loaded->is_type(Json::Type::Object)) {
        auto borrowed = loaded->object_ptr();
        if (!borrowed)
            return std::unexpected(std::move(borrowed.error()));
        object = std::move(*borrowed);
    }
    if (std::ranges::any_of(active.files, [&](ActionReference const& entry) {
            // Storage identity covers equivalent selectors, e.g. list[0] and list.0.
            return entry.path == path || (object && entry.object == object);
        })) {
        String chain;
        for (auto const& entry : active.files) {
            chain.append(entry.file);
            chain.append(" -> ");
        }
        chain.append(*file);
        return std::unexpected(
            StarException::format("Recursive projectile config action: {}", chain));
    }
    active.files.push_back({*file, path, object, **assets, {}});
    auto result = process_child_action_(*loaded, progress, active);
    active.files.pop_back();
    return result;
}

std::expected<void, StarException> Projectile::tick_effects_(float dt) {
    if (hasEmitters_ || !is_master()) {
        effectEmitter_->set_source_position("normal", position());
        effectEmitter_->set_direction(get_angle_side(movementController_->rotation(), true).second);
    }
    return effectEmitter_->tick(dt, *entity_mode());
}

template <bool native, bool trace>
std::expected<void, StarException> Projectile::tick_shared_(float dt) {
    if (!orientationLocked_ && !movementController_->sticking_direction()) {
        auto apparentVelocity =
            movementController_->velocity() - referenceVelocity_.value_or(Vec2F{});
        if (apparentVelocity != Vec2F())
            movementController_->set_rotation(apparentVelocity.angle());
    }

    {
        auto& state = flight_.get();
        state.publish_motion(movementController_->position(), dt);
        refresh_damage_window_();
        frame_ = singleFrame_ ? 0 : frame_at_(state.elapsed, flight_.lifetime());
    }

    using performance::Clock;
    auto start = trace ? Clock::now() : Clock::time_point{};
    // A server master repeats the same immutable emitter set. Until a net
    // read or the first presentation consumer, there are no running sources
    // to advance and no new network fields to publish.
    using Effects = ProjectileRow::Effects;
    if (!native || flight_.get().effects != Effects::Published) {
        if (auto result = tick_effects_(dt); !result)
            return result;
        if constexpr (native) {
            auto& effects = flight_.get().effects;
            if (effects == Effects::Pending)
                effects = Effects::Published;
        }
    }

    if constexpr (trace)
        performance::duration(performance::Metric::FlightEffects, start, Clock::now());
    // Preserve wire coalescing within a tick, but not across failed dispatches.
    if (collisionEvent_.pull_occurred())
        ++pendingCollisions_;
    if (pendingCollisions_) {
        OperationScope scope(*this);
        if (auto result = process_pending_collisions_(); !result)
            return result;
    }
    if (periodicActions_.empty())
        return {};
    return tick_periodic_(dt);
}

std::expected<void, StarException> Projectile::tick_periodic_(float dt) {
    auto dispatch = [&](Json const& action, bool repeat, ActionProgress& progress) {
        OperationScope scope(*this);
        ActionStack active;
        active.fromConfig = periodicActionsFromConfig_;
        if (repeat || !presentation_ || !presentation_->hidden)
            return process_action_(action, progress, active);
        // Keep only this one-shot's presentation output, including any successful
        // prefix before a retry. Gameplay and repeating actions stay on their clocks.
        auto& state = *presentation_;
        state.pending.swap(*state.hidden);
        auto restore = make_scope_exit([&] { state.pending.swap(*state.hidden); });
        return process_action_(action, progress, active);
    };

    std::optional<std::size_t> resumed;
    if (periodicRetry_) {
        auto index = periodicRetry_->index;
        auto& [timer, repeat, action] = periodicActions_[index];
        if (auto result = dispatch(action, repeat, periodicRetry_->progress); !result)
            return result;
        periodicRetry_.reset();
        if (repeat)
            resumed = index;
        else
            periodicActions_.erase(periodicActions_.begin() + index);
    }
    for (std::size_t index = 0; index < periodicActions_.size();) {
        auto& [timer, repeat, action] = periodicActions_[index];
        if (resumed == index ||
            !(repeat ? timer.wrap_tick(root().timing().time_step()) : timer.tick(dt))) {
            ++index;
            continue;
        }
        ActionProgress progress;
        if (auto result = dispatch(action, repeat, progress); !result) {
            periodicRetry_ = std::make_unique<PeriodicActionRetry>(
                PeriodicActionRetry{index, std::move(progress)});
            return result;
        }
        if (repeat) {
            ++index;
        } else {
            periodicActions_.erase(periodicActions_.begin() + index);
            if (resumed && index < *resumed)
                --*resumed;
        }
    }
    return {};
}

std::expected<void, StarException> Projectile::setup_() {
    auto uniqueIdResult = parameters_.opt<String>("uniqueId");
    if (!uniqueIdResult)
        return std::unexpected(std::move(uniqueIdResult.error()));
    if (auto uniqueId = std::move(*uniqueIdResult))
        set_unique_id(*uniqueId);

    auto accelerationResult = parameters_.get<float>("acceleration", config_->acceleration);
    if (!accelerationResult)
        return std::unexpected(std::move(accelerationResult.error()));
    flight_.get().acceleration = *accelerationResult;
    auto powerResult = parameters_.get<float>("power", config_->power);
    if (!powerResult)
        return std::unexpected(std::move(powerResult.error()));
    flight_.get().power = *powerResult;
    auto multiplier = parameters_.get<float>("powerMultiplier", 1.0f);
    if (!multiplier)
        return std::unexpected(std::move(multiplier.error()));
    flight_.get().multiplier = *multiplier;
    // A processing string may start with a suffix for the numeric frame name.
    auto processing = parameters_.get<String>("processing", "");
    if (!processing)
        return std::unexpected(std::move(processing.error()));
    auto begin = processing->utf8().find('?');
    if (begin == npos) {
        imageSuffix_ = std::move(*processing);
    } else {
        auto bytes = std::string_view(processing->utf8());
        imageSuffix_ = String(bytes.substr(0, begin));
        imageDirectives_ = String(bytes.substr(begin));
    }
    auto persistentAudioResult = parameters_.opt<String>("persistentAudio");
    if (!persistentAudioResult)
        return std::unexpected(std::move(persistentAudioResult.error()));
    persistentAudioFile_ = std::move(*persistentAudioResult);

    auto damageKind = parameters_.get<String>("damageKind", config_->damageKind);
    if (!damageKind)
        return std::unexpected(std::move(damageKind.error()));
    damageKind_ = std::move(*damageKind);
    auto damageTypeOverride = parameters_.opt<String>("damageType");
    if (!damageTypeOverride)
        return std::unexpected(std::move(damageTypeOverride.error()));
    if (*damageTypeOverride) {
        auto damageType = enum_value<DAMAGE_TYPE_NAMES>(**damageTypeOverride);
        if (!damageType)
            return std::unexpected(std::move(damageType.error()));
        damageType_ = *damageType;
    } else {
        if (!config_->damageType)
            return std::unexpected(config_->damageType.error());
        damageType_ = *config_->damageType;
    }
    auto rayCheckToSource = parameters_.get<bool>("rayCheckToSource", config_->rayCheckToSource);
    if (!rayCheckToSource)
        return std::unexpected(std::move(rayCheckToSource.error()));
    rayCheckToSource_ = *rayCheckToSource;

    auto damageTeam = parameters_.get("damageTeam", config_->damageTeam);
    if (!damageTeam)
        return std::unexpected(std::move(damageTeam.error()));
    if (*damageTeam) {
        auto parsedTeam = EntityDamageTeam::create(*damageTeam);
        if (!parsedTeam)
            return std::unexpected(std::move(parsedTeam.error()));
        damageTeam_ = std::move(*damageTeam);
        set_damage_team(*parsedTeam);
    }
    auto damageRepeatGroup = parameters_.opt<String>("damageRepeatGroup");
    if (!damageRepeatGroup)
        return std::unexpected(std::move(damageRepeatGroup.error()));
    if (*damageRepeatGroup)
        damageRepeatGroup_ = std::move(*damageRepeatGroup);
    else
        damageRepeatGroup_ = config_->damageRepeatGroup;
    auto damageRepeatTimeout = parameters_.opt<float>("damageRepeatTimeout");
    if (!damageRepeatTimeout)
        return std::unexpected(std::move(damageRepeatTimeout.error()));
    damageRepeatTimeout_ =
        *damageRepeatTimeout ? *damageRepeatTimeout : config_->damageRepeatTimeout;

    auto falldown = parameters_.get<bool>("falldown", config_->falldown);
    if (!falldown)
        return std::unexpected(std::move(falldown.error()));
    falldown_ = *falldown;
    auto hydrophobic = parameters_.get<bool>("hydrophobic", config_->hydrophobic);
    if (!hydrophobic)
        return std::unexpected(std::move(hydrophobic.error()));
    hydrophobic_ = *hydrophobic;
    auto onlyHitTerrain = parameters_.get<bool>("onlyHitTerrain", config_->onlyHitTerrain);
    if (!onlyHitTerrain)
        return std::unexpected(std::move(onlyHitTerrain.error()));
    onlyHitTerrain_ = *onlyHitTerrain;

    piercing_ = parameters_.get<bool>("piercing", config_->piercing);
    if (!onlyHitTerrain_) {
        damageParameters_ = [&]() -> std::expected<DamageParameters, StarException> {
            DamageParameters result;
            auto statusEffects = parameters_.opt("statusEffects");
            if (!statusEffects)
                return std::unexpected(std::move(statusEffects.error()));
            if (*statusEffects) {
                auto effects = (*statusEffects)->iterate_array();
                if (!effects)
                    return std::unexpected(std::move(effects.error()));
                if (!effects->container->empty()) {
                    auto const& defaults = config_->statusEffects;
                    result.combinedStatusEffects.reserve(defaults.size() +
                                                         effects->container->size());
                    result.combinedStatusEffects.append_range(defaults);
                    for (auto const& effect : *effects) {
                        auto parsed = json_to_ephemeral_status_effect(effect);
                        if (!parsed)
                            return std::unexpected(std::move(parsed.error()));
                        result.combinedStatusEffects.push_back(std::move(*parsed));
                    }
                }
            }
            auto knockback = parameters_.get<float>("knockback", config_->knockback);
            if (!knockback)
                return std::unexpected(std::move(knockback.error()));
            auto directional =
                parameters_.get<bool>("knockbackDirectional", config_->knockbackDirectional);
            if (!directional)
                return std::unexpected(std::move(directional.error()));
            result.knockback = *knockback;
            result.knockbackDirectional = *directional;
            return result;
        }();
    }

    auto movementOverride = parameters_.opt("movementSettings");
    if (!movementOverride)
        return std::unexpected(std::move(movementOverride.error()));
    auto movement = [&]() -> std::expected<std::shared_ptr<MovementController>, StarException> {
        if (*movementOverride) {
            auto parameters = config_->merge_movement_parameters(**movementOverride);
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            return MovementController::create(root(), *parameters);
        }
        if (!config_->defaultMovement)
            return std::unexpected(config_->defaultMovement.error());
        return MovementController::
            from_template(root(),
                          std::shared_ptr<MovementParameters const>(config_,
                                                                    std::addressof(
                                                                        *config_
                                                                             ->defaultMovement)));
    }();
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    movementController_ = std::move(*movement);

    auto emitter = EffectEmitter::create(this->root());
    if (!emitter)
        return std::unexpected(std::move(emitter.error()));
    effectEmitter_ = std::move(*emitter);

    auto speedResult = parameters_.get<float>("speed", config_->initialSpeed);
    if (!speedResult)
        return std::unexpected(std::move(speedResult.error()));
    initialSpeed_ = *speedResult;
    sourceEntity_ = NULL_ENTITY_ID;
    trackSourceEntity_ = false;
    auto bouncesResult = parameters_.get<std::int64_t>("bounces", config_->bounces);
    if (!bouncesResult)
        return std::unexpected(std::move(bouncesResult.error()));
    flight_.get().bounces = *bouncesResult;

    auto cycle = parameters_.get<double>("animationCycle", config_->animationCycle);
    if (!cycle)
        return std::unexpected(
            std::move(cycle.error())
                .with_context(Star::format("Reading projectile '{}' instance animationCycle",
                                           config_->typeName)));
    auto timing = config_->animation_timing(*cycle);
    if (!timing)
        return std::unexpected(
            std::move(timing.error()).with_context("Applying projectile instance parameters"));
    animationCycle_ = timing->cycle;
    singleFrame_ =
        animationCycle_ == 0.0f ||
        (config_->frameNumber == 1 && (!config_->animationLoops || (config_->windupFrames == 0 &&
                                                                    config_->winddownFrames == 0)));
    timePerFrame_ = timing->timePerFrame;
    windupDuration_ = timing->windupDuration;
    winddownDuration_ = timing->winddownDuration;
    phasedDamage_ = !onlyHitTerrain_ && (config_->intangibleWindup || config_->intangibleWinddown);
    set_damage_emitter(!onlyHitTerrain_);
    refresh_damage_window_();

    auto const& templates = config_->physicsTemplates;
    if (!templates)
        return std::unexpected(templates.error());
    physicsEnabled_.resize(templates->forces.size() + templates->collisions.size());
    std::size_t enabledIndex = 0;
    auto registerEnabled =
        [&](std::ranges::input_range auto const& entries) -> std::expected<void, StarException> {
        for (auto const& entry : entries) {
            auto& enabled = physicsEnabled_[enabledIndex++];
            enabled.set(entry.second);
            if (auto registered = netGroup_.add_net_element(enabled); !registered)
                return registered;
        }
        return {};
    };
    if (auto registered = registerEnabled(templates->forces); !registered)
        return registered;
    if (auto registered = registerEnabled(templates->collisions); !registered)
        return registered;

    return netGroup_.add_net_elements({collisionEvent_, *movementController_, *effectEmitter_});
}

std::expected<LuaCallbacks, StarException> Projectile::make_projectile_callbacks_() {
    LuaCallbacks callbacks;
    if (auto registered =
            callbacks.register_callback("getParameter",
                                        [&self = *this](String const& name, Json const& def) {
                                            return self.config_value(name, def);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("die", [&self = *this]() { self.set_lifetime_(0.0f); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("sourceEntity",
                                                      [&self = *this]() -> std::optional<EntityId> {
                                                          if (self.sourceEntity_ == NULL_ENTITY_ID)
                                                              return {};
                                                          else
                                                              return self.sourceEntity_;
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("powerMultiplier",
                                        [&self = *this]() { return self.power_multiplier(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("timeToLive",
                                        [&self = *this]() { return self.flight_.lifetime(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setTimeToLive",
                                                      [&self = *this](float const& timeToLive) {
                                                          self.set_lifetime_(timeToLive);
                                                          return timeToLive;
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("collision",
                                        [&self = *this]() { return self.flight_.get().collided; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("processAction",
                                                      [&self = *this](Json const& action) {
                                                          return self.process_action_(action);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("power",
                                        [&self = *this]() { return self.flight_.get().power; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setPower",
                                                      [&self = *this](float const& power) {
                                                          self.flight_.get().power = power;
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setReferenceVelocity",
                                        [&self =
                                             *this](std::optional<Vec2F> const& referenceVelocity) {
                                            self.set_reference_velocity(referenceVelocity);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}

std::expected<void, StarException>
Projectile::collect_pending_render_events_(RenderCallback& renderCallback) {
    if (!presentation_)
        return {};
    auto& state = *presentation_;
    if (!state.retry)
        state.lights.clear();
    auto current = state.pending.begin();
    for (; current != state.pending.end(); ++current) {
        std::expected<void, StarException> submitted;
        if (auto audio = std::get_if<std::shared_ptr<AudioInstance>>(&*current))
            submitted = renderCallback.add_audio(*audio);
        else if (auto particle = std::get_if<Particle>(&*current))
            submitted = renderCallback.add_particle(std::move(*particle));
        else
            state.lights.push_back(std::get<LightSource>(*current));
        if (!submitted) {
            state.pending.erase(state.pending.begin(), current);
            state.retry = true;
            return submitted;
        }
    }
    state.pending.clear();
    state.retry = false;
    return {};
}

}  // namespace Star
