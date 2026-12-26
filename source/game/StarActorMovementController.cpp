import star.json;
import star.json_diagnostic;
import star.json_extra;
import star.json_fields;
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

ActorJumpProfile::ActorJumpProfile() = default;

std::expected<ActorJumpProfile, StarException> ActorJumpProfile::create(Json const& config) {
    using namespace json_fields;
    ActorJumpProfile value;
    auto fields = read_fields(config, optional("jumpSpeed", value.jumpSpeed),
                              optional("jumpControlForce", value.jumpControlForce),
                              optional("jumpInitialPercentage", value.jumpInitialPercentage),
                              optional("jumpHoldTime", value.jumpHoldTime),
                              optional("jumpTotalHoldTime", value.jumpTotalHoldTime),
                              optional("multiJump", value.multiJump),
                              optional("reJumpDelay", value.reJumpDelay),
                              optional("autoJump", value.autoJump),
                              optional("collisionCancelled", value.collisionCancelled));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    return value;
}

Json ActorJumpProfile::to_json() const {
    return JsonObject{{"jumpSpeed", json_from_optional(jumpSpeed)},
                      {"jumpControlForce", json_from_optional(jumpControlForce)},
                      {"jumpInitialPercentage", json_from_optional(jumpInitialPercentage)},
                      {"jumpHoldTime", json_from_optional(jumpHoldTime)},
                      {"jumpTotalHoldTime", json_from_optional(jumpTotalHoldTime)},
                      {"multiJump", json_from_optional(multiJump)},
                      {"reJumpDelay", json_from_optional(reJumpDelay)},
                      {"autoJump", json_from_optional(autoJump)},
                      {"collisionCancelled", json_from_optional(collisionCancelled)}};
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

    Json collision, standing, crouching;
    auto physics =
        read_fields(config, optional("mass", value.mass),
                    optional("gravityMultiplier", value.gravityMultiplier),
                    optional("liquidBuoyancy", value.liquidBuoyancy),
                    optional("airBuoyancy", value.airBuoyancy),
                    optional("bounceFactor", value.bounceFactor),
                    optional("stopOnFirstBounce", value.stopOnFirstBounce),
                    optional("enableSurfaceSlopeCorrection", value.enableSurfaceSlopeCorrection),
                    optional("slopeSlidingFactor", value.slopeSlidingFactor),
                    optional("maxMovementPerStep", value.maxMovementPerStep),
                    optional("maximumCorrection", value.maximumCorrection),
                    optional("speedLimit", value.speedLimit),
                    if_present("collisionPoly", collision), if_present("standingPoly", standing),
                    if_present("crouchingPoly", crouching));
    if (!physics)
        return std::unexpected(std::move(physics.error()));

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

    auto movement =
        read_fields(config, optional("stickyCollision", value.stickyCollision),
                    optional("stickyForce", value.stickyForce),
                    optional("walkSpeed", value.walkSpeed), optional("runSpeed", value.runSpeed),
                    optional("flySpeed", value.flySpeed),
                    optional("airFriction", value.airFriction),
                    optional("liquidFriction", value.liquidFriction),
                    optional("minimumLiquidPercentage", value.minimumLiquidPercentage),
                    optional("liquidImpedance", value.liquidImpedance),
                    optional("normalGroundFriction", value.normalGroundFriction),
                    optional("ambulatingGroundFriction", value.ambulatingGroundFriction),
                    optional("groundForce", value.groundForce),
                    optional("airForce", value.airForce),
                    optional("liquidForce", value.liquidForce),
                    defaulted("airJumpProfile", value.airJumpProfile, {}, ActorJumpProfile::create),
                    defaulted("liquidJumpProfile", value.liquidJumpProfile, {},
                              ActorJumpProfile::create),
                    optional("fallStatusSpeedMin", value.fallStatusSpeedMin),
                    optional("fallThroughSustainFrames", value.fallThroughSustainFrames),
                    optional("maximumPlatformCorrection", value.maximumPlatformCorrection),
                    optional("maximumPlatformCorrectionVelocityFactor",
                             value.maximumPlatformCorrectionVelocityFactor),
                    optional("physicsEffectCategories", value.physicsEffectCategories),
                    optional("groundMovementMinimumSustain", value.groundMovementMinimumSustain),
                    optional("groundMovementMaximumSustain", value.groundMovementMaximumSustain),
                    optional("groundMovementCheckDistance", value.groundMovementCheckDistance),
                    optional("collisionEnabled", value.collisionEnabled),
                    optional("frictionEnabled", value.frictionEnabled),
                    optional("gravityEnabled", value.gravityEnabled),
                    optional("pathExploreRate", value.pathExploreRate));
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    return value;
}

std::expected<Json, StarException> ActorMovementParameters::to_json() const {
    auto standingPolyJson = json_from_optional(standingPoly, json_from_polyf);
    if (!standingPolyJson)
        return std::unexpected(std::move(standingPolyJson.error()));
    auto crouchingPolyJson = json_from_optional(crouchingPoly, json_from_polyf);
    if (!crouchingPolyJson)
        return std::unexpected(std::move(crouchingPolyJson.error()));
    auto physicsEffectCategoriesJson =
        json_from_optional(physicsEffectCategories, json_from_string_set);
    if (!physicsEffectCategoriesJson)
        return std::unexpected(std::move(physicsEffectCategoriesJson.error()));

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
    using namespace json_fields;
    ActorMovementModifiers value;
    if (config.is_null())
        return value;

    auto fields =
        read_fields(config, defaulted("groundMovementModifier", value.groundMovementModifier, 1.0f),
                    defaulted("liquidMovementModifier", value.liquidMovementModifier, 1.0f),
                    defaulted("speedModifier", value.speedModifier, 1.0f),
                    defaulted("airJumpModifier", value.airJumpModifier, 1.0f),
                    defaulted("liquidJumpModifier", value.liquidJumpModifier, 1.0f),
                    defaulted("runningSuppressed", value.runningSuppressed, false),
                    defaulted("jumpingSuppressed", value.jumpingSuppressed, false),
                    defaulted("facingSuppressed", value.facingSuppressed, false),
                    defaulted("movementSuppressed", value.movementSuppressed, false));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    return value;
}

Json ActorMovementModifiers::to_json() const {
    return JsonObject{{"groundMovementModifier", groundMovementModifier},
                      {"liquidMovementModifier", liquidMovementModifier},
                      {"speedModifier", speedModifier},
                      {"airJumpModifier", airJumpModifier},
                      {"liquidJumpModifier", liquidJumpModifier},
                      {"runningSuppressed", runningSuppressed},
                      {"jumpingSuppressed", jumpingSuppressed},
                      {"facingSuppressed", facingSuppressed},
                      {"movementSuppressed", movementSuppressed}};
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
    : MovementController(root) {
    controlRotationRate_ = 0.0f;
    fallThroughSustain_ = 0;
    targetHorizontalAmbulatingVelocity_ = 0.0f;
    moveSpeedMultiplier_ = 1.0f;
}

std::expected<std::shared_ptr<ActorMovementController>, StarException>
ActorMovementController::create(Root& root, ActorMovementParameters const& parameters) {
    auto controller = std::make_shared<ActorMovementController>(ConstructionKey{}, root);
    auto initialized = controller->initialize({});
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto result = controller->add_net_element(controller->walking_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->running_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->movingDirection_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->facingDirection_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->crouching_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->flying_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->falling_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->canJump_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->jumping_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->groundMovement_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->liquidMovement_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = controller->add_net_element(controller->anchorState_); !result)
        return std::unexpected(std::move(result.error()));

    auto configured = controller->reset_base_parameters(parameters);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return controller;
}

ActorMovementParameters const& ActorMovementController::base_parameters() const {
    return baseParameters_;
}

std::expected<void, StarException>
ActorMovementController::update_base_parameters(ActorMovementParameters const& parameters) {
    auto merged = baseParameters_.merge(parameters);
    auto applied = apply_mc_parameters_(merged);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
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
    auto applied = apply_mc_parameters_(*defaults);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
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
    auto loaded = MovementController::load_state(state);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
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
    controlRotationRate_ += rotationRate;
}

void ActorMovementController::control_acceleration(Vec2F const& acceleration) {
    controlAcceleration_ += acceleration;
}

void ActorMovementController::control_force(Vec2F const& force) {
    controlForce_ += force;
}

void ActorMovementController::control_approach_velocity(Vec2F const& targetVelocity,
                                                        float maxControlForce) {
    controlApproachVelocities_.push_back({targetVelocity, maxControlForce});
}

void ActorMovementController::control_approach_velocity_along_angle(float angle,
                                                                    float targetVelocity,
                                                                    float maxControlForce,
                                                                    bool positiveOnly) {
    controlApproachVelocityAlongAngles_.push_back(
        {angle, targetVelocity, maxControlForce, positiveOnly});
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
    if (controlParameters_)
        controlParameters_->merge_from(parameters);
    else
        controlParameters_.emplace(parameters);
}

void ActorMovementController::control_modifiers(ActorMovementModifiers const& modifiers) {
    controlModifiers_ = controlModifiers_.combine(modifiers);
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
    return state_ && state_->active && !state_->active->completed && state_->controller.pathfinding();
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
        if (state_.use_count() > 1 ||
            (controller.targetPosition_ == target &&
             (controller.pathFinder_ ? controller.pathFinder_->queued()
                                     : controller.current_action().has_value()))) {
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
        !actor.controlApproachVelocities_.empty() ||
        !actor.controlApproachVelocityAlongAngles_.empty()) {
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
    auto applied = actor.apply_path_step_(parameters, run, action, facing);
    if (!applied)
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

    if (auto result = apply_mc_parameters_(parameters); !result)
        return std::unexpected(std::move(result.error()));
    // Path movement replaces integration, but not liquid and force-region sampling.
    if (auto result = update_liquid_percentage(); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = update_force_regions(); !result)
        return std::unexpected(std::move(result.error()));
    set_on_ground(onGround);
    return {};
}

void ActorMovementController::set_move_speed_multiplier(float scale) {
    moveSpeedMultiplier_ = scale;
}

void ActorMovementController::clear_controls() {
    navigation_.cancel();
    finish_controls_();
}

void ActorMovementController::finish_controls_() {
    controlRotationRate_ = 0.0f;
    controlAcceleration_ = Vec2F();
    controlForce_ = Vec2F();
    controlApproachVelocities_.clear();
    controlApproachVelocityAlongAngles_.clear();
    intent_.current = {};
    navigation_.finish_tick();
    controlParameters_.reset();
    controlModifiers_ = ActorMovementModifiers();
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
        return std::unexpected(std::move(result.error()));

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
            return std::unexpected(std::move(result.error()));
        set_position(entityAnchor_->position);
    } else {
        auto const merged = controlParameters_.transform(
            [this](ActorMovementParameters const& patch) { return baseParameters_.merge(patch); });
        auto const& activeParameters = merged ? *merged : baseParameters_;
        auto activeModifiers = baseModifiers_.combine(controlModifiers_);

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

        // Do some basic movement consistency checks.
        if (commands.fly)
            commands.move.reset();

        if ((commands.down && !intent_.previousDown) || commands.fly)
            fallThroughSustain_ = (*activeParameters.fallThroughSustainFrames);
        else if (fallThroughSustain_ > 0)
            --fallThroughSustain_;

        if (auto result = apply_mc_parameters_(activeParameters); !result)
            return std::unexpected(std::move(result.error()));

        targetHorizontalAmbulatingVelocity_ = 0.0f;

        rotate(controlRotationRate_);
        accelerate(controlAcceleration_);
        force(controlForce_);

        for (auto const& approach : controlApproachVelocities_)
            approach_velocity(approach.targetVelocity * activeModifiers.speedModifier,
                              approach.maxControlForce);

        for (auto const& approach : controlApproachVelocityAlongAngles_)
            approach_velocity_along_angle(approach.alongAngle,
                                          approach.targetVelocity * activeModifiers.speedModifier,
                                          approach.maxControlForce, approach.positiveOnly);

        liquidMovement_.set(liquid_percentage() >= (*activeParameters.minimumLiquidPercentage));
        float liquidImpedance = (*activeParameters.liquidImpedance) * liquid_percentage();

        std::optional<Direction> updatedMovingDirection;
        bool running = commands.run && !activeModifiers.runningSuppressed;

        if (commands.fly) {
            Vec2F flyVelocity = *commands.fly;
            if (flyVelocity.magnitude_squared() != 0)
                flyVelocity = flyVelocity.normalized() * (*activeParameters.flySpeed);

            if (liquidMovement_.get())
                approach_velocity(flyVelocity * (1.0f - liquidImpedance) *
                                      activeModifiers.speedModifier,
                                  (*activeParameters.liquidForce) *
                                      activeModifiers.liquidMovementModifier);
            else
                approach_velocity(flyVelocity * activeModifiers.speedModifier,
                                  (*activeParameters.airForce));

            if (flyVelocity[0] > 0)
                updatedMovingDirection = Direction::Right;
            else if (flyVelocity[0] < 0)
                updatedMovingDirection = Direction::Left;

            groundMovementSustainTimer_ = GameTimer(0);

        } else {
            float jumpModifier;
            ActorJumpProfile jumpProfile;
            if (liquidMovement_.get()) {
                jumpModifier = activeModifiers.liquidJumpModifier;
                jumpProfile = activeParameters.liquidJumpProfile;
                (*jumpProfile.jumpSpeed) *= (1.0f - liquidImpedance);
            } else {
                jumpModifier = activeModifiers.airJumpModifier;
                jumpProfile = activeParameters.airJumpProfile;
            }

            bool startJump = false;
            bool holdJump = false;

            // If we are on the ground, then reset the ground movement sustain timer
            // to the maximum.  If we are not on the ground or near the ground
            // according to the nearGroundCheckDistance, and we are past the minimum
            // sustain time, then go ahead and immediately clear the ground movement
            // sustain timer.
            float minGroundSustain = (*activeParameters.groundMovementMinimumSustain);
            float maxGroundSustain = (*activeParameters.groundMovementMaximumSustain);
            float groundCheckDistance = (*activeParameters.groundMovementCheckDistance);
            groundMovementSustainTimer_.tick(dt);
            if (on_ground()) {
                groundMovementSustainTimer_ = GameTimer(maxGroundSustain);
            } else if (!groundMovementSustainTimer_.ready() && groundCheckDistance > 0.0f &&
                       maxGroundSustain - groundMovementSustainTimer_.remaining >
                           minGroundSustain) {
                PolyF collisionBody = MovementController::collision_body();
                collisionBody.translate(Vec2F(0, -groundCheckDistance));
                auto collision =
                    worldRef.poly_collision(collisionBody,
                                            {CollisionKind::Block, CollisionKind::Dynamic,
                                             CollisionKind::Platform, CollisionKind::Slippery});
                if (!collision)
                    return std::unexpected(std::move(collision.error()));
                if (!*collision)
                    groundMovementSustainTimer_ = GameTimer(0);
            }

            bool standingJumpable = !groundMovementSustainTimer_.ready();
            bool controlJump =
                commands.jump && (!activeModifiers.jumpingSuppressed || commands.forceJump);

            // We are doing a jump if m_reJumpTimer has run out and there has been a
            // new m_controlJump command which was just recently triggered.  If
            // jumpProfile.autoJump is set, then we don't care whether it is a new
            // m_controlJump command, m_controlJump can be held.
            if (reJumpTimer_.ready() && controlJump &&
                ((*jumpProfile.autoJump) || !intent_.previousJump)) {
                if (standingJumpable || (*jumpProfile.multiJump) || commands.forceJump)
                    startJump = true;
            } else if (jumping_.get() && controlJump &&
                       (!jumpHoldTimer_ || !jumpHoldTimer_->ready())) {
                if (!(*jumpProfile.collisionCancelled) || collision_correction()[1] >= 0.0f)
                    holdJump = true;
            }

            if (startJump) {
                jumping_.set(true);

                reJumpTimer_ = GameTimer((*jumpProfile.reJumpDelay));
                if ((*jumpProfile.jumpHoldTime) >= 0.0f)
                    jumpHoldTimer_ = GameTimer((*jumpProfile.jumpHoldTime));
                else
                    jumpHoldTimer_ = {};

                set_y_velocity(y_velocity() + (*jumpProfile.jumpSpeed) *
                                                  (*jumpProfile.jumpInitialPercentage) *
                                                  jumpModifier);

                groundMovementSustainTimer_ = GameTimer(0);

            } else if (holdJump) {
                reJumpTimer_.tick(dt);
                if (jumpHoldTimer_)
                    jumpHoldTimer_->tick(dt);

                approach_y_velocity((*jumpProfile.jumpSpeed) * jumpModifier,
                                    (*jumpProfile.jumpControlForce) * jumpModifier);

            } else {
                jumping_.set(false);
                reJumpTimer_.tick(dt);
            }

            if (commands.move == Direction::Left) {
                updatedMovingDirection = Direction::Left;
                targetHorizontalAmbulatingVelocity_ =
                    -1.0f * (running
                                 ? (*activeParameters.runSpeed) * activeModifiers.speedModifier
                                 : (*activeParameters.walkSpeed) * activeModifiers.speedModifier);
            } else if (commands.move == Direction::Right) {
                updatedMovingDirection = Direction::Right;
                targetHorizontalAmbulatingVelocity_ =
                    1.0f * (running
                                ? (*activeParameters.runSpeed) * activeModifiers.speedModifier
                                : (*activeParameters.walkSpeed) * activeModifiers.speedModifier);
            }

            targetHorizontalAmbulatingVelocity_ *= moveSpeedMultiplier_;

            if (liquidMovement_.get())
                targetHorizontalAmbulatingVelocity_ *= (1.0f - liquidImpedance);

            Vec2F surfaceVelocity = MovementController::surface_velocity();

            // don't ambulate if we're already moving faster than the target velocity in the direction of ambulation
            bool ambulationWouldAccelerate =
                std::abs(targetHorizontalAmbulatingVelocity_ + surfaceVelocity[0]) >
                    std::abs(x_velocity()) ||
                (targetHorizontalAmbulatingVelocity_ < 0) != (x_velocity() < 0);

            if (targetHorizontalAmbulatingVelocity_ != 0.0f && ambulationWouldAccelerate) {
                float ambulatingAccel;
                if (on_ground())
                    ambulatingAccel =
                        (*activeParameters.groundForce) * activeModifiers.groundMovementModifier;
                else if (liquidMovement_.get())
                    ambulatingAccel =
                        (*activeParameters.liquidForce) * activeModifiers.liquidMovementModifier;
                else
                    ambulatingAccel = (*activeParameters.airForce);

                approach_x_velocity(targetHorizontalAmbulatingVelocity_ + surfaceVelocity[0],
                                    ambulatingAccel);
            }
        }

        if (updatedMovingDirection)
            set_moving_direction_(*updatedMovingDirection);

        if (!activeModifiers.facingSuppressed) {
            if (commands.face)
                facingDirection_.set(*commands.face);
            else if (updatedMovingDirection)
                facingDirection_.set(*updatedMovingDirection);
            else if (auto facing = navigation_.facing())
                facingDirection_.set(*facing);
        }

        groundMovement_.set(!groundMovementSustainTimer_.ready());
        if (groundMovement_.get()) {
            running_.set(running && commands.move);
            walking_.set(!running && commands.move);
            crouching_.set(commands.crouch && !commands.move);
        }
        flying_.set(commands.fly.has_value());

        bool falling =
            (y_velocity() < (*activeParameters.fallStatusSpeedMin)) && !groundMovement_.get();
        falling_.set(falling);

        if (auto result = MovementController::tick_master(dt); !result)
            return std::unexpected(std::move(result.error()));

        intent_.commit();

        if (liquidMovement_.get())
            canJump_.set(reJumpTimer_.ready() && (!groundMovementSustainTimer_.ready() ||
                                                  (*activeParameters.liquidJumpProfile.multiJump)));
        else
            canJump_.set(reJumpTimer_.ready() && (!groundMovementSustainTimer_.ready() ||
                                                  (*activeParameters.airJumpProfile.multiJump)));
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
        return std::unexpected(std::move(result.error()));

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
ActorMovementController::apply_mc_parameters_(ActorMovementParameters const& parameters) {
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

    if (crouching_.get())
        mcParameters.collisionPoly = (*parameters.crouchingPoly);
    else
        mcParameters.collisionPoly = (*parameters.standingPoly);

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
        std::copysign(1, targetHorizontalAmbulatingVelocity_) ==
            std::copysign(1, relativeXvelocity) &&
        std::fabs(relativeXvelocity) <= std::fabs(targetHorizontalAmbulatingVelocity_);

    if (useAmbulatingGroundFriction)
        mcParameters.groundFriction = parameters.ambulatingGroundFriction;
    else
        mcParameters.groundFriction = parameters.normalGroundFriction;

    mcParameters.collisionEnabled = parameters.collisionEnabled;
    mcParameters.frictionEnabled = parameters.frictionEnabled;
    mcParameters.gravityEnabled = parameters.gravityEnabled;

    mcParameters.ignorePlatformCollision =
        fallThroughSustain_ > 0 || intent_.current.fly || intent_.current.down;
    mcParameters.maximumPlatformCorrection = parameters.maximumPlatformCorrection;
    mcParameters.maximumPlatformCorrectionVelocityFactor =
        parameters.maximumPlatformCorrectionVelocityFactor;

    mcParameters.physicsEffectCategories = parameters.physicsEffectCategories;

    mcParameters.maximumCorrection = parameters.maximumCorrection;
    mcParameters.speedLimit = parameters.speedLimit;

    return MovementController::apply_parameters(mcParameters);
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

PathController::PathController(World& world) : world_(world), edgeIndex_(0), edgeTimer_(0.0) {}

bool PathController::set_parameters(platformer_a_star::Parameters const& parameters) {
    if (parameters_ == parameters)
        return false;
    reset();
    parameters_ = parameters;
    return true;
}

void PathController::reset() {
    startPosition_ = {};
    targetPosition_ = {};
    controlFace_ = {};
    pathFinder_ = {};
    path_ = {};
    edgeIndex_ = 0;
    edgeTimer_ = 0.0;
}

bool PathController::pathfinding() const {
    return !path_.has_value();
}

std::optional<Vec2F> PathController::target_position() const {
    return targetPosition_;
}

std::optional<Direction> PathController::facing() const {
    return controlFace_;
}

std::optional<platformer_a_star::Action> PathController::current_action() const {
    if (path_ && edgeIndex_ < path_->size()) {
        return (*path_)[edgeIndex_].action;
    }
    return {};
}

std::expected<std::optional<bool>, StarException>
PathController::find_path(ActorMovementController& movementController,
                          Vec2F const& targetPosition) {
    using namespace platformer_a_star;

    // reached the end of the last path and we have a new target position to move toward
    if (path_ && edgeIndex_ == path_->size() &&
        world_.get().geometry().diff(*targetPosition_, targetPosition).magnitude() > 0.001) {
        reset();
        targetPosition_ = targetPosition;
    }

    // starting a new path, or the target position moved by more than 2 blocks
    if (!targetPosition_ || (!path_ && !pathFinder_) ||
        world_.get().geometry().diff(*targetPosition_, targetPosition).magnitude() > 2.0) {
        auto grounded = movementController.on_ground();
        if (path_) {
            // if already moving on a path, collision will be disabled and we can't use MovementController::on_ground() to check for ground collision
            auto const groundCollision =
                CollisionSet{CollisionKind::Null, CollisionKind::Block, CollisionKind::Slippery,
                             CollisionKind::Platform};
            auto groundedResult =
                on_ground_(movementController, movementController.position(), groundCollision);
            if (!groundedResult)
                return std::unexpected(std::move(groundedResult.error()));
            grounded = *groundedResult;
        }
        if (*movementController.parameters().gravityEnabled && !grounded &&
            !movementController.liquid_movement()) {
            return {};
        }
        startPosition_ = movementController.position();
        targetPosition_ = targetPosition;
        auto finder =
            PathFinder::create(world_.get(), movementController.position(), *targetPosition_,
                               movementController.base_parameters(), parameters_);
        if (!finder)
            return std::unexpected(std::move(finder.error()));
        pathFinder_ = std::move(*finder);
    }

    if (!pathFinder_ && path_ && edgeIndex_ == path_->size())
        return true;  // Reached goal

    if (pathFinder_) {
        auto rate = movementController.base_parameters().pathExploreRate.value_or(100.0f);
        auto queue = world_.get().navigation_queue();
        auto exploration =
            queue ? queue->get().poll(pathFinder_, rate) : pathFinder_->explore(rate);
        if (!exploration)
            return std::unexpected(std::move(exploration.error()));
        auto explored = *exploration;
        if (explored) {
            auto pathfinder = std::move(pathFinder_);
            // A retained frontier may still produce a useful route, but its
            // terminal outcome must not be delivered to a different target.
            auto terminal = [&](bool reached) -> std::optional<bool> {
                if (*targetPosition_ != targetPosition) {
                    reset();
                    return {};
                }
                if (!reached)
                    reset();
                return reached;
            };

            if (*explored) {
                auto pathResult = pathfinder.use_count() == 1 ? pathfinder->extract_result()
                                                              : pathfinder->result();
                if (!pathResult)
                    return std::unexpected(
                        ActorMovementControllerException("Successful path search has no path"));
                auto path = std::move(*pathResult);

                float newEdgeTimer = 0.0;
                std::size_t newEdgeIndex = 0;

                // if we have a path already, see if our paths can be merged either by splicing or fast forwarding
                bool merged = false;
                if (path_ && !path.empty()) {
                    // try to fast forward on the new path
                    std::size_t i = 0;
                    // fast forward from current edge, or the last edge of the path
                    auto currentEdgeIndex = std::min(edgeIndex_, path_->size() - 1);
                    auto currentEdgeResult = path_->at(currentEdgeIndex);
                    if (!currentEdgeResult)
                        return std::unexpected(std::move(currentEdgeResult.error()));
                    auto& currentEdge = currentEdgeResult->get();
                    for (auto& edge : path) {
                        if (currentEdge.action == edge.action &&
                            currentEdge.source.position == edge.source.position &&
                            currentEdge.target.position == edge.target.position) {
                            // fast forward on the new path
                            newEdgeTimer = edgeTimer_;
                            newEdgeIndex = i;

                            merged = true;
                            break;
                        }
                        i++;
                    }

                    if (!merged) {
                        // try to splice the new path onto the current path
                        auto& newPathStart = path[0];
                        for (std::size_t i = edgeIndex_; i < path_->size(); i += 2) {
                            auto& edge = (*path_)[i];
                            if (edge.target.position == newPathStart.source.position) {
                                // splice the new path onto our current path up to this index
                                auto newPath = path_->slice(0, i + 1);
                                newPath.append_range(path);
                                path = std::move(newPath);

                                newEdgeTimer = edgeTimer_;
                                newEdgeIndex = edgeIndex_;

                                merged = true;
                                break;
                            }
                        }
                    }
                }

                if (!merged && movementController.position() != *startPosition_) {
                    // merging the paths failed, and the entity has moved from the path start position
                    // try to bridge the gap from the current position to the new path
                    auto bridgeResult =
                        PathFinder::create(world_.get(), movementController.position(),
                                           *startPosition_, movementController.base_parameters(),
                                           parameters_);
                    if (!bridgeResult)
                        return std::unexpected(std::move(bridgeResult.error()));
                    auto bridgePathFinder = std::move(*bridgeResult);
                    auto bridgeExploration = bridgePathFinder->explore(
                        movementController.base_parameters().pathExploreRate.value_or(100.0));
                    if (!bridgeExploration)
                        return std::unexpected(std::move(bridgeExploration.error()));
                    auto explored = *bridgeExploration;

                    if (explored && *explored) {
                        // concatenate the bridge path with the new path
                        auto bridgePath = bridgePathFinder->extract_result();
                        if (!bridgePath)
                            return std::unexpected(ActorMovementControllerException(
                                "Successful bridge search has no path"));
                        auto newPath = std::move(*bridgePath);
                        newPath.append_range(path);
                        path = std::move(newPath);
                    } else {
                        // if the gap isn't bridged in a single tick, reset and start over
                        reset();
                        return {};
                    }
                }

                bool valid = true;
                if (!path.empty()) {
                    auto edgeValid = validate_edge_(movementController, path[0]);
                    if (!edgeValid)
                        return std::unexpected(std::move(edgeValid.error()));
                    valid = *edgeValid;
                }
                if (!valid)
                    return terminal(false);

                edgeTimer_ = newEdgeTimer;
                edgeIndex_ = newEdgeIndex;
                path_ = std::move(path);
                if (path_->empty())
                    return terminal(true);
            } else {
                return terminal(false);
            }
        }
    }
    return {};
}

std::expected<std::optional<bool>, StarException>
PathController::move(ActorMovementController& movementController,
                     ActorMovementParameters const& parameters,
                     ActorMovementModifiers const& modifiers, bool run, float dt) {
    using namespace platformer_a_star;

    // pathfind to a new target position in the background while moving on the current path
    if (pathFinder_ && targetPosition_) {
        auto result = find_path(movementController, *targetPosition_);
        if (!result || result->has_value())
            return result;
    }

    if (!path_)
        return {};

    controlFace_ = {};

    while (edgeIndex_ < path_->size()) {
        auto& edge = (*path_)[edgeIndex_];
        Vec2F delta = world_.get().geometry().diff(edge.target.position, edge.source.position);

        Vec2F sourceVelocity;
        Vec2F targetVelocity;
        switch (edge.action) {
            case Action::Jump:
                if (modifiers.jumpingSuppressed) {
                    reset();
                    return {};
                }
                break;
            case Action::Arc:
                sourceVelocity = edge.source.velocity.value_or(Vec2F());
                targetVelocity = edge.target.velocity.value_or(Vec2F());
                break;
            case Action::Drop:
                targetVelocity = edge.target.velocity.value_or(Vec2F());
                break;
            case Action::Fly:
                {
                    // accelerate along path using airForce
                    float angleFactor =
                        movementController.velocity().normalized() * delta.normalized();
                    float speedAlongAngle = angleFactor * movementController.velocity().magnitude();
                    auto acc = parameters.airForce.value_or(0.0) / movementController.mass();
                    sourceVelocity =
                        delta.normalized() *
                        std::fmin(parameters.flySpeed.value_or(0.0), speedAlongAngle + acc * dt);
                    targetVelocity = sourceVelocity;
                }
                break;
            case Action::Swim:
                sourceVelocity = targetVelocity =
                    delta.normalized() * parameters.flySpeed.value_or(0.0f) *
                    (1.0f - parameters.liquidImpedance.value_or(0.0f));
                break;
            case Action::Walk:
                sourceVelocity = delta.normalized() * (run ? parameters.runSpeed.value_or(0.0f)
                                                           : parameters.walkSpeed.value_or(0.0f));
                sourceVelocity *= modifiers.speedModifier;
                targetVelocity = sourceVelocity;
                break;
            default:
                {
                }
        }

        Vec2F averageVelocity = (sourceVelocity + targetVelocity) / 2.0;
        float averageSpeed = averageVelocity.magnitude();
        auto edgeTime = averageSpeed > 0.0f ? delta.magnitude() / averageSpeed : 0.2;

        auto edgeProgress = edgeTimer_ / edgeTime;
        if (edgeProgress > 1.0f) {
            edgeTimer_ -= edgeTime;
            edgeIndex_++;
            if (edgeIndex_ < path_->size()) {
                auto valid = validate_edge_(movementController, (*path_)[edgeIndex_]);
                if (!valid)
                    return std::unexpected(std::move(valid.error()));
                if (!*valid) {
                    reset();
                    return {};
                }
            }
            continue;
        }

        auto currentVelocity = sourceVelocity + ((targetVelocity - sourceVelocity) * edgeProgress);
        movementController.set_velocity(currentVelocity);
        auto movement = (currentVelocity + sourceVelocity) / 2.0 * edgeTimer_;
        movementController.set_position(edge.source.position + movement);

        if (auto direction = direction_of(delta[0]))
            controlFace_ = direction;

        edgeTimer_ += dt;
        return {};
    }

    if (auto lastEdge = path_->back_value()) {
        movementController.set_position(lastEdge->target.position);
        movementController.set_velocity(Vec2F());
    }

    // reached the end of the path, success unless we're also currently pathfinding to a new position
    if (pathFinder_)
        return {};
    else
        return true;
}

std::expected<bool, StarException>
PathController::validate_edge_(ActorMovementController& movementController,
                               platformer_a_star::Edge const& edge) {
    using namespace platformer_a_star;
    auto const groundCollision = CollisionSet{CollisionKind::Null, CollisionKind::Block,
                                              CollisionKind::Slippery, CollisionKind::Platform};
    auto const solidCollision =
        CollisionSet{CollisionKind::Null, CollisionKind::Block, CollisionKind::Slippery};
    auto openDoors = [this, &world = world_.get()](
                         RectF const& bounds) -> std::expected<bool, StarException> {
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
    auto poly = movementController.collision_poly();
    poly.translate(edge.target.position);
    auto worldCollision = world_.get().poly_collision(poly);
    if (!worldCollision)
        return std::unexpected(std::move(worldCollision.error()));
    bool collided = *worldCollision;
    if (!collided) {
        auto moving = moving_collision_(movementController, poly);
        if (!moving)
            return std::unexpected(std::move(moving.error()));
        collided = *moving;
    }
    if (collided) {
        auto bounds = RectI::integral(poly.bounding_box());
        auto tileCollision = world_.get().rect_tile_collision(bounds);
        if (!tileCollision)
            return std::unexpected(std::move(tileCollision.error()));
        if (!*tileCollision)
            return false;
        auto solid = world_.get().rect_tile_collision(bounds, solidCollision);
        if (!solid)
            return std::unexpected(std::move(solid.error()));
        if (*solid)
            return false;
        auto opened = openDoors(poly.bounding_box());
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        if (!*opened)
            return false;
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
                    return std::unexpected(std::move(grounded.error()));
                if (*grounded)
                    return true;
                return inLiquid(edge.target.position);
            }
        case Action::Drop:
            {
                auto grounded =
                    on_ground_(movementController, edge.source.position, groundCollision);
                if (!grounded)
                    return std::unexpected(std::move(grounded.error()));
                if (!*grounded)
                    return false;
                auto solid = on_ground_(movementController, edge.source.position, solidCollision);
                if (!solid)
                    return std::unexpected(std::move(solid.error()));
                return !*solid;
            }
        default:
            return true;
    }
}

std::expected<bool, StarException>
PathController::moving_collision_(ActorMovementController& movementController,
                                  PolyF const& collisionPoly) {
    bool collided = false;
    auto scanned =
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
    if (!scanned)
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
