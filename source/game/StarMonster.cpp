import star.output_proxy;
import star.json;
import star.json_fields;
import star.json_schema;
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
import star.actor_system;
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
    if (auto initialized = monster->initialize_(level); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return monster;
}

std::expected<void, StarException> Monster::initialize_(std::optional<float> level) {
    auto const& variant = monsterVariant_;
    monsterLevel_ = level;

    damageOnTouch_ = false;
    aggressive_ = false;

    life_.knockedOut.set(false);

    dropPool_ = variant.dropPoolConfig;

    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto indicatorOffset =
        (*assets)->json_as<Vec2F>("/quests/quests.config:defaultIndicatorOffset");
    if (!indicatorOffset)
        return std::unexpected(std::move(indicatorOffset.error()));
    questIndicatorOffset_ = *indicatorOffset;

    set_team(EntityDamageTeam(variant.damageTeamType, variant.damageTeam));

    auto animator = [&] {
        AssetReferenceScope reference(variant.animationOrigin);
        return NetworkedAnimator::create(root(), variant.animatorConfig);
    }();
    if (!animator)
        return std::unexpected(animator.error().with_context(
            Star::format("Loading monster animation: Monster type '{}'", variant.type)));
    networkedAnimator_ = std::move(*animator);
    auto emitter = EffectEmitter::create(root());
    if (!emitter)
        return std::unexpected(std::move(emitter.error()));
    effectEmitter_ = std::move(*emitter);
    auto database = root().content().get<MonsterDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    if (auto applied = (*database)->apply_appearance_(variant, *networkedAnimator_); !applied)
        return applied;

    auto status = StatusController::create(root(), variant.statusSettings);
    if (!status)
        return std::unexpected(std::move(status.error()));
    statusController_ = std::move(*status);

    auto scripts = variant.parameters.opt<StringList>("scripts");
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (auto set = scriptComponent_.set_scripts(*scripts ? **scripts : variant.scripts); !set)
        return set;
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
        return setup;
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
        return creature;
    if (auto loaded = (*creature)->load_state_(diskStore); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return creature;
}

constexpr auto Monster::disk_traits_() {
    using namespace json_fields;
    return json_schema(required("damageOnTouch", &Monster::damageOnTouch_),
                       required("aggressive", &Monster::aggressive_),
                       required("deathParticleBurst", &Monster::deathParticleBurst_),
                       required("deathSound", &Monster::deathSound_),
                       required("activeSkillName", &Monster::activeSkillName_),
                       required("dropPool", &Monster::dropPool_));
}

std::expected<void, StarException> Monster::load_state_(Json const& diskStore) {
    using namespace json_fields;
    Json movement;
    if (auto header = read_fields(diskStore, optional("monsterLevel", monsterLevel_),
                                  required("movementState", movement));
        !header)
        return header;
    if (auto loaded = movementController_->load_state(std::move(movement)); !loaded)
        return loaded;

    auto status = diskStore.get("statusController");
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (auto loaded = statusController_->disk_load(std::move(*status)); !loaded)
        return loaded;

    if (auto state = disk_traits_().read_into(diskStore, *this); !state)
        return state;
    auto emitter = diskStore.get("effectEmitter");
    if (!emitter)
        return std::unexpected(std::move(emitter.error()));
    if (auto loaded = effectEmitter_->from_json(std::move(*emitter)); !loaded)
        return loaded;

    auto storage = diskStore.get<JsonObject>("scriptStorage");
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    if (auto loaded = scriptComponent_.set_script_storage(std::move(*storage)); !loaded)
        return loaded;

    auto uniqueId = diskStore.opt<String>("uniqueId");
    if (!uniqueId)
        return std::unexpected(std::move(uniqueId.error()));
    set_unique_id(std::move(*uniqueId));
    auto team = diskStore.find("team");
    if (!team)
        return std::unexpected(std::move(team.error()));
    if (*team) {
        auto decoded = EntityDamageTeam::create((*team)->get());
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        set_team(std::move(*decoded));
    }
    return {};
}

std::expected<Json, StarException> Monster::disk_store() const {
    auto movementState = movementController_->store_state();
    if (!movementState)
        return movementState;
    auto status = statusController_->disk_store();
    if (!status)
        return status;
    auto effects = effectEmitter_->to_json();
    if (!effects)
        return effects;
    auto monsters = root().content().get<MonsterDatabase>();
    if (!monsters)
        return std::unexpected(std::move(monsters.error()));
    auto variant = (*monsters)->write_monster_variant_to_json(monsterVariant_);
    if (!variant)
        return variant;
    auto scriptStorage = scriptComponent_.get_script_storage();
    if (!scriptStorage)
        return std::unexpected(std::move(scriptStorage.error()));
    auto team = get_team().to_json();
    if (!team)
        return team;
    JsonObject store;
    store.reserve(14);
    store.set("monsterLevel", json_from_optional(monsterLevel_));
    store.set("movementState", std::move(*movementState));
    store.set("statusController", std::move(*status));
    if (auto traits = disk_traits_().encode_into(store, *this); !traits)
        return std::unexpected(std::move(traits.error()));
    store.set("effectEmitter", std::move(*effects));
    store.set("monsterVariant", std::move(*variant));
    store.set("scriptStorage", std::move(*scriptStorage));
    store.set("uniqueId", json_from_optional(unique_id()));
    store.set("team", std::move(*team));
    return store;
}

std::expected<ByteArray, StarException> Monster::net_store(NetCompatibilityRules rules) {
    return this->root().content().get<MonsterDatabase>().and_then(
        [this, rules](auto const& database) {
            return database->write_monster_variant(monsterVariant_, rules);
        });
}

EntityType Monster::entity_type() const {
    return EntityType::Monster;
}

void Monster::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    detail.name = monsterVariant_.type.utf8();
    if (monsterLevel_)
        detail.fields.emplace_back("Level", std::format("{}", *monsterLevel_));
    detail.fields.emplace_back("Seed", std::format("{}", monsterVariant_.seed));
    add_entity_asset(detail, monsterVariant_.origin);
}

ClientEntityMode Monster::client_entity_mode() const {
    return monsterVariant_.clientEntityMode;
}

std::expected<void, StarException> Monster::init(World& world, EntityId entityId, EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return initialized;

    movementController_->init(world);
    movementController_->set_ignore_physics_entities({entityId});
    if (auto initialized = statusController_->init(*this, *movementController_); !initialized)
        return initialized;

    if (!monsterLevel_) {
        auto threatLevel = world.threat_level();
        if (!threatLevel)
            return std::unexpected(std::move(threatLevel.error()));
        monsterLevel_ = std::move(*threatLevel);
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
        if (auto effects =
                statusController_
                    ->set_persistent_effects("innate",
                                             {StatModifier(StatBaseMultiplier{"maxHealth",
                                                                              healthMultiplier})});
            !effects)
            return effects;

        auto monsterCallbacks = make_monster_callbacks_();
        if (!monsterCallbacks)
            return std::unexpected(std::move(monsterCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("monster", std::move(*monsterCallbacks));
            !installed)
            return installed;

        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return monsterVariant_.parameters.query(name, def);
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

        auto animatorCallbacks =
            lua_bindings::make_networked_animator_callbacks(*networkedAnimator_);
        if (!animatorCallbacks)
            return std::unexpected(std::move(animatorCallbacks.error()));
        if (auto installed =
                scriptComponent_.add_callbacks("animator", std::move(*animatorCallbacks));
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

        if (auto installed = scriptComponent_.add_actor_movement_callbacks(*movementController_);
            !installed)
            return installed;

        if (auto invoked = recover_lua_script_error(scriptComponent_.init(world, *this)); !invoked)
            return invoked;
    }

    if (world.is_client()) {
        if (auto configured = scriptedAnimator_.set_scripts(monsterVariant_.animationScripts);
            !configured)
            return configured;

        auto animationCallbacks =
            lua_bindings::make_scripted_animator_callbacks(*networkedAnimator_,
                                                           [this](String const& name,
                                                                  Json const& defaultValue)
                                                               -> Json {
                                                               return scriptedAnimationParameters_
                                                                   .value(name, defaultValue);
                                                           });
        if (!animationCallbacks)
            return std::unexpected(std::move(animationCallbacks.error()));
        if (auto installed =
                scriptedAnimator_.add_callbacks("animationConfig", std::move(*animationCallbacks));
            !installed)
            return installed;

        auto configCallbacks =
            lua_bindings::make_config_callbacks([this](String const& name, Json const& def) {
                return monsterVariant_.parameters.query(name, def);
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

    set_position(position());
    return {};
}

std::expected<void, StarException> Monster::uninit() {
    if (is_master()) {
        if (auto invoked = recover_lua_script_error(scriptComponent_.uninit()); !invoked)
            return invoked;

        for (std::string_view group : {"monster", "config", "entity", "animator", "status"}) {
            if (auto removed = scriptComponent_.remove_callbacks(group); !removed)
                return std::unexpected(std::move(removed.error()));
        }

        if (auto removed = scriptComponent_.remove_actor_movement_callbacks(); !removed)
            return removed;
    }
    {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (currentWorld->get().is_client()) {
            for (std::string_view group : {"animationConfig", "config", "entity"}) {
                if (auto removed = scriptedAnimator_.remove_callbacks(group); !removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    }
    if (auto stopped = statusController_->uninit(); !stopped)
        return stopped;

    movementController_->uninit();
    return Entity::uninit();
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
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> Monster::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<String, StarException> Monster::name() const {
    auto const& name = name_.get();
    return (name ? name : monsterVariant_.shortDescription).value_or("");
}

std::expected<String, StarException> Monster::description() const {
    return monsterVariant_.description.value_or("Some indescribable horror");
}

bool Monster::can_receive_hit() const {
    return in_world() && !life_.knockedOut.get() && !statusController_->invulnerable();
}

std::expected<std::optional<HitType>, StarException>
Monster::query_hit(DamageSource const& source) const {
    if (!can_receive_hit())
        return {};

    auto current = world();
    if (!current)
        return std::unexpected(std::move(current.error()));
    auto hit = source.intersects_with_poly(current->get().geometry(), damage_body());
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    return *hit ? std::optional(HitType::Hit) : std::nullopt;
}

std::expected<std::optional<PolyF>, StarException> Monster::hit_poly() const {
    return damage_body();
}

DamageBodyPose Monster::prepare_damage_body() const& {
    return {std::cref(monsterVariant_.selfDamagePoly), movementController_->rotation(), position()};
}

PolyF Monster::damage_body() const {
    PolyF hitBody;
    prepare_damage_body().transform(hitBody);
    return hitBody;
}

std::expected<List<DamageNotification>, StarException>
Monster::apply_damage(DamageRequest const& damage) {
    if (!in_world())
        return {};

    auto notifications = statusController_->apply_damage_request(damage);
    if (!notifications)
        return notifications;

    if (auto response = ActorDamageResponse::prepare(*notifications)) {
        if (auto result = response->notify(scriptComponent_, damage); !result)
            return std::unexpected(std::move(result.error()));
    }

    if (!(Monster::health() > 0.f))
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
        return level;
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
            using namespace json_fields;
            constexpr auto damage = json_read_schema(
                read_required("anchorPart", &AnimationDamageSourceTemplate::anchorPart),
                read_required("damageSource", &AnimationDamageSourceTemplate::source,
                              [](Json const& value) { return DamageSource::create(value); }));
            AnimationDamageSourceTemplate parsed;
            if (auto fields = damage.read_into(config, parsed); !fields)
                return std::unexpected(std::move(fields.error()));
            part.emplace(std::move(parsed));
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
                auto enabled = config.get<bool>("checkLineCollision", false);
                if (!enabled)
                    return std::unexpected(std::move(enabled.error()));
                std::int64_t bounces = 0;
                if (*enabled) {
                    auto count = config.get<std::int64_t>("bounces", 0);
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
    return !(Monster::health() > 0.f) || scriptComponent_.error();
}

std::expected<void, StarException> Monster::knockout() {
    life_.knockedOut.set(true);
    auto knockoutTimeResult = monsterVariant_.parameters.get<float>("knockoutTime", 1.0f);
    if (!knockoutTimeResult)
        return std::unexpected(std::move(knockoutTimeResult.error()));
    life_.remaining = *knockoutTimeResult;

    damageOnTouch_ = false;

    auto knockoutEffectResult = monsterVariant_.parameters.get<String>("knockoutEffect");
    if (!knockoutEffectResult)
        return std::unexpected(std::move(knockoutEffectResult.error()));
    String knockoutEffect = std::move(*knockoutEffectResult);
    if (!knockoutEffect.empty()) {
        if (auto configured = networkedAnimator_->set_effect_enabled(knockoutEffect, true);
            !configured)
            return configured;
    }

    using namespace json_fields;
    std::shared_ptr<JsonObject const> states;
    if (auto field =
            read_fields(monsterVariant_.parameters,
                        defaulted("knockoutAnimationStates", states, {}, &Json::object_ptr));
        !field)
        return field;
    if (!states)
        return {};
    for (auto const& [name, value] : *states) {
        auto state = value.as<String>();
        if (!state)
            return std::unexpected(std::move(state.error()));
        if (auto set = networkedAnimator_->set_state(name, std::move(*state)); !set)
            return std::unexpected(std::move(set.error()));
    }
    return {};
}

std::expected<bool, StarException> Monster::should_destroy() const {
    return life_.expired();
}

std::expected<void, StarException>
Monster::destroy(std::optional<std::reference_wrapper<RenderCallback>> renderCallback) {
    auto invoked = recover_lua_script_error(scriptComponent_.invoke("die"));
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));

    if (is_master() && !dropPool_.is_null()) {
        auto treasureDatabaseResult = this->root().content().get<TreasureDatabase>();
        if (!treasureDatabaseResult)
            return std::unexpected(std::move(treasureDatabaseResult.error()));
        auto treasureDatabase = std::move(*treasureDatabaseResult);

        String treasurePool;
        if (dropPool_.is_type(Json::Type::String)) {
            auto poolName = dropPool_.as<String>();
            if (!poolName)
                return std::unexpected(std::move(poolName.error()));
            treasurePool = std::move(*poolName);
        } else {
            // Check to see whether any of the damage types that were used to cause
            // death are in the damage pool map, if so spawn treasure from that,
            // otherwise set the treasure pool to the "default" entry.

            for (auto const& damageSourceKind : deathDamageSourceKinds_) {
                using namespace json_fields;
                if (auto pool = read_fields(dropPool_, if_present(damageSourceKind, treasurePool));
                    !pool)
                    return pool;
            }

            if (treasurePool.empty()) {
                auto defaultPool = dropPool_.get<String>("default");
                if (!defaultPool)
                    return std::unexpected(std::move(defaultPool.error()));
                treasurePool = std::move(*defaultPool);
            }
        }

        auto dropped = [&]() -> std::expected<void, StarException> {
            {
                auto level = monster_level();
                if (!level)
                    return std::unexpected(std::move(level.error()));
                auto treasure = treasureDatabase->create_treasure(treasurePool, std::move(*level));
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
                        .warn_exception(Star::format("Failed to create treasure for monster '{}'",
                                                     monsterVariant_.type),
                                        ExceptionDiagnostic(e));
                !logged)
                return logged;
        }
    }

    if (renderCallback) {
        if (!deathParticleBurst_.empty()) {
            if (auto result = networkedAnimator_->burst_particle_emitter(deathParticleBurst_);
                !result)
                return result;
        }

        if (!deathSound_.empty()) {
            if (auto played = networkedAnimator_->play_sound(deathSound_); !played)
                return played;
        }

        if (auto updated =
                networkedAnimator_->update(0.0, std::ref(networkedAnimatorDynamicTarget_));
            !updated)
            return updated;

        if (auto added =
                renderCallback->get().add_audios(networkedAnimatorDynamicTarget_.pull_new_audios());
            !added)
            return added;
        if (auto added = renderCallback->get().add_particles(
                networkedAnimatorDynamicTarget_.pull_new_particles());
            !added)
            return added;
        if (auto added =
                renderCallback->get().add_particles(statusController_->pull_new_particles());
            !added)
            return added;
    }

    deathDamageSourceKinds_.clear();

    if (is_master()) {
        if (auto configured = set_net_states_(); !configured)
            return configured;
    }
    return {};
}

std::expected<List<LightSource>, StarException> Monster::light_sources() const {
    auto lights = networkedAnimator_->light_sources(position());
    if (!lights)
        return lights;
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
    return ActorSystem::update(*this, dt);
}

std::uint64_t Monster::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> Monster::collect_render_events(RenderCallback& renderCallback) {
    if (auto added = renderCallback.add_audios(networkedAnimatorDynamicTarget_.pull_new_audios());
        !added)
        return added;
    if (auto added =
            renderCallback.add_particles(networkedAnimatorDynamicTarget_.pull_new_particles());
        !added)
        return added;
    if (auto added = renderCallback.add_particles(statusController_->pull_new_particles()); !added)
        return added;
    if (auto added = renderCallback.add_audios(statusController_->pull_new_audios()); !added)
        return added;

    if (auto collected = effectEmitter_->collect_render_events(renderCallback); !collected)
        return collected;
    if (auto added = renderCallback.add_audios(scriptedAnimator_.pull_new_audios()); !added)
        return added;
    return renderCallback.add_particles(scriptedAnimator_.pull_new_particles());
}

std::expected<void, StarException> Monster::render(RenderCallback& renderCallback) {
    AssetRenderScope rendering(entity_render_context(*this, monsterVariant_.renderLayer));
    auto interpolation = renderCallback.presentation().interpolation();
    auto sample = networkedAnimator_->sample(interpolation);
    auto parts = sample.drawables(position());
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    auto layer = monsterVariant_.renderLayer;
    auto effects = statusController_->layered_drawables(interpolation);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (!effects->back.empty()) {
        if (auto result = renderCallback.add_drawables(std::move(effects->back), layer); !result)
            return result;
    }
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
                if (auto applied =
                        drawable.image_part().add_directives_group(*metadata, directives, true);
                    !applied)
                    return std::unexpected(std::move(applied.error()));
            }
            if (auto result = renderCallback.add_drawable(std::move(drawable), layer); !result)
                return result;
        }
    }

    if (auto result = renderCallback.add_drawables(std::move(effects->front), layer); !result)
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
        return added;
    lights->clear();
    if (auto result =
            statusController_->append_light_sources(*lights,
                                                    renderCallback.presentation().interpolation());
        !result)
        return result;
    if (auto added = renderCallback.add_light_sources(*lights); !added)
        return added;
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
    return statusController_->actor_resource(StatusController::ActorResource::Health);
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

std::expected<LuaCallbacks, StarException> Monster::make_monster_callbacks_() {
    LuaCallbacks callbacks;

    if (auto registered =
            callbacks.register_callback("type", [this]() { return monsterVariant_.type; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("seed",
                                        [this]() { return Star::to_string(monsterVariant_.seed); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("uniqueParameters",
                                        [this]() { return monsterVariant_.uniqueParameters; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("level", [this]() { return monster_level(); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setDamageOnTouch",
                                                      [this](bool arg1) { damageOnTouch_ = arg1; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDamageSources",
                                        [this](std::optional<JsonArray> const& damageSources)
                                            -> std::expected<void, StarException> {
                                            List<DamageSource> parsed;
                                            for (auto const& source :
                                                 damageSources.value_or(JsonArray{})) {
                                                auto damage = DamageSource::create(source);
                                                if (!damage)
                                                    return std::unexpected(
                                                        std::move(damage.error()));
                                                parsed.push_back(std::move(*damage));
                                            }
                                            damageSources_.set(std::move(parsed));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setDamageParts",
                                                      [this](StringSet const& parts) {
                                                          animationDamageParts_.set(parts);
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setAggressive", [this](bool arg1) { aggressive_ = arg1; });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setActiveSkillName",
                                        [this](std::optional<String> const& activeSkillName) {
                                            activeSkillName_ = activeSkillName.value_or(String{});
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setDropPool",
                                        [this](Json dropPool) { dropPool_ = std::move(dropPool); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("toAbsolutePosition",
                                        [this](Vec2F const& p) { return absolute_position_(p); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("mouthPosition", [this]() { return mouth_position(); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    // This callback is registered here rather than in
    // makeActorMovementControllerCallbacks
    // because it requires access to world
    if (auto registered =
            callbacks
                .register_callback("flyTo",
                                   [this](Vec2F const& arg1) -> std::expected<void, StarException> {
                                       auto currentWorld = world();
                                       if (!currentWorld)
                                           return std::unexpected(std::move(currentWorld.error()));
                                       movementController_->control_fly(
                                           currentWorld->get().geometry().diff(arg1, position()));
                                       return {};
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setDeathParticleBurst",
                                                      [this](std::optional<String> const& arg1) {
                                                          deathParticleBurst_ =
                                                              arg1.value_or(String{});
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setDeathSound",
                                                      [this](std::optional<String> const& arg1) {
                                                          deathSound_ = arg1.value_or(String{});
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setPhysicsForces",
                                        [this](JsonArray const& forces)
                                            -> std::expected<void, StarException> {
                                            List<PhysicsForceRegion> parsed;
                                            for (auto const& force : forces) {
                                                auto region = json_to_physics_force_region(force);
                                                if (!region)
                                                    return std::unexpected(
                                                        std::move(region.error()));
                                                parsed.push_back(std::move(*region));
                                            }
                                            physicsForces_.set(std::move(parsed));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("setName", [this](String const& name) { name_.set(name); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setDisplayNametag",
                                        [this](bool display) { displayNametag_.set(display); });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("say",
                                        [this](String line,
                                               std::optional<StringMap<String>> const& tags)
                                            -> std::expected<bool, StarException> {
                                            if (tags)
                                                line = line.replace_tags(*tags, false);

                                            if (!line.empty()) {
                                                if (auto added = add_chat_message_(line); !added)
                                                    return std::unexpected(
                                                        std::move(added.error()));

                                                return true;
                                            }

                                            return false;
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered =
            callbacks.register_callback("sayPortrait",
                                        [this](String line, String portrait,
                                               std::optional<StringMap<String>> const& tags)
                                            -> std::expected<bool, StarException> {
                                            if (tags)
                                                line = line.replace_tags(*tags, false);

                                            if (!line.empty()) {
                                                if (auto added = add_chat_message_(line, portrait);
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
            callbacks.register_callback("setDamageBar",
                                        [this](String const& damageBarType)
                                            -> std::expected<void, StarException> {
                                            auto type =
                                                enum_value<DAMAGE_BAR_TYPE_NAMES>(damageBarType);
                                            if (!type)
                                                return std::unexpected(std::move(type.error()));
                                            damageBar_.set(*type);
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = callbacks.register_callback("setInteractive",
                                                      [this](bool interactive) {
                                                          interactive_.set(interactive);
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

std::expected<void, StarException> Monster::add_chat_message_(String const& message,
                                                              String const& portrait) {
    chatMessage_.set(message);
    chatPortrait_.set(portrait);
    newChatMessageEvent_.trigger();
    if (portrait.empty()) {
        auto mouth = mouth_position();
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        pendingChatActions_.push_back(SayChatAction{entity_id(), message, std::move(*mouth)});
    } else {
        auto mouth = mouth_position();
        if (!mouth)
            return std::unexpected(std::move(mouth.error()));
        pendingChatActions_.push_back(
            PortraitChatAction{entity_id(), portrait, message, std::move(*mouth)});
    }
    return {};
}

std::expected<void, StarException> Monster::setup_net_states_() {
    if (auto added = netGroup_.add_net_elements({uniqueIdNetState_,
                                                 teamNetState_,
                                                 monsterLevelNetState_,
                                                 damageOnTouchNetState_,
                                                 damageSources_,
                                                 aggressiveNetState_,
                                                 life_.knockedOut,
                                                 deathParticleBurstNetState_,
                                                 deathSoundNetState_,
                                                 activeSkillNameNetState_,
                                                 name_,
                                                 displayNametag_,
                                                 dropPoolNetState_,
                                                 physicsForces_,
                                                 *networkedAnimator_,
                                                 *movementController_,
                                                 *statusController_,
                                                 *effectEmitter_,
                                                 newChatMessageEvent_,
                                                 chatMessage_,
                                                 chatPortrait_,
                                                 damageBar_,
                                                 interactive_});
        !added)
        return added;

    // Scripted animation parameters and damage parts do not interpolate.
    if (auto added =
            netGroup_.add_net_elements({animationDamageParts_, scriptedAnimationParameters_},
                                       false);
        !added)
        return added;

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
            auto mouth = mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            pendingChatActions_.push_back(
                SayChatAction{entity_id(), chatMessage_.get(), std::move(*mouth)});
        } else {
            auto mouth = mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            pendingChatActions_.push_back(PortraitChatAction{entity_id(), chatPortrait_.get(),
                                                             chatMessage_.get(),
                                                             std::move(*mouth)});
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
    AssetRenderScope rendering(entity_render_context(*this));
    if (monsterVariant_.portraitIcon) {
        auto metadata = this->root().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto portrait = Drawable::make_image(*std::move(*metadata), *monsterVariant_.portraitIcon,
                                             1.0f, true, Vec2F());
        if (!portrait)
            return std::unexpected(std::move(portrait.error()));
        return List<Drawable>{std::move(*portrait)};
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
