import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.lua;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.matrix3;
import star.rect;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.thread;
import star.listener;
import std;
import star.format;
import star.data_stream_extra;
import star.audio;
import star.list;
import star.map;
import star.set;
import star.small_vector;
import star.vector;
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.data_stream_devices;
import star.poly;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.game_types;
import star.message_types;
import star.a_star;
import star.ordered_set;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.mobile_entity;
import star.animated_part_set;
import star.networked_animator;
import star.movement_controller;
import star.lua_components;
import star.anchorable_entity;
import star.lounging_entities;
import star.scripted_entity;
import star.lua_animation_component;
import star.vehicle;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.lua_game_converters;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.uuid;
import star.humanoid;
import star.actor_entity;
import star.tool_user_entity;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.ai_types;
import star.player_types;
import star.lua_actor_movement_component;
import star.radio_message_database;
import star.player;

import star.networked_animator_lua_bindings;
import star.entity_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.config_lua_bindings;
import star.movement_controller_lua_bindings;

import star.net_compatibility;
import star.byte_array;
import star.math_common;
import star.algorithm;
namespace Star {

Vehicle::Vehicle(Root& rootContext)
    : Entity(rootContext),
      scriptComponent_(rootContext),
      scriptedAnimator_(rootContext) {}

std::expected<std::shared_ptr<Vehicle>, StarException>
Vehicle::create(Root& rootContext, Json baseConfig, String path, Json dynamicConfig) {
    struct MakeShared final : Vehicle {
        explicit MakeShared(Root& root) : Entity(root), Vehicle(root) {}
    };
    auto entity = std::make_shared<MakeShared>(rootContext);

    if (auto result = entity->initialize_(rootContext, std::move(baseConfig), std::move(path),
                                          std::move(dynamicConfig));
        !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Vehicle::initialize_(Root& rootContext, Json baseConfig,
                                                        String path, Json dynamicConfig) {
    baseConfig_ = std::move(baseConfig);
    dynamicConfig_ = std::move(dynamicConfig);

    auto movementController = MovementController::create(rootContext);
    if (!movementController)
        return std::unexpected(std::move(movementController.error()));
    movementController_ = std::move(*movementController);

    auto typeName = baseConfig_.get<String>("name");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    typeName_ = std::move(*typeName);

    auto persistent = config_value_("persistent", false).and_then(&Json::as<bool>);
    if (!persistent)
        return std::unexpected(std::move(persistent.error()));
    set_persistent(*persistent);

    auto clientModeName =
        config_value_("clientEntityMode", "ClientSlaveOnly").and_then(&Json::as<String>);
    if (!clientModeName)
        return std::unexpected(std::move(clientModeName.error()));
    auto clientMode = enum_value<CLIENT_ENTITY_MODE_NAMES>(*clientModeName);
    if (!clientMode)
        return std::unexpected(std::move(clientMode.error()));
    clientEntityMode_ = *clientMode;

    auto script = config_value_("script").and_then(&Json::as<String>);
    if (!script)
        return std::unexpected(std::move(script.error()));
    if (auto loaded = scriptComponent_.set_script(AssetPath::relative_to(path, *script)); !loaded)
        return loaded;

    auto scriptDelta = config_value_("scriptDelta", 1).and_then(&Json::as<std::uint64_t>);
    if (!scriptDelta)
        return std::unexpected(std::move(scriptDelta.error()));
    scriptComponent_.set_update_delta(*scriptDelta);

    auto boundBox = config_value_("boundBox").and_then(json_decode<RectF>);
    if (!boundBox)
        return std::unexpected(std::move(boundBox.error()));
    boundBox_ = *boundBox;

    auto slaveTimeout = config_value_("slaveControlTimeout").and_then(&Json::as<float>);
    if (!slaveTimeout)
        return std::unexpected(std::move(slaveTimeout.error()));
    slaveControlTimeout_ = *slaveTimeout;

    auto receiveExtraControls =
        config_value_("receiveExtraControls", false).and_then(&Json::as<bool>);
    if (!receiveExtraControls)
        return std::unexpected(std::move(receiveExtraControls.error()));
    receiveExtraControls_ = *receiveExtraControls;

    auto slaveHeartbeat = config_value_("slaveControlHeartbeat").and_then(&Json::as<float>);
    if (!slaveHeartbeat)
        return std::unexpected(std::move(slaveHeartbeat.error()));
    slaveHeartbeatTimer_ = GameTimer(*slaveHeartbeat);

    auto teamConfig = config_value_("damageTeam");
    if (!teamConfig)
        return std::unexpected(std::move(teamConfig.error()));
    if (!teamConfig->is_null()) {
        auto damageTeam = EntityDamageTeam::create(*teamConfig);
        if (!damageTeam)
            return std::unexpected(std::move(damageTeam.error()));
        damageTeam_.set(std::move(*damageTeam));
    } else {
        damageTeam_.set(EntityDamageTeam{});
    }

    auto interactive = config_value_("interactive", true).and_then(&Json::as<bool>);
    if (!interactive)
        return std::unexpected(std::move(interactive.error()));
    interactive_.set(*interactive);

    auto baseLayerName = config_value_("baseRenderLayer", "Vehicle").and_then(&Json::as<String>);
    if (!baseLayerName)
        return std::unexpected(std::move(baseLayerName.error()));
    auto baseLayer = parse_render_layer(*baseLayerName);
    if (!baseLayer)
        return std::unexpected(std::move(baseLayer.error()));
    baseRenderLayer_ = *baseLayer;

    auto overrideLayerConfig = config_value_("overrideRenderLayer");
    if (!overrideLayerConfig)
        return std::unexpected(std::move(overrideLayerConfig.error()));
    if (!overrideLayerConfig->is_null()) {
        auto overrideLayerName = overrideLayerConfig->as<String>();
        if (!overrideLayerName)
            return std::unexpected(std::move(overrideLayerName.error()));
        auto overrideLayer = parse_render_layer(*overrideLayerName);
        if (!overrideLayer)
            return std::unexpected(std::move(overrideLayer.error()));
        overrideRenderLayer_ = *overrideLayer;
    }

    auto animationScript =
        config_value_("animationScript").and_then([](Json&& value) { return value.opt<String>(); });
    if (!animationScript)
        return std::unexpected(std::move(animationScript.error()));
    if (*animationScript) {
        if (auto loaded = scriptedAnimator_.set_script(std::move(**animationScript)); !loaded)
            return loaded;
    }

    if (auto parsed = parse_lounge_positions_(); !parsed)
        return parsed;
    if (auto parsed = parse_moving_collisions_(); !parsed)
        return parsed;
    if (auto parsed = parse_force_regions_(); !parsed)
        return parsed;
    if (auto parsed = parse_damage_sources_(); !parsed)
        return parsed;

    auto assets = this->root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto animation = config_value_("animation");
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    auto animationConfig = (*assets)->fetch_json(*animation, path);
    if (!animationConfig)
        return std::unexpected(std::move(animationConfig.error()));
    auto customAnimation = config_value_("animationCustom");
    if (!customAnimation)
        return std::unexpected(std::move(customAnimation.error()));
    if (*customAnimation)
        *animationConfig = json_merge(*animationConfig, *customAnimation);

    auto animator = [&] {
        AssetReferenceScope reference(animation->is_type(Json::Type::String)
                                          ? (*assets)->reference_origin(*animation, path)
                                          : (*assets)->origin(path));
        return NetworkedAnimator::create(this->root(), std::move(*animationConfig),
                                         std::move(path));
    }();
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    networkedAnimator_ = std::move(*animator);

    auto globalTags =
        config_value_("animationGlobalTags", JsonObject{}).and_then(&Json::iterate_object);
    if (!globalTags)
        return std::unexpected(std::move(globalTags.error()));
    for (auto const& [tag, value] : *globalTags) {
        auto text = value.as<String>();
        if (!text)
            return std::unexpected(std::move(text.error()));
        networkedAnimator_->set_global_tag(tag, std::move(*text));
    }

    auto partTags =
        config_value_("animationPartTags", JsonObject{}).and_then(&Json::iterate_object);
    if (!partTags)
        return std::unexpected(std::move(partTags.error()));
    for (auto const& [part, config] : *partTags) {
        auto tags = config.iterate_object();
        if (!tags)
            return std::unexpected(std::move(tags.error()));
        for (auto const& [tag, value] : *tags) {
            auto text = value.as<String>();
            if (!text)
                return std::unexpected(std::move(text.error()));
            networkedAnimator_->set_part_tag(part, tag, std::move(*text));
        }
    }

    auto movement = config_value_("movementSettings").and_then(MovementParameters::create);
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    if (!movement->physicsEffectCategories)
        movement->physicsEffectCategories = StringSet({"vehicle"});
    if (auto reset = movementController_->reset_parameters(*movement); !reset)
        return reset;

    // Registration order is part of the vehicle wire format.
    if (auto added = netGroup_.add_net_elements(
            {interactive_, *movementController_, *networkedAnimator_, damageTeam_});
        !added)
        return added;

    loungePositions_.sort_by_key();
    for (auto& [name, position] : loungePositions_) {
        if (auto added = netGroup_.add_net_elements({position.enabled, position.orientation,
                                                     position.emote, position.dance,
                                                     position.directives, position.statusEffects});
            !added)
            return added;
    }

    movingCollisions_.sort_by_key();
    for (auto& [name, collision] : movingCollisions_) {
        if (auto added = netGroup_.add_net_element(collision.enabled); !added)
            return added;
    }

    forceRegions_.sort_by_key();
    for (auto& [name, region] : forceRegions_) {
        if (auto added = netGroup_.add_net_element(region.enabled); !added)
            return added;
    }

    damageSources_.sort_by_key();
    for (auto& [name, source] : damageSources_) {
        if (auto added = netGroup_.add_net_element(source.enabled); !added)
            return added;
    }

    // Don't interpolate scripted animation parameters.
    return netGroup_.add_net_element(scriptedAnimationParameters_, false);
}

std::expected<void, StarException> Vehicle::parse_lounge_positions_() {
    auto positions = config_value_("loungePositions", JsonObject{}).and_then(&Json::iterate_object);
    if (!positions)
        return std::unexpected(std::move(positions.error()));
    for (auto const& [name, config] : *positions) {
        auto& position = loungePositions_[name];
        auto part = config.get<String>("part");
        if (!part)
            return std::unexpected(std::move(part.error()));
        position.part = std::move(*part);

        auto partAnchor = config.get<String>("partAnchor");
        if (!partAnchor)
            return std::unexpected(std::move(partAnchor.error()));
        position.partAnchor = std::move(*partAnchor);

        auto exitBottomOffset =
            config.get("exitBottomOffset", Json{}).and_then([](Json const& value) {
                return json_to_optional<Vec2F>(value, json_decode<Vec2F>);
            });
        if (!exitBottomOffset)
            return std::unexpected(std::move(exitBottomOffset.error()));
        position.exitBottomOffset = *exitBottomOffset;

        auto armorCosmeticOverrides =
            config.get<JsonObject>("armorCosmeticOverrides", JsonObject{});
        if (!armorCosmeticOverrides)
            return std::unexpected(std::move(armorCosmeticOverrides.error()));
        position.armorCosmeticOverrides = std::move(*armorCosmeticOverrides);

        auto cursorOverride = config.opt<String>("cursorOverride");
        if (!cursorOverride)
            return std::unexpected(std::move(cursorOverride.error()));
        position.cursorOverride = std::move(*cursorOverride);

        auto cameraFocus = config.get<bool>("cameraFocus", false);
        if (!cameraFocus)
            return std::unexpected(std::move(cameraFocus.error()));
        position.cameraFocus = *cameraFocus;

        auto enabled = config.get<bool>("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        position.enabled.set(*enabled);

        auto orientationName = config.opt<String>("orientation");
        if (!orientationName)
            return std::unexpected(std::move(orientationName.error()));
        if (*orientationName) {
            auto orientation = enum_value<LOUNGE_ORIENTATION_NAMES>(**orientationName);
            if (!orientation)
                return std::unexpected(std::move(orientation.error()));
            position.orientation.set(*orientation);
        }

        auto emote = config.opt<String>("emote");
        if (!emote)
            return std::unexpected(std::move(emote.error()));
        position.emote.set(std::move(*emote));

        auto dance = config.opt<String>("dance");
        if (!dance)
            return std::unexpected(std::move(dance.error()));
        position.dance.set(std::move(*dance));

        auto directives = config.opt<String>("directives");
        if (!directives)
            return std::unexpected(std::move(directives.error()));
        position.directives.set(std::move(*directives));

        auto statusEffects =
            config.get("statusEffects", JsonArray{}).and_then([](Json const& value) {
                return json_to_list<PersistentStatusEffect>(value,
                                                            json_to_persistent_status_effect);
            });
        if (!statusEffects)
            return std::unexpected(std::move(statusEffects.error()));
        position.statusEffects.set(std::move(*statusEffects));

        auto suppressTools = config.opt<bool>("suppressTools");
        if (!suppressTools)
            return std::unexpected(std::move(suppressTools.error()));
        position.suppressTools = *suppressTools;
    }
    return {};
}

std::expected<void, StarException> Vehicle::parse_moving_collisions_() {
    auto collisions =
        config_value_("physicsCollisions", JsonObject{}).and_then(&Json::iterate_object);
    if (!collisions)
        return std::unexpected(std::move(collisions.error()));
    for (auto const& [name, config] : *collisions) {
        auto& collision = movingCollisions_[name];
        auto parsed = PhysicsMovingCollision::from_json(config);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        collision.movingCollision = std::move(*parsed);
        auto attachToPart = config.opt<String>("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        collision.attachToPart = std::move(*attachToPart);
        auto enabled = config.get<bool>("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        collision.enabled.set(*enabled);
    }
    return {};
}

std::expected<void, StarException> Vehicle::parse_force_regions_() {
    auto regions = config_value_("physicsForces", JsonObject{}).and_then(&Json::iterate_object);
    if (!regions)
        return std::unexpected(std::move(regions.error()));
    for (auto const& [name, config] : *regions) {
        auto& region = forceRegions_[name];
        auto force = json_to_physics_force_region(config);
        if (!force)
            return std::unexpected(std::move(force.error()));
        region.forceRegion = std::move(*force);
        auto attachToPart = config.opt<String>("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        region.attachToPart = std::move(*attachToPart);
        auto enabled = config.get<bool>("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        region.enabled.set(*enabled);
    }
    return {};
}

std::expected<void, StarException> Vehicle::parse_damage_sources_() {
    auto sources = config_value_("damageSources", JsonObject{}).and_then(&Json::iterate_object);
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    for (auto const& [name, config] : *sources) {
        auto& source = damageSources_[name];
        auto damage = DamageSource::create(config);
        if (!damage)
            return std::unexpected(std::move(damage.error()));
        source.damageSource = std::move(*damage);
        auto attachToPart = config.opt<String>("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        source.attachToPart = std::move(*attachToPart);
        auto enabled = config.get<bool>("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        source.enabled.set(*enabled);
    }
    return {};
}

std::expected<String, StarException> Vehicle::name() const {
    return typeName_;
}

Json const& Vehicle::base_config() const& {
    return baseConfig_;
}

Json const& Vehicle::dynamic_config() const& {
    return dynamicConfig_;
}

std::expected<ByteArray, StarException> Vehicle::net_store(NetCompatibilityRules rules) const {
    DataStreamBuffer stream;
    stream.set_stream_compatibility_version(rules);
    if (auto name = stream.write(typeName_); !name)
        return std::unexpected(std::move(name.error()));
    if (auto config = stream.write(dynamicConfig_); !config)
        return std::unexpected(std::move(config.error()));
    return stream.take_data();
}

std::expected<Json, StarException> Vehicle::disk_store() const {
    auto damageTeam = damageTeam_.get().to_json();
    if (!damageTeam)
        return damageTeam;
    auto scriptStorage = scriptComponent_.get_script_storage();
    if (!scriptStorage)
        return std::unexpected(std::move(scriptStorage.error()));
    return JsonObject{{"movement", movementController_->store_state()},
                      {"damageTeam", std::move(*damageTeam)},
                      {"persistent", persistent()},
                      {"scriptStorage", std::move(*scriptStorage)}};
}

std::expected<void, StarException> Vehicle::disk_load(Json const& diskStore) {
    auto movement = json_detail::require_field(diskStore, "movement");
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    if (auto loaded = movementController_->load_state(movement->get()); !loaded)
        return loaded;
    auto encodedTeam = json_detail::require_field(diskStore, "damageTeam");
    if (!encodedTeam)
        return std::unexpected(std::move(encodedTeam.error()));
    auto damageTeam = EntityDamageTeam::create(encodedTeam->get());
    if (!damageTeam)
        return std::unexpected(std::move(damageTeam.error()));
    damageTeam_.set(std::move(*damageTeam));
    auto persistent = diskStore.get<bool>("persistent");
    if (!persistent)
        return std::unexpected(std::move(persistent.error()));
    set_persistent(*persistent);
    auto scriptStorage = diskStore.get<JsonObject>("scriptStorage");
    if (!scriptStorage)
        return std::unexpected(std::move(scriptStorage.error()));
    return scriptComponent_.set_script_storage(std::move(*scriptStorage));
}

EntityType Vehicle::entity_type() const {
    return EntityType::Vehicle;
}

void Vehicle::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = typeName_.utf8();
    add_entity_asset(detail, origin_);
    if (!in_world() || loungePositions_.empty())
        return;
    // Seat names are script-defined; do not assume the first rider is the driver.
    if (auto riders = entities_lounging()) {
        for (auto const& [id, index] : *riders) {
            if (index < loungePositions_.size()) {
                auto const& seat = loungePositions_.key_at(index)->get();
                detail.fields.emplace_back("Seat", Star::format("{}: #{}", seat, id));
            }
        }
    }
}

ClientEntityMode Vehicle::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<std::optional<HitType>, StarException>
Vehicle::query_hit(DamageSource const& source) const {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto intersects = source.intersects_with_poly(currentWorld->get().geometry(),
                                                  movementController_->collision_body());
    if (!intersects)
        return std::unexpected(std::move(intersects.error()));
    if (std::move(*intersects))
        return HitType::Hit;

    return {};
}

std::expected<std::optional<PolyF>, StarException> Vehicle::hit_poly() const {
    return movementController_->collision_body();
}

std::expected<List<DamageNotification>, StarException>
Vehicle::apply_damage(DamageRequest const& damage) {
    if (!in_world())
        return {};

    auto notifications = recover_lua_script_error(
        scriptComponent_.invoke<List<DamageNotification>>("applyDamage", damage));
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    return std::move(*notifications).value_or(List<DamageNotification>{});
}

std::expected<List<DamageNotification>, StarException> Vehicle::self_damage_notifications() {
    auto notifications = recover_lua_script_error(
        scriptComponent_.invoke<List<DamageNotification>>("selfDamageNotifications"));
    if (!notifications)
        return std::unexpected(std::move(notifications.error()));
    return std::move(*notifications).value_or(List<DamageNotification>{});
}

std::expected<void, StarException> Vehicle::init(World& world, EntityId entityId, EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return initialized;
    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    if (is_master()) {
        auto vehicleCallbacks = make_vehicle_callbacks_();
        if (!vehicleCallbacks)
            return std::unexpected(std::move(vehicleCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("vehicle", std::move(*vehicleCallbacks));
            !installed)
            return installed;
        auto configCallbacks = lua_bindings::make_config_callbacks(
            [this](String const& name, Json const& def) { return config_value_(name, def); });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        if (auto installed = scriptComponent_.add_callbacks("config", std::move(*configCallbacks));
            !installed)
            return installed;
        auto entityCallbacks = lua_bindings::make_entity_callbacks(*this);
        if (!entityCallbacks)
            return std::unexpected(std::move(entityCallbacks.error()));
        if (auto installed = scriptComponent_.add_callbacks("entity", std::move(*entityCallbacks));
            !installed)
            return installed;
        auto movementCallbacks =
            lua_bindings::make_movement_controller_callbacks(*movementController_);
        if (!movementCallbacks)
            return std::unexpected(std::move(movementCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("mcontroller", std::move(*movementCallbacks));
            !installed)
            return installed;
        auto animatorCallbacks =
            lua_bindings::make_networked_animator_callbacks(*networkedAnimator_);
        if (!animatorCallbacks)
            return std::unexpected(std::move(animatorCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("animator", std::move(*animatorCallbacks));
            !installed)
            return installed;
        if (auto invoked = recover_lua_script_error(scriptComponent_.init(world, *this)); !invoked)
            return invoked;
    } else {
        slaveHeartbeatTimer_.reset();
    }

    if (world.is_client()) {
        auto animationCallbacks =
            lua_bindings::make_scripted_animator_callbacks(*networkedAnimator_,
                                                           [this](String const& name,
                                                                  Json const& defaultValue)
                                                               -> std::expected<Json,
                                                                                StarException> {
                                                               return scriptedAnimationParameters_
                                                                   .value(name, defaultValue);
                                                           });
        if (!animationCallbacks)
            return std::unexpected(std::move(animationCallbacks.error()));
        if (auto installed =
                scriptedAnimator_.add_callbacks("animationConfig", std::move(*animationCallbacks));
            !installed)
            return installed;
        auto configCallbacks = lua_bindings::make_config_callbacks(
            [this](String const& name, Json const& def) { return config_value_(name, def); });
        if (!configCallbacks)
            return std::unexpected(std::move(configCallbacks.error()));
        if (auto installed = scriptedAnimator_.add_callbacks("config", std::move(*configCallbacks));
            !installed)
            return installed;
        auto entityCallbacks = lua_bindings::make_entity_callbacks(*this);
        if (!entityCallbacks)
            return std::unexpected(std::move(entityCallbacks.error()));
        if (auto installed = scriptedAnimator_.add_callbacks("entity", std::move(*entityCallbacks));
            !installed)
            return installed;

        if (auto invoked = recover_lua_script_error(scriptedAnimator_.init(world, *this)); !invoked)
            return invoked;
    }
    return {};
}

std::expected<void, StarException> Vehicle::uninit() {
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result) {
            if (!error)
                error = std::move(result.error());
            else
                error = error->with_related(result.error(),
                                            "Additional error while uninitializing vehicle");
        }
    };
    if (is_master()) {
        remember(recover_lua_script_error(scriptComponent_.uninit()));
        for (std::string_view group : {"vehicle", "config", "entity", "mcontroller", "animator"})
            remember(scriptComponent_.remove_callbacks(group));
    }
    if (auto attachedWorld = maybe_world(); attachedWorld && attachedWorld->get().is_client()) {
        remember(recover_lua_script_error(scriptedAnimator_.uninit()));
        for (std::string_view group : {"animationConfig", "config", "entity"})
            remember(scriptedAnimator_.remove_callbacks(group));
    }
    movementController_->uninit();
    remember(Entity::uninit());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

Vec2F Vehicle::position() const {
    return movementController_->position();
}

RectF Vehicle::meta_bound_box() const {
    return boundBox_;
}

RectF Vehicle::collision_area() const {
    return movementController_->collision_poly().bounding_box();
}

Vec2F Vehicle::velocity() const {
    return movementController_->velocity();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Vehicle::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Vehicle::read_net_state(ByteArray const& data,
                                                           float interpolationTime,
                                                           NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> Vehicle::enable_interpolation(float extrapolationHint) {
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> Vehicle::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<void, StarException> Vehicle::update(float dt, std::uint64_t) {
    set_team(damageTeam_.get());

    auto animatorWorld = world();
    if (!animatorWorld)
        return std::unexpected(std::move(animatorWorld.error()));
    if (animatorWorld->get().is_client()) {
        if (auto updated =
                networkedAnimator_->update(dt, std::ref(networkedAnimatorDynamicTarget_));
            !updated)
            return updated;
        networkedAnimatorDynamicTarget_.update_position(position());
    } else if (auto updated = networkedAnimator_->update(dt, std::nullopt); !updated) {
        return std::unexpected(std::move(updated.error()));
    }

    if (is_master()) {
        if (auto moved = movementController_->tick_master(dt); !moved)
            return moved;
        if (auto scripted =
                recover_lua_script_error(scriptComponent_.update(scriptComponent_.update_dt(dt)));
            !scripted)
            return std::unexpected(std::move(scripted.error()));

        auto const timeStep = root().timing().time_step();
        auto const connectionsBefore = aliveMasterConnections_.size();
        Star::erase_if(aliveMasterConnections_,
                       [timeStep](auto& connection) { return connection.second.tick(timeStep); });
        bool const expired = aliveMasterConnections_.size() != connectionsBefore;
        for (auto& [name, seat] : loungePositions_) {
            for (auto& [control, state] : seat.masterControlState) {
                state.masterHeld = false;
                if (expired)
                    filter(state.slavesHeld, [this](ConnectionId id) {
                        return aliveMasterConnections_.contains(id);
                    });
            }
        }
    } else {
        if (auto interpolated = netGroup_.tick_net_interpolation(dt); !interpolated)
            return interpolated;
        if (auto moved = movementController_->tick_slave(dt); !moved)
            return moved;

        bool const heartbeat = slaveHeartbeatTimer_.wrap_tick(root().timing().time_step());
        auto controlAllowed = [this](LoungeControl control) {
            return control <= LoungeControl::Special3 || receiveExtraControls_;
        };
        for (auto&& [index, entry] : std::views::enumerate(loungePositions_)) {
            auto& seat = entry.second;
            if (heartbeat) {
                JsonArray held;
                for (auto control : seat.slaveNewControls) {
                    if (!controlAllowed(control))
                        continue;
                    auto name = enum_name<LOUNGE_CONTROL_NAMES>(control);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    held.emplace_back(*name);
                }
                auto sent = animatorWorld->get().send_entity_message(entity_id(), "control_all",
                                                                     {index, std::move(held)});
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
            } else if (seat.slaveNewControls != seat.slaveOldControls) {
                auto sendChanges = [&](Set<LoungeControl> const& from,
                                       Set<LoungeControl> const& exclude,
                                       bool pressed) -> std::expected<void, StarException> {
                    for (auto control : from) {
                        if (!controlAllowed(control) || exclude.contains(control))
                            continue;
                        auto name = enum_name<LOUNGE_CONTROL_NAMES>(control);
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        auto sent =
                            animatorWorld->get().send_entity_message(entity_id(),
                                                                     pressed
                                                                         ? String("control_on")
                                                                         : String("control_off"),
                                                                     {index, *name});
                        if (!sent)
                            return std::unexpected(std::move(sent.error()));
                    }
                    return {};
                };
                if (auto sent = sendChanges(seat.slaveNewControls, seat.slaveOldControls, true);
                    !sent)
                    return sent;
                if (auto sent = sendChanges(seat.slaveOldControls, seat.slaveNewControls, false);
                    !sent)
                    return sent;
            }
            if (seat.slaveOldAimPosition != seat.slaveNewAimPosition) {
                auto sent =
                    animatorWorld->get().send_entity_message(entity_id(), "aim",
                                                             {index, seat.slaveNewAimPosition[0],
                                                              seat.slaveNewAimPosition[1]});
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
            }
            seat.slaveOldControls = std::exchange(seat.slaveNewControls, {});
            seat.slaveOldAimPosition = seat.slaveNewAimPosition;
        }
    }

    auto scriptWorld = world();
    if (!scriptWorld)
        return std::unexpected(std::move(scriptWorld.error()));
    if (scriptWorld->get().is_client()) {
        if (auto scripted = recover_lua_script_error(scriptedAnimator_.update()); !scripted)
            return std::unexpected(std::move(scripted.error()));
    }

    auto debugWorld = world();
    if (!debugWorld)
        return std::unexpected(std::move(debugWorld.error()));
    if (debugWorld->get().is_client()) {
        auto& spatialLog = root().spatial_logger();
        if (spatialLog.observed())
            spatialLog.log_poly("world", movementController_->collision_body(), {255, 255, 0, 255});
    }
    return {};
}

std::uint64_t Vehicle::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> Vehicle::collect_render_events(RenderCallback& renderer) {
    auto&& animationAudio = networkedAnimatorDynamicTarget_.pull_new_audios();
    if (auto added = renderer.add_audios(std::move(animationAudio)); !added)
        return added;
    auto&& animationParticles = networkedAnimatorDynamicTarget_.pull_new_particles();
    if (auto added = renderer.add_particles(std::move(animationParticles)); !added)
        return added;
    auto&& scriptAudio = scriptedAnimator_.pull_new_audios();
    if (auto added = renderer.add_audios(std::move(scriptAudio)); !added)
        return added;
    auto&& scriptParticles = scriptedAnimator_.pull_new_particles();
    return renderer.add_particles(std::move(scriptParticles));
}

std::expected<void, StarException> Vehicle::render(RenderCallback& renderer) {
    auto sample = networkedAnimator_->sample(renderer.presentation().interpolation());
    auto drawables = sample.drawables_with_z_level(position());
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    for (auto& drawable : std::move(*drawables)) {
        if (drawable.second < 0.0f) {
            if (auto added = renderer.add_drawable(std::move(drawable.first),
                                                   render_layer_(VehicleLayer::Back));
                !added)
                return added;
        } else {
            if (auto added = renderer.add_drawable(std::move(drawable.first),
                                                   render_layer_(VehicleLayer::Front));
                !added)
                return added;
        }
    }

    auto&& scriptDrawables = scriptedAnimator_.drawables();
    for (auto const& drawablePair : scriptDrawables) {
        if (auto added =
                renderer.add_drawable(drawablePair.first, drawablePair.second.value_or(
                                                              render_layer_(VehicleLayer::Front)));
            !added)
            return added;
    }
    return {};
}

std::expected<void, StarException> Vehicle::render_light_sources(RenderCallback& renderer) {
    auto sample = networkedAnimator_->sample(renderer.presentation().interpolation());
    auto lights = sample.light_sources(position());
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    if (auto added = renderer.add_light_sources(*lights); !added)
        return added;
    return renderer.add_light_sources(scriptedAnimator_.light_sources());
}

std::expected<List<LightSource>, StarException> Vehicle::light_sources() const {
    return networkedAnimator_->light_sources(position());
}

std::expected<bool, StarException> Vehicle::should_destroy() const {
    return shouldDestroy_;
}

std::expected<void, StarException>
Vehicle::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    if (renderCallback) {
        if (auto updated =
                networkedAnimator_->update(0.0, std::ref(networkedAnimatorDynamicTarget_));
            !updated)
            return updated;

        auto&& animationAudio = networkedAnimatorDynamicTarget_.pull_new_audios();
        if (auto added = renderCallback->get().add_audios(std::move(animationAudio)); !added)
            return added;
        auto&& animationParticles = networkedAnimatorDynamicTarget_.pull_new_particles();
        if (auto added = renderCallback->get().add_particles(std::move(animationParticles)); !added)
            return added;
    }
    return {};
}

MessageResponseResult Vehicle::receive_message(ConnectionId connectionId, String const& message,
                                               JsonArray const& args) {
    enum class Command { ControlOn, ControlOff, ControlAll, Aim };
    static constexpr std::array<std::pair<Command, std::string_view>, 4> COMMANDS{{
        {Command::ControlOn, "control_on"},
        {Command::ControlOff, "control_off"},
        {Command::ControlAll, "control_all"},
        {Command::Aim, "aim"},
    }};

    auto command = maybe_enum_value<COMMANDS>(message);
    if (!command)
        return std::unexpected(std::move(command.error()));
    if (!*command) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        aliveMasterConnections_.insert_or_assign(connectionId, GameTimer(slaveControlTimeout_));
        return recover_lua_script_error(
            scriptComponent_.handle_message(message,
                                            connectionId == currentWorld->get().connection(),
                                            args));
    }

    auto seatArg = args.at(0);
    if (!seatArg)
        return std::unexpected(std::move(seatArg.error()));
    auto seatIndex = seatArg->get().as<std::uint64_t>();
    if (!seatIndex)
        return std::unexpected(std::move(seatIndex.error()));
    auto seat = loungePositions_.value_at(*seatIndex);
    if (!seat)
        return std::unexpected(std::move(seat.error()));
    auto firstArg = args.at(1);
    if (!firstArg)
        return std::unexpected(std::move(firstArg.error()));

    auto readControl = [](Json const& value) -> std::expected<LoungeControl, StarException> {
        auto name = value.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return enum_value<LOUNGE_CONTROL_NAMES>(name->get());
    };

    switch (**command) {
        case Command::ControlOn:
        case Command::ControlOff:
            {
                auto control = readControl(firstArg->get());
                if (!control)
                    return std::unexpected(std::move(control.error()));
                auto& states = seat->get().masterControlState;
                if (**command == Command::ControlOn)
                    states[*control].slavesHeld.add(connectionId);
                else if (auto state = states.find_ref(*control))
                    state->get().slavesHeld.remove(connectionId);
                break;
            }
        case Command::ControlAll:
            {
                auto controls = firstArg->get().array_ref();
                if (!controls)
                    return std::unexpected(std::move(controls.error()));
                // Hold the complete, validated snapshot before changing any input.
                SmallVector<LoungeControl, std::to_underlying(LoungeControl::Walk) + 1> held;
                for (auto const& value : controls->get()) {
                    auto control = readControl(value);
                    if (!control)
                        return std::unexpected(std::move(control.error()));
                    if (!std::ranges::contains(held, *control))
                        held.push_back(*control);
                }
                auto& states = seat->get().masterControlState;
                for (auto& [control, state] : states) {
                    if (!std::ranges::contains(held, control))
                        state.slavesHeld.remove(connectionId);
                }
                for (auto control : held)
                    states[control].slavesHeld.add(connectionId);
                break;
            }
        case Command::Aim:
            {
                auto x = firstArg->get().as<float>();
                if (!x)
                    return std::unexpected(std::move(x.error()));
                auto yArg = args.at(2);
                if (!yArg)
                    return std::unexpected(std::move(yArg.error()));
                auto y = yArg->get().as<float>();
                if (!y)
                    return std::unexpected(std::move(y.error()));
                seat->get().masterAimPosition = {*x, *y};
                break;
            }
    }

    aliveMasterConnections_.insert_or_assign(connectionId, GameTimer(slaveControlTimeout_));
    return ChainableJsonMessageResponse(Json());
}

RectF Vehicle::interactive_bound_box() const {
    return collision_area();
}

bool Vehicle::is_interactive() const {
    return interactive_.get();
}

std::expected<InteractAction, StarException> Vehicle::interact(InteractRequest const& request) {
    auto result = recover_lua_script_error(
        scriptComponent_.invoke<Json>("onInteraction",
                                      JsonObject{{"sourceId", request.sourceId},
                                                 {"sourcePosition",
                                                  json_from_vec2f(request.sourcePosition)},
                                                 {"interactPosition",
                                                  json_from_vec2f(request.interactPosition)}}));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result && !(**result).is_null())
        return interact_action_from_script(**result, entity_id());

    auto distanceSquared =
        [&](LoungePositionConfig const& lounge) -> std::expected<float, StarException> {
        auto anchor = networkedAnimator_->part_point(lounge.part, lounge.partAnchor);
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        if (!*anchor)
            return std::unexpected(
                VehicleException(Star::format("Missing lounge anchor '{}' on part '{}'",
                                              lounge.partAnchor, lounge.part)));
        return vmag_squared(**anchor + position() - request.interactPosition);
    };
    std::optional<std::reference_wrapper<LoungePositionConfig const>> first;
    std::size_t bestIndex{};
    std::optional<float> bestDistance;
    for (auto&& [index, entry] : std::views::enumerate(loungePositions_)) {
        auto const& seat = entry.second;
        if (!seat.enabled.get())
            continue;
        if (!first) {
            first = std::cref(seat);
            bestIndex = index;
            continue;
        }
        auto distance = distanceSquared(seat);
        if (!distance)
            return std::unexpected(std::move(distance.error()));
        if (!bestDistance) {
            auto selectedDistance = distanceSquared(first->get());
            if (!selectedDistance)
                return std::unexpected(std::move(selectedDistance.error()));
            bestDistance = *selectedDistance;
        }
        if (*distance < *bestDistance) {
            bestIndex = index;
            bestDistance = *distance;
        }
    }

    if (first)
        return InteractAction(InteractActionType::SitDown, entity_id(), bestIndex);

    return InteractAction();
}

std::size_t Vehicle::anchor_count() const {
    return loungePositions_.size();
}

std::expected<std::shared_ptr<LoungeAnchor const>, StarException>
Vehicle::lounge_anchor(std::size_t positionIndex) const {
    auto positionEntry = loungePositions_.value_at(positionIndex);
    if (!positionEntry)
        return std::unexpected(std::move(positionEntry.error()));
    auto const& positionConfig = positionEntry->get();
    if (!positionConfig.enabled.get())
        return {};

    auto transform = networkedAnimator_->final_part_transformation(positionConfig.part);
    if (!transform)
        return std::unexpected(std::move(transform.error()));
    Mat3F partTransformation = std::move(*transform);
    auto positionProperty =
        networkedAnimator_->part_property(positionConfig.part, positionConfig.partAnchor);
    if (!positionProperty)
        return std::unexpected(std::move(positionProperty.error()));
    auto anchorPoint = positionProperty->as<Vec2F>();
    if (!anchorPoint)
        return std::unexpected(std::move(anchorPoint.error()));
    Vec2F partAnchor = std::move(*anchorPoint);

    auto loungePosition = std::make_shared<LoungeAnchor>();
    loungePosition->position = partTransformation.transform_point(partAnchor) + position();
    if (positionConfig.exitBottomOffset)
        loungePosition->exitBottomPosition =
            partTransformation.transform_point(partAnchor +
                                               positionConfig.exitBottomOffset.value_or(Vec2F{})) +
            position();
    loungePosition->direction =
        partTransformation.determinant() > 0 ? Direction::Right : Direction::Left;
    loungePosition->angle = partTransformation.transform_angle(0.0f);
    if (loungePosition->direction == Direction::Left)
        loungePosition->angle += std::numbers::pi;
    loungePosition->controllable = true;
    loungePosition->loungeRenderLayer = render_layer_(VehicleLayer::Passenger);
    loungePosition->orientation = positionConfig.orientation.get();
    loungePosition->emote = positionConfig.emote.get();
    loungePosition->dance = positionConfig.dance.get();
    {
        ImageScriptScope source(is_master() ? positionConfig.directiveSource : nullptr);
        loungePosition->directives = positionConfig.directives.get();
    }
    loungePosition->statusEffects = positionConfig.statusEffects.get();
    loungePosition->armorCosmeticOverrides = positionConfig.armorCosmeticOverrides;
    loungePosition->cursorOverride = positionConfig.cursorOverride;
    loungePosition->cameraFocus = positionConfig.cameraFocus;
    loungePosition->suppressTools = positionConfig.suppressTools;
    return loungePosition;
}

std::expected<void, StarException> Vehicle::lounge_control(std::size_t index,
                                                           LoungeControl loungeControl) {
    auto positionEntry = loungePositions_.value_at(index);
    if (!positionEntry)
        return std::unexpected(std::move(positionEntry.error()));
    auto& loungePosition = positionEntry->get();
    if (is_slave())
        loungePosition.slaveNewControls.add(loungeControl);
    else
        loungePosition.masterControlState[loungeControl].masterHeld = true;
    return {};
}

std::expected<void, StarException> Vehicle::lounge_aim(std::size_t index,
                                                       Vec2F const& aimPosition) {
    auto positionEntry = loungePositions_.value_at(index);
    if (!positionEntry)
        return std::unexpected(std::move(positionEntry.error()));
    auto& loungePosition = positionEntry->get();
    if (is_slave())
        loungePosition.slaveNewAimPosition = aimPosition;
    else
        loungePosition.masterAimPosition = aimPosition;
    return {};
}

std::expected<List<PhysicsForceRegion>, StarException> Vehicle::force_regions() const {
    List<PhysicsForceRegion> forces;
    for (auto const& [name, config] : forceRegions_) {
        if (!config.enabled.get())
            continue;
        Vec2F translation = position();
        if (config.attachToPart) {
            auto transform = networkedAnimator_->final_part_transformation(*config.attachToPart);
            if (!transform)
                return std::unexpected(std::move(transform.error()));
            translation += transform->transform_point(Vec2F{});
        }
        auto& force = forces.emplace_back(config.forceRegion);
        std::visit([&](physics_force_region auto& region) { region.translate(translation); },
                   force);
    }
    return forces;
}

std::expected<List<DamageSource>, StarException> Vehicle::damage_sources() const {
    List<DamageSource> sources;
    for (auto const& p : damageSources_) {
        if (p.second.enabled.get()) {
            DamageSource damageSource = p.second.damageSource;

            if (p.second.attachToPart) {
                auto transform =
                    networkedAnimator_->final_part_transformation(p.second.attachToPart.value());
                if (!transform)
                    return std::unexpected(std::move(transform.error()));
                Mat3F partTransformation = std::move(*transform);
                std::visit(
                    [partTransformation](auto& da) {
                        if constexpr (!std::is_same_v<std::remove_cvref_t<decltype(da)>,
                                                      std::monostate>)
                            da.transform(partTransformation);
                    },
                    damageSource.damageArea);
            }

            damageSource.team = damageTeam_.get();
            damageSource.sourceEntityId = entity_id();

            sources.push_back(std::move(damageSource));
        }
    }
    return sources;
}

std::size_t Vehicle::moving_collision_count() const {
    return movingCollisions_.size();
}

std::expected<std::optional<PhysicsMovingCollision>, StarException>
Vehicle::moving_collision(std::size_t positionIndex) const {
    auto collisionEntry = movingCollisions_.value_at(positionIndex);
    if (!collisionEntry)
        return std::unexpected(std::move(collisionEntry.error()));
    auto const& collisionConfig = collisionEntry->get();
    if (!collisionConfig.enabled.get())
        return {};

    PhysicsMovingCollision collision = collisionConfig.movingCollision;

    if (collisionConfig.attachToPart) {
        auto transform =
            networkedAnimator_->final_part_transformation(*collisionConfig.attachToPart);
        if (!transform)
            return std::unexpected(std::move(transform.error()));
        Mat3F partTransformation = std::move(*transform);

        Vec2F localTranslation = partTransformation.transform_point(Vec2F());
        collision.position += localTranslation;

        Mat3F localTransform = Mat3F::translation(-localTranslation) * partTransformation;
        collision.collision.transform(localTransform);
    }

    collision.position += position();

    return collision;
}

std::expected<std::optional<LuaValue>, StarException>
Vehicle::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    return recover_lua_script_error(scriptComponent_.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Vehicle::eval_script(String const& code) {
    return recover_lua_script_error(scriptComponent_.eval(code));
}

MovementController& Vehicle::movement_controller() {
    return *movementController_;
}

void Vehicle::set_position(Vec2F const& position) {
    reset_presentation();
    movementController_->set_position(position);
}

EntityRenderLayer Vehicle::render_layer_(VehicleLayer vehicleLayer) const {
    // Z-offset based on entity id, so vehicles don't overlap strangely.
    return overrideRenderLayer_
               ? (*overrideRenderLayer_ + static_cast<unsigned>(vehicleLayer))
               : (baseRenderLayer_ +
                  vehicle_layer_offset(entity_id(), static_cast<EntityRenderLayer>(vehicleLayer)));
}

std::expected<LuaCallbacks, StarException> Vehicle::make_vehicle_callbacks_() {
    LuaCallbacks callbacks;

    if (auto controlHeld =
            callbacks.register_callback("controlHeld",
                                        [this](String const& loungeName, String const& controlName)
                                            -> std::expected<bool, StarException> {
                                            auto lounge = loungePositions_.get(loungeName);
                                            if (!lounge)
                                                return std::unexpected(std::move(lounge.error()));
                                            auto control =
                                                enum_value<LOUNGE_CONTROL_NAMES>(controlName);
                                            if (!control)
                                                return std::unexpected(std::move(control.error()));
                                            auto const& states = lounge->get().masterControlState;
                                            auto state = states.find_ref(*control);
                                            return state && (state->get().masterHeld ||
                                                             !state->get().slavesHeld.empty());
                                        });
        !controlHeld)
        return std::unexpected(std::move(controlHeld.error()));

    if (auto shiftingHeld =
            callbacks.register_callback("shiftingHeld",
                                        [this](String const& loungeName)
                                            -> std::expected<bool, StarException> {
                                            auto lounge = loungePositions_.get(loungeName);
                                            if (!lounge)
                                                return std::unexpected(std::move(lounge.error()));
                                            auto const& states = lounge->get().masterControlState;
                                            if (auto walk = states.find_ref(LoungeControl::Walk);
                                                walk && (walk->get().masterHeld ||
                                                         !walk->get().slavesHeld.empty()))
                                                return true;

                                            auto index = lounge_index_(loungeName);
                                            if (!index)
                                                return std::unexpected(std::move(index.error()));
                                            auto occupants = entities_lounging_in(*index);
                                            if (!occupants)
                                                return std::unexpected(
                                                    std::move(occupants.error()));
                                            for (EntityId entity : *occupants) {
                                                auto currentWorld = world();
                                                if (!currentWorld)
                                                    return std::unexpected(
                                                        std::move(currentWorld.error()));
                                                if (auto player =
                                                        currentWorld->get().get<Player>(entity))
                                                    return player->shifting();
                                            }
                                            return false;
                                        });
        !shiftingHeld)
        return std::unexpected(std::move(shiftingHeld.error()));

    if (auto registered =
            callbacks.register_callback("aimPosition",
                                        [this](String const& loungeName)
                                            -> std::expected<Vec2F, StarException> {
                                            auto positionEntry = loungePositions_.get(loungeName);
                                            if (!positionEntry)
                                                return std::unexpected(
                                                    std::move(positionEntry.error()));
                                            return positionEntry->get().masterAimPosition;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("entityLoungingIn",
                                        [this](String const& name)
                                            -> std::expected<LuaValue, StarException> {
                                            auto loungeIndex = lounge_index_(name);
                                            if (!loungeIndex)
                                                return std::unexpected(
                                                    std::move(loungeIndex.error()));
                                            auto occupants =
                                                entities_lounging_in(std::move(*loungeIndex));
                                            if (!occupants)
                                                return std::unexpected(
                                                    std::move(occupants.error()));
                                            auto entitiesIn = std::move(*occupants);
                                            if (entitiesIn.empty())
                                                return LUA_NIL;
                                            auto occupant = entitiesIn.first();
                                            if (!occupant)
                                                return std::unexpected(std::move(occupant.error()));
                                            return LuaInt(*occupant);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setLoungeEnabled",
                                        [this](String const& name,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto positionEntry = loungePositions_.get(name);
                                            if (!positionEntry)
                                                return std::unexpected(
                                                    std::move(positionEntry.error()));
                                            positionEntry->get().enabled.set(enabled);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setLoungeOrientation",
                                        [this](String const& name, String const& orientation)
                                            -> std::expected<void, StarException> {
                                            auto positionEntry = loungePositions_.get(name);
                                            if (!positionEntry)
                                                return std::unexpected(
                                                    std::move(positionEntry.error()));
                                            auto parsed =
                                                enum_value<LOUNGE_ORIENTATION_NAMES>(orientation);
                                            if (!parsed)
                                                return std::unexpected(std::move(parsed.error()));
                                            positionEntry->get().orientation.set(*parsed);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setLoungeEmote",
                                        [this](String const& name, std::optional<String> emote)
                                            -> std::expected<void, StarException> {
                                            auto positionEntry = loungePositions_.get(name);
                                            if (!positionEntry)
                                                return std::unexpected(
                                                    std::move(positionEntry.error()));
                                            positionEntry->get().emote.set(std::move(emote));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setLoungeDance",
                                        [this](String const& name, std::optional<String> dance)
                                            -> std::expected<void, StarException> {
                                            auto positionEntry = loungePositions_.get(name);
                                            if (!positionEntry)
                                                return std::unexpected(
                                                    std::move(positionEntry.error()));
                                            positionEntry->get().dance.set(std::move(dance));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setLoungeDirectives",
                                              [this](String const& name,
                                                     std::optional<String> directives)
                                                  -> std::expected<void, StarException> {
                                                  auto position = loungePositions_.get(name);
                                                  if (!position)
                                                      return std::unexpected(
                                                          std::move(position.error()));
                                                  position->get().directiveSource =
                                                      directives ? ImageScriptScope::current()
                                                                 : nullptr;
                                                  position->get().directives.set(directives);
                                                  return {};
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback(
            "setLoungeStatusEffects",
            [this](String const& name,
                   JsonArray const& statusEffects) -> std::expected<void, StarException> {
                auto positionEntry = loungePositions_.get(name);
                if (!positionEntry)
                    return std::unexpected(std::move(positionEntry.error()));
                auto effects =
                    json_to_list<PersistentStatusEffect>(Json(statusEffects),
                                                         json_to_persistent_status_effect);
                if (!effects)
                    return std::unexpected(std::move(effects.error()));
                positionEntry->get().statusEffects.set(std::move(*effects));
                return {};
            });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setPersistent",
                                        [this](bool persistent) { set_persistent(persistent); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setInteractive",
                                                      [this](bool interactive) {
                                                          interactive_.set(interactive);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDamageTeam",
                                        [this](
                                            Json damageTeam) -> std::expected<void, StarException> {
                                            auto team = EntityDamageTeam::create(damageTeam);
                                            if (!team)
                                                return std::unexpected(std::move(team.error()));
                                            damageTeam_.set(std::move(*team));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDamageSourceEnabled",
                                        [this](String const& name,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto source = damageSources_.get(name);
                                            if (!source)
                                                return std::unexpected(std::move(source.error()));
                                            source->get().enabled.set(enabled);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setMovingCollisionEnabled",
                                        [this](String const& name,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto collision = movingCollisions_.get(name);
                                            if (!collision)
                                                return std::unexpected(
                                                    std::move(collision.error()));
                                            collision->get().enabled.set(enabled);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setForceRegionEnabled",
                                        [this](String const& name,
                                               bool enabled) -> std::expected<void, StarException> {
                                            auto region = forceRegions_.get(name);
                                            if (!region)
                                                return std::unexpected(std::move(region.error()));
                                            region->get().enabled.set(enabled);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("destroy", [this]() { shouldDestroy_ = true; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setAnimationParameter",
                                        [this](String name, Json value) {
                                            scriptedAnimationParameters_.set(std::move(name),
                                                                             std::move(value));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    return callbacks;
}

std::expected<Json, StarException> Vehicle::config_value_(String const& key,
                                                          Json defaultValue) const {
    return json_merge_query_def(key, std::move(defaultValue), baseConfig_, dynamicConfig_);
}

std::expected<std::size_t, StarException> Vehicle::lounge_index_(String const& name) const {
    auto index = loungePositions_.index_of(name);
    if (!index)
        return std::unexpected(
            VehicleException(Star::format("No such lounge position '{}'", name)));
    return *index;
}

}  // namespace Star
