import star.json;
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

    auto typeName = baseConfig_.get_string("name");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    typeName_ = std::move(*typeName);

    auto persistent = config_value_("persistent", false).and_then(&Json::to_bool);
    if (!persistent)
        return std::unexpected(std::move(persistent.error()));
    set_persistent(*persistent);

    auto clientModeName =
        config_value_("clientEntityMode", "ClientSlaveOnly").and_then(&Json::to_string);
    if (!clientModeName)
        return std::unexpected(std::move(clientModeName.error()));
    if (!CLIENT_ENTITY_MODE_NAMES)
        return std::unexpected(CLIENT_ENTITY_MODE_NAMES.error());
    auto clientMode = CLIENT_ENTITY_MODE_NAMES->get_left(*clientModeName);
    if (!clientMode)
        return std::unexpected(std::move(clientMode.error()));
    clientEntityMode_ = clientMode->get();

    auto script = config_value_("script").and_then(&Json::to_string);
    if (!script)
        return std::unexpected(std::move(script.error()));
    if (auto loaded = scriptComponent_.set_script(AssetPath::relative_to(path, *script)); !loaded)
        return std::unexpected(std::move(loaded.error()));

    auto scriptDelta = config_value_("scriptDelta", 1).and_then(&Json::to_uint);
    if (!scriptDelta)
        return std::unexpected(std::move(scriptDelta.error()));
    scriptComponent_.set_update_delta(*scriptDelta);

    auto boundBox = config_value_("boundBox").and_then(json_to_rectf);
    if (!boundBox)
        return std::unexpected(std::move(boundBox.error()));
    boundBox_ = *boundBox;

    auto slaveTimeout = config_value_("slaveControlTimeout").and_then(&Json::to_float);
    if (!slaveTimeout)
        return std::unexpected(std::move(slaveTimeout.error()));
    slaveControlTimeout_ = *slaveTimeout;

    auto receiveExtraControls =
        config_value_("receiveExtraControls", false).and_then(&Json::to_bool);
    if (!receiveExtraControls)
        return std::unexpected(std::move(receiveExtraControls.error()));
    receiveExtraControls_ = *receiveExtraControls;

    auto slaveHeartbeat = config_value_("slaveControlHeartbeat").and_then(&Json::to_float);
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

    auto interactive = config_value_("interactive", true).and_then(&Json::to_bool);
    if (!interactive)
        return std::unexpected(std::move(interactive.error()));
    interactive_.set(*interactive);

    auto baseLayerName = config_value_("baseRenderLayer", "Vehicle").and_then(&Json::to_string);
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
        auto overrideLayerName = overrideLayerConfig->to_string();
        if (!overrideLayerName)
            return std::unexpected(std::move(overrideLayerName.error()));
        auto overrideLayer = parse_render_layer(*overrideLayerName);
        if (!overrideLayer)
            return std::unexpected(std::move(overrideLayer.error()));
        overrideRenderLayer_ = *overrideLayer;
    }

    auto animationScript =
        config_value_("animationScript").and_then([](Json&& value) { return value.opt_string(); });
    if (!animationScript)
        return std::unexpected(std::move(animationScript.error()));
    if (*animationScript) {
        if (auto loaded = scriptedAnimator_.set_script(std::move(**animationScript)); !loaded)
            return std::unexpected(std::move(loaded.error()));
    }

    if (auto parsed = parse_lounge_positions_(); !parsed)
        return std::unexpected(std::move(parsed.error()));
    if (auto parsed = parse_moving_collisions_(); !parsed)
        return std::unexpected(std::move(parsed.error()));
    if (auto parsed = parse_force_regions_(); !parsed)
        return std::unexpected(std::move(parsed.error()));
    if (auto parsed = parse_damage_sources_(); !parsed)
        return std::unexpected(std::move(parsed.error()));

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

    auto animator =
        NetworkedAnimator::create(this->root(), std::move(*animationConfig), std::move(path));
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    networkedAnimator_ = std::move(*animator);

    auto globalTags =
        config_value_("animationGlobalTags", JsonObject{}).and_then(&Json::iterate_object);
    if (!globalTags)
        return std::unexpected(std::move(globalTags.error()));
    for (auto const& [tag, value] : *globalTags) {
        auto text = value.to_string();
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
            auto text = value.to_string();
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
        return std::unexpected(std::move(reset.error()));

    // Registration order is part of the vehicle wire format.
    if (auto added = netGroup_.add_net_element(interactive_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(*movementController_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(*networkedAnimator_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(damageTeam_); !added)
        return std::unexpected(std::move(added.error()));

    loungePositions_.sort_by_key();
    for (auto& [name, position] : loungePositions_) {
        if (auto added = netGroup_.add_net_element(position.enabled); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = netGroup_.add_net_element(position.orientation); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = netGroup_.add_net_element(position.emote); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = netGroup_.add_net_element(position.dance); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = netGroup_.add_net_element(position.directives); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = netGroup_.add_net_element(position.statusEffects); !added)
            return std::unexpected(std::move(added.error()));
    }

    movingCollisions_.sort_by_key();
    for (auto& [name, collision] : movingCollisions_) {
        if (auto added = netGroup_.add_net_element(collision.enabled); !added)
            return std::unexpected(std::move(added.error()));
    }

    forceRegions_.sort_by_key();
    for (auto& [name, region] : forceRegions_) {
        if (auto added = netGroup_.add_net_element(region.enabled); !added)
            return std::unexpected(std::move(added.error()));
    }

    damageSources_.sort_by_key();
    for (auto& [name, source] : damageSources_) {
        if (auto added = netGroup_.add_net_element(source.enabled); !added)
            return std::unexpected(std::move(added.error()));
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
        auto part = config.get_string("part");
        if (!part)
            return std::unexpected(std::move(part.error()));
        position.part = std::move(*part);

        auto partAnchor = config.get_string("partAnchor");
        if (!partAnchor)
            return std::unexpected(std::move(partAnchor.error()));
        position.partAnchor = std::move(*partAnchor);

        auto exitBottomOffset =
            config.get("exitBottomOffset", Json{}).and_then([](Json const& value) {
                return json_to_optional<Vec2F>(value, json_to_vec2f);
            });
        if (!exitBottomOffset)
            return std::unexpected(std::move(exitBottomOffset.error()));
        position.exitBottomOffset = *exitBottomOffset;

        auto armorCosmeticOverrides = config.get_object("armorCosmeticOverrides", JsonObject{});
        if (!armorCosmeticOverrides)
            return std::unexpected(std::move(armorCosmeticOverrides.error()));
        position.armorCosmeticOverrides = std::move(*armorCosmeticOverrides);

        auto cursorOverride = config.opt_string("cursorOverride");
        if (!cursorOverride)
            return std::unexpected(std::move(cursorOverride.error()));
        position.cursorOverride = std::move(*cursorOverride);

        auto cameraFocus = config.get_bool("cameraFocus", false);
        if (!cameraFocus)
            return std::unexpected(std::move(cameraFocus.error()));
        position.cameraFocus = *cameraFocus;

        auto enabled = config.get_bool("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        position.enabled.set(*enabled);

        auto orientationName = config.opt_string("orientation");
        if (!orientationName)
            return std::unexpected(std::move(orientationName.error()));
        if (*orientationName) {
            if (!LOUNGE_ORIENTATION_NAMES)
                return std::unexpected(LOUNGE_ORIENTATION_NAMES.error());
            auto orientation = LOUNGE_ORIENTATION_NAMES->get_left(**orientationName);
            if (!orientation)
                return std::unexpected(std::move(orientation.error()));
            position.orientation.set(orientation->get());
        }

        auto emote = config.opt_string("emote");
        if (!emote)
            return std::unexpected(std::move(emote.error()));
        position.emote.set(std::move(*emote));

        auto dance = config.opt_string("dance");
        if (!dance)
            return std::unexpected(std::move(dance.error()));
        position.dance.set(std::move(*dance));

        auto directives = config.opt_string("directives");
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

        auto suppressTools = config.opt_bool("suppressTools");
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
        auto attachToPart = config.opt_string("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        collision.attachToPart = std::move(*attachToPart);
        auto enabled = config.get_bool("enabled", true);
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
        auto attachToPart = config.opt_string("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        region.attachToPart = std::move(*attachToPart);
        auto enabled = config.get_bool("enabled", true);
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
        auto attachToPart = config.opt_string("attachToPart");
        if (!attachToPart)
            return std::unexpected(std::move(attachToPart.error()));
        source.attachToPart = std::move(*attachToPart);
        auto enabled = config.get_bool("enabled", true);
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
        return std::unexpected(std::move(damageTeam.error()));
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
        return std::unexpected(std::move(loaded.error()));
    auto encodedTeam = json_detail::require_field(diskStore, "damageTeam");
    if (!encodedTeam)
        return std::unexpected(std::move(encodedTeam.error()));
    auto damageTeam = EntityDamageTeam::create(encodedTeam->get());
    if (!damageTeam)
        return std::unexpected(std::move(damageTeam.error()));
    damageTeam_.set(std::move(*damageTeam));
    auto persistent = diskStore.get_bool("persistent");
    if (!persistent)
        return std::unexpected(std::move(persistent.error()));
    set_persistent(*persistent);
    auto scriptStorage = diskStore.get_object("scriptStorage");
    if (!scriptStorage)
        return std::unexpected(std::move(scriptStorage.error()));
    if (auto stored = scriptComponent_.set_script_storage(std::move(*scriptStorage)); !stored)
        return std::unexpected(std::move(stored.error()));
    return {};
}

EntityType Vehicle::entity_type() const {
    return EntityType::Vehicle;
}

ClientEntityMode Vehicle::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<std::optional<HitType>, StarException>
Vehicle::query_hit(DamageSource const& source) const {
    auto result1264 = world();
    if (!result1264)
        return std::unexpected(std::move(result1264.error()));
    auto result1265 = source.intersects_with_poly(result1264->get().geometry(),
                                                  movementController_->collision_body());
    if (!result1265)
        return std::unexpected(std::move(result1265.error()));
    if (std::move(*result1265))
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

    auto result1262 = recover_lua_script_error(
        scriptComponent_.invoke<List<DamageNotification>>("applyDamage", damage));
    if (!result1262)
        return std::unexpected(std::move(result1262.error()));
    return std::move(*result1262).value_or(List<DamageNotification>{});
}

std::expected<List<DamageNotification>, StarException> Vehicle::self_damage_notifications() {
    auto result1260 = recover_lua_script_error(
        scriptComponent_.invoke<List<DamageNotification>>("selfDamageNotifications"));
    if (!result1260)
        return std::unexpected(std::move(result1260.error()));
    return std::move(*result1260).value_or(List<DamageNotification>{});
}

std::expected<void, StarException> Vehicle::init(World& world, EntityId entityId, EntityMode mode) {
    auto result1241 = Entity::init(world, entityId, mode);
    if (!result1241)
        return std::unexpected(std::move(result1241.error()));
    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    if (is_master()) {
        auto result1242 = make_vehicle_callbacks_();
        if (!result1242)
            return std::unexpected(std::move(result1242.error()));
        auto result1243 = scriptComponent_.add_callbacks("vehicle", std::move(*result1242));
        if (!result1243)
            return std::unexpected(std::move(result1243.error()));
        auto result1244 = lua_bindings::make_config_callbacks(
            [this](String const& name, Json const& def) { return config_value_(name, def); });
        if (!result1244)
            return std::unexpected(std::move(result1244.error()));
        auto result1245 = scriptComponent_.add_callbacks("config", std::move(*result1244));
        if (!result1245)
            return std::unexpected(std::move(result1245.error()));
        auto result1246 = lua_bindings::make_entity_callbacks(*this);
        if (!result1246)
            return std::unexpected(std::move(result1246.error()));
        auto result1247 = scriptComponent_.add_callbacks("entity", std::move(*result1246));
        if (!result1247)
            return std::unexpected(std::move(result1247.error()));
        auto result1248 = lua_bindings::make_movement_controller_callbacks(*movementController_);
        if (!result1248)
            return std::unexpected(std::move(result1248.error()));
        auto result1249 = scriptComponent_.add_callbacks("mcontroller", std::move(*result1248));
        if (!result1249)
            return std::unexpected(std::move(result1249.error()));
        auto result1250 = lua_bindings::make_networked_animator_callbacks(*networkedAnimator_);
        if (!result1250)
            return std::unexpected(std::move(result1250.error()));
        auto result1251 = scriptComponent_.add_callbacks("animator", std::move(*result1250));
        if (!result1251)
            return std::unexpected(std::move(result1251.error()));
        auto result1252 = recover_lua_script_error(scriptComponent_.init(world));
        if (!result1252)
            return std::unexpected(std::move(result1252.error()));
    } else {
        slaveHeartbeatTimer_.reset();
    }

    if (world.is_client()) {
        auto result1253 =
            lua_bindings::make_scripted_animator_callbacks(*networkedAnimator_,
                                                           [this](String const& name,
                                                                  Json const& defaultValue)
                                                               -> std::expected<Json,
                                                                                StarException> {
                                                               return scriptedAnimationParameters_
                                                                   .value(name, defaultValue);
                                                           });
        if (!result1253)
            return std::unexpected(std::move(result1253.error()));
        auto result1254 =
            scriptedAnimator_.add_callbacks("animationConfig", std::move(*result1253));
        if (!result1254)
            return std::unexpected(std::move(result1254.error()));
        auto result1255 = lua_bindings::make_config_callbacks(
            [this](String const& name, Json const& def) { return config_value_(name, def); });
        if (!result1255)
            return std::unexpected(std::move(result1255.error()));
        auto result1256 = scriptedAnimator_.add_callbacks("config", std::move(*result1255));
        if (!result1256)
            return std::unexpected(std::move(result1256.error()));
        auto result1257 = lua_bindings::make_entity_callbacks(*this);
        if (!result1257)
            return std::unexpected(std::move(result1257.error()));
        auto result1258 = scriptedAnimator_.add_callbacks("entity", std::move(*result1257));
        if (!result1258)
            return std::unexpected(std::move(result1258.error()));

        auto result1259 = recover_lua_script_error(scriptedAnimator_.init(world));
        if (!result1259)
            return std::unexpected(std::move(result1259.error()));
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
        remember(scriptComponent_.remove_callbacks("vehicle"));
        remember(scriptComponent_.remove_callbacks("config"));
        remember(scriptComponent_.remove_callbacks("entity"));
        remember(scriptComponent_.remove_callbacks("mcontroller"));
        remember(scriptComponent_.remove_callbacks("animator"));
    }
    if (auto attachedWorld = maybe_world(); attachedWorld && attachedWorld->get().is_client()) {
        remember(recover_lua_script_error(scriptedAnimator_.uninit()));
        remember(scriptedAnimator_.remove_callbacks("animationConfig"));
        remember(scriptedAnimator_.remove_callbacks("config"));
        remember(scriptedAnimator_.remove_callbacks("entity"));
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
    auto result1229 = netGroup_.write_net_state(fromVersion, rules);
    if (!result1229)
        return std::unexpected(std::move(result1229.error()));
    return std::move(*result1229);
}

std::expected<void, StarException> Vehicle::read_net_state(ByteArray const& data,
                                                           float interpolationTime,
                                                           NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> Vehicle::enable_interpolation(float extrapolationHint) {
    auto result1227 = netGroup_.enable_net_interpolation(extrapolationHint);
    if (!result1227)
        return std::unexpected(std::move(result1227.error()));
    return {};
}

std::expected<void, StarException> Vehicle::disable_interpolation() {
    auto result1226 = netGroup_.disable_net_interpolation();
    if (!result1226)
        return std::unexpected(std::move(result1226.error()));
    return {};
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
            return std::unexpected(std::move(updated.error()));
        networkedAnimatorDynamicTarget_.update_position(position());
    } else if (auto updated = networkedAnimator_->update(dt, std::nullopt); !updated) {
        return std::unexpected(std::move(updated.error()));
    }

    if (is_master()) {
        if (auto moved = movementController_->tick_master(dt); !moved)
            return std::unexpected(std::move(moved.error()));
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
            return std::unexpected(std::move(interpolated.error()));
        if (auto moved = movementController_->tick_slave(dt); !moved)
            return std::unexpected(std::move(moved.error()));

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
                    if (!LOUNGE_CONTROL_NAMES)
                        return std::unexpected(LOUNGE_CONTROL_NAMES.error());
                    auto name = LOUNGE_CONTROL_NAMES->get_right(control);
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    held.emplace_back(name->get());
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
                        if (!LOUNGE_CONTROL_NAMES)
                            return std::unexpected(LOUNGE_CONTROL_NAMES.error());
                        auto name = LOUNGE_CONTROL_NAMES->get_right(control);
                        if (!name)
                            return std::unexpected(std::move(name.error()));
                        auto sent =
                            animatorWorld->get().send_entity_message(entity_id(),
                                                                     pressed
                                                                         ? String("control_on")
                                                                         : String("control_off"),
                                                                     {index, name->get()});
                        if (!sent)
                            return std::unexpected(std::move(sent.error()));
                    }
                    return {};
                };
                if (auto sent = sendChanges(seat.slaveNewControls, seat.slaveOldControls, true);
                    !sent)
                    return std::unexpected(std::move(sent.error()));
                if (auto sent = sendChanges(seat.slaveOldControls, seat.slaveNewControls, false);
                    !sent)
                    return std::unexpected(std::move(sent.error()));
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
    auto&& result1190 = networkedAnimatorDynamicTarget_.pull_new_audios();
    auto result1191 = renderer.add_audios(std::move(result1190));
    if (!result1191)
        return std::unexpected(std::move(result1191.error()));
    auto&& result1192 = networkedAnimatorDynamicTarget_.pull_new_particles();
    auto result1193 = renderer.add_particles(std::move(result1192));
    if (!result1193)
        return std::unexpected(std::move(result1193.error()));
    auto&& result1196 = scriptedAnimator_.pull_new_audios();
    auto result1197 = renderer.add_audios(std::move(result1196));
    if (!result1197)
        return std::unexpected(std::move(result1197.error()));
    auto&& result1198 = scriptedAnimator_.pull_new_particles();
    auto result1199 = renderer.add_particles(std::move(result1198));
    if (!result1199)
        return std::unexpected(std::move(result1199.error()));
    return {};
}

std::expected<void, StarException> Vehicle::render(RenderCallback& renderer) {
    auto sample = networkedAnimator_->sample(renderer.presentation().interpolation());
    auto result1187 = sample.drawables_with_z_level(position());
    if (!result1187)
        return std::unexpected(std::move(result1187.error()));
    for (auto& drawable : std::move(*result1187)) {
        if (drawable.second < 0.0f) {
            auto result1188 =
                renderer.add_drawable(std::move(drawable.first), render_layer_(VehicleLayer::Back));
            if (!result1188)
                return std::unexpected(std::move(result1188.error()));
        } else {
            auto result1189 = renderer.add_drawable(std::move(drawable.first),
                                                    render_layer_(VehicleLayer::Front));
            if (!result1189)
                return std::unexpected(std::move(result1189.error()));
        }
    }

    auto&& result1194 = scriptedAnimator_.drawables();
    for (auto const& drawablePair : result1194) {
        auto result1195 =
            renderer.add_drawable(drawablePair.first,
                                  drawablePair.second.value_or(render_layer_(VehicleLayer::Front)));
        if (!result1195)
            return std::unexpected(std::move(result1195.error()));
    }
    return {};
}

std::expected<void, StarException> Vehicle::render_light_sources(RenderCallback& renderer) {
    auto sample = networkedAnimator_->sample(renderer.presentation().interpolation());
    auto lights = sample.light_sources(position());
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    if (auto added = renderer.add_light_sources(*lights); !added)
        return std::unexpected(std::move(added.error()));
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
        auto result1177 =
            networkedAnimator_->update(0.0, std::ref(networkedAnimatorDynamicTarget_));
        if (!result1177)
            return std::unexpected(std::move(result1177.error()));

        auto&& result1178 = networkedAnimatorDynamicTarget_.pull_new_audios();
        auto result1179 = renderCallback->get().add_audios(std::move(result1178));
        if (!result1179)
            return std::unexpected(std::move(result1179.error()));
        auto&& result1180 = networkedAnimatorDynamicTarget_.pull_new_particles();
        auto result1181 = renderCallback->get().add_particles(std::move(result1180));
        if (!result1181)
            return std::unexpected(std::move(result1181.error()));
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
    auto seatIndex = seatArg->get().to_uint();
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
        if (!LOUNGE_CONTROL_NAMES)
            return std::unexpected(LOUNGE_CONTROL_NAMES.error());
        auto control = LOUNGE_CONTROL_NAMES->get_left(name->get());
        if (!control)
            return std::unexpected(std::move(control.error()));
        return control->get();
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
                auto x = firstArg->get().to_float();
                if (!x)
                    return std::unexpected(std::move(x.error()));
                auto yArg = args.at(2);
                if (!yArg)
                    return std::unexpected(std::move(yArg.error()));
                auto y = yArg->get().to_float();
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
    auto result1130 = loungePositions_.value_at(positionIndex);
    if (!result1130)
        return std::unexpected(std::move(result1130.error()));
    auto const& positionConfig = result1130->get();
    if (!positionConfig.enabled.get())
        return {};

    auto result1131 = networkedAnimator_->final_part_transformation(positionConfig.part);
    if (!result1131)
        return std::unexpected(std::move(result1131.error()));
    Mat3F partTransformation = std::move(*result1131);
    auto result1132 =
        networkedAnimator_->part_property(positionConfig.part, positionConfig.partAnchor);
    if (!result1132)
        return std::unexpected(std::move(result1132.error()));
    auto result1133 = json_to_vec2f(std::move(*result1132));
    if (!result1133)
        return std::unexpected(std::move(result1133.error()));
    Vec2F partAnchor = std::move(*result1133);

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
    loungePosition->directives = positionConfig.directives.get();
    loungePosition->statusEffects = positionConfig.statusEffects.get();
    loungePosition->armorCosmeticOverrides = positionConfig.armorCosmeticOverrides;
    loungePosition->cursorOverride = positionConfig.cursorOverride;
    loungePosition->cameraFocus = positionConfig.cameraFocus;
    loungePosition->suppressTools = positionConfig.suppressTools;
    return loungePosition;
}

std::expected<void, StarException> Vehicle::lounge_control(std::size_t index,
                                                           LoungeControl loungeControl) {
    auto result1129 = loungePositions_.value_at(index);
    if (!result1129)
        return std::unexpected(std::move(result1129.error()));
    auto& loungePosition = result1129->get();
    if (is_slave())
        loungePosition.slaveNewControls.add(loungeControl);
    else
        loungePosition.masterControlState[loungeControl].masterHeld = true;
    return {};
}

std::expected<void, StarException> Vehicle::lounge_aim(std::size_t index,
                                                       Vec2F const& aimPosition) {
    auto result1128 = loungePositions_.value_at(index);
    if (!result1128)
        return std::unexpected(std::move(result1128.error()));
    auto& loungePosition = result1128->get();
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
                auto result1126 =
                    networkedAnimator_->final_part_transformation(p.second.attachToPart.value());
                if (!result1126)
                    return std::unexpected(std::move(result1126.error()));
                Mat3F partTransformation = std::move(*result1126);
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
    auto result1124 = movingCollisions_.value_at(positionIndex);
    if (!result1124)
        return std::unexpected(std::move(result1124.error()));
    auto const& collisionConfig = result1124->get();
    if (!collisionConfig.enabled.get())
        return {};

    PhysicsMovingCollision collision = collisionConfig.movingCollision;

    if (collisionConfig.attachToPart) {
        auto result1125 =
            networkedAnimator_->final_part_transformation(*collisionConfig.attachToPart);
        if (!result1125)
            return std::unexpected(std::move(result1125.error()));
        Mat3F partTransformation = std::move(*result1125);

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
    auto result1123 = recover_lua_script_error(scriptComponent_.invoke(func, args));
    if (!result1123)
        return std::unexpected(std::move(result1123.error()));
    return std::move(*result1123);
}

std::expected<std::optional<LuaValue>, StarException> Vehicle::eval_script(String const& code) {
    auto result1122 = recover_lua_script_error(scriptComponent_.eval(code));
    if (!result1122)
        return std::unexpected(std::move(result1122.error()));
    return std::move(*result1122);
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

    auto controlHeld =
        callbacks.register_callback("controlHeld",
                                    [this](String const& loungeName, String const& controlName)
                                        -> std::expected<bool, StarException> {
                                        auto lounge = loungePositions_.get(loungeName);
                                        if (!lounge)
                                            return std::unexpected(std::move(lounge.error()));
                                        if (!LOUNGE_CONTROL_NAMES)
                                            return std::unexpected(LOUNGE_CONTROL_NAMES.error());
                                        auto control = LOUNGE_CONTROL_NAMES->get_left(controlName);
                                        if (!control)
                                            return std::unexpected(std::move(control.error()));
                                        auto const& states = lounge->get().masterControlState;
                                        auto state = states.find_ref(control->get());
                                        return state && (state->get().masterHeld ||
                                                         !state->get().slavesHeld.empty());
                                    });
    if (!controlHeld)
        return std::unexpected(std::move(controlHeld.error()));

    auto shiftingHeld =
        callbacks
            .register_callback("shiftingHeld",
                               [this](
                                   String const& loungeName) -> std::expected<bool, StarException> {
                                   auto lounge = loungePositions_.get(loungeName);
                                   if (!lounge)
                                       return std::unexpected(std::move(lounge.error()));
                                   auto const& states = lounge->get().masterControlState;
                                   if (auto walk = states.find_ref(LoungeControl::Walk);
                                       walk &&
                                       (walk->get().masterHeld || !walk->get().slavesHeld.empty()))
                                       return true;

                                   auto index = lounge_index_(loungeName);
                                   if (!index)
                                       return std::unexpected(std::move(index.error()));
                                   auto occupants = entities_lounging_in(*index);
                                   if (!occupants)
                                       return std::unexpected(std::move(occupants.error()));
                                   for (EntityId entity : *occupants) {
                                       auto currentWorld = world();
                                       if (!currentWorld)
                                           return std::unexpected(std::move(currentWorld.error()));
                                       if (auto player = currentWorld->get().get<Player>(entity))
                                           return player->shifting();
                                   }
                                   return false;
                               });
    if (!shiftingHeld)
        return std::unexpected(std::move(shiftingHeld.error()));

    auto result1106 =
        callbacks.register_callback("aimPosition",
                                    [this](String const& loungeName)
                                        -> std::expected<Vec2F, StarException> {
                                        auto result999 = loungePositions_.get(loungeName);
                                        if (!result999)
                                            return std::unexpected(std::move(result999.error()));
                                        return result999->get().masterAimPosition;
                                    });
    if (!result1106)
        return std::unexpected(std::move(result1106.error()));

    auto result1107 =
        callbacks.register_callback("entityLoungingIn",
                                    [this](String const& name)
                                        -> std::expected<LuaValue, StarException> {
                                        auto result996 = lounge_index_(name);
                                        if (!result996)
                                            return std::unexpected(std::move(result996.error()));
                                        auto result997 =
                                            entities_lounging_in(std::move(*result996));
                                        if (!result997)
                                            return std::unexpected(std::move(result997.error()));
                                        auto entitiesIn = std::move(*result997);
                                        if (entitiesIn.empty())
                                            return LUA_NIL;
                                        auto result998 = entitiesIn.first();
                                        if (!result998)
                                            return std::unexpected(std::move(result998.error()));
                                        return LuaInt(*result998);
                                    });
    if (!result1107)
        return std::unexpected(std::move(result1107.error()));

    auto result1108 =
        callbacks.register_callback("setLoungeEnabled",
                                    [this](String const& name,
                                           bool enabled) -> std::expected<void, StarException> {
                                        auto result995 = loungePositions_.get(name);
                                        if (!result995)
                                            return std::unexpected(std::move(result995.error()));
                                        result995->get().enabled.set(enabled);
                                        return {};
                                    });
    if (!result1108)
        return std::unexpected(std::move(result1108.error()));

    auto result1109 =
        callbacks.register_callback("setLoungeOrientation",
                                    [this](String const& name, String const& orientation)
                                        -> std::expected<void, StarException> {
                                        auto result993 = loungePositions_.get(name);
                                        if (!result993)
                                            return std::unexpected(std::move(result993.error()));
                                        if (!LOUNGE_ORIENTATION_NAMES)
                                            return std::unexpected(
                                                LOUNGE_ORIENTATION_NAMES.error());
                                        auto result994 =
                                            LOUNGE_ORIENTATION_NAMES->get_left(orientation);
                                        if (!result994)
                                            return std::unexpected(std::move(result994.error()));
                                        result993->get().orientation.set(result994->get());
                                        return {};
                                    });
    if (!result1109)
        return std::unexpected(std::move(result1109.error()));

    auto result1110 =
        callbacks.register_callback("setLoungeEmote",
                                    [this](String const& name, std::optional<String> emote)
                                        -> std::expected<void, StarException> {
                                        auto result992 = loungePositions_.get(name);
                                        if (!result992)
                                            return std::unexpected(std::move(result992.error()));
                                        result992->get().emote.set(std::move(emote));
                                        return {};
                                    });
    if (!result1110)
        return std::unexpected(std::move(result1110.error()));

    auto result1111 =
        callbacks.register_callback("setLoungeDance",
                                    [this](String const& name, std::optional<String> dance)
                                        -> std::expected<void, StarException> {
                                        auto result991 = loungePositions_.get(name);
                                        if (!result991)
                                            return std::unexpected(std::move(result991.error()));
                                        result991->get().dance.set(std::move(dance));
                                        return {};
                                    });
    if (!result1111)
        return std::unexpected(std::move(result1111.error()));

    auto result1112 =
        callbacks.register_callback("setLoungeDirectives",
                                    [this](String const& name, std::optional<String> directives)
                                        -> std::expected<void, StarException> {
                                        auto result990 = loungePositions_.get(name);
                                        if (!result990)
                                            return std::unexpected(std::move(result990.error()));
                                        result990->get().directives.set(std::move(directives));
                                        return {};
                                    });
    if (!result1112)
        return std::unexpected(std::move(result1112.error()));

    auto result1113 =
        callbacks
            .register_callback("setLoungeStatusEffects",
                               [this](String const& name, JsonArray const& statusEffects)
                                   -> std::expected<void, StarException> {
                                   auto result988 = loungePositions_.get(name);
                                   if (!result988)
                                       return std::unexpected(std::move(result988.error()));
                                   auto result989 = json_to_list<
                                       PersistentStatusEffect>(Json(statusEffects),
                                                               json_to_persistent_status_effect);
                                   if (!result989)
                                       return std::unexpected(std::move(result989.error()));
                                   result988->get().statusEffects.set(std::move(*result989));
                                   return {};
                               });
    if (!result1113)
        return std::unexpected(std::move(result1113.error()));

    auto result1114 = callbacks.register_callback("setPersistent", [this](bool persistent) {
        set_persistent(persistent);
    });
    if (!result1114)
        return std::unexpected(std::move(result1114.error()));

    auto result1115 = callbacks.register_callback("setInteractive", [this](bool interactive) {
        interactive_.set(interactive);
    });
    if (!result1115)
        return std::unexpected(std::move(result1115.error()));

    auto result1116 =
        callbacks.register_callback("setDamageTeam",
                                    [this](Json damageTeam) -> std::expected<void, StarException> {
                                        auto result987 = EntityDamageTeam::create(damageTeam);
                                        if (!result987)
                                            return std::unexpected(std::move(result987.error()));
                                        damageTeam_.set(std::move(*result987));
                                        return {};
                                    });
    if (!result1116)
        return std::unexpected(std::move(result1116.error()));

    auto result1117 =
        callbacks.register_callback("setDamageSourceEnabled",
                                    [this](String const& name,
                                           bool enabled) -> std::expected<void, StarException> {
                                        auto result986 = damageSources_.get(name);
                                        if (!result986)
                                            return std::unexpected(std::move(result986.error()));
                                        result986->get().enabled.set(enabled);
                                        return {};
                                    });
    if (!result1117)
        return std::unexpected(std::move(result1117.error()));

    auto result1118 =
        callbacks.register_callback("setMovingCollisionEnabled",
                                    [this](String const& name,
                                           bool enabled) -> std::expected<void, StarException> {
                                        auto result985 = movingCollisions_.get(name);
                                        if (!result985)
                                            return std::unexpected(std::move(result985.error()));
                                        result985->get().enabled.set(enabled);
                                        return {};
                                    });
    if (!result1118)
        return std::unexpected(std::move(result1118.error()));

    auto result1119 =
        callbacks.register_callback("setForceRegionEnabled",
                                    [this](String const& name,
                                           bool enabled) -> std::expected<void, StarException> {
                                        auto result984 = forceRegions_.get(name);
                                        if (!result984)
                                            return std::unexpected(std::move(result984.error()));
                                        result984->get().enabled.set(enabled);
                                        return {};
                                    });
    if (!result1119)
        return std::unexpected(std::move(result1119.error()));

    auto result1120 = callbacks.register_callback("destroy", [this]() { shouldDestroy_ = true; });
    if (!result1120)
        return std::unexpected(std::move(result1120.error()));

    auto result1121 =
        callbacks.register_callback("setAnimationParameter", [this](String name, Json value) {
            scriptedAnimationParameters_.set(std::move(name), std::move(value));
        });
    if (!result1121)
        return std::unexpected(std::move(result1121.error()));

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
