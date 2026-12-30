import star.json;
import star.json_diagnostic;
import star.json_extra;
import star.json_schema;
import star.id_map;
import star.bi_map;
import star.a_star;
import star.poly;
import star.casting;
import star.data_stream;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.game_types;
import star.data_stream_extra;
import star.ordered_map;
import star.thread;
import star.io_device;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.math_common;
import star.random;
import star.periodic;
import star.periodic_function;
import star.set;
import star.color;
import star.lua;
import star.audio;
import star.map;
import star.string;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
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
import star.platformer_astar_types;

import star.physics_entity;
import star.movement_controller;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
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
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;

import star.platformer_astar;
import star.performance;

import star.algorithm;
namespace Star {

namespace {
using namespace json_fields;
constexpr auto JUMP_PROFILE_SCHEMA =
    json_schema(optional("jumpSpeed", &ActorJumpProfile::jumpSpeed),
                optional("jumpControlForce", &ActorJumpProfile::jumpControlForce),
                optional("jumpInitialPercentage", &ActorJumpProfile::jumpInitialPercentage),
                optional("jumpHoldTime", &ActorJumpProfile::jumpHoldTime),
                optional("jumpTotalHoldTime", &ActorJumpProfile::jumpTotalHoldTime),
                optional("multiJump", &ActorJumpProfile::multiJump),
                optional("reJumpDelay", &ActorJumpProfile::reJumpDelay),
                optional("autoJump", &ActorJumpProfile::autoJump),
                optional("collisionCancelled", &ActorJumpProfile::collisionCancelled));

using Modifiers = ActorMovementModifiers;
constexpr auto MODIFIERS_SCHEMA =
    json_schema(defaulted("groundMovementModifier", &Modifiers::groundMovementModifier, 1.0f),
                defaulted("liquidMovementModifier", &Modifiers::liquidMovementModifier, 1.0f),
                defaulted("speedModifier", &Modifiers::speedModifier, 1.0f),
                defaulted("airJumpModifier", &Modifiers::airJumpModifier, 1.0f),
                defaulted("liquidJumpModifier", &Modifiers::liquidJumpModifier, 1.0f),
                defaulted("runningSuppressed", &Modifiers::runningSuppressed, false),
                defaulted("jumpingSuppressed", &Modifiers::jumpingSuppressed, false),
                defaulted("facingSuppressed", &Modifiers::facingSuppressed, false),
                defaulted("movementSuppressed", &Modifiers::movementSuppressed, false));
}  // namespace

ActorJumpProfile::ActorJumpProfile() = default;

std::expected<ActorJumpProfile, StarException> ActorJumpProfile::create(Json const& config) {
    ActorJumpProfile value;
    if (auto fields = JUMP_PROFILE_SCHEMA.read_into(config, value); !fields)
        return std::unexpected(std::move(fields.error()));
    return value;
}

Json ActorJumpProfile::to_json() const {
    return JUMP_PROFILE_SCHEMA.encode_infallible(*this);
}

namespace {
using ActorWireResult = std::expected<std::reference_wrapper<DataStream>, StarException>;

template <bool writing, typename... Fields>
requires((writing && (stream_writable<Fields> && ...)) ||
         (!writing && (stream_readable<Fields> && ...)))
ActorWireResult transfer_fields(DataStream& ds, Fields&... fields) {
    std::expected<void, StarException> result;
    auto transfer = [&](auto& field) {
        if constexpr (writing)
            result = ds.write(field);
        else
            result = ds.read(field);
        return result.has_value();
    };
    if (!(transfer(fields) && ...))
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

template <typename T>
requires std::same_as<std::remove_const_t<T>, ActorJumpProfile>
ActorWireResult transfer_jump_profile(DataStream& ds, T& p) {
    return transfer_fields<std::is_const_v<T>>(ds, p.jumpSpeed, p.jumpControlForce,
                                               p.jumpInitialPercentage, p.jumpHoldTime,
                                               p.jumpTotalHoldTime, p.multiJump, p.reJumpDelay,
                                               p.autoJump, p.collisionCancelled);
}
}  // namespace

ActorWireResult operator>>(DataStream& ds, ActorJumpProfile& profile) {
    return transfer_jump_profile(ds, profile);
}

ActorWireResult operator<<(DataStream& ds, ActorJumpProfile const& profile) {
    return transfer_jump_profile(ds, profile);
}

std::expected<ActorMovementParameters, StarException>
ActorMovementParameters::sensible_defaults(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/default_actor_movement.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto object = config->object_ref(); !object)
        return std::unexpected(json_diagnostic::leaf(std::move(object.error()), *config, "object"));
    return create(*config);
}

ActorMovementParameters::ActorMovementParameters() = default;

std::expected<ActorMovementParameters, StarException>
ActorMovementParameters::create(Json const& config) {
    using namespace json_fields;
    ActorMovementParameters value;
    if (config.is_null())
        return value;

    constexpr auto physics =
        json_read_schema(read_optional("mass", &ActorMovementParameters::mass),
                         read_optional("gravityMultiplier",
                                       &ActorMovementParameters::gravityMultiplier),
                         read_optional("liquidBuoyancy", &ActorMovementParameters::liquidBuoyancy),
                         read_optional("airBuoyancy", &ActorMovementParameters::airBuoyancy),
                         read_optional("bounceFactor", &ActorMovementParameters::bounceFactor),
                         read_optional("stopOnFirstBounce",
                                       &ActorMovementParameters::stopOnFirstBounce),
                         read_optional("enableSurfaceSlopeCorrection",
                                       &ActorMovementParameters::enableSurfaceSlopeCorrection),
                         read_optional("slopeSlidingFactor",
                                       &ActorMovementParameters::slopeSlidingFactor),
                         read_optional("maxMovementPerStep",
                                       &ActorMovementParameters::maxMovementPerStep),
                         read_optional("maximumCorrection",
                                       &ActorMovementParameters::maximumCorrection),
                         read_optional("speedLimit", &ActorMovementParameters::speedLimit));
    if (auto result = physics.read_into(config, value); !result)
        return std::unexpected(std::move(result.error()));
    struct Polygons {
        Json collision, standing, crouching;
    } polygons;
    constexpr auto shapes =
        json_read_schema(read_if_present("collisionPoly", &Polygons::collision),
                         read_if_present("standingPoly", &Polygons::standing),
                         read_if_present("crouchingPoly", &Polygons::crouching));
    if (auto result = shapes.read_into(config, polygons); !result)
        return std::unexpected(std::move(result.error()));
    auto const& [collision, standing, crouching] = polygons;

    // Decode only the selected polygons, standing first. Both poses may use the same fallback.
    auto standingPoly = (standing.is_null() ? collision : standing).opt<PolyF>();
    if (!standingPoly)
        return std::unexpected(std::move(standingPoly.error()));
    value.standingPoly = std::move(*standingPoly);
    if (standing.is_null() && crouching.is_null()) {
        value.crouchingPoly = value.standingPoly;
    } else {
        auto crouchingPoly = (crouching.is_null() ? collision : crouching).opt<PolyF>();
        if (!crouchingPoly)
            return std::unexpected(std::move(crouchingPoly.error()));
        value.crouchingPoly = std::move(*crouchingPoly);
    }

    constexpr auto movement =
        json_read_schema(read_optional("stickyCollision",
                                       &ActorMovementParameters::stickyCollision),
                         read_optional("stickyForce", &ActorMovementParameters::stickyForce),
                         read_optional("walkSpeed", &ActorMovementParameters::walkSpeed),
                         read_optional("runSpeed", &ActorMovementParameters::runSpeed),
                         read_optional("flySpeed", &ActorMovementParameters::flySpeed),
                         read_optional("airFriction", &ActorMovementParameters::airFriction),
                         read_optional("liquidFriction", &ActorMovementParameters::liquidFriction),
                         read_optional("minimumLiquidPercentage",
                                       &ActorMovementParameters::minimumLiquidPercentage),
                         read_optional("liquidImpedance",
                                       &ActorMovementParameters::liquidImpedance),
                         read_optional("normalGroundFriction",
                                       &ActorMovementParameters::normalGroundFriction),
                         read_optional("ambulatingGroundFriction",
                                       &ActorMovementParameters::ambulatingGroundFriction),
                         read_optional("groundForce", &ActorMovementParameters::groundForce),
                         read_optional("airForce", &ActorMovementParameters::airForce),
                         read_optional("liquidForce", &ActorMovementParameters::liquidForce),
                         read_defaulted("airJumpProfile", &ActorMovementParameters::airJumpProfile,
                                        {}, ActorJumpProfile::create),
                         read_defaulted("liquidJumpProfile",
                                        &ActorMovementParameters::liquidJumpProfile, {},
                                        ActorJumpProfile::create),
                         read_optional("fallStatusSpeedMin",
                                       &ActorMovementParameters::fallStatusSpeedMin),
                         read_optional("fallThroughSustainFrames",
                                       &ActorMovementParameters::fallThroughSustainFrames),
                         read_optional("maximumPlatformCorrection",
                                       &ActorMovementParameters::maximumPlatformCorrection),
                         read_optional("maximumPlatformCorrectionVelocityFactor",
                                       &ActorMovementParameters::
                                           maximumPlatformCorrectionVelocityFactor),
                         read_optional("physicsEffectCategories",
                                       &ActorMovementParameters::physicsEffectCategories),
                         read_optional("groundMovementMinimumSustain",
                                       &ActorMovementParameters::groundMovementMinimumSustain),
                         read_optional("groundMovementMaximumSustain",
                                       &ActorMovementParameters::groundMovementMaximumSustain),
                         read_optional("groundMovementCheckDistance",
                                       &ActorMovementParameters::groundMovementCheckDistance),
                         read_optional("collisionEnabled",
                                       &ActorMovementParameters::collisionEnabled),
                         read_optional("frictionEnabled",
                                       &ActorMovementParameters::frictionEnabled),
                         read_optional("gravityEnabled", &ActorMovementParameters::gravityEnabled),
                         read_optional("pathExploreRate",
                                       &ActorMovementParameters::pathExploreRate));
    if (auto result = movement.read_into(config, value); !result)
        return std::unexpected(std::move(result.error()));
    return value;
}

std::expected<Json, StarException> ActorMovementParameters::to_json() const {
    auto standingPolyJson = json_from_optional(standingPoly, json_from_polyf);
    if (!standingPolyJson)
        return standingPolyJson;
    auto crouchingPolyJson = json_from_optional(crouchingPoly, json_from_polyf);
    if (!crouchingPolyJson)
        return crouchingPolyJson;
    auto physicsEffectCategoriesJson =
        json_from_optional(physicsEffectCategories, json_from_string_set);
    if (!physicsEffectCategoriesJson)
        return physicsEffectCategoriesJson;

    return JsonObject{{"mass", json_from_optional(mass)},
                      {"gravityMultiplier", json_from_optional(gravityMultiplier)},
                      {"liquidBuoyancy", json_from_optional(liquidBuoyancy)},
                      {"airBuoyancy", json_from_optional(airBuoyancy)},
                      {"bounceFactor", json_from_optional(bounceFactor)},
                      {"stopOnFirstBounce", json_from_optional(stopOnFirstBounce)},
                      {"enableSurfaceSlopeCorrection",
                       json_from_optional(enableSurfaceSlopeCorrection)},
                      {"slopeSlidingFactor", json_from_optional(slopeSlidingFactor)},
                      {"maxMovementPerStep", json_from_optional(maxMovementPerStep)},
                      {"maximumCorrection", json_from_optional(maximumCorrection)},
                      {"speedLimit", json_from_optional(speedLimit)},
                      {"standingPoly", *standingPolyJson},
                      {"crouchingPoly", *crouchingPolyJson},
                      {"stickyCollision", json_from_optional(stickyCollision)},
                      {"stickyForce", json_from_optional(stickyForce)},
                      {"walkSpeed", json_from_optional(walkSpeed)},
                      {"runSpeed", json_from_optional(runSpeed)},
                      {"flySpeed", json_from_optional(flySpeed)},
                      {"airFriction", json_from_optional(airFriction)},
                      {"liquidFriction", json_from_optional(liquidFriction)},
                      {"minimumLiquidPercentage", json_from_optional(minimumLiquidPercentage)},
                      {"liquidImpedance", json_from_optional(liquidImpedance)},
                      {"normalGroundFriction", json_from_optional(normalGroundFriction)},
                      {"ambulatingGroundFriction", json_from_optional(ambulatingGroundFriction)},
                      {"groundForce", json_from_optional(groundForce)},
                      {"airForce", json_from_optional(airForce)},
                      {"liquidForce", json_from_optional(liquidForce)},
                      {"airJumpProfile", airJumpProfile.to_json()},
                      {"liquidJumpProfile", liquidJumpProfile.to_json()},
                      {"fallStatusSpeedMin", json_from_optional(fallStatusSpeedMin)},
                      {"fallThroughSustainFrames", json_from_optional(fallThroughSustainFrames)},
                      {"maximumPlatformCorrection", json_from_optional(maximumPlatformCorrection)},
                      {"maximumPlatformCorrectionVelocityFactor",
                       json_from_optional(maximumPlatformCorrectionVelocityFactor)},
                      {"physicsEffectCategories", *physicsEffectCategoriesJson},
                      {"groundMovementMinimumSustain",
                       json_from_optional(groundMovementMinimumSustain)},
                      {"groundMovementMaximumSustain",
                       json_from_optional(groundMovementMaximumSustain)},
                      {"groundMovementCheckDistance",
                       json_from_optional(groundMovementCheckDistance)},
                      {"collisionEnabled", json_from_optional(collisionEnabled)},
                      {"frictionEnabled", json_from_optional(frictionEnabled)},
                      {"gravityEnabled", json_from_optional(gravityEnabled)},
                      {"pathExploreRate", json_from_optional(pathExploreRate)}};
}

namespace {
// A single patch writes only engaged fields. Resolving base + patch selects
// the source before copying, so overwritten polygons and sets are never copied.
template <class T, class Patch>
requires std::same_as<std::remove_cvref_t<Patch>, std::optional<T>> &&
         std::assignable_from<std::optional<T>&, Patch>
void merge_field(std::optional<T>& dest, Patch&& patch) {
    if (patch)
        dest = std::forward<Patch>(patch);
}

template <std::copyable T>
void merge_field(std::optional<T>& dest, std::optional<T> const& base,
                 std::optional<T> const& patch) {
    dest = patch ? patch : base;
}

template <class T>
concept jump_profile_source = std::same_as<std::remove_cvref_t<T>, ActorJumpProfile>;

template <jump_profile_source... Sources>
requires(sizeof...(Sources) == 1 || sizeof...(Sources) == 2)
void merge_fields(ActorJumpProfile& dest, Sources&&... sources) {
    merge_field(dest.jumpSpeed, sources.jumpSpeed...);
    merge_field(dest.jumpControlForce, sources.jumpControlForce...);
    merge_field(dest.jumpInitialPercentage, sources.jumpInitialPercentage...);
    merge_field(dest.jumpHoldTime, sources.jumpHoldTime...);
    merge_field(dest.jumpTotalHoldTime, sources.jumpTotalHoldTime...);
    merge_field(dest.multiJump, sources.multiJump...);
    merge_field(dest.reJumpDelay, sources.reJumpDelay...);
    merge_field(dest.autoJump, sources.autoJump...);
    merge_field(dest.collisionCancelled, sources.collisionCancelled...);
}

template <class T>
concept actor_parameter_source = std::same_as<std::remove_cvref_t<T>, ActorMovementParameters>;

template <actor_parameter_source... Sources>
requires(sizeof...(Sources) == 1 || sizeof...(Sources) == 2)
void merge_fields(ActorMovementParameters& dest, Sources&&... sources) {
    merge_field(dest.mass, sources.mass...);
    merge_field(dest.gravityMultiplier, sources.gravityMultiplier...);
    merge_field(dest.liquidBuoyancy, sources.liquidBuoyancy...);
    merge_field(dest.airBuoyancy, sources.airBuoyancy...);
    merge_field(dest.bounceFactor, sources.bounceFactor...);
    merge_field(dest.stopOnFirstBounce, sources.stopOnFirstBounce...);
    merge_field(dest.enableSurfaceSlopeCorrection, sources.enableSurfaceSlopeCorrection...);
    merge_field(dest.slopeSlidingFactor, sources.slopeSlidingFactor...);
    merge_field(dest.maxMovementPerStep, sources.maxMovementPerStep...);
    merge_field(dest.maximumCorrection, sources.maximumCorrection...);
    merge_field(dest.speedLimit, sources.speedLimit...);
    merge_field(dest.standingPoly, std::forward<Sources>(sources).standingPoly...);
    merge_field(dest.crouchingPoly, std::forward<Sources>(sources).crouchingPoly...);
    merge_field(dest.stickyCollision, sources.stickyCollision...);
    merge_field(dest.stickyForce, sources.stickyForce...);
    merge_field(dest.walkSpeed, sources.walkSpeed...);
    merge_field(dest.runSpeed, sources.runSpeed...);
    merge_field(dest.flySpeed, sources.flySpeed...);
    merge_field(dest.airFriction, sources.airFriction...);
    merge_field(dest.liquidFriction, sources.liquidFriction...);
    merge_field(dest.minimumLiquidPercentage, sources.minimumLiquidPercentage...);
    merge_field(dest.liquidImpedance, sources.liquidImpedance...);
    merge_field(dest.normalGroundFriction, sources.normalGroundFriction...);
    merge_field(dest.ambulatingGroundFriction, sources.ambulatingGroundFriction...);
    merge_field(dest.groundForce, sources.groundForce...);
    merge_field(dest.airForce, sources.airForce...);
    merge_field(dest.liquidForce, sources.liquidForce...);
    merge_fields(dest.airJumpProfile, sources.airJumpProfile...);
    merge_fields(dest.liquidJumpProfile, sources.liquidJumpProfile...);
    merge_field(dest.fallStatusSpeedMin, sources.fallStatusSpeedMin...);
    merge_field(dest.fallThroughSustainFrames, sources.fallThroughSustainFrames...);
    merge_field(dest.maximumPlatformCorrection, sources.maximumPlatformCorrection...);
    merge_field(dest.maximumPlatformCorrectionVelocityFactor,
                sources.maximumPlatformCorrectionVelocityFactor...);
    merge_field(dest.physicsEffectCategories,
                std::forward<Sources>(sources).physicsEffectCategories...);
    merge_field(dest.groundMovementMinimumSustain, sources.groundMovementMinimumSustain...);
    merge_field(dest.groundMovementMaximumSustain, sources.groundMovementMaximumSustain...);
    merge_field(dest.groundMovementCheckDistance, sources.groundMovementCheckDistance...);
    merge_field(dest.collisionEnabled, sources.collisionEnabled...);
    merge_field(dest.frictionEnabled, sources.frictionEnabled...);
    merge_field(dest.gravityEnabled, sources.gravityEnabled...);
    merge_field(dest.pathExploreRate, sources.pathExploreRate...);
}
}  // namespace

ActorMovementParameters ActorMovementParameters::merge(ActorMovementParameters const& patch) const {
    ActorMovementParameters merged;
    merge_fields(merged, *this, patch);
    return merged;
}

void ActorMovementParameters::merge_from(ActorMovementParameters const& patch) {
    merge_fields(*this, patch);
}

void ActorMovementParameters::merge_from(ActorMovementParameters&& patch) {
    merge_fields(*this, std::move(patch));
}

namespace {
template <typename T>
requires std::same_as<std::remove_const_t<T>, ActorMovementParameters>
ActorWireResult transfer_movement_parameters(DataStream& ds, T& p) {
    // The three groundMovement sustain/distance settings are JSON-only.
    return transfer_fields<std::is_const_v<T>>(ds, p.mass, p.gravityMultiplier, p.liquidBuoyancy,
                                               p.airBuoyancy, p.bounceFactor, p.stopOnFirstBounce,
                                               p.enableSurfaceSlopeCorrection, p.slopeSlidingFactor,
                                               p.maxMovementPerStep, p.maximumCorrection,
                                               p.speedLimit, p.standingPoly, p.crouchingPoly,
                                               p.stickyCollision, p.stickyForce, p.walkSpeed,
                                               p.runSpeed, p.flySpeed, p.airFriction,
                                               p.liquidFriction, p.minimumLiquidPercentage,
                                               p.liquidImpedance, p.normalGroundFriction,
                                               p.ambulatingGroundFriction, p.groundForce,
                                               p.airForce, p.liquidForce, p.airJumpProfile,
                                               p.liquidJumpProfile, p.fallStatusSpeedMin,
                                               p.fallThroughSustainFrames,
                                               p.maximumPlatformCorrection,
                                               p.maximumPlatformCorrectionVelocityFactor,
                                               p.physicsEffectCategories, p.collisionEnabled,
                                               p.frictionEnabled, p.gravityEnabled,
                                               p.pathExploreRate);
}
}  // namespace

ActorWireResult operator>>(DataStream& ds, ActorMovementParameters& parameters) {
    return transfer_movement_parameters(ds, parameters);
}

ActorWireResult operator<<(DataStream& ds, ActorMovementParameters const& parameters) {
    return transfer_movement_parameters(ds, parameters);
}

ActorMovementModifiers::ActorMovementModifiers() {
    groundMovementModifier = 1.0f;
    liquidMovementModifier = 1.0f;
    speedModifier = 1.0f;
    airJumpModifier = 1.0f;
    liquidJumpModifier = 1.0f;
    runningSuppressed = false;
    jumpingSuppressed = false;
    facingSuppressed = false;
    movementSuppressed = false;
}

std::expected<ActorMovementModifiers, StarException>
ActorMovementModifiers::create(Json const& config) {
    ActorMovementModifiers value;
    if (config.is_null())
        return value;

    if (auto fields = MODIFIERS_SCHEMA.read_into(config, value); !fields)
        return std::unexpected(std::move(fields.error()));
    return value;
}

Json ActorMovementModifiers::to_json() const {
    return MODIFIERS_SCHEMA.encode_infallible(*this);
}

ActorMovementModifiers ActorMovementModifiers::combine(ActorMovementModifiers const& rhs) const {
    ActorMovementModifiers res = *this;

    res.groundMovementModifier *= rhs.groundMovementModifier;
    res.liquidMovementModifier *= rhs.liquidMovementModifier;
    res.speedModifier *= rhs.speedModifier;
    res.airJumpModifier *= rhs.airJumpModifier;
    res.liquidJumpModifier *= rhs.liquidJumpModifier;
    res.runningSuppressed = res.runningSuppressed || rhs.runningSuppressed;
    res.jumpingSuppressed = res.jumpingSuppressed || rhs.jumpingSuppressed;
    res.facingSuppressed = res.facingSuppressed || rhs.facingSuppressed;
    res.movementSuppressed = res.movementSuppressed || rhs.movementSuppressed;

    return res;
}

namespace {
template <typename T>
requires std::same_as<std::remove_const_t<T>, ActorMovementModifiers>
ActorWireResult transfer_movement_modifiers(DataStream& ds, T& m) {
    return transfer_fields<std::is_const_v<T>>(ds, m.groundMovementModifier,
                                               m.liquidMovementModifier, m.speedModifier,
                                               m.airJumpModifier, m.liquidJumpModifier,
                                               m.runningSuppressed, m.jumpingSuppressed,
                                               m.facingSuppressed, m.movementSuppressed);
}
}  // namespace

ActorWireResult operator>>(DataStream& ds, ActorMovementModifiers& modifiers) {
    return transfer_movement_modifiers(ds, modifiers);
}

ActorWireResult operator<<(DataStream& ds, ActorMovementModifiers const& modifiers) {
    return transfer_movement_modifiers(ds, modifiers);
}

ActorMovementController::ActorMovementController(ConstructionKey, Root& root)
    : MovementController(root) {}

std::expected<std::shared_ptr<ActorMovementController>, StarException>
ActorMovementController::create(Root& root, ActorMovementParameters const& parameters) {
    auto controller = std::make_shared<ActorMovementController>(ConstructionKey{}, root);
    if (auto initialized = controller->initialize({}); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto added = controller->add_net_elements(
            {controller->walking_, controller->running_, controller->movingDirection_,
             controller->facingDirection_, controller->crouching_, controller->flying_,
             controller->falling_, controller->canJump_, controller->jumping_,
             controller->groundMovement_, controller->liquidMovement_, controller->anchorState_});
        !added)
        return std::unexpected(std::move(added.error()));

    if (auto configured = controller->reset_base_parameters(parameters); !configured)
        return std::unexpected(std::move(configured.error()));
    return controller;
}

ActorMovementParameters const& ActorMovementController::base_parameters() const {
    return baseParameters_;
}

std::expected<void, StarException>
ActorMovementController::update_base_parameters(ActorMovementParameters const& parameters) {
    auto merged = baseParameters_.merge(parameters);
    if (auto valid = validate_motion_(merged); !valid)
        return valid;
    apply_mc_parameters_(merged);
    navigation_.movement_changed(baseParameters_, merged);
    baseParameters_ = std::move(merged);
    return {};
}

std::expected<void, StarException>
ActorMovementController::reset_base_parameters(ActorMovementParameters const& parameters) {
    auto defaults = ActorMovementParameters::sensible_defaults(root());
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    defaults->merge_from(parameters);
    if (auto valid = validate_motion_(*defaults); !valid)
        return valid;
    apply_mc_parameters_(*defaults);
    navigation_.movement_changed(baseParameters_, *defaults);
    baseParameters_ = std::move(*defaults);
    return {};
}

ActorMovementModifiers const& ActorMovementController::base_modifiers() const {
    return baseModifiers_;
}

void ActorMovementController::update_base_modifiers(ActorMovementModifiers const& modifiers) {
    baseModifiers_ = baseModifiers_.combine(modifiers);
}

void ActorMovementController::reset_base_modifiers(ActorMovementModifiers const& modifiers) {
    baseModifiers_ = modifiers;
}

void ActorMovementController::uninit() {
    navigation_.stop();
    MovementController::uninit();
}

std::expected<Json, StarException> ActorMovementController::store_state() const {
    auto movingName = enum_name<DIRECTION_NAMES>(moving_direction());
    if (!movingName)
        return std::unexpected(std::move(movingName.error()));
    auto facingName = enum_name<DIRECTION_NAMES>(facingDirection_.get());
    if (!facingName)
        return std::unexpected(std::move(facingName.error()));
    return JsonObject{{"position", json_from_vec2f(MovementController::position())},
                      {"velocity", json_from_vec2f(velocity())},
                      {"rotation", MovementController::rotation()},
                      {"movingDirection", String(*movingName)},
                      {"facingDirection", String(*facingName)},
                      {"crouching", crouching_.get()}};
}

std::expected<void, StarException> ActorMovementController::load_state(Json const& state) {
    if (auto loaded = MovementController::load_state(state); !loaded)
        return loaded;
    auto movingName = state.get<String>("movingDirection");
    if (!movingName)
        return std::unexpected(std::move(movingName.error()));
    auto movingDirection = enum_value<DIRECTION_NAMES>(*movingName);
    if (!movingDirection)
        return std::unexpected(std::move(movingDirection.error()));
    auto facingName = state.get<String>("facingDirection");
    if (!facingName)
        return std::unexpected(std::move(facingName.error()));
    auto facingDirection = enum_value<DIRECTION_NAMES>(*facingName);
    if (!facingDirection)
        return std::unexpected(std::move(facingDirection.error()));
    auto crouchingValue = state.get<bool>("crouching");
    if (!crouchingValue)
        return std::unexpected(std::move(crouchingValue.error()));
    set_moving_direction_(*movingDirection);
    facingDirection_.set(*facingDirection);
    crouching_.set(*crouchingValue);
    return {};
}

std::expected<void, StarException>
ActorMovementController::set_anchor_state(EntityAnchorState anchorState) {
    return do_set_anchor_state_(anchorState);
}

std::expected<void, StarException> ActorMovementController::reset_anchor_state() {
    return do_set_anchor_state_({});
}

std::optional<EntityAnchorState> ActorMovementController::anchor_state() const {
    return anchorState_.get();
}

std::shared_ptr<EntityAnchor const> ActorMovementController::entity_anchor() const {
    return entityAnchor_;
}

Vec2F ActorMovementController::position() const {
    if (entityAnchor_)
        return entityAnchor_->position;
    return MovementController::position();
}

float ActorMovementController::rotation() const {
    if (entityAnchor_)
        return entityAnchor_->angle;
    return MovementController::rotation();
}

bool ActorMovementController::walking() const {
    return walking_.get();
}

bool ActorMovementController::running() const {
    return running_.get();
}

Direction ActorMovementController::moving_direction() const {
    return nativeMovingDirection_.value_or(movingDirection_.get());
}

void ActorMovementController::set_moving_direction_(Direction direction) {
    if (nativeMovingDirection_)
        nativeMovingDirection_ = direction;
    else
        movingDirection_.set(direction);
}

void ActorMovementController::set_network_moving_direction(std::optional<Direction> direction) {
    if (direction) {
        if (!nativeMovingDirection_)
            nativeMovingDirection_ = movingDirection_.get();
        movingDirection_.set(*direction);
    } else if (nativeMovingDirection_) {
        movingDirection_.set(*nativeMovingDirection_);
        nativeMovingDirection_.reset();
    }
}

Direction ActorMovementController::facing_direction() const {
    if (entityAnchor_)
        return entityAnchor_->direction;
    return facingDirection_.get();
}

bool ActorMovementController::crouching() const {
    return crouching_.get();
}

bool ActorMovementController::flying() const {
    return flying_.get();
}

bool ActorMovementController::falling() const {
    return falling_.get();
}

bool ActorMovementController::can_jump() const {
    return canJump_.get();
}

bool ActorMovementController::jumping() const {
    return jumping_.get();
}

bool ActorMovementController::ground_movement() const {
    return groundMovement_.get();
}

bool ActorMovementController::liquid_movement() const {
    return liquidMovement_.get();
}

bool ActorMovementController::pathfinding() const {
    return navigation_.pathfinding();
}

void ActorMovementController::control_rotation(float rotationRate) {
    intent_.rotationRate += rotationRate;
}

void ActorMovementController::control_acceleration(Vec2F const& acceleration) {
    intent_.acceleration += acceleration;
}

void ActorMovementController::control_force(Vec2F const& force) {
    intent_.force += force;
}

void ActorMovementController::control_approach_velocity(Vec2F const& targetVelocity,
                                                        float maxControlForce) {
    intent_.approaches.push_back({targetVelocity, maxControlForce});
}

void ActorMovementController::control_approach_velocity_along_angle(float angle,
                                                                    float targetVelocity,
                                                                    float maxControlForce,
                                                                    bool positiveOnly) {
    intent_.axialApproaches.push_back({angle, targetVelocity, maxControlForce, positiveOnly});
}

void ActorMovementController::control_approach_x_velocity(float targetXvelocity,
                                                          float maxControlForce) {
    control_approach_velocity_along_angle(0, targetXvelocity, maxControlForce, false);
}

void ActorMovementController::control_approach_y_velocity(float targetYvelocity,
                                                          float maxControlForce) {
    control_approach_velocity_along_angle(std::numbers::pi / 2, targetYvelocity, maxControlForce,
                                          false);
}

void ActorMovementController::control_parameters(ActorMovementParameters const& parameters) {
    if (intent_.parameters)
        intent_.parameters->merge_from(parameters);
    else
        intent_.parameters.emplace(parameters);
}

void ActorMovementController::control_modifiers(ActorMovementModifiers const& modifiers) {
    intent_.modifiers = intent_.modifiers.combine(modifiers);
}

void ActorMovementController::control_move(Direction direction, bool run) {
    intent_.current.move = direction;
    intent_.current.run = run;
}

void ActorMovementController::control_face(Direction direction) {
    intent_.current.face = direction;
}

void ActorMovementController::control_down() {
    intent_.current.down = true;
}

void ActorMovementController::control_crouch() {
    intent_.current.crouch = true;
}

void ActorMovementController::control_jump(bool jumpEvenIfUnable) {
    intent_.current.jump = true;
    intent_.current.forceJump |= jumpEvenIfUnable;
}

void ActorMovementController::control_fly(Vec2F const& velocity) {
    intent_.current.fly = velocity;
}

std::expected<std::optional<bool>, StarException>
ActorMovementController::path_move(Vec2F const& position,
                                   std::optional<platformer_a_star::Parameters> const& parameters) {
    return navigation_.request(*this, position, parameters);
}

std::expected<std::optional<bool>, StarException> ActorMovementController::control_path_move(
    Vec2F const& position, bool run,
    std::optional<platformer_a_star::Parameters> const& parameters) {
    return navigation_.request(*this, position, parameters, run);
}

struct ActorMovementController::Navigation::State {
    // A probe owns a search but not movement. A control arms it for this tick;
    // completion belongs to that exact request until collected once.
    struct Request {
        Vec2F target;
        std::optional<bool> run;
        std::optional<bool> completed;
        bool tracking;
    };

    explicit State(World& world) : controller(world) {}

    PathController controller;
    std::optional<Request> active;
};

bool ActorMovementController::Navigation::pathfinding() const {
    return state_ && state_->active && !state_->active->completed &&
           state_->controller.pathfinding();
}

std::optional<Direction> ActorMovementController::Navigation::facing() const {
    return state_ && state_->active && state_->active->run ? state_->controller.facing()
                                                           : std::nullopt;
}

void ActorMovementController::Navigation::finish_tick() {
    if (state_ && state_->active)
        state_->active->run.reset();
}

void ActorMovementController::Navigation::cancel() {
    if (state_ && !(state_->active && state_->active->completed))
        stop();
}

void ActorMovementController::Navigation::stop() {
    if (state_) {
        state_->controller.retired_ = true;
        state_.reset();
    }
}

void ActorMovementController::Navigation::movement_changed(ActorMovementParameters const& before,
                                                           ActorMovementParameters const& after) {
    if (!state_ || !state_->active)
        return;
    if (before.pathExploreRate == after.pathExploreRate &&
        platformer_a_star::PathFinder::same_movement(before, after))
        return;
    if (state_.use_count() > 1 || state_->active->completed)
        stop();
    else
        state_->controller.reset();
}

std::expected<std::optional<bool>, StarException> ActorMovementController::Navigation::request(
    ActorMovementController& actor, Vec2F target,
    std::optional<platformer_a_star::Parameters> const& policy, std::optional<bool> run) {
    performance::counter(performance::Metric::ActorPathRequests, 1);
    if (state_ && state_->active && state_->active->target == target &&
        (!policy || state_->controller.parameters_ == *policy)) {
        auto& active = *state_->active;
        if (auto completed = active.completed) {
            state_->active.reset();
            return completed;
        }

        // Only skip work that cannot make progress. Synchronous probes each
        // spend a slice; queued searches must poll again once the owner ran them.
        auto const& controller = state_->controller;
        if (state_.use_count() > 1 || controller.reusable_(target)) {
            if (run)
                active.run = run;
            performance::counter(performance::Metric::ActorPathReused, 1);
            return std::nullopt;
        }
    }

    // The local lease below pins edges across door script callbacks. A nested
    // replacement needs its own controller, not a mutation of the borrowed edge.
    if (!state_ || state_.use_count() > 1) {
        auto world = actor.world();
        if (!world)
            return std::unexpected(std::move(world.error()));
        auto next = std::make_shared<State>(world->get());
        if (state_ && !policy)
            next->controller.parameters_ = state_->controller.parameters_;
        stop();
        state_ = std::move(next);
    }

    auto state = state_;
    auto& controller = state->controller;
    auto& active = state->active;
    bool changed = policy && controller.set_parameters(*policy);
    if (!active || changed || active->target != target) {
        // Replacement probes don't inherit controls. Once the actor is tracking
        // a moving target, preserve the controller's drift tolerance and splice
        // policy, or small changes every tick can starve a budgeted search.
        bool tracking = active && active->tracking && !changed && target != actor.position();
        if (active && !changed && !tracking)
            controller.reset();
        active.emplace(target, run, std::nullopt, tracking);
    } else if (run) {
        active->run = run;
    }

    auto result = controller.find_path(actor, target);
    if (result && state != state_)
        return std::nullopt;
    if (!result || *result) {
        controller.reset();
        active.reset();
    }
    return result;
}

std::expected<bool, StarException>
ActorMovementController::Navigation::advance(ActorMovementController& actor,
                                             ActorMovementParameters const& parameters,
                                             ActorMovementModifiers const& modifiers, float dt) {
    if (!state_ || (state_->active && state_->active->completed))
        return false;

    auto const& commands = actor.intent_.current;
    if (!state_->active || !state_->active->run || modifiers.movementSuppressed || commands.move ||
        commands.crouch || commands.down || commands.jump || commands.fly ||
        !actor.intent_.approaches.empty() || !actor.intent_.axialApproaches.empty()) {
        stop();
        return false;
    }
    if (actor.applied_force_region()) {
        state_->controller.reset();
        return false;
    }

    auto state = state_;
    auto& controller = state->controller;
    auto& active = *state->active;
    active.tracking = true;
    bool run = *active.run;
    bool searching = controller.pathfinding();
    auto routeTarget = controller.target_position();
    auto result = searching ? controller.find_path(actor, active.target)
                            : controller.move(actor, parameters, modifiers, run, dt);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (state != state_)
        return false;

    // A small target drift can keep the previous route until its last edge.
    // Reaching that waypoint isn't a receipt for the replacement destination.
    if (*result && (searching || routeTarget == active.target))
        active.completed = **result;
    auto action = controller.current_action();
    auto facing = controller.facing();
    if (*result)
        controller.reset();

    // A search that just found its first edge still takes a normal physics tick.
    if (searching)
        return false;
    if (auto applied = actor.apply_path_step_(parameters, run, action, facing); !applied)
        return std::unexpected(std::move(applied.error()));
    return true;
}

std::expected<void, StarException>
ActorMovementController::apply_path_step_(ActorMovementParameters const& parameters, bool run,
                                          std::optional<platformer_a_star::Action> action,
                                          std::optional<Direction> pathFacing) {
    bool onGround = false;
    if (action) {
        using namespace platformer_a_star;
        walking_.set(action == Action::Walk && !run);
        running_.set(action == Action::Walk && run);
        flying_.set(action == Action::Fly || action == Action::Swim);
        falling_.set((action == Action::Arc && y_velocity() < 0.0f) || action == Action::Drop);
        jumping_.set(action == Action::Arc && y_velocity() >= 0.0f);

        onGround = action == Action::Walk || action == Action::Drop || action == Action::Jump;
        if (action == Action::Land || action == Action::Jump) {
            auto inLiquid = liquid_percentage() >= parameters.minimumLiquidPercentage.value_or(1.0);
            liquidMovement_.set(inLiquid);
            groundMovement_.set(!inLiquid);
            onGround = !inLiquid && onGround;
        } else {
            liquidMovement_.set(action == Action::Swim);
            groundMovement_.set(action != Action::Arc && action != Action::Swim);
        }
    } else {
        walking_.set(false);
        running_.set(false);
    }
    auto face = intent_.current.face;
    auto facing = (face ? face : pathFacing).value_or(facingDirection_.get());
    facingDirection_.set(facing);
    set_moving_direction_(pathFacing.value_or(facingDirection_.get()));

    apply_mc_parameters_(parameters);
    // Path movement replaces integration, but not liquid and force-region sampling.
    if (auto result = update_liquid_percentage(); !result)
        return result;
    if (auto result = update_force_regions(); !result)
        return result;
    set_on_ground(onGround);
    return {};
}

void ActorMovementController::set_move_speed_multiplier(float scale) {
    motor_.speedScale = scale;
}

void ActorMovementController::clear_controls() {
    navigation_.cancel();
    finish_controls_();
}

void ActorMovementController::finish_controls_() {
    intent_.clear();
    navigation_.finish_tick();
}

void ActorMovementController::MotionIntent::clear() {
    rotationRate = 0;
    acceleration = {};
    force = {};
    approaches.clear();
    axialApproaches.clear();
    current = {};
    parameters.reset();
    modifiers = ActorMovementModifiers();
}

void ActorMovementController::MotionIntent::apply_forces(MovementController& body,
                                                         float speedModifier) const {
    body.rotate(rotationRate);
    body.accelerate(acceleration);
    body.force(force);
    for (auto const& command : approaches)
        body.approach_velocity(command.targetVelocity * speedModifier, command.maxControlForce);
    for (auto const& command : axialApproaches)
        body.approach_velocity_along_angle(command.alongAngle,
                                           command.targetVelocity * speedModifier,
                                           command.maxControlForce, command.positiveOnly);
}

void ActorMovementController::Motor::prepare(MotionIntent& input,
                                             ActorMovementParameters const& parameters) {
    auto& commands = input.current;
    if (commands.fly)
        commands.move.reset();
    if ((commands.down && !input.previousDown) || commands.fly)
        dropFrames = *parameters.fallThroughSustainFrames;
    else if (dropFrames > 0)
        --dropFrames;
}

bool ActorMovementController::Motor::probe_ground(ActorMovementParameters const& parameters,
                                                  bool grounded, float dt) {
    float sustain = *parameters.groundMovementMaximumSustain;
    ground.tick(dt);
    if (grounded) {
        ground = GameTimer(sustain);
        return false;
    }
    return !ground.ready() && *parameters.groundMovementCheckDistance > 0 &&
           sustain - ground.remaining > *parameters.groundMovementMinimumSustain;
}

bool ActorMovementController::Motor::jump(MotionIntent const& input,
                                          ActorJumpProfile const& profile,
                                          ActorMovementModifiers const& modifiers, bool liquid,
                                          float impedance, float correctionY, bool jumping,
                                          float dt, MovementController& body) {
    auto const& commands = input.current;
    bool pressed = commands.jump && (!modifiers.jumpingSuppressed || commands.forceJump);
    bool edge = reJump.ready() && pressed && (*profile.autoJump || !input.previousJump);
    bool start = edge && (!ground.ready() || *profile.multiJump || commands.forceJump);
    // An unsuccessful fresh press is not a continuation of the previous jump.
    bool sustain = !edge && jumping && pressed && (!hold || !hold->ready()) &&
                   (!*profile.collisionCancelled || correctionY >= 0.0f);
    if (!start)
        reJump.tick(dt);
    if (!start && !sustain)
        return false;

    float speed = *profile.jumpSpeed;
    if (liquid)
        speed *= 1.f - impedance;
    float modifier = liquid ? modifiers.liquidJumpModifier : modifiers.airJumpModifier;
    if (start) {
        reJump = GameTimer(*profile.reJumpDelay);
        if (*profile.jumpHoldTime >= 0)
            hold.emplace(*profile.jumpHoldTime);
        else
            hold.reset();
        body.set_y_velocity(body.y_velocity() + speed * *profile.jumpInitialPercentage * modifier);
        ground = {};
    } else {
        if (hold)
            hold->tick(dt);
        body.approach_y_velocity(speed * modifier, *profile.jumpControlForce * modifier);
    }
    return true;
}

void ActorMovementController::Motor::walk(MotionIntent const& input,
                                          ActorMovementParameters const& parameters,
                                          ActorMovementModifiers const& modifiers, bool running,
                                          bool liquid, float impedance, float surfaceX,
                                          MovementController& body) {
    auto move = input.current.move;
    if (move) {
        float speed =
            (running ? *parameters.runSpeed : *parameters.walkSpeed) * modifiers.speedModifier;
        targetX = *move == Direction::Left ? -speed : speed;
    }
    targetX *= speedScale;
    if (liquid)
        targetX *= 1.f - impedance;
    if (targetX == 0)
        return;
    float desired = targetX + surfaceX;
    float current = body.x_velocity();
    // Never brake an actor already travelling faster in the requested direction.
    if (!(std::abs(desired) > std::abs(current) || (targetX < 0) != (current < 0)))
        return;

    float force = *parameters.airForce;
    if (body.on_ground())
        force = *parameters.groundForce * modifiers.groundMovementModifier;
    else if (liquid)
        force = *parameters.liquidForce * modifiers.liquidMovementModifier;
    body.approach_x_velocity(desired, force);
}

std::optional<Direction>
ActorMovementController::Motor::fly(Vec2F velocity, ActorMovementParameters const& parameters,
                                    ActorMovementModifiers const& modifiers, bool liquid,
                                    float impedance, MovementController& body) {
    if (velocity.magnitude_squared() != 0)
        velocity = velocity.normalized() * *parameters.flySpeed;
    if (liquid)
        body.approach_velocity(velocity * (1.f - impedance) * modifiers.speedModifier,
                               *parameters.liquidForce * modifiers.liquidMovementModifier);
    else
        body.approach_velocity(velocity * modifiers.speedModifier, *parameters.airForce);
    ground = {};
    if (velocity[0] > 0)
        return Direction::Right;
    if (velocity[0] < 0)
        return Direction::Left;
    return {};
}

std::expected<void, StarException>
ActorMovementController::drive_(World& world, MotionIntent& input,
                                ActorMovementParameters const& parameters,
                                ActorMovementModifiers const& modifiers, float dt) {
    motor_.prepare(input, parameters);
    // Body configuration uses the previous stride and crouch state, not this turn's.
    apply_mc_parameters_(parameters);
    motor_.targetX = 0;
    input.apply_forces(*this, modifiers.speedModifier);

    float immersion = liquid_percentage();
    bool liquid = immersion >= *parameters.minimumLiquidPercentage;
    liquidMovement_.set(liquid);
    float impedance = *parameters.liquidImpedance * immersion;
    auto const& commands = input.current;
    bool running = commands.run && !modifiers.runningSuppressed;
    std::optional<Direction> direction;
    if (commands.fly) {
        direction = motor_.fly(*commands.fly, parameters, modifiers, liquid, impedance, *this);
    } else {
        if (motor_.probe_ground(parameters, on_ground(), dt)) {
            auto body = collision_body();
            body.translate({0, -*parameters.groundMovementCheckDistance});
            auto collision =
                world.poly_collision(body, {CollisionKind::Block, CollisionKind::Dynamic,
                                            CollisionKind::Platform, CollisionKind::Slippery});
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (!*collision)
                motor_.ground = {};
        }

        auto const& profile = liquid ? parameters.liquidJumpProfile : parameters.airJumpProfile;
        jumping_.set(motor_.jump(input, profile, modifiers, liquid, impedance,
                                 collision_correction()[1], jumping_.get(), dt, *this));
        motor_.walk(input, parameters, modifiers, running, liquid, impedance, surface_velocity()[0],
                    *this);
        direction = commands.move;
    }

    if (direction)
        set_moving_direction_(*direction);
    if (!modifiers.facingSuppressed) {
        if (commands.face)
            facingDirection_.set(*commands.face);
        else if (direction)
            facingDirection_.set(*direction);
        else if (auto facing = navigation_.facing())
            facingDirection_.set(*facing);
    }
    groundMovement_.set(!motor_.ground.ready());
    if (groundMovement_.get()) {
        running_.set(running && commands.move);
        walking_.set(!running && commands.move);
        crouching_.set(commands.crouch && !commands.move);
    }
    flying_.set(commands.fly.has_value());
    falling_.set(y_velocity() < *parameters.fallStatusSpeedMin && !groundMovement_.get());
    return {};
}

std::expected<void, StarException> ActorMovementController::tick_master(float dt) {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    std::shared_ptr<EntityAnchor const> newAnchor;
    if (auto anchorState = anchorState_.get()) {
        if (auto anchorableEntity = as<AnchorableEntity>(worldRef.entity(anchorState->entityId))) {
            auto anchorValue = anchorableEntity->anchor(anchorState->positionIndex);
            if (!anchorValue)
                return std::unexpected(std::move(anchorValue.error()));
            newAnchor = std::move(*anchorValue);
        }
    }

    if (newAnchor)
        entityAnchor_ = newAnchor;
    else if (auto result = reset_anchor_state(); !result)
        return result;

    if (entityAnchor_) {
        navigation_.cancel();
        walking_.set(false);
        running_.set(false);
        crouching_.set(false);
        flying_.set(false);
        falling_.set(false);
        canJump_.set(false);
        jumping_.set(false);
        groundMovement_.set(false);
        liquidMovement_.set(false);

        set_velocity((entityAnchor_->position - MovementController::position()) / dt);
        if (auto result = MovementController::tick_master(dt); !result)
            return result;
        set_position(entityAnchor_->position);
    } else {
        auto const merged = intent_.parameters.transform(
            [this](ActorMovementParameters const& patch) { return baseParameters_.merge(patch); });
        auto const& activeParameters = merged ? *merged : baseParameters_;
        auto activeModifiers = baseModifiers_.combine(intent_.modifiers);

        auto& commands = intent_.current;
        if (activeModifiers.movementSuppressed)
            commands.suppress();

        auto moved = navigation_.advance(*this, activeParameters, activeModifiers, dt);
        if (!moved)
            return std::unexpected(std::move(moved.error()));
        if (*moved) {
            finish_controls_();
            return {};
        }

        if (auto result = drive_(worldRef, intent_, activeParameters, activeModifiers, dt); !result)
            return result;
        if (auto result = MovementController::tick_master(dt); !result)
            return result;

        intent_.commit();
        auto const& profile = liquidMovement_.get() ? activeParameters.liquidJumpProfile
                                                    : activeParameters.airJumpProfile;
        canJump_.set(motor_.reJump.ready() && (!motor_.ground.ready() || *profile.multiJump));
    }

    finish_controls_();
    return {};
}

std::expected<void, StarException> ActorMovementController::tick_slave(float dt) {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    if (auto result = MovementController::tick_slave(dt); !result)
        return result;

    entityAnchor_.reset();
    if (auto anchorState = anchorState_.get()) {
        if (auto anchorableEntity = as<AnchorableEntity>(worldRef.entity(anchorState->entityId))) {
            auto anchorValue = anchorableEntity->anchor(anchorState->positionIndex);
            if (!anchorValue)
                return std::unexpected(std::move(anchorValue.error()));
            entityAnchor_ = std::move(*anchorValue);
        }
    }
    return {};
}

std::expected<void, StarException>
ActorMovementController::validate_motion_(ActorMovementParameters const& parameters) {
    if (!parameters.fallThroughSustainFrames)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'fallThroughSustainFrames'"));
    if (!parameters.minimumLiquidPercentage)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'minimumLiquidPercentage'"));
    if (!parameters.liquidImpedance)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'liquidImpedance'"));
    if (!parameters.flySpeed)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'flySpeed'"));
    if (!parameters.liquidForce)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'liquidForce'"));
    if (!parameters.airForce)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'airForce'"));
    if (!parameters.groundMovementMinimumSustain)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'groundMovementMinimumSustain'"));
    if (!parameters.groundMovementMaximumSustain)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'groundMovementMaximumSustain'"));
    if (!parameters.groundMovementCheckDistance)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'groundMovementCheckDistance'"));
    if (!parameters.runSpeed)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'runSpeed'"));
    if (!parameters.walkSpeed)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'walkSpeed'"));
    if (!parameters.groundForce)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'groundForce'"));
    if (!parameters.fallStatusSpeedMin)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'fallStatusSpeedMin'"));
    if (!parameters.gravityMultiplier)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'gravityMultiplier'"));
    if (!parameters.crouchingPoly)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'crouchingPoly'"));
    if (!parameters.standingPoly)
        return std::unexpected(
            ActorMovementControllerException("Missing actor movement parameter 'standingPoly'"));
    if (!parameters.airJumpProfile.jumpSpeed)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.jumpSpeed'"));
    if (!parameters.airJumpProfile.autoJump)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.autoJump'"));
    if (!parameters.airJumpProfile.multiJump)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.multiJump'"));
    if (!parameters.airJumpProfile.collisionCancelled)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.collisionCancelled'"));
    if (!parameters.airJumpProfile.reJumpDelay)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.reJumpDelay'"));
    if (!parameters.airJumpProfile.jumpHoldTime)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.jumpHoldTime'"));
    if (!parameters.airJumpProfile.jumpInitialPercentage)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.jumpInitialPercentage'"));
    if (!parameters.airJumpProfile.jumpControlForce)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'airJumpProfile.jumpControlForce'"));
    if (!parameters.liquidJumpProfile.jumpSpeed)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.jumpSpeed'"));
    if (!parameters.liquidJumpProfile.autoJump)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.autoJump'"));
    if (!parameters.liquidJumpProfile.multiJump)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.multiJump'"));
    if (!parameters.liquidJumpProfile.collisionCancelled)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.collisionCancelled'"));
    if (!parameters.liquidJumpProfile.reJumpDelay)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.reJumpDelay'"));
    if (!parameters.liquidJumpProfile.jumpHoldTime)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.jumpHoldTime'"));
    if (!parameters.liquidJumpProfile.jumpInitialPercentage)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.jumpInitialPercentage'"));
    if (!parameters.liquidJumpProfile.jumpControlForce)
        return std::unexpected(ActorMovementControllerException(
            "Missing actor movement parameter 'liquidJumpProfile.jumpControlForce'"));
    return {};
}

// Base parameters are validated on replacement. Per-turn overrides merge only
// engaged values, so cannot erase a required field.
void ActorMovementController::apply_mc_parameters_(ActorMovementParameters const& parameters) {
    MovementParameters mcParameters;
    mcParameters.mass = parameters.mass;

    mcParameters.gravityMultiplier = parameters.gravityMultiplier;

    mcParameters.liquidBuoyancy = parameters.liquidBuoyancy;
    mcParameters.airBuoyancy = parameters.airBuoyancy;
    mcParameters.bounceFactor = parameters.bounceFactor;
    mcParameters.stopOnFirstBounce = parameters.stopOnFirstBounce;
    mcParameters.enableSurfaceSlopeCorrection = parameters.enableSurfaceSlopeCorrection;
    mcParameters.slopeSlidingFactor = parameters.slopeSlidingFactor;
    mcParameters.maxMovementPerStep = parameters.maxMovementPerStep;

    auto const& shape = crouching_.get() ? parameters.crouchingPoly : parameters.standingPoly;

    mcParameters.stickyCollision = parameters.stickyCollision;
    mcParameters.stickyForce = parameters.stickyForce;

    mcParameters.airFriction = parameters.airFriction;
    mcParameters.liquidFriction = parameters.liquidFriction;

    // If we are traveling in the correct direction while in a movement mode that
    // requires contact with the ground (ambulating i.e. walking or running), and
    // not traveling faster than our target horizontal movement, then apply the
    // special 'ambulatingGroundFriction'.
    float relativeXvelocity = x_velocity() - surface_velocity()[0];
    bool useAmbulatingGroundFriction =
        (walking_.get() || running_.get()) &&
        std::copysign(1, motor_.targetX) == std::copysign(1, relativeXvelocity) &&
        std::fabs(relativeXvelocity) <= std::fabs(motor_.targetX);

    if (useAmbulatingGroundFriction)
        mcParameters.groundFriction = parameters.ambulatingGroundFriction;
    else
        mcParameters.groundFriction = parameters.normalGroundFriction;

    mcParameters.collisionEnabled = parameters.collisionEnabled;
    mcParameters.frictionEnabled = parameters.frictionEnabled;
    mcParameters.gravityEnabled = parameters.gravityEnabled;

    mcParameters.ignorePlatformCollision =
        motor_.dropFrames > 0 || intent_.current.fly || intent_.current.down;
    mcParameters.maximumPlatformCorrection = parameters.maximumPlatformCorrection;
    mcParameters.maximumPlatformCorrectionVelocityFactor =
        parameters.maximumPlatformCorrectionVelocityFactor;

    mcParameters.maximumCorrection = parameters.maximumCorrection;
    mcParameters.speedLimit = parameters.speedLimit;

    apply_body_parameters(mcParameters, shape, parameters.physicsEffectCategories);
}

std::expected<void, StarException>
ActorMovementController::do_set_anchor_state_(std::optional<EntityAnchorState> anchorState) {
    std::shared_ptr<EntityAnchor const> entityAnchor;
    if (anchorState) {
        auto activeWorld = world();
        if (!activeWorld)
            return std::unexpected(std::move(activeWorld.error()));
        World& worldRef = activeWorld->get();
        auto anchorableEntity = as<AnchorableEntity>(worldRef.entity(anchorState->entityId));
        if (!anchorableEntity)
            return std::unexpected(ActorMovementControllerException::
                                       format("No such anchorable entity id {} in "
                                              "ActorMovementController::set_anchor_state",
                                              anchorState->entityId));
        auto anchorValue = anchorableEntity->anchor(anchorState->positionIndex);
        if (!anchorValue)
            return std::unexpected(std::move(anchorValue.error()));
        entityAnchor = std::move(*anchorValue);
        if (!entityAnchor)
            return std::unexpected(ActorMovementControllerException::
                                       format("Anchor position {} is disabled "
                                              "ActorMovementController::set_anchor_state",
                                              anchorState->positionIndex));
    }
    auto previousAnchor = std::move(entityAnchor_);
    anchorState_.set(anchorState);
    entityAnchor_ = std::move(entityAnchor);

    if (entityAnchor_) {
        set_position(entityAnchor_->position);
    } else if (previousAnchor && previousAnchor->exitBottomPosition) {
        auto bounds = MovementController::local_bound_box();
        Vec2F bottomCenter = {bounds.center()[0], bounds.y_min()};
        set_position(*previousAnchor->exitBottomPosition - bottomCenter);
    }
    return {};
}

PathController::PathController(World& world) : world_(world) {}

bool PathController::set_parameters(platformer_a_star::Parameters const& parameters) {
    if (parameters_ == parameters)
        return false;
    reset();
    parameters_ = parameters;
    return true;
}

void PathController::reset() {
    task_.reset();
    route_.reset();
    controlFace_.reset();
}

bool PathController::pathfinding() const {
    return !route_;
}

std::optional<Vec2F> PathController::target_position() const {
    if (task_)
        return task_->target;
    if (route_)
        return route_->target;
    return {};
}

std::optional<Direction> PathController::facing() const {
    return controlFace_;
}

std::optional<platformer_a_star::Action> PathController::current_action() const {
    if (route_ && route_->index < route_->edges().size())
        return route_->edges()[route_->index].action;
    return {};
}

bool PathController::reusable_(Vec2F target) const {
    if (task_)
        return task_->target == target && task_->finder->queued();
    return route_ && route_->target == target && route_->index < route_->edges().size();
}

std::expected<std::optional<bool>, StarException>
PathController::SearchTask::advance(World& world, unsigned rate) {
    if (auto queue = world.navigation_queue())
        return queue->get().poll(finder, rate);
    return finder->explore(rate);
}

platformer_a_star::Path const& PathController::Route::edges() const {
    if (storage.index() == 0)
        return std::get<0>(storage);
    return *std::get<1>(storage);
}

void PathController::Route::prepend(platformer_a_star::Path prefix) {
    if (prefix.empty())
        return;
    prefix.append_range(edges());
    storage = std::move(prefix);
}

bool PathController::Route::merge(Route const& previous) {
    auto const& old = previous.edges();
    auto const& path = edges();
    if (old.empty() || path.empty())
        return false;

    auto const& current = old[std::min(previous.index, old.size() - 1)];
    for (std::size_t i = 0; i < path.size(); ++i) {
        auto const& edge = path[i];
        // Equal positions alone don't identify an arc: velocities determine
        // the sample at a given time, even for coincident endpoints.
        if (current.action == edge.action && current.source == edge.source &&
            current.target == edge.target && current.jumpVelocity == edge.jumpVelocity) {
            index = i;
            timer = previous.timer;
            openingDoor = previous.openingDoor;
            return true;
        }
    }

    // Retain the original splice candidate order but not the consumed prefix.
    for (std::size_t i = previous.index; i < old.size(); i += 2) {
        if (old[i].target.position == path[0].source.position) {
            prepend(old.slice(previous.index, i + 1));
            timer = previous.timer;
            openingDoor = previous.openingDoor;
            return true;
        }
    }
    return false;
}

std::expected<std::optional<bool>, StarException>
PathController::find_path(ActorMovementController& movementController,
                          Vec2F const& targetPosition) {
    using namespace platformer_a_star;
    auto& world = world_.get();
    auto goal = target_position();
    if (route_ && route_->index == route_->edges().size() &&
        world.geometry().diff(*goal, targetPosition).magnitude() > 0.001) {
        reset();
        goal.reset();
    }

    if (!goal || world.geometry().diff(*goal, targetPosition).magnitude() > 2.0) {
        auto grounded = movementController.on_ground();
        if (route_) {
            // Collision is disabled during path movement; sample support directly.
            auto const groundCollision =
                CollisionSet{CollisionKind::Null, CollisionKind::Block, CollisionKind::Slippery,
                             CollisionKind::Platform};
            auto support =
                on_ground_(movementController, movementController.position(), groundCollision);
            if (!support)
                return std::unexpected(std::move(support.error()));
            grounded = *support;
        }
        if (*movementController.parameters().gravityEnabled && !grounded &&
            !movementController.liquid_movement())
            return {};
        auto start = movementController.position();
        auto finder = PathFinder::create(world, start, targetPosition,
                                         movementController.base_parameters(), parameters_);
        if (!finder)
            return std::unexpected(std::move(finder.error()));
        task_.emplace(start, targetPosition, std::move(*finder));
    }

    if (!task_) {
        if (route_->index == route_->edges().size())
            return true;
        return {};
    }

    auto const& movement = movementController.base_parameters();
    auto rate = movement.pathExploreRate.value_or(100.0f);
    if (!is_finite(rate) || rate < 0 ||
        static_cast<double>(rate) > std::numeric_limits<unsigned>::max())
        return std::unexpected(
            StarException("pathExploreRate is outside the per-tick search budget range"));
    auto explored = task_->advance(world, static_cast<unsigned>(rate));
    if (!explored || !*explored)
        return explored;

    auto task = std::move(*task_);
    task_.reset();
    // A retained frontier can contribute edges, never a receipt for a different goal.
    auto terminal = [&](bool reached) -> std::optional<bool> {
        if (task.target != targetPosition) {
            reset();
            return {};
        }
        if (!reached)
            reset();
        return reached;
    };
    if (!**explored)
        return terminal(false);
    if (!task.finder->result())
        return std::unexpected(
            ActorMovementControllerException("Successful path search has no path"));

    Route next{task.target, platformer_a_star::Path{}};
    if (auto shared = task.finder->shared_result())
        next.storage = std::move(shared);
    else if (task.finder.use_count() == 1)
        next.storage = std::move(*task.finder->extract_result());
    else
        next.storage = *task.finder->result();

    if (!(route_ && next.merge(*route_)) && movementController.position() != task.start) {
        // Bridging is deliberately synchronous and limited to one slice.
        auto bridge = PathFinder::create(world, movementController.position(), task.start, movement,
                                         parameters_);
        if (!bridge)
            return std::unexpected(std::move(bridge.error()));
        auto bridged = (*bridge)->explore(rate);
        if (!bridged)
            return bridged;
        if (!bridged->value_or(false)) {
            reset();
            return {};
        }
        auto path = (*bridge)->extract_result();
        if (!path)
            return std::unexpected(
                ActorMovementControllerException("Successful bridge search has no path"));
        next.prepend(std::move(*path));
    }

    if (!next.edges().empty()) {
        // Fast-forward may have skipped a prefix. Only the edge the actor will
        // actually enter can open a door or invalidate this continuation.
        auto valid = validate_edge_(movementController, next.edges()[next.index], next.openingDoor);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (!*valid)
            return terminal(false);
    }
    route_ = std::move(next);
    if (route_->edges().empty())
        return terminal(true);
    return {};
}

std::optional<PathController::Route::Sample>
PathController::Route::advance(Vec2F delta, Vec2F velocity, float mass,
                               ActorMovementParameters const& parameters,
                               ActorMovementModifiers const& modifiers, bool run, float dt) {
    using namespace platformer_a_star;
    auto const& edge = edges()[index];
    Vec2F sourceVelocity;
    Vec2F targetVelocity;
    switch (edge.action) {
        case Action::Arc:
            sourceVelocity = edge.source.velocity.value_or(Vec2F());
            targetVelocity = edge.target.velocity.value_or(Vec2F());
            break;
        case Action::Drop:
            targetVelocity = edge.target.velocity.value_or(Vec2F());
            break;
        case Action::Fly:
            {
                auto direction = delta.normalized();
                float angleFactor = velocity.normalized() * direction;
                float speedAlongAngle = angleFactor * velocity.magnitude();
                auto acc = parameters.airForce.value_or(0.0) / mass;
                sourceVelocity = direction * std::fmin(parameters.flySpeed.value_or(0.0),
                                                       speedAlongAngle + acc * dt);
                targetVelocity = sourceVelocity;
                break;
            }
        case Action::Swim:
            sourceVelocity = targetVelocity = delta.normalized() *
                                              parameters.flySpeed.value_or(0.0f) *
                                              (1.0f - parameters.liquidImpedance.value_or(0.0f));
            break;
        case Action::Walk:
            sourceVelocity = delta.normalized() * (run ? parameters.runSpeed.value_or(0.0f)
                                                       : parameters.walkSpeed.value_or(0.0f));
            sourceVelocity *= modifiers.speedModifier;
            targetVelocity = sourceVelocity;
            break;
        case Action::Jump:
        case Action::Land:
            break;
    }

    Vec2F averageVelocity = (sourceVelocity + targetVelocity) / 2.0;
    float averageSpeed = averageVelocity.magnitude();
    auto edgeTime = averageSpeed > 0.0f ? delta.magnitude() / averageSpeed : 0.2;
    auto progress = timer / edgeTime;
    if (progress > 1.0f) {
        timer = static_cast<float>(timer - edgeTime);
        ++index;
        openingDoor = false;
        return {};
    }

    auto currentVelocity =
        sourceVelocity + ((targetVelocity - sourceVelocity) * static_cast<float>(progress));
    auto movement = (currentVelocity + sourceVelocity) / 2.0 * timer;
    timer += dt;
    return Sample{edge.source.position + movement, currentVelocity};
}

std::expected<std::optional<bool>, StarException>
PathController::move(ActorMovementController& movementController,
                     ActorMovementParameters const& parameters,
                     ActorMovementModifiers const& modifiers, bool run, float dt) {
    using namespace platformer_a_star;
    if (task_) {
        // find_path may replace or consume the task (including via a door callback).
        auto target = task_->target;
        auto result = find_path(movementController, target);
        if (!result || result->has_value() || retired_)
            return result;
    }
    if (!route_)
        return {};

    controlFace_.reset();
    auto& route = *route_;
    auto const& path = route.edges();
    while (route.index < path.size()) {
        auto const& edge = path[route.index];
        if (edge.action == Action::Jump && modifiers.jumpingSuppressed) {
            reset();
            return {};
        }
        // A tile edit, liquid change or moving obstacle can invalidate an
        // already accepted edge before (or during) the next actor tick.
        auto valid = validate_edge_(movementController, edge, route.openingDoor);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (!*valid) {
            reset();
            return {};
        }
        auto delta = world_.get().geometry().diff(edge.target.position, edge.source.position);
        auto sample = route.advance(delta, movementController.velocity(), movementController.mass(),
                                    parameters, modifiers, run, dt);
        if (!sample)
            continue;

        movementController.set_velocity(sample->velocity);
        movementController.set_position(sample->position);
        controlFace_ = direction_of(delta[0]);
        return {};
    }

    if (!path.empty()) {
        movementController.set_position(path.back().target.position);
        movementController.set_velocity(Vec2F());
    }
    if (task_)
        return {};
    return true;
}

std::expected<bool, StarException>
PathController::validate_edge_(ActorMovementController& movementController,
                               platformer_a_star::Edge const& edge, bool& openingDoor) {
    using namespace platformer_a_star;
    auto const groundCollision = CollisionSet{CollisionKind::Null, CollisionKind::Block,
                                              CollisionKind::Slippery, CollisionKind::Platform};
    auto const solidCollision =
        CollisionSet{CollisionKind::Null, CollisionKind::Block, CollisionKind::Slippery};
    auto openDoors =
        [this, &world = world_.get()](RectF const& bounds) -> std::expected<bool, StarException> {
        auto objects = world.entity_query(bounds, entity_type_filter<Object>());
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        bool opened = false;
        for (auto const& entity : *objects) {
            if (auto object = as<Object>(entity); object && object->is_master()) {
                auto arg = world.lua_root()->lua_engine().create_string("closedDoor");
                if (!arg)
                    return std::unexpected(std::move(arg.error()));
                auto response =
                    object->dispatch_script("hasCapability", LuaVariadic<LuaValue>{*arg});
                if (!response)
                    return std::unexpected(std::move(response.error()));
                if (retired_)
                    return false;
                if (*response && std::holds_alternative<LuaBoolean>(**response) &&
                    std::get<LuaBoolean>(**response)) {
                    auto sent = world.send_entity_message(entity->entity_id(), "openDoor");
                    if (!sent)
                        return std::unexpected(std::move(sent.error()));
                    if (retired_)
                        return false;
                    opened = true;
                }
            }
        }
        return opened;
    };
    // The navigation lease pins this workspace across door callbacks. A nested
    // replacement gets its own controller instead of touching the borrowed poly.
    auto& poly = collisionScratch_;
    poly = movementController.collision_poly();
    poly.translate(edge.target.position);
    auto worldCollision = world_.get().poly_collision(poly);
    if (!worldCollision)
        return worldCollision;
    bool collided = *worldCollision;
    if (!collided) {
        auto moving = moving_collision_(movementController, poly);
        if (!moving)
            return moving;
        collided = *moving;
    }
    if (collided) {
        auto bounds = RectI::integral(poly.bounding_box());
        auto tileCollision = world_.get().rect_tile_collision(bounds);
        if (!tileCollision)
            return tileCollision;
        if (!*tileCollision)
            return false;
        auto solid = world_.get().rect_tile_collision(bounds, solidCollision);
        if (!solid)
            return solid;
        if (*solid)
            return false;
        if (!openingDoor) {
            auto opened = openDoors(poly.bounding_box());
            if (!opened)
                return opened;
            if (!*opened)
                return false;
            openingDoor = true;
        }
    } else {
        openingDoor = false;
    }
    auto inLiquid = [&movementController, &world = world_.get()](
                        Vec2F const& position) -> std::expected<bool, StarException> {
        auto bounds = movementController.local_bound_box().translated(position);
        auto liquid = world.liquid_level(bounds);
        if (!liquid)
            return std::unexpected(std::move(liquid.error()));
        return liquid->level >=
               movementController.base_parameters().minimumLiquidPercentage.value_or(1.0);
    };
    switch (edge.action) {
        case Action::Walk:
            return on_ground_(movementController, edge.source.position, groundCollision);
        case Action::Swim:
            return inLiquid(edge.target.position);
        case Action::Land:
            {
                auto grounded =
                    on_ground_(movementController, edge.target.position, groundCollision);
                if (!grounded)
                    return grounded;
                if (*grounded)
                    return true;
                return inLiquid(edge.target.position);
            }
        case Action::Drop:
            {
                auto grounded =
                    on_ground_(movementController, edge.source.position, groundCollision);
                if (!grounded)
                    return grounded;
                if (!*grounded)
                    return false;
                return on_ground_(movementController, edge.source.position, solidCollision)
                    .transform([](auto const& solid) { return !solid; });
            }
        default:
            return true;
    }
}

std::expected<bool, StarException>
PathController::moving_collision_(ActorMovementController& movementController,
                                  PolyF const& collisionPoly) {
    bool collided = false;
    if (auto scanned =
            movementController.for_each_moving_collision(collisionPoly.bounding_box(),
                                                         [&](MovingCollisionId, CollisionKind,
                                                             PolyF const& poly, RectF const&)
                                                             -> std::expected<bool, StarException> {
                                                             if (poly.intersects(collisionPoly)) {
                                                                 // set collided and stop iterating
                                                                 collided = true;
                                                                 return false;
                                                             }
                                                             return true;
                                                         });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return collided;
}

std::expected<bool, StarException>
PathController::on_ground_(ActorMovementController const& movementController, Vec2F const& position,
                           CollisionSet const& collisionSet) const {
    auto bounds = RectI::integral(movementController.local_bound_box().translated(position));
    Vec2I min = Vec2I(bounds.x_min(), bounds.y_min() - 1);
    Vec2I max = Vec2I(bounds.x_max(), bounds.y_min());
    return world_.get().rect_tile_collision(RectI(min, max), collisionSet);
}
}  // namespace Star
