import star.inventory_types;
import star.json_extra;
import star.json;
import star.json_codec;
import star.random;
import star.casting;
import star.bi_map;
import star.game_types;
import star.message_types;
import star.logging;
import star.interpolation;
import star.string;
import star.byte_array;
import star.list;
import star.vector;
import star.color;
import star.poly;
import star.rect;
import star.directives;
import star.lua;
import std;
import star.format;

import star.npc;
import star.actor_system;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.networked_animator;
import star.humanoid;
import star.damage_bar_entity;
import star.chat_action;
import star.lounging_entities;
import star.npc_database;
import star.effect_emitter;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.asset_path;
import star.interaction_types;
import star.quest_descriptor;
import star.interactive_entity;
import star.force_regions;
import star.world;
import star.assets;
import star.root;
import star.image_metadata_database;
import star.item_drop;
import star.drawable;
import star.entity_rendering_types;
import star.particle;

import star.light_source;
import star.entity_rendering;
import star.armors;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.status_controller;
import star.treasure;

import star.species_database;
import star.networked_animator_lua_bindings;
import star.entity_lua_bindings;
import star.songbook_lua_bindings;
import star.behavior_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.config_lua_bindings;
import star.status_controller_lua_bindings;

import star.songbook;
import star.armor_wearer;
import star.tool_user;
import star.entity_splash;

import star.net_compatibility;
import star.static_random;
import star.algorithm;

namespace Star {

std::expected<std::shared_ptr<Npc>, StarException>
Npc::create(Root& rootContext, ByteArray const& netStore, NetCompatibilityRules rules) {
    auto database = rootContext.content().get<NpcDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto variant = (*database)->read_npc_variant(netStore, rules);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    return create(rootContext, std::move(*variant));
}

Npc::Npc(ConstructionKey, Root& rootContext, NpcVariant&& npcVariant)
    : Entity(rootContext),
      netHumanoid_([&rootContext] { return NetHumanoid::create(rootContext); }),
      scriptedAnimator_(rootContext),
      npcVariant_(std::move(npcVariant)),
      scriptComponent_(rootContext) {}

std::expected<std::shared_ptr<Npc>, StarException> Npc::create(Root& rootContext,
                                                               NpcVariant npcVariant) {
    auto creature = std::make_shared<Npc>(ConstructionKey{}, rootContext, std::move(npcVariant));
    if (auto initialized = creature->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return creature;
}

std::expected<void, StarException> Npc::initialize_() {
    auto const& npcVariant = npcVariant_;
    auto wrapper =
        NetHumanoid::create(root(), npcVariant.humanoidIdentity, npcVariant.humanoidParameters,
                            npcVariant.uniqueHumanoidConfig ? npcVariant.humanoidConfig : Json());
    if (!wrapper)
        return std::unexpected(std::move(wrapper.error()));
    appliedHumanoid_ = (*wrapper)->humanoid();
    if (auto added = netHumanoid_.add_net_element(std::move(*wrapper)); !added)
        return std::unexpected(std::move(added.error()));

    disableWornArmor_.set(npcVariant.disableWornArmor);

    emoteState_ = HumanoidEmote::Idle;
    chatMessageUpdated_ = false;

    statusText_.set({});
    displayNametag_.set(false);

    auto assetsResult = this->root().assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = std::move(*assetsResult);

    auto emoteCooldown = assets->json_as<float>("/npcs/npc.config:emoteCooldown");
    if (!emoteCooldown)
        return std::unexpected(std::move(emoteCooldown.error()));
    emoteCooldownTimer_ = GameTimer(*emoteCooldown);
    auto blinkInterval = assets->json_as<Vec2F>("/npcs/npc.config:blinkInterval");
    if (!blinkInterval)
        return std::unexpected(std::move(blinkInterval.error()));
    blinkInterval_ = std::move(*blinkInterval);

    auto indicatorOffset = assets->json_as<Vec2F>("/quests/quests.config:defaultIndicatorOffset");
    if (!indicatorOffset)
        return std::unexpected(std::move(indicatorOffset.error()));
    questIndicatorOffset_ = std::move(*indicatorOffset);

    if (npcVariant.overrides) {
        auto modeName = npcVariant.overrides.get<String>("clientEntityMode", "ClientSlaveOnly");
        if (!modeName)
            return std::unexpected(std::move(modeName.error()));
        auto mode = enum_value<CLIENT_ENTITY_MODE_NAMES>(*modeName);
        if (!mode)
            return std::unexpected(std::move(mode.error()));
        clientEntityMode_ = *mode;
    }

    isInteractive_.set(false);

    shifting_.set(false);
    damageOnTouch_.set(false);

    dropPools_.set(npcVariant.dropPools);

    set_team(EntityDamageTeam(npcVariant_.damageTeamType, npcVariant_.damageTeam));

    if (auto configured = scriptComponent_.set_scripts(npcVariant_.scripts); !configured)
        return configured;

    scriptComponent_.set_update_delta(npcVariant_.initialScriptDelta);
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto movementSettings = ActorMovementParameters::create(
        json_merge((*body)->default_movement_parameters(), npcVariant_.movementParameters));
    if (!movementSettings)
        return std::unexpected(std::move(movementSettings.error()));
    auto movementParameters = std::move(*movementSettings);
    if (!movementParameters.physicsEffectCategories)
        movementParameters.physicsEffectCategories = StringSet({"npc"});
    auto controller = ActorMovementController::create(this->root(), movementParameters);
    if (!controller)
        return std::unexpected(std::move(controller.error()));
    movementController_ = std::move(*controller);
    auto deathPose = humanoid();
    if (!deathPose)
        return std::unexpected(std::move(deathPose.error()));
    deathParticleBurst_.set((*deathPose)->default_death_particles());

    auto status = StatusController::create(this->root(), npcVariant_.statusControllerSettings);
    if (!status)
        return std::unexpected(std::move(status.error()));
    statusController_ = std::move(*status);
    if (auto configured =
            statusController_->set_persistent_effects("innate", npcVariant_.innateStatusEffects);
        !configured)
        return configured;

    auto speciesDatabase = this->root().content().get<SpeciesDatabase>();
    if (!speciesDatabase)
        return std::unexpected(std::move(speciesDatabase.error()));
    auto speciesInfo = (*speciesDatabase)->species(species());
    if (!speciesInfo)
        return std::unexpected(std::move(speciesInfo.error()));
    auto speciesDefinition = std::move(*speciesInfo);
    if (auto configured =
            statusController_->set_persistent_effects("species",
                                                      speciesDefinition->status_effects());
        !configured)
        return configured;

    statusController_->set_status_property("species", species());
    if (!statusController_->status_property("effectDirectives"))
        statusController_->set_status_property("effectDirectives",
                                               speciesDefinition->effect_directives());

    auto songbook = Songbook::create(this->root(), species());
    if (!songbook)
        return std::unexpected(std::move(songbook.error()));
    songbook_ = std::move(*songbook);

    auto emitter = EffectEmitter::create(this->root());
    if (!emitter)
        return std::unexpected(std::move(emitter.error()));
    effectEmitter_ = std::move(*emitter);

    auto reactionLimit =
        assets->json_as<std::int64_t>("/npcs/npc.config:hitDamageNotificationLimit");
    if (!reactionLimit)
        return std::unexpected(std::move(reactionLimit.error()));
    reactions_.limit = *reactionLimit;

    blinkCooldownTimer_ = GameTimer();

    auto armor = ArmorWearer::create(this->root());
    if (!armor)
        return std::unexpected(std::move(armor.error()));
    armor_ = std::move(*armor);
    auto tools = ToolUser::create(this->root());
    if (!tools)
        return std::unexpected(std::move(tools.error()));
    tools_ = std::move(*tools);

    aggressive_.set(false);

    set_persistent(npcVariant_.persistent);
    set_keep_alive(npcVariant_.keepAlive);

    return setup_net_states_();
}

std::expected<std::shared_ptr<Npc>, StarException>
Npc::create(Root& rootContext, NpcVariant npcVariant, Json const& diskStore) {
    auto creature = create(rootContext, std::move(npcVariant));
    if (!creature)
        return creature;
    if (auto loaded = (*creature)->load_state_(diskStore); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return creature;
}

std::expected<void, StarException> Npc::load_state_(Json const& diskStore) {
    auto movementState = diskStore.get("movementController");
    if (!movementState)
        return std::unexpected(std::move(movementState.error()));
    if (auto loaded = movementController_->load_state(std::move(*movementState)); !loaded)
        return loaded;

    auto statusState = diskStore.get("statusController");
    if (!statusState)
        return std::unexpected(std::move(statusState.error()));
    if (auto loaded = statusController_->disk_load(std::move(*statusState)); !loaded)
        return loaded;

    auto aim = diskStore.get<Vec2F>("aimPosition");
    if (!aim)
        return std::unexpected(std::move(aim.error()));
    auto aimPosition = std::move(*aim);
    xAimPosition_.set(aimPosition[0]);
    yAimPosition_.set(aimPosition[1]);
    auto statePose = humanoid();
    if (!statePose)
        return std::unexpected(std::move(statePose.error()));
    auto stateName = diskStore.get<String>("humanoidState");
    if (!stateName)
        return std::unexpected(std::move(stateName.error()));
    auto state = enum_value<Humanoid::STATE_NAMES>(*stateName);
    if (!state)
        return std::unexpected(std::move(state.error()));
    if (auto updated = (*statePose)->set_state(*state); !updated)
        return updated;

    auto emotePose = humanoid();
    if (!emotePose)
        return std::unexpected(std::move(emotePose.error()));
    auto emoteName = diskStore.get<String>("humanoidEmoteState");
    if (!emoteName)
        return std::unexpected(std::move(emoteName.error()));
    auto emote = enum_value<HUMANOID_EMOTE_NAMES>(*emoteName);
    if (!emote)
        return std::unexpected(std::move(emote.error()));
    if (auto updated = (*emotePose)->set_emote_state(*emote); !updated)
        return updated;

    auto interactive = diskStore.get<bool>("isInteractive");
    if (!interactive)
        return std::unexpected(std::move(interactive.error()));
    isInteractive_.set(std::move(*interactive));
    auto shiftingResult = diskStore.get<bool>("shifting");
    if (!shiftingResult)
        return std::unexpected(std::move(shiftingResult.error()));
    shifting_.set(std::move(*shiftingResult));
    auto damageOnTouchResult = diskStore.get<bool>("damageOnTouch", false);
    if (!damageOnTouchResult)
        return std::unexpected(std::move(damageOnTouchResult.error()));
    damageOnTouch_.set(std::move(*damageOnTouchResult));

    auto emitterState = diskStore.get("effectEmitter");
    if (!emitterState)
        return std::unexpected(std::move(emitterState.error()));
    if (auto loaded = effectEmitter_->from_json(std::move(*emitterState)); !loaded)
        return loaded;

    auto armorState = diskStore.get("armor");
    if (!armorState)
        return std::unexpected(std::move(armorState.error()));
    if (auto loaded = armor_->disk_load(std::move(*armorState)); !loaded)
        return loaded;
    auto toolState = diskStore.get("tools");
    if (!toolState)
        return std::unexpected(std::move(toolState.error()));
    if (auto loaded = tools_->disk_load(std::move(*toolState)); !loaded)
        return loaded;

    auto disableArmor = diskStore.get<bool>("disableWornArmor");
    if (!disableArmor)
        return std::unexpected(std::move(disableArmor.error()));
    disableWornArmor_.set(std::move(*disableArmor));

    auto scriptStorageResult = diskStore.get<JsonObject>("scriptStorage");
    if (!scriptStorageResult)
        return std::unexpected(std::move(scriptStorageResult.error()));
    if (auto written = scriptComponent_.set_script_storage(std::move(*scriptStorageResult));
        !written)
        return written;

    auto savedId = diskStore.opt<String>("uniqueId");
    if (!savedId)
        return std::unexpected(std::move(savedId.error()));
    set_unique_id(std::move(*savedId));
    {
        auto hasTeam = diskStore.contains("team");
        if (!hasTeam)
            return std::unexpected(std::move(hasTeam.error()));
        if (std::move(*hasTeam)) {
            auto teamData = diskStore.get("team");
            if (!teamData)
                return std::unexpected(std::move(teamData.error()));
            auto teamResult = EntityDamageTeam::create(std::move(*teamData));
            if (!teamResult)
                return std::unexpected(std::move(teamResult.error()));
            set_team(std::move(*teamResult));
        }
    }

    auto particleBurst = diskStore.opt<String>("deathParticleBurst");
    if (!particleBurst)
        return std::unexpected(std::move(particleBurst.error()));
    deathParticleBurst_.set(std::move(*particleBurst));

    auto dropPools = diskStore.get<StringList>("dropPools");
    if (!dropPools)
        return std::unexpected(std::move(dropPools.error()));
    dropPools_.set(std::move(*dropPools));

    blinkCooldownTimer_ = GameTimer();

    auto aggressiveResult = diskStore.get<bool>("aggressive");
    if (!aggressiveResult)
        return std::unexpected(std::move(aggressiveResult.error()));
    aggressive_.set(std::move(*aggressiveResult));
    return {};
}

std::expected<Json, StarException> Npc::disk_store() const {
    auto database = this->root().content().get<NpcDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto variantData = (*database)->write_npc_variant_to_json(npcVariant_);
    if (!variantData)
        return variantData;
    auto movementData = movementController_->store_state();
    if (!movementData)
        return movementData;
    auto statusData = statusController_->disk_store();
    if (!statusData)
        return statusData;
    auto armorData = armor_->disk_store();
    if (!armorData)
        return armorData;
    auto toolData = tools_->disk_store();
    if (!toolData)
        return toolData;
    auto currentHumanoid = humanoid();
    if (!currentHumanoid)
        return std::unexpected(std::move(currentHumanoid.error()));
    auto state = enum_name<Humanoid::STATE_NAMES>((*currentHumanoid)->state());
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto emote = enum_name<HUMANOID_EMOTE_NAMES>((*currentHumanoid)->emote_state());
    if (!emote)
        return std::unexpected(std::move(emote.error()));
    auto effects = effectEmitter_->to_json();
    if (!effects)
        return effects;
    auto scriptStorageResult = scriptComponent_.get_script_storage();
    if (!scriptStorageResult)
        return std::unexpected(std::move(scriptStorageResult.error()));
    auto teamData = get_team().to_json();
    if (!teamData)
        return teamData;
    return JsonObject{{"npcVariant", std::move(*variantData)},
                      {"movementController", std::move(*movementData)},
                      {"statusController", std::move(*statusData)},
                      {"armor", std::move(*armorData)},
                      {"tools", std::move(*toolData)},
                      {"aimPosition", json_from_vec2f({xAimPosition_.get(), yAimPosition_.get()})},
                      {"humanoidState", *state},
                      {"humanoidEmoteState", *emote},
                      {"isInteractive", isInteractive_.get()},
                      {"shifting", shifting_.get()},
                      {"damageOnTouch", damageOnTouch_.get()},
                      {"effectEmitter", std::move(*effects)},
                      {"disableWornArmor", disableWornArmor_.get()},
                      {"scriptStorage", std::move(*scriptStorageResult)},
                      {"uniqueId", json_from_optional(unique_id())},
                      {"team", std::move(*teamData)},
                      {"deathParticleBurst", json_from_optional(deathParticleBurst_.get())},
                      {"dropPools", dropPools_.get().transformed(Construct<Json>())},
                      {"aggressive", aggressive_.get()}};
}

std::expected<ByteArray, StarException> Npc::net_store(NetCompatibilityRules rules) {
    return this->root().content().get<NpcDatabase>().and_then([this, rules](auto const& database) {
        return database->write_npc_variant(npcVariant_, rules);
    });
}

EntityType Npc::entity_type() const {
    return EntityType::Npc;
}

void Npc::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = npcVariant_.typeName.utf8();
    detail.species = npcVariant_.species.utf8();
    detail.fields.emplace_back("Level", std::format("{}", npcVariant_.level));
    detail.fields.emplace_back("Seed", std::format("{}", npcVariant_.seed));
    add_entity_asset(detail, npcVariant_.origin);
}

ClientEntityMode Npc::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<void, StarException> Npc::init(World& world, EntityId entityId, EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return initialized;

    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    if (auto initialized = statusController_->init(*this, *movementController_); !initialized)
        return initialized;

    if (auto initialized = tools_->init(*this); !initialized)
        return initialized;

    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    if (auto prepared = armor_->setup_humanoid(*std::move(*body), force_nude()); !prepared)
        return std::unexpected(std::move(prepared.error()));

    if (is_master()) {
        if (auto cleared = movementController_->reset_anchor_state(); !cleared)
            return cleared;

        auto itemDatabaseResult = this->root().content().get<ItemDatabase>();
        if (!itemDatabaseResult)
            return std::unexpected(std::move(itemDatabaseResult.error()));
        auto itemDatabase = std::move(*itemDatabaseResult);
        for (auto const& item : npcVariant_.items) {
            if (auto assigned = set_item_slot_(item.first, item.second); !assigned)
                return std::unexpected(std::move(assigned.error()));
        }
        auto npcCallbacks = make_npc_callbacks_();
        if (!npcCallbacks)
            return std::unexpected(std::move(npcCallbacks.error()));
        if (auto installed = scriptComponent_.add_callbacks("npc", std::move(*npcCallbacks));
            !installed)
            return installed;

        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return npcVariant_.scriptConfig.query(name, def);
            });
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

        auto statusCallbacks = lua_bindings::make_status_controller_callbacks(*statusController_);
        if (!statusCallbacks)
            return std::unexpected(std::move(statusCallbacks.error()));
        if (auto installed = scriptComponent_.add_callbacks("status", std::move(*statusCallbacks));
            !installed)
            return installed;

        auto behaviorCallbacks = lua_bindings::make_behavior_callbacks(this->root(), behaviors_);
        if (!behaviorCallbacks)
            return std::unexpected(std::move(behaviorCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("behavior", std::move(*behaviorCallbacks));
            !installed)
            return installed;

        auto songbookCallbacks = lua_bindings::make_songbook_callbacks(*songbook_);
        if (!songbookCallbacks)
            return std::unexpected(std::move(songbookCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("songbook", std::move(*songbookCallbacks));
            !installed)
            return installed;

        if (auto bound = bind_actor_animator_(); !bound)
            return bound;

        if (auto installed = scriptComponent_.add_actor_movement_callbacks(*movementController_);
            !installed)
            return installed;

        if (auto invoked = recover_lua_script_error(scriptComponent_.init(world, *this)); !invoked)
            return invoked;
    }
    if (world.is_client()) {
        if (auto bound = bind_presentation_animator_(); !bound)
            return bound;

        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return npcVariant_.scriptConfig.query(name, def);
            });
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

    if (auto result = update_humanoid_directives_(); !result)
        return result;
    return humanoid().and_then([](auto const& pose) { return pose->prepare_animator_pose(); });
}

std::expected<void, StarException> Npc::uninit() {
    if (is_master()) {
        if (auto cleared = movementController_->reset_anchor_state(); !cleared)
            return cleared;

        if (auto invoked = recover_lua_script_error(scriptComponent_.uninit()); !invoked)
            return invoked;

        for (std::string_view group :
             {"npc", "config", "entity", "status", "behavior", "songbook", "animator"}) {
            if (auto removed = scriptComponent_.remove_callbacks(group); !removed)
                return std::unexpected(std::move(removed.error()));
        }
        if (!scriptComponent_.initialized())
            actorCallbackHumanoid_.reset();

        if (auto removed = scriptComponent_.remove_actor_movement_callbacks(); !removed)
            return removed;
    }
    {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (currentWorld->get().is_client()) {
            if (auto invoked = recover_lua_script_error(scriptedAnimator_.uninit()); !invoked)
                return invoked;

            if (auto removed = scriptedAnimator_.remove_callbacks("animationConfig"); !removed)
                return std::unexpected(std::move(removed.error()));
            if (!scriptedAnimator_.initialized())
                presentationCallbackHumanoid_.reset();

            for (std::string_view group : {"config", "entity"}) {
                if (auto removed = scriptedAnimator_.remove_callbacks(group); !removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    }
    if (auto stopped = tools_->uninit(); !stopped)
        return stopped;

    if (auto stopped = statusController_->uninit(); !stopped)
        return stopped;

    movementController_->uninit();
    return Entity::uninit();
}

std::expected<void, StarException> Npc::enable_interpolation(float extrapolationHint) {
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> Npc::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

Vec2F Npc::position() const {
    return movementController_->position();
}

RectF Npc::meta_bound_box() const {
    return RectF(-4, -4, 4, 4);
}

std::expected<Vec2F, StarException> Npc::mouth_offset(bool ignoreAdjustments) const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->mouth_offset(ignoreAdjustments);
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::feet_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->feet_offset();
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::head_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->head_armor_offset();
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::chest_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->chest_armor_offset();
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::back_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->back_armor_offset();
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::legs_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->legs_armor_offset();
    if (!offset)
        return offset;
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

RectF Npc::collision_area() const {
    return movementController_->collision_poly().bounding_box();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Npc::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    // client-side npcs error nearby vanilla NPC scripts because callScriptedEntity
    // for now, scrungle the collision poly to avoid their queries. hacky :(
    {
        bool useNetworkPoly = static_cast<bool>(npcVariant_.overrides);
        if (useNetworkPoly) {
            auto overrideNetPolyResult = npcVariant_.overrides.get<bool>("overrideNetPoly", false);
            if (!overrideNetPolyResult)
                return std::unexpected(std::move(overrideNetPolyResult.error()));
            useNetworkPoly = static_cast<bool>(std::move(*overrideNetPolyResult));
        }
        if (useNetworkPoly) {
            if (auto mode = entity_mode()) {
                if (auto owner = connection_for_entity(entity_id());
                    *mode == EntityMode::Master && owner && *owner != SERVER_CONNECTION_ID) {
                    PolyF poly = movementController_->collision_poly();
                    movementController_->set_collision_poly({{0.0f, -3.402823466e+38F}});
                    auto result = netGroup_.write_net_state(fromVersion, rules);
                    movementController_->set_collision_poly(poly);
                    return result;
                }
            }
        }
    }

    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException>
Npc::read_net_state(ByteArray const& data, float interpolationTime, NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<String, StarException> Npc::description() const {
    return npcVariant_.description.value_or("Some funny looking person");
}

String Npc::species() const {
    return npcVariant_.humanoidIdentity.species;
}

Gender Npc::gender() const {
    return npcVariant_.humanoidIdentity.gender;
}

String Npc::npc_type() const {
    return npcVariant_.typeName;
}

std::expected<Json, StarException> Npc::script_config_parameter(String const& parameterName,
                                                                Json const& defaultValue) const {
    return npcVariant_.scriptConfig.query(parameterName, defaultValue);
}

std::expected<std::optional<HitType>, StarException>
Npc::query_hit(DamageSource const& source) const {
    if (!in_world() || !(Npc::health() > 0.f) || statusController_->invulnerable())
        return {};

    {
        auto shieldHit = tools_->query_shield_hit(source);
        if (!shieldHit)
            return std::unexpected(std::move(shieldHit.error()));
        if (std::move(*shieldHit))
            return HitType::ShieldHit;
    }

    {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto intersects = source.intersects_with_poly(currentWorld->get().geometry(),
                                                      movementController_->collision_body());
        if (!intersects)
            return std::unexpected(std::move(intersects.error()));
        if (std::move(*intersects))
            return HitType::Hit;
    }

    return {};
}

std::expected<std::optional<PolyF>, StarException> Npc::hit_poly() const {
    return movementController_->collision_body();
}

std::expected<List<DamageNotification>, StarException>
Npc::apply_damage(DamageRequest const& damage) {
    if (!in_world())
        return {};

    auto notifications = statusController_->apply_damage_request(damage);
    if (!notifications)
        return notifications;

    if (reactions_.pending < reactions_.limit) {
        if (auto response = ActorDamageResponse::prepare(*notifications)) {
            if (auto result = response->notify(scriptComponent_, damage); !result)
                return std::unexpected(std::move(result.error()));
            ++reactions_.pending;
        }
    }

    return notifications;
}

std::expected<List<DamageNotification>, StarException> Npc::self_damage_notifications() {
    return statusController_->pull_self_damage_notifications();
}

std::expected<bool, StarException> Npc::should_destroy() const {
    auto result = recover_lua_script_error(scriptComponent_.invoke<bool>("shouldDie"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result)
        return **result;
    return !(Npc::health() > 0.f) || scriptComponent_.error();
}

std::expected<void, StarException>
Npc::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    auto invoked = recover_lua_script_error(scriptComponent_.invoke("die"));
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));

    if (is_master() && !dropPools_.get().empty()) {
        auto treasureDatabaseResult = this->root().content().get<TreasureDatabase>();
        if (!treasureDatabaseResult)
            return std::unexpected(std::move(treasureDatabaseResult.error()));
        auto treasureDatabase = std::move(*treasureDatabaseResult);
        auto dropped = [&]() -> std::expected<void, StarException> {
            {
                auto treasurePool = static_random_from(dropPools_.get(), npcVariant_.seed);
                if (!treasurePool)
                    return std::unexpected(std::move(treasurePool.error()));
                auto treasure =
                    treasureDatabase->create_treasure(treasurePool->get(), npcVariant_.level);
                if (!treasure)
                    return std::unexpected(std::move(treasure.error()));
                for (auto const& treasureItem : std::move(*treasure)) {
                    auto currentWorld = world();
                    if (!currentWorld)
                        return std::unexpected(std::move(currentWorld.error()));
                    auto drop =
                        ItemDrop::create_randomized_drop(this->root(), treasureItem, position());
                    if (!drop)
                        return std::unexpected(std::move(drop.error()));
                    if (auto added = currentWorld->get().add_entity(std::move(*drop)); !added)
                        return added;
                }
            }
            return {};
        }();
        if (!dropped) {
            auto const& e = dropped.error();
            if (auto logged =
                    this->root()
                        .logger()
                        .warn_exception(Star::format("Failed to create treasure for NPC '{}'",
                                                     npc_type()),
                                        ExceptionDiagnostic(e));
                !logged)
                return logged;
        }
    }

    if (renderCallback && deathParticleBurst_.get()) {
        auto body = humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        auto particles = (*body)->particles(*deathParticleBurst_.get());
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        if (auto added = renderCallback->get().add_particles(std::move(*particles), position());
            !added)
            return added;
    }

    songbook_->stop();
    return {};
}

std::expected<void, StarException> Npc::damaged_other(DamageNotification const& damage) {
    if (in_world() && is_master())
        statusController_->damaged_other(damage);
    return {};
}

std::expected<void, StarException> Npc::update(float dt, std::uint64_t) {
    return ActorSystem::update(*this, dt);
}

std::uint64_t Npc::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::uint64_t Npc::equipment_revision() const noexcept {
    return tools_->equipment_revision() + armor_->equipment_revision();
}

std::expected<void, StarException> Npc::collect_render_events(RenderCallback& renderCallback) {
    if (auto added = renderCallback.add_particles(humanoidDynamicTarget_.pull_new_particles());
        !added)
        return added;
    if (auto added = renderCallback.add_audios(humanoidDynamicTarget_.pull_new_audios()); !added)
        return added;
    if (auto added = renderCallback.add_particles(statusController_->pull_new_particles()); !added)
        return added;
    if (auto added = renderCallback.add_audios(statusController_->pull_new_audios()); !added)
        return added;

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto splash =
        npcVariant_.splashConfig.generate_particles(position(), movementController_->velocity(),
                                                    currentWorld->get());
    if (!splash)
        return std::unexpected(std::move(splash.error()));
    if (auto submitted = renderCallback.add_particles(std::move(*splash)); !submitted)
        return submitted;
    if (auto collected = effectEmitter_->collect_render_events(renderCallback); !collected)
        return collected;

    if (auto collected = songbook_->collect_render_events(renderCallback); !collected)
        return collected;
    return tools_->collect_render_events(renderCallback);
}

std::expected<void, StarException> Npc::update_humanoid_directives_() {
    DirectivesGroup directives;
    Vec2F scale = Vec2F::filled(1.f);
    for (auto const& entry : statusController_->parent_directives().list()) {
        auto extracted = Humanoid::extract_scale_from_directives(entry);
        if (!extracted)
            return std::unexpected(std::move(extracted.error()));
        scale = scale.piecewise_multiply(extracted->first);
        directives.append(extracted->second);
    }
    auto pose = humanoid();
    if (!pose)
        return std::unexpected(std::move(pose.error()));
    (*pose)->set_scale(scale);
    presentationHumanoidDirectives_ = std::move(directives);
    return {};
}

std::expected<void, StarException> Npc::render(RenderCallback& renderCallback) {
    auto renderLayer = RENDER_LAYER_NPC;
    auto anchor = movementController_->entity_anchor();
    if (auto loungeAnchor = anchor ? as_ref<LoungeAnchor>(*anchor) : std::nullopt)
        renderLayer = loungeAnchor->get().loungeRenderLayer;
    AssetRenderScope rendering(entity_render_context(*this, renderLayer));

    auto interpolation = renderCallback.presentation().interpolation();
    auto pose = humanoid();
    if (!pose)
        return std::unexpected(std::move(pose.error()));
    if (auto setup = tools_->setup_humanoid_hand_item_drawables(**pose, interpolation); !setup)
        return setup;
    auto drawables = (*pose)->render(true, true, interpolation);
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));

    auto status = statusController_->layered_drawables(interpolation);
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (!status->back.empty()) {
        if (auto submitted = renderCallback.add_drawables(std::move(status->back), renderLayer);
            !submitted)
            return submitted;
    }
    auto origin = position();
    auto const& directives = presentationHumanoidDirectives_;
    if (directives.empty()) {
        if (auto submitted =
                renderCallback.add_drawables(std::move(*drawables), renderLayer, origin);
            !submitted)
            return submitted;
    } else {
        std::shared_ptr<ImageMetadataDatabase const> metadata;
        for (auto& drawable : *drawables) {
            drawable.translate(origin);
            if (drawable.is_image()) {
                if (!metadata) {
                    auto database = root().content().get<ImageMetadataDatabase>();
                    if (!database)
                        return std::unexpected(std::move(database.error()));
                    metadata = std::move(*database);
                }
                if (auto applied =
                        drawable.image_part().add_directives_group(*metadata, directives, true);
                    !applied)
                    return std::unexpected(std::move(applied.error()));
            }
            if (auto submitted = renderCallback.add_drawable(std::move(drawable), renderLayer);
                !submitted)
                return submitted;
        }
    }

    if (auto submitted = renderCallback.add_drawables(std::move(status->front), renderLayer);
        !submitted)
        return submitted;

    if (auto rendered = tools_->render(renderCallback, shifting_.get(), renderLayer); !rendered)
        return rendered;

    auto aim = aim_position();
    if (!aim)
        return std::unexpected(std::move(aim.error()));
    auto previewInRange = in_tool_range();
    if (!previewInRange)
        return std::unexpected(std::move(previewInRange.error()));
    auto previews = tools_->render_object_previews(*aim, walking_direction(), *previewInRange,
                                                   favorite_color());
    if (!previews)
        return std::unexpected(std::move(previews.error()));
    return renderCallback.add_drawables(std::move(*previews), renderLayer);
}

std::expected<void, StarException> Npc::render_light_sources(RenderCallback& renderCallback) {
    auto lights = presentation_light_sources_(renderCallback);
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    return renderCallback.add_light_sources(*lights);
}

void Npc::set_position(Vec2F const& pos) {
    reset_presentation();
    movementController_->set_position(pos);
}

std::expected<float, StarException> Npc::max_health() const {
    auto maximum = statusController_->resource_max("health");
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    if (!*maximum)
        return std::unexpected(NpcException("Health resource has no maximum"));
    return **maximum;
}

float Npc::health() const {
    return statusController_->actor_resource(StatusController::ActorResource::Health);
}

DamageBarType Npc::damage_bar() const {
    return DamageBarType::Default;
}

std::expected<List<Drawable>, StarException> Npc::portrait(PortraitMode mode) const {
    AssetRenderScope rendering(entity_render_context(*this));
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    return (*body)->render_portrait(mode);
}

std::expected<String, StarException> Npc::name() const {
    return npcVariant_.humanoidIdentity.name;
}

std::optional<String> Npc::status_text() const {
    return statusText_.get();
}

bool Npc::display_nametag() const {
    return displayNametag_.get();
}

std::expected<Vec3B, StarException> Npc::nametag_color() const {
    return npcVariant_.nametagColor;
}

std::expected<Vec2F, StarException> Npc::nametag_origin() const {
    return mouth_position(false);
}

std::expected<String, StarException> Npc::nametag() const {
    return name();
}

bool Npc::aggressive() const {
    return aggressive_.get();
}

std::expected<std::optional<LuaValue>, StarException>
Npc::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    return recover_lua_script_error(scriptComponent_.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Npc::eval_script(String const& code) {
    return recover_lua_script_error(scriptComponent_.eval(code));
}

std::expected<Vec2F, StarException> Npc::get_absolute_position_(Vec2F relativePosition) const {
    {
        auto body = humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        if ((*body)->facing_direction() == Direction::Left)
            relativePosition[0] *= -1;
    }
    return movementController_->position() + relativePosition;
}

std::expected<LuaCallbacks, StarException> Npc::make_npc_callbacks_() {
    LuaCallbacks callbacks;

    if (auto registered = callbacks.register_callback("toAbsolutePosition",
                                                      [this](Vec2F const& p) {
                                                          return get_absolute_position_(p);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("species", [this]() { return npcVariant_.species; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("gender",
                                        [this]() -> std::expected<String, StarException> {
                                            auto body = humanoid();
                                            if (!body)
                                                return std::unexpected(std::move(body.error()));
                                            return enum_name<GENDER_NAMES>(
                                                       (*body)->identity().gender)
                                                .transform([](auto const& genderName) {
                                                    return String(genderName);
                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("humanoidIdentity",
                                        [this]() -> std::expected<Json, StarException> {
                                            auto body = humanoid();
                                            if (!body)
                                                return std::unexpected(std::move(body.error()));
                                            return (*body)->identity().to_json();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHumanoidIdentity",
                                              [this](Json const& id)
                                                  -> std::expected<void, StarException> {
                                                  auto identity = HumanoidIdentity::create(id);
                                                  if (!identity)
                                                      return std::unexpected(
                                                          std::move(identity.error()));
                                                  return set_identity(std::move(*identity));
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHumanoidParameter",
                                              [this](String key, std::optional<Json> value)
                                                  -> std::expected<void, StarException> {
                                                  return set_humanoid_parameter(std::move(key),
                                                                                std::move(value));
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getHumanoidParameter",
                                        [this](String key) -> std::optional<Json> {
                                            return get_humanoid_parameter(std::move(key));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHumanoidParameters",
                                              [this](JsonObject parameters)
                                                  -> std::expected<void, StarException> {
                                                  return set_humanoid_parameters(
                                                      std::move(parameters));
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("getHumanoidParameters",
                                                      [this]() -> JsonObject {
                                                          return get_humanoid_parameters();
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("refreshHumanoidParameters",
                                        [this]() -> std::expected<void, StarException> {
                                            return refresh_humanoid_parameters_();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("humanoidConfig",
                                        [this](bool withOverrides)
                                            -> std::expected<Json, StarException> {
                                            auto body = humanoid();
                                            if (!body)
                                                return std::unexpected(std::move(body.error()));
                                            return (*body)->humanoid_config(withOverrides);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("bodyDirectives",
                                        [this]() { return identity().bodyDirectives; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setBodyDirectives",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_body_directives(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("emoteDirectives",
                                        [this]() { return identity().emoteDirectives; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setEmoteDirectives",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_emote_directives(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hairGroup", [this]() { return identity().hairGroup; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHairGroup",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_hair_group(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hairType", [this]() { return identity().hairType; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHairType",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_hair_type(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hairDirectives",
                                        [this]() { return identity().hairDirectives; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setHairDirectives",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_hair_directives(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("facialHairGroup",
                                        [this]() { return identity().facialHairGroup; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setFacialHairGroup",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_facial_hair_group(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialHairType",
                                        [this]() { return identity().facialHairType; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setFacialHairType",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_facial_hair_type(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("facialHairDirectives",
                                        [this]() { return identity().facialHairDirectives; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setFacialHairDirectives",
                                              [this](String const& str)
                                                  -> std::expected<void, StarException> {
                                                  return set_facial_hair_directives(str);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("hair",
                                        [this]() {
                                            HumanoidIdentity const& humanoidIdentity = identity();
                                            return lua_tuple_return(humanoidIdentity.hairGroup,
                                                                    humanoidIdentity.hairType,
                                                                    humanoidIdentity
                                                                        .hairDirectives);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("facialHair",
                                        [this]() {
                                            HumanoidIdentity const& humanoidIdentity = identity();
                                            return lua_tuple_return(humanoidIdentity
                                                                        .facialHairGroup,
                                                                    humanoidIdentity.facialHairType,
                                                                    humanoidIdentity
                                                                        .facialHairDirectives);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("facialMask",
                                        [this]() {
                                            HumanoidIdentity const& humanoidIdentity = identity();
                                            return lua_tuple_return(humanoidIdentity
                                                                        .facialMaskGroup,
                                                                    humanoidIdentity.facialMaskType,
                                                                    humanoidIdentity
                                                                        .facialMaskDirectives);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setFacialHair",
                                              [this](std::optional<String> const& group,
                                                     std::optional<String> const& type,
                                                     std::optional<String> const& directives)
                                                  -> std::expected<void, StarException> {
                                                  if (group && type && directives) {
                                                      if (auto updated =
                                                              set_facial_hair(*group, *type,
                                                                              *directives);
                                                          !updated)
                                                          return updated;

                                                  } else {
                                                      if (group) {
                                                          if (auto updated =
                                                                  set_facial_hair_group(*group);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (type) {
                                                          if (auto updated =
                                                                  set_facial_hair_type(*type);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (directives) {
                                                          if (auto updated =
                                                                  set_facial_hair_directives(
                                                                      *directives);
                                                              !updated)
                                                              return updated;
                                                      }
                                                  }
                                                  return {};
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setFacialMask",
                                              [this](std::optional<String> const& group,
                                                     std::optional<String> const& type,
                                                     std::optional<String> const& directives)
                                                  -> std::expected<void, StarException> {
                                                  if (group && type && directives) {
                                                      if (auto updated =
                                                              set_facial_mask(*group, *type,
                                                                              *directives);
                                                          !updated)
                                                          return updated;

                                                  } else {
                                                      if (group) {
                                                          if (auto updated =
                                                                  set_facial_mask_group(*group);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (type) {
                                                          if (auto updated =
                                                                  set_facial_mask_type(*type);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (directives) {
                                                          if (auto updated =
                                                                  set_facial_mask_directives(
                                                                      *directives);
                                                              !updated)
                                                              return updated;
                                                      }
                                                  }
                                                  return {};
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setHair",
                                              [this](std::optional<String> const& group,
                                                     std::optional<String> const& type,
                                                     std::optional<String> const& directives)
                                                  -> std::expected<void, StarException> {
                                                  if (group && type && directives) {
                                                      if (auto updated =
                                                              set_hair(*group, *type, *directives);
                                                          !updated)
                                                          return updated;

                                                  } else {
                                                      if (group) {
                                                          if (auto updated = set_hair_group(*group);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (type) {
                                                          if (auto updated = set_hair_type(*type);
                                                              !updated)
                                                              return updated;
                                                      }
                                                      if (directives) {
                                                          if (auto updated =
                                                                  set_hair_directives(*directives);
                                                              !updated)
                                                              return updated;
                                                      }
                                                  }
                                                  return {};
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("description", [this]() { return description(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setDescription",
                                                      [this](String const& description) {
                                                          set_description(description);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("name", [this]() { return name(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setName",
                                              [this](String const& name)
                                                  -> std::expected<void, StarException> {
                                                  return set_name(name);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setSpecies",
                                              [this](String const& species)
                                                  -> std::expected<void, StarException> {
                                                  return set_species(species);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("imagePath", [this]() { return identity().imagePath; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setImagePath",
                                              [this](std::optional<String> const& imagePath)
                                                  -> std::expected<void, StarException> {
                                                  return set_image_path(imagePath);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setGender",
                                              [this](String const& gender)
                                                  -> std::expected<void, StarException> {
                                                  auto parsedGender =
                                                      enum_value<GENDER_NAMES>(gender);
                                                  if (!parsedGender)
                                                      return std::unexpected(
                                                          std::move(parsedGender.error()));
                                                  return set_gender(*parsedGender);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("personality",
                                        [this]() {
                                            return json_from_personality(identity().personality);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_image_callback("setPersonality",
                                              [this](Json const& personalityConfig)
                                                  -> std::expected<void, StarException> {
                                                  Personality newPersonality =
                                                      identity().personality;
                                                  if (auto parsed =
                                                          parse_personality(newPersonality,
                                                                            personalityConfig);
                                                      !parsed)
                                                      return std::unexpected(
                                                          std::move(parsed.error()));

                                                  return set_personality(newPersonality);
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("favoriteColor", [this]() { return favorite_color(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setFavoriteColor",
                                        [this](Color color) -> std::expected<void, StarException> {
                                            return set_favorite_color(color);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("npcType", [this]() { return npc_type(); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("seed", [this]() { return npcVariant_.seed; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("level", [this]() { return npcVariant_.level; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("dropPools", [this]() { return dropPools_.get(); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setDropPools",
                                                      [this](StringList const& dropPools) {
                                                          dropPools_.set(dropPools);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("energy",
                                        [this]() {
                                            return statusController_->actor_resource(
                                                StatusController::ActorResource::Energy);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("maxEnergy",
                                        [this]() {
                                            return statusController_->resource_max("energy");
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("say",
                                   [this](String line, std::optional<StringMap<String>> const& tags,
                                          Json const& config)
                                       -> std::expected<bool, StarException> {
                                       if (tags)
                                           line = line.replace_tags(*tags, false);

                                       if (!line.empty()) {
                                           if (auto added = add_chat_message_(line, config); !added)
                                               return std::unexpected(std::move(added.error()));

                                           return true;
                                       }

                                       return false;
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("sayPortrait",
                                        [this](String line, String portrait,
                                               std::optional<StringMap<String>> const& tags,
                                               Json const& config)
                                            -> std::expected<bool, StarException> {
                                            if (tags)
                                                line = line.replace_tags(*tags, false);

                                            if (!line.empty()) {
                                                if (auto added =
                                                        add_chat_message_(line, config, portrait);
                                                    !added)
                                                    return std::unexpected(
                                                        std::move(added.error()));

                                                return true;
                                            }

                                            return false;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("emote",
                                        [this](String const& arg1)
                                            -> std::expected<void, StarException> {
                                            return enum_value<HUMANOID_EMOTE_NAMES>(arg1).and_then(
                                                [this](auto const& emote) {
                                                    return add_emote_(emote);
                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("dance",
                                                      [this](std::optional<String> const& name) {
                                                          return set_dance_(name);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setInteractive",
                                                      [this](bool interactive) {
                                                          isInteractive_.set(interactive);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setLounging",
                                   [this](EntityId loungeableEntityId,
                                          std::optional<std::size_t> maybeAnchorIndex)
                                       -> std::expected<bool, StarException> {
                                       std::size_t anchorIndex = maybeAnchorIndex.value_or(0);
                                       auto currentWorld = world();
                                       if (!currentWorld)
                                           return std::unexpected(std::move(currentWorld.error()));
                                       auto loungeableEntity =
                                           currentWorld->get().get<LoungeableEntity>(
                                               loungeableEntityId);
                                       {
                                           bool occupiedOrInvalid = static_cast<bool>(
                                               !loungeableEntity ||
                                               anchorIndex >= loungeableEntity->anchor_count());
                                           if (!occupiedOrInvalid) {
                                               auto occupants =
                                                   loungeableEntity->entities_lounging_in(
                                                       anchorIndex);
                                               if (!occupants)
                                                   return std::unexpected(
                                                       std::move(occupants.error()));
                                               occupiedOrInvalid = static_cast<bool>(
                                                   !std::move(*occupants).empty());
                                           }
                                           bool unavailable = static_cast<bool>(occupiedOrInvalid);
                                           if (!unavailable) {
                                               auto anchor =
                                                   loungeableEntity->lounge_anchor(anchorIndex);
                                               if (!anchor)
                                                   return std::unexpected(
                                                       std::move(anchor.error()));
                                               unavailable = static_cast<bool>(!std::move(*anchor));
                                           }
                                           if (unavailable)
                                               return false;
                                       }

                                       if (auto updated = movementController_->set_anchor_state(
                                               {loungeableEntityId, anchorIndex});
                                           !updated)
                                           return std::unexpected(std::move(updated.error()));

                                       return true;
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("resetLounging",
                                        [this]() -> std::expected<void, StarException> {
                                            return movementController_->reset_anchor_state();
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("isLounging",
                                                      [this]() {
                                                          return is<LoungeAnchor>(
                                                              movementController_->entity_anchor());
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("loungingIn",
                                                      [this]() -> std::optional<EntityId> {
                                                          auto loungingState = lounging_in();
                                                          if (loungingState)
                                                              return loungingState
                                                                  .value_or(EntityAnchorState{})
                                                                  .entityId;
                                                          else
                                                              return {};
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setOfferedQuests",
                                        [this](std::optional<JsonArray> const& offeredQuests)
                                            -> std::expected<void, StarException> {
                                            List<QuestArcDescriptor> parsed;
                                            if (offeredQuests) {
                                                parsed.reserve(offeredQuests->size());
                                                for (auto const& quest : *offeredQuests) {
                                                    auto arc = QuestArcDescriptor::from_json(root(),
                                                                                             quest);
                                                    if (!arc)
                                                        return std::unexpected(
                                                            std::move(arc.error()));
                                                    parsed.push_back(std::move(*arc));
                                                }
                                            }
                                            offeredQuests_.set(std::move(parsed));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setTurnInQuests",
                                        [this](std::optional<StringList> const& turnInQuests) {
                                            turnInQuests_.set(StringSet::from(
                                                turnInQuests.value_or(StringList{})));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_image_callback("setItemSlot",
                                              [this](String const& slot, Json const& itemDescriptor)
                                                  -> std::expected<Json, StarException> {
                                                  auto descriptor =
                                                      ItemDescriptor::create(itemDescriptor);
                                                  if (!descriptor)
                                                      return std::unexpected(
                                                          std::move(descriptor.error()));
                                                  return set_item_slot_(slot,
                                                                        std::move(*descriptor));
                                              });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("getItemSlot",
                                   [this](
                                       String const& entry) -> std::expected<Json, StarException> {
                                       {
                                           auto slot =
                                               maybe_enum_value<EQUIPMENT_SLOT_NAMES>(entry);
                                           if (!slot)
                                               return std::unexpected(std::move(slot.error()));
                                           if (auto equipmentSlot = std::move(*slot)) {
                                               return armor_
                                                   ->item_descriptor(
                                                       static_cast<std::uint8_t>(*equipmentSlot))
                                                   .to_json();
                                           } else {
                                               auto isPrimary = entry.equals_ignore_case("primary");
                                               if (!isPrimary)
                                                   return std::unexpected(
                                                       std::move(isPrimary.error()));
                                               if (std::move(*isPrimary))
                                                   return tools_->primary_hand_item_descriptor()
                                                       .to_json();
                                               else {
                                                   auto isAlt = entry.equals_ignore_case("alt");
                                                   if (!isAlt)
                                                       return std::unexpected(
                                                           std::move(isAlt.error()));
                                                   if (std::move(*isAlt))
                                                       return tools_->alt_hand_item_descriptor()
                                                           .to_json();
                                                   else if (npcVariant_.items.contains(entry)) {
                                                       auto itemData = npcVariant_.items.get(entry);
                                                       if (!itemData)
                                                           return std::unexpected(
                                                               std::move(itemData.error()));
                                                       return itemData->get().to_json();
                                                   }
                                               }
                                           }
                                       }

                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("disableWornArmor",
                                        [this](bool disable) { disableWornArmor_.set(disable); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("beginPrimaryFire",
                                                      [this]() { tools_->begin_primary_fire(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("beginAltFire", [this]() { tools_->begin_alt_fire(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("endPrimaryFire", [this]() { tools_->end_primary_fire(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("endAltFire", [this]() { tools_->end_alt_fire(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setShifting",
                                        [this](bool shifting) { shifting_.set(shifting); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("setDamageOnTouch",
                                                      [this](bool damageOnTouch) {
                                                          damageOnTouch_.set(damageOnTouch);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("aimPosition",
                                        [this]() -> std::expected<Json, StarException> {
                                            auto aim = aim_position();
                                            if (!aim)
                                                return std::unexpected(std::move(aim.error()));
                                            return json_from_vec2f(std::move(*aim));
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setAimPosition",
                                   [this](Vec2F const& pos) -> std::expected<void, StarException> {
                                       auto currentWorld = world();
                                       if (!currentWorld)
                                           return std::unexpected(std::move(currentWorld.error()));
                                       auto aimPosition =
                                           currentWorld->get().geometry().diff(pos, position());
                                       xAimPosition_.set(aimPosition[0]);
                                       yAimPosition_.set(aimPosition[1]);
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDeathParticleBurst",
                                        [this](std::optional<String> const& deathParticleBurst) {
                                            deathParticleBurst_.set(deathParticleBurst);
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setStatusText",
                                                      [this](std::optional<String> const& status) {
                                                          statusText_.set(status);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setDisplayNametag",
                                        [this](bool display) { displayNametag_.set(display); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setPersistent",
                                        [this](bool persistent) { set_persistent(persistent); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setKeepAlive",
                                        [this](bool keepAlive) { set_keep_alive(keepAlive); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks
                .register_callback("setDamageTeam",
                                   [this](Json const& team) -> std::expected<void, StarException> {
                                       auto damageTeam = EntityDamageTeam::create(team);
                                       if (!damageTeam)
                                           return std::unexpected(std::move(damageTeam.error()));
                                       set_team(std::move(*damageTeam));
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setAggressive",
                                        [this](bool aggressive) { aggressive_.set(aggressive); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setUniqueId",
                                        [this](std::optional<String> uniqueId) {
                                            if (auto current = maybe_world();
                                                current && !current->get().has_world_permission(
                                                               WorldPermissionType::Build))
                                                return;
                                            set_unique_id(std::move(uniqueId));
                                        });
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

std::expected<void, StarException> Npc::setup_net_states_() {
    if (auto added = netGroup_.add_net_elements({xAimPosition_, yAimPosition_}); !added)
        return added;

    xAimPosition_.set_fixed_point_base(0.0625);
    yAimPosition_.set_fixed_point_base(0.0625);
    xAimPosition_.set_interpolator(lerp<float, float>);
    yAimPosition_.set_interpolator(lerp<float, float>);

    if (auto added = netGroup_.add_net_elements({uniqueIdNetState_,
                                                 teamNetState_,
                                                 humanoidStateNetState_,
                                                 humanoidEmoteStateNetState_,
                                                 humanoidDanceNetState_,
                                                 newChatMessageEvent_,
                                                 chatMessage_,
                                                 chatPortrait_,
                                                 chatConfig_,
                                                 statusText_,
                                                 displayNametag_,
                                                 isInteractive_,
                                                 offeredQuests_,
                                                 turnInQuests_,
                                                 shifting_,
                                                 damageOnTouch_,
                                                 disableWornArmor_,
                                                 deathParticleBurst_,
                                                 dropPools_,
                                                 aggressive_,
                                                 *movementController_,
                                                 *effectEmitter_,
                                                 *statusController_,
                                                 *armor_,
                                                 *tools_});
        !added)
        return added;

    songbook_->set_compatibility_version(6);
    if (auto added = netGroup_.add_net_element(*songbook_); !added)
        return added;

    identityNetState_.set_compatibility_version(10);
    if (auto added = netGroup_.add_net_element(identityNetState_); !added)
        return added;

    refreshedHumanoidParameters_.set_compatibility_version(10);
    if (auto added = netGroup_.add_net_element(refreshedHumanoidParameters_); !added)
        return added;

    netHumanoid_.set_compatibility_version(10);
    if (auto added = netGroup_.add_net_element(netHumanoid_); !added)
        return added;

    scriptedAnimationParameters_.set_compatibility_version(10);
    if (auto added = netGroup_.add_net_element(scriptedAnimationParameters_); !added)
        return added;

    netGroup_.set_needs_store_callback([this] { return set_net_states_(); });
    netGroup_.set_needs_load_callback([this](bool initial) { return get_net_states_(initial); });
    return {};
}

std::expected<void, StarException> Npc::set_net_states_() {
    uniqueIdNetState_.set(unique_id());
    teamNetState_.set(get_team());
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    humanoidStateNetState_.set((*body)->state());
    humanoidEmoteStateNetState_.set((*body)->emote_state());
    humanoidDanceNetState_.set((*body)->dance());

    if (identityUpdated_) {
        identityNetState_.push(npcVariant_.humanoidIdentity);
        identityUpdated_ = false;
    }
    return {};
}

std::expected<void, StarException> Npc::get_net_states_(bool initial) {
    set_unique_id(uniqueIdNetState_.get());
    set_team(teamNetState_.get());
    bool replaced;
    {
        auto body = humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        if (auto state = (*body)->set_state(humanoidStateNetState_.get()); !state)
            return state;
        if (auto emote = (*body)->set_emote_state(humanoidEmoteStateNetState_.get()); !emote)
            return emote;
        if (auto dance = (*body)->set_dance(humanoidDanceNetState_.get()); !dance)
            return dance;

        // The dynamic group switches immediately; the identity and refresh fields
        // may arrive later through interpolation.
        replaced = appliedHumanoid_.owner_before(*body) || body->owner_before(appliedHumanoid_);
        if (replaced) {
            if (auto accepted = accept_replicated_humanoid_(**body); !accepted)
                return accepted;
            appliedHumanoid_ = *body;
        }
        bool refreshed = refreshedHumanoidParameters_.pull_occurred();
        if (identityNetState_.pull_updated() && !initial && !replaced && !refreshed) {
            auto const& next = identityNetState_.get();
            auto const& previous = (*body)->identity();
            if (next.species == previous.species && next.imagePath == previous.imagePath) {
                if (auto applied = (*body)->set_identity(next); !applied)
                    return applied;
                npcVariant_.humanoidIdentity = next;
            }
        }
    }
    if (replaced) {
        if (auto restarted = restart_presentation_animator_(); !restarted)
            return restarted;
    }

    if (newChatMessageEvent_.pull_occurred() && !initial) {
        chatMessageUpdated_ = true;
        if (chatPortrait_.get().empty()) {
            auto mouth = mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            pendingChatActions_.push_back(SayChatAction{entity_id(), chatMessage_.get(),
                                                        std::move(*mouth), chatConfig_.get()});
        } else {
            auto mouth = mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            pendingChatActions_.push_back(PortraitChatAction{entity_id(), chatPortrait_.get(),
                                                             chatMessage_.get(), std::move(*mouth),
                                                             chatConfig_.get()});
        }
    }
    return {};
}

std::expected<Vec2F, StarException> Npc::mouth_position() const {
    auto offset = mouth_offset(true);
    if (!offset)
        return offset;
    return std::move(*offset) + position();
}

std::expected<Vec2F, StarException> Npc::mouth_position(bool ignoreAdjustments) const {
    auto offset = mouth_offset(ignoreAdjustments);
    if (!offset)
        return offset;
    return std::move(*offset) + position();
}

List<ChatAction> Npc::pull_pending_chat_actions() {
    return std::move(pendingChatActions_);
}

std::expected<void, StarException> Npc::add_chat_message_(String const& message, Json const& config,
                                                          String const& portrait) {
    if (is_slave())
        return std::unexpected(StarException::format("Cannot add a chat message on a slave NPC"));
    chatMessage_.set(message);
    chatPortrait_.set(portrait);
    chatConfig_.set(config);
    chatMessageUpdated_ = true;
    newChatMessageEvent_.trigger();
    if (portrait.empty()) {
        auto mouth = mouth_position();
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        pendingChatActions_.push_back(
            SayChatAction{entity_id(), message, std::move(*mouth), config});
    } else {
        auto mouth = mouth_position();
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        pendingChatActions_.push_back(
            PortraitChatAction{entity_id(), portrait, message, std::move(*mouth), config});
    }
    return {};
}

std::expected<void, StarException> Npc::add_emote_(HumanoidEmote emote) {
    if (is_slave())
        return std::unexpected(StarException::format("Cannot add an emote on a slave NPC"));
    emoteState_ = emote;
    emoteCooldownTimer_.reset();
    return {};
}

std::expected<void, StarException> Npc::set_dance_(std::optional<String> const& danceName) {
    if (is_slave())
        return std::unexpected(StarException::format("Cannot set a dance on a slave NPC"));
    return dance_.set(root(), danceName);
}

bool Npc::is_interactive() const {
    return isInteractive_.get();
}

std::expected<InteractAction, StarException> Npc::interact(InteractRequest const& request) {
    auto result = recover_lua_script_error(
        scriptComponent_.invoke<Json>("interact",
                                      JsonObject{{"sourceId", request.sourceId},
                                                 {"sourcePosition",
                                                  json_from_vec2f(request.sourcePosition)}}));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result || (*result)->is_null())
        return {};
    return interact_action_from_script(**result, entity_id());
}

RectF Npc::interactive_bound_box() const {
    return movementController_->collision_poly().bounding_box();
}

std::optional<EntityAnchorState> Npc::lounging_in() const {
    if (is<LoungeAnchor>(movementController_->entity_anchor()))
        return movementController_->anchor_state();
    return {};
}

QuestOfferSnapshot Npc::offered_quests() const noexcept {
    return offeredQuests_.get();
}

std::expected<StringSet, StarException> Npc::turn_in_quests() const {
    return turnInQuests_.get();
}

std::expected<Vec2F, StarException> Npc::quest_indicator_position() const {
    Vec2F pos = position() + questIndicatorOffset_;
    pos[1] += interactive_bound_box().y_max();
    return pos;
}

std::expected<bool, StarException> Npc::set_item_slot_(String const& slot,
                                                       ItemDescriptor itemDescriptor) {
    auto database = this->root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto createdItem =
        (*database)->item(std::move(itemDescriptor), npcVariant_.level, npcVariant_.seed);
    if (!createdItem)
        return std::unexpected(std::move(createdItem.error()));
    auto item = std::move(*createdItem);

    {
        auto equipmentSlotResult = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(slot);
        if (!equipmentSlotResult)
            return std::unexpected(std::move(equipmentSlotResult.error()));
        if (auto equipmentSlot = std::move(*equipmentSlotResult)) {
            armor_->set_item(static_cast<std::uint8_t>(*equipmentSlot), as<ArmorItem>(item));
        } else {
            auto isPrimary = slot.equals_ignore_case("primary");
            if (!isPrimary)
                return isPrimary;
            if (std::move(*isPrimary)) {
                if (auto updated = tools_->set_items(item, tools_->alt_hand_item()); !updated)
                    return std::unexpected(std::move(updated.error()));

            } else {
                auto isAlt = slot.equals_ignore_case("alt");
                if (!isAlt)
                    return isAlt;
                if (std::move(*isAlt)) {
                    if (auto updated = tools_->set_items(tools_->primary_hand_item(), item);
                        !updated)
                        return std::unexpected(std::move(updated.error()));

                } else
                    return false;
            }
        }
    }

    return true;
}

std::expected<bool, StarException> Npc::can_use_tool_() const {
    auto destroyed = should_destroy();
    if (!destroyed)
        return destroyed;
    bool canUse = !std::move(*destroyed) && !statusController_->tool_usage_suppressed();
    if (canUse) {
        auto anchor = movementController_->entity_anchor();
        if (auto loungeAnchor = anchor ? as_ref<LoungeAnchor>(*anchor) : std::nullopt)
            if (loungeAnchor->get().suppressTools.value_or(loungeAnchor->get().controllable))
                return false;
    }
    return canUse;
}

void Npc::disable_worn_armor_(bool disable) {
    disableWornArmor_.set(disable);
}

std::expected<List<LightSource>, StarException> Npc::light_sources() const {
    return presentation_light_sources_(std::nullopt);
}

std::expected<List<LightSource>, StarException> Npc::presentation_light_sources_(
    std::optional<std::reference_wrapper<RenderCallback>> renderer) const {
    auto const interpolation = renderer ? renderer->get().presentation().interpolation() : 1.f;
    List<LightSource> lights;
    if (auto result = tools_->append_light_sources(lights, renderer); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = statusController_->append_light_sources(lights, interpolation); !result)
        return std::unexpected(std::move(result.error()));

    auto actor = humanoid();
    if (!actor)
        return std::unexpected(std::move(actor.error()));
    auto sample = (*actor)->networked_animator()->get().sample(interpolation);
    if (auto prepared = (*actor)->prepare_animator_pose(sample); !prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto result = sample.append_light_sources(lights); !result)
        return std::unexpected(std::move(result.error()));
    return lights;
}

MessageResponseResult Npc::receive_message(ConnectionId sendingConnection, String const& message,
                                           JsonArray const& args) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto response = recover_lua_script_error(
        scriptComponent_.handle_message(message,
                                        currentWorld->get().connection() == sendingConnection,
                                        args));
    if (!response || *response)
        return response;
    // The script may have changed world membership before declining the message.
    auto fallbackWorld = world();
    if (!fallbackWorld)
        return std::unexpected(std::move(fallbackWorld.error()));
    return statusController_->receive_message(message,
                                              fallbackWorld->get().connection() ==
                                                  sendingConnection,
                                              args);
}

std::expected<Vec2F, StarException> Npc::arm_position(ToolHand hand, Direction facingDirection,
                                                      float armAngle, Vec2F offset) const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    return (*body)->arm_position(hand, facingDirection, armAngle, offset);
}

std::expected<Vec2F, StarException> Npc::hand_offset(ToolHand hand,
                                                     Direction facingDirection) const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    return (*body)->hand_offset(hand, facingDirection);
}

std::expected<Vec2F, StarException> Npc::hand_position(ToolHand hand,
                                                       Vec2F const& handOffset) const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    return (*body)->hand_position(hand, handOffset);
}

std::shared_ptr<Item> Npc::hand_item(ToolHand hand) const {
    if (hand == ToolHand::Primary)
        return tools_->primary_hand_item();
    return tools_->alt_hand_item();
}

std::expected<Vec2F, StarException> Npc::arm_adjustment() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    return (*body)->arm_adjustment();
}

Vec2F Npc::velocity() const {
    return movementController_->velocity();
}

std::expected<Vec2F, StarException> Npc::aim_position() const {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    return currentWorld->get().geometry().xwrap(Vec2F(xAimPosition_.get(), yAimPosition_.get()) +
                                                position());
}

std::expected<float, StarException> Npc::interact_radius() const {
    return 9999;
}

Direction Npc::facing_direction() const {
    return movementController_->facing_direction();
}

Direction Npc::walking_direction() const {
    return movementController_->moving_direction();
}

bool Npc::is_admin() const {
    return false;
}

Color Npc::favorite_color() const {
    return Color::PALETTE_WHITE;
}

std::expected<float, StarException> Npc::beam_gun_radius() const {
    return tools_->beam_gun_radius();
}

std::expected<void, StarException> Npc::add_particles(List<Particle> const&) {
    return {};
}

std::expected<void, StarException> Npc::add_sound(String const&, float, float) {
    return {};
}

std::expected<bool, StarException> Npc::in_tool_range() const {
    return true;
}

std::expected<bool, StarException> Npc::in_tool_range(Vec2F const&) const {
    return true;
}

std::expected<void, StarException>
Npc::add_ephemeral_status_effects(List<EphemeralStatusEffect> const& statusEffects) {
    return statusController_->add_ephemeral_effects(statusEffects);
}

std::expected<ActiveUniqueStatusEffectSummary, StarException>
Npc::active_unique_status_effect_summary() const {
    return statusController_->active_unique_status_effect_summary();
}

std::expected<float, StarException> Npc::power_multiplier() const {
    return statusController_->stat("powerMultiplier");
}

std::expected<bool, StarException> Npc::full_energy() const {
    auto percentage = statusController_->resource_percentage("energy");
    if (!percentage)
        return std::unexpected(std::move(percentage.error()));
    if (!*percentage)
        return std::unexpected(NpcException("Energy resource has no maximum"));
    return **percentage >= 1.0f;
}

std::expected<float, StarException> Npc::energy() const {
    return statusController_->actor_resource(StatusController::ActorResource::Energy);
}

std::expected<bool, StarException> Npc::energy_locked() const {
    return statusController_->resource_locked("energy");
}

std::expected<bool, StarException> Npc::consume_energy(float energy) {
    return statusController_->over_consume_resource("energy", energy);
}

std::expected<void, StarException> Npc::queue_ui_message(String const&) {
    return {};
}

std::expected<bool, StarException> Npc::instrument_playing() {
    return songbook_->instrument_playing();
}

std::expected<void, StarException> Npc::instrument_equipped(String const& instrumentKind) {
    {
        auto canUseTool = can_use_tool_();
        if (!canUseTool)
            return std::unexpected(std::move(canUseTool.error()));
        if (std::move(*canUseTool)) {
            auto mouth = mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            songbook_->keep_alive(instrumentKind, std::move(*mouth));
        }
    }
    return {};
}

std::expected<void, StarException> Npc::interact(InteractAction) {
    return {};
}

std::expected<void, StarException> Npc::add_effect_emitters(StringSet const& emitters) {
    effectEmitter_->add_effect_sources("normal", emitters);
    return {};
}

std::expected<void, StarException> Npc::request_emote(String const& emote) {
    if (!emote.empty()) {
        auto parsedEmote = enum_value<HUMANOID_EMOTE_NAMES>(emote);
        if (!parsedEmote)
            return std::unexpected(std::move(parsedEmote.error()));
        auto state = *parsedEmote;
        if (state != HumanoidEmote::Idle &&
            (emoteState_ == HumanoidEmote::Idle || emoteState_ == HumanoidEmote::Blink))
            return add_emote_(state);
    }
    return {};
}

ActorMovementController& Npc::movement_controller() {
    return *movementController_;
}

StatusController& Npc::status_controller() {
    return *statusController_;
}

Songbook& Npc::songbook() {
    return *songbook_;
}

void Npc::set_camera_focus_entity(std::optional<EntityId> const&) {
    // players only
}

std::expected<void, StarException> Npc::play_emote(HumanoidEmote emote) {
    return add_emote_(emote);
}

std::expected<List<DamageSource>, StarException> Npc::damage_sources() const {
    auto sources = tools_->damage_sources();
    if (!sources)
        return sources;

    auto const& config = npcVariant_.touchDamageConfig;
    if (damageOnTouch_.get() && !config.is_null()) {
        if (!touchDamageTemplate_) {
            auto poly = config.contains("poly");
            if (!poly)
                return std::unexpected(std::move(poly.error()));
            bool usesCollisionPoly = false;
            if (!*poly) {
                auto line = config.contains("line");
                if (!line)
                    return std::unexpected(std::move(line.error()));
                usesCollisionPoly = !*line;
            }
            // Preserve precedence over damageArea without freezing the current shape.
            auto source = [&]() -> std::expected<DamageSource, StarException> {
                if (!usesCollisionPoly)
                    return DamageSource::create(config);
                auto templateConfig = config.set("poly", JsonArray{});
                if (!templateConfig)
                    return std::unexpected(std::move(templateConfig.error()));
                return DamageSource::create(*templateConfig);
            }();
            if (!source)
                return std::unexpected(std::move(source.error()));
            touchDamageTemplate_.emplace(
                TouchDamageTemplate{std::move(*source), usesCollisionPoly});
        }

        auto& touch = sources->emplace_back(touchDamageTemplate_->source);
        if (touchDamageTemplate_->usesCollisionPoly)
            touch.damageArea = fix_inside_out_poly(movementController_->collision_poly());
        if (std::holds_alternative<PolyF>(touch.damageArea))
            std::get<PolyF>(touch.damageArea).rotate(movementController_->rotation());
        touch.damage *= statusController_->stat("powerMultiplier");
    }

    if (!sources->empty()) {
        auto id = entity_id();
        auto team = get_team();
        for (auto& source : *sources) {
            source.sourceEntityId = id;
            source.team = team;
        }
    }
    return sources;
}

std::expected<List<PhysicsForceRegion>, StarException> Npc::force_regions() const {
    return tools_->force_regions();
}

HumanoidIdentity const& Npc::identity() const {
    return npcVariant_.humanoidIdentity;
}

std::expected<void, StarException> Npc::set_identity(HumanoidIdentity identity) {
    auto const& previous = npcVariant_.humanoidIdentity;
    identity.record_image_changes(previous);
    ImageScriptScope native({});
    if (identity.species != previous.species || identity.imagePath != previous.imagePath)
        return replace_humanoid_(std::move(identity));

    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    if (auto applied = (*body)->set_identity(identity); !applied)
        return applied;
    npcVariant_.humanoidIdentity = std::move(identity);
    identityUpdated_ = true;
    return {};
}

std::expected<void, StarException> Npc::set_humanoid_parameter(String key,
                                                               std::optional<Json> value) {
    auto parameters = npcVariant_.humanoidParameters;
    if (value)
        parameters.set(std::move(key), std::move(*value));
    else
        parameters.erase(key);
    return set_humanoid_parameters(std::move(parameters));
}

std::optional<Json> Npc::get_humanoid_parameter(String key) {
    return npcVariant_.humanoidParameters.maybe(key);
}

std::expected<void, StarException> Npc::set_humanoid_parameters(JsonObject parameters) {
    auto element = netHumanoid_.last_net_element();
    if (!element)
        return std::unexpected(std::move(element.error()));
    if (auto applied = element->get().set_humanoid_parameters(parameters); !applied)
        return applied;
    npcVariant_.humanoidParameters = std::move(parameters);
    return {};
}

JsonObject Npc::get_humanoid_parameters() {
    return npcVariant_.humanoidParameters;
}

std::expected<void, StarException> Npc::set_body_directives(String const& directives) {
    auto candidate = identity();
    candidate.bodyDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_emote_directives(String const& directives) {
    auto candidate = identity();
    candidate.emoteDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_hair_group(String const& group) {
    auto candidate = identity();
    candidate.hairGroup = group;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_hair_type(String const& type) {
    auto candidate = identity();
    candidate.hairType = type;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_hair_directives(String const& directives) {
    auto candidate = identity();
    candidate.hairDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_hair_group(String const& group) {
    auto candidate = identity();
    candidate.facialHairGroup = group;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_hair_type(String const& type) {
    auto candidate = identity();
    candidate.facialHairType = type;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_hair_directives(String const& directives) {
    auto candidate = identity();
    candidate.facialHairDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_mask_group(String const& group) {
    auto candidate = identity();
    candidate.facialMaskGroup = group;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_mask_type(String const& type) {
    auto candidate = identity();
    candidate.facialMaskType = type;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_mask_directives(String const& directives) {
    auto candidate = identity();
    candidate.facialMaskDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_hair(String const& group, String const& type,
                                                 String const& directives) {
    auto candidate = identity();
    candidate.hairGroup = group;
    candidate.hairType = type;
    candidate.hairDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_hair(String const& group, String const& type,
                                                        String const& directives) {
    auto candidate = identity();
    candidate.facialHairGroup = group;
    candidate.facialHairType = type;
    candidate.facialHairDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_facial_mask(String const& group, String const& type,
                                                        String const& directives) {
    auto candidate = identity();
    candidate.facialMaskGroup = group;
    candidate.facialMaskType = type;
    candidate.facialMaskDirectives = directives;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_species(String const& species) {
    auto candidate = identity();
    candidate.species = species;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_gender(Gender const& gender) {
    auto candidate = identity();
    candidate.gender = gender;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_personality(Personality const& personality) {
    auto candidate = identity();
    candidate.personality = personality;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_image_path(std::optional<String> const& imagePath) {
    auto candidate = identity();
    candidate.imagePath = imagePath;
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_favorite_color(Color color) {
    auto candidate = identity();
    candidate.color = color.to_rgba();
    return set_identity(std::move(candidate));
}

std::expected<void, StarException> Npc::set_name(String const& name) {
    auto candidate = identity();
    candidate.name = name;
    return set_identity(std::move(candidate));
}

void Npc::set_description(String const& description) {
    npcVariant_.description = description;
}

std::expected<std::shared_ptr<Humanoid>, StarException> Npc::humanoid() const {
    auto element = netHumanoid_.last_net_element();
    if (!element)
        return std::unexpected(std::move(element.error()));
    return element->get().humanoid();
}

std::expected<void, StarException> Npc::refresh_humanoid_parameters_() {
    return replace_humanoid_();
}

std::expected<void, StarException>
Npc::replace_humanoid_(std::optional<HumanoidIdentity> identity) {
    if (is_slave())
        return std::unexpected(StarException("Cannot replace a slave NPC humanoid"));

    auto candidate =
        NetHumanoid::create(root(), identity ? *identity : npcVariant_.humanoidIdentity,
                            npcVariant_.humanoidParameters,
                            npcVariant_.uniqueHumanoidConfig ? npcVariant_.humanoidConfig : Json());
    if (!candidate)
        return std::unexpected(std::move(candidate.error()));
    {
        auto body = (*candidate)->humanoid();
        auto armor = armor_->prepare_humanoid_replacement(*body, force_nude());
        if (!armor)
            return std::unexpected(std::move(armor.error()));
        auto movement = ActorMovementParameters::create(
            json_merge(body->default_movement_parameters(), npcVariant_.movementParameters));
        if (!movement)
            return std::unexpected(std::move(movement.error()));
        if (auto installed =
                netHumanoid_.replace_net_elements(std::move(*candidate),
                                                  [&] {
                                                      return movementController_
                                                          ->reset_base_parameters(*movement);
                                                  });
            !installed)
            return installed;

        armor_->commit_humanoid_replacement(*armor);
        appliedHumanoid_ = body;
        deathParticleBurst_.set(body->default_death_particles());
    }
    if (identity) {
        npcVariant_.humanoidIdentity = std::move(*identity);
        identityUpdated_ = true;
    }
    scriptedAnimationParameters_.clear();
    refreshedHumanoidParameters_.trigger();

    // The new native state is published before Lua runs. A hook may change it
    // again, and a hook failure cannot roll back arbitrary Lua side effects.
    if (scriptComponent_.initialized()) {
        if (auto removed = scriptComponent_.remove_callbacks("animator"); !removed)
            return std::unexpected(std::move(removed.error()));
        if (auto bound = bind_actor_animator_(); !bound)
            return bound;
        if (auto invoked =
                recover_lua_script_error(scriptComponent_.invoke("refreshHumanoidParameters"));
            !invoked)
            return std::unexpected(std::move(invoked.error()));
    }
    return restart_presentation_animator_();
}

std::expected<void, StarException> Npc::accept_replicated_humanoid_(Humanoid& body) {
    auto armor = armor_->prepare_humanoid_replacement(body, force_nude());
    if (!armor)
        return std::unexpected(std::move(armor.error()));
    auto movement = ActorMovementParameters::create(
        json_merge(body.default_movement_parameters(), npcVariant_.movementParameters));
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    auto element = netHumanoid_.last_net_element();
    if (!element)
        return std::unexpected(std::move(element.error()));
    if (auto applied = movementController_->reset_base_parameters(*movement); !applied)
        return applied;

    armor_->commit_humanoid_replacement(*armor);
    npcVariant_.humanoidIdentity = body.identity();
    npcVariant_.humanoidParameters = element->get().humanoid_parameters();
    return {};
}

std::expected<void, StarException> Npc::bind_actor_animator_() {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto callbacks =
        lua_bindings::make_networked_animator_callbacks((*body)->networked_animator()->get());
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    if (auto bound = scriptComponent_.add_callbacks("animator", std::move(*callbacks)); !bound)
        return bound;
    actorCallbackHumanoid_ = std::move(*body);
    return {};
}

std::expected<void, StarException> Npc::bind_presentation_animator_() {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    if (auto scripts = scriptedAnimator_.set_scripts((*body)->animation_scripts()); !scripts)
        return scripts;
    auto callbacks =
        lua_bindings::make_scripted_animator_callbacks((*body)->networked_animator()->get(),
                                                       [this](String const& name,
                                                              Json const& defaultValue) {
                                                           return scriptedAnimationParameters_
                                                               .value(name, defaultValue);
                                                       });
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    if (auto bound = scriptedAnimator_.add_callbacks("animationConfig", std::move(*callbacks));
        !bound)
        return bound;
    presentationCallbackHumanoid_ = std::move(*body);
    return {};
}

std::expected<void, StarException> Npc::restart_presentation_animator_() {
    if (!scriptedAnimator_.initialized() ||
        (!appliedHumanoid_.owner_before(presentationCallbackHumanoid_) &&
         !presentationCallbackHumanoid_.owner_before(appliedHumanoid_)))
        return {};

    if (auto stopped = recover_lua_script_error(scriptedAnimator_.uninit()); !stopped)
        return stopped;
    if (auto removed = scriptedAnimator_.remove_callbacks("animationConfig"); !removed)
        return std::unexpected(std::move(removed.error()));
    if (auto bound = bind_presentation_animator_(); !bound)
        return bound;
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    return recover_lua_script_error(scriptedAnimator_.init(currentWorld->get()));
}

bool Npc::force_nude() const {
    return statusController_->stat_positive("nude");
}

}  // namespace Star
