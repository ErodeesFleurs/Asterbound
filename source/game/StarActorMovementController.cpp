import star.json;
import star.json_extra;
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

import star.algorithm;
namespace Star {

ActorJumpProfile::ActorJumpProfile() = default;

std::expected<ActorJumpProfile, StarException> ActorJumpProfile::create(Json const& config) {
    ActorJumpProfile value;
    auto jumpSpeedResult = config.opt_float("jumpSpeed");
    if (!jumpSpeedResult)
        return std::unexpected(std::move(jumpSpeedResult.error()));
    value.jumpSpeed = *jumpSpeedResult;
    auto jumpControlForceResult = config.opt_float("jumpControlForce");
    if (!jumpControlForceResult)
        return std::unexpected(std::move(jumpControlForceResult.error()));
    value.jumpControlForce = *jumpControlForceResult;
    auto jumpInitialPercentageResult = config.opt_float("jumpInitialPercentage");
    if (!jumpInitialPercentageResult)
        return std::unexpected(std::move(jumpInitialPercentageResult.error()));
    value.jumpInitialPercentage = *jumpInitialPercentageResult;
    auto jumpHoldTimeResult = config.opt_float("jumpHoldTime");
    if (!jumpHoldTimeResult)
        return std::unexpected(std::move(jumpHoldTimeResult.error()));
    value.jumpHoldTime = *jumpHoldTimeResult;
    auto jumpTotalHoldTimeResult = config.opt_float("jumpTotalHoldTime");
    if (!jumpTotalHoldTimeResult)
        return std::unexpected(std::move(jumpTotalHoldTimeResult.error()));
    value.jumpTotalHoldTime = *jumpTotalHoldTimeResult;
    auto multiJumpResult = config.opt_bool("multiJump");
    if (!multiJumpResult)
        return std::unexpected(std::move(multiJumpResult.error()));
    value.multiJump = *multiJumpResult;
    auto reJumpDelayResult = config.opt_float("reJumpDelay");
    if (!reJumpDelayResult)
        return std::unexpected(std::move(reJumpDelayResult.error()));
    value.reJumpDelay = *reJumpDelayResult;
    auto autoJumpResult = config.opt_bool("autoJump");
    if (!autoJumpResult)
        return std::unexpected(std::move(autoJumpResult.error()));
    value.autoJump = *autoJumpResult;
    auto collisionCancelledResult = config.opt_bool("collisionCancelled");
    if (!collisionCancelledResult)
        return std::unexpected(std::move(collisionCancelledResult.error()));
    value.collisionCancelled = *collisionCancelledResult;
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
    auto object = config->to_object();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return create(Json(std::move(*object)));
}

ActorMovementParameters::ActorMovementParameters() = default;

std::expected<ActorMovementParameters, StarException>
ActorMovementParameters::create(Json const& config) {
    ActorMovementParameters value;
    if (config.is_null())
        return value;

    auto massResult = config.opt_float("mass");
    if (!massResult)
        return std::unexpected(std::move(massResult.error()));
    value.mass = *massResult;
    auto gravityMultiplierResult = config.opt_float("gravityMultiplier");
    if (!gravityMultiplierResult)
        return std::unexpected(std::move(gravityMultiplierResult.error()));
    value.gravityMultiplier = *gravityMultiplierResult;
    auto liquidBuoyancyResult = config.opt_float("liquidBuoyancy");
    if (!liquidBuoyancyResult)
        return std::unexpected(std::move(liquidBuoyancyResult.error()));
    value.liquidBuoyancy = *liquidBuoyancyResult;
    auto airBuoyancyResult = config.opt_float("airBuoyancy");
    if (!airBuoyancyResult)
        return std::unexpected(std::move(airBuoyancyResult.error()));
    value.airBuoyancy = *airBuoyancyResult;
    auto bounceFactorResult = config.opt_float("bounceFactor");
    if (!bounceFactorResult)
        return std::unexpected(std::move(bounceFactorResult.error()));
    value.bounceFactor = *bounceFactorResult;
    auto stopOnFirstBounceResult = config.opt_bool("stopOnFirstBounce");
    if (!stopOnFirstBounceResult)
        return std::unexpected(std::move(stopOnFirstBounceResult.error()));
    value.stopOnFirstBounce = *stopOnFirstBounceResult;
    auto enableSurfaceSlopeCorrectionResult = config.opt_bool("enableSurfaceSlopeCorrection");
    if (!enableSurfaceSlopeCorrectionResult)
        return std::unexpected(std::move(enableSurfaceSlopeCorrectionResult.error()));
    value.enableSurfaceSlopeCorrection = *enableSurfaceSlopeCorrectionResult;
    auto slopeSlidingFactorResult = config.opt_float("slopeSlidingFactor");
    if (!slopeSlidingFactorResult)
        return std::unexpected(std::move(slopeSlidingFactorResult.error()));
    value.slopeSlidingFactor = *slopeSlidingFactorResult;
    auto maxMovementPerStepResult = config.opt_float("maxMovementPerStep");
    if (!maxMovementPerStepResult)
        return std::unexpected(std::move(maxMovementPerStepResult.error()));
    value.maxMovementPerStep = *maxMovementPerStepResult;
    auto maximumCorrectionResult = config.opt_float("maximumCorrection");
    if (!maximumCorrectionResult)
        return std::unexpected(std::move(maximumCorrectionResult.error()));
    value.maximumCorrection = *maximumCorrectionResult;
    auto speedLimitResult = config.opt_float("speedLimit");
    if (!speedLimitResult)
        return std::unexpected(std::move(speedLimitResult.error()));
    value.speedLimit = *speedLimitResult;

    // "collisionPoly" is used as a synonym for setting both the standing and
    // crouching polys.

    auto collisionPolyConfigResult = config.get("collisionPoly", {});
    if (!collisionPolyConfigResult)
        return std::unexpected(std::move(collisionPolyConfigResult.error()));
    auto const& collisionPolyConfig = *collisionPolyConfigResult;
    auto standingPolyConfigResult = config.get("standingPoly", {});
    if (!standingPolyConfigResult)
        return std::unexpected(std::move(standingPolyConfigResult.error()));
    auto const& standingPolyConfig = *standingPolyConfigResult;
    auto crouchingPolyConfigResult = config.get("crouchingPoly", {});
    if (!crouchingPolyConfigResult)
        return std::unexpected(std::move(crouchingPolyConfigResult.error()));
    auto const& crouchingPolyConfig = *crouchingPolyConfigResult;

    if (!standingPolyConfig.is_null()) {
        auto standingPolyValue = json_to_polyf(standingPolyConfig);
        if (!standingPolyValue)
            return std::unexpected(std::move(standingPolyValue.error()));
        value.standingPoly = std::move(*standingPolyValue);
    } else if (!collisionPolyConfig.is_null()) {
        auto standingPolyValue = json_to_polyf(collisionPolyConfig);
        if (!standingPolyValue)
            return std::unexpected(std::move(standingPolyValue.error()));
        value.standingPoly = std::move(*standingPolyValue);
    }

    if (!crouchingPolyConfig.is_null()) {
        auto crouchingPolyValue = json_to_polyf(crouchingPolyConfig);
        if (!crouchingPolyValue)
            return std::unexpected(std::move(crouchingPolyValue.error()));
        value.crouchingPoly = std::move(*crouchingPolyValue);
    } else if (!collisionPolyConfig.is_null()) {
        auto crouchingPolyValue = json_to_polyf(collisionPolyConfig);
        if (!crouchingPolyValue)
            return std::unexpected(std::move(crouchingPolyValue.error()));
        value.crouchingPoly = std::move(*crouchingPolyValue);
    }

    auto stickyCollisionResult = config.opt_bool("stickyCollision");
    if (!stickyCollisionResult)
        return std::unexpected(std::move(stickyCollisionResult.error()));
    value.stickyCollision = *stickyCollisionResult;
    auto stickyForceResult = config.opt_float("stickyForce");
    if (!stickyForceResult)
        return std::unexpected(std::move(stickyForceResult.error()));
    value.stickyForce = *stickyForceResult;

    auto walkSpeedResult = config.opt_float("walkSpeed");
    if (!walkSpeedResult)
        return std::unexpected(std::move(walkSpeedResult.error()));
    value.walkSpeed = *walkSpeedResult;
    auto runSpeedResult = config.opt_float("runSpeed");
    if (!runSpeedResult)
        return std::unexpected(std::move(runSpeedResult.error()));
    value.runSpeed = *runSpeedResult;
    auto flySpeedResult = config.opt_float("flySpeed");
    if (!flySpeedResult)
        return std::unexpected(std::move(flySpeedResult.error()));
    value.flySpeed = *flySpeedResult;
    auto airFrictionResult = config.opt_float("airFriction");
    if (!airFrictionResult)
        return std::unexpected(std::move(airFrictionResult.error()));
    value.airFriction = *airFrictionResult;
    auto liquidFrictionResult = config.opt_float("liquidFriction");
    if (!liquidFrictionResult)
        return std::unexpected(std::move(liquidFrictionResult.error()));
    value.liquidFriction = *liquidFrictionResult;
    auto minimumLiquidPercentageResult = config.opt_float("minimumLiquidPercentage");
    if (!minimumLiquidPercentageResult)
        return std::unexpected(std::move(minimumLiquidPercentageResult.error()));
    value.minimumLiquidPercentage = *minimumLiquidPercentageResult;
    auto liquidImpedanceResult = config.opt_float("liquidImpedance");
    if (!liquidImpedanceResult)
        return std::unexpected(std::move(liquidImpedanceResult.error()));
    value.liquidImpedance = *liquidImpedanceResult;
    auto normalGroundFrictionResult = config.opt_float("normalGroundFriction");
    if (!normalGroundFrictionResult)
        return std::unexpected(std::move(normalGroundFrictionResult.error()));
    value.normalGroundFriction = *normalGroundFrictionResult;
    auto ambulatingGroundFrictionResult = config.opt_float("ambulatingGroundFriction");
    if (!ambulatingGroundFrictionResult)
        return std::unexpected(std::move(ambulatingGroundFrictionResult.error()));
    value.ambulatingGroundFriction = *ambulatingGroundFrictionResult;
    auto groundForceResult = config.opt_float("groundForce");
    if (!groundForceResult)
        return std::unexpected(std::move(groundForceResult.error()));
    value.groundForce = *groundForceResult;
    auto airForceResult = config.opt_float("airForce");
    if (!airForceResult)
        return std::unexpected(std::move(airForceResult.error()));
    value.airForce = *airForceResult;
    auto liquidForceResult = config.opt_float("liquidForce");
    if (!liquidForceResult)
        return std::unexpected(std::move(liquidForceResult.error()));
    value.liquidForce = *liquidForceResult;

    auto airJumpProfileConfig = config.opt("airJumpProfile");
    if (!airJumpProfileConfig)
        return std::unexpected(std::move(airJumpProfileConfig.error()));
    if (*airJumpProfileConfig) {
        auto airJumpProfileValue = ActorJumpProfile::create(**airJumpProfileConfig);
        if (!airJumpProfileValue)
            return std::unexpected(std::move(airJumpProfileValue.error()));
        value.airJumpProfile = std::move(*airJumpProfileValue);
    }
    auto liquidJumpProfileConfig = config.opt("liquidJumpProfile");
    if (!liquidJumpProfileConfig)
        return std::unexpected(std::move(liquidJumpProfileConfig.error()));
    if (*liquidJumpProfileConfig) {
        auto liquidJumpProfileValue = ActorJumpProfile::create(**liquidJumpProfileConfig);
        if (!liquidJumpProfileValue)
            return std::unexpected(std::move(liquidJumpProfileValue.error()));
        value.liquidJumpProfile = std::move(*liquidJumpProfileValue);
    }

    auto fallStatusSpeedMinResult = config.opt_float("fallStatusSpeedMin");
    if (!fallStatusSpeedMinResult)
        return std::unexpected(std::move(fallStatusSpeedMinResult.error()));
    value.fallStatusSpeedMin = *fallStatusSpeedMinResult;
    auto fallThroughSustainFramesResult = config.opt_int("fallThroughSustainFrames");
    if (!fallThroughSustainFramesResult)
        return std::unexpected(std::move(fallThroughSustainFramesResult.error()));
    value.fallThroughSustainFrames = *fallThroughSustainFramesResult;
    auto maximumPlatformCorrectionResult = config.opt_float("maximumPlatformCorrection");
    if (!maximumPlatformCorrectionResult)
        return std::unexpected(std::move(maximumPlatformCorrectionResult.error()));
    value.maximumPlatformCorrection = *maximumPlatformCorrectionResult;
    auto maximumPlatformCorrectionVelocityFactorResult =
        config.opt_float("maximumPlatformCorrectionVelocityFactor");
    if (!maximumPlatformCorrectionVelocityFactorResult)
        return std::unexpected(std::move(maximumPlatformCorrectionVelocityFactorResult.error()));
    value.maximumPlatformCorrectionVelocityFactor = *maximumPlatformCorrectionVelocityFactorResult;

    auto physicsEffectCategoriesConfig = config.opt("physicsEffectCategories");
    if (!physicsEffectCategoriesConfig)
        return std::unexpected(std::move(physicsEffectCategoriesConfig.error()));
    if (*physicsEffectCategoriesConfig) {
        auto physicsEffectCategoriesValue = json_to_string_set(**physicsEffectCategoriesConfig);
        if (!physicsEffectCategoriesValue)
            return std::unexpected(std::move(physicsEffectCategoriesValue.error()));
        value.physicsEffectCategories = std::move(*physicsEffectCategoriesValue);
    }

    auto groundMovementMinimumSustainResult = config.opt_float("groundMovementMinimumSustain");
    if (!groundMovementMinimumSustainResult)
        return std::unexpected(std::move(groundMovementMinimumSustainResult.error()));
    value.groundMovementMinimumSustain = *groundMovementMinimumSustainResult;
    auto groundMovementMaximumSustainResult = config.opt_float("groundMovementMaximumSustain");
    if (!groundMovementMaximumSustainResult)
        return std::unexpected(std::move(groundMovementMaximumSustainResult.error()));
    value.groundMovementMaximumSustain = *groundMovementMaximumSustainResult;
    auto groundMovementCheckDistanceResult = config.opt_float("groundMovementCheckDistance");
    if (!groundMovementCheckDistanceResult)
        return std::unexpected(std::move(groundMovementCheckDistanceResult.error()));
    value.groundMovementCheckDistance = *groundMovementCheckDistanceResult;

    auto collisionEnabledResult = config.opt_bool("collisionEnabled");
    if (!collisionEnabledResult)
        return std::unexpected(std::move(collisionEnabledResult.error()));
    value.collisionEnabled = *collisionEnabledResult;
    auto frictionEnabledResult = config.opt_bool("frictionEnabled");
    if (!frictionEnabledResult)
        return std::unexpected(std::move(frictionEnabledResult.error()));
    value.frictionEnabled = *frictionEnabledResult;
    auto gravityEnabledResult = config.opt_bool("gravityEnabled");
    if (!gravityEnabledResult)
        return std::unexpected(std::move(gravityEnabledResult.error()));
    value.gravityEnabled = *gravityEnabledResult;

    auto pathExploreRateResult = config.opt_float("pathExploreRate");
    if (!pathExploreRateResult)
        return std::unexpected(std::move(pathExploreRateResult.error()));
    value.pathExploreRate = *pathExploreRateResult;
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
    ActorMovementModifiers value;
    if (!config.is_null()) {
        auto groundMovementModifierResult = config.get_float("groundMovementModifier", 1.0f);
        if (!groundMovementModifierResult)
            return std::unexpected(std::move(groundMovementModifierResult.error()));
        value.groundMovementModifier = *groundMovementModifierResult;
        auto liquidMovementModifierResult = config.get_float("liquidMovementModifier", 1.0f);
        if (!liquidMovementModifierResult)
            return std::unexpected(std::move(liquidMovementModifierResult.error()));
        value.liquidMovementModifier = *liquidMovementModifierResult;
        auto speedModifierResult = config.get_float("speedModifier", 1.0f);
        if (!speedModifierResult)
            return std::unexpected(std::move(speedModifierResult.error()));
        value.speedModifier = *speedModifierResult;
        auto airJumpModifierResult = config.get_float("airJumpModifier", 1.0f);
        if (!airJumpModifierResult)
            return std::unexpected(std::move(airJumpModifierResult.error()));
        value.airJumpModifier = *airJumpModifierResult;
        auto liquidJumpModifierResult = config.get_float("liquidJumpModifier", 1.0f);
        if (!liquidJumpModifierResult)
            return std::unexpected(std::move(liquidJumpModifierResult.error()));
        value.liquidJumpModifier = *liquidJumpModifierResult;
        auto runningSuppressedResult = config.get_bool("runningSuppressed", false);
        if (!runningSuppressedResult)
            return std::unexpected(std::move(runningSuppressedResult.error()));
        value.runningSuppressed = *runningSuppressedResult;
        auto jumpingSuppressedResult = config.get_bool("jumpingSuppressed", false);
        if (!jumpingSuppressedResult)
            return std::unexpected(std::move(jumpingSuppressedResult.error()));
        value.jumpingSuppressed = *jumpingSuppressedResult;
        auto facingSuppressedResult = config.get_bool("facingSuppressed", false);
        if (!facingSuppressedResult)
            return std::unexpected(std::move(facingSuppressedResult.error()));
        value.facingSuppressed = *facingSuppressedResult;
        auto movementSuppressedResult = config.get_bool("movementSuppressed", false);
        if (!movementSuppressedResult)
            return std::unexpected(std::move(movementSuppressedResult.error()));
        value.movementSuppressed = *movementSuppressedResult;
    }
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
    controlRun_ = false;
    controlCrouch_ = false;
    controlDown_ = false;
    controlJump_ = false;
    controlJumpAnyway_ = false;

    fallThroughSustain_ = 0;
    lastControlJump_ = false;
    lastControlDown_ = false;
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
    controlPathMove_.reset();
    pathMoveResult_.reset();
    pathController_.reset();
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
    auto movingName = state.get_string("movingDirection");
    if (!movingName)
        return std::unexpected(std::move(movingName.error()));
    auto movingDirection = enum_value<DIRECTION_NAMES>(*movingName);
    if (!movingDirection)
        return std::unexpected(std::move(movingDirection.error()));
    auto facingName = state.get_string("facingDirection");
    if (!facingName)
        return std::unexpected(std::move(facingName.error()));
    auto facingDirection = enum_value<DIRECTION_NAMES>(*facingName);
    if (!facingDirection)
        return std::unexpected(std::move(facingDirection.error()));
    auto crouchingValue = state.get_bool("crouching");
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
    return pathController_ && !pathMoveResult_ && pathController_->pathfinding();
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
    controlMove_ = direction;
    controlRun_ = run;
}

void ActorMovementController::control_face(Direction direction) {
    controlFace_ = direction;
}

void ActorMovementController::control_down() {
    controlDown_ = true;
}

void ActorMovementController::control_crouch() {
    controlCrouch_ = true;
}

void ActorMovementController::control_jump(bool jumpEvenIfUnable) {
    controlJump_ = true;
    controlJumpAnyway_ |= jumpEvenIfUnable;
}

void ActorMovementController::control_fly(Vec2F const& velocity) {
    controlFly_ = velocity;
}

std::expected<std::optional<bool>, StarException>
ActorMovementController::path_move(Vec2F const& position,
                                   std::optional<platformer_a_star::Parameters> const& parameters) {
    if (!pathController_) {
        auto activeWorld = world();
        if (!activeWorld)
            return std::unexpected(std::move(activeWorld.error()));
        pathController_ = std::make_unique<PathController>(activeWorld->get());
    }

    if (parameters && pathController_->set_parameters(*parameters))
        pathMoveResult_.reset();

    if (auto completed = std::exchange(pathMoveResult_, {});
        completed && completed->first == position) {
        pathController_->reset();
        controlPathMove_.reset();
        return completed->second;
    }

    auto result = pathController_->find_path(*this, position);
    if (result && result->has_value()) {
        pathController_->reset();
        controlPathMove_.reset();
    }
    return result;
}

std::expected<std::optional<bool>, StarException> ActorMovementController::control_path_move(
    Vec2F const& position, bool run,
    std::optional<platformer_a_star::Parameters> const& parameters) {
    auto result = path_move(position, parameters);
    if (result && !result->has_value())
        controlPathMove_.emplace(position, run);
    return result;
}

void ActorMovementController::set_move_speed_multiplier(float scale) {
    moveSpeedMultiplier_ = scale;
}

void ActorMovementController::clear_controls() {
    controlRotationRate_ = 0.0f;
    controlAcceleration_ = Vec2F();
    controlForce_ = Vec2F();
    controlApproachVelocities_.clear();
    controlApproachVelocityAlongAngles_.clear();
    controlMove_ = {};
    controlFace_ = {};
    controlRun_ = false;
    controlCrouch_ = false;
    controlDown_ = false;
    controlJump_ = false;
    controlJumpAnyway_ = false;
    controlFly_ = {};
    controlPathMove_.reset();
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

        if (activeModifiers.movementSuppressed) {
            controlMove_ = {};
            controlRun_ = false;
            controlCrouch_ = false;
            controlDown_ = false;
            controlJump_ = false;
            controlFly_ = {};
            controlPathMove_.reset();
        }

        if (controlMove_.has_value() || controlCrouch_ || controlDown_ || controlJump_ ||
            controlFly_.has_value() || !controlApproachVelocities_.empty() ||
            !controlApproachVelocityAlongAngles_.empty()) {
            // controlling any other movement overrides the pathing
            controlPathMove_.reset();
        }

        if (controlPathMove_ && !pathMoveResult_) {
            if (applied_force_region()) {
                pathController_->reset();
            } else if (!pathController_->pathfinding()) {
                auto pathResult = pathController_->move(*this, activeParameters, activeModifiers,
                                                        controlPathMove_->second, dt);
                if (!pathResult)
                    return std::unexpected(std::move(pathResult.error()));
                if (*pathResult)
                    pathMoveResult_.emplace(controlPathMove_->first, **pathResult);

                auto action = pathController_->current_action();
                bool onGround = false;
                if (auto a = action) {
                    using namespace platformer_a_star;
                    walking_.set(a == Action::Walk && !controlPathMove_->second);
                    running_.set(a == Action::Walk && controlPathMove_->second);
                    flying_.set(a == Action::Fly || a == Action::Swim);
                    falling_.set((a == Action::Arc && y_velocity() < 0.0f) || a == Action::Drop);
                    jumping_.set(a == Action::Arc && y_velocity() >= 0.0f);

                    onGround = a == Action::Walk || a == Action::Drop || a == Action::Jump;

                    if (a == Action::Land || a == Action::Jump) {
                        auto inLiquid = liquid_percentage() >=
                                        activeParameters.minimumLiquidPercentage.value_or(1.0);
                        liquidMovement_.set(inLiquid);
                        groundMovement_.set(!inLiquid);
                        onGround = !inLiquid && onGround;
                    } else {
                        liquidMovement_.set(a == Action::Swim);
                        groundMovement_.set(a != Action::Arc && a != Action::Swim);
                    }
                } else {
                    walking_.set(false);
                    running_.set(false);
                }
                auto pathFacing = pathController_->facing();
                auto facing =
                    (controlFace_ ? controlFace_ : pathFacing).value_or(facingDirection_.get());
                facingDirection_.set(facing);
                set_moving_direction_(pathFacing.value_or(facingDirection_.get()));

                if (auto result = apply_mc_parameters_(activeParameters); !result)
                    return std::unexpected(std::move(result.error()));

                // MovementController still handles updating liquid percentage and updating force regions
                if (auto result = update_liquid_percentage(); !result)
                    return std::unexpected(std::move(result.error()));
                if (auto result = update_force_regions(); !result)
                    return std::unexpected(std::move(result.error()));
                // Set the ground flag manually on this path, which skips MovementController::tick_master.
                set_on_ground(onGround);
                // Hold the receipt until the next request, not the finished edge list.
                if (pathMoveResult_)
                    pathController_->reset();
                clear_controls();
                return {};
            } else {
                auto pathResult = pathController_->find_path(*this, controlPathMove_->first);
                if (!pathResult)
                    return std::unexpected(std::move(pathResult.error()));
                if (*pathResult)
                    pathMoveResult_.emplace(controlPathMove_->first, **pathResult);
            }
        } else if (!pathMoveResult_) {
            pathController_.reset();
        }

        // Do some basic movement consistency checks.
        if (controlFly_)
            controlMove_ = {};

        if ((controlDown_ && !lastControlDown_) || controlFly_)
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
        bool running = controlRun_ && !activeModifiers.runningSuppressed;

        if (controlFly_) {
            Vec2F flyVelocity = *controlFly_;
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
                controlJump_ && (!activeModifiers.jumpingSuppressed || controlJumpAnyway_);

            // We are doing a jump if m_reJumpTimer has run out and there has been a
            // new m_controlJump command which was just recently triggered.  If
            // jumpProfile.autoJump is set, then we don't care whether it is a new
            // m_controlJump command, m_controlJump can be held.
            if (reJumpTimer_.ready() && controlJump &&
                ((*jumpProfile.autoJump) || !lastControlJump_)) {
                if (standingJumpable || (*jumpProfile.multiJump) || controlJumpAnyway_)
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

            if (controlMove_ == Direction::Left) {
                updatedMovingDirection = Direction::Left;
                targetHorizontalAmbulatingVelocity_ =
                    -1.0f * (running
                                 ? (*activeParameters.runSpeed) * activeModifiers.speedModifier
                                 : (*activeParameters.walkSpeed) * activeModifiers.speedModifier);
            } else if (controlMove_ == Direction::Right) {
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
            if (controlFace_)
                facingDirection_.set(*controlFace_);
            else if (updatedMovingDirection)
                facingDirection_.set(*updatedMovingDirection);
            else if (controlPathMove_ && pathController_ && pathController_->facing())
                facingDirection_.set(*pathController_->facing());
        }

        groundMovement_.set(!groundMovementSustainTimer_.ready());
        if (groundMovement_.get()) {
            running_.set(running && controlMove_);
            walking_.set(!running && controlMove_);
            crouching_.set(controlCrouch_ && !controlMove_);
        }
        flying_.set(static_cast<bool>(controlFly_));

        bool falling =
            (y_velocity() < (*activeParameters.fallStatusSpeedMin)) && !groundMovement_.get();
        falling_.set(falling);

        if (auto result = MovementController::tick_master(dt); !result)
            return std::unexpected(std::move(result.error()));

        lastControlJump_ = controlJump_;
        lastControlDown_ = controlDown_;

        if (liquidMovement_.get())
            canJump_.set(reJumpTimer_.ready() && (!groundMovementSustainTimer_.ready() ||
                                                  (*activeParameters.liquidJumpProfile.multiJump)));
        else
            canJump_.set(reJumpTimer_.ready() && (!groundMovementSustainTimer_.ready() ||
                                                  (*activeParameters.airJumpProfile.multiJump)));
    }

    clear_controls();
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

    mcParameters.ignorePlatformCollision = fallThroughSustain_ > 0 || controlFly_ || controlDown_;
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
        auto exploration = queue ? queue->get().poll(pathFinder_, rate)
                                 : pathFinder_->explore(rate);
        if (!exploration)
            return std::unexpected(std::move(exploration.error()));
        auto explored = *exploration;
        if (explored) {
            auto pathfinder = std::move(pathFinder_);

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
                if (!valid) {
                    // reset if the first edge is invalid
                    reset();
                    return false;
                }

                edgeTimer_ = newEdgeTimer;
                edgeIndex_ = newEdgeIndex;
                path_ = std::move(path);
                if (path_->empty())
                    return true;
            } else {
                reset();
                return false;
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
    auto openDoors = [&world =
                          world_.get()](RectF const& bounds) -> std::expected<bool, StarException> {
        auto objects = world.entity_query(bounds, entity_type_filter<Object>());
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        bool opened = false;
        for (auto const& entity : *objects) {
            if (auto object = as<Object>(entity); object && object->is_master()) {
                auto arg = world.lua_root()->lua_engine().create_string("closedDoor");
                if (!arg)
                    return std::unexpected(std::move(arg.error()));
                auto response = object->call_script("hasCapability", LuaVariadic<LuaValue>{*arg});
                if (!response)
                    return std::unexpected(std::move(response.error()));
                if (*response && std::holds_alternative<LuaBoolean>(**response) &&
                    std::get<LuaBoolean>(**response)) {
                    auto sent = world.send_entity_message(entity->entity_id(), "openDoor");
                    if (!sent)
                        return std::unexpected(std::move(sent.error()));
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
