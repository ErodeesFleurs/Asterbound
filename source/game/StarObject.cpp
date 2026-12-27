import star.animation_timing;
import star.output_proxy;
import star.memory;
import star.json_extra;
import star.json;
import star.json_codec;
import star.id_map;
import star.poly;
import star.list;
import star.bi_map;
import star.data_stream_extra;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.lexical_cast;
import star.logging;
import star.game_types;
import star.message_types;
import star.random;
import star.weighted_pool;
import star.interpolation;
import star.parametric_function;
import star.data_stream;
import star.audio;
import star.thread;
import star.map;
import star.set;
import star.vector;
import star.color;
import star.string;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.math_common;
import star.periodic;
import star.periodic_function;
import star.lua;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;

import star.collision_block;
import star.lua_components;
import star.lua_animation_component;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.networked_animator;
import star.object;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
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
import star.image_metadata_database;
import star.physics_entity;
import star.movement_controller;
import star.mobile_entity;
import star.game_timers;
import star.item_drop;
import star.item_descriptor;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.event_isolation;
import star.lua_game_converters;
import star.treasure;

import star.networked_animator_lua_bindings;
import star.entity_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.config_lua_bindings;
import star.particle_database;
import star.object_database;
import star.material_database;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.algorithm;
namespace Star {

struct Object::RenderEventCollection {
    enum class Stage {
        Start,
        Particles,
        Sound,
        AnimatorAudio,
        AnimatorParticles,
        ScriptedParticles,
        ScriptedAudio
    };

    using Audio = std::shared_ptr<AudioInstance>;
    struct Emission {
        Particle particle;
        std::optional<GameTimer> cooldown;
    };

    Stage stage = Stage::Start;
    std::size_t nextItem = 0;
    std::size_t emissionTimerRevision = 0;
    std::variant<std::monostate, Emission, Audio, List<Particle>, List<Audio>> pending;

    template <typename Pull>
    requires std::invocable<Pull&> && (std::same_as<std::invoke_result_t<Pull&>, List<Particle>> ||
                                       std::same_as<std::invoke_result_t<Pull&>, List<Audio>>)
    std::expected<void, StarException> submit_batch(RenderCallback& sink, Pull pull) {
        using Batch = std::invoke_result_t<Pull&>;
        if (!std::holds_alternative<Batch>(pending)) {
            auto batch = pull();
            if (batch.empty())
                return {};
            pending.emplace<Batch>(std::move(batch));
        }
        auto& batch = std::get<Batch>(pending);
        for (; nextItem < batch.size(); ++nextItem) {
            auto& item = batch[nextItem];
            if constexpr (std::same_as<Batch, List<Particle>>) {
                if (auto submitted = sink.add_particle(std::move(item)); !submitted)
                    return submitted;
            } else {
                if (auto submitted = sink.add_audio(item); !submitted)
                    return submitted;
                item.reset();
            }
        }
        pending.emplace<std::monostate>();
        nextItem = 0;
        return {};
    }
};

Object::Object(Root& rootContext)
    : Entity(rootContext),
      scriptComponent(rootContext),
      scriptedAnimator(rootContext),
      animationTimer_(0),
      currentFrame_(-1),
      broken_(false),
      unbreakable_(false),
      orientationIndex_(npos),
      animationCenterLine_(0),
      clientEntityMode_(ClientEntityMode::ClientSlaveOnly) {
    track_footprint();
    disable_self_damage_notifications();
    set_damage_emitter(false);
}

Object::Object(ConstructionKey, Root& root) : Object(root) {}

Object::~Object() = default;

std::expected<std::shared_ptr<Object>, StarException>
Object::create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
               Json const& parameters) {
    auto object = std::make_shared<Object>(ConstructionKey{}, rootContext);
    object->nativeTile = true;
    if (auto initialized = object->initialize(std::move(config), parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return object;
}

std::expected<void, StarException> Object::initialize(std::shared_ptr<ObjectConfig const> config,
                                                      Json const& parameters) {
    config_ = std::move(config);
    if (!parameters.is_null()) {
        auto objectParametersResult = parameters.as<JsonObject>();
        if (!objectParametersResult)
            return std::unexpected(std::move(objectParametersResult.error()));
        auto objectParameters = std::move(*objectParametersResult);
        parameters_.reset(std::move(objectParameters));
    }
    auto custom = ObjectDatabase::parse_custom_orientations_(root(), *config_, parameters, true);
    if (!custom)
        return std::unexpected(std::move(custom.error()));
    orientations_ = std::move(*custom);
    multiFrame_ = std::ranges::any_of(get_orientations_(), [](auto const& orientation) {
        return orientation->frames > 1 && orientation->animationCycle > 0.0f;
    });
    emission_.flicker = config_->lightFlickering;
    auto tileDamageStatus = EntityTileDamageStatus::create();
    if (!tileDamageStatus)
        return std::unexpected(std::move(tileDamageStatus.error()));
    tileDamageStatus_ = std::move(*tileDamageStatus);
    auto actionResult = config_value("interactAction", Json());
    if (!actionResult)
        return std::unexpected(std::move(actionResult.error()));
    auto action = std::move(*actionResult);
    interactive.set(!action.is_null());
    unbreakable_ = config_->unbreakable;
    if (!unbreakable_) {
        auto unbreakableConfigResult = config_value("unbreakable", false);
        if (!unbreakableConfigResult)
            return std::unexpected(std::move(unbreakableConfigResult.error()));
        auto unbreakableConfig = std::move(*unbreakableConfigResult);
        auto unbreakableResult = unbreakableConfig.as<bool>();
        if (!unbreakableResult)
            return std::unexpected(std::move(unbreakableResult.error()));
        auto unbreakable = std::move(*unbreakableResult);
        unbreakable_ = unbreakable;
    }
    direction_.set(Direction::Left);
    health_.set(config_->health);
    if (config_->animationConfig) {
        AssetReferenceScope reference(config_->animationOrigin);
        auto animatorResult =
            NetworkedAnimator::create(root(), config_->animationConfig, config_->path);
        if (!animatorResult)
            return std::unexpected(std::move(animatorResult.error()));
        auto animator = std::move(*animatorResult);
        networkedAnimator_ = std::move(animator);
    } else {
        auto animator = NetworkedAnimator::create(root());
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        networkedAnimator_ = std::move(*animator);
    }
    if (config_->damageTeam.type != TeamType::Null)
        set_team(config_->damageTeam);
    else
        set_team(EntityDamageTeam(TeamType::Environment));
    auto initializeNodes = [&](WireDirection direction, String const& positionsKey,
                               String const& configKey) -> std::expected<void, StarException> {
        auto positions = config_value(positionsKey, JsonArray());
        if (!positions)
            return std::unexpected(std::move(positions.error()));
        auto configs = config_value(configKey, JsonArray());
        if (!configs)
            return std::unexpected(std::move(configs.error()));
        auto count = positions->size();
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto& entries = nodes_(direction);
        entries.reserve(*count);
        for (std::size_t i = 0; i < *count; ++i) {
            auto position = positions->get(i);
            if (!position)
                return std::unexpected(std::move(position.error()));
            auto config = configs->get(i, JsonObject());
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto entry = Node::create(*position, *config, direction);
            if (!entry)
                return std::unexpected(std::move(entry.error()));
            entries.push_back(std::move(*entry));
        }
        return {};
    };
    if (auto input = initializeNodes(WireDirection::Input, "inputNodes", "inputNodesConfig");
        !input)
        return std::unexpected(std::move(input.error()));
    if (auto output = initializeNodes(WireDirection::Output, "outputNodes", "outputNodesConfig");
        !output)
        return std::unexpected(std::move(output.error()));
    auto offeredConfigResult = config_value("offeredQuests", JsonArray());
    if (!offeredConfigResult)
        return std::unexpected(std::move(offeredConfigResult.error()));
    auto offeredConfig = std::move(*offeredConfigResult);
    auto offeredResult = offeredConfig.as<JsonArray>();
    if (!offeredResult)
        return std::unexpected(std::move(offeredResult.error()));
    auto offered = std::move(*offeredResult);
    List<QuestArcDescriptor> quests;
    quests.reserve(offered.size());
    for (auto const& entry : offered) {
        auto questResult = QuestArcDescriptor::from_json(root(), entry);
        if (!questResult)
            return std::unexpected(std::move(questResult.error()));
        auto quest = std::move(*questResult);
        quests.push_back(std::move(quest));
    }
    offeredQuests_.set(std::move(quests));
    auto turnInConfigResult = config_value("turnInQuests", JsonArray());
    if (!turnInConfigResult)
        return std::unexpected(std::move(turnInConfigResult.error()));
    auto turnInConfig = std::move(*turnInConfigResult);
    auto turnInResult = turnInConfig.as<StringSet>();
    if (!turnInResult)
        return std::unexpected(std::move(turnInResult.error()));
    auto turnIn = std::move(*turnInResult);
    turnInQuests_.set(std::move(turnIn));
    if (offeredQuests_.get() || !turnInQuests_.get().empty())
        interactive.set(true);
    auto colorConfigResult = config_value("color", "default");
    if (!colorConfigResult)
        return std::unexpected(std::move(colorConfigResult.error()));
    auto colorConfig = std::move(*colorConfigResult);
    auto colorResult = colorConfig.as<String>();
    if (!colorResult)
        return std::unexpected(std::move(colorResult.error()));
    auto color = std::move(*colorResult);
    imageKeys_.set("color", color.take_utf8());
    auto keysConfigResult = config_value("imageKeys", JsonObject());
    if (!keysConfigResult)
        return std::unexpected(std::move(keysConfigResult.error()));
    auto keysConfig = std::move(*keysConfigResult);
    auto keysResult = keysConfig.as<JsonObject>();
    if (!keysResult)
        return std::unexpected(std::move(keysResult.error()));
    auto keys = std::move(*keysResult);
    for (auto const& pair : keys) {
        auto valueResult = pair.second.as<String>();
        if (!valueResult)
            return std::unexpected(std::move(valueResult.error()));
        auto value = std::move(*valueResult);
        imageKeys_.set(pair.first, value);
    }
    auto uniqueIdConfigResult = config_value("uniqueId");
    if (!uniqueIdConfigResult)
        return std::unexpected(std::move(uniqueIdConfigResult.error()));
    auto uniqueIdConfig = std::move(*uniqueIdConfigResult);
    auto uniqueIdResult = uniqueIdConfig.opt<String>();
    if (!uniqueIdResult)
        return std::unexpected(std::move(uniqueIdResult.error()));
    auto uniqueId = std::move(*uniqueIdResult);
    set_unique_id(std::move(uniqueId));
    auto operation2 = netGroup.add_net_element(parameters_);
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    auto operation3 = netGroup.add_net_element(uniqueIdNetState_);
    if (!operation3)
        return std::unexpected(std::move(operation3.error()));
    auto operation4 = netGroup.add_net_element(interactive);
    if (!operation4)
        return std::unexpected(std::move(operation4.error()));
    auto operation5 = netGroup.add_net_element(materialSpaces_);
    if (!operation5)
        return std::unexpected(std::move(operation5.error()));
    auto operation6 = netGroup.add_net_element(xTilePosition_);
    if (!operation6)
        return std::unexpected(std::move(operation6.error()));
    auto operation7 = netGroup.add_net_element(yTilePosition_);
    if (!operation7)
        return std::unexpected(std::move(operation7.error()));
    auto operation8 = netGroup.add_net_element(direction_);
    if (!operation8)
        return std::unexpected(std::move(operation8.error()));
    auto operation9 = netGroup.add_net_element(health_);
    if (!operation9)
        return std::unexpected(std::move(operation9.error()));
    auto operation10 = netGroup.add_net_element(orientationIndexNetState_);
    if (!operation10)
        return std::unexpected(std::move(operation10.error()));
    auto operation11 = netGroup.add_net_element(netImageKeys_);
    if (!operation11)
        return std::unexpected(std::move(operation11.error()));
    auto operation12 = netGroup.add_net_element(soundEffectEnabled_);
    if (!operation12)
        return std::unexpected(std::move(operation12.error()));
    auto operation13 = netGroup.add_net_element(lightSourceColor_);
    if (!operation13)
        return std::unexpected(std::move(operation13.error()));
    auto operation14 = netGroup.add_net_element(newChatMessageEvent_);
    if (!operation14)
        return std::unexpected(std::move(operation14.error()));
    auto operation15 = netGroup.add_net_element(chatMessage_);
    if (!operation15)
        return std::unexpected(std::move(operation15.error()));
    auto operation16 = netGroup.add_net_element(chatPortrait_);
    if (!operation16)
        return std::unexpected(std::move(operation16.error()));
    auto operation17 = netGroup.add_net_element(chatConfig_);
    if (!operation17)
        return std::unexpected(std::move(operation17.error()));
    for (auto& node : inputNodes_) {
        auto operation18 = netGroup.add_net_element(node.connections);
        if (!operation18)
            return std::unexpected(std::move(operation18.error()));
        auto operation19 = netGroup.add_net_element(node.state);
        if (!operation19)
            return std::unexpected(std::move(operation19.error()));
    }
    for (auto& node : outputNodes_) {
        auto operation20 = netGroup.add_net_element(node.connections);
        if (!operation20)
            return std::unexpected(std::move(operation20.error()));
        auto operation21 = netGroup.add_net_element(node.state);
        if (!operation21)
            return std::unexpected(std::move(operation21.error()));
    }
    auto operation22 = netGroup.add_net_element(offeredQuests_);
    if (!operation22)
        return std::unexpected(std::move(operation22.error()));
    auto operation23 = netGroup.add_net_element(turnInQuests_);
    if (!operation23)
        return std::unexpected(std::move(operation23.error()));
    auto operation24 = netGroup.add_net_element(damageSources_);
    if (!operation24)
        return std::unexpected(std::move(operation24.error()));
    // Scripted animation parameters deliberately do not interpolate.
    auto operation25 = netGroup.add_net_element(scriptedAnimationParameters_, false);
    if (!operation25)
        return std::unexpected(std::move(operation25.error()));
    auto operation26 = netGroup.add_net_element(*tileDamageStatus_);
    if (!operation26)
        return std::unexpected(std::move(operation26.error()));
    auto operation27 = netGroup.add_net_element(*networkedAnimator_);
    if (!operation27)
        return std::unexpected(std::move(operation27.error()));
    netGroup.set_needs_load_callback([this](bool initial) { return get_net_states(initial); });
    netGroup.set_needs_store_callback([this]() { return set_net_states(); });
    auto modeConfigResult = config_value("clientEntityMode", "ClientSlaveOnly");
    if (!modeConfigResult)
        return std::unexpected(std::move(modeConfigResult.error()));
    auto modeName = modeConfigResult->string_ref();
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    auto mode = enum_value<CLIENT_ENTITY_MODE_NAMES>(modeName->get());
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    clientEntityMode_ = *mode;
    return {};
}

std::expected<Json, StarException> Object::disk_store() const {
    auto storedResult = write_stored_data();
    if (!storedResult)
        return std::unexpected(std::move(storedResult.error()));
    auto stored = std::move(*storedResult);
    return stored.set_all({{"name", config_->name}, {"parameters", parameters_.base_map()}});
}

std::expected<ByteArray, StarException> Object::net_store(NetCompatibilityRules rules) {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);
    auto operation28 = ds.write(config_->name);
    if (!operation28)
        return std::unexpected(std::move(operation28.error()));
    auto operation29 = ds.write<Json>(parameters_.base_map());
    if (!operation29)
        return std::unexpected(std::move(operation29.error()));
    return ds.take_data();
}

EntityType Object::entity_type() const {
    return EntityType::Object;
}

std::string_view Object::trace_name() const noexcept {
    return config_->name.utf8();
}

void Object::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = config_->name.utf8();
    add_entity_asset(detail, config_->origin);
    auto tile = tile_position();
    detail.fields.emplace_back("Tile", std::format("({}, {})", tile[0], tile[1]));
    if (orientationIndex_ != npos)
        detail.fields.emplace_back("Orientation", std::to_string(orientationIndex_));
    detail.fields.emplace_back("Facing", direction() == Direction::Left ? "left" : "right");
}

ClientEntityMode Object::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<void, StarException> Object::init(World& world, EntityId entityId, EntityMode mode) {
    auto operation1 = Entity::init(world, entityId, mode);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto initialized = [&]() -> std::expected<void, StarException> {
        if (orientationIndex_ == npos) {
            auto operation2 = update_orientation();
            if (!operation2)
                return std::unexpected(std::move(operation2.error()));
        } else if (auto orientation = current_orientation()) {
            if (orientation->directionAffinity)
                direction_.set(*orientation->directionAffinity);
            set_material_spaces_(orientation->materialSpaces);
        }
        orientationDrawablesCache_.reset();
        // Preserve the legacy color/directive split, including its byte offsets.
        auto colorConfigResult = config_value("color", "default");
        if (!colorConfigResult)
            return std::unexpected(std::move(colorConfigResult.error()));
        auto colorConfig = std::move(*colorConfigResult);
        auto colorResult = colorConfig.as<String>();
        if (!colorResult)
            return std::unexpected(std::move(colorResult.error()));
        auto color = std::move(*colorResult);
        auto colorName = color.take_utf8();
        auto colorEnd = colorName.find('?');
        if (colorEnd != npos) {
            std::size_t suffixBegin = colorName.rfind('?');
            String colorDirectives;
            std::string colorSuffix = suffixBegin == npos ? "" : colorName.substr(suffixBegin);
            if (colorSuffix.empty() && colorSuffix.rfind("?replace", 0) != 0)
                colorDirectives = colorName.substr(colorEnd);
            else
                colorDirectives = colorName.substr(colorEnd, suffixBegin - colorEnd);
            colorSuffix_ = std::move(colorSuffix);
            colorDirectives_ = std::move(colorDirectives);
        } else {
            colorDirectives_ = "";
            colorSuffix_ = "";
        }
        directives_ = "";
        auto directivesResult = config_value("");
        if (!directivesResult)
            return std::unexpected(std::move(directivesResult.error()));
        auto directives = std::move(*directivesResult);
        if (directives.is_type(Json::Type::String)) {
            auto directiveStringResult = directives.as<String>();
            if (!directiveStringResult)
                return std::unexpected(std::move(directiveStringResult.error()));
            auto directiveString = std::move(*directiveStringResult);
            directives_ = Directives(std::move(directiveString));
        }
        if (is_master()) {
            set_image_key("color", colorName);
            auto keysConfigResult = config_value("imageKeys", JsonObject());
            if (!keysConfigResult)
                return std::unexpected(std::move(keysConfigResult.error()));
            auto keysConfig = std::move(*keysConfigResult);
            auto keysResult = keysConfig.as<JsonObject>();
            if (!keysResult)
                return std::unexpected(std::move(keysResult.error()));
            auto keys = std::move(*keysResult);
            for (auto const& pair : keys) {
                auto valueResult = pair.second.as<String>();
                if (!valueResult)
                    return std::unexpected(std::move(valueResult.error()));
                auto value = std::move(*valueResult);
                set_image_key(pair.first, value);
            }
            if (auto light = config_->lightColors.find_ref(colorName)) {
                lightSourceColor_.set(light->get());
            } else {
                lightSourceColor_.set(Color::PALETTE_CLEAR);
            }
            soundEffectEnabled_.set(true);
            liquidCheckTimer_ = GameTimer(config_->liquidCheckInterval);
            liquidCheckTimer_.set_done();
            auto keepAliveConfigResult = config_value("keepAlive", false);
            if (!keepAliveConfigResult)
                return std::unexpected(std::move(keepAliveConfigResult.error()));
            auto keepAliveConfig = std::move(*keepAliveConfigResult);
            auto keepAliveResult = keepAliveConfig.as<bool>();
            if (!keepAliveResult)
                return std::unexpected(std::move(keepAliveResult.error()));
            auto keepAlive = std::move(*keepAliveResult);
            set_keep_alive(keepAlive);
            auto scriptsConfigResult = config_value("scripts", JsonArray());
            if (!scriptsConfigResult)
                return std::unexpected(std::move(scriptsConfigResult.error()));
            auto scriptsConfig = std::move(*scriptsConfigResult);
            if (scriptsConfig.is_type(Json::Type::Array)) {
                auto scriptsResult = scriptsConfig.as<StringList>();
                if (!scriptsResult)
                    return std::unexpected(std::move(scriptsResult.error()));
                auto scripts = std::move(*scriptsResult);
                std::ranges::for_each(scripts, [&](String& script) {
                    script = AssetPath::relative_to(config_->path, script);
                });
                auto operation3 = scriptComponent.set_scripts(std::move(scripts));
                if (!operation3)
                    return std::unexpected(std::move(operation3.error()));
            } else {
                auto operation4 = scriptComponent.set_scripts(config_->scripts);
                if (!operation4)
                    return std::unexpected(std::move(operation4.error()));
            }
            auto deltaConfigResult = config_value("scriptDelta", 5);
            if (!deltaConfigResult)
                return std::unexpected(std::move(deltaConfigResult.error()));
            auto deltaConfig = std::move(*deltaConfigResult);
            auto deltaResult = deltaConfig.as<std::int64_t>();
            if (!deltaResult)
                return std::unexpected(std::move(deltaResult.error()));
            auto delta = std::move(*deltaResult);
            scriptComponent.set_update_delta(delta);
            auto deferred = scriptComponent.defer_empty(world);
            if (!deferred)
                return std::unexpected(std::move(deferred.error()));
            if (!*deferred) {
                if (auto started = init_master_script_(world); !started)
                    return started;
            }
        }
        if (world.is_client()) {
            auto operation10 = scriptedAnimator.set_scripts(config_->animationScripts);
            if (!operation10)
                return std::unexpected(std::move(operation10.error()));
            auto animationCallbacksResult = lua_bindings::
                make_scripted_animator_callbacks(*networkedAnimator_,
                                                 [this](String const& name, Json const& def)
                                                     -> std::expected<Json, StarException> {
                                                     return scriptedAnimationParameters_.value(name,
                                                                                               def);
                                                 });
            if (!animationCallbacksResult)
                return std::unexpected(std::move(animationCallbacksResult.error()));
            auto animationCallbacks = std::move(*animationCallbacksResult);
            auto operation11 =
                scriptedAnimator.add_callbacks("animationConfig", std::move(animationCallbacks));
            if (!operation11)
                return std::unexpected(std::move(operation11.error()));
            auto objectAnimatorCallbacksResult = make_animator_object_callbacks_();
            if (!objectAnimatorCallbacksResult)
                return std::unexpected(std::move(objectAnimatorCallbacksResult.error()));
            auto objectAnimatorCallbacks = std::move(*objectAnimatorCallbacksResult);
            auto operation12 = scriptedAnimator.add_callbacks("objectAnimator",
                                                              std::move(objectAnimatorCallbacks));
            if (!operation12)
                return std::unexpected(std::move(operation12.error()));
            auto configCallbacksResult = lua_bindings::make_config_callbacks(
                [this](String const& name, Json const& def) { return config_value(name, def); });
            if (!configCallbacksResult)
                return std::unexpected(std::move(configCallbacksResult.error()));
            auto configCallbacks = std::move(*configCallbacksResult);
            auto operation13 = scriptedAnimator.add_callbacks("config", std::move(configCallbacks));
            if (!operation13)
                return std::unexpected(std::move(operation13.error()));
            auto entityCallbacksResult = lua_bindings::make_entity_callbacks(*this);
            if (!entityCallbacksResult)
                return std::unexpected(std::move(entityCallbacksResult.error()));
            auto entityCallbacks = std::move(*entityCallbacksResult);
            auto operation14 = scriptedAnimator.add_callbacks("entity", std::move(entityCallbacks));
            if (!operation14)
                return std::unexpected(std::move(operation14.error()));
            auto operation15 = recover_lua_script_error(scriptedAnimator.init(world, *this));
            if (!operation15)
                return std::unexpected(std::move(operation15.error()));
        }
        xTilePosition_.set(world.geometry().xwrap(static_cast<int>(xTilePosition_.get())));
        auto partsConfigResult = config_value("animationParts", JsonObject());
        if (!partsConfigResult)
            return std::unexpected(std::move(partsConfigResult.error()));
        auto partsConfig = std::move(*partsConfigResult);
        auto partsResult = partsConfig.as<JsonObject>();
        if (!partsResult)
            return std::unexpected(std::move(partsResult.error()));
        auto parts = std::move(*partsResult);
        for (auto const& pair : parts) {
            auto imageResult = pair.second.as<String>();
            if (!imageResult)
                return std::unexpected(std::move(imageResult.error()));
            auto image = std::move(*imageResult);
            networkedAnimator_->set_part_tag(pair.first, "partImage", image);
        }
        auto animationPositionConfigResult = config_value("animationPosition", JsonArray{0, 0});
        if (!animationPositionConfigResult)
            return std::unexpected(std::move(animationPositionConfigResult.error()));
        auto animationPositionConfig = std::move(*animationPositionConfigResult);
        auto animationPositionResult = animationPositionConfig.as<Vec2F>();
        if (!animationPositionResult)
            return std::unexpected(std::move(animationPositionResult.error()));
        auto animationPosition = std::move(*animationPositionResult);
        animationPosition_ = animationPosition / TILE_PIXELS;
        networkedAnimator_->set_flipped(false);
        auto imageMetadataResult = root().content().get<ImageMetadataDatabase>();
        if (!imageMetadataResult)
            return std::unexpected(std::move(imageMetadataResult.error()));
        auto imageMetadata = std::move(*imageMetadataResult);
        auto drawablesResult = networkedAnimator_->drawables();
        if (!drawablesResult)
            return std::unexpected(std::move(drawablesResult.error()));
        auto drawables = std::move(*drawablesResult);
        auto boundsResult = Drawable::bound_box_all(*imageMetadata, drawables, false);
        if (!boundsResult)
            return std::unexpected(std::move(boundsResult.error()));
        auto bounds = std::move(*boundsResult);
        auto centerConfigResult = config_value("animationCenterLine", bounds.center()[0]);
        if (!centerConfigResult)
            return std::unexpected(std::move(centerConfigResult.error()));
        auto centerConfig = std::move(*centerConfigResult);
        auto centerResult = centerConfig.as<float>();
        if (!centerResult)
            return std::unexpected(std::move(centerResult.error()));
        auto center = std::move(*centerResult);
        animationCenterLine_ = center;
        networkedAnimator_->set_flipped(direction() == Direction::Left, animationCenterLine_);
        // Do not animate initial state transitions unless explicitly requested.
        auto finishResult = config_value("forceFinishAnimationsInInit", true);
        if (!finishResult)
            return std::unexpected(std::move(finishResult.error()));
        auto finish = std::move(*finishResult);
        if (finish != false) {
            auto operation16 = networkedAnimator_->finish_animations();
            if (!operation16)
                return std::unexpected(std::move(operation16.error()));
        }
        return {};
    }();
    if (!initialized) {
        auto cleaned = uninit();
        if (!cleaned)
            return std::unexpected(initialized.error().with_context(
                Star::format("Object initialization cleanup failed: {}",
                             Star::output_exception(cleaned.error(), false))));
        return std::unexpected(std::move(initialized.error()));
    }
    return {};
}

std::expected<void, StarException> Object::init_master_script_(World& world) {
    auto object = make_object_callbacks_();
    if (!object)
        return std::unexpected(std::move(object.error()));
    auto config = lua_bindings::make_config_callbacks(
        [this](String const& name, Json const& def) { return config_value(name, def); });
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entity = lua_bindings::make_entity_callbacks(*this);
    if (!entity)
        return std::unexpected(std::move(entity.error()));
    auto animator = lua_bindings::make_networked_animator_callbacks(*networkedAnimator_);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    if (auto added = scriptComponent.add_callbacks("object", std::move(*object)); !added)
        return added;
    if (auto added = scriptComponent.add_callbacks("config", std::move(*config)); !added)
        return added;
    if (auto added = scriptComponent.add_callbacks("entity", std::move(*entity)); !added)
        return added;
    if (auto added = scriptComponent.add_callbacks("animator", std::move(*animator)); !added)
        return added;
    return recover_lua_script_error(scriptComponent.init(world, *this));
}

std::expected<void, StarException> Object::wake_master_script_() {
    if (!scriptComponent.deferred())
        return {};
    if (root().content().validating())
        return std::unexpected(
            LuaComponentException("Cannot enter a live Lua session during content validation"));
    auto current = world();
    if (!current)
        return std::unexpected(std::move(current.error()));
    return init_master_script_(current->get());
}

std::expected<void, StarException> Object::uninit() {
    std::optional<StarException> error;
    auto remember = [&](auto result) {
        if (!result && !error)
            error = std::move(result.error());
    };
    if (is_master()) {
        remember(recover_lua_script_error(scriptComponent.uninit()));
        remember(scriptComponent.remove_callbacks("object"));
        remember(scriptComponent.remove_callbacks("config"));
        remember(scriptComponent.remove_callbacks("entity"));
        remember(scriptComponent.remove_callbacks("animator"));
    }
    if (auto attachedWorld = maybe_world(); attachedWorld && attachedWorld->get().is_client()) {
        remember(recover_lua_script_error(scriptedAnimator.uninit()));
        remember(scriptedAnimator.remove_callbacks("animationConfig"));
        remember(scriptedAnimator.remove_callbacks("objectAnimator"));
        remember(scriptedAnimator.remove_callbacks("config"));
        remember(scriptedAnimator.remove_callbacks("entity"));
    }
    if (emission_.loop)
        emission_.loop->stop();
    emission_.loopFailed = false;
    renderEventCollection_.reset();
    remember(Entity::uninit());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<List<LightSource>, StarException> Object::light_sources() const {
    auto lights = networkedAnimator_->light_sources(position() + animationPosition_);
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    append_configured_light_source_(*lights);
    return lights;
}

void Object::append_configured_light_source_(List<LightSource>& lights) const {
    auto orientation = current_orientation();
    if (!lightSourceColor_.get().is_clear() && orientation) {
        Color color = lightSourceColor_.get();
        if (emission_.flicker)
            color.set_value(
                std::clamp(color.value() * emission_.flicker->value(SinWeightOperator<float>()),
                           0.0f, 1.0f));

        lights.push_back(
            LightSource{.position = position() + center_of_tile(orientation->lightPosition),
                        .color = color.to_rgb_f(),
                        .type = config_->lightType,
                        .pointBeam = config_->pointBeam,
                        .beamAngle = orientation->beamAngle,
                        .beamAmbience = config_->beamAmbience});
    }
}

Vec2F Object::position() const {
    return Vec2F(xTilePosition_.get(), yTilePosition_.get());
}

RectF Object::meta_bound_box() const {
    if (auto orientation = current_orientation()) {
        // default metaboundbox extends the bounding box of the orientation's
        // spaces by one block
        return orientation->metaBoundBox.value_or(
            RectF(Vec2F(orientation->boundBox.min()) - Vec2F(1, 1),
                  Vec2F(orientation->boundBox.max()) + Vec2F(2, 2)));
    } else {
        return RectF(-1, -1, 1, 1);
    }
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Object::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Object::read_net_state(ByteArray const& data,
                                                          float interpolationTime,
                                                          NetCompatibilityRules rules) {
    auto result = netGroup.read_net_state(data, interpolationTime, rules);
    if (!result || damageSources_.pull_updated())
        refresh_damage_emitter_();
    // Even a rejected full read can leave a partially decoded material list.
    if (!result || materialSpaces_.pull_updated() || xTilePosition_.pull_updated() ||
        yTilePosition_.pull_updated())
        footprint_changed();
    return result;
}

Vec2I Object::tile_position() const {
    return Vec2I(xTilePosition_.get(), yTilePosition_.get());
}

std::expected<void, StarException> Object::set_tile_position(Vec2I const& pos) {
    if (xTilePosition_.get() != pos[0] || yTilePosition_.get() != pos[1]) {
        xTilePosition_.set(pos[0]);
        yTilePosition_.set(pos[1]);
        footprint_changed();
        if (in_world())
            return update_orientation();
    }
    return {};
}

Direction Object::direction() const {
    return direction_.get();
}

void Object::set_direction(Direction direction) {
    direction_.set(direction);
}

std::expected<void, StarException> Object::update_orientation() {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto& attachedWorld = currentWorld->get();
    auto index =
        ObjectConfig::find_valid_orientation(get_orientations_(), attachedWorld,
                                             attachedWorld.geometry().xwrap(tile_position()),
                                             direction_.get());
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (auto changed = set_orientation_index(*index); !changed)
        return std::unexpected(std::move(changed.error()));
    if (auto orientation = current_orientation()) {
        if (orientation->directionAffinity)
            direction_.set(*orientation->directionAffinity);
        set_material_spaces_(orientation->materialSpaces);
    } else {
        set_material_spaces_({});
    }
    reset_emission_timers_();
    return {};
}

List<Vec2I> Object::anchor_positions() const {
    if (auto orientation = current_orientation()) {
        List<Vec2I> positions;
        for (auto anchor : orientation->anchors)
            positions.push_back(anchor.position + tile_position());
        return positions;
    } else {
        return {};
    }
}

List<Vec2I> Object::spaces() const {
    if (auto orientation = current_orientation())
        return orientation->spaces;
    else
        return {};
}

void Object::set_material_spaces_(List<MaterialSpace> const& spaces) {
    materialSpaces_.set(spaces);
    if (materialSpaces_.pull_updated())
        footprint_changed();
}

List<MaterialSpace> Object::material_spaces() const {
    return materialSpaces_.get();
}

List<Vec2I> Object::roots() const {
    if (config_->rooting) {
        if (auto orientation = current_orientation()) {
            List<Vec2I> res;
            for (auto anchor : orientation->anchors)
                res.push_back(anchor.position);
            return res;
        }
    }
    return {};
}

namespace {

#pragma float_control(precise, on, push)
int object_animation_frame(float timer, ObjectOrientation const& orientation) {
    int last = orientation.frames - 1;
    // A non-positive cycle holds the first frame; the authored static orientations use it.
    if (orientation.animationCycle <= 0.0f || !(timer > 0.0f) || last == 0)
        return 0;
    if (timer >= orientation.animationCycle)
        return last;
    auto frame = timer / orientation.animationCycle * orientation.frames;
    return static_cast<int>(animation_frame_index(frame, orientation.frames));
}

float advance_object_animation(float timer, float elapsed, float cycle) {
    if (cycle <= 0.0f)
        return 0.0f;
    float next = timer + elapsed;
    if (next >= 0.0f && next < cycle)
        return next;
    if (!is_finite(next))
        return static_cast<float>(std::fmod(static_cast<double>(timer) + elapsed, cycle));
    return std::fmod(next, cycle);
}
#pragma float_control(pop)

}  // namespace

void Object::ObjectEmission::advance(float dt) {
    if (flicker)
        flicker->update(dt);
    if (!cooling)
        return;
    cooling = false;
    for (auto& timer : timers)
        if (timer && !timer->ready())
            cooling |= !timer->tick(dt);
}

bool Object::native_tile_ready_() const {
    return nativeTile && !config_->animationConfig && scriptComponent.scripts().empty();
}

std::expected<void, StarException> Object::tick_master_(float dt, bool native) {
    if (tileDamageStatus_->damaged())
        tileDamageStatus_->recover(config_->tileDamageParameters, dt);
    if ((config_->minimumLiquidLevel || config_->maximumLiquidLevel) &&
        liquidCheckTimer_.wrap_tick(root().timing().time_step())) {
        if (auto checked = check_liquid_broken_(); !checked)
            return checked;
    }
    if (frameClockActive_) {
        auto orientation = current_orientation();
        int frame = object_animation_frame(animationTimer_, *orientation);
        if (currentFrame_ != frame) {
            currentFrame_ = frame;
            set_image_key("frame", Star::to_string(frame));
        }
        // Sample before advancing. A single-frame orientation only needs a
        // running phase if another orientation can ever consume it.
        animationTimer_ =
            advance_object_animation(animationTimer_, dt, orientation->animationCycle);
        frameClockActive_ = multiFrame_ && orientation->animationCycle > 0.0f;
    }
    if (!native) {
        if (auto animated = networkedAnimator_->update(dt, std::nullopt); !animated)
            return animated;
    }
    networkedAnimator_->set_flipped(direction() == Direction::Left, animationCenterLine_);
    // A later eval can install an update hook even on an initially empty object.
    auto script = recover_lua_script_error(scriptComponent.update(scriptComponent.update_dt(dt)));
    if (!script)
        return std::unexpected(std::move(script.error()));
    if (emission_.flicker || emission_.cooling)
        emission_.advance(dt);
    return {};
}

std::expected<void, StarException> Object::update(float dt, std::uint64_t) {
    if (!in_world())
        return {};
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    if (is_master()) {
        if (auto result = tick_master_(dt, false); !result)
            return result;
    } else {
        auto operation4 = networkedAnimator_->update(dt, std::ref(networkedAnimatorDynamicTarget_));
        if (!operation4)
            return std::unexpected(std::move(operation4.error()));
        networkedAnimatorDynamicTarget_.update_position(position() + animationPosition_);
        emission_.advance(dt);
    }
    if (currentWorld.is_client()) {
        auto operation5 = recover_lua_script_error(scriptedAnimator.update());
        if (!operation5)
            return std::unexpected(std::move(operation5.error()));
    }
    return {};
}

std::expected<void, StarException> Object::collect_render_events(RenderCallback& renderCallback) {
    // The successful path needs no persistent allocation. On failure keep the
    // exact rejected item and resume the first unconfirmed stage next time.
    RenderEventCollection fresh;
    auto& events = renderEventCollection_ ? *renderEventCollection_ : fresh;
    using Stage = RenderEventCollection::Stage;
    auto collect = [&]() -> std::expected<void, StarException> {
        switch (events.stage) {
            case Stage::Start:
                {
                    for (auto const& [name, value] : imageKeys_)
                        networkedAnimator_->set_global_tag(name, value);
                    auto shake = compute_damage_shake_();
                    if (!shake)
                        return std::unexpected(std::move(shake.error()));
                    presentationDamageShake_ = *shake;
                    events.stage = Stage::Particles;
                    [[fallthrough]];
                }
            case Stage::Particles:
                if (auto submitted = collect_particles_(renderCallback, events); !submitted)
                    return submitted;
                events.stage = Stage::Sound;
                [[fallthrough]];
            case Stage::Sound:
                if (auto submitted = collect_sounds_(renderCallback, events); !submitted)
                    return submitted;
                events.stage = Stage::AnimatorAudio;
                [[fallthrough]];
            case Stage::AnimatorAudio:
                if (auto submitted = events.submit_batch(renderCallback,
                                                         [&] {
                                                             return networkedAnimatorDynamicTarget_
                                                                 .pull_new_audios();
                                                         });
                    !submitted)
                    return submitted;
                events.stage = Stage::AnimatorParticles;
                [[fallthrough]];
            case Stage::AnimatorParticles:
                if (auto submitted = events.submit_batch(renderCallback,
                                                         [&] {
                                                             return networkedAnimatorDynamicTarget_
                                                                 .pull_new_particles();
                                                         });
                    !submitted)
                    return submitted;
                events.stage = Stage::ScriptedParticles;
                [[fallthrough]];
            case Stage::ScriptedParticles:
                if (auto submitted =
                        events.submit_batch(renderCallback,
                                            [&] { return scriptedAnimator.pull_new_particles(); });
                    !submitted)
                    return submitted;
                events.stage = Stage::ScriptedAudio;
                [[fallthrough]];
            case Stage::ScriptedAudio:
                return events.submit_batch(renderCallback,
                                           [&] { return scriptedAnimator.pull_new_audios(); });
        }
        std::unreachable();
    };
    auto result = collect();
    if (result)
        renderEventCollection_.reset();
    else if (!renderEventCollection_ && fresh.stage != Stage::Start)
        renderEventCollection_ = std::make_unique<RenderEventCollection>(std::move(fresh));
    return result;
}

std::expected<void, StarException> Object::render(RenderCallback& renderCallback) {
    AssetRenderScope rendering(entity_render_context(*this, render_layer_()));
    auto markLightSourceSprite = [&](Drawable& drawable) {
        if (drawable.fullbright || !drawable.is_image())
            return;
        auto const& color = lightSourceColor_.get();
        if (!color.is_clear() && color.value() > 0.0f && current_orientation())
            drawable.spriteEmission = Drawable::SpriteEmission::LightSource;
    };
    if (!networkedAnimator_->const_parts().empty()) {
        auto sample = networkedAnimator_->sample(renderCallback.presentation().interpolation());
        auto shakeResult = damage_shake_();
        if (!shakeResult)
            return std::unexpected(std::move(shakeResult.error()));
        auto shake = std::move(*shakeResult);
        auto drawablesResult = sample.drawables(position() + animationPosition_ + shake);
        if (!drawablesResult)
            return std::unexpected(std::move(drawablesResult.error()));
        auto drawables = std::move(*drawablesResult);
        // For multipart sprites, only the authored fullbright parts are sources.
        if (drawables.size() == 1)
            markLightSourceSprite(drawables.front());
        auto operation5 = renderCallback.add_drawables(std::move(drawables), render_layer_());
        if (!operation5)
            return std::unexpected(std::move(operation5.error()));
    } else if (orientationIndex_ != npos) {
        auto layers = orientation_layers_(orientationIndex_);
        if (!layers)
            return std::unexpected(std::move(layers.error()));
        auto shake = damage_shake_();
        if (!shake)
            return std::unexpected(std::move(shake.error()));
        auto const localOffset = get_orientations_()[orientationIndex_]->imagePosition + *shake;
        auto const worldPosition = position();
        auto const layer = render_layer_();
        // Keep the current layers alive even if a sink invalidates the cache.
        bool singleSprite = (*layers)->size() == 1;
        for (auto drawable : **layers) {
            drawable.translate(localOffset);
            if (worldPosition != Vec2F())
                drawable.translate(worldPosition);
            if (singleSprite)
                markLightSourceSprite(drawable);
            if (auto added = renderCallback.add_drawable(std::move(drawable), layer); !added)
                return std::unexpected(std::move(added.error()));
        }
    }
    auto const& drawables = scriptedAnimator.drawables();
    for (auto const& pair : drawables) {
        auto operation7 =
            renderCallback.add_drawable(pair.first, pair.second.value_or(render_layer_()));
        if (!operation7)
            return std::unexpected(std::move(operation7.error()));
    }
    return {};
}

std::expected<void, StarException> Object::render_light_sources(RenderCallback& renderCallback) {
    List<LightSource> lights;
    if (config_->animationConfig) {
        auto sample = networkedAnimator_->sample(renderCallback.presentation().interpolation());
        if (auto appended = sample.append_light_sources(lights, position() + animationPosition_);
            !appended)
            return std::unexpected(std::move(appended.error()));
    }
    append_configured_light_source_(lights);
    if (auto added = renderCallback.add_light_sources(lights); !added)
        return std::unexpected(std::move(added.error()));
    return renderCallback.add_light_sources(scriptedAnimator.light_sources());
}

std::expected<bool, StarException> Object::damage_tiles(List<Vec2I> const&, Vec2F const&,
                                                        TileDamage const& tileDamage) {
    if (unbreakable_)
        return false;
    tileDamageStatus_->damage(config_->tileDamageParameters, tileDamage);
    if (tileDamageStatus_->dead())
        broken_ = true;
    return broken_;
}

std::expected<bool, StarException> Object::can_be_damaged() const {
    return !unbreakable_;
}

std::expected<bool, StarException> Object::check_broken() {
    if (!broken_ && !unbreakable_) {
        if (auto orientation = current_orientation()) {
            auto currentWorldResult = world();
            if (!currentWorldResult)
                return std::unexpected(std::move(currentWorldResult.error()));
            auto& currentWorld = currentWorldResult->get();
            auto validResult = orientation->anchors_valid(currentWorld, tile_position());
            if (!validResult)
                return std::unexpected(std::move(validResult.error()));
            auto valid = std::move(*validResult);
            if (!valid)
                broken_ = true;
        } else {
            broken_ = true;
        }
    }
    return broken_;
}

std::expected<bool, StarException> Object::should_destroy() const {
    return broken_ || (health_.get() <= 0);
}

std::expected<void, StarException>
Object::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    bool doSmash = health_.get() <= 0;
    if (!doSmash) {
        auto smashConfigResult = config_value("smashOnBreak", config_->smashOnBreak);
        if (!smashConfigResult)
            return std::unexpected(std::move(smashConfigResult.error()));
        auto smashConfig = std::move(*smashConfigResult);
        auto smashResult = smashConfig.as<bool>();
        if (!smashResult)
            return std::unexpected(std::move(smashResult.error()));
        auto smash = std::move(*smashResult);
        doSmash = smash;
    }
    if (is_master()) {
        auto operation1 =
            recover_lua_script_error(scriptComponent.invoke("die", health_.get() <= 0));
        if (!operation1)
            return std::unexpected(std::move(operation1.error()));
        auto dropped = [&]() -> std::expected<void, StarException> {
            auto currentWorldResult = world();
            if (!currentWorldResult)
                return std::unexpected(std::move(currentWorldResult.error()));
            auto& currentWorld = currentWorldResult->get();
            auto dropItem = [&]<class Drop>(Drop const& item) -> std::expected<void, StarException>
            requires(std::same_as<Drop, ItemDescriptor> ||
                     std::same_as<Drop, std::shared_ptr<Item>>)
            {
                auto dropResult = ItemDrop::create_randomized_drop(root(), item, position());
                if (!dropResult)
                    return std::unexpected(std::move(dropResult.error()));
                auto drop = std::move(*dropResult);
                auto operation2 = currentWorld.add_entity(std::move(drop));
                if (!operation2)
                    return std::unexpected(std::move(operation2.error()));
                return {};
            };
            auto dropItems = [&](auto const& items) -> std::expected<void, StarException> {
                for (auto const& item : items) {
                    if (auto result = dropItem(item); !result)
                        return result;
                }
                return {};
            };
            auto poolConfig = config_value(doSmash ? "smashDropPool" : "breakDropPool", "");
            if (!poolConfig)
                return std::unexpected(std::move(poolConfig.error()));
            auto pool = poolConfig->string_ref();
            if (!pool)
                return std::unexpected(std::move(pool.error()));
            if (!pool->get().empty()) {
                auto treasure = root().content().get<TreasureDatabase>();
                if (!treasure)
                    return std::unexpected(std::move(treasure.error()));
                auto level = currentWorld.threat_level();
                if (!level)
                    return std::unexpected(std::move(level.error()));
                auto items = (*treasure)->create_treasure(pool->get(), *level);
                if (!items)
                    return std::unexpected(std::move(items.error()));
                return dropItems(*items);
            }
            auto const& dropOptions =
                doSmash ? config_->smashDropOptions : config_->breakDropOptions;
            if (!dropOptions.empty()) {
                auto options = root().random().sample_ref(dropOptions);
                if (!options)
                    return std::unexpected(std::move(options.error()));
                return dropItems(options->get());
            }
            if (!doSmash && config_->hasObjectItem) {
                auto itemResult = ItemDescriptor::create(config_->name, 1);
                if (!itemResult)
                    return std::unexpected(std::move(itemResult.error()));
                auto item = std::move(*itemResult);
                auto retainConfigResult = config_value("retainObjectParametersInItem",
                                                       config_->retainObjectParametersInItem);
                if (!retainConfigResult)
                    return std::unexpected(std::move(retainConfigResult.error()));
                auto retainConfig = std::move(*retainConfigResult);
                auto retainResult = retainConfig.opt<bool>();
                if (!retainResult)
                    return std::unexpected(std::move(retainResult.error()));
                auto retain = std::move(*retainResult);
                if (retain.value_or(false)) {
                    auto parameters = parameters_.base_map();
                    parameters.remove("owner");
                    auto storageResult = scriptComponent.get_script_storage();
                    if (!storageResult)
                        return std::unexpected(std::move(storageResult.error()));
                    auto storage = std::move(*storageResult);
                    parameters["scriptStorage"] = std::move(storage);
                    auto retained = item.apply_parameters(parameters);
                    if (!retained)
                        return std::unexpected(std::move(retained.error()));
                    item = std::move(*retained);
                }
                return dropItem(item);
            }
            return {};
        }();
        if (!dropped) {
            auto operation8 =
                root()
                    .logger()
                    .warn_exception(Star::format("Failed to create treasure for object '{}'",
                                                 config_->name),
                                    ExceptionDiagnostic(dropped.error()));
            if (!operation8)
                return std::unexpected(std::move(operation8.error()));
        }
    }
    if (renderCallback && doSmash && !config_->smashSoundOptions.empty()) {
        auto assetsResult = root().assets();
        if (!assetsResult)
            return std::unexpected(std::move(assetsResult.error()));
        auto assets = std::move(*assetsResult);
        auto soundResult = root().random().sample_ref(config_->smashSoundOptions);
        if (!soundResult)
            return std::unexpected(std::move(soundResult.error()));
        auto const& sound = soundResult->get();
        auto instance = [&] {
            AssetReferenceScope reference(config_->origin);
            return assets->audio(sound).and_then(
                [](auto const& sample) { return AudioInstance::create(*sample); });
        }();
        if (!instance) {
            if (auto recovered = recover_event_error(root().logger(), "Skipping object smash sound",
                                                     std::move(instance.error()));
                !recovered)
                return recovered;
        } else {
            (*instance)->translate(position());
            if (auto submitted = renderCallback->get().add_audio(std::move(*instance)); !submitted)
                return submitted;
        }
    }
    if (renderCallback && doSmash && !config_->smashParticles.empty()) {
        auto particlesDatabaseResult = root().content().get<ParticleDatabase>();
        if (!particlesDatabaseResult)
            return std::unexpected(std::move(particlesDatabaseResult.error()));
        auto particlesDatabase = std::move(*particlesDatabaseResult);
        List<Particle> particles;
        auto appendBurst = [&](Json const& config) -> std::expected<void, StarException> {
            AssetReferenceScope reference(config_->origin);
            auto creator = config.get("particle").and_then([&](Json const& spec) {
                return particlesDatabase->particle_creator(spec, config_->path);
            });
            if (!creator)
                return std::unexpected(std::move(creator.error()));
            auto count = config.get<std::uint64_t>("count", 1);
            if (!count)
                return std::unexpected(std::move(count.error()));
            auto offset = config.get<Vec2F>("offset", Vec2F());
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            auto flip = config.get<bool>("flip", false);
            if (!flip)
                return std::unexpected(std::move(flip.error()));
            for (std::uint64_t i = 0; i < *count; ++i) {
                Particle particle = (*creator)();
                particle.position += *offset;
                if (*flip)
                    particle.flip = !particle.flip;
                if (direction_.get() == Direction::Left) {
                    particle.position[0] *= -1;
                    particle.velocity[0] *= -1;
                    particle.flip = !particle.flip;
                }
                particle.translate(position() + volume().center());
                particles.push_back(std::move(particle));
            }
            return {};
        };
        for (auto const& config : config_->smashParticles) {
            if (auto burst = appendBurst(config); !burst) {
                if (auto recovered = recover_event_error(root().logger(),
                                                         "Skipping object smash particle",
                                                         std::move(burst.error()));
                    !recovered)
                    return recovered;
            }
        }
        if (auto submitted = renderCallback->get().add_particles(std::move(particles)); !submitted)
            return submitted;
    }
    if (emission_.loop)
        emission_.loop->stop(1.0f);
    return {};
}

std::expected<String, StarException> Object::name() const {
    return config_->name;
}

std::expected<String, StarException> Object::short_description() const {
    auto valueResult = config_value("shortdescription", config_->name);
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    return value.as<String>();
}

std::expected<String, StarException> Object::description() const {
    auto fallbackResult = short_description();
    if (!fallbackResult)
        return std::unexpected(std::move(fallbackResult.error()));
    auto fallback = std::move(*fallbackResult);
    auto valueResult = config_value("description", fallback);
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    return value.as<String>();
}

bool Object::inspectable() const {
    return config_->scannable;
}

std::expected<std::optional<String>, StarException> Object::inspection_log_name() const {
    auto valueResult = config_value("inspectionLogName");
    if (!valueResult)
        return std::unexpected(std::move(valueResult.error()));
    auto value = std::move(*valueResult);
    auto nameResult = value.opt<String>();
    if (!nameResult)
        return std::unexpected(std::move(nameResult.error()));
    auto name = std::move(*nameResult);
    return name.value_or(config_->name);
}

std::expected<std::optional<String>, StarException>
Object::inspection_description(String const& species) const {
    auto generalConfigResult = config_value("inspectionDescription");
    if (!generalConfigResult)
        return std::unexpected(std::move(generalConfigResult.error()));
    auto generalConfig = std::move(*generalConfigResult);
    auto generalResult = generalConfig.opt<String>();
    if (!generalResult)
        return std::unexpected(std::move(generalResult.error()));
    auto general = std::move(*generalResult);
    auto specificConfigResult = config_value(Star::format("{}Description", species));
    if (!specificConfigResult)
        return std::unexpected(std::move(specificConfigResult.error()));
    auto specificConfig = std::move(*specificConfigResult);
    auto specificResult = specificConfig.opt<String>();
    if (!specificResult)
        return std::unexpected(std::move(specificResult.error()));
    auto specific = std::move(*specificResult);
    auto fallbackResult = description();
    if (!fallbackResult)
        return std::unexpected(std::move(fallbackResult.error()));
    auto fallback = std::move(*fallbackResult);
    return (general ? general : specific).value_or(fallback);
}

String Object::category() const {
    return config_->category;
}

std::shared_ptr<ObjectOrientation> Object::current_orientation() const {
    if (orientationIndex_ != npos)
        return get_orientations_()[orientationIndex_];
    else
        return {};
}

std::expected<List<Drawable>, StarException> Object::cursor_hint_drawables() const {
    auto placementConfigResult = config_value("placementImage");
    if (!placementConfigResult)
        return std::unexpected(std::move(placementConfigResult.error()));
    auto placementConfig = std::move(*placementConfigResult);
    if (placementConfig) {
        auto placementImageResult = placementConfig.as<String>();
        if (!placementImageResult)
            return std::unexpected(std::move(placementImageResult.error()));
        auto placementImage = std::move(*placementImageResult);
        if (direction_.get() == Direction::Left)
            placementImage += "?flipx";
        auto metadataResult = root().content().get<ImageMetadataDatabase>();
        if (!metadataResult)
            return std::unexpected(std::move(metadataResult.error()));
        auto metadata = std::move(*metadataResult);
        auto positionConfigResult =
            config_value("placementImagePosition", json_from_vec2f(Vec2F()));
        if (!positionConfigResult)
            return std::unexpected(std::move(positionConfigResult.error()));
        auto positionConfig = std::move(*positionConfigResult);
        auto imagePositionResult = positionConfig.as<Vec2F>();
        if (!imagePositionResult)
            return std::unexpected(std::move(imagePositionResult.error()));
        auto imagePosition = std::move(*imagePositionResult);
        auto const& parameters = parameters_.base_map();
        auto entry = parameters.find("placementImage");
        auto orientation = current_orientation();
        bool custom = (entry != parameters.end() && !entry->second.is_null()) ||
                      (orientation && orientation->customPlacementImage);
        AssetReferenceScope reference(custom ? nullptr : config_->origin);
        auto drawableResult =
            Drawable::make_image(*metadata, AssetPath::relative_to(config_->path, placementImage),
                                 1.0 / TILE_PIXELS, false, imagePosition / TILE_PIXELS);
        if (!drawableResult)
            return std::unexpected(std::move(drawableResult.error()));
        auto drawable = std::move(*drawableResult);
        return List<Drawable>{std::move(drawable)};
    }
    if (orientationIndex_ != npos)
        return orientation_drawables_(orientationIndex_);
    List<Drawable> result;
    auto const& orientations = get_orientations_();
    for (std::size_t i = 0; i < orientations.size(); ++i) {
        if (orientations[i]->directionAffinity &&
            *orientations[i]->directionAffinity == direction_.get()) {
            auto drawablesResult = orientation_drawables_(i);
            if (!drawablesResult)
                return std::unexpected(std::move(drawablesResult.error()));
            auto drawables = std::move(*drawablesResult);
            result = std::move(drawables);
            break;
        }
    }
    if (result.empty())
        return orientation_drawables_(0);
    return result;
}

std::expected<void, StarException> Object::get_net_states(bool initial) {
    set_unique_id(uniqueIdNetState_.get());
    if (orientationIndex_ != orientationIndexNetState_.get()) {
        auto operation1 = set_orientation_index(orientationIndexNetState_.get());
        if (!operation1)
            return std::unexpected(std::move(operation1.error()));
    }
    if (newChatMessageEvent_.pull_occurred() && !initial) {
        auto mouthResult = mouth_position();
        if (!mouthResult)
            return std::unexpected(std::move(mouthResult.error()));
        auto mouth = std::move(*mouthResult);
        if (chatPortrait_.get().empty())
            pendingChatActions_.push_back(SayChatAction{entity_id(), chatMessage_.get(), mouth});
        else
            pendingChatActions_.push_back(PortraitChatAction{entity_id(), chatPortrait_.get(),
                                                             chatMessage_.get(), mouth,
                                                             chatConfig_.get()});
    }
    if (netImageKeys_.pull_updated()) {
        imageKeys_.merge(netImageKeys_.base_map(), true);
        orientationDrawablesCache_.reset();
    }
    return {};
}

std::expected<void, StarException> Object::set_net_states() {
    uniqueIdNetState_.set(unique_id());
    orientationIndexNetState_.set(orientationIndex_);
    return {};
}

QuestOfferSnapshot Object::offered_quests() const noexcept {
    return offeredQuests_.get();
}

std::expected<StringSet, StarException> Object::turn_in_quests() const {
    return turnInQuests_.get();
}

std::expected<Vec2F, StarException> Object::quest_indicator_position() const {
    if (auto orientation = current_orientation()) {
        auto pos = position() +
                   Vec2F(orientation->boundBox.center()[0], orientation->boundBox.max()[1] + 2.5);
        if (!(orientation->boundBox.size()[0] % 2))
            pos[0] += 0.5;
        auto configPositionResult = config_value("questIndicatorPosition", Json());
        if (!configPositionResult)
            return std::unexpected(std::move(configPositionResult.error()));
        auto configPosition = std::move(*configPositionResult);
        if (configPosition) {
            auto offsetResult = configPosition.as<Vec2F>();
            if (!offsetResult)
                return std::unexpected(std::move(offsetResult.error()));
            auto offset = std::move(*offsetResult);
            if (direction_.get() == Direction::Left)
                offset[0] = -offset[0];
            pos += offset;
        }
        return pos;
    }
    return position();
}

MessageResponseResult Object::receive_message(ConnectionId sendingConnection, String const& message,
                                              JsonArray const& args) {
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    return recover_lua_script_error(
        scriptComponent.handle_message(message, sendingConnection == currentWorld.connection(),
                                       args));
}

std::expected<Json, StarException> Object::config_value(String const& name, Json const& def) const {
    // A literal key can probe the live net map without converting the entire
    // inventory/configuration override map to JSON. Keep path parsing and
    // recursive object merges on the general path.
    auto const& parameters = parameters_.base_map();
    if (!name.empty() && std::ranges::none_of(name.utf8(), [](unsigned char c) {
            return c >= 128 || c == '.' || c == '[';
        })) {
        auto entry = parameters.find(name);
        if (entry == parameters.end() || entry->second.is_null()) {
            if (auto orientation = current_orientation())
                return json_merge_query_def(name, def, config_->config, orientation->config);
            return json_merge_query_def(name, def, config_->config);
        }
        if (!entry->second.is_type(Json::Type::Object))
            return entry->second;
    }
    if (auto orientation = current_orientation())
        return json_merge_query_def(name, def, config_->config, orientation->config,
                                    parameters_.base_map());
    else
        return json_merge_query_def(name, def, config_->config, parameters_.base_map());
}

std::shared_ptr<ObjectConfig const> Object::config() const {
    return config_;
}

std::expected<void, StarException> Object::read_stored_data(Json const& diskStore) {
    auto idResult = diskStore.opt<String>("uniqueId");
    if (!idResult)
        return std::unexpected(std::move(idResult.error()));
    auto id = std::move(*idResult);
    set_unique_id(std::move(id));
    auto positionConfigResult = diskStore.get("tilePosition");
    if (!positionConfigResult)
        return std::unexpected(std::move(positionConfigResult.error()));
    auto positionConfig = std::move(*positionConfigResult);
    auto positionResult = positionConfig.as<Vec2I>();
    if (!positionResult)
        return std::unexpected(std::move(positionResult.error()));
    auto position = std::move(*positionResult);
    auto operation1 = set_tile_position(position);
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto orientationConfigResult = diskStore.get("orientationIndex");
    if (!orientationConfigResult)
        return std::unexpected(std::move(orientationConfigResult.error()));
    auto orientationConfig = std::move(*orientationConfigResult);
    auto indexResult = json_to_size(orientationConfig);
    if (!indexResult)
        return std::unexpected(std::move(indexResult.error()));
    auto index = std::move(*indexResult);
    auto operation2 = set_orientation_index(index);
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    auto directionResult = diskStore.get<String>("direction");
    if (!directionResult)
        return std::unexpected(std::move(directionResult.error()));
    auto direction = std::move(*directionResult);
    auto directionValueResult = enum_value<DIRECTION_NAMES>(direction);
    if (!directionValueResult)
        return std::unexpected(std::move(directionValueResult.error()));
    auto directionValue = std::move(*directionValueResult);
    direction_.set(directionValue);
    auto actionResult = config_value("interactAction", Json());
    if (!actionResult)
        return std::unexpected(std::move(actionResult.error()));
    auto action = std::move(*actionResult);
    auto interactiveResult = diskStore.get<bool>("interactive", !action.is_null());
    if (!interactiveResult)
        return std::unexpected(std::move(interactiveResult.error()));
    auto enabled = std::move(*interactiveResult);
    interactive.set(enabled);
    auto storageResult = diskStore.get<JsonObject>("scriptStorage", JsonObject());
    if (!storageResult)
        return std::unexpected(std::move(storageResult.error()));
    auto storage = std::move(*storageResult);
    auto operation3 = scriptComponent.set_script_storage(std::move(storage));
    if (!operation3)
        return std::unexpected(std::move(operation3.error()));
    auto readNodes = [&](WireDirection direction,
                         String const& key) -> std::expected<void, StarException> {
        auto storedNodes = diskStore.get<JsonArray>(key);
        if (!storedNodes)
            return std::unexpected(std::move(storedNodes.error()));
        auto& entries = nodes_(direction);
        auto count = std::min(entries.size(), storedNodes->size());
        for (std::size_t i = 0; i < count; ++i) {
            auto storedConnections = (*storedNodes)[i].get<JsonArray>("connections");
            if (!storedConnections)
                return std::unexpected(std::move(storedConnections.error()));
            List<WireConnection> connections;
            connections.reserve(storedConnections->size());
            for (auto const& connection : *storedConnections) {
                auto location = connection.get<Vec2I>(0);
                if (!location)
                    return std::unexpected(std::move(location.error()));
                auto nodeIndex = connection.get<std::uint64_t>(1);
                if (!nodeIndex)
                    return std::unexpected(std::move(nodeIndex.error()));
                connections.push_back(
                    WireConnection{.entityLocation = *location,
                                   .nodeIndex = static_cast<std::size_t>(*nodeIndex)});
            }
            auto& entry = entries[i];
            entry.connections.set(std::move(connections));
            auto state = (*storedNodes)[i].get<bool>("state");
            if (!state)
                return std::unexpected(std::move(state.error()));
            entry.state.set(*state);
        }
        return {};
    };
    if (auto input = readNodes(WireDirection::Input, "inputWireNodes"); !input)
        return std::unexpected(std::move(input.error()));
    return readNodes(WireDirection::Output, "outputWireNodes");
}

std::expected<Json, StarException> Object::write_stored_data() const {
    auto writeNodes = [&](WireDirection direction) {
        auto const& entries = nodes_(direction);
        JsonArray result;
        result.reserve(entries.size());
        for (auto const& entry : entries) {
            auto const& source = entry.connections.get();
            JsonArray connections;
            connections.reserve(source.size());
            for (auto const& connection : source)
                connections.push_back(
                    JsonArray{json_from_vec2i(connection.entityLocation), connection.nodeIndex});
            result.push_back(
                JsonObject{{"connections", std::move(connections)}, {"state", entry.state.get()}});
        }
        return result;
    };
    auto inputNodes = writeNodes(WireDirection::Input);
    auto outputNodes = writeNodes(WireDirection::Output);

    auto direction = enum_name<DIRECTION_NAMES>(direction_.get());
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    auto storage = scriptComponent.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    return JsonObject{{"uniqueId", json_from_optional(unique_id())},
                      {"tilePosition", json_from_vec2i(tile_position())},
                      {"orientationIndex", json_from_size(orientationIndex_)},
                      {"direction", String(*direction)},
                      {"scriptStorage", std::move(*storage)},
                      {"interactive", interactive.get()},
                      {"inputWireNodes", std::move(inputNodes)},
                      {"outputWireNodes", std::move(outputNodes)}};
}

std::expected<void, StarException> Object::break_object(bool smash) {
    broken_ = true;
    if (smash)
        health_.set(0.0f);
    return {};
}

List<Object::Node>& Object::nodes_(WireDirection direction) {
    return direction == WireDirection::Input ? inputNodes_ : outputNodes_;
}

List<Object::Node> const& Object::nodes_(WireDirection direction) const {
    return direction == WireDirection::Input ? inputNodes_ : outputNodes_;
}

std::expected<std::reference_wrapper<Object::Node>, StarException>
Object::node_(WireNode wireNode) {
    return nodes_(wireNode.direction).at(wireNode.nodeIndex);
}

std::expected<std::reference_wrapper<Object::Node const>, StarException>
Object::node_(WireNode wireNode) const {
    return nodes_(wireNode.direction).at(wireNode.nodeIndex);
}

std::size_t Object::node_count(WireDirection direction) const {
    return nodes_(direction).size();
}

std::expected<Vec2I, StarException> Object::node_position(WireNode wireNode) const {
    return node_(wireNode).transform(
        [](std::reference_wrapper<Node const> entry) { return entry.get().position; });
}

std::expected<List<WireConnection>, StarException>
Object::connections_for_node(WireNode wireNode) const {
    return node_(wireNode).transform(
        [](std::reference_wrapper<Node const> entry) { return entry.get().connections.get(); });
}

std::expected<bool, StarException> Object::node_state(WireNode wireNode) const {
    return node_(wireNode).transform(
        [](std::reference_wrapper<Node const> entry) { return entry.get().state.get(); });
}

std::expected<String, StarException> Object::node_icon(WireNode wireNode) const {
    return node_(wireNode).transform(
        [](std::reference_wrapper<Node const> entry) { return entry.get().icon; });
}

std::expected<Color, StarException> Object::node_color(WireNode wireNode) const {
    return node_(wireNode).transform(
        [](std::reference_wrapper<Node const> entry) { return entry.get().color; });
}

std::expected<bool, StarException> Object::node_connected(WireNode wireNode) const {
    return node_(wireNode).transform([](std::reference_wrapper<Node const> entry) {
        return !entry.get().connections.get().empty();
    });
}

std::expected<LuaTable, StarException> Object::node_ids_(LuaEngine& engine,
                                                         WireNode wireNode) const {
    auto table = engine.create_table();
    if (!table)
        return std::unexpected(std::move(table.error()));
    auto entry = node_(wireNode);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    for (auto const& connection : entry->get().connections.get()) {
        auto entities = currentWorld->get().at_tile<WireEntity>(connection.entityLocation);
        if (!entities)
            return std::unexpected(std::move(entities.error()));
        for (auto const& entity : *entities) {
            if (auto set = table->set(entity->entity_id(), connection.nodeIndex); !set)
                return std::unexpected(std::move(set.error()));
        }
    }
    return table;
}

std::expected<void, StarException> Object::add_node_connection(WireNode wireNode,
                                                               WireConnection connection) {
    if (nodes_(wireNode.direction).empty()) {
        std::string_view direction =
            wireNode.direction == WireDirection::Input ? "input" : "output";
        return root()
            .logger()
            .info("Tried to add wire connection to {} node on object with no {} nodes", direction,
                  direction);
    }
    auto entry = node_(wireNode);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().connections.update([&](List<WireConnection>& connections) {
        if (connections.contains(connection))
            return false;
        connections.push_back(connection);
        return true;
    });
    auto notified = recover_lua_script_error(scriptComponent.invoke("onNodeConnectionChange"));
    if (!notified)
        return std::unexpected(std::move(notified.error()));
    return {};
}

std::expected<void, StarException> Object::remove_node_connection(WireNode wireNode,
                                                                  WireConnection connection) {
    auto entry = node_(wireNode);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().connections.update(
        [&](List<WireConnection>& connections) { return connections.remove(connection); });
    auto notified = recover_lua_script_error(scriptComponent.invoke("onNodeConnectionChange"));
    if (!notified)
        return std::unexpected(std::move(notified.error()));
    return {};
}

std::expected<void, StarException> Object::evaluate(WireCoordinator& coordinator) {
    for (std::size_t i = 0; i < inputNodes_.size(); ++i) {
        auto& node = inputNodes_[i];
        bool nextState = false;
        // Read every connection: a later lookup may fail even after finding a high input.
        for (auto const& connection : node.connections.get()) {
            auto stateResult = coordinator.read_input_connection(connection);
            if (!stateResult)
                return std::unexpected(std::move(stateResult.error()));
            auto state = std::move(*stateResult);
            nextState |= state;
        }
        if (node.state.get() != nextState) {
            node.state.set(nextState);
            auto operation1 = recover_lua_script_error(
                scriptComponent.invoke("onInputNodeChange",
                                       JsonObject{{"node", i}, {"level", nextState}}));
            if (!operation1)
                return std::unexpected(std::move(operation1.error()));
        }
    }
    return {};
}

void Object::set_image_key(String const& name, String const& value) {
    if (!is_slave())
        netImageKeys_.set(name, value);

    if (auto p = imageKeys_.find_ref(name)) {
        if (p->get() != value) {
            p->get() = value;
            orientationDrawablesCache_.reset();
        }
    } else {
        imageKeys_.set(name, value);
        orientationDrawablesCache_.reset();
    }
}

void Object::reset_emission_timers_() {
    ++emission_.revision;
    emission_.timers.clear();
    emission_.cooling = false;
    if (auto orientation = current_orientation())
        emission_.timers.resize(orientation->particleEmitters.size(), std::optional{GameTimer{}});
}

std::size_t Object::orientation_index() const {
    return orientationIndex_;
}

std::expected<void, StarException> Object::set_orientation_index(std::size_t orientationIndex) {
    if (orientationIndex != npos && orientationIndex >= get_orientations_().size())
        return std::unexpected(ObjectException::format("Invalid orientation {} for object '{}'",
                                                       orientationIndex, config_->name));
    if (orientationIndex_ != orientationIndex) {
        ++emission_.revision;
        frameClockActive_ = orientationIndex != npos;
        footprint_changed();
    }
    orientationIndex_ = orientationIndex;
    refresh_damage_emitter_();
    return {};
}

PolyF Object::volume() const {
    if (auto orientation = current_orientation()) {
        RectF box = RectF(orientation->boundBox);
        box.max()[0]++;
        box.max()[1]++;
        return PolyF(box);
    } else {
        return PolyF(RectF(0, 0, 1, 1));
    }
}

std::expected<float, StarException> Object::liquid_fill_level() const {
    if (auto orientation = current_orientation())
        return spaces_liquid_fill_level(orientation->spaces);

    return 0;
}

bool Object::biome_placed() const {
    return config_->biomePlaced;
}

std::expected<LuaCallbacks, StarException> Object::make_object_callbacks_() {
    LuaCallbacks callbacks;
    auto operation1 = callbacks.register_callback("name", [this]() { return name(); });
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto operation2 = callbacks.register_callback("direction", [this]() {
        return numerical_direction(direction());
    });
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    auto operation3 = callbacks.register_callback("position", [this]() { return position(); });
    if (!operation3)
        return std::unexpected(std::move(operation3.error()));
    auto operation4 = callbacks.register_callback("uniqueId", [this]() { return unique_id(); });
    if (!operation4)
        return std::unexpected(std::move(operation4.error()));
    auto operation5 = callbacks.register_callback("boundBox", [this]() {
        return meta_bound_box().translated(position());
    });
    if (!operation5)
        return std::unexpected(std::move(operation5.error()));
    auto operation6 = callbacks.register_callback("spaces", [this]() { return spaces(); });
    if (!operation6)
        return std::unexpected(std::move(operation6.error()));
    auto operation7 =
        callbacks.register_callback("getLightColor", [this]() { return lightSourceColor_.get(); });
    if (!operation7)
        return std::unexpected(std::move(operation7.error()));
    auto operation8 =
        callbacks.register_callback("inputNodeCount", [this]() { return inputNodes_.size(); });
    if (!operation8)
        return std::unexpected(std::move(operation8.error()));
    auto operation9 =
        callbacks.register_callback("outputNodeCount", [this]() { return outputNodes_.size(); });
    if (!operation9)
        return std::unexpected(std::move(operation9.error()));
    auto operation10 = callbacks.register_callback("health", [this]() { return health_.get(); });
    if (!operation10)
        return std::unexpected(std::move(operation10.error()));
    auto operation11 = callbacks.register_callback("setInteractive", [this](bool enabled) {
        interactive.set(enabled);
    });
    if (!operation11)
        return std::unexpected(std::move(operation11.error()));
    auto operation12 = callbacks.register_callback("setUniqueId", [this](std::optional<String> id) {
        if (auto current = maybe_world();
            current && !current->get().has_world_permission(WorldPermissionType::Build))
            return;
        set_unique_id(std::move(id));
    });
    if (!operation12)
        return std::unexpected(std::move(operation12.error()));
    auto operation13 =
        callbacks.register_image_callback("setProcessingDirectives", [this](
                                                                         String const& directives) {
            networkedAnimator_->set_processing_directives(directives);
        });
    if (!operation13)
        return std::unexpected(std::move(operation13.error()));
    auto operation14 = callbacks.register_callback("setSoundEffectEnabled", [this](bool enabled) {
        soundEffectEnabled_.set(enabled);
    });
    if (!operation14)
        return std::unexpected(std::move(operation14.error()));
    auto operation15 = callbacks.register_callback("setLightColor", [this](Color const& color) {
        lightSourceColor_.set(color);
    });
    if (!operation15)
        return std::unexpected(std::move(operation15.error()));
    auto operation16 = callbacks.register_callback("setTurnInQuests",
                                                   [this](std::optional<StringList> const& quests) {
                                                       turnInQuests_.set(StringSet::from(
                                                           quests.value_or(StringList{})));
                                                   });
    if (!operation16)
        return std::unexpected(std::move(operation16.error()));
    auto operation17 =
        callbacks.register_callback("setConfigParameter", [this](String key, Json value) {
            parameters_.set(std::move(key), std::move(value));
        });
    if (!operation17)
        return std::unexpected(std::move(operation17.error()));
    auto operation18 =
        callbacks.register_callback("setAnimationParameter", [this](String key, Json value) {
            scriptedAnimationParameters_.set(std::move(key), std::move(value));
        });
    if (!operation18)
        return std::unexpected(std::move(operation18.error()));
    auto operation19 = callbacks.register_callback("setHealth", [this](float health) {
        if (auto current = maybe_world();
            current && !current->get().has_world_permission(WorldPermissionType::Build))
            return;
        health_.set(health);
    });
    if (!operation19)
        return std::unexpected(std::move(operation19.error()));
    auto operation20 =
        callbacks.register_callback("smash",
                                    [this](std::optional<bool> smash)
                                        -> std::expected<void, StarException> {
                                        if (auto current = maybe_world();
                                            current && !current->get().has_world_permission(
                                                           WorldPermissionType::Build))
                                            return {};
                                        return break_object(smash.value_or(false));
                                    });
    if (!operation20)
        return std::unexpected(std::move(operation20.error()));
    auto operation21 =
        callbacks.register_callback("level", [this]() -> std::expected<Json, StarException> {
            auto currentWorldResult = world();
            if (!currentWorldResult)
                return std::unexpected(std::move(currentWorldResult.error()));
            auto& currentWorld = currentWorldResult->get();
            auto levelResult = currentWorld.threat_level();
            if (!levelResult)
                return std::unexpected(std::move(levelResult.error()));
            auto level = std::move(*levelResult);
            return config_value("level", level);
        });
    if (!operation21)
        return std::unexpected(std::move(operation21.error()));
    auto operation22 = callbacks.register_callback("toAbsolutePosition", [this](Vec2F const& p) {
        return p + position();
    });
    if (!operation22)
        return std::unexpected(std::move(operation22.error()));
    auto operation23 =
        callbacks
            .register_callback("say",
                               [this](String line, std::optional<StringMap<String>> const& tags,
                                      Json const& config) -> std::expected<bool, StarException> {
                                   if (tags)
                                       line = line.replace_tags(*tags, false);
                                   if (!line.empty()) {
                                       auto operation1 = add_chat_message_(line, config);
                                       if (!operation1)
                                           return std::unexpected(std::move(operation1.error()));
                                       return true;
                                   }
                                   return false;
                               });
    if (!operation23)
        return std::unexpected(std::move(operation23.error()));
    auto operation24 =
        callbacks
            .register_callback("sayPortrait",
                               [this](String line, String portrait,
                                      std::optional<StringMap<String>> const& tags,
                                      Json const& config) -> std::expected<bool, StarException> {
                                   if (tags)
                                       line = line.replace_tags(*tags, false);
                                   if (!line.empty()) {
                                       auto operation1 = add_chat_message_(line, config, portrait);
                                       if (!operation1)
                                           return std::unexpected(std::move(operation1.error()));
                                       return true;
                                   }
                                   return false;
                               });
    if (!operation24)
        return std::unexpected(std::move(operation24.error()));
    auto operation25 =
        callbacks.register_callback("isTouching",
                                    [this](
                                        EntityId entityId) -> std::expected<bool, StarException> {
                                        auto currentWorldResult = world();
                                        if (!currentWorldResult)
                                            return std::unexpected(
                                                std::move(currentWorldResult.error()));
                                        auto& currentWorld = currentWorldResult->get();
                                        if (auto entity = currentWorld.entity(entityId))
                                            return !entity->collision_area()
                                                        .overlap(volume().bounding_box())
                                                        .is_empty();
                                        return false;
                                    });
    if (!operation25)
        return std::unexpected(std::move(operation25.error()));
    auto operation26 = callbacks.register_callback("getInputNodePosition", [this](std::size_t i) {
        return node_position(WireNode{WireDirection::Input, i});
    });
    if (!operation26)
        return std::unexpected(std::move(operation26.error()));
    auto operation27 = callbacks.register_callback("getInputNodeLevel", [this](std::size_t i) {
        return node_state(WireNode{WireDirection::Input, i});
    });
    if (!operation27)
        return std::unexpected(std::move(operation27.error()));
    auto operation28 = callbacks.register_callback("isInputNodeConnected", [this](std::size_t i) {
        return node_connected({WireDirection::Input, i});
    });
    if (!operation28)
        return std::unexpected(std::move(operation28.error()));
    auto operation29 =
        callbacks.register_callback("getInputNodeIds", [this](LuaEngine& engine, std::size_t i) {
            return node_ids_(engine, {WireDirection::Input, i});
        });
    if (!operation29)
        return std::unexpected(std::move(operation29.error()));
    auto operation30 = callbacks.register_callback("getOutputNodePosition", [this](std::size_t i) {
        return node_position(WireNode{WireDirection::Output, i});
    });
    if (!operation30)
        return std::unexpected(std::move(operation30.error()));
    auto operation31 = callbacks.register_callback("getOutputNodeLevel", [this](std::size_t i) {
        return node_state(WireNode{WireDirection::Output, i});
    });
    if (!operation31)
        return std::unexpected(std::move(operation31.error()));
    auto operation32 = callbacks.register_callback("isOutputNodeConnected", [this](std::size_t i) {
        return node_connected({WireDirection::Output, i});
    });
    if (!operation32)
        return std::unexpected(std::move(operation32.error()));
    auto operation33 =
        callbacks.register_callback("getOutputNodeIds", [this](LuaEngine& engine, std::size_t i) {
            return node_ids_(engine, {WireDirection::Output, i});
        });
    if (!operation33)
        return std::unexpected(std::move(operation33.error()));
    auto operation34 =
        callbacks.register_callback("setOutputNodeLevel",
                                    [this](std::size_t i,
                                           bool level) -> std::expected<void, StarException> {
                                        auto nodeResult = node_({WireDirection::Output, i});
                                        if (!nodeResult)
                                            return std::unexpected(std::move(nodeResult.error()));
                                        auto& node = nodeResult->get();
                                        node.state.set(level);
                                        return {};
                                    });
    if (!operation34)
        return std::unexpected(std::move(operation34.error()));
    auto operation35 = callbacks.register_callback("setAllOutputNodes", [this](bool level) {
        for (auto& node : outputNodes_)
            node.state.set(level);
    });
    if (!operation35)
        return std::unexpected(std::move(operation35.error()));
    auto operation36 =
        callbacks.register_callback("setOfferedQuests",
                                    [this](std::optional<JsonArray> const& offeredQuests)
                                        -> std::expected<void, StarException> {
                                        List<QuestArcDescriptor> quests;
                                        if (offeredQuests) {
                                            quests.reserve(offeredQuests->size());
                                            for (auto const& entry : *offeredQuests) {
                                                auto questResult =
                                                    QuestArcDescriptor::from_json(root(), entry);
                                                if (!questResult)
                                                    return std::unexpected(
                                                        std::move(questResult.error()));
                                                quests.push_back(std::move(*questResult));
                                            }
                                        }
                                        offeredQuests_.set(std::move(quests));
                                        return {};
                                    });
    if (!operation36)
        return std::unexpected(std::move(operation36.error()));
    auto operation37 =
        callbacks.register_callback("setMaterialSpaces",
                                    [this](std::optional<JsonArray> const& newSpaces)
                                        -> std::expected<void, StarException> {
                                        List<MaterialSpace> spaces;
                                        auto materialsResult =
                                            root().content().get<MaterialDatabase>();
                                        if (!materialsResult)
                                            return std::unexpected(
                                                std::move(materialsResult.error()));
                                        auto materials = std::move(*materialsResult);
                                        for (auto const& space : newSpaces.value_or(JsonArray{})) {
                                            auto positionConfigResult = space.get(0);
                                            if (!positionConfigResult)
                                                return std::unexpected(
                                                    std::move(positionConfigResult.error()));
                                            auto positionConfig = std::move(*positionConfigResult);
                                            auto positionResult = positionConfig.as<Vec2I>();
                                            if (!positionResult)
                                                return std::unexpected(
                                                    std::move(positionResult.error()));
                                            auto position = std::move(*positionResult);
                                            auto nameResult = space.get<String>(1);
                                            if (!nameResult)
                                                return std::unexpected(
                                                    std::move(nameResult.error()));
                                            auto name = std::move(*nameResult);
                                            auto materialResult = materials->material_id(name);
                                            if (!materialResult)
                                                return std::unexpected(
                                                    std::move(materialResult.error()));
                                            auto material = std::move(*materialResult);
                                            spaces.push_back({position, material});
                                        }
                                        set_material_spaces_(spaces);
                                        return {};
                                    });
    if (!operation37)
        return std::unexpected(std::move(operation37.error()));
    auto operation38 = callbacks.register_callback("setDamageSources",
                                                   [this](std::optional<JsonArray> damageSources)
                                                       -> std::expected<void, StarException> {
                                                       List<DamageSource> sources;
                                                       for (auto const& entry :
                                                            damageSources.value_or(JsonArray{})) {
                                                           auto sourceResult =
                                                               DamageSource::create(entry);
                                                           if (!sourceResult)
                                                               return std::unexpected(
                                                                   std::move(sourceResult.error()));
                                                           auto source = std::move(*sourceResult);
                                                           sources.push_back(std::move(source));
                                                       }
                                                       damageSources_.set(std::move(sources));
                                                       refresh_damage_emitter_();
                                                       return {};
                                                   });
    if (!operation38)
        return std::unexpected(std::move(operation38.error()));
    return callbacks;
}

std::expected<LuaCallbacks, StarException> Object::make_animator_object_callbacks_() {
    LuaCallbacks callbacks;
    auto operation1 =
        callbacks.register_callback("getParameter", [this](String const& name, Json const& def) {
            return config_value(name, def);
        });
    if (!operation1)
        return std::unexpected(std::move(operation1.error()));
    auto operation2 = callbacks.register_callback("direction", [this]() {
        return numerical_direction(direction());
    });
    if (!operation2)
        return std::unexpected(std::move(operation2.error()));
    auto operation3 = callbacks.register_callback("position", [this]() { return position(); });
    if (!operation3)
        return std::unexpected(std::move(operation3.error()));
    return callbacks;
}

void Object::refresh_damage_emitter_() {
    auto orientation = current_orientation();
    set_damage_emitter(!damageSources_.get().empty() ||
                       (orientation && (!config_->touchDamageConfig.is_null() ||
                                        !orientation->touchDamageConfig.is_null())));
}

std::expected<List<DamageSource>, StarException> Object::damage_sources() const {
    auto const& runtimeSources = damageSources_.get();
    auto orientation = current_orientation();
    if (!orientation ||
        (config_->touchDamageConfig.is_null() && orientation->touchDamageConfig.is_null()))
        return runtimeSources;

    auto entry = touchDamageTemplates_.find(orientationIndex_);
    if (entry == touchDamageTemplates_.end()) {
        auto parsed = DamageSource::create(
            json_merge(config_->touchDamageConfig, orientation->touchDamageConfig));
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        entry = touchDamageTemplates_.try_emplace(orientationIndex_, std::move(*parsed)).first;
    }

    List<DamageSource> sources;
    sources.reserve(runtimeSources.size() + 1);
    sources.append_range(runtimeSources);
    auto& source = sources.emplace_back(entry->second);
    source.sourceEntityId = entity_id();
    source.team = get_team();
    return sources;
}

bool Object::can_apply_status_effects() const {
    return !config_->statusEffects.empty();
}

std::expected<List<PersistentStatusEffect>, StarException> Object::status_effects() const {
    return config_->statusEffects;
}

PolyF Object::status_effect_area() const {
    if (auto orientation = current_orientation()) {
        if (orientation->statusEffectArea)
            return *orientation->statusEffectArea;
    }
    return volume();
}

std::expected<std::optional<HitType>, StarException>
Object::query_hit(DamageSource const& source) const {
    if (!config_->smashable || !in_world() || health_.get() <= 0.0f || unbreakable_)
        return std::nullopt;
    auto currentWorldResult = world();
    if (!currentWorldResult)
        return std::unexpected(std::move(currentWorldResult.error()));
    auto& currentWorld = currentWorldResult->get();
    auto poly = volume();
    poly.translate(position());
    auto intersectsResult = source.intersects_with_poly(currentWorld.geometry(), poly);
    if (!intersectsResult)
        return std::unexpected(std::move(intersectsResult.error()));
    auto intersects = std::move(*intersectsResult);
    if (intersects)
        return HitType::Hit;
    return std::nullopt;
}

std::expected<std::optional<PolyF>, StarException> Object::hit_poly() const {
    auto poly = volume();
    poly.translate(position());
    return poly;
}

std::expected<List<DamageNotification>, StarException>
Object::apply_damage(DamageRequest const& damage) {
    if (!config_->smashable || !in_world() || health_.get() <= 0.0f)
        return List<DamageNotification>();
    auto notificationsResult = recover_lua_script_error(
        scriptComponent.invoke<List<DamageNotification>>("applyDamageRequest", damage));
    if (!notificationsResult)
        return std::unexpected(std::move(notificationsResult.error()));
    auto notifications = std::move(*notificationsResult);
    if (notifications) {
        float totalDamage = 0.0f;
        for (auto const& notification : *notifications)
            totalDamage += notification.healthLost;
        float dmg = std::min(health_.get(), totalDamage);
        health_.set(health_.get() - dmg);
        return std::move(*notifications);
    }
    float dmg = std::min(health_.get(), damage.damage);
    health_.set(health_.get() - dmg);
    return List<DamageNotification>{{damage.sourceEntityId, entity_id(), position(), damage.damage,
                                     dmg, health_.get() <= 0 ? HitType::Kill : HitType::Hit,
                                     damage.damageSourceKind, config_->damageMaterialKind}};
}

RectF Object::interactive_bound_box() const {
    if (auto orientation = current_orientation()) {
        auto rect = RectF(orientation->boundBox);
        rect.set_max(Vec2F(orientation->boundBox.x_max() + 1, orientation->boundBox.y_max() + 1));
        return rect;
    } else {
        return RectF::null();
    }
}

bool Object::is_interactive() const {
    return interactive.get();
}

std::expected<InteractAction, StarException> Object::interact(InteractRequest const& request) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto diff = currentWorld->get().geometry().diff(request.sourcePosition, position());
    auto result = recover_lua_script_error(
        scriptComponent.invoke<Json>("onInteraction", JsonObject{{"source", json_from_vec2f(diff)},
                                                                 {"sourceId", request.sourceId}}));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result) {
        if ((*result)->is_null())
            return {};
        return interact_action_from_script(**result, entity_id());
    }
    auto action = config_value("interactAction", Json());
    if (!action)
        return std::unexpected(std::move(action.error()));
    if (action->is_null())
        return {};
    auto type = action->string_ptr();
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto data = config_value("interactData", Json());
    if (!data)
        return std::unexpected(std::move(data.error()));
    return InteractAction::create(**type, entity_id(), std::move(*data));
}

List<Vec2I> Object::interactive_spaces() const {
    if (auto orientation = current_orientation()) {
        if (auto iSpaces = orientation->interactiveSpaces)
            return *iSpaces;
    }
    return spaces();
}

std::expected<std::optional<LuaValue>, StarException>
Object::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    if (auto started = wake_master_script_(); !started)
        return std::unexpected(std::move(started.error()));
    return recover_lua_script_error(scriptComponent.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Object::eval_script(String const& code) {
    if (auto started = wake_master_script_(); !started)
        return std::unexpected(std::move(started.error()));
    return recover_lua_script_error(scriptComponent.eval(code));
}

std::expected<Vec2F, StarException> Object::mouth_position() const {
    if (auto orientation = current_orientation()) {
        auto pos =
            position() + Vec2F(orientation->boundBox.center()[0], orientation->boundBox.max()[1]);
        if (!(orientation->boundBox.size()[0] % 2))
            pos[0] += 0.5;
        auto configPositionResult = config_value("mouthPosition", Json());
        if (!configPositionResult)
            return std::unexpected(std::move(configPositionResult.error()));
        auto configPosition = std::move(*configPositionResult);
        if (configPosition) {
            auto offsetResult = configPosition.as<Vec2F>();
            if (!offsetResult)
                return std::unexpected(std::move(offsetResult.error()));
            auto offset = std::move(*offsetResult);
            if (direction_.get() == Direction::Left)
                offset[0] = -offset[0];
            pos += offset;
        }
        return pos;
    }
    return position();
}

std::expected<Vec2F, StarException> Object::mouth_position(bool) const {
    return mouth_position();
}

List<ChatAction> Object::pull_pending_chat_actions() {
    return std::move(pendingChatActions_);
}

std::expected<void, StarException>
Object::add_chat_message_(String const& message, Json const& config, String const& portrait) {
    if (is_slave())
        return std::unexpected(ObjectException("Cannot add a chat message from a slave object"));
    auto mouthResult = mouth_position();
    if (!mouthResult)
        return std::unexpected(std::move(mouthResult.error()));
    auto mouth = std::move(*mouthResult);
    chatMessage_.set(message);
    chatPortrait_.set(portrait);
    chatConfig_.set(config);
    newChatMessageEvent_.trigger();
    if (portrait.empty())
        pendingChatActions_.push_back(SayChatAction{entity_id(), message, mouth});
    else
        pendingChatActions_.push_back(PortraitChatAction{entity_id(), portrait, message, mouth});
    return {};
}

std::expected<List<Drawable>, StarException>
Object::orientation_drawables_(std::size_t orientationIndex) const {
    if (orientationIndex == npos)
        return List<Drawable>();
    auto layers = orientation_layers_(orientationIndex);
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    auto shake = damage_shake_();
    if (!shake)
        return std::unexpected(std::move(shake.error()));
    List<Drawable> drawables(std::from_range, **layers);
    Drawable::translate_all(drawables,
                            get_orientations_()[orientationIndex]->imagePosition + *shake);
    return drawables;
}

std::expected<std::shared_ptr<Object::DrawableLayers const>, StarException>
Object::orientation_layers_(std::size_t orientationIndex) const {
    if (orientationDrawablesCache_ && orientationIndex == orientationDrawablesCache_->first)
        return orientationDrawablesCache_->second;

    auto orientationEntry = get_orientations_().at(orientationIndex);
    if (!orientationEntry)
        return std::unexpected(std::move(orientationEntry.error()));
    auto const& orientation = *orientationEntry->get();

    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));

    std::optional<String> baseColor;
    if (!orientation.imageLayers.empty() && (colorDirectives_ || !colorSuffix_.empty())) {
        if (auto color = imageKeys_.find_ref("color")) {
            auto colorEnd = color->get().find('?');
            if (!colorEnd)
                return std::unexpected(std::move(colorEnd.error()));
            auto colorName = color->get().substr(0, *colorEnd);
            if (!colorName)
                return std::unexpected(std::move(colorName.error()));
            baseColor = std::move(*colorName);
        }
    }

    auto generated = std::make_shared<DrawableLayers>();
    generated->reserve(orientation.imageLayers.size());
    for (auto const& layer : orientation.imageLayers) {
        Drawable drawable = layer;
        auto& imagePart = drawable.image_part();
        imagePart.image.directives.clear();
        String imagePath = AssetPath::join(imagePart.image);
        auto const& path = imagePath.utf8();
        std::size_t suffix = npos;
        if (baseColor) {
            auto lookupBaseTag = [&](String const& key) -> String {
                if (key == "color")
                    return *baseColor;
                if (auto tag = imageKeys_.find_ref(key))
                    return tag->get();
                return "default";
            };
            if (!colorSuffix_.empty() && (suffix = path.rfind("<color>")) != npos)
                imagePart.image = String(path.substr(0, (suffix += 7))).lookup_tags(lookupBaseTag);
            else
                imagePart.image = imagePath.lookup_tags(lookupBaseTag);
        } else {
            imagePart.image = imagePath.replace_tags(imageKeys_, true, "default");
        }
        imagePart.image.referrer = layer.image_part().image.referrer;
        imagePart.image.directives = layer.image_part().image.directives;
        if (baseColor && colorDirectives_) {
            if (auto added = imagePart.add_directives(**metadata, colorDirectives_); !added)
                return std::unexpected(std::move(added.error()));
        }
        if (suffix != npos) {
            auto suffixDirectives =
                colorSuffix_ +
                String(path.substr(suffix)).replace_tags(imageKeys_, true, "default");
            if (auto added = imagePart.add_directives(**metadata, std::move(suffixDirectives));
                !added)
                return std::unexpected(std::move(added.error()));
        }
        if (auto added = imagePart.add_directives(**metadata, directives_); !added)
            return std::unexpected(std::move(added.error()));
        if (orientation.flipImages) {
            auto bounds = drawable.bound_box(**metadata, false);
            if (!bounds)
                return std::unexpected(std::move(bounds.error()));
            drawable.scale(Vec2F(-1, 1), bounds->center() - drawable.position);
        }
        generated->push_back(std::move(drawable));
    }
    std::shared_ptr<DrawableLayers const> layers = std::move(generated);
    orientationDrawablesCache_.emplace(orientationIndex, layers);
    return layers;
}

EntityRenderLayer Object::render_layer_() const {
    if (auto orientation = current_orientation())
        return orientation->renderLayer;
    else
        return RENDER_LAYER_OBJECT;
}

std::expected<void, StarException> Object::collect_particles_(RenderCallback& renderCallback,
                                                              RenderEventCollection& events) {
    if (!in_world())
        return {};
    auto orientation = current_orientation();
    if (orientation && emission_.timers.size() != orientation->particleEmitters.size())
        reset_emission_timers_();

    using Emission = RenderEventCollection::Emission;
    if (std::holds_alternative<Emission>(events.pending)) {
        auto& emission = std::get<Emission>(events.pending);
        if (auto submitted = renderCallback.add_particle(std::move(emission.particle)); !submitted)
            return submitted;
        // A reposition or orientation change can replace timers while a born
        // particle is in flight. Publish it, but never overwrite the new timers.
        if (events.emissionTimerRevision != emission_.revision) {
            events.pending.emplace<std::monostate>();
            events.nextItem = 0;
            return {};
        }
        emission_.arm(events.nextItem++, emission.cooldown);
        events.pending.emplace<std::monostate>();
    }
    if (events.emissionTimerRevision != emission_.revision) {
        events.emissionTimerRevision = emission_.revision;
        events.nextItem = 0;
    }
    if (orientation) {
        for (; events.nextItem < orientation->particleEmitters.size(); ++events.nextItem) {
            auto const& emitter = orientation->particleEmitters[events.nextItem];
            auto const& timer = emission_.timers[events.nextItem];
            if (emitter.particleEmissionRate <= 0.0f || !timer || !timer->ready())
                continue;
            if (emitter.placeInSpaces && orientation->spaces.empty()) {
                auto skipped = recover_event_error<ObjectException>(
                    root().logger(), "Skipping object particle emitter",
                    ObjectException::format("Cannot emit particle {} in empty spaces of '{}'",
                                            events.nextItem, config_->name));
                if (!skipped)
                    return skipped;
                emission_.arm(events.nextItem, std::nullopt);
                continue;
            }
            auto particle = emitter.particle;
            particle.apply_variance(root(), emitter.particleVariance);
            if (emitter.placeInSpaces) {
                auto space = root().random().sample_ref(orientation->spaces);
                if (!space)
                    return std::unexpected(std::move(space.error()));
                particle.translate(Vec2F(space->get()) + Vec2F(0.5, 0.5));
            }
            particle.translate(position());
            auto variance = root().random().uniform_float(-emitter.particleEmissionRateVariance,
                                                          emitter.particleEmissionRateVariance);
            if (!variance)
                return std::unexpected(std::move(variance.error()));
            float sampledRate = emitter.particleEmissionRate + *variance;
            constexpr double MIN_RATE =
                1.0 / static_cast<double>(std::numeric_limits<float>::max());
            std::optional<GameTimer> cooldown;
            if (std::abs(static_cast<double>(sampledRate)) >= MIN_RATE)
                cooldown.emplace(1.0f / sampledRate);
            if (auto submitted = renderCallback.add_particle(std::move(particle)); !submitted) {
                events.pending.emplace<Emission>(std::move(particle), cooldown);
                return submitted;
            }
            emission_.arm(events.nextItem, cooldown);
        }
    }
    events.nextItem = 0;
    return {};
}

std::expected<void, StarException> Object::collect_sounds_(RenderCallback& renderCallback,
                                                           RenderEventCollection& events) {
    using Audio = RenderEventCollection::Audio;
    if (!soundEffectEnabled_.get()) {
        emission_.loopFailed = false;
        if (emission_.loop)
            emission_.loop->stop();
        if (std::holds_alternative<Audio>(events.pending))
            events.pending.emplace<std::monostate>();
        return {};
    }
    if (std::holds_alternative<Audio>(events.pending)) {
        auto& sound = std::get<Audio>(events.pending);
        if (auto submitted = renderCallback.add_audio(sound); !submitted)
            return submitted;
        emission_.loop = std::move(sound);
        events.pending.emplace<std::monostate>();
        return {};
    }
    if (config_->soundEffect.empty() || emission_.loopFailed ||
        (emission_.loop && !emission_.loop->finished()))
        return {};
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto prepared = [&]() -> std::expected<Audio, StarException> {
        AssetReferenceScope reference(config_->origin);
        auto audio = (*assets)->audio(config_->soundEffect);
        if (!audio)
            return std::unexpected(std::move(audio.error()));
        auto sound = AudioInstance::create(**audio);
        if (!sound)
            return std::unexpected(std::move(sound.error()));
        (*sound)->set_loops(-1);
        auto duration = (*sound)->total_time();
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        if (auto sought = (*sound)->seek_time(root().random().uniform_float() * *duration); !sought)
            return std::unexpected(std::move(sought.error()));
        return sound;
    }();
    if (!prepared) {
        auto skipped = recover_event_error(root().logger(), "Skipping object ambient sound",
                                           std::move(prepared.error()));
        if (skipped)
            emission_.loopFailed = true;
        return skipped;
    }
    auto sound = std::move(*prepared);
    sound->set_range_multiplier(config_->soundEffectRangeMultiplier);
    sound->set_position(meta_bound_box().center() + position());
    sound->set_volume(0);
    sound->set_volume(1, 1.0);
    if (auto submitted = renderCallback.add_audio(sound); !submitted) {
        events.pending.emplace<Audio>(std::move(sound));
        return submitted;
    }
    emission_.loop = std::move(sound);
    return {};
}

List<std::shared_ptr<ObjectOrientation>> const& Object::get_orientations_() const {
    return orientations_ ? *orientations_ : config_->orientations;
}

std::expected<Vec2F, StarException> Object::damage_shake_() const {
    return presentationDamageShake_;
}

std::expected<Vec2F, StarException> Object::compute_damage_shake_() const {
    if (tileDamageStatus_->damaged() && !tileDamageStatus_->damage_protected()) {
        auto xResult = root().random().uniform_float(-1, 1);
        if (!xResult)
            return std::unexpected(std::move(xResult.error()));
        auto x = std::move(*xResult);
        auto yResult = root().random().uniform_float(-1, 1);
        if (!yResult)
            return std::unexpected(std::move(yResult.error()));
        auto y = std::move(*yResult);
        return Vec2F(x, y) * tileDamageStatus_->damage_effect_percentage() *
               config_->damageShakeMagnitude;
    }
    return Vec2F();
}

std::expected<void, StarException> Object::check_liquid_broken_() {
    auto level = liquid_fill_level();
    if (!level)
        return std::unexpected(std::move(level.error()));
    if ((config_->minimumLiquidLevel && *level < *config_->minimumLiquidLevel) ||
        (config_->maximumLiquidLevel && *level > *config_->maximumLiquidLevel))
        broken_ = true;
    return {};
}

std::expected<Object::Node, StarException>
Object::Node::create(Json const& positionConfig, Json const& config, WireDirection direction) {
    auto position = positionConfig.as<Vec2I>();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto color =
        config.get("color", json_from_color(Color::PALETTE_RED)).and_then(json_decode<Color>);
    if (!color)
        return std::unexpected(std::move(color.error()));
    auto icon = config.get<String>("icon", direction == WireDirection::Input
                                               ? String("/interface/wires/inbound.png")
                                               : String("/interface/wires/outbound.png"));
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    Node node;
    node.position = *position;
    node.color = *color;
    node.icon = std::move(*icon);
    return node;
}
}  // namespace Star
