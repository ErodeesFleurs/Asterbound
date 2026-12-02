import star.algorithm;
import star.memory;
import star.json;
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
import star.animation;
import star.particle;
import star.lua_components;
import star.effect_emitter;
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
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.entity_rendering;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.animated_part_set;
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
      m_config(std::move(config)),
      m_script_component(root) {}

std::expected<std::shared_ptr<Projectile>, StarException>
Projectile::create(Root& root, std::shared_ptr<ProjectileConfig const> const& config,
                   Json const& parameters) {
    auto entity = std::make_shared<Projectile>(ConstructionKey{}, root, config);
    entity->m_parameters = parameters;
    if (auto result = entity->setup(); !result)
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
        return std::unexpected(std::move(entity.error()));
    auto source = data.read_vlq_i();
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto track_source = data.read<bool>();
    if (!track_source)
        return std::unexpected(std::move(track_source.error()));
    (*entity)->set_source_entity(*source, *track_source);
    if (auto result = data.read((*entity)->m_initial_speed); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = data.read((*entity)->m_power_multiplier); !result)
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

    if (auto result = ds.write(m_config->type_name); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(m_parameters); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(m_source_entity); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(m_track_source_entity); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(m_initial_speed); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(m_power_multiplier); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(getTeam()); !result)
        return std::unexpected(std::move(result.error()));
    return ds.take_data();
}

EntityType Projectile::entity_type() const {
    return EntityType::Projectile;
}

std::expected<Json, StarException> Projectile::config_value(String const& name,
                                                            Json const& def) const {
    auto fallback = m_config->config.query(name, def);
    if (!fallback)
        return std::unexpected(std::move(fallback.error()));
    return m_parameters.query(name, *fallback);
}

std::expected<void, StarException> Projectile::init(World& world, EntityId entity_id,
                                                    EntityMode mode) {
    auto result948 = Entity::init(world, entity_id, mode);
    if (!result948)
        return std::unexpected(std::move(result948.error()));
    m_pending_collisions = 0;
    m_collision_progress.reset();
    m_destroy_progress.reset();
    m_periodic_retry.reset();
    m_destroy_phase = DestroyPhase::Live;
    m_render_retry = false;
    m_pending_renderables.clear();
    m_hidden_one_shots.reset();
    m_render_lights.clear();
    m_movement_controller->init(world);
    m_movement_controller->set_ignore_physics_entities({entity_id});

    auto result949 = m_parameters.get_float("timeToLive", m_config->time_to_live);
    if (!result949)
        return std::unexpected(std::move(result949.error()));
    m_time_to_live = std::move(*result949);
    set_source_entity(m_source_entity, m_track_source_entity);

    m_periodic_actions.clear();
    auto result950 = m_parameters.contains("periodicActions");
    if (!result950)
        return std::unexpected(std::move(result950.error()));
    if (std::move(*result950)) {
        auto result951 = m_parameters.get_array("periodicActions", {});
        if (!result951)
            return std::unexpected(std::move(result951.error()));
        for (auto const& c : std::move(*result951)) {
            auto result952 = c.get_float("time");
            if (!result952)
                return std::unexpected(std::move(result952.error()));
            auto result953 = c.get_bool("repeat", true);
            if (!result953)
                return std::unexpected(std::move(result953.error()));
            m_periodic_actions.push_back(
                std::make_tuple(GameTimer(std::move(*result952)), std::move(*result953), c));
        }
    } else {
        for (auto const& [time, repeat, action] : m_config->periodic_actions)
            m_periodic_actions.push_back(std::make_tuple(GameTimer(time), repeat, action));
    }

    if (isMaster()) {
        auto scripts_json = m_parameters.get("scripts", Json());
        if (!scripts_json)
            return std::unexpected(std::move(scripts_json.error()));
        auto overrides = json_to_optional<StringList>(*scripts_json, json_to_string_list);
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        if (*overrides ? !(**overrides).empty() : !m_config->scripts.empty()) {
            if (auto result = m_script_component.set_scripts(*overrides ? std::move(**overrides)
                                                                        : m_config->scripts);
                !result)
                return result;
            auto delta =
                m_config->config.get_uint("scriptDelta", 1).and_then([&](std::uint64_t fallback) {
                    return m_parameters.get_uint("scriptDelta", fallback);
                });
            if (!delta)
                return std::unexpected(std::move(delta.error()));
            m_script_component.set_update_delta(*delta);

            auto bind = [&](String group, std::expected<LuaCallbacks, StarException> callbacks)
                -> std::expected<void, StarException> {
                if (!callbacks)
                    return std::unexpected(std::move(callbacks.error()));
                return m_script_component.add_callbacks(std::move(group), std::move(*callbacks));
            };
            if (auto result = bind("projectile", make_projectile_callbacks()); !result)
                return result;
            if (auto result = bind("config", lua_bindings::makeConfigCallbacks(
                                                 [this](String const& name, Json const& fallback) {
                                                     return config_value(name, fallback);
                                                 }));
                !result)
                return result;
            if (auto result = bind("entity", lua_bindings::makeEntityCallbacks(*this)); !result)
                return result;
            if (auto result = bind("mcontroller", lua_bindings::make_movement_controller_callbacks(
                                                      *m_movement_controller));
                !result)
                return result;
            if (auto result = recover_lua_script_error(m_script_component.init(world)); !result)
                return result;
        }
    }
    m_travel_line = Line2F(position(), position());

    auto result971 = m_parameters.get("referenceVelocity", Json());
    if (!result971)
        return std::unexpected(std::move(result971.error()));
    auto reference_velocity = std::move(*result971);
    if (!reference_velocity.is_null()) {
        auto result972 = json_to_vec2f(reference_velocity);
        if (!result972)
            return std::unexpected(std::move(result972.error()));
        set_reference_velocity(std::move(*result972));
    }

    if (world.isClient() && !m_persistent_audio_file.empty()) {
        auto result973 = this->root().assets();
        if (!result973)
            return std::unexpected(std::move(result973.error()));
        auto result974 = std::move(*result973)->audio(m_persistent_audio_file);
        if (!result974)
            return std::unexpected(std::move(result974.error()));
        auto result1276 = AudioInstance::create(*std::move(*result974));
        if (!result1276)
            return std::unexpected(std::move(result1276.error()));
        m_persistent_audio = std::move(*result1276);
        m_persistent_audio->set_loops(-1);
        m_persistent_audio->set_position(position());
        m_pending_renderables.push_back(m_persistent_audio);
    }
    return {};
}

std::expected<void, StarException> Projectile::uninit() {
    if (m_persistent_audio)
        m_persistent_audio->stop();
    m_movement_controller->uninit();
    if (isMaster() && !m_script_component.scripts().empty()) {
        if (auto result = recover_lua_script_error(m_script_component.uninit()); !result)
            return result;
        for (std::string_view group : {"projectile", "config", "entity", "mcontroller"}) {
            if (auto result = m_script_component.remove_callbacks(String(group)); !result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return Entity::uninit();
}

std::expected<String, StarException> Projectile::name() const {
    return m_config->type_name;
}

std::expected<String, StarException> Projectile::description() const {
    return m_config->description;
}

Vec2F Projectile::position() const {
    return m_movement_controller->position();
}

RectF Projectile::meta_bound_box() const {
    return m_config->bound_box;
}

Vec2F Projectile::velocity() const {
    return m_movement_controller->velocity();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Projectile::write_net_state(std::uint64_t from_version, NetCompatibilityRules rules) {
    return m_net_group.write_net_state(from_version, rules);
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Projectile::snapshot_net_state(NetCompatibilityRules rules) const {
    return m_net_group.snapshot_net_state(rules);
}

std::expected<void, StarException> Projectile::read_net_state(ByteArray const& data,
                                                              float interpolation_time,
                                                              NetCompatibilityRules rules) {
    return m_net_group.read_net_state(data, interpolation_time, rules);
}

std::expected<void, StarException> Projectile::enable_interpolation(float extrapolation_hint) {
    return m_net_group.enable_net_interpolation(extrapolation_hint);
}

std::expected<void, StarException> Projectile::disable_interpolation() {
    return m_net_group.disable_net_interpolation();
}

std::expected<bool, StarException> Projectile::should_destroy() const {
    if (m_destroy_phase != DestroyPhase::Live)
        return true;
    auto decision = recover_lua_script_error(m_script_component.invoke<bool>("shouldDestroy"));
    if (!decision)
        return std::unexpected(std::move(decision.error()));
    return decision->value_or(m_time_to_live <= 0.0f);
}

std::expected<void, StarException>
Projectile::destroy(std::optional<std::reference_wrapper<RenderCallback>> render_callback) {
    if (m_destroy_phase == DestroyPhase::Live)
        m_destroy_phase = DestroyPhase::Collisions;
    auto drain_prefix =
        [&](std::expected<void, StarException> failed) -> std::expected<void, StarException> {
        if (render_callback) {
            auto collected = collect_pending_render_events(render_callback->get());
            if (!collected)
                return std::unexpected(failed.error().with_context(
                    Star::format("Also failed collecting projectile presentation events: {}",
                                 collected.error().what())));
        }
        return failed;
    };
    if (m_destroy_phase == DestroyPhase::Collisions) {
        // A fresh collision edge still belongs to the next tick, if the
        // projectile lives. Only resume an already dispatched occurrence here.
        if (auto result = process_pending_collisions(); !result)
            return drain_prefix(std::move(result));
        m_destroy_phase = DestroyPhase::Reap;
    }
    if (m_destroy_phase == DestroyPhase::Reap) {
        if (auto result = process_action_parameter("actionOnReap", m_config->action_on_reap,
                                                   m_destroy_progress);
            !result)
            return drain_prefix(std::move(result));
        m_destroy_on_hit = m_collision;
        m_destroy_phase = DestroyPhase::Impact;
    }
    if (m_destroy_phase == DestroyPhase::Impact) {
        auto result = m_destroy_on_hit
                          ? process_action_parameter("actionOnHit", m_config->action_on_hit,
                                                     m_destroy_progress)
                          : process_action_parameter("actionOnTimeout", m_config->action_on_timeout,
                                                     m_destroy_progress);
        if (!result)
            return drain_prefix(std::move(result));
        m_destroy_phase = DestroyPhase::Render;
    }
    if (m_destroy_phase == DestroyPhase::Render) {
        if (render_callback) {
            if (auto result = collect_pending_render_events(render_callback->get()); !result)
                return result;
        }
        m_destroy_phase = DestroyPhase::Script;
    }
    if (m_destroy_phase == DestroyPhase::Script) {
        // Lua can perform side effects before failing. Do not replay its destroy hook.
        m_destroy_phase = DestroyPhase::Complete;
        auto result = recover_lua_script_error(m_script_component.invoke("destroy"));
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

std::expected<List<DamageSource>, StarException> Projectile::damage_sources() const {
    if (m_only_hit_terrain)
        return {};

    if ((m_config->intangible_windup && m_animation_time < m_windup_duration) ||
        (m_config->intangible_winddown && m_time_to_live < m_winddown_duration))
        return {};

    if (!m_damage_parameters)
        return std::unexpected(m_damage_parameters.error());
    auto world_result = world();
    if (!world_result)
        return std::unexpected(std::move(world_result.error()));

    auto const& damage_parameters = *m_damage_parameters;
    auto const& effects = damage_parameters.combined_status_effects.empty()
                              ? m_config->status_effects
                              : damage_parameters.combined_status_effects;
    float rotation = m_movement_controller->rotation();
    DamageSource::Knockback knockback = damage_parameters.knockback;
    if (damage_parameters.knockback_directional)
        knockback = Vec2F::with_angle(rotation) * damage_parameters.knockback;

    auto source_team = getTeam();
    float power = m_power * m_power_multiplier;
    constexpr float minimum_damage_line_delta = 0.1f;
    Vec2F position_delta =
        world_result->get().geometry().diff(m_travel_line.min(), m_travel_line.max());
    bool use_damage_line = position_delta.magnitude_squared() >= square(minimum_damage_line_delta);
    bool use_damage_poly = !m_config->damage_poly.empty();

    List<DamageSource> sources;
    sources.reserve(1 + (use_damage_line && use_damage_poly));
    auto add_source = [&](DamageSource::DamageArea area) {
        sources.emplace_back(m_damage_type, std::move(area), power, true, m_source_entity,
                             source_team, m_damage_repeat_group, m_damage_repeat_timeout,
                             m_damage_kind, effects, knockback, m_ray_check_to_source);
    };
    if (use_damage_line)
        add_source(Line2F(position_delta, Vec2F()));

    if (use_damage_poly) {
        PolyF damage_poly = m_config->damage_poly;
        if (m_config->flippable) {
            auto [angle, side] = get_angle_side(rotation, true);
            if (side == Direction::Left)
                damage_poly.flip_horizontal(0);
            damage_poly.rotate(angle);
        } else {
            damage_poly.rotate(rotation);
        }
        add_source(std::move(damage_poly));
    } else if (!use_damage_line) {
        add_source(PolyF(RectF::with_center(Vec2F(), Vec2F::filled(minimum_damage_line_delta))));
    }

    return sources;
}

std::expected<void, StarException> Projectile::hit_other(EntityId entity, DamageRequest const&) {
    if (!m_piercing)
        return std::unexpected(m_piercing.error());
    if (!*m_piercing) {
        auto result917 = world();
        if (!result917)
            return std::unexpected(std::move(result917.error()));
        auto victim_entity = result917->get().entity(entity);
        if (!victim_entity || (victim_entity->getTeam().type != TeamType::Passive &&
                               victim_entity->getTeam().type != TeamType::Environment)) {
            if (victim_entity) {
                auto result918 = victim_entity->hit_poly();
                if (!result918)
                    return std::unexpected(std::move(result918.error()));
                if (auto hit_poly = std::move(*result918)) {
                    auto result919 = world();
                    if (!result919)
                        return std::unexpected(std::move(result919.error()));
                    auto geometry = result919->get().geometry();
                    Vec2F check_vec = m_movement_controller->velocity().normalized() * 5;
                    Vec2F near_min =
                        geometry.nearest_to(hit_poly->center(),
                                            m_movement_controller->position() - check_vec);
                    if (auto intersection =
                            hit_poly->line_intersection(Line2F(near_min, near_min + check_vec * 2)))
                        m_movement_controller->set_position(intersection->point);
                }
            }
            m_movement_controller->set_velocity({0, 0});
            m_collision = true;
            m_time_to_live = 0.0f;
        }
    }
    auto result920 = recover_lua_script_error(m_script_component.invoke("hit", entity));
    if (!result920)
        return std::unexpected(std::move(result920.error()));
    return {};
}

std::expected<void, StarException> Projectile::update(float dt, std::uint64_t) {
    if (m_destroy_phase != DestroyPhase::Live)
        return {};
    capturePresentationRotation(m_movement_controller->rotation());
    m_previous_animation_time = m_animation_time;
    m_previous_time_to_live = m_time_to_live;
    m_movement_controller->set_timestep(dt);

    if (isMaster()) {
        m_time_to_live -= dt;
        if (m_time_to_live < 0)
            m_time_to_live = 0;

        m_effect_emitter->add_effect_sources("normal", m_config->emitters);

        if (m_reference_velocity)
            m_movement_controller->set_velocity(m_movement_controller->velocity() -
                                                *m_reference_velocity);

        if (auto result = recover_lua_script_error(
                m_script_component.update(m_script_component.update_dt(dt)));
            !result)
            return std::unexpected(std::move(result.error()));
        m_movement_controller->accelerate(m_movement_controller->velocity().normalized() *
                                          m_acceleration);

        if (m_reference_velocity)
            m_movement_controller->set_velocity(m_movement_controller->velocity() +
                                                *m_reference_velocity);

        if (auto result = m_movement_controller->tick_master(dt); !result)
            return result;
        m_travel_line.min() = m_travel_line.max();
        m_travel_line.max() = m_movement_controller->position();

        if (auto result = tick_shared(dt); !result)
            return result;

        if (m_track_source_entity) {
            auto current_world = world();
            if (!current_world)
                return std::unexpected(std::move(current_world.error()));
            auto source = m_tracked_source.lock();
            if (source && source == current_world->get().entity(m_source_entity)) {
                auto next = source->position();
                m_movement_controller->translate(
                    current_world->get().geometry().diff(next, m_last_entity_position));
                m_last_entity_position = next;
            } else {
                m_tracked_source.reset();
                m_track_source_entity = false;
            }
        }

        if (m_movement_controller->at_world_limit())
            m_time_to_live = 0.0f;

        bool colliding = m_movement_controller->is_colliding();
        bool sticking = m_movement_controller->sticking_direction().has_value();
        bool solid_contact = (colliding || sticking) && !m_movement_controller->is_null_colliding();
        if (solid_contact && !m_was_colliding)
            m_collision_event.trigger();
        m_was_colliding = solid_contact;

        if (colliding) {
            if (m_movement_controller->is_null_colliding()) {
                // Don't trigger collision action, just silently die if we collide with a
                // null block.
                m_time_to_live = 0.0f;
            } else if (m_bounces != 0) {
                if (auto result = recover_lua_script_error(m_script_component.invoke("bounce"));
                    !result)
                    return std::unexpected(std::move(result.error()));
                if (m_bounces > 0)
                    --m_bounces;
            } else if (!sticking && (!m_falldown || m_movement_controller->on_ground() ||
                                     m_movement_controller->is_collision_stuck())) {
                m_collision = true;
                m_time_to_live = 0.0f;
                // Move slightly less than one tile unit in the direction that the projectile
                // has most recently moved to find the collision tile.  This is *not* perfect by any means.
                auto contact = position();
                auto direction = m_travel_line.direction();
                m_collision_tile = Vec2I::floor(contact + direction * 0.9f);
                m_last_non_colliding_tile = Vec2I::floor(contact);
                auto current_world = world();
                if (!current_world)
                    return std::unexpected(std::move(current_world.error()));
                for (float i = 0; i < 1.51f; i += 0.5f) {
                    auto pos = Vec2I::floor(contact + direction * -i);
                    if (current_world->get().material(pos, TileLayer::Foreground) ==
                        empty_material_id) {
                        m_last_non_colliding_tile = pos;
                        break;
                    }
                }
            }
        }

        if (!m_collision && m_hydrophobic) {
            auto current_world = world();
            if (!current_world)
                return std::unexpected(std::move(current_world.error()));
            auto tile = Vec2I::floor(position());
            if (current_world->get().liquidLevel(tile).level > 0.5f) {
                m_collision = true;
                m_time_to_live = 0.0f;
                m_collision_tile = tile;
                m_last_non_colliding_tile = tile;
            }
        }
    } else {
        if (auto result = m_net_group.tick_net_interpolation(dt); !result)
            return result;
        if (auto result = m_movement_controller->tick_slave(dt); !result)
            return result;
        m_travel_line.min() = m_travel_line.max();
        m_travel_line.max() = m_movement_controller->position();

        m_time_to_live -= dt;

        if (auto result = tick_shared(dt); !result)
            return result;
    }

    auto current_world = world();
    if (!current_world)
        return std::unexpected(std::move(current_world.error()));
    if (current_world->get().isClient() && root().spatialLogger().observed()) {
        root().spatialLogger().log_poly("world", m_movement_controller->collision_body(),
                                        Color::PALETTE_RED.to_rgba());
    }
    return {};
}

std::uint64_t Projectile::presentation_epoch() const {
    return Entity::presentation_epoch() + m_movement_controller->presentation_epoch();
}

void Projectile::set_startup_hidden(bool hidden) {
    if (hidden) {
        m_hidden_one_shots.emplace();
    } else if (m_hidden_one_shots) {
        if (!m_hidden_one_shots->empty()) {
            m_hidden_one_shots->append_range(std::move(m_pending_renderables));
            m_pending_renderables = std::move(*m_hidden_one_shots);
        }
        m_hidden_one_shots.reset();
    }
}

std::expected<void, StarException>
Projectile::collect_render_events(RenderCallback& render_callback) {
    if (auto result = collect_pending_render_events(render_callback); !result)
        return result;

    if (m_persistent_audio)
        m_persistent_audio->set_position(position());

    return m_effect_emitter->collect_render_events(render_callback);
}

std::expected<void, StarException> Projectile::render(RenderCallback& render_callback) {
    float alpha = render_callback.presentation().interpolation();
    float rotation = samplePresentationRotation(m_movement_controller->rotation(), alpha);
    int frame = m_frame;
    // A stored frame different from the current time sample takes precedence.
    if (alpha != 1.0f && frame == frame_at(m_animation_time, m_time_to_live))
        frame = frame_at(std::lerp(m_previous_animation_time, m_animation_time, alpha),
                         std::lerp(m_previous_time_to_live, m_time_to_live, alpha));

    auto metadata = root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable =
        Drawable::make_image(**metadata, drawable_frame_path(frame), 1.0f / tile_pixels, true, {});
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    if (m_config->flippable) {
        auto [angle, side] = get_angle_side(rotation, true);
        if (side == Direction::Left)
            drawable->scale(Vec2F(-1, 1));
        drawable->rotate(angle);
    } else {
        drawable->rotate(rotation);
    }
    drawable->fullbright = m_config->fullbright;
    drawable->translate(position());
    return render_callback.add_drawable(std::move(*drawable), m_config->render_layer);
}

std::expected<void, StarException>
Projectile::render_light_sources(RenderCallback& render_callback) {
    if (auto added = render_callback.add_light_sources(m_render_lights); !added)
        return std::unexpected(std::move(added.error()));
    return render_callback.add_light_source(
        {position(), m_config->light_color.to_rgb_f(), m_config->light_type});
}

MessageResponseResult Projectile::receive_message(ConnectionId sending_connection,
                                                  String const& message, JsonArray const& args) {
    auto current_world = world();
    if (!current_world)
        return std::unexpected(std::move(current_world.error()));
    return recover_lua_script_error(
        m_script_component.handle_message(message,
                                          sending_connection == current_world->get().connection(),
                                          args));
}

std::expected<std::optional<LuaValue>, StarException>
Projectile::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    return recover_lua_script_error(m_script_component.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Projectile::eval_script(String const& code) {
    return recover_lua_script_error(m_script_component.eval(code));
}

void Projectile::set_reference_velocity(std::optional<Vec2F> const& velocity) {
    m_movement_controller->set_velocity(m_movement_controller->velocity() -
                                        m_reference_velocity.value_or(Vec2F{}));
    m_reference_velocity = velocity;
    m_movement_controller->set_velocity(m_movement_controller->velocity() +
                                        velocity.value_or(Vec2F{}));
    m_effect_emitter->set_base_velocity(velocity.value_or(Vec2F{}));
}

float Projectile::initial_speed() const {
    return m_initial_speed;
}

void Projectile::set_initial_speed(float speed) {
    m_initial_speed = speed;
}

void Projectile::set_initial_position(Vec2F const& position) {
    resetPresentation();
    m_movement_controller->set_position(position);
}

void Projectile::set_initial_direction(Vec2F const& direction) {
    m_movement_controller->set_velocity(vnorm(direction) * m_initial_speed +
                                        m_reference_velocity.value_or(Vec2F{}));
    m_movement_controller->set_rotation(direction.angle());
}

void Projectile::set_initial_velocity(Vec2F const& velocity) {
    m_movement_controller->set_velocity(velocity + m_reference_velocity.value_or(Vec2F{}));
    m_movement_controller->set_rotation(velocity.angle());
}

void Projectile::set_source_entity(EntityId source, bool track_source) {
    m_source_entity = source;
    m_track_source_entity = track_source;
    m_tracked_source.reset();
    if (auto world = maybeWorld()) {
        if (auto source_entity = world->get().entity(source)) {
            if (track_source)
                m_tracked_source = source_entity;
            m_last_entity_position = source_entity->position();
            if (!m_damage_team)
                set_damage_team(source_entity->getTeam());
        } else {
            m_source_entity = null_entity_id;
            m_track_source_entity = false;
        }
    }
}

float Projectile::power_multiplier() const {
    return m_power_multiplier;
}

void Projectile::set_power_multiplier(float power_multiplier) {
    m_power_multiplier = power_multiplier;
}

void Projectile::set_damage_team(EntityDamageTeam team) {
    Entity::setTeam(std::move(team));
}

EntityId Projectile::source_entity() const {
    return m_source_entity;
}

std::expected<List<PersistentStatusEffect>, StarException> Projectile::status_effects() const {
    return m_config->persistent_status_effects;
}

PolyF Projectile::status_effect_area() const {
    return m_config->status_effect_area;
}

std::expected<List<PhysicsForceRegion>, StarException> Projectile::force_regions() const {
    auto const& templates = m_config->physics_templates->forces;
    List<PhysicsForceRegion> forces;
    Vec2F source_position;
    for (std::size_t i = 0; i < templates.size(); ++i) {
        if (!m_physics_enabled[i].get())
            continue;
        if (forces.empty())
            source_position = position();
        auto& force = forces.emplace_back(templates[i].first);
        std::visit([&](physics_force_region auto& region) { region.translate(source_position); },
                   force);
    }
    return forces;
}

std::size_t Projectile::moving_collision_count() const {
    return m_config->physics_templates->collisions.size();
}

std::expected<std::optional<PhysicsMovingCollision>, StarException>
Projectile::moving_collision(std::size_t index) const {
    auto const& templates = *m_config->physics_templates;
    if (index >= templates.collisions.size())
        return std::unexpected(
            MapException::format("Projectile moving collision index {} is out of range", index));
    if (!m_physics_enabled[templates.forces.size() + index].get())
        return {};
    PhysicsMovingCollision collision = templates.collisions[index].first;
    collision.translate(position());
    return collision;
}

MovementController& Projectile::movement_controller() {
    return *m_movement_controller;
}

std::expected<List<Particle>, StarException> Projectile::spark_block(Root& root_context,
                                                                     World& world,
                                                                     Vec2I const& position,
                                                                     Vec2F const& damage_source) {
    auto& root = root_context;
    auto result885 = root.assets();
    if (!result885)
        return std::unexpected(std::move(result885.error()));
    auto assets = std::move(*result885);
    auto result886 = root.material_database();
    if (!result886)
        return std::unexpected(std::move(result886.error()));
    auto material_database = std::move(*result886);

    auto result887 = assets->json("/client.config:blockDamageParticle");
    if (!result887)
        return std::unexpected(std::move(result887.error()));
    auto result888 = Particle::create(root_context, std::move(*result887));
    if (!result888)
        return std::unexpected(std::move(result888.error()));
    auto block_damage_particle = std::move(*result888);
    auto result889 = assets->json("/client.config:blockDamageParticleVariance");
    if (!result889)
        return std::unexpected(std::move(result889.error()));
    auto result890 = Particle::create(root_context, std::move(*result889));
    if (!result890)
        return std::unexpected(std::move(result890.error()));
    auto block_damage_variance = std::move(*result890);

    List<Particle> result;
    for (auto layer : {TileLayer::Background, TileLayer::Foreground}) {
        auto material = world.material(position, layer);
        auto hue_shift = world.materialHueShift(position, layer);
        if (is_real_material(material)) {
            auto particle = block_damage_particle;
            particle.position += center_of_tile(position);
            particle.velocity = particle.velocity.magnitude() *
                                vnorm(world.geometry().diff(damage_source, particle.position));
            auto result892 = material_database->material_particle_color(material, hue_shift);
            if (!result892)
                return std::unexpected(std::move(result892.error()));
            particle.color = std::move(*result892);
            particle.apply_variance(root_context, block_damage_variance);

            particle.approach += Vec2F(0.0f, 5.0f);
            particle.velocity += Vec2F(root_context.random().uniform_float() - 0.5f,
                                       5.0f + root_context.random().uniform_float());
            particle.velocity += 10.0f * Vec2F(1.0f - 2.0f * root_context.random().uniform_float(),
                                               1.0f - 2.0f * root_context.random().uniform_float());
            particle.final_velocity =
                0.5f *
                (particle.final_velocity + Vec2F(root_context.random().uniform_float() - 0.5f,
                                                 -20.0f + root_context.random().uniform_float()));
            particle.trail = true;

            result.push_back(std::move(particle));
        }
    }
    return result;
}

int Projectile::frame_at(float animation_time, float time_to_live) const {
    auto const& config = *m_config;
    auto frame_count = config.frame_number;
    if (frame_count == 1 &&
        (!config.animation_loops || (config.windup_frames == 0 && config.winddown_frames == 0)))
        return 0;

    auto frame_in_phase = [this](float elapsed, unsigned count) {
        // Keep the division in float; compare against the exact integer bound
        // before converting, even if the quotient exceeds the integer range.
        float index = elapsed / m_time_per_frame;
        if (!(index > 0.0f))
            return 0u;
        unsigned last = count - 1;
        return double(index) >= last ? last : static_cast<unsigned>(index);
    };

    if (!config.animation_loops)
        return static_cast<int>(frame_in_phase(animation_time, frame_count));
    if (animation_time < m_windup_duration && config.windup_frames != 0)
        return static_cast<int>(frame_in_phase(animation_time, config.windup_frames));

    if (time_to_live < m_winddown_duration) {
        unsigned end_of_loop = config.windup_frames + frame_count;
        // A slave can go past zero before removal. With no winddown it holds the
        // last loop frame rather than entering an empty phase.
        if (time_to_live <= 0.0f)
            return static_cast<int>(end_of_loop + config.winddown_frames - 1);
        return static_cast<int>(end_of_loop + frame_in_phase(m_winddown_duration - time_to_live,
                                                             config.winddown_frames));
    }

    float time_within_cycle = animation_time;
    if (time_within_cycle >= m_animation_cycle)
        time_within_cycle =
            is_finite(animation_time) ? std::fmod(animation_time, m_animation_cycle) : 0.0f;
    return static_cast<int>(config.windup_frames + frame_in_phase(time_within_cycle, frame_count));
}

AssetPath const& Projectile::drawable_frame_path(int frame) {
    if (m_drawable_frame != frame) {
        m_drawable_frame_path = AssetPath(
            std::string_view(Star::format("{}:{}{}", m_config->image, frame, m_image_suffix)));
        m_drawable_frame_path.directives += m_image_directives;
        m_drawable_frame = frame;
    }
    return m_drawable_frame_path;
}

bool Projectile::ephemeral() const {
    return true;
}

ClientEntityMode Projectile::client_entity_mode() const {
    return m_config->client_entity_mode;
}

bool Projectile::master_only() const {
    return m_config->master_only;
}

std::expected<void, StarException> Projectile::process_action(Json const& action) {
    ActionProgress progress;
    std::vector<ActionReference> active;
    return process_action(action, progress, active);
}

std::expected<void, StarException>
Projectile::process_child_action(Json const& action, ActionProgress& progress,
                                 std::vector<ActionReference>& active) {
    ActionProgress fresh;
    auto result = process_action(action, progress.child ? *progress.child : fresh, active);
    if (result)
        progress.child.reset();
    else if (!progress.child)
        progress.child = std::make_unique<ActionProgress>(std::move(fresh));
    return result;
}

std::expected<void, StarException>
Projectile::process_action_list(JsonArray const& actions, ActionProgress& progress,
                                std::vector<ActionReference>& active) {
    for (; progress.index < actions.size(); ++progress.index) {
        if (auto result = process_child_action(actions[progress.index], progress, active); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException>
Projectile::process_action_parameter(String const& name, JsonArray const& defaults,
                                     std::unique_ptr<ActionProgress>& pending) {
    auto value = m_parameters.find(name);
    if (!value)
        return std::unexpected(std::move(value.error()));
    std::shared_ptr<JsonArray const> override_actions;
    if (*value && !(*value)->get().is_null()) {
        auto actions = (*value)->get().array_ptr();
        if (!actions)
            return std::unexpected(std::move(actions.error()));
        override_actions = std::move(*actions);
    }
    ActionProgress fresh;
    std::vector<ActionReference> active;
    auto result = process_action_list(override_actions ? *override_actions : defaults,
                                      pending ? *pending : fresh, active);
    if (result)
        pending.reset();
    else if (!pending)
        pending = std::make_unique<ActionProgress>(std::move(fresh));
    return result;
}

std::expected<void, StarException> Projectile::process_pending_collisions() {
    while (m_pending_collisions != 0) {
        if (auto result = process_action_parameter("actionOnCollide", m_config->action_on_collide,
                                                   m_collision_progress);
            !result)
            return result;
        --m_pending_collisions;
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
Projectile::process_action(Json const& action, ActionProgress& progress,
                           std::vector<ActionReference>& active) {
    // Prepared world operations own their inputs and any partial progress.
    if (progress.world_action) {
        auto current_world = world();
        if (!current_world)
            return std::unexpected(std::move(current_world.error()));
        return progress.world_action(current_world->get());
    }

    bool is_object = action.is_type(Json::Type::Object);
    Json const empty;
    auto const& parameters = is_object ? action : empty;
    auto command_result = (is_object ? action.get_string("action") : action.to_string())
                              .and_then([](String const& name) { return name.to_lower(); });
    if (!command_result)
        return std::unexpected(std::move(command_result.error()));
    auto const& command = *command_result;

    auto run_world_action = [&]<std::invocable<World&> Operation>(int delay_steps,
                                                                  Operation operation)
        -> std::expected<void, StarException> {
        auto current_world = world();
        if (!current_world)
            return std::unexpected(std::move(current_world.error()));
        if (delay_steps != 0) {
            queue_projectile_world_action(current_world->get(),
                                          static_cast<float>(delay_steps) / 60.0f,
                                          std::move(operation));
            return {};
        }
        auto result = operation(current_world->get());
        if (!result)
            progress.world_action = std::move(operation);
        return result;
    };

    if (command == "tile") {
        if (isSlave())
            return {};

        auto result733 = this->root().material_database();
        if (!result733)
            return std::unexpected(std::move(result733.error()));
        auto material_database = std::move(*result733);
        List<MaterialId> tile_drops;
        unsigned total_drops = 0;
        auto result734 = parameters.get_array("materials");
        if (!result734)
            return std::unexpected(std::move(result734.error()));
        for (auto const& sets : std::move(*result734)) {
            auto result735 = sets.get_uint("quantity", 1);
            if (!result735)
                return std::unexpected(std::move(result735.error()));
            unsigned num_drops = std::move(*result735);
            auto result736 = sets.get_string("kind");
            if (!result736)
                return std::unexpected(std::move(result736.error()));
            auto result737 = material_database->material_id(std::move(*result736));
            if (!result737)
                return std::unexpected(std::move(result737.error()));
            auto mat = std::move(*result737);
            for (unsigned i = 0; i < num_drops; i++)
                tile_drops.push_back(mat);
            total_drops += num_drops;
        }

        auto result738 = world();
        if (!result738)
            return std::unexpected(std::move(result738.error()));
        auto result739 = parameters.get_int("radius", 2);
        if (!result739)
            return std::unexpected(std::move(result739.error()));
        auto result740 = result738->get().findEmptyTiles(m_last_non_colliding_tile,
                                                         std::move(*result739), total_drops);
        if (!result740)
            return std::unexpected(std::move(result740.error()));
        List<Vec2I> open_spaces = std::move(*result740);
        if (open_spaces.size() < total_drops) {
            auto result741 =
                this->root().logger().debug("Couldn't find a place for all the tile drops. {} "
                                            "drops requested, {} spaces found.",
                                            total_drops, open_spaces.size());
            if (!result741)
                return std::unexpected(std::move(result741.error()));
        }

        auto result742 = parameters.get_bool("allowEntityOverlap", true);
        if (!result742)
            return std::unexpected(std::move(result742.error()));
        bool allow_entity_overlap = std::move(*result742);

        root().random().shuffle(tile_drops);
        return run_world_action(0,
                                [spaces = std::move(open_spaces), drops = std::move(tile_drops),
                                 material_database = std::move(material_database),
                                 allow_entity_overlap, index = std::size_t(0), needs_drop = false,
                                 pending_drop = std::shared_ptr<ItemDrop>{}](
                                    World& world) mutable -> std::expected<void, StarException> {
                                    for (; index < std::min(spaces.size(), drops.size()); ++index) {
                                        auto const& position = spaces[index];
                                        auto material = drops[index];
                                        if (!needs_drop) {
                                            auto placed =
                                                world
                                                    .modifyTile(position,
                                                                PlaceMaterial{TileLayer::Foreground,
                                                                              material,
                                                                              MaterialHue()},
                                                                allow_entity_overlap);
                                            if (!placed) {
                                                // The server can report an error notifying neighbors after placing the tile.
                                                if (world.material(position,
                                                                   TileLayer::Foreground) ==
                                                    material)
                                                    ++index;
                                                return std::unexpected(std::move(placed.error()));
                                            }
                                            if (*placed)
                                                continue;
                                            needs_drop = true;
                                        }
                                        if (!pending_drop) {
                                            auto descriptor =
                                                material_database->material_item_drop(material);
                                            if (!descriptor)
                                                return std::unexpected(
                                                    std::move(descriptor.error()));
                                            auto created =
                                                ItemDrop::create_randomized_drop(world.root(),
                                                                                 std::move(
                                                                                     *descriptor),
                                                                                 Vec2F(position));
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            pending_drop = std::move(*created);
                                        }
                                        if (auto added = world.addEntity(pending_drop); !added)
                                            return added;
                                        pending_drop.reset();
                                        needs_drop = false;
                                    }
                                    return {};
                                });

    } else if (command == "applysurfacemod") {
        if (isSlave())
            return {};

        auto result753 = this->root().material_database();
        if (!result753)
            return std::unexpected(std::move(result753.error()));
        auto material_database = std::move(*result753);
        std::optional<ModId> previous_mod;
        auto result754 = parameters.opt_string("previousMod");
        if (!result754)
            return std::unexpected(std::move(result754.error()));
        if (auto previous_name = std::move(*result754)) {
            auto result755 = material_database->mod_id(*previous_name);
            if (!result755)
                return std::unexpected(std::move(result755.error()));
            previous_mod = std::move(*result755);
        }
        auto result756 = parameters.get_string("newMod");
        if (!result756)
            return std::unexpected(std::move(result756.error()));
        auto result757 = material_database->mod_id(std::move(*result756));
        if (!result757)
            return std::unexpected(std::move(result757.error()));
        ModId new_mod = std::move(*result757);
        auto result758 = parameters.get_int("radius", 0);
        if (!result758)
            return std::unexpected(std::move(result758.error()));
        int radius = std::move(*result758);
        auto result759 = parameters.get_float("chance", 1.0f);
        if (!result759)
            return std::unexpected(std::move(result759.error()));
        float chance = std::move(*result759);

        Set<TileLayer> layers;
        auto result760 = parameters.get_bool("foreground", true);
        if (!result760)
            return std::unexpected(std::move(result760.error()));
        if (std::move(*result760))
            layers.add(TileLayer::Foreground);
        auto result761 = parameters.get_bool("background", false);
        if (!result761)
            return std::unexpected(std::move(result761.error()));
        if (std::move(*result761))
            layers.add(TileLayer::Background);

        return run_world_action(0,
                                [layers = std::move(layers), center = m_collision_tile, radius,
                                 chance, previous_mod, new_mod, next_layer = std::size_t(0),
                                 x = m_collision_tile[0] - radius, target = std::optional<Vec2I>{}](
                                    World& world) mutable -> std::expected<void, StarException> {
                                    std::size_t layer_index = 0;
                                    for (auto layer : layers) {
                                        if (layer_index++ < next_layer)
                                            continue;
                                        for (; x <= center[0] + radius; ++x) {
                                            if (!target &&
                                                world.material({x, center[1] + radius + 1},
                                                               layer) == empty_material_id) {
                                                for (int y = center[1] + radius;
                                                     y >= center[1] - radius; --y) {
                                                    Vec2I position(x, y);
                                                    auto material = world.material(position, layer);
                                                    // Empty cells also consumed a draw in the original scan.
                                                    if (world.root().random().uniform_float() <=
                                                            chance &&
                                                        is_real_material(material) &&
                                                        (!previous_mod ||
                                                         *previous_mod ==
                                                             world.mod(position, layer)))
                                                        target = position;
                                                    if (material != empty_material_id)
                                                        break;
                                                }
                                            }
                                            if (target) {
                                                auto result =
                                                    world.modifyTile(*target,
                                                                     PlaceMod{layer, new_mod, {}},
                                                                     true);
                                                if (!result) {
                                                    if (world.mod(*target, layer) == new_mod) {
                                                        target.reset();
                                                        ++x;
                                                    }
                                                    return std::unexpected(
                                                        std::move(result.error()));
                                                }
                                                target.reset();
                                            }
                                        }
                                        x = center[0] - radius;
                                        ++next_layer;
                                    }
                                    return {};
                                });

    } else if (command == "liquid") {
        if (isSlave())
            return {};

        auto quantity = parameters.get_float("quantity", 1.0f);
        if (!quantity)
            return std::unexpected(std::move(quantity.error()));
        auto liquids_database = this->root().liquids_database();
        if (!liquids_database)
            return std::unexpected(std::move(liquids_database.error()));
        auto liquid_name = parameters.get_string("liquid");
        if (!liquid_name)
            return std::unexpected(std::move(liquid_name.error()));
        auto liquid_id = (*liquids_database)->liquid_id(*liquid_name);
        if (!liquid_id)
            return std::unexpected(std::move(liquid_id.error()));
        auto result771 = world();
        if (!result771)
            return std::unexpected(std::move(result771.error()));
        auto result772 = parameters.get_int("radius", 5);
        if (!result772)
            return std::unexpected(std::move(result772.error()));
        auto result773 =
            result771->get().findEmptyTiles(m_last_non_colliding_tile, std::move(*result772), 50);
        if (!result773)
            return std::unexpected(std::move(result773.error()));
        auto empty = std::move(*result773);
        for (Vec2I pos : empty) {
            auto result774 = world();
            if (!result774)
                return std::unexpected(std::move(result774.error()));
            auto result775 =
                result774->get().lineTileCollision(Vec2F(pos), Vec2F(m_last_non_colliding_tile));
            if (!result775)
                return std::unexpected(std::move(result775.error()));
            if (std::move(*result775))
                continue;

            auto result776 = world();
            if (!result776)
                return std::unexpected(std::move(result776.error()));
            auto liquid_level = result776->get().liquidLevel(pos);
            if (liquid_level.liquid == empty_liquid_id || liquid_level.liquid == *liquid_id) {
                return run_world_action(0,
                                        [pos, id = *liquid_id, amount = *quantity,
                                         committed = false](World& world) mutable
                                            -> std::expected<void, StarException> {
                                            if (committed)
                                                return {};
                                            auto before = world.liquidLevel(pos);
                                            auto result =
                                                world.modifyTile(pos, PlaceLiquid{id, amount},
                                                                 true);
                                            if (!result) {
                                                auto after = world.liquidLevel(pos);
                                                committed = after.liquid != before.liquid ||
                                                            after.level != before.level;
                                                return std::unexpected(std::move(result.error()));
                                            }
                                            return {};
                                        });
            }
        }

    } else if (command == "projectile") {
        if (isSlave())
            return {};

        auto type_result = parameters.get_string("type");
        if (!type_result)
            return std::unexpected(std::move(type_result.error()));
        String projectile_type = std::move(*type_result);
        auto config_result = parameters.get("config", JsonObject());
        if (!config_result)
            return std::unexpected(std::move(config_result.error()));
        auto projectile_parameters = std::move(*config_result);
        std::optional<JsonObject> parameter_updates;
        auto set_parameter = [&](String key, Json value) -> std::expected<void, StarException> {
            if (!parameter_updates) {
                auto object = projectile_parameters.to_object();
                if (!object)
                    return std::unexpected(std::move(object.error()));
                parameter_updates.emplace(std::move(*object));
            }
            (*parameter_updates)[std::move(key)] = std::move(value);
            return {};
        };
        auto has_damage_team = projectile_parameters.contains("damageTeam");
        if (!has_damage_team)
            return std::unexpected(std::move(has_damage_team.error()));
        if (!*has_damage_team && m_damage_team) {
            auto updated = set_parameter("damageTeam", m_damage_team);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }
        auto inherits_damage = parameters.contains("inheritDamageFactor");
        if (!inherits_damage)
            return std::unexpected(std::move(inherits_damage.error()));
        if (*inherits_damage) {
            auto has_power = projectile_parameters.contains("power");
            if (!has_power)
                return std::unexpected(std::move(has_power.error()));
            if (!*has_power) {
                auto damage_factor = parameters.get_float("inheritDamageFactor");
                if (!damage_factor)
                    return std::unexpected(std::move(damage_factor.error()));
                auto updated = set_parameter("power", m_power * *damage_factor);
                if (!updated)
                    return std::unexpected(std::move(updated.error()));
            }
        }
        auto inherits_speed = parameters.contains("inheritSpeedFactor");
        if (!inherits_speed)
            return std::unexpected(std::move(inherits_speed.error()));
        if (*inherits_speed) {
            auto speed_factor = parameters.get_float("inheritSpeedFactor");
            if (!speed_factor)
                return std::unexpected(std::move(speed_factor.error()));
            auto updated = set_parameter("speed", (m_movement_controller->velocity() -
                                                   m_reference_velocity.value_or(Vec2F{}))
                                                          .magnitude() *
                                                      *speed_factor);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }
        if (parameter_updates)
            projectile_parameters = Json(std::move(*parameter_updates));

        auto result791 = this->root().projectile_database();
        if (!result791)
            return std::unexpected(std::move(result791.error()));
        auto result792 =
            std::move(*result791)->create_projectile(projectile_type, projectile_parameters);
        if (!result792)
            return std::unexpected(std::move(result792.error()));
        auto projectile = std::move(*result792);
        Vec2F offset;
        auto result793 = parameters.contains("offset");
        if (!result793)
            return std::unexpected(std::move(result793.error()));
        if (std::move(*result793)) {
            auto result794 = parameters.get_array("offset", {0.0f, 0.0f});
            if (!result794)
                return std::unexpected(std::move(result794.error()));
            auto result795 = json_to_vec2f(std::move(*result794));
            if (!result795)
                return std::unexpected(std::move(result795.error()));
            offset = std::move(*result795);
        } else {
            auto result796 = parameters.contains("offsetRange");
            if (!result796)
                return std::unexpected(std::move(result796.error()));
            if (std::move(*result796)) {
                auto result797 = parameters.get("offsetRange");
                if (!result797)
                    return std::unexpected(std::move(result797.error()));
                auto result798 = json_to_vec4f(std::move(*result797));
                if (!result798)
                    return std::unexpected(std::move(result798.error()));
                auto offset_range = std::move(*result798);
                auto result799 =
                    this->root().random().uniform_float(offset_range[0], offset_range[2]);
                if (!result799)
                    return std::unexpected(std::move(result799.error()));
                auto result800 =
                    this->root().random().uniform_float(offset_range[1], offset_range[3]);
                if (!result800)
                    return std::unexpected(std::move(result800.error()));
                offset = Vec2F(std::move(*result799), std::move(*result800));
            }
        }
        if (m_reference_velocity)
            projectile->set_reference_velocity(m_reference_velocity);
        projectile->set_initial_position(position() + offset);
        auto result801 = parameters.contains("direction");
        if (!result801)
            return std::unexpected(std::move(result801.error()));
        if (std::move(*result801)) {
            auto result802 = parameters.get("direction");
            if (!result802)
                return std::unexpected(std::move(result802.error()));
            auto result803 = json_to_vec2f(std::move(*result802));
            if (!result803)
                return std::unexpected(std::move(result803.error()));
            projectile->set_initial_direction(std::move(*result803));
        } else {
            float angle = m_movement_controller->rotation();
            float angle_adjust = 0;
            auto result804 = parameters.contains("angle");
            if (!result804)
                return std::unexpected(std::move(result804.error()));
            if (std::move(*result804)) {
                auto result805 = parameters.get_float("angle");
                if (!result805)
                    return std::unexpected(std::move(result805.error()));
                angle = std::move(*result805) * std::numbers::pi / 180.0f;
            }
            auto result806 = parameters.contains("fuzzAngle");
            if (!result806)
                return std::unexpected(std::move(result806.error()));
            if (std::move(*result806)) {
                auto result807 = this->root().random().uniform_float(-1, 1);
                if (!result807)
                    return std::unexpected(std::move(result807.error()));
                auto result808 = parameters.get_float("fuzzAngle");
                if (!result808)
                    return std::unexpected(std::move(result808.error()));
                angle_adjust +=
                    std::move(*result807) * std::move(*result808) * std::numbers::pi / 180.0f;
            }
            auto result809 = parameters.contains("angleAdjust");
            if (!result809)
                return std::unexpected(std::move(result809.error()));
            if (std::move(*result809)) {
                auto result810 = parameters.get_float("angleAdjust");
                if (!result810)
                    return std::unexpected(std::move(result810.error()));
                angle_adjust += std::move(*result810) * std::numbers::pi / 180.0f;
            }
            auto result811 = parameters.contains("autoFlipAdjust");
            if (!result811)
                return std::unexpected(std::move(result811.error()));
            bool condition813 = static_cast<bool>(std::move(*result811));
            if (condition813) {
                auto result812 = parameters.get_bool("autoFlipAdjust");
                if (!result812)
                    return std::unexpected(std::move(result812.error()));
                condition813 = static_cast<bool>(std::move(*result812));
            }
            if (condition813) {
                if (Vec2F::with_angle(m_movement_controller->rotation())[0] < 0)
                    angle_adjust = -angle_adjust;
            }
            auto result814 = parameters.contains("autoFlipAngle");
            if (!result814)
                return std::unexpected(std::move(result814.error()));
            bool condition816 = static_cast<bool>(std::move(*result814));
            if (condition816) {
                auto result815 = parameters.get_bool("autoFlipAngle");
                if (!result815)
                    return std::unexpected(std::move(result815.error()));
                condition816 = static_cast<bool>(std::move(*result815));
            }
            if (condition816) {
                if (Vec2F::with_angle(m_movement_controller->rotation())[0] < 0)
                    angle = -angle;
            }
            angle += angle_adjust;
            projectile->set_initial_direction(Vec2F::with_angle(angle, 1.0f));
        }
        projectile->set_source_entity(m_source_entity, false);
        projectile->set_power_multiplier(m_power_multiplier);

        // if the entity no longer exists and no explicit damage team is set, inherit damage team
        bool condition818 = static_cast<bool>(!projectile->m_damage_team);
        if (condition818) {
            auto result817 = world();
            if (!result817)
                return std::unexpected(std::move(result817.error()));
            condition818 = static_cast<bool>(!result817->get().entity(m_source_entity));
        }
        if (condition818)
            projectile->set_damage_team(getTeam());

        auto result819 = parameters.get_uint("delaySteps", 0);
        if (!result819)
            return std::unexpected(std::move(result819.error()));
        return run_world_action(*result819, [projectile = std::move(projectile)](World& world) {
            return world.addEntity(projectile);
        });

    } else if (command == "spark") {
        auto result821 = world();
        if (!result821)
            return std::unexpected(std::move(result821.error()));
        if (!result821->get().isClient())
            return {};

        auto result822 = world();
        if (!result822)
            return std::unexpected(std::move(result822.error()));
        auto collision_material =
            result822->get().material(m_collision_tile, TileLayer::Foreground);
        if (!m_collision || collision_material == empty_material_id)
            return {};

        auto result823 = world();
        if (!result823)
            return std::unexpected(std::move(result823.error()));
        auto result824 = spark_block(this->root(), result823->get(), m_collision_tile, position());
        if (!result824)
            return std::unexpected(std::move(result824.error()));
        for (auto& particle : std::move(*result824)) {
            // enable trails and such
            particle.approach += Vec2F(0.0f, 5.0f);
            particle.velocity += Vec2F(this->root().random().uniform_float() - 0.5f,
                                       5.0f + this->root().random().uniform_float());
            particle.velocity += 10.0f * Vec2F(1.0f - 2.0f * this->root().random().uniform_float(),
                                               1.0f - 2.0f * this->root().random().uniform_float());
            particle.final_velocity =
                0.5f *
                (particle.final_velocity + Vec2F(this->root().random().uniform_float() - 0.5f,
                                                 -20.0f + this->root().random().uniform_float()));
            particle.trail = true;

            m_pending_renderables.push_back(std::move(particle));
        }

    } else if (command == "particle") {
        auto result825 = world();
        if (!result825)
            return std::unexpected(std::move(result825.error()));
        if (!result825->get().isClient())
            return {};

        auto result826 = this->root().particle_database();
        if (!result826)
            return std::unexpected(std::move(result826.error()));
        auto result827 = parameters.get("specification");
        if (!result827)
            return std::unexpected(std::move(result827.error()));
        auto result828 = std::move(*result826)->particle(std::move(*result827));
        if (!result828)
            return std::unexpected(std::move(result828.error()));
        Particle particle = std::move(*result828);
        particle.position = particle.position.rotate(m_movement_controller->rotation());
        auto result829 = parameters.get_bool("rotate", false);
        if (!result829)
            return std::unexpected(std::move(result829.error()));
        if (std::move(*result829)) {
            particle.rotation = m_movement_controller->rotation();
            particle.velocity = particle.velocity.rotate(m_movement_controller->rotation());
        }
        particle.translate(position());
        particle.velocity += m_reference_velocity.value_or(Vec2F{});
        m_pending_renderables.push_back(std::move(particle));

    } else if (command == "explosion") {
        if (isSlave())
            return {};

        auto result830 = parameters.get_float("foregroundRadius");
        if (!result830)
            return std::unexpected(std::move(result830.error()));
        float foreground_radius = std::move(*result830);
        auto result831 = parameters.get_float("backgroundRadius");
        if (!result831)
            return std::unexpected(std::move(result831.error()));
        float background_radius = std::move(*result831);
        auto result832 = parameters.get_float("explosiveDamageAmount");
        if (!result832)
            return std::unexpected(std::move(result832.error()));
        float explosive_damage_amount = std::move(*result832);
        auto result833 = parameters.get_string("tileDamageType", "explosive");
        if (!result833)
            return std::unexpected(std::move(result833.error()));
        if (!tile_damage_type_names)
            return std::unexpected(tile_damage_type_names.error());
        auto result834 = tile_damage_type_names->get_left(std::move(*result833));
        if (!result834)
            return std::unexpected(std::move(result834.error()));
        auto damage_type = result834->get();
        auto result835 = parameters.get_uint("harvestLevel", 0);
        if (!result835)
            return std::unexpected(std::move(result835.error()));
        unsigned harvest_level = std::move(*result835);
        Vec2F explosion_position = position();

        auto result836 = parameters.get_uint("delaySteps", 0);
        if (!result836)
            return std::unexpected(std::move(result836.error()));
        return run_world_action(
            *result836,
            [foreground_radius, background_radius, explosion_position, damage_type,
             explosive_damage_amount, harvest_level, source_entity_id = source_entity(),
             layer = 0](World& world) mutable -> std::expected<void, StarException> {
                for (; layer < 2;) {
                    bool foreground = layer == 0;
                    auto result =
                        world.damageTiles(tile_area_brush(foreground ? foreground_radius
                                                                     : background_radius,
                                                          explosion_position, false),
                                          foreground ? TileLayer::Foreground
                                                     : TileLayer::Background,
                                          explosion_position,
                                          {damage_type, explosive_damage_amount, harvest_level},
                                          source_entity_id);
                    // A server damage group may have mutated an unknown subset before
                    // returning an error. Never replay that group; resume at the next
                    // layer. The client validates the group before queueing any packets.
                    if (result || !world.isClient())
                        ++layer;
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
                return {};
            });

    } else if (command == "spawnmonster") {
        if (isMaster() && progress.index == 0) {
            if (!progress.pending_spawn) {
                auto type = parameters.get_string("type");
                if (!type)
                    return std::unexpected(std::move(type.error()));
                auto arguments = parameters.get_object("arguments", JsonObject{});
                if (!arguments)
                    return std::unexpected(std::move(arguments.error()));
                auto level =
                    m_parameters.get_float("level", 0.0f).and_then([&](float default_level) {
                        return parameters.get_float("level", default_level);
                    });
                if (!level)
                    return std::unexpected(std::move(level.error()));
                auto database = root().monster_database();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto variant = (*database)->random_monster(*type, *arguments);
                if (!variant)
                    return std::unexpected(std::move(variant.error()));
                auto created = (*database)->create_monster(std::move(*variant), *level);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                auto spawn_position = position();
                auto offset = parameters.find("offset");
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                if (*offset) {
                    auto parsed = json_to_vec2f((*offset)->get());
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    spawn_position += *parsed;
                }
                (*created)->setPosition(spawn_position);
                progress.pending_spawn = std::move(*created);
            }
            auto current_world = world();
            if (!current_world)
                return std::unexpected(std::move(current_world.error()));
            if (auto added = current_world->get().addEntity(progress.pending_spawn); !added)
                return added;
            progress.pending_spawn.reset();
            progress.index = 1;
        }

        auto result850 = world();
        if (!result850)
            return std::unexpected(std::move(result850.error()));
        bool condition852 = static_cast<bool>(result850->get().isClient());
        if (condition852) {
            auto result851 = parameters.contains("particle");
            if (!result851)
                return std::unexpected(std::move(result851.error()));
            condition852 = static_cast<bool>(std::move(*result851));
        }
        if (condition852) {
            auto result853 = parameters.get_object("particle");
            if (!result853)
                return std::unexpected(std::move(result853.error()));
            auto result854 = Particle::create(root(), std::move(*result853));
            if (!result854)
                return std::unexpected(std::move(result854.error()));
            auto particle = std::move(*result854);
            particle.translate(position());
            particle.velocity += m_reference_velocity.value_or(Vec2F{});
            m_pending_renderables.push_back(std::move(particle));
        }

    } else if (command == "item") {
        if (isSlave())
            return {};

        auto result855 = parameters.get_string("name");
        if (!result855)
            return std::unexpected(std::move(result855.error()));
        String const name = std::move(*result855);
        auto result856 = parameters.get_int("count", 1);
        if (!result856)
            return std::unexpected(std::move(result856.error()));
        std::size_t count = std::move(*result856);
        auto result857 = parameters.get_object("data", JsonObject{});
        if (!result857)
            return std::unexpected(std::move(result857.error()));
        JsonObject data = std::move(*result857);

        auto result858 = ItemDescriptor::create(name, count, data);
        if (!result858)
            return std::unexpected(std::move(result858.error()));
        auto result859 =
            ItemDrop::create_randomized_drop(this->root(), std::move(*result858), position());
        if (!result859)
            return std::unexpected(std::move(result859.error()));
        auto item_drop = std::move(*result859);
        return run_world_action(0, [item_drop = std::move(item_drop)](World& world) {
            return world.addEntity(item_drop);
        });

    } else if (command == "sound") {
        auto result862 = world();
        if (!result862)
            return std::unexpected(std::move(result862.error()));
        if (!result862->get().isClient())
            return {};

        auto result863 = this->root().assets();
        if (!result863)
            return std::unexpected(std::move(result863.error()));
        if (!progress.selected) {
            auto options = parameters.get("options").and_then(
                [](Json const& value) { return value.array_ptr(); });
            if (!options)
                return std::unexpected(std::move(options.error()));
            auto selected = root().random().sample_ref(**options);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            progress.selected.emplace(selected->get());
        }
        auto sound_path = progress.selected->to_string();
        if (!sound_path)
            return std::unexpected(std::move(sound_path.error()));
        auto result866 = (*result863)->audio(*sound_path);
        if (!result866)
            return std::unexpected(std::move(result866.error()));
        auto result1275 = AudioInstance::create(*std::move(*result866));
        if (!result1275)
            return std::unexpected(std::move(result1275.error()));
        std::shared_ptr<AudioInstance> sound = std::move(*result1275);
        sound->set_position(position());
        auto result867 = parameters.get_float("volume", 1.0f);
        if (!result867)
            return std::unexpected(std::move(result867.error()));
        sound->set_volume(std::move(*result867));
        auto result868 = parameters.get_float("pitch", 1.0f);
        if (!result868)
            return std::unexpected(std::move(result868.error()));
        sound->set_pitch_multiplier(std::move(*result868));
        m_pending_renderables.push_back(std::move(sound));

    } else if (command == "light") {
        auto current_world = world();
        if (!current_world)
            return std::unexpected(std::move(current_world.error()));
        if (!current_world->get().isClient())
            return {};

        auto color = parameters.get("color").and_then(
            [](Json const& value) { return json_to_color(value); });
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto point = parameters.get_bool("pointLight", true);
        if (!point)
            return std::unexpected(std::move(point.error()));
        m_pending_renderables.push_back(LightSource{position(), color->to_rgb_f(),
                                                    *point ? LightType::Point : LightType::Spread});

    } else if (command == "option") {
        if (!progress.selected) {
            auto options = parameters.get("options").and_then(
                [](Json const& value) { return value.array_ptr(); });
            if (!options)
                return std::unexpected(std::move(options.error()));
            if ((*options)->empty())
                return {};
            auto selected = root().random().sample_ref(**options);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            progress.selected.emplace(selected->get());
        }
        return process_child_action(*progress.selected, progress, active);

    } else if (command == "actions") {
        auto actions =
            parameters.get("list").and_then([](Json const& value) { return value.array_ptr(); });
        if (!actions)
            return std::unexpected(std::move(actions.error()));
        return process_action_list(**actions, progress, active);

    } else if (command == "loop") {
        auto count = parameters.get_int("count");
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto body =
            parameters.get("body").and_then([](Json const& value) { return value.array_ptr(); });
        if (!body)
            return std::unexpected(std::move(body.error()));
        auto iterations = static_cast<int>(*count);
        if (iterations > 0 && !(*body)->empty()) {
            for (; progress.iteration < static_cast<std::size_t>(iterations);
                 ++progress.iteration) {
                if (auto result = process_action_list(**body, progress, active); !result)
                    return result;
                progress.index = 0;
            }
        }

    } else if (command == "config") {
        auto assets = root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto file = parameters.get_string("file");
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
        if (std::ranges::any_of(active, [&](ActionReference const& entry) {
                // Storage identity covers equivalent selectors, e.g. list[0] and list.0.
                return entry.path == path || (object && entry.object == object);
            })) {
            String chain;
            for (auto const& entry : active) {
                chain.append(entry.file);
                chain.append(" -> ");
            }
            chain.append(*file);
            return std::unexpected(
                StarException::format("Recursive projectile config action: {}", chain));
        }
        active.push_back({*file, path, object});
        auto result = process_child_action(*loaded, progress, active);
        active.pop_back();
        return result;

    } else {
        return std::unexpected(
            StarException(Star::format("Unknown projectile reap command {}", command)));
    }
    return {};
}

std::expected<void, StarException> Projectile::tick_shared(float dt) {
    if (!m_config->orientation_locked && !m_movement_controller->sticking_direction()) {
        auto apparent_velocity =
            m_movement_controller->velocity() - m_reference_velocity.value_or(Vec2F{});
        if (apparent_velocity != Vec2F())
            m_movement_controller->set_rotation(apparent_velocity.angle());
    }

    m_animation_time += dt;
    m_frame = frame_at(m_animation_time, m_time_to_live);

    m_effect_emitter->set_source_position("normal", position());
    m_effect_emitter->set_direction(get_angle_side(m_movement_controller->rotation(), true).second);
    auto result719 = m_effect_emitter->tick(dt, *entityMode());
    if (!result719)
        return std::unexpected(std::move(result719.error()));

    // Preserve wire coalescing within a tick, but not across failed dispatches.
    if (m_collision_event.pull_occurred())
        ++m_pending_collisions;
    if (auto result = process_pending_collisions(); !result)
        return result;

    auto dispatch = [&](Json const& action, bool repeat, ActionProgress& progress) {
        std::vector<ActionReference> active;
        if (repeat || !m_hidden_one_shots)
            return process_action(action, progress, active);
        // Keep only this one-shot's presentation output, including any successful
        // prefix before a retry. Gameplay and repeating actions stay on their clocks.
        m_pending_renderables.swap(*m_hidden_one_shots);
        auto restore = make_scope_exit([&] { m_pending_renderables.swap(*m_hidden_one_shots); });
        return process_action(action, progress, active);
    };

    std::optional<std::size_t> resumed;
    if (m_periodic_retry) {
        auto index = m_periodic_retry->index;
        auto& [timer, repeat, action] = m_periodic_actions[index];
        if (auto result = dispatch(action, repeat, m_periodic_retry->progress); !result)
            return result;
        m_periodic_retry.reset();
        if (repeat)
            resumed = index;
        else
            m_periodic_actions.erase(m_periodic_actions.begin() + index);
    }
    for (std::size_t index = 0; index < m_periodic_actions.size();) {
        auto& [timer, repeat, action] = m_periodic_actions[index];
        if (resumed == index ||
            !(repeat ? timer.wrap_tick(root().timing().time_step) : timer.tick(dt))) {
            ++index;
            continue;
        }
        ActionProgress progress;
        if (auto result = dispatch(action, repeat, progress); !result) {
            m_periodic_retry = std::make_unique<PeriodicActionRetry>(
                PeriodicActionRetry{index, std::move(progress)});
            return result;
        }
        if (repeat) {
            ++index;
        } else {
            m_periodic_actions.erase(m_periodic_actions.begin() + index);
            if (resumed && index < *resumed)
                --*resumed;
        }
    }
    return {};
}

std::expected<void, StarException> Projectile::setup() {
    auto result681 = m_parameters.opt_string("uniqueId");
    if (!result681)
        return std::unexpected(std::move(result681.error()));
    if (auto unique_id = std::move(*result681))
        set_unique_id(*unique_id);

    auto result682 = m_parameters.get_float("acceleration", m_config->acceleration);
    if (!result682)
        return std::unexpected(std::move(result682.error()));
    m_acceleration = std::move(*result682);
    auto result683 = m_parameters.get_float("power", m_config->power);
    if (!result683)
        return std::unexpected(std::move(result683.error()));
    m_power = std::move(*result683);
    auto result684 = m_parameters.get_float("powerMultiplier", 1.0f);
    if (!result684)
        return std::unexpected(std::move(result684.error()));
    m_power_multiplier = std::move(*result684);
    // A processing string may start with a suffix for the numeric frame name.
    auto processing = m_parameters.get_string("processing", "");
    if (!processing)
        return std::unexpected(std::move(processing.error()));
    auto begin = processing->utf8().find('?');
    if (begin == npos) {
        m_image_suffix = std::move(*processing);
    } else {
        auto bytes = std::string_view(processing->utf8());
        m_image_suffix = String(bytes.substr(0, begin));
        m_image_directives = String(bytes.substr(begin));
    }
    auto result686 = m_parameters.get_string("persistentAudio", m_config->persistent_audio);
    if (!result686)
        return std::unexpected(std::move(result686.error()));
    m_persistent_audio_file = std::move(*result686);

    auto damage_kind = m_parameters.get_string("damageKind", m_config->damage_kind);
    if (!damage_kind)
        return std::unexpected(std::move(damage_kind.error()));
    m_damage_kind = std::move(*damage_kind);
    auto damage_type_override = m_parameters.opt_string("damageType");
    if (!damage_type_override)
        return std::unexpected(std::move(damage_type_override.error()));
    if (*damage_type_override) {
        auto damage_type = enum_value<DamageTypeNames>(**damage_type_override);
        if (!damage_type)
            return std::unexpected(std::move(damage_type.error()));
        m_damage_type = *damage_type;
    } else {
        if (!m_config->damage_type)
            return std::unexpected(m_config->damage_type.error());
        m_damage_type = *m_config->damage_type;
    }
    auto ray_check_to_source =
        m_parameters.get_bool("rayCheckToSource", m_config->ray_check_to_source);
    if (!ray_check_to_source)
        return std::unexpected(std::move(ray_check_to_source.error()));
    m_ray_check_to_source = *ray_check_to_source;

    auto damage_team = m_parameters.get("damageTeam", m_config->damage_team);
    if (!damage_team)
        return std::unexpected(std::move(damage_team.error()));
    if (*damage_team) {
        auto parsed_team = EntityDamageTeam::create(*damage_team);
        if (!parsed_team)
            return std::unexpected(std::move(parsed_team.error()));
        m_damage_team = std::move(*damage_team);
        set_damage_team(*parsed_team);
    }
    auto damage_repeat_group = m_parameters.opt_string("damageRepeatGroup");
    if (!damage_repeat_group)
        return std::unexpected(std::move(damage_repeat_group.error()));
    m_damage_repeat_group =
        *damage_repeat_group ? std::move(*damage_repeat_group) : m_config->damage_repeat_group;
    auto damage_repeat_timeout = m_parameters.opt_float("damageRepeatTimeout");
    if (!damage_repeat_timeout)
        return std::unexpected(std::move(damage_repeat_timeout.error()));
    m_damage_repeat_timeout =
        *damage_repeat_timeout ? *damage_repeat_timeout : m_config->damage_repeat_timeout;

    auto falldown = m_parameters.get_bool("falldown", m_config->falldown);
    if (!falldown)
        return std::unexpected(std::move(falldown.error()));
    m_falldown = *falldown;
    auto hydrophobic = m_parameters.get_bool("hydrophobic", m_config->hydrophobic);
    if (!hydrophobic)
        return std::unexpected(std::move(hydrophobic.error()));
    m_hydrophobic = *hydrophobic;
    auto only_hit_terrain = m_parameters.get_bool("onlyHitTerrain", m_config->only_hit_terrain);
    if (!only_hit_terrain)
        return std::unexpected(std::move(only_hit_terrain.error()));
    m_only_hit_terrain = *only_hit_terrain;

    m_piercing = m_parameters.get_bool("piercing", m_config->piercing);
    if (!m_only_hit_terrain) {
        m_damage_parameters = [&]() -> std::expected<DamageParameters, StarException> {
            DamageParameters result;
            auto status_effects = m_parameters.opt("statusEffects");
            if (!status_effects)
                return std::unexpected(std::move(status_effects.error()));
            if (*status_effects) {
                auto effects = (*status_effects)->iterate_array();
                if (!effects)
                    return std::unexpected(std::move(effects.error()));
                if (!effects->container->empty()) {
                    auto const& defaults = m_config->status_effects;
                    result.combined_status_effects.reserve(defaults.size() +
                                                           effects->container->size());
                    result.combined_status_effects.append_range(defaults);
                    for (auto const& effect : *effects) {
                        auto parsed = json_to_ephemeral_status_effect(effect);
                        if (!parsed)
                            return std::unexpected(std::move(parsed.error()));
                        result.combined_status_effects.push_back(std::move(*parsed));
                    }
                }
            }
            auto knockback = m_parameters.get_float("knockback", m_config->knockback);
            if (!knockback)
                return std::unexpected(std::move(knockback.error()));
            auto directional =
                m_parameters.get_bool("knockbackDirectional", m_config->knockback_directional);
            if (!directional)
                return std::unexpected(std::move(directional.error()));
            result.knockback = *knockback;
            result.knockback_directional = *directional;
            return result;
        }();
    }

    auto movement_override = m_parameters.opt("movementSettings");
    if (!movement_override)
        return std::unexpected(std::move(movement_override.error()));
    auto movement = [&]() -> std::expected<std::shared_ptr<MovementController>, StarException> {
        if (*movement_override) {
            auto parameters = m_config->merge_movement_parameters(**movement_override);
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            return MovementController::create(root(), *parameters);
        }
        if (!m_config->default_movement)
            return std::unexpected(m_config->default_movement.error());
        return MovementController::create(root(), *m_config->default_movement);
    }();
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    m_movement_controller = std::move(*movement);

    auto result704 = EffectEmitter::create(this->root());
    if (!result704)
        return std::unexpected(std::move(result704.error()));
    m_effect_emitter = std::move(*result704);

    auto result705 = m_parameters.get_float("speed", m_config->initial_speed);
    if (!result705)
        return std::unexpected(std::move(result705.error()));
    m_initial_speed = std::move(*result705);
    m_source_entity = null_entity_id;
    m_track_source_entity = false;
    auto result706 = m_parameters.get_int("bounces", m_config->bounces);
    if (!result706)
        return std::unexpected(std::move(result706.error()));
    m_bounces = std::move(*result706);

    auto cycle = m_parameters.get_double("animationCycle", m_config->animation_cycle);
    if (!cycle)
        return std::unexpected(std::move(cycle.error()));
    auto timing = m_config->animation_timing(*cycle);
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    m_animation_cycle = timing->cycle;
    m_time_per_frame = timing->time_per_frame;
    m_windup_duration = timing->windup_duration;
    m_winddown_duration = timing->winddown_duration;
    m_collision = false;

    auto const& templates = m_config->physics_templates;
    if (!templates)
        return std::unexpected(templates.error());
    m_physics_enabled.resize(templates->forces.size() + templates->collisions.size());
    std::size_t enabled_index = 0;
    auto register_enabled =
        [&](std::ranges::input_range auto const& entries) -> std::expected<void, StarException> {
        for (auto const& entry : entries) {
            auto& enabled = m_physics_enabled[enabled_index++];
            enabled.set(entry.second);
            if (auto registered = m_net_group.add_net_element(enabled); !registered)
                return std::unexpected(std::move(registered.error()));
        }
        return {};
    };
    if (auto registered = register_enabled(templates->forces); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = register_enabled(templates->collisions); !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = m_net_group.add_net_element(m_collision_event); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = m_net_group.add_net_element(*m_movement_controller); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = m_net_group.add_net_element(*m_effect_emitter); !registered)
        return std::unexpected(std::move(registered.error()));
    return {};
}

std::expected<LuaCallbacks, StarException> Projectile::make_projectile_callbacks() {
    LuaCallbacks callbacks;
    auto result670 = callbacks.register_callback("getParameter", [&self = *this](String const& name,
                                                                                 Json const& def) {
        return self.config_value(name, def);
    });
    if (!result670)
        return std::unexpected(std::move(result670.error()));
    auto result671 =
        callbacks.register_callback("die", [&self = *this]() { self.m_time_to_live = 0.0f; });
    if (!result671)
        return std::unexpected(std::move(result671.error()));
    auto result672 =
        callbacks.register_callback("sourceEntity", [&self = *this]() -> std::optional<EntityId> {
            if (self.m_source_entity == null_entity_id)
                return {};
            else
                return self.m_source_entity;
        });
    if (!result672)
        return std::unexpected(std::move(result672.error()));
    auto result673 = callbacks.register_callback("powerMultiplier", [&self = *this]() {
        return self.power_multiplier();
    });
    if (!result673)
        return std::unexpected(std::move(result673.error()));
    auto result674 = callbacks.register_callback("timeToLive",
                                                 [&self = *this]() { return self.m_time_to_live; });
    if (!result674)
        return std::unexpected(std::move(result674.error()));
    auto result675 =
        callbacks.register_callback("setTimeToLive", [&self = *this](float const& time_to_live) {
            return self.m_time_to_live = time_to_live;
        });
    if (!result675)
        return std::unexpected(std::move(result675.error()));
    auto result676 =
        callbacks.register_callback("collision", [&self = *this]() { return self.m_collision; });
    if (!result676)
        return std::unexpected(std::move(result676.error()));
    auto result677 =
        callbacks.register_callback("processAction", [&self = *this](Json const& action) {
            return self.process_action(action);
        });
    if (!result677)
        return std::unexpected(std::move(result677.error()));
    auto result678 =
        callbacks.register_callback("power", [&self = *this]() { return self.m_power; });
    if (!result678)
        return std::unexpected(std::move(result678.error()));
    auto result679 = callbacks.register_callback("setPower", [&self = *this](float const& power) {
        self.m_power = power;
    });
    if (!result679)
        return std::unexpected(std::move(result679.error()));
    auto result680 =
        callbacks.register_callback("setReferenceVelocity",
                                    [&self =
                                         *this](std::optional<Vec2F> const& reference_velocity) {
                                        self.set_reference_velocity(reference_velocity);
                                    });
    if (!result680)
        return std::unexpected(std::move(result680.error()));
    return callbacks;
}

std::expected<void, StarException>
Projectile::collect_pending_render_events(RenderCallback& render_callback) {
    if (!m_render_retry)
        m_render_lights.clear();
    auto current = m_pending_renderables.begin();
    for (; current != m_pending_renderables.end(); ++current) {
        std::expected<void, StarException> submitted;
        if (auto audio = std::get_if<std::shared_ptr<AudioInstance>>(&*current))
            submitted = render_callback.add_audio(*audio);
        else if (auto particle = std::get_if<Particle>(&*current))
            submitted = render_callback.add_particle(std::move(*particle));
        else
            m_render_lights.push_back(std::get<LightSource>(*current));
        if (!submitted) {
            m_pending_renderables.erase(m_pending_renderables.begin(), current);
            m_render_retry = true;
            return submitted;
        }
    }
    m_pending_renderables.clear();
    m_render_retry = false;
    return {};
}

}  // namespace Star
