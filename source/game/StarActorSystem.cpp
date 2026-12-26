import std;
import star.actor_system;
import star.actor_entity;
import star.actor_movement_controller;
import star.armor_wearer;
import star.casting;
import star.color;
import star.effect_emitter;
import star.emote_processor;
import star.entity;
import star.entity_registry;
import star.format;
import star.game_timers;
import star.game_types;
import star.humanoid;
import star.logging;
import star.lounging_entities;
import star.lua;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.lua_components;
import star.monster;
import star.networked_animator;
import star.npc;
import star.performance;
import star.random;
import star.root;
import star.simulation_boundary;
import star.songbook;
import star.status_controller;
import star.string;
import star.tool_user;
import star.vector;
import star.world;

namespace Star {
namespace {
using Result = std::expected<void, StarException>;
using Work = performance::MetricTotals::ActorWork;

void count(std::uint64_t Work::* field) {
    if (performance::ENABLED && performance::gMetricTotals)
        ++(performance::gMetricTotals->actors.*field);
}

Humanoid::State locomotion(ActorMovementController const& movement) {
    if (movement.ground_movement()) {
        if (movement.running())
            return Humanoid::Run;
        if (movement.walking())
            return Humanoid::Walk;
        return movement.crouching() ? Humanoid::Duck : Humanoid::Idle;
    }
    if (movement.liquid_movement())
        return std::abs(movement.x_velocity()) > 0 ? Humanoid::Swim : Humanoid::SwimIdle;
    return movement.y_velocity() > 0 ? Humanoid::Jump : Humanoid::Fall;
}
}  // namespace

// Only borrow owner-resident components. A synchronous Lua call may grow the
// dense pool, detach this actor, or attach another actor under its numeric ID.
struct ActorSystem::Turn {
    struct Registration {
        EntityRegistry const& registry;
        EntityHandle handle;
    };
    ActorMovementController& movement;
    StatusController::Component status;
    float dt;
    std::optional<Registration> registration{};

    bool live(Entity const& actor) const {
        return registration ? registration->registry.contains(registration->handle)
                            : actor.in_world();
    }

    template <typename Actor>
    Result decide(Actor& actor) const {
        constexpr bool monster = std::same_as<Actor, Monster>;
        if constexpr (monster) {
            actor.networkedAnimator_->set_flipped(
                (movement.facing_direction() == Direction::Left) != actor.monsterVariant_.reversed);
            if (actor.life_.knockedOut.get()) {
                count(&Work::knockouts);
                actor.life_.remaining -= dt;
                return {};
            }
        }
        {
            std::optional<performance::Span> ai;
            auto run = actor.scriptComponent_.advance(dt, [&](LuaScriptUpdate::Turn turn) {
                using enum LuaScriptUpdate::Turn;
                if (turn == Decision) {
                    if constexpr (monster)
                        actor.physicsForces_.set({});
                    if (performance::ENABLED)
                        ai.emplace(monster ? performance::Metric::MonsterAI
                                           : performance::Metric::NpcAI);
                    count(&Work::decisions);
                } else {
                    count(turn == Sleep ? &Work::sleeps : &Work::services);
                }
            });
            if (!run || !live(actor))
                return run;
        }
        if constexpr (monster) {
            // Death can be requested between decisions. Start the countdown
            // now, but do not subtract the opening turn from its duration.
            auto dying = actor.should_die();
            if (!dying)
                return std::unexpected(std::move(dying.error()));
            if (*dying && live(actor))
                return actor.knockout();
            return {};
        } else {
            return prepare_equipment(actor);
        }
    }

    Result prepare_equipment(Npc& npc) const {
        auto conflict = npc.in_conflicting_lounge_anchor();
        if (!conflict)
            return std::unexpected(std::move(conflict.error()));
        if (*conflict) {
            if (auto reset = movement.reset_anchor_state(); !reset)
                return reset;
        }
        auto anchor = movement.entity_anchor();
        if (auto seat = anchor ? as_ref<LoungeAnchor>(*anchor) : std::nullopt) {
            auto const& lounge = seat->get();
            if (lounge.emote) {
                if (auto emote = npc.request_emote(*lounge.emote); !emote)
                    return emote;
            }
            if (lounge.dance) {
                if (auto dance = npc.set_dance_(lounge.dance); !dance)
                    return dance;
            }
            auto effects =
                npc.statusController_->set_persistent_effects("lounging", lounge.statusEffects);
            if (!effects || !live(npc))
                return effects;
            npc.effectEmitter_->add_effect_sources("normal", lounge.effectEmitters);
            auto pose = npc.humanoid();
            if (!pose)
                return std::unexpected(std::move(pose.error()));
            auto state = lounge.orientation == LoungeOrientation::Sit   ? Humanoid::Sit
                         : lounge.orientation == LoungeOrientation::Lay ? Humanoid::Lay
                                                                        : Humanoid::Idle;
            if (auto applied = (*pose)->set_state(state); !applied)
                return applied;
        } else {
            auto effects = npc.statusController_->set_persistent_effects("lounging", {});
            if (!effects || !live(npc))
                return effects;
        }
        if (auto effects = npc.armor_->effects(*npc.effectEmitter_); !effects)
            return std::unexpected(std::move(effects.error()));
        if (auto effects = npc.tools_->effects(*npc.effectEmitter_); !effects)
            return std::unexpected(std::move(effects.error()));
        return synchronize_equipment_status_effects(*npc.armor_, *npc.tools_,
                                                    *npc.statusController_,
                                                    npc.disableWornArmor_.get());
    }

    Result effects(Monster& monster) const {
        auto& emitter = *monster.effectEmitter_;
        if (emitter.needs_source_positions()) {
            auto origin = monster.position();
            emitter.set_source_position("normal", origin);
            emitter.set_source_position("mouth", origin + monster.mouth_offset());
            emitter.set_source_position("feet", origin + monster.feet_offset());
            emitter.set_direction(movement.facing_direction());
        }
        return emitter.tick(dt, *monster.entity_mode());
    }

    Result effects(Npc& npc) const {
        npc.reactions_.advance();
        auto world = npc.world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        if (auto song = npc.songbook_->update(*npc.entity_mode(), world->get()); !song)
            return std::unexpected(std::move(song.error()));
        auto& emitter = *npc.effectEmitter_;
        if (emitter.needs_source_positions()) {
            auto origin = npc.position();
            emitter.set_source_position("normal", origin);
            auto bind = [&](String const& name,
                            std::expected<Vec2F, StarException> offset) -> Result {
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                emitter.set_source_position(name, origin + *offset);
                return {};
            };
            if (auto r = bind("mouth", npc.mouth_offset(true)); !r)
                return r;
            if (auto r = bind("feet", npc.feet_offset()); !r)
                return r;
            if (auto r = bind("headArmor", npc.head_armor_offset()); !r)
                return r;
            if (auto r = bind("chestArmor", npc.chest_armor_offset()); !r)
                return r;
            if (auto r = bind("legsArmor", npc.legs_armor_offset()); !r)
                return r;
            if (auto r = bind("backArmor", npc.back_armor_offset()); !r)
                return r;
            auto pose = npc.humanoid();
            if (!pose)
                return std::unexpected(std::move(pose.error()));
            emitter.set_direction((*pose)->facing_direction());
        }
        return emitter.tick(dt, *npc.entity_mode());
    }

    Result equipment(Npc& npc) const {
        {
            auto body = npc.humanoid();
            if (!body)
                return std::unexpected(std::move(body.error()));
            auto facing = movement.facing_direction();
            if (auto backwards =
                    (*body)->set_moving_backwards(movement.moving_direction() != facing);
                !backwards)
                return backwards;
            (*body)->set_facing_direction(facing);
            (*body)->set_rotation(movement.rotation());
            if (auto equipped = npc.armor_->setup_humanoid(**body, npc.force_nude()); !equipped)
                return std::unexpected(std::move(equipped.error()));
        }
        auto usable = npc.can_use_tool_();
        if (!usable)
            return std::unexpected(std::move(usable.error()));
        if (!live(npc))
            return {};
        npc.tools_->suppress_items(!*usable);
        if (auto tools = npc.tools_->tick(dt, npc.shifting_.get(), {}); !tools)
            return std::unexpected(std::move(tools.error()));
        if (!live(npc))
            return {};
        // Tool scripts may replace the humanoid. Never animate the old body.
        auto body = npc.humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        auto aim = npc.aim_position();
        if (!aim)
            return std::unexpected(std::move(aim.error()));
        auto facing = npc.tools_->setup_humanoid_hand_items(**body, npc.position(), *aim);
        if (!facing)
            return std::unexpected(std::move(facing.error()));
        if (*facing)
            movement.control_face(**facing);
        return npc.update_humanoid_directives_();
    }

    Result pose(Npc& npc) const {
        // Movement can release the seat. Only masters derive the next pose;
        // replicas keep the humanoid state delivered by interpolation.
        auto body = npc.humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        if (!is<LoungeAnchor>(movement.entity_anchor())) {
            if (auto state = (*body)->set_state(locomotion(movement)); !state)
                return state;
        }
        if (npc.emoteCooldownTimer_.tick(dt))
            npc.emoteState_ = HumanoidEmote::Idle;
        npc.dance_.tick(dt);
        if (npc.chatMessageUpdated_) {
            auto state = EmoteProcessor::detect_chat_emote(npc.root(), npc.chatMessage_.get());
            if (!state)
                return std::unexpected(std::move(state.error()));
            if (*state != HumanoidEmote::Idle) {
                if (auto emote = npc.add_emote_(*state); !emote)
                    return emote;
            }
            npc.chatMessageUpdated_ = false;
        }
        if (npc.blinkCooldownTimer_.tick(dt)) {
            auto interval =
                npc.root().random().uniform_float(npc.blinkInterval_[0], npc.blinkInterval_[1]);
            if (!interval)
                return std::unexpected(std::move(interval.error()));
            npc.blinkCooldownTimer_ = GameTimer(*interval);
            if (npc.emoteState_ == HumanoidEmote::Idle) {
                if (auto blink = npc.add_emote_(HumanoidEmote::Blink); !blink)
                    return blink;
            }
        }
        if (auto emote = (*body)->set_emote_state(npc.emoteState_); !emote)
            return emote;
        return (*body)->set_dance(npc.dance_.name);
    }

    template <typename Actor>
    Result present(Actor& actor, bool master) const {
        constexpr bool npc = std::same_as<Actor, Npc>;
        if constexpr (npc) {
            if (auto equipped = equipment(actor); !equipped || !live(actor))
                return equipped;
        }
        auto world = actor.world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        bool const client = world->get().is_client();
        std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>> target;
        if (client) {
            if constexpr (npc)
                target = actor.humanoidDynamicTarget_;
            else
                target = actor.networkedAnimatorDynamicTarget_;
        }
        count(&Work::animations);
        if constexpr (npc) {
            auto body = actor.humanoid();
            if (!body)
                return std::unexpected(std::move(body.error()));
            if (auto animated = (*body)->animate(dt, target); !animated)
                return std::unexpected(std::move(animated.error()));
        } else {
            if (auto animated = actor.networkedAnimator_->update(dt, target); !animated)
                return animated;
        }
        if (target) {
            target->get().update_position(actor.position());
            auto scripted = recover_lua_script_error(actor.scriptedAnimator_.update());
            if (!scripted)
                return std::unexpected(std::move(scripted.error()));
            if (!live(actor))
                return {};
        }
        if constexpr (npc) {
            if (master) {
                if (auto applied = pose(actor); !applied)
                    return applied;
            }
        }
        if (client) {
            auto& log = actor.root().spatial_logger();
            if (log.observed())
                log.log_poly("world", movement.collision_body(),
                             npc ? Vec4B{0, 255, 0, 255} : Vec4B{255, 0, 0, 255});
        }
        return {};
    }

    template <typename Actor>
    Result advance(Actor& actor) const {
        movement.set_timestep(dt);
        bool const master = actor.is_master();
        if (master) {
            performance::counter(performance::Metric::ActorMasters, 1);
            if (auto decision = decide(actor); !decision || !live(actor))
                return decision;
            {
                performance::Span timing(performance::Metric::ActorMotion);
                if (auto moved = movement.tick_master(dt); !moved || !live(actor))
                    return moved;
            }
            if (auto updated = status.tick_master(dt); !updated || !live(actor))
                return updated;
        } else {
            count(&Work::replicas);
            if (auto synced = actor.netGroup_.tick_net_interpolation(dt); !synced || !live(actor))
                return synced;
            if constexpr (std::same_as<Actor, Npc>) {
                if (auto moved = movement.tick_slave(dt); !moved || !live(actor))
                    return moved;
            }
            if (auto updated = actor.statusController_->tick_slave(dt); !updated || !live(actor))
                return updated;
        }
        if (auto emitted = effects(actor); !emitted || !live(actor))
            return emitted;
        // Replica monster emitters sample the previous position, unlike NPCs.
        if constexpr (std::same_as<Actor, Monster>) {
            if (!master) {
                if (auto moved = movement.tick_slave(dt); !moved || !live(actor))
                    return moved;
            }
        }
        return present(actor, master);
    }
};

Result ActorSystem::update_registered(EntityRegistry const& registry, EntityHandle handle,
                                      Entity& entity, float dt, std::uint64_t step) {
    auto type = entity.entity_type();
    if (type == EntityType::Npc || type == EntityType::Monster) {
        if (auto row = registry.get<ActorEntity::Activity>(handle)) {
            auto const& binding = row->get();
            Turn turn{binding.movement.get(), binding.status, dt,
                      Turn::Registration{registry, handle}};
            if (auto npc = std::get_if<std::reference_wrapper<Npc>>(&binding.native))
                return turn.advance(npc->get());
            if (auto monster = std::get_if<std::reference_wrapper<Monster>>(&binding.native))
                return turn.advance(monster->get());
        }
    }
    return entity.update(dt, step);
}

Result ActorSystem::update(Npc& npc, float dt) {
    if (!npc.in_world())
        return {};
    return Turn{*npc.movementController_, npc.statusController_->component(), dt}.advance(npc);
}

Result ActorSystem::update(Monster& monster, float dt) {
    if (!monster.in_world())
        return {};
    return Turn{*monster.movementController_, monster.statusController_->component(), dt}.advance(
        monster);
}
}  // namespace Star
