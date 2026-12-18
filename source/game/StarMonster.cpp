import star.output_proxy;
import star.performance;
import star.json;
import star.json_extra;
import star.id_map;
import star.poly;
import star.casting;
import star.vector;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.logging;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.message_types;
import star.random;
import star.weighted_pool;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.thread;
import star.time;
import star.ordered_map;
import star.lru_cache;
import star.ttl_cache;
import star.audio;
import star.map;
import star.set;
import star.color;
import star.string;
import star.rect;
import star.image_metadata_database;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.a_star;
import star.lua;
import star.periodic_function;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;

import star.monster;
import star.data_stream_extra;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.entity_rendering;
import star.physics_entity;
import star.movement_controller;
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
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.lua_animation_component;
import star.lua_actor_movement_component;
import star.mobile_entity;
import star.actor_entity;
import star.effect_emitter;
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
import star.collision_block;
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
import star.item_descriptor;
import star.item_drop;
import star.stat_collection;
import star.status_effect_database;
import star.status_controller;
import star.treasure;
import star.stored_functions;

import star.networked_animator_lua_bindings;
import star.entity_lua_bindings;
import star.behavior_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.config_lua_bindings;
import star.status_controller_lua_bindings;

import star.monster_database;
import star.behavior_state;

import star.net_compatibility;
import star.byte_array;
import star.line;
import star.algorithm;
import star.matrix3;
import star.small_vector;
namespace Star {

Monster::Monster(ConstructionKey, Root& rootContext, MonsterVariant&& variant)
    : Entity(rootContext),
      monsterVariant_(std::move(variant)),
      scriptComponent_(rootContext),
      scriptedAnimator_(rootContext) {}

std::expected<std::shared_ptr<Monster>, StarException>
Monster::create(Root& rootContext, MonsterVariant&& variant, std::optional<float> level) {
    auto monster = std::make_shared<Monster>(ConstructionKey{}, rootContext, std::move(variant));
    auto initialized = monster->initialize_(level);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return monster;
}

std::expected<void, StarException> Monster::initialize_(std::optional<float> level) {
    auto const& variant = monsterVariant_;
    monsterLevel_ = level;

    damageOnTouch_ = false;
    aggressive_ = false;

    knockedOut_ = false;
    knockoutTimer_ = 0.0;

    dropPool_ = variant.dropPoolConfig;

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto indicatorConfig = (*assets)->json("/quests/quests.config:defaultIndicatorOffset");
    if (!indicatorConfig)
        return std::unexpected(std::move(indicatorConfig.error()));
    auto indicatorOffset = json_to_vec2f(*indicatorConfig);
    if (!indicatorOffset)
        return std::unexpected(std::move(indicatorOffset.error()));
    questIndicatorOffset_ = *indicatorOffset;

    set_team(EntityDamageTeam(variant.damageTeamType, variant.damageTeam));

    auto animator = NetworkedAnimator::create(root(), variant.animatorConfig);
    if (!animator)
        return std::unexpected(
            std::move(animator.error())
                .with_related(StarException(Star::format("Monster type '{}'", variant.type)),
                              "Loading monster animation"));
    networkedAnimator_ = std::move(*animator);
    auto emitter = EffectEmitter::create(root());
    if (!emitter)
        return std::unexpected(std::move(emitter.error()));
    effectEmitter_ = std::move(*emitter);
    auto database = root().content().get<MonsterDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    if (auto applied = (*database)->apply_appearance_(variant, *networkedAnimator_); !applied)
        return std::unexpected(std::move(applied.error()));

    auto status = StatusController::create(root(), variant.statusSettings);
    if (!status)
        return std::unexpected(std::move(status.error()));
    statusController_ = std::move(*status);

    auto scriptConfig = variant.parameters.opt_array("scripts");
    if (!scriptConfig)
        return std::unexpected(std::move(scriptConfig.error()));
    if (*scriptConfig) {
        auto scripts = json_to_string_list(std::move(**scriptConfig));
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (auto set = scriptComponent_.set_scripts(*scripts); !set)
            return std::unexpected(std::move(set.error()));
    } else if (auto set = scriptComponent_.set_scripts(variant.scripts); !set) {
        return std::unexpected(std::move(set.error()));
    }
    scriptComponent_.set_update_delta(variant.initialScriptDelta);

    auto defaults = ActorMovementParameters::sensible_defaults(root());
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto movementParameters = std::move(*defaults).merge(variant.movementSettings);
    if (movementParameters.standingPoly)
        movementParameters.standingPoly->scale(variant.scale);
    if (movementParameters.crouchingPoly)
        movementParameters.crouchingPoly->scale(variant.scale);
    *movementParameters.walkSpeed *= variant.walkMultiplier;
    *movementParameters.runSpeed *= variant.runMultiplier;
    *movementParameters.airJumpProfile.jumpSpeed *= variant.jumpMultiplier;
    *movementParameters.liquidJumpProfile.jumpSpeed *= variant.jumpMultiplier;
    *movementParameters.mass *= variant.weightMultiplier;
    if (!movementParameters.physicsEffectCategories)
        movementParameters.physicsEffectCategories = StringSet{"monster"};
    auto movement = ActorMovementController::create(root(), movementParameters);
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    movementController_ = std::move(*movement);

    set_persistent(variant.persistent);

    if (auto setup = setup_net_states_(); !setup)
        return std::unexpected(std::move(setup.error()));
    return set_net_states_();
}

std::expected<std::shared_ptr<Monster>, StarException> Monster::create(Root& rootContext,
                                                                       Json const& diskStore) {
    auto database = rootContext.content().get<MonsterDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto encoded = diskStore.get("monsterVariant");
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    auto variant = (*database)->read_monster_variant_from_json(*encoded);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto creature = create(rootContext, std::move(*variant), {});
    if (!creature)
        return std::unexpected(std::move(creature.error()));
    auto loaded = (*creature)->load_state_(diskStore);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return creature;
}

std::expected<void, StarException> Monster::load_state_(Json const& diskStore) {
    auto result16 = diskStore.opt_float("monsterLevel");
    if (!result16)
        return std::unexpected(std::move(result16.error()));
    monsterLevel_ = std::move(*result16);
    auto result17 = diskStore.get("movementState");
    if (!result17)
        return std::unexpected(std::move(result17.error()));
    auto result18 = movementController_->load_state(std::move(*result17));
    if (!result18)
        return std::unexpected(std::move(result18.error()));

    auto result19 = diskStore.get("statusController");
    if (!result19)
        return std::unexpected(std::move(result19.error()));
    auto result20 = statusController_->disk_load(std::move(*result19));
    if (!result20)
        return std::unexpected(std::move(result20.error()));

    auto result21 = diskStore.get_bool("damageOnTouch");
    if (!result21)
        return std::unexpected(std::move(result21.error()));
    damageOnTouch_ = std::move(*result21);
    auto result22 = diskStore.get_bool("aggressive");
    if (!result22)
        return std::unexpected(std::move(result22.error()));
    aggressive_ = std::move(*result22);
    auto result23 = diskStore.get_string("deathParticleBurst");
    if (!result23)
        return std::unexpected(std::move(result23.error()));
    deathParticleBurst_ = std::move(*result23);
    auto result24 = diskStore.get_string("deathSound");
    if (!result24)
        return std::unexpected(std::move(result24.error()));
    deathSound_ = std::move(*result24);
    auto result25 = diskStore.get_string("activeSkillName");
    if (!result25)
        return std::unexpected(std::move(result25.error()));
    activeSkillName_ = std::move(*result25);
    auto result26 = diskStore.get("dropPool");
    if (!result26)
        return std::unexpected(std::move(result26.error()));
    dropPool_ = std::move(*result26);
    auto result27 = diskStore.get("effectEmitter");
    if (!result27)
        return std::unexpected(std::move(result27.error()));
    auto result28 = effectEmitter_->from_json(std::move(*result27));
    if (!result28)
        return std::unexpected(std::move(result28.error()));

    auto result29 = diskStore.get_object("scriptStorage");
    if (!result29)
        return std::unexpected(std::move(result29.error()));
    auto result30 = scriptComponent_.set_script_storage(std::move(*result29));
    if (!result30)
        return std::unexpected(std::move(result30.error()));

    auto result31 = diskStore.opt_string("uniqueId");
    if (!result31)
        return std::unexpected(std::move(result31.error()));
    set_unique_id(std::move(*result31));
    {
        auto result32 = diskStore.contains("team");
        if (!result32)
            return std::unexpected(std::move(result32.error()));
        if (std::move(*result32)) {
            auto result33 = diskStore.get("team");
            if (!result33)
                return std::unexpected(std::move(result33.error()));
            auto result34 = EntityDamageTeam::create(std::move(*result33));
            if (!result34)
                return std::unexpected(std::move(result34.error()));
            set_team(std::move(*result34));
        }
    }
    return {};
}

std::expected<Json, StarException> Monster::disk_store() const {
    auto movementState = movementController_->store_state();
    if (!movementState)
        return std::unexpected(std::move(movementState.error()));
    auto status = statusController_->disk_store();
    if (!status)
        return std::unexpected(std::move(status.error()));
    auto effects = effectEmitter_->to_json();
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    auto monsters = root().content().get<MonsterDatabase>();
    if (!monsters)
        return std::unexpected(std::move(monsters.error()));
    auto variant = (*monsters)->write_monster_variant_to_json(monsterVariant_);
    if (!variant)
        return std::unexpected(std::move(variant.error()));
    auto scriptStorage = scriptComponent_.get_script_storage();
    if (!scriptStorage)
        return std::unexpected(std::move(scriptStorage.error()));
    auto team = get_team().to_json();
    if (!team)
        return std::unexpected(std::move(team.error()));
    return JsonObject{{"monsterLevel", json_from_optional(monsterLevel_)},
                      {"movementState", std::move(*movementState)},
                      {"statusController", std::move(*status)},
                      {"damageOnTouch", damageOnTouch_},
                      {"aggressive", aggressive()},
                      {"deathParticleBurst", deathParticleBurst_},
                      {"deathSound", deathSound_},
                      {"activeSkillName", activeSkillName_},
                      {"dropPool", dropPool_},
                      {"effectEmitter", std::move(*effects)},
                      {"monsterVariant", std::move(*variant)},
                      {"scriptStorage", std::move(*scriptStorage)},
                      {"uniqueId", json_from_optional(unique_id())},
                      {"team", std::move(*team)}};
}

std::expected<ByteArray, StarException> Monster::net_store(NetCompatibilityRules rules) {
    auto result42 = this->root().content().get<MonsterDatabase>();
    if (!result42)
        return std::unexpected(std::move(result42.error()));
    return (*result42)->write_monster_variant(monsterVariant_, rules);
}

EntityType Monster::entity_type() const {
    return EntityType::Monster;
}

ClientEntityMode Monster::client_entity_mode() const {
    return monsterVariant_.clientEntityMode;
}

std::expected<void, StarException> Monster::init(World& world, EntityId entityId, EntityMode mode) {
    auto result43 = Entity::init(world, entityId, mode);
    if (!result43)
        return std::unexpected(std::move(result43.error()));

    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    auto result44 = statusController_->init(*this, *movementController_);
    if (!result44)
        return std::unexpected(std::move(result44.error()));

    if (!monsterLevel_) {
        auto result45 = world.threat_level();
        if (!result45)
            return std::unexpected(std::move(result45.error()));
        monsterLevel_ = std::move(*result45);
    }

    if (is_master()) {
        auto functions = this->root().content().get<FunctionDatabase>();
        if (!functions)
            return std::unexpected(std::move(functions.error()));
        auto function = (*functions)->named_function(monsterVariant_.healthLevelFunction);
        if (!function)
            return std::unexpected(std::move(function.error()));
        auto level = monster_level();
        if (!level)
            return std::unexpected(std::move(level.error()));
        auto multiplier = (*function)->evaluate(*level);
        if (!multiplier)
            return std::unexpected(std::move(multiplier.error()));
        auto healthMultiplier = static_cast<float>(monsterVariant_.healthMultiplier * *multiplier);
        auto effects =
            statusController_->set_persistent_effects("innate",
                                                      {StatModifier(
                                                          StatBaseMultiplier{"maxHealth",
                                                                             healthMultiplier})});
        if (!effects)
            return std::unexpected(std::move(effects.error()));

        auto result51 = make_monster_callbacks_();
        if (!result51)
            return std::unexpected(std::move(result51.error()));
        auto result52 = scriptComponent_.add_callbacks("monster", std::move(*result51));
        if (!result52)
            return std::unexpected(std::move(result52.error()));

        auto result53 =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return monsterVariant_.parameters.query(name, def);
            });
        if (!result53)
            return std::unexpected(std::move(result53.error()));
        auto result54 = scriptComponent_.add_callbacks("config", std::move(*result53));
        if (!result54)
            return std::unexpected(std::move(result54.error()));

        auto result55 = lua_bindings::make_entity_callbacks(*this);
        if (!result55)
            return std::unexpected(std::move(result55.error()));
        auto result56 = scriptComponent_.add_callbacks("entity", std::move(*result55));
        if (!result56)
            return std::unexpected(std::move(result56.error()));

        auto result57 = lua_bindings::make_networked_animator_callbacks(*networkedAnimator_);
        if (!result57)
            return std::unexpected(std::move(result57.error()));
        auto result58 = scriptComponent_.add_callbacks("animator", std::move(*result57));
        if (!result58)
            return std::unexpected(std::move(result58.error()));

        auto result59 = lua_bindings::make_status_controller_callbacks(*statusController_);
        if (!result59)
            return std::unexpected(std::move(result59.error()));
        auto result60 = scriptComponent_.add_callbacks("status", std::move(*result59));
        if (!result60)
            return std::unexpected(std::move(result60.error()));

        auto result61 = lua_bindings::make_behavior_callbacks(this->root(), behaviors_);
        if (!result61)
            return std::unexpected(std::move(result61.error()));
        auto result62 = scriptComponent_.add_callbacks("behavior", std::move(*result61));
        if (!result62)
            return std::unexpected(std::move(result62.error()));

        auto result63 = scriptComponent_.add_actor_movement_callbacks(*movementController_);
        if (!result63)
            return std::unexpected(std::move(result63.error()));

        auto result64 = recover_lua_script_error(scriptComponent_.init(world));
        if (!result64)
            return std::unexpected(std::move(result64.error()));
    }

    if (world.is_client()) {
        auto result65 = scriptedAnimator_.set_scripts(monsterVariant_.animationScripts);
        if (!result65)
            return std::unexpected(std::move(result65.error()));

        auto result66 =
            lua_bindings::make_scripted_animator_callbacks(*networkedAnimator_,
                                                           [this](String const& name,
                                                                  Json const& defaultValue)
                                                               -> Json {
                                                               return scriptedAnimationParameters_
                                                                   .value(name, defaultValue);
                                                           });
        if (!result66)
            return std::unexpected(std::move(result66.error()));
        auto result67 = scriptedAnimator_.add_callbacks("animationConfig", std::move(*result66));
        if (!result67)
            return std::unexpected(std::move(result67.error()));

        auto result68 =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return monsterVariant_.parameters.query(name, def);
            });
        if (!result68)
            return std::unexpected(std::move(result68.error()));
        auto result69 = scriptedAnimator_.add_callbacks("config", std::move(*result68));
        if (!result69)
            return std::unexpected(std::move(result69.error()));

        auto result70 = lua_bindings::make_entity_callbacks(*this);
        if (!result70)
            return std::unexpected(std::move(result70.error()));
        auto result71 = scriptedAnimator_.add_callbacks("entity", std::move(*result70));
        if (!result71)
            return std::unexpected(std::move(result71.error()));

        auto result72 = recover_lua_script_error(scriptedAnimator_.init(world));
        if (!result72)
            return std::unexpected(std::move(result72.error()));
    }

    set_position(position());
    return {};
}

std::expected<void, StarException> Monster::uninit() {
    if (is_master()) {
        auto result73 = recover_lua_script_error(scriptComponent_.uninit());
        if (!result73)
            return std::unexpected(std::move(result73.error()));

        auto result74 = scriptComponent_.remove_callbacks("monster");
        if (!result74)
            return std::unexpected(std::move(result74.error()));

        auto result75 = scriptComponent_.remove_callbacks("config");
        if (!result75)
            return std::unexpected(std::move(result75.error()));

        auto result76 = scriptComponent_.remove_callbacks("entity");
        if (!result76)
            return std::unexpected(std::move(result76.error()));

        auto result77 = scriptComponent_.remove_callbacks("animator");
        if (!result77)
            return std::unexpected(std::move(result77.error()));

        auto result78 = scriptComponent_.remove_callbacks("status");
        if (!result78)
            return std::unexpected(std::move(result78.error()));

        auto result79 = scriptComponent_.remove_actor_movement_callbacks();
        if (!result79)
            return std::unexpected(std::move(result79.error()));
    }
    {
        auto result80 = world();
        if (!result80)
            return std::unexpected(std::move(result80.error()));
        if (result80->get().is_client()) {
            auto result81 = scriptedAnimator_.remove_callbacks("animationConfig");
            if (!result81)
                return std::unexpected(std::move(result81.error()));

            auto result82 = scriptedAnimator_.remove_callbacks("config");
            if (!result82)
                return std::unexpected(std::move(result82.error()));

            auto result83 = scriptedAnimator_.remove_callbacks("entity");
            if (!result83)
                return std::unexpected(std::move(result83.error()));
        }
    }
    auto result84 = statusController_->uninit();
    if (!result84)
        return std::unexpected(std::move(result84.error()));

    movementController_->uninit();
    auto result85 = Entity::uninit();
    if (!result85)
        return std::unexpected(std::move(result85.error()));

    return {};
}

Vec2F Monster::mouth_offset() const {
    return absolute_position_(monsterVariant_.mouthOffset) - position();
}

Vec2F Monster::feet_offset() const {
    return absolute_position_(monsterVariant_.feetOffset) - position();
}

Vec2F Monster::position() const {
    return movementController_->position();
}

RectF Monster::meta_bound_box() const {
    return monsterVariant_.metaBoundBox;
}

RectF Monster::collision_area() const {
    return movementController_->collision_poly().bounding_box();
}

Vec2F Monster::velocity() const {
    return movementController_->velocity();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Monster::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Monster::read_net_state(ByteArray const& data,
                                                           float interpolationTime,
                                                           NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> Monster::enable_interpolation(float extrapolationHint) {
    auto result89 = netGroup_.enable_net_interpolation(extrapolationHint);
    if (!result89)
        return std::unexpected(std::move(result89.error()));

    return {};
}

std::expected<void, StarException> Monster::disable_interpolation() {
    auto result90 = netGroup_.disable_net_interpolation();
    if (!result90)
        return std::unexpected(std::move(result90.error()));

    return {};
}

std::expected<String, StarException> Monster::name() const {
    auto const& name = name_.get();
    return (name ? name : monsterVariant_.shortDescription).value_or("");
}

std::expected<String, StarException> Monster::description() const {
    return monsterVariant_.description.value_or("Some indescribable horror");
}

std::expected<std::optional<HitType>, StarException>
Monster::query_hit(DamageSource const& source) const {
    if (!in_world() || knockedOut_ || statusController_->stat_positive("invulnerable"))
        return {};

    auto body = hit_poly();
    if (!body)
        return std::unexpected(std::move(body.error()));
    if (!*body)
        return std::unexpected(MonsterException("Monster has no hit polygon"));
    {
        auto result91 = world();
        if (!result91)
            return std::unexpected(std::move(result91.error()));
        auto result92 = source.intersects_with_poly(result91->get().geometry(), **body);
        if (!result92)
            return std::unexpected(std::move(result92.error()));
        if (std::move(*result92))
            return HitType::Hit;
    }

    return {};
}

std::expected<std::optional<PolyF>, StarException> Monster::hit_poly() const {
    PolyF hitBody = monsterVariant_.selfDamagePoly;
    hitBody.rotate(movementController_->rotation());
    hitBody.translate(position());
    return hitBody;
}

std::expected<List<DamageNotification>, StarException>
Monster::apply_damage(DamageRequest const& damage) {
    if (!in_world())
        return {};

    auto result93 = statusController_->apply_damage_request(damage);
    if (!result93)
        return std::unexpected(std::move(result93.error()));
    auto notifications = std::move(*result93);

    float totalDamage = 0.0f;
    for (auto const& notification : notifications)
        totalDamage += notification.healthLost;

    if (totalDamage > 0.0f) {
        auto result94 = recover_lua_script_error(
            scriptComponent_.invoke("damage", JsonObject{{"sourceId", damage.sourceEntityId},
                                                         {"damage", totalDamage},
                                                         {"sourceDamage", damage.damage},
                                                         {"sourceKind", damage.damageSourceKind}}));
        if (!result94)
            return std::unexpected(std::move(result94.error()));
    }

    if (!statusController_->resource_positive("health"))
        deathDamageSourceKinds_.add(damage.damageSourceKind);

    return notifications;
}

std::expected<List<DamageNotification>, StarException> Monster::self_damage_notifications() {
    return statusController_->pull_self_damage_notifications();
}

std::expected<float, StarException> Monster::damage_level_power_() const {
    auto functions = root().content().get<FunctionDatabase>();
    if (!functions)
        return std::unexpected(std::move(functions.error()));

    // A root reload may replace the catalog. Compare owners without keeping the
    // old database alive, and only cache a successfully evaluated exact level.
    if (monsterLevel_ &&
        damageLevelPower_.levelBits == std::bit_cast<std::uint32_t>(*monsterLevel_) &&
        !damageLevelPower_.functions.owner_before(*functions) &&
        !functions->owner_before(damageLevelPower_.functions))
        return damageLevelPower_.multiplier;

    auto function = (*functions)->named_function(monsterVariant_.powerLevelFunction);
    if (!function)
        return std::unexpected(std::move(function.error()));
    auto level = monster_level();
    if (!level)
        return std::unexpected(std::move(level.error()));
    auto multiplier = (*function)->evaluate(*level);
    if (!multiplier)
        return std::unexpected(std::move(multiplier.error()));

    damageLevelPower_ = {*functions, std::bit_cast<std::uint32_t>(*level),
                         static_cast<float>(*multiplier)};
    return damageLevelPower_.multiplier;
}

std::expected<List<DamageSource>, StarException> Monster::damage_sources() const {
    auto levelPower = damage_level_power_();
    if (!levelPower)
        return std::unexpected(std::move(levelPower.error()));

    auto const& scriptedSources = damageSources_.get();
    auto const& activeParts = animationDamageParts_.get();
    bool damageOnTouch = damageOnTouch_ && !monsterVariant_.touchDamageConfig.is_null();
    if (!damageOnTouch && activeParts.empty())
        return scriptedSources;

    List<DamageSource> sources;
    if (damageOnTouch)
        sources.reserve(scriptedSources.size() + 1);
    sources.append_range(scriptedSources);

    std::optional<float> statusPower;
    auto statusMultiplier = [&] {
        if (!statusPower)
            statusPower = statusController_->stat("powerMultiplier");
        return *statusPower;
    };

    if (damageOnTouch) {
        if (!touchDamageSourceTemplate_) {
            auto source = DamageSource::create(monsterVariant_.touchDamageConfig);
            if (!source)
                return std::unexpected(std::move(source.error()));
            touchDamageSourceTemplate_.emplace(std::move(*source));
        }
        auto& touch = sources.emplace_back(*touchDamageSourceTemplate_);
        if (std::holds_alternative<PolyF>(touch.damageArea))
            std::get<PolyF>(touch.damageArea).rotate(movementController_->rotation());
        touch.damage *= monsterVariant_.touchDamageMultiplier * *levelPower * statusMultiplier();
        touch.sourceEntityId = entity_id();
        touch.team = get_team();
    }

    if (activeParts.empty())
        return sources;

    // Animations can change between queries. Within this query, sources anchored
    // to the same part (including their knockback) use one current transform.
    using AnchorTransform = std::pair<std::reference_wrapper<String const>, Mat3F>;
    SmallVector<AnchorTransform, 4> transforms;
    auto anchorTransform = [&](String const& anchor)
        -> std::expected<std::reference_wrapper<Mat3F const>, StarException> {
        auto found = std::ranges::find_if(transforms, [&](AnchorTransform const& entry) {
            return entry.first.get() == anchor;
        });
        if (found != transforms.end())
            return std::cref(found->second);
        auto transform = networkedAnimator_->part_transformation(anchor);
        if (!transform)
            return std::unexpected(std::move(transform.error()));
        transforms.emplace_back(std::cref(anchor), std::move(*transform));
        return std::cref(transforms[transforms.size() - 1].second);
    };

    bool flipped = networkedAnimator_->flipped();
    float flipCenter = flipped ? networkedAnimator_->flipped_relative_center_line() : 0.0f;
    auto const& partConfigs = monsterVariant_.animationDamageParts;
    std::size_t nextIndex = 0;
    for (auto const& [name, config] : partConfigs) {
        auto index = nextIndex++;
        if (!activeParts.contains(name))
            continue;

        if (animationDamageSourceTemplates_.empty())
            animationDamageSourceTemplates_.resize(partConfigs.size());
        auto& part = animationDamageSourceTemplates_[index];
        if (!part) {
            auto anchor = config.get_string("anchorPart");
            if (!anchor)
                return std::unexpected(std::move(anchor.error()));
            auto damageConfig = config.get("damageSource");
            if (!damageConfig)
                return std::unexpected(std::move(damageConfig.error()));
            auto source = DamageSource::create(*damageConfig);
            if (!source)
                return std::unexpected(std::move(source.error()));
            part.emplace(AnimationDamageSourceTemplate{std::move(*anchor), std::move(*source),
                                                       std::nullopt});
        }

        auto const& source = part->source;
        bool directional = std::holds_alternative<Vec2F>(source.knockback);
        std::optional<std::reference_wrapper<Mat3F const>> transform;
        if (!std::holds_alternative<std::monostate>(source.damageArea) || directional) {
            auto resolved = anchorTransform(part->anchorPart);
            if (!resolved)
                return std::unexpected(std::move(resolved.error()));
            transform = *resolved;
        }

        bool line = std::holds_alternative<Line2F>(source.damageArea);
        if (line) {
            // Resolve the live anchor before parsing line settings, even when the
            // flag is false and the line will not emit any segments.
            if (!part->lineCollision) {
                auto enabled = config.get_bool("checkLineCollision", false);
                if (!enabled)
                    return std::unexpected(std::move(enabled.error()));
                std::int64_t bounces = 0;
                if (*enabled) {
                    auto count = config.get_int("bounces", 0);
                    if (!count)
                        return std::unexpected(std::move(count.error()));
                    bounces = *count;
                }
                part->lineCollision.emplace(
                    AnimationDamageSourceTemplate::LineCollision{*enabled, bounces});
            }
            if (!part->lineCollision->enabled)
                continue;
        }

        std::optional<Vec2F> knockback;
        if (directional) {
            knockback = transform->get().transform_point(std::get<Vec2F>(source.knockback));
            if (flipped)
                (*knockback)[0] = -(*knockback)[0];
        }
        float partPower = *levelPower * statusMultiplier();
        auto appendSource = [&]() -> DamageSource& {
            auto& output = sources.emplace_back(source);
            output.damage *= partPower;
            if (knockback)
                output.knockback = *knockback;
            return output;
        };

        if (!line) {
            auto& output = appendSource();
            if (std::holds_alternative<PolyF>(output.damageArea)) {
                auto& poly = std::get<PolyF>(output.damageArea);
                poly.transform(transform->get());
                if (flipped)
                    poly.flip_horizontal(flipCenter);
            }
            continue;
        }

        auto localLine = std::get<Line2F>(source.damageArea).transformed(transform->get());
        if (flipped)
            localLine.flip_horizontal(flipCenter);

        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        auto origin = position();
        auto worldLine = localLine.translated(origin);
        auto bounces = part->lineCollision->bounces;
        float remaining = bounces > 0 ? worldLine.length() : 0.0f;
        bool reflected = false;
        while (true) {
            auto collision =
                currentWorld->get().line_tile_collision_point(worldLine.min(), worldLine.max());
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (*collision)
                worldLine.max() = (**collision).first;
            // The first unobstructed segment retains its exact local coordinates.
            appendSource().damageArea =
                *collision || reflected ? worldLine.translated(-origin) : localLine;
            if (!*collision || bounces <= 0)
                break;

            remaining -= worldLine.length();
            if (!(remaining > 0.0f))
                break;
            --bounces;
            Vec2F direction = worldLine.direction();
            Vec2F normal((**collision).second);
            Vec2F reflection =
                direction - (2 * direction.piecewise_multiply(normal).sum() * normal);
            if (knockback) {
                auto incoming = worldLine.direction();
                // Rounded normalization can perturb acos(-1) on exact reversal.
                auto angle = incoming != Vec2F{} && reflection == -incoming
                                 ? std::numbers::pi_v<float>
                                 : reflection.angle_between(incoming);
                *knockback = knockback->rotate(angle);
            }

            worldLine.min() = (**collision).first;
            worldLine.max() = worldLine.min() + reflection * remaining;
            reflected = true;
        }
    }
    return sources;
}

std::expected<bool, StarException> Monster::should_die() {
    auto result = recover_lua_script_error(scriptComponent_.invoke<bool>("shouldDie"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result)
        return **result;
    return !statusController_->resource_positive("health") || scriptComponent_.error();
}

std::expected<void, StarException> Monster::knockout() {
    knockedOut_ = true;
    auto result113 = monsterVariant_.parameters.get_float("knockoutTime", 1.0f);
    if (!result113)
        return std::unexpected(std::move(result113.error()));
    knockoutTimer_ = std::move(*result113);

    damageOnTouch_ = false;

    auto result114 = monsterVariant_.parameters.get_string("knockoutEffect");
    if (!result114)
        return std::unexpected(std::move(result114.error()));
    String knockoutEffect = std::move(*result114);
    if (!knockoutEffect.empty()) {
        auto result115 = networkedAnimator_->set_effect_enabled(knockoutEffect, true);
        if (!result115)
            return std::unexpected(std::move(result115.error()));
    }

    auto result116 = monsterVariant_.parameters.get_object("knockoutAnimationStates", JsonObject());
    if (!result116)
        return std::unexpected(std::move(result116.error()));
    auto knockoutAnimationStates = std::move(*result116);
    for (auto const& pair : knockoutAnimationStates) {
        auto result117 = pair.second.to_string();
        if (!result117)
            return std::unexpected(std::move(result117.error()));
        auto result118 = networkedAnimator_->set_state(pair.first, std::move(*result117));
        if (!result118)
            return std::unexpected(std::move(result118.error()));
    }
    return {};
}

std::expected<bool, StarException> Monster::should_destroy() const {
    return knockedOut_ && knockoutTimer_ <= 0;
}

std::expected<void, StarException>
Monster::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    auto result119 = recover_lua_script_error(scriptComponent_.invoke("die"));
    if (!result119)
        return std::unexpected(std::move(result119.error()));

    if (is_master() && !dropPool_.is_null()) {
        auto result120 = this->root().content().get<TreasureDatabase>();
        if (!result120)
            return std::unexpected(std::move(result120.error()));
        auto treasureDatabase = std::move(*result120);

        String treasurePool;
        if (dropPool_.is_type(Json::Type::String)) {
            auto result121 = dropPool_.to_string();
            if (!result121)
                return std::unexpected(std::move(result121.error()));
            treasurePool = std::move(*result121);
        } else {
            // Check to see whether any of the damage types that were used to cause
            // death are in the damage pool map, if so spawn treasure from that,
            // otherwise set the treasure pool to the "default" entry.

            for (auto const& damageSourceKind : deathDamageSourceKinds_) {
                {
                    auto result122 = dropPool_.contains(damageSourceKind);
                    if (!result122)
                        return std::unexpected(std::move(result122.error()));
                    if (std::move(*result122)) {
                        auto result123 = dropPool_.get_string(damageSourceKind);
                        if (!result123)
                            return std::unexpected(std::move(result123.error()));
                        treasurePool = std::move(*result123);
                    }
                }
            }

            if (treasurePool.empty()) {
                auto result124 = dropPool_.get_string("default");
                if (!result124)
                    return std::unexpected(std::move(result124.error()));
                treasurePool = std::move(*result124);
            }
        }

        auto dropped = [&]() -> std::expected<void, StarException> {
            {
                auto result125 = monster_level();
                if (!result125)
                    return std::unexpected(std::move(result125.error()));
                auto result126 =
                    treasureDatabase->create_treasure(treasurePool, std::move(*result125));
                if (!result126)
                    return std::unexpected(std::move(result126.error()));
                for (auto const& treasureItem : std::move(*result126)) {
                    auto result127 = world();
                    if (!result127)
                        return std::unexpected(std::move(result127.error()));
                    auto result128 =
                        ItemDrop::create_randomized_drop(this->root(), treasureItem, position());
                    if (!result128)
                        return std::unexpected(std::move(result128.error()));
                    auto result129 = result127->get().add_entity(std::move(*result128));
                    if (!result129)
                        return std::unexpected(std::move(result129.error()));
                }
            }
            return {};
        }();
        if (!dropped) {
            auto const& e = dropped.error();
            auto result130 =
                this->root()
                    .logger()
                    .warn_exception(Star::format("Failed to create treasure for monster '{}'",
                                                 monsterVariant_.type),
                                    ExceptionDiagnostic(e));
            if (!result130)
                return std::unexpected(std::move(result130.error()));
        }
    }

    if (renderCallback) {
        if (!deathParticleBurst_.empty()) {
            auto result131 = networkedAnimator_->burst_particle_emitter(deathParticleBurst_);
            if (!result131)
                return std::unexpected(std::move(result131.error()));
        }

        if (!deathSound_.empty()) {
            auto result132 = networkedAnimator_->play_sound(deathSound_);
            if (!result132)
                return std::unexpected(std::move(result132.error()));
        }

        auto result133 = networkedAnimator_->update(0.0, std::ref(networkedAnimatorDynamicTarget_));
        if (!result133)
            return std::unexpected(std::move(result133.error()));

        auto result134 =
            renderCallback->get().add_audios(networkedAnimatorDynamicTarget_.pull_new_audios());
        if (!result134)
            return std::unexpected(std::move(result134.error()));
        auto result135 = renderCallback->get().add_particles(
            networkedAnimatorDynamicTarget_.pull_new_particles());
        if (!result135)
            return std::unexpected(std::move(result135.error()));
        auto result136 =
            renderCallback->get().add_particles(statusController_->pull_new_particles());
        if (!result136)
            return std::unexpected(std::move(result136.error()));
    }

    deathDamageSourceKinds_.clear();

    if (is_master()) {
        auto result137 = set_net_states_();
        if (!result137)
            return std::unexpected(std::move(result137.error()));
    }
    return {};
}

std::expected<List<LightSource>, StarException> Monster::light_sources() const {
    auto lights = networkedAnimator_->light_sources(position());
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    if (auto result = statusController_->append_light_sources(*lights); !result)
        return std::unexpected(std::move(result.error()));
    return lights;
}

std::expected<void, StarException> Monster::hit_other(EntityId targetEntityId,
                                                      DamageRequest const& damageRequest) {
    if (in_world() && is_master())
        statusController_->hit_other(targetEntityId, damageRequest);
    return {};
}

std::expected<void, StarException> Monster::damaged_other(DamageNotification const& damage) {
    if (in_world() && is_master())
        statusController_->damaged_other(damage);
    return {};
}

std::expected<void, StarException> Monster::update(float dt, std::uint64_t) {
    if (!in_world())
        return {};

    movementController_->set_timestep(dt);

    if (is_master()) {
        networkedAnimator_->set_flipped((movementController_->facing_direction() ==
                                         Direction::Left) != monsterVariant_.reversed);

        if (knockedOut_) {
            knockoutTimer_ -= dt;
        } else {
            {
                std::optional<Performance::Span> ai;
                if (scriptComponent_.update_ready()) {
                    physicsForces_.set({});
                    if (Performance::enabled)
                        ai.emplace(Performance::Metric::MonsterAI);
                }
                auto script = recover_lua_script_error(
                    scriptComponent_.update(scriptComponent_.update_dt(dt)));
                if (!script)
                    return std::unexpected(std::move(script.error()));
            }
            auto dying = should_die();
            if (!dying)
                return std::unexpected(std::move(dying.error()));
            if (*dying) {
                if (auto result = knockout(); !result)
                    return result;
            }
        }

        if (auto result = movementController_->tick_master(dt); !result)
            return result;
        if (auto result = statusController_->tick_master(dt); !result)
            return result;
        if (auto result = update_status_(dt); !result)
            return result;
    } else {
        if (auto result = netGroup_.tick_net_interpolation(dt); !result)
            return result;
        if (auto result = statusController_->tick_slave(dt); !result)
            return result;
        if (auto result = update_status_(dt); !result)
            return result;
        if (auto result = movementController_->tick_slave(dt); !result)
            return result;
    }

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (currentWorld->get().is_server())
        return networkedAnimator_->update(dt, std::nullopt);

    if (auto result = networkedAnimator_->update(dt, std::ref(networkedAnimatorDynamicTarget_));
        !result)
        return result;
    networkedAnimatorDynamicTarget_.update_position(position());
    auto animation = recover_lua_script_error(scriptedAnimator_.update());
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    auto& spatialLog = root().spatial_logger();
    if (spatialLog.observed())
        spatialLog.log_poly("world", movementController_->collision_body(), {255, 0, 0, 255});
    return {};
}

std::uint64_t Monster::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> Monster::collect_render_events(RenderCallback& renderCallback) {
    auto result158 = renderCallback.add_audios(networkedAnimatorDynamicTarget_.pull_new_audios());
    if (!result158)
        return std::unexpected(std::move(result158.error()));
    auto result159 =
        renderCallback.add_particles(networkedAnimatorDynamicTarget_.pull_new_particles());
    if (!result159)
        return std::unexpected(std::move(result159.error()));
    auto result162 = renderCallback.add_particles(statusController_->pull_new_particles());
    if (!result162)
        return std::unexpected(std::move(result162.error()));
    auto result163 = renderCallback.add_audios(statusController_->pull_new_audios());
    if (!result163)
        return std::unexpected(std::move(result163.error()));

    auto result164 = effectEmitter_->collect_render_events(renderCallback);
    if (!result164)
        return std::unexpected(std::move(result164.error()));
    auto result166 = renderCallback.add_audios(scriptedAnimator_.pull_new_audios());
    if (!result166)
        return std::unexpected(std::move(result166.error()));
    auto result167 = renderCallback.add_particles(scriptedAnimator_.pull_new_particles());
    if (!result167)
        return std::unexpected(std::move(result167.error()));
    return {};
}

std::expected<void, StarException> Monster::render(RenderCallback& renderCallback) {
    auto interpolation = renderCallback.presentation().interpolation();
    auto sample = networkedAnimator_->sample(interpolation);
    auto parts = sample.drawables(position());
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    auto layer = monsterVariant_.renderLayer;
    auto const& directives = statusController_->parent_directives();
    if (directives.empty()) {
        if (auto result = renderCallback.add_drawables(std::move(*parts), layer); !result)
            return result;
    } else {
        std::shared_ptr<ImageMetadataDatabase const> metadata;
        for (auto& drawable : *parts) {
            if (drawable.is_image()) {
                if (!metadata) {
                    auto loaded = root().content().get<ImageMetadataDatabase>();
                    if (!loaded)
                        return std::unexpected(std::move(loaded.error()));
                    metadata = std::move(*loaded);
                }
                auto applied =
                    drawable.image_part().add_directives_group(*metadata, directives, true);
                if (!applied)
                    return std::unexpected(std::move(applied.error()));
            }
            if (auto result = renderCallback.add_drawable(std::move(drawable), layer); !result)
                return result;
        }
    }

    auto effects = statusController_->drawables(interpolation);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (auto result = renderCallback.add_drawables(std::move(*effects), layer); !result)
        return result;
    for (auto const& [drawable, overrideLayer] : scriptedAnimator_.drawables()) {
        if (auto result = renderCallback.add_drawable(drawable, overrideLayer.value_or(layer));
            !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> Monster::render_light_sources(RenderCallback& renderCallback) {
    auto sample = networkedAnimator_->sample(renderCallback.presentation().interpolation());
    auto lights = sample.light_sources(position());
    if (!lights)
        return std::unexpected(std::move(lights.error()));
    if (auto added = renderCallback.add_light_sources(*lights); !added)
        return std::unexpected(std::move(added.error()));
    lights->clear();
    if (auto result =
            statusController_->append_light_sources(*lights,
                                                    renderCallback.presentation().interpolation());
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto added = renderCallback.add_light_sources(*lights); !added)
        return std::unexpected(std::move(added.error()));
    return renderCallback.add_light_sources(scriptedAnimator_.light_sources());
}

void Monster::set_position(Vec2F const& pos) {
    reset_presentation();
    movementController_->set_position(pos);
}

MessageResponseResult Monster::receive_message(ConnectionId sendingConnection,
                                               String const& message, JsonArray const& args) {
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

std::expected<float, StarException> Monster::max_health() const {
    auto maximum = statusController_->resource_max("health");
    if (!maximum)
        return std::unexpected(std::move(maximum.error()));
    if (!*maximum)
        return std::unexpected(MonsterException("Health resource has no maximum"));
    return **maximum;
}

float Monster::health() const {
    return statusController_->resource("health");
}

DamageBarType Monster::damage_bar() const {
    return damageBar_.get();
}

std::optional<String> Monster::animation_global_tag(String const& tagName) const {
    auto tag = networkedAnimator_->global_tag(tagName);
    if (!tag)
        return std::nullopt;
    return tag->get();
}

Vec2F Monster::absolute_position_(Vec2F relativePosition) const {
    if (movementController_->facing_direction() == Direction::Left)
        relativePosition[0] *= -1;
    if (auto rotation = movementController_->rotation(); rotation != 0)
        relativePosition = relativePosition.rotate(rotation);
    return position() + relativePosition;
}

std::expected<void, StarException> Monster::update_status_(float dt) {
    auto origin = position();
    effectEmitter_->set_source_position("normal", origin);
    effectEmitter_->set_source_position("mouth", origin + mouth_offset());
    effectEmitter_->set_source_position("feet", origin + feet_offset());
    effectEmitter_->set_direction(movementController_->facing_direction());
    return effectEmitter_->tick(dt, *entity_mode());
}

std::expected<LuaCallbacks, StarException> Monster::make_monster_callbacks_() {
    LuaCallbacks callbacks;

    auto result180 = callbacks.register_callback("type", [this]() { return monsterVariant_.type; });
    if (!result180)
        return std::unexpected(std::move(result180.error()));

    auto result181 = callbacks.register_callback("seed", [this]() {
        return Star::to_string(monsterVariant_.seed);
    });
    if (!result181)
        return std::unexpected(std::move(result181.error()));

    auto result182 = callbacks.register_callback("uniqueParameters", [this]() {
        return monsterVariant_.uniqueParameters;
    });
    if (!result182)
        return std::unexpected(std::move(result182.error()));

    auto result183 = callbacks.register_callback("level", [this]() { return monster_level(); });
    if (!result183)
        return std::unexpected(std::move(result183.error()));

    auto result184 = callbacks.register_callback("setDamageOnTouch",
                                                 [this](bool arg1) { damageOnTouch_ = arg1; });
    if (!result184)
        return std::unexpected(std::move(result184.error()));

    auto result185 =
        callbacks.register_callback("setDamageSources",
                                    [this](std::optional<JsonArray> const& damageSources)
                                        -> std::expected<void, StarException> {
                                        List<DamageSource> parsed;
                                        for (auto const& source :
                                             damageSources.value_or(JsonArray{})) {
                                            auto damage = DamageSource::create(source);
                                            if (!damage)
                                                return std::unexpected(std::move(damage.error()));
                                            parsed.push_back(std::move(*damage));
                                        }
                                        damageSources_.set(std::move(parsed));
                                        return {};
                                    });
    if (!result185)
        return std::unexpected(std::move(result185.error()));

    auto result186 = callbacks.register_callback("setDamageParts", [this](StringSet const& parts) {
        animationDamageParts_.set(parts);
    });
    if (!result186)
        return std::unexpected(std::move(result186.error()));

    auto result187 =
        callbacks.register_callback("setAggressive", [this](bool arg1) { aggressive_ = arg1; });
    if (!result187)
        return std::unexpected(std::move(result187.error()));

    auto result188 =
        callbacks.register_callback("setActiveSkillName",
                                    [this](std::optional<String> const& activeSkillName) {
                                        activeSkillName_ = activeSkillName.value_or(String{});
                                    });
    if (!result188)
        return std::unexpected(std::move(result188.error()));

    auto result189 = callbacks.register_callback("setDropPool", [this](Json dropPool) {
        dropPool_ = std::move(dropPool);
    });
    if (!result189)
        return std::unexpected(std::move(result189.error()));

    auto result190 = callbacks.register_callback("toAbsolutePosition", [this](Vec2F const& p) {
        return absolute_position_(p);
    });
    if (!result190)
        return std::unexpected(std::move(result190.error()));

    auto result191 =
        callbacks.register_callback("mouthPosition", [this]() { return mouth_position(); });
    if (!result191)
        return std::unexpected(std::move(result191.error()));

    // This callback is registered here rather than in
    // makeActorMovementControllerCallbacks
    // because it requires access to world
    auto result193 =
        callbacks.register_callback("flyTo",
                                    [this](
                                        Vec2F const& arg1) -> std::expected<void, StarException> {
                                        auto result192 = world();
                                        if (!result192)
                                            return std::unexpected(std::move(result192.error()));
                                        movementController_->control_fly(
                                            result192->get().geometry().diff(arg1, position()));
                                        return {};
                                    });
    if (!result193)
        return std::unexpected(std::move(result193.error()));

    auto result194 = callbacks.register_callback("setDeathParticleBurst",
                                                 [this](std::optional<String> const& arg1) {
                                                     deathParticleBurst_ = arg1.value_or(String{});
                                                 });
    if (!result194)
        return std::unexpected(std::move(result194.error()));

    auto result195 =
        callbacks.register_callback("setDeathSound", [this](std::optional<String> const& arg1) {
            deathSound_ = arg1.value_or(String{});
        });
    if (!result195)
        return std::unexpected(std::move(result195.error()));

    auto result196 =
        callbacks.register_callback("setPhysicsForces",
                                    [this](JsonArray const& forces)
                                        -> std::expected<void, StarException> {
                                        List<PhysicsForceRegion> parsed;
                                        for (auto const& force : forces) {
                                            auto region = json_to_physics_force_region(force);
                                            if (!region)
                                                return std::unexpected(std::move(region.error()));
                                            parsed.push_back(std::move(*region));
                                        }
                                        physicsForces_.set(std::move(parsed));
                                        return {};
                                    });
    if (!result196)
        return std::unexpected(std::move(result196.error()));

    auto result197 =
        callbacks.register_callback("setName", [this](String const& name) { name_.set(name); });
    if (!result197)
        return std::unexpected(std::move(result197.error()));
    auto result198 = callbacks.register_callback("setDisplayNametag", [this](bool display) {
        displayNametag_.set(display);
    });
    if (!result198)
        return std::unexpected(std::move(result198.error()));

    auto result200 =
        callbacks.register_callback("say",
                                    [this](String line,
                                           std::optional<StringMap<String>> const& tags)
                                        -> std::expected<bool, StarException> {
                                        if (tags)
                                            line = line.replace_tags(*tags, false);

                                        if (!line.empty()) {
                                            auto result199 = add_chat_message_(line);
                                            if (!result199)
                                                return std::unexpected(
                                                    std::move(result199.error()));

                                            return true;
                                        }

                                        return false;
                                    });
    if (!result200)
        return std::unexpected(std::move(result200.error()));

    auto result202 =
        callbacks.register_callback("sayPortrait",
                                    [this](String line, String portrait,
                                           std::optional<StringMap<String>> const& tags)
                                        -> std::expected<bool, StarException> {
                                        if (tags)
                                            line = line.replace_tags(*tags, false);

                                        if (!line.empty()) {
                                            auto result201 = add_chat_message_(line, portrait);
                                            if (!result201)
                                                return std::unexpected(
                                                    std::move(result201.error()));

                                            return true;
                                        }

                                        return false;
                                    });
    if (!result202)
        return std::unexpected(std::move(result202.error()));

    auto result204 =
        callbacks.register_callback("setDamageTeam",
                                    [this](Json const& team) -> std::expected<void, StarException> {
                                        auto result203 = EntityDamageTeam::create(team);
                                        if (!result203)
                                            return std::unexpected(std::move(result203.error()));
                                        set_team(std::move(*result203));
                                        return {};
                                    });
    if (!result204)
        return std::unexpected(std::move(result204.error()));

    auto result205 =
        callbacks.register_callback("setUniqueId", [this](std::optional<String> uniqueId) {
            set_unique_id(std::move(uniqueId));
        });
    if (!result205)
        return std::unexpected(std::move(result205.error()));

    auto result207 =
        callbacks.register_callback("setDamageBar",
                                    [this](String const& damageBarType)
                                        -> std::expected<void, StarException> {
                                        if (!DAMAGE_BAR_TYPE_NAMES)
                                            return std::unexpected(DAMAGE_BAR_TYPE_NAMES.error());
                                        auto result206 =
                                            DAMAGE_BAR_TYPE_NAMES->get_left(damageBarType);
                                        if (!result206)
                                            return std::unexpected(std::move(result206.error()));
                                        damageBar_.set(result206->get());
                                        return {};
                                    });
    if (!result207)
        return std::unexpected(std::move(result207.error()));

    auto result208 = callbacks.register_callback("setInteractive", [this](bool interactive) {
        interactive_.set(interactive);
    });
    if (!result208)
        return std::unexpected(std::move(result208.error()));

    auto result209 =
        callbacks.register_callback("setAnimationParameter", [this](String name, Json value) {
            scriptedAnimationParameters_.set(std::move(name), std::move(value));
        });
    if (!result209)
        return std::unexpected(std::move(result209.error()));

    return callbacks;
}

std::expected<void, StarException> Monster::add_chat_message_(String const& message,
                                                              String const& portrait) {
    chatMessage_.set(message);
    chatPortrait_.set(portrait);
    newChatMessageEvent_.trigger();
    if (portrait.empty()) {
        auto result210 = mouth_position();
        if (!result210)
            return std::unexpected(std::move(result210.error()));
        pendingChatActions_.push_back(SayChatAction{entity_id(), message, std::move(*result210)});
    } else {
        auto result211 = mouth_position();
        if (!result211)
            return std::unexpected(std::move(result211.error()));
        pendingChatActions_.push_back(
            PortraitChatAction{entity_id(), portrait, message, std::move(*result211)});
    }
    return {};
}

std::expected<void, StarException> Monster::setup_net_states_() {
    auto result212 = netGroup_.add_net_element(uniqueIdNetState_);
    if (!result212)
        return std::unexpected(std::move(result212.error()));

    auto result213 = netGroup_.add_net_element(teamNetState_);
    if (!result213)
        return std::unexpected(std::move(result213.error()));

    auto result214 = netGroup_.add_net_element(monsterLevelNetState_);
    if (!result214)
        return std::unexpected(std::move(result214.error()));

    auto result215 = netGroup_.add_net_element(damageOnTouchNetState_);
    if (!result215)
        return std::unexpected(std::move(result215.error()));

    auto result216 = netGroup_.add_net_element(damageSources_);
    if (!result216)
        return std::unexpected(std::move(result216.error()));

    auto result217 = netGroup_.add_net_element(aggressiveNetState_);
    if (!result217)
        return std::unexpected(std::move(result217.error()));

    auto result218 = netGroup_.add_net_element(knockedOutNetState_);
    if (!result218)
        return std::unexpected(std::move(result218.error()));

    auto result219 = netGroup_.add_net_element(deathParticleBurstNetState_);
    if (!result219)
        return std::unexpected(std::move(result219.error()));

    auto result220 = netGroup_.add_net_element(deathSoundNetState_);
    if (!result220)
        return std::unexpected(std::move(result220.error()));

    auto result221 = netGroup_.add_net_element(activeSkillNameNetState_);
    if (!result221)
        return std::unexpected(std::move(result221.error()));

    auto result222 = netGroup_.add_net_element(name_);
    if (!result222)
        return std::unexpected(std::move(result222.error()));

    auto result223 = netGroup_.add_net_element(displayNametag_);
    if (!result223)
        return std::unexpected(std::move(result223.error()));

    auto result224 = netGroup_.add_net_element(dropPoolNetState_);
    if (!result224)
        return std::unexpected(std::move(result224.error()));

    auto result225 = netGroup_.add_net_element(physicsForces_);
    if (!result225)
        return std::unexpected(std::move(result225.error()));

    auto result226 = netGroup_.add_net_element(*networkedAnimator_);
    if (!result226)
        return std::unexpected(std::move(result226.error()));

    auto result227 = netGroup_.add_net_element(*movementController_);
    if (!result227)
        return std::unexpected(std::move(result227.error()));

    auto result228 = netGroup_.add_net_element(*statusController_);
    if (!result228)
        return std::unexpected(std::move(result228.error()));

    auto result229 = netGroup_.add_net_element(*effectEmitter_);
    if (!result229)
        return std::unexpected(std::move(result229.error()));

    auto result230 = netGroup_.add_net_element(newChatMessageEvent_);
    if (!result230)
        return std::unexpected(std::move(result230.error()));

    auto result231 = netGroup_.add_net_element(chatMessage_);
    if (!result231)
        return std::unexpected(std::move(result231.error()));

    auto result232 = netGroup_.add_net_element(chatPortrait_);
    if (!result232)
        return std::unexpected(std::move(result232.error()));

    auto result233 = netGroup_.add_net_element(damageBar_);
    if (!result233)
        return std::unexpected(std::move(result233.error()));

    auto result234 = netGroup_.add_net_element(interactive_);
    if (!result234)
        return std::unexpected(std::move(result234.error()));

    // don't interpolate scripted animation parameters or animationdamageparts
    auto result235 = netGroup_.add_net_element(animationDamageParts_, false);
    if (!result235)
        return std::unexpected(std::move(result235.error()));

    auto result236 = netGroup_.add_net_element(scriptedAnimationParameters_, false);
    if (!result236)
        return std::unexpected(std::move(result236.error()));

    netGroup_.set_needs_load_callback([this](bool initial) { return get_net_states_(initial); });
    netGroup_.set_needs_store_callback([this] { return set_net_states_(); });
    return {};
}

std::expected<void, StarException> Monster::set_net_states_() {
    uniqueIdNetState_.set(unique_id());
    teamNetState_.set(get_team());
    monsterLevelNetState_.set(monsterLevel_);
    damageOnTouchNetState_.set(damageOnTouch_);
    aggressiveNetState_.set(aggressive());
    knockedOutNetState_.set(knockedOut_);
    deathParticleBurstNetState_.set(deathParticleBurst_);
    deathSoundNetState_.set(deathSound_);
    activeSkillNameNetState_.set(activeSkillName_);
    dropPoolNetState_.set(dropPool_);
    return {};
}

std::expected<void, StarException> Monster::get_net_states_(bool initial) {
    set_unique_id(uniqueIdNetState_.get());
    set_team(teamNetState_.get());
    monsterLevel_ = monsterLevelNetState_.get();
    damageOnTouch_ = damageOnTouchNetState_.get();
    aggressive_ = aggressiveNetState_.get();
    knockedOut_ = knockedOutNetState_.get();
    if (deathParticleBurstNetState_.pull_updated())
        deathParticleBurst_ = deathParticleBurstNetState_.get();
    if (deathSoundNetState_.pull_updated())
        deathSound_ = deathSoundNetState_.get();
    if (activeSkillNameNetState_.pull_updated())
        activeSkillName_ = activeSkillNameNetState_.get();
    if (dropPoolNetState_.pull_updated())
        dropPool_ = dropPoolNetState_.get();

    if (newChatMessageEvent_.pull_occurred() && !initial) {
        if (chatPortrait_.get().empty()) {
            auto result237 = mouth_position();
            if (!result237)
                return std::unexpected(std::move(result237.error()));
            pendingChatActions_.push_back(
                SayChatAction{entity_id(), chatMessage_.get(), std::move(*result237)});
        } else {
            auto result238 = mouth_position();
            if (!result238)
                return std::unexpected(std::move(result238.error()));
            pendingChatActions_.push_back(PortraitChatAction{entity_id(), chatPortrait_.get(),
                                                             chatMessage_.get(),
                                                             std::move(*result238)});
        }
    }
    return {};
}

std::expected<float, StarException> Monster::monster_level() const {
    if (!monsterLevel_)
        return std::unexpected(MonsterException("Monster level is not initialized"));
    return *monsterLevel_;
}

std::expected<Monster::SkillInfo, StarException> Monster::active_skill_info() const {
    if (activeSkillName_.empty())
        return SkillInfo{};
    auto database = root().content().get<MonsterDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto skill = (*database)->skill_info(activeSkillName_);
    if (!skill)
        return std::unexpected(std::move(skill.error()));
    return SkillInfo{std::move(skill->first), std::move(skill->second)};
}

std::expected<List<Drawable>, StarException> Monster::portrait(PortraitMode) const {
    if (monsterVariant_.portraitIcon) {
        auto result241 = this->root().content().get<ImageMetadataDatabase>();
        if (!result241)
            return std::unexpected(std::move(result241.error()));
        auto result242 = Drawable::make_image(*std::move(*result241), *monsterVariant_.portraitIcon,
                                              1.0f, true, Vec2F());
        if (!result242)
            return std::unexpected(std::move(result242.error()));
        return List<Drawable>{std::move(*result242)};
    }

    auto drawables = networkedAnimator_->portrait_drawables(!monsterVariant_.reversed);
    if (drawables)
        Drawable::scale_all(*drawables, TILE_PIXELS);
    return drawables;
}

String Monster::type_name() const {
    return monsterVariant_.type;
}

MonsterVariant Monster::monster_variant() const {
    return monsterVariant_;
}

std::optional<String> Monster::status_text() const {
    return {};
}

bool Monster::display_nametag() const {
    return displayNametag_.get();
}

std::expected<Vec3B, StarException> Monster::nametag_color() const {
    return monsterVariant_.nametagColor;
}

std::expected<Vec2F, StarException> Monster::nametag_origin() const {
    return mouth_position(false);
}

std::expected<String, StarException> Monster::nametag() const {
    return name();
}

bool Monster::aggressive() const {
    return aggressive_;
}

std::expected<std::optional<LuaValue>, StarException>
Monster::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    return recover_lua_script_error(scriptComponent_.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> Monster::eval_script(String const& code) {
    return recover_lua_script_error(scriptComponent_.eval(code));
}

std::expected<Vec2F, StarException> Monster::mouth_position() const {
    return mouth_offset() + position();
}

std::expected<Vec2F, StarException> Monster::mouth_position(bool) const {
    return mouth_position();
}

List<ChatAction> Monster::pull_pending_chat_actions() {
    return std::move(pendingChatActions_);
}

std::expected<List<PhysicsForceRegion>, StarException> Monster::force_regions() const {
    return physicsForces_.get();
}

std::expected<InteractAction, StarException> Monster::interact(InteractRequest const& request) {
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

bool Monster::is_interactive() const {
    return interactive_.get();
}

std::expected<Vec2F, StarException> Monster::quest_indicator_position() const {
    Vec2F pos = position() + questIndicatorOffset_;
    pos[1] += collision_area().y_max();
    return pos;
}

ActorMovementController& Monster::movement_controller() {
    return *movementController_;
}

StatusController& Monster::status_controller() {
    return *statusController_;
}

}  // namespace Star
