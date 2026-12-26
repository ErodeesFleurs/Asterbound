import star.inventory_types;
import star.performance;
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
import star.emote_processor;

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
    auto initialized = creature->initialize_();
    if (!initialized)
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

    auto result3 = this->root().assets();
    if (!result3)
        return std::unexpected(std::move(result3.error()));
    auto assets = std::move(*result3);

    auto result4 = assets->json("/npcs/npc.config:emoteCooldown");
    if (!result4)
        return std::unexpected(std::move(result4.error()));
    auto result5 = std::move(*result4).as<float>();
    if (!result5)
        return std::unexpected(std::move(result5.error()));
    emoteCooldownTimer_ = GameTimer(std::move(*result5));
    auto result6 = assets->json("/npcs/npc.config:blinkInterval");
    if (!result6)
        return std::unexpected(std::move(result6.error()));
    auto result7 = result6->as<Vec2F>();
    if (!result7)
        return std::unexpected(std::move(result7.error()));
    blinkInterval_ = std::move(*result7);

    auto result8 = assets->json("/quests/quests.config:defaultIndicatorOffset");
    if (!result8)
        return std::unexpected(std::move(result8.error()));
    auto result9 = result8->as<Vec2F>();
    if (!result9)
        return std::unexpected(std::move(result9.error()));
    questIndicatorOffset_ = std::move(*result9);

    if (npcVariant.overrides) {
        auto result10 = npcVariant.overrides.get<String>("clientEntityMode", "ClientSlaveOnly");
        if (!result10)
            return std::unexpected(std::move(result10.error()));
        auto mode = enum_value<CLIENT_ENTITY_MODE_NAMES>(*result10);
        if (!mode)
            return std::unexpected(std::move(mode.error()));
        clientEntityMode_ = *mode;
    }

    isInteractive_.set(false);

    shifting_.set(false);
    damageOnTouch_.set(false);

    dropPools_.set(npcVariant.dropPools);

    set_team(EntityDamageTeam(npcVariant_.damageTeamType, npcVariant_.damageTeam));

    auto result12 = scriptComponent_.set_scripts(npcVariant_.scripts);
    if (!result12)
        return std::unexpected(std::move(result12.error()));

    scriptComponent_.set_update_delta(npcVariant_.initialScriptDelta);
    auto result13 = humanoid();
    if (!result13)
        return std::unexpected(std::move(result13.error()));
    auto result14 = ActorMovementParameters::create(
        json_merge(std::move(*result13)->default_movement_parameters(),
                   npcVariant_.movementParameters));
    if (!result14)
        return std::unexpected(std::move(result14.error()));
    auto movementParameters = std::move(*result14);
    if (!movementParameters.physicsEffectCategories)
        movementParameters.physicsEffectCategories = StringSet({"npc"});
    auto result15 = ActorMovementController::create(this->root(), movementParameters);
    if (!result15)
        return std::unexpected(std::move(result15.error()));
    movementController_ = std::move(*result15);
    auto result16 = humanoid();
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    deathParticleBurst_.set(std::move(*result16)->default_death_particles());

    auto result17 = StatusController::create(this->root(), npcVariant_.statusControllerSettings);
    if (!result17)
        return std::unexpected(std::move(result17.error()));
    statusController_ = std::move(*result17);
    auto result18 =
        statusController_->set_persistent_effects("innate", npcVariant_.innateStatusEffects);
    if (!result18)
        return std::unexpected(std::move(result18.error()));

    auto result19 = this->root().content().get<SpeciesDatabase>();
    if (!result19)
        return std::unexpected(std::move(result19.error()));
    auto result21 = (*result19)->species(species());
    if (!result21)
        return std::unexpected(std::move(result21.error()));
    auto speciesDefinition = std::move(*result21);
    auto result22 =
        statusController_->set_persistent_effects("species", speciesDefinition->status_effects());
    if (!result22)
        return std::unexpected(std::move(result22.error()));

    statusController_->set_status_property("species", species());
    if (!statusController_->status_property("effectDirectives"))
        statusController_->set_status_property("effectDirectives",
                                               speciesDefinition->effect_directives());

    auto result25 = Songbook::create(this->root(), species());
    if (!result25)
        return std::unexpected(std::move(result25.error()));
    songbook_ = std::move(*result25);

    auto result26 = EffectEmitter::create(this->root());
    if (!result26)
        return std::unexpected(std::move(result26.error()));
    effectEmitter_ = std::move(*result26);

    hitDamageNotificationLimiter_ = 0;
    auto result27 = assets->json("/npcs/npc.config:hitDamageNotificationLimit");
    if (!result27)
        return std::unexpected(std::move(result27.error()));
    auto result28 = std::move(*result27).as<std::int64_t>();
    if (!result28)
        return std::unexpected(std::move(result28.error()));
    hitDamageNotificationLimit_ = std::move(*result28);

    blinkCooldownTimer_ = GameTimer();

    auto result29 = ArmorWearer::create(this->root());
    if (!result29)
        return std::unexpected(std::move(result29.error()));
    armor_ = std::move(*result29);
    auto result30 = ToolUser::create(this->root());
    if (!result30)
        return std::unexpected(std::move(result30.error()));
    tools_ = std::move(*result30);

    aggressive_.set(false);

    set_persistent(npcVariant_.persistent);
    set_keep_alive(npcVariant_.keepAlive);

    auto result31 = setup_net_states_();
    if (!result31)
        return std::unexpected(std::move(result31.error()));
    return {};
}

std::expected<std::shared_ptr<Npc>, StarException>
Npc::create(Root& rootContext, NpcVariant npcVariant, Json const& diskStore) {
    auto creature = create(rootContext, std::move(npcVariant));
    if (!creature)
        return std::unexpected(std::move(creature.error()));
    auto loaded = (*creature)->load_state_(diskStore);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return creature;
}

std::expected<void, StarException> Npc::load_state_(Json const& diskStore) {
    auto result32 = diskStore.get("movementController");
    if (!result32)
        return std::unexpected(std::move(result32.error()));
    auto result33 = movementController_->load_state(std::move(*result32));
    if (!result33)
        return std::unexpected(std::move(result33.error()));

    auto result34 = diskStore.get("statusController");
    if (!result34)
        return std::unexpected(std::move(result34.error()));
    auto result35 = statusController_->disk_load(std::move(*result34));
    if (!result35)
        return std::unexpected(std::move(result35.error()));

    auto result37 = diskStore.get<Vec2F>("aimPosition");
    if (!result37)
        return std::unexpected(std::move(result37.error()));
    auto aimPosition = std::move(*result37);
    xAimPosition_.set(aimPosition[0]);
    yAimPosition_.set(aimPosition[1]);
    auto result38 = humanoid();
    if (!result38)
        return std::unexpected(std::move(result38.error()));
    auto result39 = diskStore.get<String>("humanoidState");
    if (!result39)
        return std::unexpected(std::move(result39.error()));
    auto result40 = enum_value<Humanoid::STATE_NAMES>(*result39);
    if (!result40)
        return std::unexpected(std::move(result40.error()));
    auto result41 = std::move(*result38)->set_state(*result40);
    if (!result41)
        return std::unexpected(std::move(result41.error()));

    auto result42 = humanoid();
    if (!result42)
        return std::unexpected(std::move(result42.error()));
    auto result43 = diskStore.get<String>("humanoidEmoteState");
    if (!result43)
        return std::unexpected(std::move(result43.error()));
    auto result44 = enum_value<HUMANOID_EMOTE_NAMES>(*result43);
    if (!result44)
        return std::unexpected(std::move(result44.error()));
    auto result45 = std::move(*result42)->set_emote_state(*result44);
    if (!result45)
        return std::unexpected(std::move(result45.error()));

    auto result46 = diskStore.get<bool>("isInteractive");
    if (!result46)
        return std::unexpected(std::move(result46.error()));
    isInteractive_.set(std::move(*result46));
    auto result47 = diskStore.get<bool>("shifting");
    if (!result47)
        return std::unexpected(std::move(result47.error()));
    shifting_.set(std::move(*result47));
    auto result48 = diskStore.get<bool>("damageOnTouch", false);
    if (!result48)
        return std::unexpected(std::move(result48.error()));
    damageOnTouch_.set(std::move(*result48));

    auto result49 = diskStore.get("effectEmitter");
    if (!result49)
        return std::unexpected(std::move(result49.error()));
    auto result50 = effectEmitter_->from_json(std::move(*result49));
    if (!result50)
        return std::unexpected(std::move(result50.error()));

    auto result51 = diskStore.get("armor");
    if (!result51)
        return std::unexpected(std::move(result51.error()));
    auto result52 = armor_->disk_load(std::move(*result51));
    if (!result52)
        return std::unexpected(std::move(result52.error()));
    auto result53 = diskStore.get("tools");
    if (!result53)
        return std::unexpected(std::move(result53.error()));
    auto result54 = tools_->disk_load(std::move(*result53));
    if (!result54)
        return std::unexpected(std::move(result54.error()));

    auto result55 = diskStore.get<bool>("disableWornArmor");
    if (!result55)
        return std::unexpected(std::move(result55.error()));
    disableWornArmor_.set(std::move(*result55));

    auto result56 = diskStore.get<JsonObject>("scriptStorage");
    if (!result56)
        return std::unexpected(std::move(result56.error()));
    auto result57 = scriptComponent_.set_script_storage(std::move(*result56));
    if (!result57)
        return std::unexpected(std::move(result57.error()));

    auto result58 = diskStore.opt<String>("uniqueId");
    if (!result58)
        return std::unexpected(std::move(result58.error()));
    set_unique_id(std::move(*result58));
    {
        auto result59 = diskStore.contains("team");
        if (!result59)
            return std::unexpected(std::move(result59.error()));
        if (std::move(*result59)) {
            auto result60 = diskStore.get("team");
            if (!result60)
                return std::unexpected(std::move(result60.error()));
            auto result61 = EntityDamageTeam::create(std::move(*result60));
            if (!result61)
                return std::unexpected(std::move(result61.error()));
            set_team(std::move(*result61));
        }
    }

    auto result62 = diskStore.opt<String>("deathParticleBurst");
    if (!result62)
        return std::unexpected(std::move(result62.error()));
    deathParticleBurst_.set(std::move(*result62));

    auto dropPools = diskStore.get<StringList>("dropPools");
    if (!dropPools)
        return std::unexpected(std::move(dropPools.error()));
    dropPools_.set(std::move(*dropPools));

    blinkCooldownTimer_ = GameTimer();

    auto result65 = diskStore.get<bool>("aggressive");
    if (!result65)
        return std::unexpected(std::move(result65.error()));
    aggressive_.set(std::move(*result65));
    return {};
}

std::expected<Json, StarException> Npc::disk_store() const {
    auto result66 = this->root().content().get<NpcDatabase>();
    if (!result66)
        return std::unexpected(std::move(result66.error()));
    auto result67 = std::move(*result66)->write_npc_variant_to_json(npcVariant_);
    if (!result67)
        return std::unexpected(std::move(result67.error()));
    auto result68 = movementController_->store_state();
    if (!result68)
        return std::unexpected(std::move(result68.error()));
    auto result69 = statusController_->disk_store();
    if (!result69)
        return std::unexpected(std::move(result69.error()));
    auto result70 = armor_->disk_store();
    if (!result70)
        return std::unexpected(std::move(result70.error()));
    auto result71 = tools_->disk_store();
    if (!result71)
        return std::unexpected(std::move(result71.error()));
    auto result72 = humanoid();
    if (!result72)
        return std::unexpected(std::move(result72.error()));
    auto result73 = enum_name<Humanoid::STATE_NAMES>((*result72)->state());
    if (!result73)
        return std::unexpected(std::move(result73.error()));
    auto result74 = humanoid();
    if (!result74)
        return std::unexpected(std::move(result74.error()));
    auto result75 = enum_name<HUMANOID_EMOTE_NAMES>((*result74)->emote_state());
    if (!result75)
        return std::unexpected(std::move(result75.error()));
    auto result76 = effectEmitter_->to_json();
    if (!result76)
        return std::unexpected(std::move(result76.error()));
    auto result77 = scriptComponent_.get_script_storage();
    if (!result77)
        return std::unexpected(std::move(result77.error()));
    auto result78 = get_team().to_json();
    if (!result78)
        return std::unexpected(std::move(result78.error()));
    return JsonObject{{"npcVariant", std::move(*result67)},
                      {"movementController", std::move(*result68)},
                      {"statusController", std::move(*result69)},
                      {"armor", std::move(*result70)},
                      {"tools", std::move(*result71)},
                      {"aimPosition", json_from_vec2f({xAimPosition_.get(), yAimPosition_.get()})},
                      {"humanoidState", *result73},
                      {"humanoidEmoteState", *result75},
                      {"isInteractive", isInteractive_.get()},
                      {"shifting", shifting_.get()},
                      {"damageOnTouch", damageOnTouch_.get()},
                      {"effectEmitter", std::move(*result76)},
                      {"disableWornArmor", disableWornArmor_.get()},
                      {"scriptStorage", std::move(*result77)},
                      {"uniqueId", json_from_optional(unique_id())},
                      {"team", std::move(*result78)},
                      {"deathParticleBurst", json_from_optional(deathParticleBurst_.get())},
                      {"dropPools", dropPools_.get().transformed(Construct<Json>())},
                      {"aggressive", aggressive_.get()}};
}

std::expected<ByteArray, StarException> Npc::net_store(NetCompatibilityRules rules) {
    auto result79 = this->root().content().get<NpcDatabase>();
    if (!result79)
        return std::unexpected(std::move(result79.error()));
    return std::move(*result79)->write_npc_variant(npcVariant_, rules);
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
    auto result80 = Entity::init(world, entityId, mode);
    if (!result80)
        return std::unexpected(std::move(result80.error()));

    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    auto result81 = statusController_->init(*this, *movementController_);
    if (!result81)
        return std::unexpected(std::move(result81.error()));

    auto result82 = tools_->init(*this);
    if (!result82)
        return std::unexpected(std::move(result82.error()));

    auto result83 = humanoid();
    if (!result83)
        return std::unexpected(std::move(result83.error()));
    auto result84 = armor_->setup_humanoid(*std::move(*result83), force_nude());
    if (!result84)
        return std::unexpected(std::move(result84.error()));

    if (is_master()) {
        auto result85 = movementController_->reset_anchor_state();
        if (!result85)
            return std::unexpected(std::move(result85.error()));

        auto result86 = this->root().content().get<ItemDatabase>();
        if (!result86)
            return std::unexpected(std::move(result86.error()));
        auto itemDatabase = std::move(*result86);
        for (auto const& item : npcVariant_.items) {
            auto result87 = set_item_slot_(item.first, item.second);
            if (!result87)
                return std::unexpected(std::move(result87.error()));
        }
        auto result88 = make_npc_callbacks_();
        if (!result88)
            return std::unexpected(std::move(result88.error()));
        auto result89 = scriptComponent_.add_callbacks("npc", std::move(*result88));
        if (!result89)
            return std::unexpected(std::move(result89.error()));

        auto result90 =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return npcVariant_.scriptConfig.query(name, def);
            });
        if (!result90)
            return std::unexpected(std::move(result90.error()));
        auto result91 = scriptComponent_.add_callbacks("config", std::move(*result90));
        if (!result91)
            return std::unexpected(std::move(result91.error()));

        auto result92 = lua_bindings::make_entity_callbacks(*this);
        if (!result92)
            return std::unexpected(std::move(result92.error()));
        auto result93 = scriptComponent_.add_callbacks("entity", std::move(*result92));
        if (!result93)
            return std::unexpected(std::move(result93.error()));

        auto result94 = lua_bindings::make_status_controller_callbacks(*statusController_);
        if (!result94)
            return std::unexpected(std::move(result94.error()));
        auto result95 = scriptComponent_.add_callbacks("status", std::move(*result94));
        if (!result95)
            return std::unexpected(std::move(result95.error()));

        auto result96 = lua_bindings::make_behavior_callbacks(this->root(), behaviors_);
        if (!result96)
            return std::unexpected(std::move(result96.error()));
        auto result97 = scriptComponent_.add_callbacks("behavior", std::move(*result96));
        if (!result97)
            return std::unexpected(std::move(result97.error()));

        auto result98 = lua_bindings::make_songbook_callbacks(*songbook_);
        if (!result98)
            return std::unexpected(std::move(result98.error()));
        auto result99 = scriptComponent_.add_callbacks("songbook", std::move(*result98));
        if (!result99)
            return std::unexpected(std::move(result99.error()));

        if (auto bound = bind_actor_animator_(); !bound)
            return std::unexpected(std::move(bound.error()));

        auto result103 = scriptComponent_.add_actor_movement_callbacks(*movementController_);
        if (!result103)
            return std::unexpected(std::move(result103.error()));

        auto result104 = recover_lua_script_error(scriptComponent_.init(world, *this));
        if (!result104)
            return std::unexpected(std::move(result104.error()));
    }
    if (world.is_client()) {
        if (auto bound = bind_presentation_animator_(); !bound)
            return std::unexpected(std::move(bound.error()));

        auto result110 =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return npcVariant_.scriptConfig.query(name, def);
            });
        if (!result110)
            return std::unexpected(std::move(result110.error()));
        auto result111 = scriptedAnimator_.add_callbacks("config", std::move(*result110));
        if (!result111)
            return std::unexpected(std::move(result111.error()));

        auto result112 = lua_bindings::make_entity_callbacks(*this);
        if (!result112)
            return std::unexpected(std::move(result112.error()));
        auto result113 = scriptedAnimator_.add_callbacks("entity", std::move(*result112));
        if (!result113)
            return std::unexpected(std::move(result113.error()));

        auto result114 = recover_lua_script_error(scriptedAnimator_.init(world, *this));
        if (!result114)
            return std::unexpected(std::move(result114.error()));
    }

    if (auto result = update_humanoid_directives_(); !result)
        return std::unexpected(std::move(result.error()));
    auto pose = humanoid();
    if (!pose)
        return std::unexpected(std::move(pose.error()));
    return (*pose)->prepare_animator_pose();
}

std::expected<void, StarException> Npc::uninit() {
    if (is_master()) {
        auto result115 = movementController_->reset_anchor_state();
        if (!result115)
            return std::unexpected(std::move(result115.error()));

        auto result116 = recover_lua_script_error(scriptComponent_.uninit());
        if (!result116)
            return std::unexpected(std::move(result116.error()));

        auto result117 = scriptComponent_.remove_callbacks("npc");
        if (!result117)
            return std::unexpected(std::move(result117.error()));

        auto result118 = scriptComponent_.remove_callbacks("config");
        if (!result118)
            return std::unexpected(std::move(result118.error()));

        auto result119 = scriptComponent_.remove_callbacks("entity");
        if (!result119)
            return std::unexpected(std::move(result119.error()));

        auto result120 = scriptComponent_.remove_callbacks("status");
        if (!result120)
            return std::unexpected(std::move(result120.error()));

        auto result121 = scriptComponent_.remove_callbacks("behavior");
        if (!result121)
            return std::unexpected(std::move(result121.error()));

        auto result122 = scriptComponent_.remove_callbacks("songbook");
        if (!result122)
            return std::unexpected(std::move(result122.error()));

        auto result123 = scriptComponent_.remove_callbacks("animator");
        if (!result123)
            return std::unexpected(std::move(result123.error()));
        if (!scriptComponent_.initialized())
            actorCallbackHumanoid_.reset();

        auto result124 = scriptComponent_.remove_actor_movement_callbacks();
        if (!result124)
            return std::unexpected(std::move(result124.error()));
    }
    {
        auto result125 = world();
        if (!result125)
            return std::unexpected(std::move(result125.error()));
        if (result125->get().is_client()) {
            auto result126 = recover_lua_script_error(scriptedAnimator_.uninit());
            if (!result126)
                return std::unexpected(std::move(result126.error()));

            auto result127 = scriptedAnimator_.remove_callbacks("animationConfig");
            if (!result127)
                return std::unexpected(std::move(result127.error()));
            if (!scriptedAnimator_.initialized())
                presentationCallbackHumanoid_.reset();

            auto result128 = scriptedAnimator_.remove_callbacks("config");
            if (!result128)
                return std::unexpected(std::move(result128.error()));

            auto result129 = scriptedAnimator_.remove_callbacks("entity");
            if (!result129)
                return std::unexpected(std::move(result129.error()));
        }
    }
    auto result130 = tools_->uninit();
    if (!result130)
        return std::unexpected(std::move(result130.error()));

    auto result131 = statusController_->uninit();
    if (!result131)
        return std::unexpected(std::move(result131.error()));

    movementController_->uninit();
    auto result132 = Entity::uninit();
    if (!result132)
        return std::unexpected(std::move(result132.error()));

    return {};
}

std::expected<void, StarException> Npc::enable_interpolation(float extrapolationHint) {
    auto result133 = netGroup_.enable_net_interpolation(extrapolationHint);
    if (!result133)
        return std::unexpected(std::move(result133.error()));

    return {};
}

std::expected<void, StarException> Npc::disable_interpolation() {
    auto result134 = netGroup_.disable_net_interpolation();
    if (!result134)
        return std::unexpected(std::move(result134.error()));

    return {};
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
        return std::unexpected(std::move(offset.error()));
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::feet_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->feet_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::head_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->head_armor_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::chest_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->chest_armor_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::back_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->back_armor_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    (*offset)[0] *= numerical_direction((*body)->facing_direction());
    return offset;
}

std::expected<Vec2F, StarException> Npc::legs_armor_offset() const {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    auto offset = (*body)->legs_armor_offset();
    if (!offset)
        return std::unexpected(std::move(offset.error()));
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
        bool condition166 = static_cast<bool>(npcVariant_.overrides);
        if (condition166) {
            auto result165 = npcVariant_.overrides.get<bool>("overrideNetPoly", false);
            if (!result165)
                return std::unexpected(std::move(result165.error()));
            condition166 = static_cast<bool>(std::move(*result165));
        }
        if (condition166) {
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
    if (!in_world() || !(Npc::health() > 0.f) || statusController_->stat_positive("invulnerable"))
        return {};

    {
        auto result168 = tools_->query_shield_hit(source);
        if (!result168)
            return std::unexpected(std::move(result168.error()));
        if (std::move(*result168))
            return HitType::ShieldHit;
    }

    {
        auto result169 = world();
        if (!result169)
            return std::unexpected(std::move(result169.error()));
        auto result170 = source.intersects_with_poly(result169->get().geometry(),
                                                     movementController_->collision_body());
        if (!result170)
            return std::unexpected(std::move(result170.error()));
        if (std::move(*result170))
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

    auto result171 = statusController_->apply_damage_request(damage);
    if (!result171)
        return std::unexpected(std::move(result171.error()));
    auto notifications = std::move(*result171);

    float totalDamage = 0.0f;
    for (auto const& notification : notifications)
        totalDamage += notification.healthLost;

    if (totalDamage > 0 && hitDamageNotificationLimiter_ < hitDamageNotificationLimit_) {
        performance::Span timing(performance::Metric::DamageActorHook);
        auto result172 = recover_lua_script_error(
            scriptComponent_.invoke("damage", JsonObject{{"sourceId", damage.sourceEntityId},
                                                         {"damage", totalDamage},
                                                         {"sourceDamage", damage.damage},
                                                         {"sourceKind", damage.damageSourceKind}}));
        if (!result172)
            return std::unexpected(std::move(result172.error()));

        hitDamageNotificationLimiter_++;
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
    auto result174 = recover_lua_script_error(scriptComponent_.invoke("die"));
    if (!result174)
        return std::unexpected(std::move(result174.error()));

    if (is_master() && !dropPools_.get().empty()) {
        auto result175 = this->root().content().get<TreasureDatabase>();
        if (!result175)
            return std::unexpected(std::move(result175.error()));
        auto treasureDatabase = std::move(*result175);
        auto dropped = [&]() -> std::expected<void, StarException> {
            {
                auto result176 = static_random_from(dropPools_.get(), npcVariant_.seed);
                if (!result176)
                    return std::unexpected(std::move(result176.error()));
                auto result177 =
                    treasureDatabase->create_treasure(result176->get(), npcVariant_.level);
                if (!result177)
                    return std::unexpected(std::move(result177.error()));
                for (auto const& treasureItem : std::move(*result177)) {
                    auto result178 = world();
                    if (!result178)
                        return std::unexpected(std::move(result178.error()));
                    auto result179 =
                        ItemDrop::create_randomized_drop(this->root(), treasureItem, position());
                    if (!result179)
                        return std::unexpected(std::move(result179.error()));
                    auto result180 = result178->get().add_entity(std::move(*result179));
                    if (!result180)
                        return std::unexpected(std::move(result180.error()));
                }
            }
            return {};
        }();
        if (!dropped) {
            auto const& e = dropped.error();
            auto result181 =
                this->root()
                    .logger()
                    .warn_exception(Star::format("Failed to create treasure for NPC '{}'",
                                                 npc_type()),
                                    ExceptionDiagnostic(e));
            if (!result181)
                return std::unexpected(std::move(result181.error()));
        }
    }

    if (renderCallback && deathParticleBurst_.get()) {
        auto result182 = humanoid();
        if (!result182)
            return std::unexpected(std::move(result182.error()));
        auto result183 = std::move(*result182)->particles(*deathParticleBurst_.get());
        if (!result183)
            return std::unexpected(std::move(result183.error()));
        auto result184 = renderCallback->get().add_particles(std::move(*result183), position());
        if (!result184)
            return std::unexpected(std::move(result184.error()));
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
    if (!in_world())
        return {};

    movementController_->set_timestep(dt);

    if (is_master()) {
        {
            std::optional<performance::Span> ai;
            if (performance::ENABLED && scriptComponent_.update_ready())
                ai.emplace(performance::Metric::NpcAI);
            auto updated =
                recover_lua_script_error(scriptComponent_.update(scriptComponent_.update_dt(dt)));
            if (!updated)
                return std::unexpected(std::move(updated.error()));
        }

        auto conflict = in_conflicting_lounge_anchor();
        if (!conflict)
            return std::unexpected(std::move(conflict.error()));
        if (*conflict) {
            if (auto reset = movementController_->reset_anchor_state(); !reset)
                return std::unexpected(std::move(reset.error()));
        }

        auto anchor = movementController_->entity_anchor();
        if (auto loungeAnchor = anchor ? as_ref<LoungeAnchor>(*anchor) : std::nullopt) {
            auto const& lounge = loungeAnchor->get();
            if (lounge.emote) {
                if (auto emote = request_emote(*lounge.emote); !emote)
                    return emote;
            }
            if (lounge.dance) {
                if (auto dance = set_dance_(lounge.dance); !dance)
                    return dance;
            }
            if (auto effects =
                    statusController_->set_persistent_effects("lounging", lounge.statusEffects);
                !effects)
                return effects;
            effectEmitter_->add_effect_sources("normal", lounge.effectEmitters);

            auto state = Humanoid::Idle;
            switch (lounge.orientation) {
                case LoungeOrientation::Sit:
                    state = Humanoid::Sit;
                    break;
                case LoungeOrientation::Lay:
                    state = Humanoid::Lay;
                    break;
                default:
                    break;
            }
            auto pose = humanoid();
            if (!pose)
                return std::unexpected(std::move(pose.error()));
            if (auto applied = (*pose)->set_state(state); !applied)
                return applied;
        } else if (auto effects = statusController_->set_persistent_effects("lounging", {});
                   !effects) {
            return effects;
        }

        if (auto effects = armor_->effects(*effectEmitter_); !effects)
            return std::unexpected(std::move(effects.error()));
        if (auto effects = tools_->effects(*effectEmitter_); !effects)
            return std::unexpected(std::move(effects.error()));
        if (auto synced = synchronize_equipment_status_effects(*armor_, *tools_, *statusController_,
                                                               disableWornArmor_.get());
            !synced)
            return std::unexpected(std::move(synced.error()));

        if (auto moved = movementController_->tick_master(dt); !moved)
            return std::unexpected(std::move(moved.error()));
        if (auto updated = statusController_->tick_master(dt); !updated)
            return std::unexpected(std::move(updated.error()));
        if (auto updated = tick_shared_(dt); !updated)
            return updated;

        // Movement can release the anchor; recheck before applying locomotion.
        if (!is<LoungeAnchor>(movementController_->entity_anchor())) {
            auto const& movement = *movementController_;
            auto state = Humanoid::Idle;
            if (movement.ground_movement()) {
                if (movement.running())
                    state = Humanoid::Run;
                else if (movement.walking())
                    state = Humanoid::Walk;
                else if (movement.crouching())
                    state = Humanoid::Duck;
            } else if (movement.liquid_movement()) {
                state = std::abs(movement.x_velocity()) > 0 ? Humanoid::Swim : Humanoid::SwimIdle;
            } else {
                state = movement.y_velocity() > 0 ? Humanoid::Jump : Humanoid::Fall;
            }
            auto pose = humanoid();
            if (!pose)
                return std::unexpected(std::move(pose.error()));
            if (auto applied = (*pose)->set_state(state); !applied)
                return applied;
        }

        if (emoteCooldownTimer_.tick(dt))
            emoteState_ = HumanoidEmote::Idle;
        dance_.tick(dt);

        if (chatMessageUpdated_) {
            auto state = EmoteProcessor::detect_chat_emote(root(), chatMessage_.get());
            if (!state)
                return std::unexpected(std::move(state.error()));
            if (*state != HumanoidEmote::Idle) {
                if (auto emote = add_emote_(*state); !emote)
                    return emote;
            }
            chatMessageUpdated_ = false;
        }

        if (blinkCooldownTimer_.tick(dt)) {
            auto interval = root().random().uniform_float(blinkInterval_[0], blinkInterval_[1]);
            if (!interval)
                return std::unexpected(std::move(interval.error()));
            blinkCooldownTimer_ = GameTimer(*interval);
            if (emoteState_ == HumanoidEmote::Idle) {
                if (auto emote = add_emote_(HumanoidEmote::Blink); !emote)
                    return emote;
            }
        }

        auto pose = humanoid();
        if (!pose)
            return std::unexpected(std::move(pose.error()));
        if (auto applied = (*pose)->set_emote_state(emoteState_); !applied)
            return applied;
        if (auto applied = (*pose)->set_dance(dance_.name); !applied)
            return applied;
    } else {
        if (auto interpolated = netGroup_.tick_net_interpolation(dt); !interpolated)
            return std::unexpected(std::move(interpolated.error()));
        if (auto moved = movementController_->tick_slave(dt); !moved)
            return std::unexpected(std::move(moved.error()));
        if (auto updated = statusController_->tick_slave(dt); !updated)
            return std::unexpected(std::move(updated.error()));
        if (auto updated = tick_shared_(dt); !updated)
            return updated;
    }

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (currentWorld->get().is_client()) {
        auto& logger = root().spatial_logger();
        if (logger.observed())
            logger.log_poly("world", movementController_->collision_body(), {0, 255, 0, 255});
    }
    return {};
}

std::uint64_t Npc::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> Npc::collect_render_events(RenderCallback& renderCallback) {
    auto result246 = renderCallback.add_particles(humanoidDynamicTarget_.pull_new_particles());
    if (!result246)
        return std::unexpected(std::move(result246.error()));
    auto result247 = renderCallback.add_audios(humanoidDynamicTarget_.pull_new_audios());
    if (!result247)
        return std::unexpected(std::move(result247.error()));
    auto result250 = renderCallback.add_particles(statusController_->pull_new_particles());
    if (!result250)
        return std::unexpected(std::move(result250.error()));
    auto result251 = renderCallback.add_audios(statusController_->pull_new_audios());
    if (!result251)
        return std::unexpected(std::move(result251.error()));

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto splash =
        npcVariant_.splashConfig.generate_particles(position(), movementController_->velocity(),
                                                    currentWorld->get());
    if (!splash)
        return std::unexpected(std::move(splash.error()));
    if (auto submitted = renderCallback.add_particles(std::move(*splash)); !submitted)
        return std::unexpected(std::move(submitted.error()));
    auto result261 = effectEmitter_->collect_render_events(renderCallback);
    if (!result261)
        return std::unexpected(std::move(result261.error()));

    auto result262 = songbook_->collect_render_events(renderCallback);
    if (!result262)
        return std::unexpected(std::move(result262.error()));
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
    auto result265 = humanoid();
    if (!result265)
        return std::unexpected(std::move(result265.error()));
    return std::move(*result265)->render_portrait(mode);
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
        auto result266 = humanoid();
        if (!result266)
            return std::unexpected(std::move(result266.error()));
        if (std::move(*result266)->facing_direction() == Direction::Left)
            relativePosition[0] *= -1;
    }
    return movementController_->position() + relativePosition;
}

std::expected<void, StarException> Npc::tick_shared_(float dt) {
    if (hitDamageNotificationLimiter_)
        hitDamageNotificationLimiter_--;

    auto result267 = world();
    if (!result267)
        return std::unexpected(std::move(result267.error()));
    auto result268 = songbook_->update(*entity_mode(), result267->get());
    if (!result268)
        return std::unexpected(std::move(result268.error()));

    if (effectEmitter_->needs_source_positions()) {
        auto origin = position();
        effectEmitter_->set_source_position("normal", origin);
        auto mouth = mouth_offset(true);
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        effectEmitter_->set_source_position("mouth", origin + *mouth);
        auto feet = feet_offset();
        if (!feet)
            return std::unexpected(std::move(feet.error()));
        effectEmitter_->set_source_position("feet", origin + *feet);
        auto head = head_armor_offset();
        if (!head)
            return std::unexpected(std::move(head.error()));
        effectEmitter_->set_source_position("headArmor", *head + origin);
        auto chest = chest_armor_offset();
        if (!chest)
            return std::unexpected(std::move(chest.error()));
        effectEmitter_->set_source_position("chestArmor", *chest + origin);
        auto legs = legs_armor_offset();
        if (!legs)
            return std::unexpected(std::move(legs.error()));
        effectEmitter_->set_source_position("legsArmor", *legs + origin);
        auto back = back_armor_offset();
        if (!back)
            return std::unexpected(std::move(back.error()));
        effectEmitter_->set_source_position("backArmor", *back + origin);
        auto pose = humanoid();
        if (!pose)
            return std::unexpected(std::move(pose.error()));
        effectEmitter_->set_direction((*pose)->facing_direction());
    }
    auto result276 = effectEmitter_->tick(dt, *entity_mode());
    if (!result276)
        return std::unexpected(std::move(result276.error()));

    // One pose for the native locomotion and equipment pass. The tool tick
    // below may replace the humanoid, so reacquire before setting hand items.
    {
        auto body = humanoid();
        if (!body)
            return std::unexpected(std::move(body.error()));
        auto facing = movementController_->facing_direction();
        if (auto backwards =
                (*body)->set_moving_backwards(movementController_->moving_direction() != facing);
            !backwards)
            return backwards;
        (*body)->set_facing_direction(facing);
        (*body)->set_rotation(movementController_->rotation());
        if (auto equipped = armor_->setup_humanoid(**body, force_nude()); !equipped)
            return std::unexpected(std::move(equipped.error()));
    }

    auto result283 = can_use_tool_();
    if (!result283)
        return std::unexpected(std::move(result283.error()));
    tools_->suppress_items(!std::move(*result283));
    auto result284 = tools_->tick(dt, shifting_.get(), {});
    if (!result284)
        return std::unexpected(std::move(result284.error()));

    {
        auto result285 = humanoid();
        if (!result285)
            return std::unexpected(std::move(result285.error()));
        auto result286 = aim_position();
        if (!result286)
            return std::unexpected(std::move(result286.error()));
        auto result287 = tools_->setup_humanoid_hand_items(*std::move(*result285), position(),
                                                           std::move(*result286));
        if (!result287)
            return std::unexpected(std::move(result287.error()));
        if (auto overrideDirection = std::move(*result287))
            movementController_->control_face(*overrideDirection);
    }

    if (auto result = update_humanoid_directives_(); !result)
        return std::unexpected(std::move(result.error()));
    {
        auto result288 = world();
        if (!result288)
            return std::unexpected(std::move(result288.error()));
        if (result288->get().is_client()) {
            auto result289 = humanoid();
            if (!result289)
                return std::unexpected(std::move(result289.error()));
            auto result290 = std::move(*result289)->animate(dt, std::ref(humanoidDynamicTarget_));
            if (!result290)
                return std::unexpected(std::move(result290.error()));

            humanoidDynamicTarget_.update_position(position());
        } else {
            auto result291 = humanoid();
            if (!result291)
                return std::unexpected(std::move(result291.error()));
            auto result292 = std::move(*result291)->animate(dt, {});
            if (!result292)
                return std::unexpected(std::move(result292.error()));
        }
    }
    auto result293 = recover_lua_script_error(scriptedAnimator_.update());
    if (!result293)
        return std::unexpected(std::move(result293.error()));

    return {};
}

std::expected<LuaCallbacks, StarException> Npc::make_npc_callbacks_() {
    LuaCallbacks callbacks;

    auto result294 = callbacks.register_callback("toAbsolutePosition", [this](Vec2F const& p) {
        return get_absolute_position_(p);
    });
    if (!result294)
        return std::unexpected(std::move(result294.error()));

    auto result295 =
        callbacks.register_callback("species", [this]() { return npcVariant_.species; });
    if (!result295)
        return std::unexpected(std::move(result295.error()));

    auto result298 =
        callbacks.register_callback("gender", [this]() -> std::expected<String, StarException> {
            auto result296 = humanoid();
            if (!result296)
                return std::unexpected(std::move(result296.error()));
            auto result297 = enum_name<GENDER_NAMES>(std::move(*result296)->identity().gender);
            if (!result297)
                return std::unexpected(std::move(result297.error()));
            return String(*result297);
        });
    if (!result298)
        return std::unexpected(std::move(result298.error()));

    auto result300 =
        callbacks.register_callback("humanoidIdentity",
                                    [this]() -> std::expected<Json, StarException> {
                                        auto result299 = humanoid();
                                        if (!result299)
                                            return std::unexpected(std::move(result299.error()));
                                        return std::move(*result299)->identity().to_json();
                                    });
    if (!result300)
        return std::unexpected(std::move(result300.error()));
    auto result303 =
        callbacks
            .register_image_callback("setHumanoidIdentity",
                                     [this](Json const& id) -> std::expected<void, StarException> {
                                         auto result301 = HumanoidIdentity::create(id);
                                         if (!result301)
                                             return std::unexpected(std::move(result301.error()));
                                         auto result302 = set_identity(std::move(*result301));
                                         if (!result302)
                                             return std::unexpected(std::move(result302.error()));
                                         return {};
                                     });
    if (!result303)
        return std::unexpected(std::move(result303.error()));
    auto result305 =
        callbacks.register_image_callback("setHumanoidParameter",
                                          [this](String key, std::optional<Json> value)
                                              -> std::expected<void, StarException> {
                                              auto result304 =
                                                  set_humanoid_parameter(std::move(key),
                                                                         std::move(value));
                                              if (!result304)
                                                  return std::unexpected(
                                                      std::move(result304.error()));
                                              return {};
                                          });
    if (!result305)
        return std::unexpected(std::move(result305.error()));
    auto result306 = callbacks.register_callback("getHumanoidParameter",
                                                 [this](String key) -> std::optional<Json> {
                                                     return get_humanoid_parameter(std::move(key));
                                                 });
    if (!result306)
        return std::unexpected(std::move(result306.error()));
    auto result308 = callbacks.register_image_callback("setHumanoidParameters",
                                                       [this](JsonObject parameters)
                                                           -> std::expected<void, StarException> {
                                                           auto result307 = set_humanoid_parameters(
                                                               std::move(parameters));
                                                           if (!result307)
                                                               return std::unexpected(
                                                                   std::move(result307.error()));
                                                           return {};
                                                       });
    if (!result308)
        return std::unexpected(std::move(result308.error()));
    auto result309 = callbacks.register_callback("getHumanoidParameters", [this]() -> JsonObject {
        return get_humanoid_parameters();
    });
    if (!result309)
        return std::unexpected(std::move(result309.error()));
    auto result311 =
        callbacks.register_callback("refreshHumanoidParameters",
                                    [this]() -> std::expected<void, StarException> {
                                        auto result310 = refresh_humanoid_parameters_();
                                        if (!result310)
                                            return std::unexpected(std::move(result310.error()));
                                        return {};
                                    });
    if (!result311)
        return std::unexpected(std::move(result311.error()));
    auto result313 =
        callbacks
            .register_callback("humanoidConfig",
                               [this](bool withOverrides) -> std::expected<Json, StarException> {
                                   auto result312 = humanoid();
                                   if (!result312)
                                       return std::unexpected(std::move(result312.error()));
                                   return std::move(*result312)->humanoid_config(withOverrides);
                               });
    if (!result313)
        return std::unexpected(std::move(result313.error()));

    auto result314 = callbacks.register_callback("bodyDirectives",
                                                 [this]() { return identity().bodyDirectives; });
    if (!result314)
        return std::unexpected(std::move(result314.error()));
    auto result316 = callbacks.register_image_callback("setBodyDirectives",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result315 =
                                                               set_body_directives(str);
                                                           if (!result315)
                                                               return std::unexpected(
                                                                   std::move(result315.error()));
                                                           return {};
                                                       });
    if (!result316)
        return std::unexpected(std::move(result316.error()));

    auto result317 = callbacks.register_callback("emoteDirectives",
                                                 [this]() { return identity().emoteDirectives; });
    if (!result317)
        return std::unexpected(std::move(result317.error()));
    auto result319 = callbacks.register_image_callback("setEmoteDirectives",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result318 =
                                                               set_emote_directives(str);
                                                           if (!result318)
                                                               return std::unexpected(
                                                                   std::move(result318.error()));
                                                           return {};
                                                       });
    if (!result319)
        return std::unexpected(std::move(result319.error()));

    auto result320 =
        callbacks.register_callback("hairGroup", [this]() { return identity().hairGroup; });
    if (!result320)
        return std::unexpected(std::move(result320.error()));
    auto result322 = callbacks.register_image_callback("setHairGroup",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result321 = set_hair_group(str);
                                                           if (!result321)
                                                               return std::unexpected(
                                                                   std::move(result321.error()));
                                                           return {};
                                                       });
    if (!result322)
        return std::unexpected(std::move(result322.error()));
    auto result323 =
        callbacks.register_callback("hairType", [this]() { return identity().hairType; });
    if (!result323)
        return std::unexpected(std::move(result323.error()));
    auto result325 = callbacks.register_image_callback("setHairType",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result324 = set_hair_type(str);
                                                           if (!result324)
                                                               return std::unexpected(
                                                                   std::move(result324.error()));
                                                           return {};
                                                       });
    if (!result325)
        return std::unexpected(std::move(result325.error()));
    auto result326 = callbacks.register_callback("hairDirectives",
                                                 [this]() { return identity().hairDirectives; });
    if (!result326)
        return std::unexpected(std::move(result326.error()));
    auto result328 = callbacks.register_image_callback("setHairDirectives",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result327 =
                                                               set_hair_directives(str);
                                                           if (!result327)
                                                               return std::unexpected(
                                                                   std::move(result327.error()));
                                                           return {};
                                                       });
    if (!result328)
        return std::unexpected(std::move(result328.error()));

    auto result329 = callbacks.register_callback("facialHairGroup",
                                                 [this]() { return identity().facialHairGroup; });
    if (!result329)
        return std::unexpected(std::move(result329.error()));
    auto result331 = callbacks.register_image_callback("setFacialHairGroup",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result330 =
                                                               set_facial_hair_group(str);
                                                           if (!result330)
                                                               return std::unexpected(
                                                                   std::move(result330.error()));
                                                           return {};
                                                       });
    if (!result331)
        return std::unexpected(std::move(result331.error()));
    auto result332 = callbacks.register_callback("facialHairType",
                                                 [this]() { return identity().facialHairType; });
    if (!result332)
        return std::unexpected(std::move(result332.error()));
    auto result334 = callbacks.register_image_callback("setFacialHairType",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result333 =
                                                               set_facial_hair_type(str);
                                                           if (!result333)
                                                               return std::unexpected(
                                                                   std::move(result333.error()));
                                                           return {};
                                                       });
    if (!result334)
        return std::unexpected(std::move(result334.error()));
    auto result335 = callbacks.register_callback("facialHairDirectives", [this]() {
        return identity().facialHairDirectives;
    });
    if (!result335)
        return std::unexpected(std::move(result335.error()));
    auto result337 = callbacks.register_image_callback("setFacialHairDirectives",
                                                       [this](String const& str)
                                                           -> std::expected<void, StarException> {
                                                           auto result336 =
                                                               set_facial_hair_directives(str);
                                                           if (!result336)
                                                               return std::unexpected(
                                                                   std::move(result336.error()));
                                                           return {};
                                                       });
    if (!result337)
        return std::unexpected(std::move(result337.error()));

    auto result338 = callbacks.register_callback("hair", [this]() {
        HumanoidIdentity const& humanoidIdentity = identity();
        return lua_tuple_return(humanoidIdentity.hairGroup, humanoidIdentity.hairType,
                                humanoidIdentity.hairDirectives);
    });
    if (!result338)
        return std::unexpected(std::move(result338.error()));

    auto result339 = callbacks.register_callback("facialHair", [this]() {
        HumanoidIdentity const& humanoidIdentity = identity();
        return lua_tuple_return(humanoidIdentity.facialHairGroup, humanoidIdentity.facialHairType,
                                humanoidIdentity.facialHairDirectives);
    });
    if (!result339)
        return std::unexpected(std::move(result339.error()));

    auto result340 = callbacks.register_callback("facialMask", [this]() {
        HumanoidIdentity const& humanoidIdentity = identity();
        return lua_tuple_return(humanoidIdentity.facialMaskGroup, humanoidIdentity.facialMaskType,
                                humanoidIdentity.facialMaskDirectives);
    });
    if (!result340)
        return std::unexpected(std::move(result340.error()));

    auto result345 =
        callbacks.register_image_callback("setFacialHair",
                                          [this](std::optional<String> const& group,
                                                 std::optional<String> const& type,
                                                 std::optional<String> const& directives)
                                              -> std::expected<void, StarException> {
                                              if (group && type && directives) {
                                                  auto result341 =
                                                      set_facial_hair(*group, *type, *directives);
                                                  if (!result341)
                                                      return std::unexpected(
                                                          std::move(result341.error()));

                                              } else {
                                                  if (group) {
                                                      auto result342 =
                                                          set_facial_hair_group(*group);
                                                      if (!result342)
                                                          return std::unexpected(
                                                              std::move(result342.error()));
                                                  }
                                                  if (type) {
                                                      auto result343 = set_facial_hair_type(*type);
                                                      if (!result343)
                                                          return std::unexpected(
                                                              std::move(result343.error()));
                                                  }
                                                  if (directives) {
                                                      auto result344 =
                                                          set_facial_hair_directives(*directives);
                                                      if (!result344)
                                                          return std::unexpected(
                                                              std::move(result344.error()));
                                                  }
                                              }
                                              return {};
                                          });
    if (!result345)
        return std::unexpected(std::move(result345.error()));

    auto result350 =
        callbacks.register_image_callback("setFacialMask",
                                          [this](std::optional<String> const& group,
                                                 std::optional<String> const& type,
                                                 std::optional<String> const& directives)
                                              -> std::expected<void, StarException> {
                                              if (group && type && directives) {
                                                  auto result346 =
                                                      set_facial_mask(*group, *type, *directives);
                                                  if (!result346)
                                                      return std::unexpected(
                                                          std::move(result346.error()));

                                              } else {
                                                  if (group) {
                                                      auto result347 =
                                                          set_facial_mask_group(*group);
                                                      if (!result347)
                                                          return std::unexpected(
                                                              std::move(result347.error()));
                                                  }
                                                  if (type) {
                                                      auto result348 = set_facial_mask_type(*type);
                                                      if (!result348)
                                                          return std::unexpected(
                                                              std::move(result348.error()));
                                                  }
                                                  if (directives) {
                                                      auto result349 =
                                                          set_facial_mask_directives(*directives);
                                                      if (!result349)
                                                          return std::unexpected(
                                                              std::move(result349.error()));
                                                  }
                                              }
                                              return {};
                                          });
    if (!result350)
        return std::unexpected(std::move(result350.error()));

    auto result355 =
        callbacks.register_image_callback("setHair",
                                          [this](std::optional<String> const& group,
                                                 std::optional<String> const& type,
                                                 std::optional<String> const& directives)
                                              -> std::expected<void, StarException> {
                                              if (group && type && directives) {
                                                  auto result351 =
                                                      set_hair(*group, *type, *directives);
                                                  if (!result351)
                                                      return std::unexpected(
                                                          std::move(result351.error()));

                                              } else {
                                                  if (group) {
                                                      auto result352 = set_hair_group(*group);
                                                      if (!result352)
                                                          return std::unexpected(
                                                              std::move(result352.error()));
                                                  }
                                                  if (type) {
                                                      auto result353 = set_hair_type(*type);
                                                      if (!result353)
                                                          return std::unexpected(
                                                              std::move(result353.error()));
                                                  }
                                                  if (directives) {
                                                      auto result354 =
                                                          set_hair_directives(*directives);
                                                      if (!result354)
                                                          return std::unexpected(
                                                              std::move(result354.error()));
                                                  }
                                              }
                                              return {};
                                          });
    if (!result355)
        return std::unexpected(std::move(result355.error()));

    auto result356 = callbacks.register_callback("description", [this]() { return description(); });
    if (!result356)
        return std::unexpected(std::move(result356.error()));
    auto result357 =
        callbacks.register_callback("setDescription", [this](String const& description) {
            set_description(description);
        });
    if (!result357)
        return std::unexpected(std::move(result357.error()));

    auto result358 = callbacks.register_callback("name", [this]() { return name(); });
    if (!result358)
        return std::unexpected(std::move(result358.error()));
    auto result360 = callbacks.register_image_callback("setName",
                                                       [this](String const& name)
                                                           -> std::expected<void, StarException> {
                                                           auto result359 = set_name(name);
                                                           if (!result359)
                                                               return std::unexpected(
                                                                   std::move(result359.error()));
                                                           return {};
                                                       });
    if (!result360)
        return std::unexpected(std::move(result360.error()));

    auto result362 = callbacks.register_image_callback("setSpecies",
                                                       [this](String const& species)
                                                           -> std::expected<void, StarException> {
                                                           auto result361 = set_species(species);
                                                           if (!result361)
                                                               return std::unexpected(
                                                                   std::move(result361.error()));
                                                           return {};
                                                       });
    if (!result362)
        return std::unexpected(std::move(result362.error()));

    auto result363 =
        callbacks.register_callback("imagePath", [this]() { return identity().imagePath; });
    if (!result363)
        return std::unexpected(std::move(result363.error()));
    auto result365 =
        callbacks.register_image_callback("setImagePath",
                                          [this](std::optional<String> const& imagePath)
                                              -> std::expected<void, StarException> {
                                              auto result364 = set_image_path(imagePath);
                                              if (!result364)
                                                  return std::unexpected(
                                                      std::move(result364.error()));
                                              return {};
                                          });
    if (!result365)
        return std::unexpected(std::move(result365.error()));

    auto result368 = callbacks.register_image_callback("setGender",
                                                       [this](String const& gender)
                                                           -> std::expected<void, StarException> {
                                                           auto result366 =
                                                               enum_value<GENDER_NAMES>(gender);
                                                           if (!result366)
                                                               return std::unexpected(
                                                                   std::move(result366.error()));
                                                           auto result367 = set_gender(*result366);
                                                           if (!result367)
                                                               return std::unexpected(
                                                                   std::move(result367.error()));
                                                           return {};
                                                       });
    if (!result368)
        return std::unexpected(std::move(result368.error()));

    auto result369 = callbacks.register_callback("personality", [this]() {
        return json_from_personality(identity().personality);
    });
    if (!result369)
        return std::unexpected(std::move(result369.error()));
    auto result372 =
        callbacks.register_image_callback("setPersonality",
                                          [this](Json const& personalityConfig)
                                              -> std::expected<void, StarException> {
                                              Personality newPersonality = identity().personality;
                                              auto result370 = parse_personality(newPersonality,
                                                                                 personalityConfig);
                                              if (!result370)
                                                  return std::unexpected(
                                                      std::move(result370.error()));

                                              auto result371 = set_personality(newPersonality);
                                              if (!result371)
                                                  return std::unexpected(
                                                      std::move(result371.error()));

                                              return {};
                                          });
    if (!result372)
        return std::unexpected(std::move(result372.error()));

    auto result373 =
        callbacks.register_callback("favoriteColor", [this]() { return favorite_color(); });
    if (!result373)
        return std::unexpected(std::move(result373.error()));
    auto result375 =
        callbacks.register_callback("setFavoriteColor",
                                    [this](Color color) -> std::expected<void, StarException> {
                                        auto result374 = set_favorite_color(color);
                                        if (!result374)
                                            return std::unexpected(std::move(result374.error()));
                                        return {};
                                    });
    if (!result375)
        return std::unexpected(std::move(result375.error()));

    auto result376 = callbacks.register_callback("npcType", [this]() { return npc_type(); });
    if (!result376)
        return std::unexpected(std::move(result376.error()));

    auto result377 = callbacks.register_callback("seed", [this]() { return npcVariant_.seed; });
    if (!result377)
        return std::unexpected(std::move(result377.error()));

    auto result378 = callbacks.register_callback("level", [this]() { return npcVariant_.level; });
    if (!result378)
        return std::unexpected(std::move(result378.error()));

    auto result379 =
        callbacks.register_callback("dropPools", [this]() { return dropPools_.get(); });
    if (!result379)
        return std::unexpected(std::move(result379.error()));

    auto result380 =
        callbacks.register_callback("setDropPools", [this](StringList const& dropPools) {
            dropPools_.set(dropPools);
        });
    if (!result380)
        return std::unexpected(std::move(result380.error()));

    auto result381 = callbacks.register_callback("energy", [this]() {
        return statusController_->actor_resource(StatusController::ActorResource::Energy);
    });
    if (!result381)
        return std::unexpected(std::move(result381.error()));

    auto result382 = callbacks.register_callback("maxEnergy", [this]() {
        return statusController_->resource_max("energy");
    });
    if (!result382)
        return std::unexpected(std::move(result382.error()));

    auto result384 =
        callbacks
            .register_callback("say",
                               [this](String line, std::optional<StringMap<String>> const& tags,
                                      Json const& config) -> std::expected<bool, StarException> {
                                   if (tags)
                                       line = line.replace_tags(*tags, false);

                                   if (!line.empty()) {
                                       auto result383 = add_chat_message_(line, config);
                                       if (!result383)
                                           return std::unexpected(std::move(result383.error()));

                                       return true;
                                   }

                                   return false;
                               });
    if (!result384)
        return std::unexpected(std::move(result384.error()));

    auto result386 =
        callbacks
            .register_callback("sayPortrait",
                               [this](String line, String portrait,
                                      std::optional<StringMap<String>> const& tags,
                                      Json const& config) -> std::expected<bool, StarException> {
                                   if (tags)
                                       line = line.replace_tags(*tags, false);

                                   if (!line.empty()) {
                                       auto result385 = add_chat_message_(line, config, portrait);
                                       if (!result385)
                                           return std::unexpected(std::move(result385.error()));

                                       return true;
                                   }

                                   return false;
                               });
    if (!result386)
        return std::unexpected(std::move(result386.error()));

    auto result388 =
        callbacks.register_callback("emote",
                                    [this](
                                        String const& arg1) -> std::expected<void, StarException> {
                                        auto result387 = enum_value<HUMANOID_EMOTE_NAMES>(arg1);
                                        if (!result387)
                                            return std::unexpected(std::move(result387.error()));
                                        return add_emote_(*result387);
                                    });
    if (!result388)
        return std::unexpected(std::move(result388.error()));

    auto result390 =
        callbacks.register_callback("dance", [this](std::optional<String> const& name) {
            return set_dance_(name);
        });
    if (!result390)
        return std::unexpected(std::move(result390.error()));

    auto result391 = callbacks.register_callback("setInteractive", [this](bool interactive) {
        isInteractive_.set(interactive);
    });
    if (!result391)
        return std::unexpected(std::move(result391.error()));

    auto result399 =
        callbacks
            .register_callback("setLounging",
                               [this](EntityId loungeableEntityId,
                                      std::optional<std::size_t> maybeAnchorIndex)
                                   -> std::expected<bool, StarException> {
                                   std::size_t anchorIndex = maybeAnchorIndex.value_or(0);
                                   auto result392 = world();
                                   if (!result392)
                                       return std::unexpected(std::move(result392.error()));
                                   auto loungeableEntity =
                                       result392->get().get<LoungeableEntity>(loungeableEntityId);
                                   {
                                       bool condition395 = static_cast<bool>(
                                           !loungeableEntity ||
                                           anchorIndex >= loungeableEntity->anchor_count());
                                       if (!condition395) {
                                           auto result394 =
                                               loungeableEntity->entities_lounging_in(anchorIndex);
                                           if (!result394)
                                               return std::unexpected(std::move(result394.error()));
                                           condition395 =
                                               static_cast<bool>(!std::move(*result394).empty());
                                       }
                                       bool condition397 = static_cast<bool>(condition395);
                                       if (!condition397) {
                                           auto result396 =
                                               loungeableEntity->lounge_anchor(anchorIndex);
                                           if (!result396)
                                               return std::unexpected(std::move(result396.error()));
                                           condition397 = static_cast<bool>(!std::move(*result396));
                                       }
                                       if (condition397)
                                           return false;
                                   }

                                   auto result398 = movementController_->set_anchor_state(
                                       {loungeableEntityId, anchorIndex});
                                   if (!result398)
                                       return std::unexpected(std::move(result398.error()));

                                   return true;
                               });
    if (!result399)
        return std::unexpected(std::move(result399.error()));

    auto result401 =
        callbacks.register_callback("resetLounging",
                                    [this]() -> std::expected<void, StarException> {
                                        auto result400 = movementController_->reset_anchor_state();
                                        if (!result400)
                                            return std::unexpected(std::move(result400.error()));
                                        return {};
                                    });
    if (!result401)
        return std::unexpected(std::move(result401.error()));

    auto result402 = callbacks.register_callback("isLounging", [this]() {
        return is<LoungeAnchor>(movementController_->entity_anchor());
    });
    if (!result402)
        return std::unexpected(std::move(result402.error()));

    auto result403 = callbacks.register_callback("loungingIn", [this]() -> std::optional<EntityId> {
        auto loungingState = lounging_in();
        if (loungingState)
            return loungingState.value_or(EntityAnchorState{}).entityId;
        else
            return {};
    });
    if (!result403)
        return std::unexpected(std::move(result403.error()));

    auto result404 =
        callbacks.register_callback("setOfferedQuests",
                                    [this](std::optional<JsonArray> const& offeredQuests)
                                        -> std::expected<void, StarException> {
                                        List<QuestArcDescriptor> parsed;
                                        if (offeredQuests) {
                                            parsed.reserve(offeredQuests->size());
                                            for (auto const& quest : *offeredQuests) {
                                                auto arc =
                                                    QuestArcDescriptor::from_json(root(), quest);
                                                if (!arc)
                                                    return std::unexpected(std::move(arc.error()));
                                                parsed.push_back(std::move(*arc));
                                            }
                                        }
                                        offeredQuests_.set(std::move(parsed));
                                        return {};
                                    });
    if (!result404)
        return std::unexpected(std::move(result404.error()));

    auto result405 =
        callbacks.register_callback("setTurnInQuests",
                                    [this](std::optional<StringList> const& turnInQuests) {
                                        turnInQuests_.set(
                                            StringSet::from(turnInQuests.value_or(StringList{})));
                                    });
    if (!result405)
        return std::unexpected(std::move(result405.error()));

    auto result407 =
        callbacks.register_image_callback("setItemSlot",
                                          [this](String const& slot, Json const& itemDescriptor)
                                              -> std::expected<Json, StarException> {
                                              auto result406 =
                                                  ItemDescriptor::create(itemDescriptor);
                                              if (!result406)
                                                  return std::unexpected(
                                                      std::move(result406.error()));
                                              return set_item_slot_(slot, std::move(*result406));
                                          });
    if (!result407)
        return std::unexpected(std::move(result407.error()));

    auto result412 =
        callbacks
            .register_callback("getItemSlot",
                               [this](String const& entry) -> std::expected<Json, StarException> {
                                   {
                                       auto result408 =
                                           maybe_enum_value<EQUIPMENT_SLOT_NAMES>(entry);
                                       if (!result408)
                                           return std::unexpected(std::move(result408.error()));
                                       if (auto equipmentSlot = std::move(*result408)) {
                                           return armor_
                                               ->item_descriptor(
                                                   static_cast<std::uint8_t>(*equipmentSlot))
                                               .to_json();
                                       } else {
                                           auto result409 = entry.equals_ignore_case("primary");
                                           if (!result409)
                                               return std::unexpected(std::move(result409.error()));
                                           if (std::move(*result409))
                                               return tools_->primary_hand_item_descriptor()
                                                   .to_json();
                                           else {
                                               auto result410 = entry.equals_ignore_case("alt");
                                               if (!result410)
                                                   return std::unexpected(
                                                       std::move(result410.error()));
                                               if (std::move(*result410))
                                                   return tools_->alt_hand_item_descriptor()
                                                       .to_json();
                                               else if (npcVariant_.items.contains(entry)) {
                                                   auto result411 = npcVariant_.items.get(entry);
                                                   if (!result411)
                                                       return std::unexpected(
                                                           std::move(result411.error()));
                                                   return result411->get().to_json();
                                               }
                                           }
                                       }
                                   }

                                   return {};
                               });
    if (!result412)
        return std::unexpected(std::move(result412.error()));

    auto result413 = callbacks.register_callback("disableWornArmor", [this](bool disable) {
        disableWornArmor_.set(disable);
    });
    if (!result413)
        return std::unexpected(std::move(result413.error()));

    auto result414 =
        callbacks.register_callback("beginPrimaryFire", [this]() { tools_->begin_primary_fire(); });
    if (!result414)
        return std::unexpected(std::move(result414.error()));
    auto result415 =
        callbacks.register_callback("beginAltFire", [this]() { tools_->begin_alt_fire(); });
    if (!result415)
        return std::unexpected(std::move(result415.error()));
    auto result416 =
        callbacks.register_callback("endPrimaryFire", [this]() { tools_->end_primary_fire(); });
    if (!result416)
        return std::unexpected(std::move(result416.error()));
    auto result417 =
        callbacks.register_callback("endAltFire", [this]() { tools_->end_alt_fire(); });
    if (!result417)
        return std::unexpected(std::move(result417.error()));
    auto result418 = callbacks.register_callback("setShifting", [this](bool shifting) {
        shifting_.set(shifting);
    });
    if (!result418)
        return std::unexpected(std::move(result418.error()));
    auto result419 = callbacks.register_callback("setDamageOnTouch", [this](bool damageOnTouch) {
        damageOnTouch_.set(damageOnTouch);
    });
    if (!result419)
        return std::unexpected(std::move(result419.error()));

    auto result421 =
        callbacks.register_callback("aimPosition", [this]() -> std::expected<Json, StarException> {
            auto result420 = aim_position();
            if (!result420)
                return std::unexpected(std::move(result420.error()));
            return json_from_vec2f(std::move(*result420));
        });
    if (!result421)
        return std::unexpected(std::move(result421.error()));

    auto result423 =
        callbacks.register_callback("setAimPosition",
                                    [this](Vec2F const& pos) -> std::expected<void, StarException> {
                                        auto result422 = world();
                                        if (!result422)
                                            return std::unexpected(std::move(result422.error()));
                                        auto aimPosition =
                                            result422->get().geometry().diff(pos, position());
                                        xAimPosition_.set(aimPosition[0]);
                                        yAimPosition_.set(aimPosition[1]);
                                        return {};
                                    });
    if (!result423)
        return std::unexpected(std::move(result423.error()));

    auto result424 =
        callbacks.register_callback("setDeathParticleBurst",
                                    [this](std::optional<String> const& deathParticleBurst) {
                                        deathParticleBurst_.set(deathParticleBurst);
                                    });
    if (!result424)
        return std::unexpected(std::move(result424.error()));

    auto result425 =
        callbacks.register_callback("setStatusText", [this](std::optional<String> const& status) {
            statusText_.set(status);
        });
    if (!result425)
        return std::unexpected(std::move(result425.error()));
    auto result426 = callbacks.register_callback("setDisplayNametag", [this](bool display) {
        displayNametag_.set(display);
    });
    if (!result426)
        return std::unexpected(std::move(result426.error()));

    auto result427 = callbacks.register_callback("setPersistent", [this](bool persistent) {
        set_persistent(persistent);
    });
    if (!result427)
        return std::unexpected(std::move(result427.error()));

    auto result428 = callbacks.register_callback("setKeepAlive", [this](bool keepAlive) {
        set_keep_alive(keepAlive);
    });
    if (!result428)
        return std::unexpected(std::move(result428.error()));

    auto result430 =
        callbacks.register_callback("setDamageTeam",
                                    [this](Json const& team) -> std::expected<void, StarException> {
                                        auto result429 = EntityDamageTeam::create(team);
                                        if (!result429)
                                            return std::unexpected(std::move(result429.error()));
                                        set_team(std::move(*result429));
                                        return {};
                                    });
    if (!result430)
        return std::unexpected(std::move(result430.error()));

    auto result431 = callbacks.register_callback("setAggressive", [this](bool aggressive) {
        aggressive_.set(aggressive);
    });
    if (!result431)
        return std::unexpected(std::move(result431.error()));

    auto result432 =
        callbacks.register_callback("setUniqueId", [this](std::optional<String> uniqueId) {
            if (auto current = maybe_world();
                current && !current->get().has_world_permission(WorldPermissionType::Build))
                return;
            set_unique_id(std::move(uniqueId));
        });
    if (!result432)
        return std::unexpected(std::move(result432.error()));

    auto result433 =
        callbacks.register_callback("setAnimationParameter", [this](String name, Json value) {
            scriptedAnimationParameters_.set(std::move(name), std::move(value));
        });
    if (!result433)
        return std::unexpected(std::move(result433.error()));

    return callbacks;
}

std::expected<void, StarException> Npc::setup_net_states_() {
    auto result434 = netGroup_.add_net_element(xAimPosition_);
    if (!result434)
        return std::unexpected(std::move(result434.error()));

    auto result435 = netGroup_.add_net_element(yAimPosition_);
    if (!result435)
        return std::unexpected(std::move(result435.error()));

    xAimPosition_.set_fixed_point_base(0.0625);
    yAimPosition_.set_fixed_point_base(0.0625);
    xAimPosition_.set_interpolator(lerp<float, float>);
    yAimPosition_.set_interpolator(lerp<float, float>);

    auto result436 = netGroup_.add_net_element(uniqueIdNetState_);
    if (!result436)
        return std::unexpected(std::move(result436.error()));

    auto result437 = netGroup_.add_net_element(teamNetState_);
    if (!result437)
        return std::unexpected(std::move(result437.error()));

    auto result438 = netGroup_.add_net_element(humanoidStateNetState_);
    if (!result438)
        return std::unexpected(std::move(result438.error()));

    auto result439 = netGroup_.add_net_element(humanoidEmoteStateNetState_);
    if (!result439)
        return std::unexpected(std::move(result439.error()));

    auto result440 = netGroup_.add_net_element(humanoidDanceNetState_);
    if (!result440)
        return std::unexpected(std::move(result440.error()));

    auto result441 = netGroup_.add_net_element(newChatMessageEvent_);
    if (!result441)
        return std::unexpected(std::move(result441.error()));

    auto result442 = netGroup_.add_net_element(chatMessage_);
    if (!result442)
        return std::unexpected(std::move(result442.error()));

    auto result443 = netGroup_.add_net_element(chatPortrait_);
    if (!result443)
        return std::unexpected(std::move(result443.error()));

    auto result444 = netGroup_.add_net_element(chatConfig_);
    if (!result444)
        return std::unexpected(std::move(result444.error()));

    auto result445 = netGroup_.add_net_element(statusText_);
    if (!result445)
        return std::unexpected(std::move(result445.error()));

    auto result446 = netGroup_.add_net_element(displayNametag_);
    if (!result446)
        return std::unexpected(std::move(result446.error()));

    auto result447 = netGroup_.add_net_element(isInteractive_);
    if (!result447)
        return std::unexpected(std::move(result447.error()));

    auto result448 = netGroup_.add_net_element(offeredQuests_);
    if (!result448)
        return std::unexpected(std::move(result448.error()));

    auto result449 = netGroup_.add_net_element(turnInQuests_);
    if (!result449)
        return std::unexpected(std::move(result449.error()));

    auto result450 = netGroup_.add_net_element(shifting_);
    if (!result450)
        return std::unexpected(std::move(result450.error()));

    auto result451 = netGroup_.add_net_element(damageOnTouch_);
    if (!result451)
        return std::unexpected(std::move(result451.error()));

    auto result452 = netGroup_.add_net_element(disableWornArmor_);
    if (!result452)
        return std::unexpected(std::move(result452.error()));

    auto result453 = netGroup_.add_net_element(deathParticleBurst_);
    if (!result453)
        return std::unexpected(std::move(result453.error()));

    auto result454 = netGroup_.add_net_element(dropPools_);
    if (!result454)
        return std::unexpected(std::move(result454.error()));

    auto result455 = netGroup_.add_net_element(aggressive_);
    if (!result455)
        return std::unexpected(std::move(result455.error()));

    auto result456 = netGroup_.add_net_element(*movementController_);
    if (!result456)
        return std::unexpected(std::move(result456.error()));

    auto result457 = netGroup_.add_net_element(*effectEmitter_);
    if (!result457)
        return std::unexpected(std::move(result457.error()));

    auto result458 = netGroup_.add_net_element(*statusController_);
    if (!result458)
        return std::unexpected(std::move(result458.error()));

    auto result459 = netGroup_.add_net_element(*armor_);
    if (!result459)
        return std::unexpected(std::move(result459.error()));

    auto result460 = netGroup_.add_net_element(*tools_);
    if (!result460)
        return std::unexpected(std::move(result460.error()));

    songbook_->set_compatibility_version(6);
    auto result461 = netGroup_.add_net_element(*songbook_);
    if (!result461)
        return std::unexpected(std::move(result461.error()));

    identityNetState_.set_compatibility_version(10);
    auto result462 = netGroup_.add_net_element(identityNetState_);
    if (!result462)
        return std::unexpected(std::move(result462.error()));

    refreshedHumanoidParameters_.set_compatibility_version(10);
    auto result463 = netGroup_.add_net_element(refreshedHumanoidParameters_);
    if (!result463)
        return std::unexpected(std::move(result463.error()));

    netHumanoid_.set_compatibility_version(10);
    auto result464 = netGroup_.add_net_element(netHumanoid_);
    if (!result464)
        return std::unexpected(std::move(result464.error()));

    scriptedAnimationParameters_.set_compatibility_version(10);
    auto result465 = netGroup_.add_net_element(scriptedAnimationParameters_);
    if (!result465)
        return std::unexpected(std::move(result465.error()));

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
            return std::unexpected(std::move(state.error()));
        if (auto emote = (*body)->set_emote_state(humanoidEmoteStateNetState_.get()); !emote)
            return std::unexpected(std::move(emote.error()));
        if (auto dance = (*body)->set_dance(humanoidDanceNetState_.get()); !dance)
            return std::unexpected(std::move(dance.error()));

        // The dynamic group switches immediately; the identity and refresh fields
        // may arrive later through interpolation.
        replaced = appliedHumanoid_.owner_before(*body) || body->owner_before(appliedHumanoid_);
        if (replaced) {
            if (auto accepted = accept_replicated_humanoid_(**body); !accepted)
                return std::unexpected(std::move(accepted.error()));
            appliedHumanoid_ = *body;
        }
        bool refreshed = refreshedHumanoidParameters_.pull_occurred();
        if (identityNetState_.pull_updated() && !initial && !replaced && !refreshed) {
            auto const& next = identityNetState_.get();
            auto const& previous = (*body)->identity();
            if (next.species == previous.species && next.imagePath == previous.imagePath) {
                if (auto applied = (*body)->set_identity(next); !applied)
                    return std::unexpected(std::move(applied.error()));
                npcVariant_.humanoidIdentity = next;
            }
        }
    }
    if (replaced) {
        if (auto restarted = restart_presentation_animator_(); !restarted)
            return std::unexpected(std::move(restarted.error()));
    }

    if (newChatMessageEvent_.pull_occurred() && !initial) {
        chatMessageUpdated_ = true;
        if (chatPortrait_.get().empty()) {
            auto result478 = mouth_position();
            if (!result478)
                return std::unexpected(std::move(result478.error()));
            pendingChatActions_.push_back(SayChatAction{entity_id(), chatMessage_.get(),
                                                        std::move(*result478), chatConfig_.get()});
        } else {
            auto result479 = mouth_position();
            if (!result479)
                return std::unexpected(std::move(result479.error()));
            pendingChatActions_.push_back(
                PortraitChatAction{entity_id(), chatPortrait_.get(), chatMessage_.get(),
                                   std::move(*result479), chatConfig_.get()});
        }
    }
    return {};
}

std::expected<Vec2F, StarException> Npc::mouth_position() const {
    auto result480 = mouth_offset(true);
    if (!result480)
        return std::unexpected(std::move(result480.error()));
    return std::move(*result480) + position();
}

std::expected<Vec2F, StarException> Npc::mouth_position(bool ignoreAdjustments) const {
    auto result481 = mouth_offset(ignoreAdjustments);
    if (!result481)
        return std::unexpected(std::move(result481.error()));
    return std::move(*result481) + position();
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
        auto result482 = mouth_position();
        if (!result482)
            return std::unexpected(std::move(result482.error()));
        pendingChatActions_.push_back(
            SayChatAction{entity_id(), message, std::move(*result482), config});
    } else {
        auto result483 = mouth_position();
        if (!result483)
            return std::unexpected(std::move(result483.error()));
        pendingChatActions_.push_back(
            PortraitChatAction{entity_id(), portrait, message, std::move(*result483), config});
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
    auto result490 = this->root().content().get<ItemDatabase>();
    if (!result490)
        return std::unexpected(std::move(result490.error()));
    auto result491 =
        std::move(*result490)->item(std::move(itemDescriptor), npcVariant_.level, npcVariant_.seed);
    if (!result491)
        return std::unexpected(std::move(result491.error()));
    auto item = std::move(*result491);

    {
        auto result492 = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(slot);
        if (!result492)
            return std::unexpected(std::move(result492.error()));
        if (auto equipmentSlot = std::move(*result492)) {
            armor_->set_item(static_cast<std::uint8_t>(*equipmentSlot), as<ArmorItem>(item));
        } else {
            auto result493 = slot.equals_ignore_case("primary");
            if (!result493)
                return std::unexpected(std::move(result493.error()));
            if (std::move(*result493)) {
                auto result494 = tools_->set_items(item, tools_->alt_hand_item());
                if (!result494)
                    return std::unexpected(std::move(result494.error()));

            } else {
                auto result495 = slot.equals_ignore_case("alt");
                if (!result495)
                    return std::unexpected(std::move(result495.error()));
                if (std::move(*result495)) {
                    auto result496 = tools_->set_items(tools_->primary_hand_item(), item);
                    if (!result496)
                        return std::unexpected(std::move(result496.error()));

                } else
                    return false;
            }
        }
    }

    return true;
}

std::expected<bool, StarException> Npc::can_use_tool_() const {
    auto result497 = should_destroy();
    if (!result497)
        return std::unexpected(std::move(result497.error()));
    bool canUse = !std::move(*result497) && !statusController_->tool_usage_suppressed();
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
    auto result509 = humanoid();
    if (!result509)
        return std::unexpected(std::move(result509.error()));
    return std::move(*result509)->arm_adjustment();
}

Vec2F Npc::velocity() const {
    return movementController_->velocity();
}

std::expected<Vec2F, StarException> Npc::aim_position() const {
    auto result510 = world();
    if (!result510)
        return std::unexpected(std::move(result510.error()));
    return result510->get().geometry().xwrap(Vec2F(xAimPosition_.get(), yAimPosition_.get()) +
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
    auto result511 = statusController_->add_ephemeral_effects(statusEffects);
    if (!result511)
        return std::unexpected(std::move(result511.error()));

    return {};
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
        auto result512 = can_use_tool_();
        if (!result512)
            return std::unexpected(std::move(result512.error()));
        if (std::move(*result512)) {
            auto result513 = mouth_position();
            if (!result513)
                return std::unexpected(std::move(result513.error()));
            songbook_->keep_alive(instrumentKind, std::move(*result513));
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
        auto result514 = enum_value<HUMANOID_EMOTE_NAMES>(emote);
        if (!result514)
            return std::unexpected(std::move(result514.error()));
        auto state = *result514;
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
        return std::unexpected(std::move(sources.error()));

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
        return std::unexpected(std::move(applied.error()));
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
    auto applied = element->get().set_humanoid_parameters(parameters);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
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
            return std::unexpected(std::move(installed.error()));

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
            return std::unexpected(std::move(bound.error()));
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
        return std::unexpected(std::move(applied.error()));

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
        return std::unexpected(std::move(bound.error()));
    actorCallbackHumanoid_ = std::move(*body);
    return {};
}

std::expected<void, StarException> Npc::bind_presentation_animator_() {
    auto body = humanoid();
    if (!body)
        return std::unexpected(std::move(body.error()));
    if (auto scripts = scriptedAnimator_.set_scripts((*body)->animation_scripts()); !scripts)
        return std::unexpected(std::move(scripts.error()));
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
        return std::unexpected(std::move(bound.error()));
    presentationCallbackHumanoid_ = std::move(*body);
    return {};
}

std::expected<void, StarException> Npc::restart_presentation_animator_() {
    if (!scriptedAnimator_.initialized() ||
        (!appliedHumanoid_.owner_before(presentationCallbackHumanoid_) &&
         !presentationCallbackHumanoid_.owner_before(appliedHumanoid_)))
        return {};

    if (auto stopped = recover_lua_script_error(scriptedAnimator_.uninit()); !stopped)
        return std::unexpected(std::move(stopped.error()));
    if (auto removed = scriptedAnimator_.remove_callbacks("animationConfig"); !removed)
        return std::unexpected(std::move(removed.error()));
    if (auto bound = bind_presentation_animator_(); !bound)
        return std::unexpected(std::move(bound.error()));
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    return recover_lua_script_error(scriptedAnimator_.init(currentWorld->get()));
}

bool Npc::force_nude() const {
    return statusController_->stat_positive("nude");
}

}  // namespace Star
