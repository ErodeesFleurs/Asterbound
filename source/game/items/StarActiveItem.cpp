import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.poly;
import star.strong_typedef;
import star.bi_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.rpc_promise;
import star.a_star;
import std;
import star.format;
import star.lua;
import star.data_stream_extra;
import star.set;
import star.string;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.ordered_set;

import star.lua_root;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.drawable;
import star.item;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.durability_item;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.uuid;
import star.humanoid;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.radio_message_database;
import star.player;
import star.emote_entity;

import star.active_item;
import star.networked_animator_lua_bindings;
import star.item_lua_bindings;
import star.status_controller_lua_bindings;
import star.player_lua_bindings;
import star.entity_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.config_lua_bindings;

import star.line;
import star.math_common;
import star.interpolation;
import star.algorithm;
namespace Star {
namespace {
std::expected<Vec2F, StarException> active_hand_position(ToolUserEntity const& owner, ToolHand hand,
                                                         Direction facing, float angle,
                                                         Vec2F const& offset) {
    auto handOffset = owner.hand_offset(hand, facing);
    if (!handOffset)
        return std::unexpected(std::move(handOffset.error()));
    return owner.arm_position(hand, facing, angle, offset + *handOffset);
}
}  // namespace

std::expected<std::shared_ptr<ActiveItem>, StarException>
ActiveItem::create(Root& root, Json const& config, String const& directory,
                   Json const& parameters) {
    auto item = std::shared_ptr<ActiveItem>(new ActiveItem(root));
    auto initialized = item->initialize(config, directory, parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto animationValue = item->instance_value("animation");
    if (!animationValue)
        return std::unexpected(std::move(animationValue.error()));
    auto animationConfig = (*assets)->fetch_json(*animationValue, directory);
    if (!animationConfig)
        return std::unexpected(std::move(animationConfig.error()));
    auto custom = item->instance_value("animationCustom");
    if (!custom)
        return std::unexpected(std::move(custom.error()));
    if (*custom)
        animationConfig = json_merge(*animationConfig, *custom);
    auto animator = [&] {
        AssetReferenceScope reference((*assets)->reference_origin(*animationValue, directory));
        return NetworkedAnimator::create(root, *animationConfig, directory);
    }();
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    item->itemAnimator_ = std::move(*animator);
    auto parts =
        item->instance_value("animationParts", JsonObject()).and_then([](Json const& value) {
            return value.iterate_object();
        });
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    for (auto const& pair : *parts) {
        auto part = pair.second.as<String>();
        if (!part)
            return std::unexpected(std::move(part.error()));
        item->itemAnimator_->set_part_tag(pair.first, "partImage", *part);
    }
    auto animationParameters = config.get<JsonObject>("scriptedAnimationParameters", {});
    if (!animationParameters)
        return std::unexpected(std::move(animationParameters.error()));
    item->scriptedAnimationParameters_.reset(std::move(*animationParameters));
    for (NetElement& element : std::initializer_list<
             std::reference_wrapper<NetElement>>{*item->itemAnimator_, item->holdingItem_,
                                                 item->backArmFrame_, item->frontArmFrame_,
                                                 item->twoHandedGrip_, item->recoil_,
                                                 item->outsideOfHand_, item->armAngle_,
                                                 item->facingDirection_, item->damageSources_,
                                                 item->itemDamageSources_, item->shieldPolys_,
                                                 item->itemShieldPolys_, item->forceRegions_,
                                                 item->itemForceRegions_}) {
        auto added = item->add_net_element(element);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    auto parametersAdded = item->add_net_element(item->scriptedAnimationParameters_, false);
    if (!parametersAdded)
        return std::unexpected(std::move(parametersAdded.error()));
    item->holdingItem_.set(true);
    item->armAngle_.set_fixed_point_base(0.01f);
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> ActiveItem::clone() const {
    AssetReferenceScope reference(origin());
    return finish_clone(create(root(), config(), directory(), parameters()));
}

std::expected<void, StarException> ActiveItem::init(ToolUserEntity& owner, ToolHand hand) {
    EntityTraceScope trace("activeItem", name_ref().utf8());
    auto initialized = ToolUserItem::init(owner, hand);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    pose_.reset();
    snapPose_ = true;
    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    if (*mode == EntityMode::Master) {
        auto scripts = instance_value("scripts").and_then(json_decode<StringList>);
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        auto configured = script_.set_scripts(
            scripts->transformed([directory = directory()](String const& script) {
                return AssetPath::relative_to(directory, script);
            }));
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        auto delta = instance_value("scriptDelta", 1).and_then(&Json::as<std::uint64_t>);
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        script_.set_update_delta(*delta);
        twoHandedGrip_.set(two_handed());
        auto previousStorage = instance_value("scriptStorage");
        if (!previousStorage)
            return std::unexpected(std::move(previousStorage.error()));
        if (*previousStorage) {
            auto stored = previousStorage->as<JsonObject>().and_then(
                [&](JsonObject storage) { return script_.set_script_storage(std::move(storage)); });
            if (!stored)
                return std::unexpected(std::move(stored.error()));
        }
        auto activeCallbacks = make_active_item_callbacks_().and_then([&](LuaCallbacks callbacks) {
            return script_.add_callbacks("activeItem", std::move(callbacks));
        });
        if (!activeCallbacks)
            return std::unexpected(std::move(activeCallbacks.error()));
        auto itemCallbacks =
            lua_bindings::make_item_callbacks(*this).and_then([&](LuaCallbacks callbacks) {
                return script_.add_callbacks("item", std::move(callbacks));
            });
        if (!itemCallbacks)
            return std::unexpected(std::move(itemCallbacks.error()));
        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& defaultValue)
                                                    -> std::expected<Json, StarException> {
                return instance_value(name, defaultValue);
            }).and_then([&](LuaCallbacks callbacks) {
                return script_.add_callbacks("config", std::move(callbacks));
            });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        auto animatorCallbacks =
            lua_bindings::make_networked_animator_callbacks(*itemAnimator_)
                .and_then([&](LuaCallbacks callbacks) {
                    return script_.add_callbacks("animator", std::move(callbacks));
                });
        if (!animatorCallbacks)
            return std::unexpected(std::move(animatorCallbacks.error()));
        auto statusCallbacks =
            lua_bindings::make_status_controller_callbacks(owner.status_controller())
                .and_then([&](LuaCallbacks callbacks) {
                    return script_.add_callbacks("status", std::move(callbacks));
                });
        if (!statusCallbacks)
            return std::unexpected(std::move(statusCallbacks.error()));
        auto movementCallbacks = script_.add_actor_movement_callbacks(owner.movement_controller());
        if (!movementCallbacks)
            return std::unexpected(std::move(movementCallbacks.error()));
        if (auto player = as_ref<Player>(owner)) {
            auto playerCallbacks =
                lua_bindings::make_player_callbacks(root(), player->get())
                    .and_then([&](LuaCallbacks callbacks) {
                        return script_.add_callbacks("player", std::move(callbacks));
                    });
            if (!playerCallbacks)
                return std::unexpected(std::move(playerCallbacks.error()));
        }
        auto entityCallbacks =
            lua_bindings::make_entity_callbacks(owner).and_then([&](LuaCallbacks callbacks) {
                return script_.add_callbacks("entity", std::move(callbacks));
            });
        if (!entityCallbacks)
            return std::unexpected(std::move(entityCallbacks.error()));
        auto itemWorld = world();
        if (!itemWorld)
            return std::unexpected(std::move(itemWorld.error()));
        auto scriptInitialized =
            recover_lua_script_error(script_.init(itemWorld->get(), owner, projectileRevision_));
        if (!scriptInitialized)
            return std::unexpected(std::move(scriptInitialized.error()));
        currentFireMode_ = FireMode::None;
    }
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    if (itemWorld->get().is_client()) {
        auto animationScripts = instance_value("animationScripts");
        if (!animationScripts)
            return std::unexpected(std::move(animationScripts.error()));
        if (*animationScripts) {
            auto scripts = animationScripts->as<StringList>();
            if (!scripts)
                return std::unexpected(std::move(scripts.error()));
            auto configured = scriptedAnimator_.set_scripts(
                scripts->transformed([directory = directory()](String const& script) {
                    return AssetPath::relative_to(directory, script);
                }));
            if (!configured)
                return std::unexpected(std::move(configured.error()));
            auto delta = instance_value("animationDelta", 1).and_then(&Json::as<std::uint64_t>);
            if (!delta)
                return std::unexpected(std::move(delta.error()));
            scriptedAnimator_.set_update_delta(*delta);
            auto animationCallbacks =
                lua_bindings::
                    make_scripted_animator_callbacks(*itemAnimator_,
                                                     [this](String const& name,
                                                            Json const& defaultValue) -> Json {
                                                         return scriptedAnimationParameters_
                                                             .value(name, defaultValue);
                                                     })
                        .and_then([&](LuaCallbacks callbacks) {
                            return scriptedAnimator_.add_callbacks("animationConfig",
                                                                   std::move(callbacks));
                        });
            if (!animationCallbacks)
                return std::unexpected(std::move(animationCallbacks.error()));
            auto activeCallbacks =
                make_scripted_animation_callbacks_().and_then([&](LuaCallbacks callbacks) {
                    return scriptedAnimator_.add_callbacks("activeItemAnimation",
                                                           std::move(callbacks));
                });
            if (!activeCallbacks)
                return std::unexpected(std::move(activeCallbacks.error()));
            auto configCallbacks =
                lua_bindings::make_config_callbacks([this](String const& name,
                                                           Json const& defaultValue)
                                                        -> std::expected<Json, StarException> {
                    return instance_value(name, defaultValue);
                }).and_then([&](LuaCallbacks callbacks) {
                    return scriptedAnimator_.add_callbacks("config", std::move(callbacks));
                });
            if (!configCallbacks)
                return std::unexpected(std::move(configCallbacks.error()));
            auto animationInitialized =
                recover_lua_script_error(scriptedAnimator_.init(itemWorld->get(), owner));
            if (!animationInitialized)
                return std::unexpected(std::move(animationInitialized.error()));
        }
    }
    return {};
}

std::expected<void, StarException> ActiveItem::uninit() {
    EntityTraceScope trace("activeItem", name_ref().utf8());
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (error)
                *error = error->with_context(result.error().what());
            else
                error = std::move(result.error());
        }
    };
    auto mode = entity_mode();
    if (!mode) {
        remember(std::move(mode));
    } else if (*mode == EntityMode::Master) {
        remember(recover_lua_script_error(script_.uninit()));
        for (auto const& name :
             std::initializer_list<std::string_view>{"activeItem", "item", "config", "animator",
                                                     "status"})
            remember(script_.remove_callbacks(name));
        remember(script_.remove_actor_movement_callbacks());
        for (auto const& name : std::initializer_list<std::string_view>{"player", "entity"})
            remember(script_.remove_callbacks(name));
    }
    auto itemWorld = world();
    if (!itemWorld) {
        remember(std::move(itemWorld));
    } else if (itemWorld->get().is_client()) {
        auto animationScripts = instance_value("animationScripts");
        if (!animationScripts) {
            remember(std::move(animationScripts));
        } else if (*animationScripts) {
            remember(recover_lua_script_error(scriptedAnimator_.uninit()));
            for (auto const& name :
                 std::initializer_list<std::string_view>{"animationConfig", "activeItemAnimation",
                                                         "config"})
                remember(scriptedAnimator_.remove_callbacks(name));
        }
    }
    itemAnimatorDynamicTarget_.stop_audio();
    remember(ToolUserItem::uninit());
    activeAudio_.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> ActiveItem::update(float dt, FireMode fireMode, bool shifting,
                                                      HashSet<MoveControlType> const& moves) {
    EntityTraceScope trace("activeItem", name_ref().utf8());
    StringMap<bool> moveMap;
    for (auto move : moves) {
        auto name = enum_name<MOVE_CONTROL_TYPE_NAMES>(move);
        if (!name)
            return std::unexpected(std::move(name.error()));
        moveMap[String(*name)] = true;
    }
    auto mode = entity_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    bool const fireChanged = *mode == EntityMode::Master && fireMode != currentFireMode_;
    if (*mode == EntityMode::Master) {
        auto fireModeName = enum_name<FIRE_MODE_NAMES>(fireMode);
        if (!fireModeName)
            return std::unexpected(std::move(fireModeName.error()));
        if (fireChanged) {
            currentFireMode_ = fireMode;
            if (fireMode != FireMode::None) {
                auto activated = recover_lua_script_error(
                    script_.invoke("activate", *fireModeName, shifting, moveMap));
                if (!activated)
                    return std::unexpected(std::move(activated.error()));
            }
        }
        auto updated = recover_lua_script_error(
            script_.update(script_.update_dt(dt), *fireModeName, shifting, moveMap));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        auto retain = instance_value("retainScriptStorageInItem", false).and_then(&Json::as<bool>);
        if (!retain)
            return std::unexpected(std::move(retain.error()));
        if (*retain) {
            auto storage = script_.get_script_storage();
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            auto stored = set_instance_value("scriptStorage", *storage);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
        }
    }
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    bool isClient = itemWorld->get().is_client();
    auto animated =
        itemAnimator_->update(dt, isClient ? std::optional{std::ref(itemAnimatorDynamicTarget_)}
                                           : std::nullopt);
    if (!animated)
        return std::unexpected(std::move(animated.error()));
    if (isClient) {
        auto updated =
            recover_lua_script_error(scriptedAnimator_.update(scriptedAnimator_.update_dt(dt)));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    // Sample the complete authored pose on an action boundary. Scripts can also
    // change stance without starting an animation: don't sweep through a large
    // angular jump, but keep continuous aim (including wraparound) interpolated.
    constexpr float MAX_AIM_STEP = std::numbers::pi_v<float> / 12;
    HandPose next{arm_angle(),        itemAnimator_->pose_revision() + projectileRevision_,
                  facing_direction(), recoil(),
                  holding_item(),     two_handed_grip()};
    snapPose_ = !pose_ || fireChanged || next.revision != pose_->revision ||
                next.facing != pose_->facing || next.recoil != pose_->recoil ||
                next.holding != pose_->holding || next.twoHanded != pose_->twoHanded ||
                std::abs(angle_difference(pose_->angle, next.angle)) > MAX_AIM_STEP;
    previousAngle_ = snapPose_ ? next.angle : pose_->angle;
    pose_ = next;
    if (snapPose_ && isClient) {
        static std::atomic<std::uint64_t> nextEpoch{1};
        lightPoseEpoch_ = nextEpoch.fetch_add(1, std::memory_order_relaxed);
    }
    for (auto it = activeAudio_.begin(); it != activeAudio_.end();) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto position = hand_position_(it->second);
        if (!position)
            return std::unexpected(std::move(position.error()));
        it->first->set_position(itemOwner->get().position() + *position);
        if (it->first->finished())
            it = activeAudio_.erase(it);
        else
            ++it;
    }
    if (isClient && root().spatial_logger().observed()) {
        auto& logger = root().spatial_logger();
        auto shields = shield_polys();
        if (!shields)
            return std::unexpected(std::move(shields.error()));
        for (auto& shieldPoly : *shields) {
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            shieldPoly.translate(itemOwner->get().position());
            logger.log_poly("world", shieldPoly, {255, 255, 0, 255});
        }
        auto forces = force_regions();
        if (!forces)
            return std::unexpected(std::move(forces.error()));

        for (auto const& force : *forces) {
            std::visit(
                [&]<physics_force_region Region>(Region const& region) {
                    if constexpr (std::same_as<Region, RadialForceRegion>) {
                        logger.log_point("world", region.center, {155, 0, 255, 255});
                    } else {
                        logger.log_poly("world", region.region, {155, 0, 255, 255});
                        if constexpr (std::same_as<Region, GradientForceRegion>)
                            logger.log_line("world", region.gradient, {155, 0, 255, 255});
                    }
                },
                force);
        }
    }
    return {};
}

std::expected<List<DamageSource>, StarException> ActiveItem::damage_sources() const {
    List<DamageSource> damageSources = damageSources_.get();
    for (auto ds : itemDamageSources_.get()) {
        if (std::holds_alternative<PolyF>(ds.damageArea)) {
            auto& poly = std::get<PolyF>(ds.damageArea);
            poly.rotate(armAngle_.get());
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            if (itemOwner->get().facing_direction() == Direction::Left)
                poly.flip_horizontal(0.0f);
            auto position = hand_position_(Vec2F());
            if (!position)
                return std::unexpected(std::move(position.error()));
            poly.translate(*position);
        } else if (std::holds_alternative<Line2F>(ds.damageArea)) {
            auto& line = std::get<Line2F>(ds.damageArea);
            line.rotate(armAngle_.get());
            auto itemOwner = owner();
            if (!itemOwner)
                return std::unexpected(std::move(itemOwner.error()));
            if (itemOwner->get().facing_direction() == Direction::Left)
                line.flip_horizontal(0.0f);
            auto position = hand_position_(Vec2F());
            if (!position)
                return std::unexpected(std::move(position.error()));
            line.translate(*position);
        }
        damageSources.push_back(std::move(ds));
    }
    return damageSources;
}

std::expected<List<PolyF>, StarException> ActiveItem::shield_polys() const {
    List<PolyF> shieldPolys = shieldPolys_.get();
    for (auto sp : itemShieldPolys_.get()) {
        sp.rotate(armAngle_.get());
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        if (itemOwner->get().facing_direction() == Direction::Left)
            sp.flip_horizontal(0.0f);
        auto position = hand_position_(Vec2F());
        if (!position)
            return std::unexpected(std::move(position.error()));
        sp.translate(*position);
        shieldPolys.push_back(std::move(sp));
    }
    return shieldPolys;
}

std::expected<List<PhysicsForceRegion>, StarException> ActiveItem::force_regions() const {
    auto const& local = itemForceRegions_.get();
    auto const& world = forceRegions_.get();
    if (local.empty())
        return world;

    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemHand = hand();
    if (!itemHand)
        return std::unexpected(std::move(itemHand.error()));
    auto const& actor = itemOwner->get();
    auto facing = actor.facing_direction();
    float angle = armAngle_.get();
    auto handOffset = active_hand_position(actor, *itemHand, facing, angle, {});
    if (!handOffset)
        return std::unexpected(std::move(handOffset.error()));
    auto origin = actor.position() + *handOffset;
    bool mirror = facing == Direction::Left;
    float cosine = std::cos(angle), sine = std::sin(angle);
    auto transform = [&](Vec2F point) {
        float x = point[0] * cosine - point[1] * sine;
        return origin + Vec2F(mirror ? -x : x, point[0] * sine + point[1] * cosine);
    };

    List<PhysicsForceRegion> forces;
    forces.reserve(world.size() + local.size());
    forces.append_range(world);
    for (auto const& value : local) {
        auto& force = forces.emplace_back(value);
        std::visit(
            [&]<physics_force_region Region>(Region& region) {
                if constexpr (std::same_as<Region, RadialForceRegion>) {
                    region.center = transform(region.center);
                } else {
                    for (auto& vertex : region.region)
                        vertex = transform(vertex);
                    if (mirror)
                        std::ranges::reverse(region.region);
                    if constexpr (std::same_as<Region, GradientForceRegion>) {
                        region.gradient.min() = transform(region.gradient.min());
                        region.gradient.max() = transform(region.gradient.max());
                    } else {
                        static_assert(std::same_as<Region, DirectionalForceRegion>);
                    }
                }
            },
            force);
    }
    return forces;
}

bool ActiveItem::holding_item() const {
    return holdingItem_.get();
}

std::optional<String> ActiveItem::back_arm_frame() const {
    return backArmFrame_.get();
}

std::optional<String> ActiveItem::front_arm_frame() const {
    return frontArmFrame_.get();
}

bool ActiveItem::two_handed_grip() const {
    return twoHandedGrip_.get();
}

bool ActiveItem::recoil() const {
    return recoil_.get();
}

bool ActiveItem::outside_of_hand() const {
    return outsideOfHand_.get();
}

float ActiveItem::arm_angle() const {
    return armAngle_.get();
}

std::optional<Direction> ActiveItem::facing_direction() const {
    return facingDirection_.get();
}

std::expected<List<Drawable>, StarException> ActiveItem::hand_drawables(float interpolation) const {
    auto sample = itemAnimator_->sample(snapPose_ ? 1.f : interpolation);
    if (itemAnimator_->const_parts().empty()) {
        auto drawables = Item::icon_drawables();
        if (!drawables)
            return std::unexpected(std::move(drawables.error()));
        Drawable::scale_all(*drawables, 1.0f / TILE_PIXELS);
        return drawables;
    } else {
        return sample.drawables();
    }
}

std::expected<List<std::pair<Drawable, std::optional<EntityRenderLayer>>>, StarException>
ActiveItem::entity_drawables() const {
    return scriptedAnimator_.drawables();
}

std::expected<void, StarException> ActiveItem::append_light_sources(List<LightSource>& lights,
                                                                    float interpolation) const {
    auto firstLight = lights.size();
    auto rollback = make_scope_exit([&] { lights.resize(firstLight); });
    auto sample = itemAnimator_->sample(snapPose_ ? 1.f : interpolation);
    if (auto result = sample.append_light_sources(lights); !result)
        return std::unexpected(std::move(result.error()));

    // Like audio, only the item animator's output starts in hand space.
    if (lights.size() != firstLight) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto itemHand = hand();
        if (!itemHand)
            return std::unexpected(std::move(itemHand.error()));
        auto const& actor = itemOwner->get();
        auto const facing = actor.facing_direction();
        auto const angle = sample.interpolation() == 1.f
                               ? arm_angle()
                               : angle_lerp(sample.interpolation(), previousAngle_, arm_angle());
        for (auto i = firstLight; i < lights.size(); ++i) {
            auto& light = lights[i];
            auto offset = active_hand_position(actor, *itemHand, facing, angle, light.position);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            light.position = actor.position() + *offset;
            light.beamAngle += angle;
            if (facing == Direction::Left) {
                if (light.beamAngle > 0)
                    light.beamAngle = std::numbers::pi / 2 +
                                      normalize_angle(std::numbers::pi / 2 - light.beamAngle);
                else
                    light.beamAngle = -std::numbers::pi / 2 -
                                      normalize_angle(light.beamAngle + std::numbers::pi / 2);
            }
        }
    }
    lights.append_range(scriptedAnimator_.light_sources());
    rollback.release();
    return {};
}

std::expected<List<std::shared_ptr<AudioInstance>>, StarException> ActiveItem::pull_new_audios() {
    // Because the item animator is in hand-space, and Humanoid does all the
    // translation *and flipping*, we cannot use NetworkedAnimator's built-in
    // functionality to rotate and flip, and instead must do it manually.  We do
    // not call animatorTarget.setPosition, and keep track of running audio
    // ourselves.  It would be easier if (0, 0) for the NetworkedAnimator was,
    // say, the shoulder and un-rotated, but it gets a bit weird with Humanoid
    // modifications.
    List<std::shared_ptr<AudioInstance>> result;
    for (auto& audio : itemAnimatorDynamicTarget_.pull_new_audios()) {
        activeAudio_[audio] = *audio->position();
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto position = hand_position_(*audio->position());
        if (!position)
            return std::unexpected(std::move(position.error()));
        audio->set_position(itemOwner->get().position() + *position);
        result.push_back(std::move(audio));
    }
    result.append_range(scriptedAnimator_.pull_new_audios());
    return result;
}

std::expected<List<Particle>, StarException> ActiveItem::pull_new_particles() {
    // Same as pullNewAudios, we translate, rotate, and flip ourselves
    List<Particle> result;
    for (auto& particle : itemAnimatorDynamicTarget_.pull_new_particles()) {
        auto itemOwner = owner();
        if (!itemOwner)
            return std::unexpected(std::move(itemOwner.error()));
        auto position = hand_position_(particle.position);
        if (!position)
            return std::unexpected(std::move(position.error()));
        particle.position = itemOwner->get().position() + *position;
        particle.velocity = particle.velocity.rotate(armAngle_.get());
        if (itemOwner->get().facing_direction() == Direction::Left) {
            particle.velocity[0] *= -1;
            particle.flip = !particle.flip;
        }
        result.push_back(std::move(particle));
    }
    result.append_range(scriptedAnimator_.pull_new_particles());
    return result;
}

std::optional<String> ActiveItem::cursor() const {
    return cursor_;
}

MessageResponseResult ActiveItem::receive_message(String const& message, bool localMessage,
                                                  JsonArray const& args) {
    EntityTraceScope trace("activeItem", name_ref().utf8());
    return recover_lua_script_error(script_.handle_message(message, localMessage, args));
}

std::expected<float, StarException> ActiveItem::durability_status() {
    auto durability =
        instance_value("durability").and_then([](Json const& value) { return value.opt<float>(); });
    if (!durability)
        return std::unexpected(std::move(durability.error()));
    if (*durability) {
        auto durabilityHit = instance_value("durabilityHit").and_then([](Json const& value) {
            return value.opt<float>();
        });
        if (!durabilityHit)
            return std::unexpected(std::move(durabilityHit.error()));
        return durabilityHit->value_or(**durability) / **durability;
    }
    return 1.0f;
}

std::expected<Vec2F, StarException> ActiveItem::arm_position_(Vec2F const& offset) const {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemHand = hand();
    if (!itemHand)
        return std::unexpected(std::move(itemHand.error()));
    return itemOwner->get().arm_position(*itemHand, itemOwner->get().facing_direction(),
                                         armAngle_.get(), offset);
}

std::expected<Vec2F, StarException> ActiveItem::hand_position_(Vec2F const& offset) const {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemHand = hand();
    if (!itemHand)
        return std::unexpected(std::move(itemHand.error()));
    return active_hand_position(itemOwner->get(), *itemHand, itemOwner->get().facing_direction(),
                                armAngle_.get(), offset);
}

std::expected<LuaCallbacks, StarException> ActiveItem::make_active_item_callbacks_() {
    LuaCallbacks callbacks;
    if (auto added =
            callbacks.register_callback("ownerEntityId",
                                        [this]() {
                                            return owner().transform(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().entity_id();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerTeam",
                                        [this]() {
                                            return owner().and_then(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().get_team().to_json();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerAimPosition",
                                        [this]() {
                                            return owner().and_then(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().aim_position();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerPowerMultiplier",
                                        [this]() {
                                            return owner().and_then(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().power_multiplier();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("fireMode",
                                        [this]() -> std::expected<String, StarException> {
                                            return enum_name<FIRE_MODE_NAMES>(currentFireMode_)
                                                .transform([](std::string_view name) {
                                                    return String(name);
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("hand",
                                        [this]() -> std::expected<String, StarException> {
                                            auto itemHand = hand();
                                            if (!itemHand)
                                                return std::unexpected(std::move(itemHand.error()));
                                            return enum_name<TOOL_HAND_NAMES>(*itemHand).transform(
                                                [](std::string_view name) { return String(name); });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("handPosition",
                                        [this](std::optional<Vec2F> offset) {
                                            return hand_position_(offset.value_or(Vec2F{}));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));

    // Aim a barrel with a vertical offset from the hand at the given target.
    if (auto added =
            callbacks
                .register_callback("aimAngleAndDirection",
                                   [this](float aimVerticalOffset, Vec2F targetPosition)
                                       -> std::expected<LuaTupleReturn<float, int>, StarException> {
                                       auto itemOwner = owner();
                                       if (!itemOwner)
                                           return std::unexpected(std::move(itemOwner.error()));
                                       auto itemHand = hand();
                                       if (!itemHand)
                                           return std::unexpected(std::move(itemHand.error()));
                                       auto rotationCenter =
                                           itemOwner->get()
                                               .arm_position(*itemHand,
                                                             itemOwner->get().facing_direction(),
                                                             0.0f, Vec2F());
                                       if (!rotationCenter)
                                           return std::unexpected(
                                               std::move(rotationCenter.error()));
                                       Vec2F handRotationCenter = *rotationCenter;
                                       Vec2F ownerPosition = itemOwner->get().position();
                                       auto itemWorld = itemOwner->get().world();
                                       if (!itemWorld)
                                           return std::unexpected(std::move(itemWorld.error()));
                                       Vec2F toTarget =
                                           itemWorld->get().geometry().diff(targetPosition,
                                                                            ownerPosition);
                                       // Keep the target beyond the hand's rotation center to avoid rapid flips.
                                       auto dir =
                                           numerical_direction(itemOwner->get().facing_direction());
                                       auto targetX = toTarget[0] * dir;
                                       auto centerX = handRotationCenter[0] * dir;
                                       if (centerX >= 0 && targetX >= 0 && targetX < centerX)
                                           toTarget[0] = handRotationCenter[0] + (0.125 * dir);
                                       toTarget -= handRotationCenter;
                                       float toTargetDist = toTarget.magnitude();
                                       // Clamp targets inside the barrel-offset circle to retain continuity.
                                       float angleAdjust =
                                           -std::asin(std::clamp(aimVerticalOffset / toTargetDist,
                                                                 -1.0f, 1.0f));
                                       auto angleSide = get_angle_side(toTarget.angle());
                                       return lua_tuple_return(angleSide.first + angleAdjust,
                                                               numerical_direction(
                                                                   angleSide.second));
                                   });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks
                .register_callback("aimAngle",
                                   [this](float aimVerticalOffset, Vec2F targetPosition)
                                       -> std::expected<float, StarException> {
                                       auto itemOwner = owner();
                                       if (!itemOwner)
                                           return std::unexpected(std::move(itemOwner.error()));
                                       auto itemHand = hand();
                                       if (!itemHand)
                                           return std::unexpected(std::move(itemHand.error()));
                                       auto rotationCenter =
                                           itemOwner->get()
                                               .arm_position(*itemHand,
                                                             itemOwner->get().facing_direction(),
                                                             0.0f, Vec2F());
                                       if (!rotationCenter)
                                           return std::unexpected(
                                               std::move(rotationCenter.error()));
                                       Vec2F handRotationCenter = *rotationCenter;
                                       Vec2F ownerPosition = itemOwner->get().position();
                                       auto itemWorld = itemOwner->get().world();
                                       if (!itemWorld)
                                           return std::unexpected(std::move(itemWorld.error()));
                                       Vec2F toTarget =
                                           itemWorld->get().geometry().diff(targetPosition,
                                                                            ownerPosition +
                                                                                handRotationCenter);
                                       float toTargetDist = toTarget.magnitude();
                                       float angleAdjust =
                                           -std::asin(std::clamp(aimVerticalOffset / toTargetDist,
                                                                 -1.0f, 1.0f));
                                       return toTarget.angle() + angleAdjust;
                                   });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setHoldingItem",
                                                 [this](bool value) { holdingItem_.set(value); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setBackArmFrame",
                                                 [this](std::optional<String> value) {
                                                     backArmFrame_.set(value);
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setFrontArmFrame",
                                                 [this](std::optional<String> value) {
                                                     frontArmFrame_.set(value);
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setTwoHandedGrip",
                                                 [this](bool value) { twoHandedGrip_.set(value); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setRecoil", [this](bool value) { recoil_.set(value); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setOutsideOfHand",
                                                 [this](bool value) { outsideOfHand_.set(value); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setArmAngle",
                                                 [this](float value) { armAngle_.set(value); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setFacingDirection",
                                                 [this](float value) {
                                                     facingDirection_.set(direction_of(value));
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setDamageSources",
                                                 [this](std::optional<JsonArray> const& values)
                                                     -> std::expected<void, StarException> {
                                                     List<DamageSource> sources;
                                                     if (values) {
                                                         for (auto const& value : *values) {
                                                             auto source =
                                                                 DamageSource::create(value);
                                                             if (!source)
                                                                 return std::unexpected(
                                                                     std::move(source.error()));
                                                             sources.push_back(std::move(*source));
                                                         }
                                                     }
                                                     damageSources_.set(std::move(sources));
                                                     return {};
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setItemDamageSources",
                                                 [this](std::optional<JsonArray> const& values)
                                                     -> std::expected<void, StarException> {
                                                     List<DamageSource> sources;
                                                     if (values) {
                                                         for (auto const& value : *values) {
                                                             auto source =
                                                                 DamageSource::create(value);
                                                             if (!source)
                                                                 return std::unexpected(
                                                                     std::move(source.error()));
                                                             sources.push_back(std::move(*source));
                                                         }
                                                     }
                                                     itemDamageSources_.set(std::move(sources));
                                                     return {};
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setShieldPolys",
                                        [this](std::optional<List<PolyF>> const& value) {
                                            shieldPolys_.set(value.value_or(List<PolyF>{}));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setItemShieldPolys",
                                        [this](std::optional<List<PolyF>> const& value) {
                                            itemShieldPolys_.set(value.value_or(List<PolyF>{}));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setForceRegions",
                                        [this](std::optional<JsonArray> const& values)
                                            -> std::expected<void, StarException> {
                                            List<PhysicsForceRegion> regions;
                                            if (values) {
                                                for (auto const& value : *values) {
                                                    auto region =
                                                        json_to_physics_force_region(value);
                                                    if (!region)
                                                        return std::unexpected(
                                                            std::move(region.error()));
                                                    regions.push_back(std::move(*region));
                                                }
                                            }
                                            forceRegions_.set(std::move(regions));
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setItemForceRegions",
                                        [this](std::optional<JsonArray> const& values)
                                            -> std::expected<void, StarException> {
                                            List<PhysicsForceRegion> regions;
                                            if (values) {
                                                for (auto const& value : *values) {
                                                    auto region =
                                                        json_to_physics_force_region(value);
                                                    if (!region)
                                                        return std::unexpected(
                                                            std::move(region.error()));
                                                    regions.push_back(std::move(*region));
                                                }
                                            }
                                            itemForceRegions_.set(std::move(regions));
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setCursor",
                                                 [this](std::optional<String> value) {
                                                     cursor_ = std::move(value);
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setScriptedAnimationParameter",
                                        [this](String name, Json value) {
                                            scriptedAnimationParameters_.set(std::move(name),
                                                                             std::move(value));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));

    auto loadIcon = [this](Json const& icon) -> std::expected<List<Drawable>, StarException> {
        List<Drawable> drawables;
        if (icon.type() == Json::Type::Array) {
            auto configs = icon.as<JsonArray>();
            if (!configs)
                return std::unexpected(std::move(configs.error()));
            for (auto config : *configs) {
                auto image = config.opt<String>("image");
                if (!image)
                    return std::unexpected(std::move(image.error()));
                auto metadata = root().content().get<ImageMetadataDatabase>();
                if (!metadata)
                    return std::unexpected(std::move(metadata.error()));
                if (*image) {
                    auto updated =
                        config.set("image", AssetPath::relative_to(directory(), **image));
                    if (!updated)
                        return std::unexpected(std::move(updated.error()));
                    config = std::move(*updated);
                }
                auto drawable = Drawable::create(**metadata, config);
                if (!drawable)
                    return std::unexpected(std::move(drawable.error()));
                drawables.push_back(std::move(*drawable));
            }
        } else {
            auto image = icon.as<String>();
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto metadata = root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto drawable =
                Drawable::make_image(**metadata, AssetPath::relative_to(directory(), *image), 1.0f,
                                     true, Vec2F());
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            drawables.push_back(std::move(*drawable));
        }
        return drawables;
    };
    if (auto added =
            callbacks.register_image_callback("setInventoryIcon",
                                              [this, loadIcon](
                                                  Json icon) -> std::expected<void, StarException> {
                                                  auto stored =
                                                      set_instance_value("inventoryIcon", icon);
                                                  if (!stored)
                                                      return std::unexpected(
                                                          std::move(stored.error()));
                                                  return loadIcon(icon).and_then(
                                                      [&](List<Drawable> drawables) {
                                                          return set_icon_drawables(
                                                              std::move(drawables));
                                                      });
                                              });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_image_callback("setSecondaryIcon",
                                              [this, loadIcon](
                                                  Json icon) -> std::expected<void, StarException> {
                                                  auto stored =
                                                      set_instance_value("secondaryIcon", icon);
                                                  if (!stored)
                                                      return std::unexpected(
                                                          std::move(stored.error()));
                                                  if (icon.type() == Json::Type::Array ||
                                                      icon.type() == Json::Type::String)
                                                      return loadIcon(icon).and_then(
                                                          [&](List<Drawable> drawables) {
                                                              return set_secondary_icon_drawables(
                                                                  std::move(drawables));
                                                          });
                                                  return set_secondary_icon_drawables(std::nullopt);
                                              });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = callbacks.register_callback("setInstanceValue",
                                                 [this](String name, Json value) {
                                                     return set_instance_value(std::move(name),
                                                                               std::move(value));
                                                 });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks
                .register_callback("callOtherHandScript",
                                   [this](String const& function, LuaVariadic<LuaValue> const& args)
                                       -> std::expected<LuaValue, StarException> {
                                       auto itemOwner = owner();
                                       if (!itemOwner)
                                           return std::unexpected(std::move(itemOwner.error()));
                                       auto itemHand = hand();
                                       if (!itemHand)
                                           return std::unexpected(std::move(itemHand.error()));
                                       if (auto otherHandItem = itemOwner->get().hand_item(
                                               *itemHand == ToolHand::Primary
                                                   ? ToolHand::Alt
                                                   : ToolHand::Primary)) {
                                           if (auto otherActiveItem = as<ActiveItem>(otherHandItem))
                                               return recover_lua_script_error(
                                                          otherActiveItem->script_.invoke(function,
                                                                                          args))
                                                   .transform([](std::optional<LuaValue> value) {
                                                       return std::move(value).value_or(LuaValue{});
                                                   });
                                       }
                                       return LuaValue{};
                                   });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("interact",
                                        [this](String const& type, Json configData,
                                               std::optional<EntityId> sourceEntityId)
                                            -> std::expected<void, StarException> {
                                            auto itemOwner = owner();
                                            if (!itemOwner)
                                                return std::unexpected(
                                                    std::move(itemOwner.error()));
                                            auto action =
                                                InteractAction::create(type,
                                                                       sourceEntityId.value_or(
                                                                           NULL_ENTITY_ID),
                                                                       std::move(configData));
                                            if (!action)
                                                return std::unexpected(std::move(action.error()));
                                            if (!sourceEntityId &&
                                                action->type == InteractActionType::Message)
                                                action->entityId = itemOwner->get().entity_id();
                                            return itemOwner->get().interact(std::move(*action));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("emote",
                                        [this](String const& name)
                                            -> std::expected<void, StarException> {
                                            auto emote = enum_value<HUMANOID_EMOTE_NAMES>(name);
                                            if (!emote)
                                                return std::unexpected(std::move(emote.error()));
                                            auto itemOwner = owner();
                                            if (!itemOwner)
                                                return std::unexpected(
                                                    std::move(itemOwner.error()));
                                            if (auto entity = as_ref<EmoteEntity>(itemOwner->get()))
                                                return entity->get().play_emote(*emote);
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setCameraFocusEntity",
                                        [this](std::optional<EntityId> const& entity)
                                            -> std::expected<void, StarException> {
                                            auto itemOwner = owner();
                                            if (!itemOwner)
                                                return std::unexpected(
                                                    std::move(itemOwner.error()));
                                            itemOwner->get().set_camera_focus_entity(entity);
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setDescription",
                                        [this](String const& value)
                                            -> std::expected<void, StarException> {
                                            auto stored = set_instance_value("description", value);
                                            if (!stored)
                                                return std::unexpected(std::move(stored.error()));
                                            set_description(value);
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("setShortDescription",
                                        [this](String const& value)
                                            -> std::expected<void, StarException> {
                                            auto stored =
                                                set_instance_value("shortdescription", value);
                                            if (!stored)
                                                return std::unexpected(std::move(stored.error()));
                                            set_short_description(value);
                                            return {};
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    return callbacks;
}

std::expected<LuaCallbacks, StarException> ActiveItem::make_scripted_animation_callbacks_() {
    LuaCallbacks callbacks;
    if (auto added =
            callbacks.register_callback("ownerPosition",
                                        [this]() {
                                            return owner().transform(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().position();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerAimPosition",
                                        [this]() {
                                            return owner().and_then(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return owner.get().aim_position();
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerArmAngle", [this]() { return armAngle_.get(); });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("ownerFacingDirection",
                                        [this]() {
                                            return owner().transform(
                                                [](std::reference_wrapper<ToolUserEntity> owner) {
                                                    return numerical_direction(
                                                        owner.get().facing_direction());
                                                });
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    if (auto added =
            callbacks.register_callback("handPosition",
                                        [this](std::optional<Vec2F> offset) {
                                            return hand_position_(offset.value_or(Vec2F{}));
                                        });
        !added)
        return std::unexpected(std::move(added.error()));
    return callbacks;
}

}  // namespace Star
