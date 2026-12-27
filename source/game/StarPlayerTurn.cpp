import std;
import star.actor_system;
import star.actor_movement_controller;
import star.algorithm;
import star.armor_wearer;
import star.armors;
import star.casting;
import star.color;
import star.damage;
import star.effect_emitter;
import star.emote_processor;
import star.entity;
import star.fireable_item;
import star.format;
import star.game_timers;
import star.game_types;
import star.humanoid;
import star.inspection_tool;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.list;
import star.logging;
import star.map;
import star.lounging_entities;
import star.lua;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.lua_components;
import star.matrix3;
import star.networked_animator;
import star.player;
import star.player_companions;
import star.player_deployment;
import star.player_factory;
import star.player_inventory;
import star.player_log;
import star.player_tech;
import star.player_types;
import star.quest_manager;
import star.random;
import star.root;
import star.set;
import star.songbook;
import star.status_controller;
import star.string;
import star.tech_controller;
import star.tool_user;
import star.vector;
import star.world;
import star.world_geometry;

namespace Star {
namespace {
using Result = std::expected<void, StarException>;
using State = Player::State;

Result burst_player_effect(Root& root, NetworkedAnimator& animator, String const& name) {
    auto burst = animator.burst_particle_emitter(name);
    if (burst || !burst.error().is<MapException>() || burst.error().has_related_error())
        return burst;
    return root.logger().warn_exception(
        "Skipping player burst", burst.error().with_context(Star::format("Emitter '{}'", name)));
}

std::expected<void, StarException>
apply_lounge_cosmetic_overrides(Root& root, JsonObject const& overrides, ArmorWearer& armor) {
    std::shared_ptr<ItemDatabase const> itemDatabase;
    auto apply = [&]<std::derived_from<ArmorItem> Armor>(std::string_view key, EquipmentSlot slot)
        -> std::expected<void, StarException> {
        auto entry = overrides.find(key);
        if (entry == overrides.end())
            return {};
        if (!itemDatabase) {
            auto acquired = root.content().get<ItemDatabase>();
            if (!acquired)
                return std::unexpected(std::move(acquired.error()));
            itemDatabase = std::move(*acquired);
        }
        auto descriptor = ItemDescriptor::create(entry->second);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        auto item = itemDatabase->item(std::move(*descriptor));
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (PlayerInventory::item_allowed_as_equipment(*item, slot))
            armor.set_item(static_cast<std::uint8_t>(slot), as<Armor>(std::move(*item)));
        return {};
    };

    if (auto result = apply.operator()<HeadArmor>("head", EquipmentSlot::HeadCosmetic); !result)
        return result;
    if (auto result = apply.operator()<ChestArmor>("chest", EquipmentSlot::ChestCosmetic); !result)
        return result;
    if (auto result = apply.operator()<LegsArmor>("legs", EquipmentSlot::LegsCosmetic); !result)
        return result;
    return apply.operator()<BackArmor>("back", EquipmentSlot::BackCosmetic);
}

LoungeControl seat_control(MoveControlType move) {
    switch (move) {
        case MoveControlType::Left:
            return LoungeControl::Left;
        case MoveControlType::Right:
            return LoungeControl::Right;
        case MoveControlType::Up:
            return LoungeControl::Up;
        case MoveControlType::Down:
            return LoungeControl::Down;
        case MoveControlType::Jump:
            return LoungeControl::Jump;
    }
    std::unreachable();
}

Humanoid::State tech_pose(TechController::ParentState state) {
    using enum TechController::ParentState;
    switch (state) {
        case Stand:
            return Humanoid::Idle;
        case Fly:
            return Humanoid::Jump;
        case Fall:
            return Humanoid::Fall;
        case Sit:
            return Humanoid::Sit;
        case Lay:
            return Humanoid::Lay;
        case Duck:
            return Humanoid::Duck;
        case Walk:
            return Humanoid::Walk;
        case Run:
            return Humanoid::Run;
        case Swim:
            return Humanoid::Swim;
        case SwimIdle:
            return Humanoid::SwimIdle;
    }
    std::unreachable();
}

}  // namespace

// A player owns the input and script sessions even when another local player
// has focus. Never look up the main player while executing a registered turn.
struct ActorSystem::PlayerTurn : Turn {
    Player& p;
    World& world;
    bool master;
    bool client;

    bool active() const {
        return live(p);
    }

    Result advance_timers() const {
        if (p.emoteCooldownTimer_.tick(dt))
            p.emoteState_ = HumanoidEmote::Idle;
        p.dance_.tick(dt);

        if (p.chatMessageUpdated_) {
            auto state = EmoteProcessor::detect_chat_emote(p.root(), p.chatMessage_);
            if (!state)
                return std::unexpected(std::move(state.error()));
            if (*state != HumanoidEmote::Idle)
                p.add_emote(*state);
            p.chatMessageUpdated_ = false;
        }

        if (p.blinkCooldownTimer_.tick(dt)) {
            auto const& range = p.config_->blinkInterval;
            auto blinkIntervalResult = p.root().random().uniform_float(range[0], range[1]);
            if (!blinkIntervalResult)
                return std::unexpected(std::move(blinkIntervalResult.error()));
            auto blinkInterval = std::move(*blinkIntervalResult);
            p.blinkCooldownTimer_ = GameTimer(blinkInterval);
            auto loungeAnchor = as<LoungeAnchor>(movement.entity_anchor());
            if (p.emoteState_ == HumanoidEmote::Idle && (!loungeAnchor || !loungeAnchor->emote))
                p.add_emote(HumanoidEmote::Blink);
        }

        p.lastDamagedOtherTimer_ += dt;

        if (movement.zero_g())
            movement.control_parameters(p.config_->zeroGMovementParameters);

        if (p.is_teleporting()) {
            p.teleportTimer_ -= dt;
            if (p.teleportTimer_ <= 0 && p.state_ == State::TeleportIn) {
                p.state_ = State::Idle;
                if (auto result = burst_player_effect(p.root(), *p.effectsAnimator_,
                                                      p.teleportAnimationType_ + "Burst");
                    !result)
                    return result;
            }
        }
        return {};
    }

    Result steer_seat() const {
        auto anchor = movement.anchor_state();
        if (!anchor)
            return std::unexpected(PlayerException("Player lounge anchor has no anchor state"));
        auto seat = world.get<LoungeableEntity>(anchor->entityId);
        if (!seat)
            return {};
        auto index = anchor->positionIndex;
        for (auto move : p.controls_.moves) {
            if (auto r = seat->lounge_control(index, seat_control(move)); !r || !active())
                return r;
        }
        if (p.tools_->firing_primary()) {
            if (auto r = seat->lounge_control(index, LoungeControl::PrimaryFire); !r || !active())
                return r;
        }
        if (p.tools_->firing_alt()) {
            if (auto r = seat->lounge_control(index, LoungeControl::AltFire); !r || !active())
                return r;
        }
        if (p.controls_.shifting) {
            if (auto r = seat->lounge_control(index, LoungeControl::Walk); !r || !active())
                return r;
        }
        return seat->lounge_aim(index, p.aimPosition_);
    }

    Result controls() const {
        auto& input = p.controls_;
        auto& tech = *p.techController_;
        bool run = !input.shifting && !p.statusController_->stat_positive("encumberance");
        float x = input.axis.x();
        if (x != 0 && !input.moves.contains(MoveControlType::Left) &&
            !input.moves.contains(MoveControlType::Right)) {
            input.moves.insert(x < 0 ? MoveControlType::Left : MoveControlType::Right);
            movement.set_move_speed_multiplier(std::clamp(std::abs(x), 0.f, 1.f));
        } else {
            movement.set_move_speed_multiplier(1.f);
        }
        bool walkable = true;
        auto restrict = [&](auto const& item) {
            if (auto weapon = as<FireableItem>(item); weapon && weapon->in_use()) {
                if (weapon->walk_while_firing())
                    run = false;
                if (weapon->stop_while_firing())
                    walkable = false;
            }
        };
        restrict(p.tools_->primary_hand_item());
        restrict(p.tools_->alt_hand_item());
        if (auto anchor = as<LoungeAnchor>(movement.entity_anchor());
            anchor && anchor->controllable) {
            if (auto r = steer_seat(); !r || !active())
                return r;
            walkable = false;
        }
        tech.set_should_run(run);
        if (!walkable)
            return {};
        for (auto move : input.moves) {
            switch (move) {
                case MoveControlType::Right:
                    tech.move_right();
                    break;
                case MoveControlType::Left:
                    tech.move_left();
                    break;
                case MoveControlType::Up:
                    tech.move_up();
                    break;
                case MoveControlType::Down:
                    tech.move_down();
                    break;
                case MoveControlType::Jump:
                    tech.jump();
                    break;
            }
        }
        if (p.state_ == State::Lounge && !input.moves.empty())
            return p.stop_lounging();
        return {};
    }

    Result lounge() const {
        auto conflict = p.in_conflicting_lounge_anchor();
        if (!conflict)
            return std::unexpected(std::move(conflict.error()));
        if (*conflict) {
            if (auto reset = movement.reset_anchor_state(); !reset || !active())
                return reset;
        }
        if (p.state_ != State::Lounge) {
            if (auto reset = movement.reset_anchor_state(); !reset || !active())
                return reset;
            return p.statusController_->set_persistent_effects("lounging", {});
        }
        auto seat = as<LoungeAnchor>(movement.entity_anchor());
        if (!seat) {
            p.state_ = State::Idle;
            return movement.reset_anchor_state();
        }
        if (auto r = p.statusController_->set_persistent_effects("lounging", seat->statusEffects);
            !r || !active())
            return r;
        if (auto r = p.add_effect_emitters(seat->effectEmitters); !r)
            return r;
        if (seat->emote) {
            if (auto r = p.request_emote(*seat->emote); !r)
                return r;
        }
        // Inventory cosmetics have already been restored by refresh_equipment.
        if (!seat->armorCosmeticOverrides.empty())
            return apply_lounge_cosmetic_overrides(p.root(), seat->armorCosmeticOverrides,
                                                   *p.armor_);
        return {};
    }

    Result prepare_motion() const {
        if (auto r = controls(); !r || !active())
            return r;
        if (auto r = p.questManager_->update(dt); !r || !active())
            return r;
        if (auto r = p.companions_->update(dt); !r || !active())
            return r;
        if (auto r = p.deployment_->update(dt, p.position()); !r || !active())
            return r;
        p.controls_.admit_use();
        if (auto r = p.inventory_->cleanup(); !r || !active())
            return r;
        if (auto r = p.refresh_equipment(); !r || !active())
            return r;
        if (auto r = lounge(); !r || !active())
            return r;
        if (!p.force_nude()) {
            if (auto r = p.armor_->effects(*p.effectEmitter_); !r)
                return std::unexpected(std::move(r.error()));
        }
        return p.tools_->effects(*p.effectEmitter_);
    }

    Result move_and_script() const {
        // Keep the wrapped aim vector through local prediction. Tech and generic
        // scripts observe the new origin and may replace aim before tools run.
        auto aim = world.geometry().diff(p.aimPosition_, p.position());
        if (auto moved = move_master(); !moved || !active())
            return moved;
        p.aimPosition_ = p.position() + aim;
        if (auto tech = p.techController_->tick_master(dt); !tech || !active())
            return tech;
        for (auto&& [name, script] : p.genericScriptContexts_) {
            if (auto r = recover_lua_script_error(script->update(script->update_dt(dt))); !r)
                return std::unexpected(std::move(r.error()));
            if (!active())
                return {};
        }
        return {};
    }

    Result interact() const {
        if (!p.controls_.useReady)
            return {};
        auto anchor = as<LoungeAnchor>(movement.entity_anchor());
        bool available = p.can_use_tool();
        if (anchor && (!available || anchor->controllable)) {
            if (auto reset = movement.reset_anchor_state(); !reset || !active())
                return reset;
        } else if (available) {
            auto target = p.best_interaction_entity(true);
            if (!target)
                return std::unexpected(std::move(target.error()));
            if (!active())
                return {};
            if (*target) {
                if (auto r = p.dispatch_use_interaction_(*target); !r || !active())
                    return r;
            }
        }
        p.controls_.useReady = false;
        return {};
    }

    Result resources() const {
        auto& controller = *p.statusController_;
        if (auto r = synchronize_equipment_status_effects(*p.armor_, *p.tools_, controller);
            !r || !active())
            return r;
        if (auto r = p.techController_->sync_equipped_tech(p.techs_.equipped_techs());
            !r || !active())
            return r;
        if (!p.is_dead()) {
            if (auto r = status.tick_master(dt); !r || !active())
                return r;
        }
        if (!p.modeConfig_.hunger) {
            if (auto r = controller.reset_resource("food"); !r)
                return r;
        }
        if (!(controller.actor_resource(StatusController::ActorResource::Food) > 0.f))
            return controller.set_persistent_effects("hunger", p.config_->foodEmptyStatusEffects);
        auto food = controller.resource_percentage("food");
        if (!food)
            return std::unexpected(std::move(food.error()));
        if (food->value_or(0.f) <= p.config_->foodLowThreshold)
            return controller.set_persistent_effects("hunger", p.config_->foodLowStatusEffects);
        return controller.set_persistent_effects("hunger", {});
    }

    void advance_radio() const {
        auto retained = p.delayedRadioMessages_.begin();
        auto const end = p.delayedRadioMessages_.end();
        for (auto entry = retained; entry != end; ++entry) {
            auto& [timer, message] = *entry;
            if (timer.tick(dt)) {
                p.enqueue_radio_message_(std::move(message));
            } else {
                if (retained != entry)
                    *retained = std::move(*entry);
                ++retained;
            }
        }
        if (retained != end)
            p.delayedRadioMessages_.erase(retained, end);
    }

    Result master_tick() const {
        if (auto r = advance_timers(); !r || !active())
            return r;
        if (!p.is_teleporting()) {
            if (auto r = prepare_motion(); !r || !active())
                return r;
            if (auto r = move_and_script(); !r || !active())
                return r;
            if (auto r = interact(); !r || !active())
                return r;
            if (auto r = resources(); !r || !active())
                return r;
            advance_radio();
        }
        if (p.isAdmin_) {
            for (auto const& name :
                 {String("health"), String("energy"), String("food"), String("breath")}) {
                if (auto r = p.statusController_->reset_resource(name); !r)
                    return r;
            }
        }
        p.log_.add_play_time(p.root().timing().time_step());
        if (p.ageItemsTimer_.wrap_tick(dt)) {
            auto items = p.root().content().get<ItemDatabase>();
            if (!items)
                return std::unexpected(std::move(items.error()));
            auto aged = p.inventory_->for_each_item(
                [&](InventorySlot const&, std::shared_ptr<Item>& item) -> Result {
                    if (auto r = (*items)->age_item(item, p.ageItemsTimer_.duration); !r)
                        return std::unexpected(std::move(r.error()));
                    return {};
                });
            if (!aged || !active())
                return aged;
        }
        return {};
    }

    std::expected<bool, StarException> scan() const {
        auto scans = p.inspectionDelivery_.deliver(
            [&](InspectionTool::ScanEvent const& event) -> Result {
                auto dispatched =
                    p.questManager_->receive_message("objectScanned", true,
                                                     {event.objectName, event.entityId});
                if (!dispatched)
                    return std::unexpected(std::move(dispatched.error()));
                return {};
            },
            [&](String const& name) { p.log_.add_scanned_object(name); },
            [&](String const& message) {
                return p.add_chat_message(message,
                                          JsonObject{
                                              {"message",
                                               JsonObject{{"context",
                                                           JsonObject{{"mode", "RadioMessage"}}},
                                                          {"fromConnection", world.connection()},
                                                          {"text", message}}}});
            });
        if (!scans || !*scans || !active())
            return scans;
        auto objects = p.questManager_->interesting_objects();
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        p.interestingObjects_ = std::move(*objects);
        return true;
    }

    Result replica_tick() const {
        if (auto r = p.netGroup_.tick_net_interpolation(dt); !r || !active())
            return r;
        if (auto r = movement.tick_slave(dt); !r || !active())
            return r;
        if (auto r = p.techController_->tick_slave(dt); !r || !active())
            return r;
        return p.statusController_->tick_slave(dt);
    }

    Result dance(bool suppressed) const {
        auto anchor = as<LoungeAnchor>(movement.entity_anchor());
        auto body = p.humanoid();
        if (anchor && anchor->dance)
            return body->set_dance(*anchor->dance);
        if (p.dance_.name)
            return body->set_dance(p.dance_.name);
        if (suppressed || (!p.tools_->primary_hand_item() && !p.tools_->alt_hand_item())) {
            auto ended = body->dance_cyclic_or_ended();
            if (!ended)
                return std::unexpected(std::move(ended.error()));
            if (!*ended && !movement.running())
                return {};
        }
        return body->set_dance({});
    }

    Result tools() const {
        p.movementAnimationState_ =
            master && p.movement_pose_allowed_() ? p.controls_.pose : std::nullopt;
        p.humanoid()->set_rotation(movement.rotation());
        bool suppressed = !p.can_use_tool();
        if (auto r = dance(suppressed); !r)
            return r;
        p.tools_->suppress_items(suppressed);
        auto r = p.tools_->tick(dt, p.controls_.shifting, p.controls_.moves);
        // Take scans even on a tool error, before a refresh can detach the item.
        if (master && active()) {
            for (auto const& item : {p.tools_->primary_hand_item(), p.tools_->alt_hand_item()}) {
                if (auto scanner = as<InspectionTool>(item))
                    p.inspectionDelivery_.append(scanner->take_inspection_results());
            }
        }
        return r;
    }

    Result hands(Direction& facing) const {
        auto body = p.humanoid();
        auto direction = p.tools_->setup_humanoid_hand_items(*body, p.position(), p.aimPosition_);
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        if (!p.lounging_in() && *direction) {
            facing = **direction;
            movement.control_face(facing);
        }
        body->set_facing_direction(facing);
        auto moving = movement.moving_direction();
        if (p.movementAnimationState_) {
            auto tangent = Vec2F::with_angle(movement.rotation());
            auto velocity = movement.velocity();
            float speed = velocity.x() * tangent.x() + velocity.y() * tangent.y();
            moving = speed == 0.f ? facing : speed < 0.f ? Direction::Left : Direction::Right;
        }
        if (master)
            movement.set_network_moving_direction(p.movementAnimationState_ ? std::optional(moving)
                                                                            : std::nullopt);
        if (auto r = body->set_moving_backwards(facing != moving); !r)
            return r;
        return p.refresh_humanoid();
    }

    Result transition() const {
        State oldState = p.state_;

        if (movement.zero_g()) {
            if (movement.flying())
                p.state_ = State::Swim;
            else if (p.state_ != State::Lounge)
                p.state_ = State::SwimIdle;
        } else if (movement.ground_movement()) {
            if (movement.running()) {
                p.state_ = State::Run;
            } else if (movement.walking()) {
                p.state_ = State::Walk;
            } else if (movement.crouching()) {
                p.state_ = State::Crouch;
            } else {
                if (p.state_ != State::Lounge)
                    p.state_ = State::Idle;
            }
        } else if (movement.liquid_movement()) {
            if (movement.jumping()) {
                p.state_ = State::Swim;
            } else {
                if (p.state_ != State::Lounge)
                    p.state_ = State::SwimIdle;
            }
        } else {
            if (movement.jumping()) {
                p.state_ = State::Jump;
            } else {
                if (movement.falling()) {
                    p.state_ = State::Fall;
                }
                if (movement.velocity()[1] > 0) {
                    if (p.state_ != State::Lounge)
                        p.state_ = State::Jump;
                }
            }
        }

        if (p.controls_.axis.x() != 0.0f && (p.state_ == State::Run))
            p.state_ = std::abs(p.controls_.axis.x()) > 0.5f ? State::Run : State::Walk;

        if (p.state_ == State::Jump && (oldState == State::Idle || oldState == State::Run ||
                                        oldState == State::Walk || oldState == State::Crouch)) {
            if (auto result = burst_player_effect(p.root(), *p.effectsAnimator_, "jump"); !result)
                return result;
        }

        if (!movement.is_null_colliding()) {
            if (oldState == State::Fall && oldState != p.state_ && p.state_ != State::Swim &&
                p.state_ != State::SwimIdle && p.state_ != State::Jump) {
                if (auto result = burst_player_effect(p.root(), *p.effectsAnimator_, "landing");
                    !result)
                    return result;
                p.landedNetState_.trigger();
                p.landingNoisePending_ = true;
            }
        }
        return {};
    }

    std::optional<Humanoid::State> pose() const {
        if (auto state = p.techController_->parent_state())
            return tech_pose(*state);
        switch (p.movementAnimationState_.value_or(p.state_)) {
            case State::Idle:
                return Humanoid::Idle;
            case State::Walk:
                return Humanoid::Walk;
            case State::Run:
                return Humanoid::Run;
            case State::Jump:
                return Humanoid::Jump;
            case State::Fall:
                return Humanoid::Fall;
            case State::Crouch:
                return Humanoid::Duck;
            case State::Swim:
                return Humanoid::Swim;
            case State::SwimIdle:
                return Humanoid::SwimIdle;
            case State::Lounge:
                if (auto anchor = as<LoungeAnchor>(movement.entity_anchor())) {
                    switch (anchor->orientation) {
                        case LoungeOrientation::Sit:
                            return Humanoid::Sit;
                        case LoungeOrientation::Lay:
                            return Humanoid::Lay;
                        case LoungeOrientation::Stand:
                            return Humanoid::Idle;
                        case LoungeOrientation::None:
                            break;
                    }
                }
                break;
            case State::TeleportIn:
            case State::TeleportOut:
                break;
        }
        return {};
    }

    Result animate(Direction facing) const {
        if (p.effectsAnimator_->has_transformation_group("flip")) {
            auto scale = Mat3F::scaling(Vec2F(facing == Direction::Right ? 1.f : -1.f, 1.f));
            if (auto r = p.effectsAnimator_->set_transformation_group("flip", scale); !r)
                return r;
        }
        // Footsteps sample the previous physical state, not a requested pose.
        if ((p.state_ == State::Walk || p.state_ == State::Run) &&
            (p.footstepTimer_ += dt) > p.config_->footstepTiming) {
            p.footstepPending_ = true;
            p.footstepTimer_ = 0.f;
        }
        std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>> target;
        if (client)
            target = p.effectsAnimatorDynamicTarget_;
        if (auto r = p.effectsAnimator_->update(dt, target); !r)
            return r;
        if (client)
            target->get().update_position(p.position() + p.techController_->parent_offset());
        if (p.is_teleporting())
            return {};
        if (master) {
            if (auto r = transition(); !r)
                return r;
        }
        if (auto r = p.update_humanoid_directives_(); !r)
            return r;
        if (client)
            target = p.humanoidDynamicTarget_;
        if (auto r = p.humanoid()->animate(dt, target); !r)
            return r;
        if (client)
            target->get().update_position(p.position() + p.techController_->parent_offset());
        if (auto r = recover_lua_script_error(p.scriptedAnimator_.update()); !r)
            return std::unexpected(std::move(r.error()));
        if (!active())
            return {};
        auto body = p.humanoid();
        if (auto state = pose()) {
            if (auto r = body->set_state(*state); !r)
                return r;
        }
        if (auto r = body->set_emote_state(p.emoteState_); !r)
            return r;
        return body->prepare_animator_pose();
    }

    Result publish_damage() const {
        auto sources = p.tools_->damage_sources();
        if (!sources)
            return std::unexpected(std::move(sources.error()));
        p.damageSources_ = std::move(*sources);
        for (auto& source : p.damageSources_) {
            source.sourceEntityId = p.entity_id();
            source.team = p.get_team();
        }
        return {};
    }

    Result effects(Direction facing) const {
        if (auto r = p.songbook_->update(*p.entity_mode(), world); !r)
            return r;
        auto& emitter = *p.effectEmitter_;
        if (emitter.needs_source_positions()) {
            auto origin = p.position();
            emitter.set_source_position("normal", origin);
            auto bind = [&](String name, std::expected<Vec2F, StarException> offset) -> Result {
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                emitter.set_source_position(std::move(name), *offset + origin);
                return {};
            };
            if (auto r = bind("mouth", p.mouth_offset(true)); !r)
                return r;
            if (auto r = bind("feet", p.feet_offset()); !r)
                return r;
            if (auto r = bind("headArmor", p.head_armor_offset()); !r)
                return r;
            if (auto r = bind("chestArmor", p.chest_armor_offset()); !r)
                return r;
            if (auto r = bind("legsArmor", p.legs_armor_offset()); !r)
                return r;
            if (auto r = bind("backArmor", p.back_armor_offset()); !r)
                return r;
            if (auto r = bind("primary", p.hand_position(ToolHand::Primary)); !r)
                return r;
            if (auto r = bind("alt", p.hand_position(ToolHand::Alt)); !r)
                return r;
            emitter.set_direction(facing);
        }
        return emitter.tick(dt, *p.entity_mode());
    }

    std::expected<float, StarException> local_head_rotation() const {
        auto enabled = p.root().humanoid_head_rotation_enabled();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        auto body = p.humanoid();
        if (!*enabled || !(body->hand_holding_item(ToolHand::Primary) ||
                           body->hand_holding_item(ToolHand::Alt) || body->dance()))
            return 0.f;
        String const key = "disableHeadRotation";
        auto property = p.statusController_->status_property(key);
        if (property.is_type(Json::Type::Bool)) {
            auto disabled = property.as<bool>();
            if (!disabled)
                return std::unexpected(std::move(disabled.error()));
            if (*disabled)
                return 0.f;
        }
        for (auto const& item : {p.tools_->primary_hand_item(), p.tools_->alt_hand_item()}) {
            if (!item)
                continue;
            auto disabled = item->instance_value(key);
            if (!disabled)
                return std::unexpected(std::move(disabled.error()));
            if (bool(*disabled))
                return 0.f;
        }
        auto mouth = p.mouth_position();
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        auto diff = world.geometry().diff(p.aimPosition_, *mouth);
        diff.set_x(std::abs(diff.x()));
        return diff.angle() * .25f * numerical_direction(body->facing_direction());
    }

    Result head() const {
        if (!master) {
            auto property = p.get_secret_property("humanoid.headRotation");
            if (!property)
                return std::unexpected(std::move(property.error()));
            if (property->is_type(Json::Type::Float)) {
                auto rotation = property->as<float>();
                if (!rotation)
                    return std::unexpected(std::move(rotation.error()));
                p.humanoid()->set_head_rotation(*rotation);
                return {};
            }
        }
        // Legacy peers have no rotation property: derive it from their aim.
        auto rotation = local_head_rotation();
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        p.humanoid()->set_head_rotation(*rotation);
        if (master)
            return p.set_secret_property("humanoid.headRotation", *rotation);
        return {};
    }

    Result run() const {
        movement.set_timestep(dt);
        p.controls_.begin_tick();
        if (master) {
            if (auto r = master_tick(); !r || !active())
                return r;
            auto delivered = scan();
            if (!delivered)
                return std::unexpected(std::move(delivered.error()));
            if (!*delivered || !active())
                return {};
        } else {
            if (auto r = replica_tick(); !r || !active())
                return r;
        }
        if (auto r = tools(); !r || !active())
            return r;
        auto facing = movement.facing_direction();
        if (auto r = hands(facing); !r || !active())
            return r;
        if (auto r = animate(facing); !r || !active())
            return r;
        if (auto r = publish_damage(); !r)
            return r;
        if (auto r = effects(facing); !r || !active())
            return r;
        if (client) {
            if (auto r = head(); !r)
                return r;
        }
        if (master) {
            for (auto&& [name, script] : p.genericScriptContexts_) {
                if (auto r = recover_lua_script_error(script->invoke("postUpdate")); !r)
                    return std::unexpected(std::move(r.error()));
                if (!active())
                    return {};
            }
        }
        p.controls_.moves.clear();
        if (client) {
            auto& logger = p.root().spatial_logger();
            if (logger.observed())
                logger.log_poly("world", movement.collision_body(),
                                (master ? Color::PALETTE_ORANGE : Color::PALETTE_YELLOW).to_rgba());
        }
        return {};
    }
};

Result ActorSystem::Turn::advance(Player& player) const {
    // An objectScanned handler can synchronously run another update or retire
    // its own world. Never run past the pending delivery in the nested call.
    if (player.inspectionDelivery_.delivering())
        return {};
    auto world = player.world();
    if (!world)
        return std::unexpected(std::move(world.error()));
    return PlayerTurn{*this, player, world->get(), player.is_master(), world->get().is_client()}
        .run();
}
}  // namespace Star
