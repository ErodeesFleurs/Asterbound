import std;
import star.optional;
import star.string;
import star.list;
import star.map;
import star.json;
import star.lua;
import star.format;
import star.lua_game_converters;
import star.lua_converters;
import star.inventory_types;
import star.collision_block;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.status_types;
import star.damage;
import star.damage_types;
import star.liquid_types;
import star.game_types;
import star.drawable;
import star.asset_path;
import star.color;
import star.physics_entity;
import star.force_regions;
import star.mixer;
import star.bi_map;

import star.collection_database;
import star.lua_root;
import star.root;
import star.image_metadata_database;

import star.behavior_database;
import star.behavior_state;
import star.platformer_astar;

import star.vector;
import star.matrix3;
import star.line;
import star.rect;
import star.poly;
namespace Star {

namespace {

[[nodiscard]] std::expected<void, StarException> setFields(LuaStackValue) {
    return {};
}

template <typename Key, typename Value, typename... Rest>
[[nodiscard]] std::expected<void, StarException> setFields(LuaStackValue table, Key&& key,
                                                           Value&& value, Rest&&... rest) {
    auto result = table.set(std::forward<Key>(key), std::forward<Value>(value));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return setFields(table, std::forward<Rest>(rest)...);
}

template <typename... Fields>
[[nodiscard]] std::expected<void, StarException> makeTable(LuaStack stack, Fields&&... fields) {
    constexpr auto arrayFields = []<std::size_t... I>(std::index_sequence<I...>) {
        return (0 + ... +
                int(std::is_integral_v<
                    std::remove_cvref_t<std::tuple_element_t<2 * I, std::tuple<Fields...>>>>));
    }(std::make_index_sequence<sizeof...(Fields) / 2>{});
    auto created =
        stack.create_table(arrayFields, static_cast<int>(sizeof...(Fields) / 2) - arrayFields);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = std::move(*created);
    auto result = setFields(table, std::forward<Fields>(fields)...);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

template <typename T, typename Key>
[[nodiscard]] std::expected<std::optional<T>, StarException> maybeField(LuaStackValue table,
                                                                        Key&& key) {
    return table.maybe_get<T>(std::forward<Key>(key));
}

[[nodiscard]] std::expected<bool, StarException> readFields(LuaStackValue) {
    return true;
}

// A failed probe is distinct from a failed table operation or converter.
template <typename Key, typename Value, typename... Rest>
[[nodiscard]] std::expected<bool, StarException> readFields(LuaStackValue table, Key&& key,
                                                            Value& value, Rest&&... rest) {
    auto converted = maybeField<Value>(table, std::forward<Key>(key));
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return false;
    value = std::move(**converted);
    return readFields(table, std::forward<Rest>(rest)...);
}

}  // namespace

std::expected<void, StarException> LuaConverter<InventorySlot>::from(LuaStack stack,
                                                                     InventorySlot const& k) {
    if (std::holds_alternative<EquipmentSlot>(k)) {
        auto name = enum_name<equipment_slot_names>(std::get<EquipmentSlot>(k));
        if (!name)
            return std::unexpected(std::move(name.error()));
        return stack.push(*name);
    } else if (std::holds_alternative<BagSlot>(k)) {
        auto const& bag = std::get<BagSlot>(k);
        return makeTable(stack, 1, bag.bag_name, 2, bag.index);
    } else if (std::holds_alternative<SwapSlot>(k)) {
        return stack.push("swap");
    } else if (std::holds_alternative<TrashSlot>(k)) {
        return stack.push("trash");
    }
    return stack.push(LUA_NIL);
}

std::expected<std::optional<InventorySlot>, StarException>
LuaConverter<InventorySlot>::to(LuaStackValue v) {
    if (v.is<LuaString>()) {
        auto string = v.string_view();
        auto swap = string.equals_ignore_case("swap");
        if (!swap)
            return std::unexpected(std::move(swap.error()));
        if (*swap)
            return InventorySlot(SwapSlot());
        auto trash = string.equals_ignore_case("trash");
        if (!trash)
            return std::unexpected(std::move(trash.error()));
        if (*trash)
            return InventorySlot(TrashSlot());
        auto equipment = maybe_enum_value<equipment_slot_names>(string);
        if (!equipment)
            return std::unexpected(std::move(equipment.error()));
        if (*equipment)
            return InventorySlot(**equipment);
    } else if (v.is<LuaTable>()) {
        auto name = v.maybe_get<String>(1);
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (!*name)
            return std::nullopt;
        auto value = v.get<LuaValue>(2);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (std::holds_alternative<LuaInt>(*value)) {
            auto integer = std::get<LuaInt>(*value);
            if (std::in_range<std::uint8_t>(integer))
                return InventorySlot(
                    BagSlot{std::move(**name), static_cast<std::uint8_t>(integer)});
        } else if (std::holds_alternative<LuaFloat>(*value)) {
            if (auto index = inventory_index(std::get<LuaFloat>(*value)))
                return InventorySlot(BagSlot{std::move(**name), *index});
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::expected<void, StarException> LuaConverter<CollisionKind>::from(LuaStack stack,
                                                                     CollisionKind k) {
    auto name = Star::enum_name<CollisionKindNames>(k);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return stack.push(*name);
}

std::expected<std::optional<CollisionKind>, StarException>
LuaConverter<CollisionKind>::to(LuaStackValue v) {
    if (v.is<LuaString>()) {
        auto name = v.to_string();
        return maybe_enum_value<CollisionKindNames>(name);
    }
    return std::nullopt;
}

std::expected<void, StarException> LuaConverter<CollisionSet>::from(LuaStack stack,
                                                                    CollisionSet const& s) {
    auto created = stack.create_table(static_cast<int>(CollisionKindNames.size()), 0);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = std::move(*created);
    int i = 1;
    for (auto const& value : CollisionKindNames) {
        if (s.contains(value.first)) {
            auto result = table.set(i++, value.second);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    return {};
}

std::expected<std::optional<CollisionSet>, StarException>
LuaConverter<CollisionSet>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    CollisionSet result;
    bool compatible = true;
    auto iterated = table.iterate(
        [&](LuaStackValue, LuaStackValue value) -> std::expected<bool, StarException> {
            auto kind = value.maybe_to<CollisionKind>();
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            if (!*kind) {
                compatible = false;
                return false;
            }
            result.insert(**kind);
            return true;
        });
    if (!iterated)
        return std::unexpected(std::move(iterated.error()));
    if (!compatible)
        return std::nullopt;
    return result;
}

std::expected<void, StarException>
LuaConverter<PlatformerAStar::Path>::from(LuaStack stack, PlatformerAStar::Path const& path) {
    auto convert_node = [&stack](PlatformerAStar::Node const& node) {
        return makeTable(stack, "position", node.position, "velocity", node.velocity);
    };
    if (path.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return std::unexpected(LuaException("Too many entries for a Lua path table"));
    auto created = stack.create_table(static_cast<int>(path.size()), 0);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto path_table = std::move(*created);
    LuaInt index = 0;
    for (auto const& edge : path) {
        auto action = PlatformerAStar::action_name(edge.action);
        if (!action)
            return std::unexpected(std::move(action.error()));
        auto source = convert_node(edge.source);
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto source_table = stack.value(-1);
        auto target = convert_node(edge.target);
        if (!target)
            return std::unexpected(std::move(target.error()));
        auto target_table = stack.value(-1);
        auto converted =
            makeTable(stack, "cost", edge.cost, "action", *action, "jumpVelocity",
                      edge.jump_velocity, "source", source_table, "target", target_table);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        auto inserted = path_table.raw_set(++index, stack.value(-1));
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        stack.pop(3);
    }
    return {};
}

struct LuaPathFinder {
    std::shared_ptr<PlatformerAStar::PathFinder> finder;
    std::stop_token lifetime;
};

template <>
struct LuaUserDataMethods<LuaPathFinder> {
    static std::expected<LuaMethods<LuaPathFinder>, StarException> make() {
        LuaMethods<LuaPathFinder> methods;
        if (auto registered =
                methods.register_method("explore",
                                        [](LuaPathFinder const& value,
                                           std::optional<unsigned> limit)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            if (value.lifetime.stop_requested())
                                                return std::unexpected(LuaException(
                                                    "Lua pathfinder scope is retired"));
                                            return value.finder->explore(limit);
                                        });
            !registered)
            return std::unexpected(std::move(registered.error()));
        // The method wrapper keeps the userdata rooted while serializing the terminal result.
        if (auto registered =
                methods.register_method("result",
                                        [](LuaPathFinder const& value) -> decltype(auto) {
                                            return value.finder->result();
                                        });
            !registered)
            return std::unexpected(std::move(registered.error()));
        return methods;
    }
};

std::expected<void, StarException> LuaConverter<std::shared_ptr<PlatformerAStar::PathFinder>>::from(
    LuaStack stack, std::shared_ptr<PlatformerAStar::PathFinder> finder) {
    return stack.push_userdata(
        LuaPathFinder{.finder = std::move(finder), .lifetime = stack.engine().promise_lifetime()});
}

std::expected<std::optional<std::shared_ptr<PlatformerAStar::PathFinder>>, StarException>
LuaConverter<std::shared_ptr<PlatformerAStar::PathFinder>>::to(LuaStackValue value) {
    auto finder = LuaUserDataConverter<LuaPathFinder>::to(value);
    if (!finder)
        return std::unexpected(std::move(finder.error()));
    if (!*finder)
        return std::nullopt;
    if ((*finder)->lifetime.stop_requested())
        return std::unexpected(LuaException("Lua pathfinder scope is retired"));
    return (*finder)->finder;
}

std::expected<std::optional<PlatformerAStar::Parameters>, StarException>
LuaConverter<PlatformerAStar::Parameters>::to(LuaStackValue v) {
    PlatformerAStar::Parameters p;
    if (v.is<LuaNilType>())
        return p;
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    std::optional<bool> return_best, must_end_on_ground, enable_walk_speed_jumps,
        enable_vertical_jump_air_control;
    auto read = readFields(table, "maxDistance", p.max_distance, "returnBest", return_best,
                           "mustEndOnGround", must_end_on_ground, "enableWalkSpeedJumps",
                           enable_walk_speed_jumps, "enableVerticalJumpAirControl",
                           enable_vertical_jump_air_control, "swimCost", p.swim_cost, "jumpCost",
                           p.jump_cost, "liquidJumpCost", p.liquid_jump_cost, "dropCost",
                           p.drop_cost, "boundBox", p.bound_box, "standingBoundBox",
                           p.standing_bound_box, "droppingBoundBox", p.dropping_bound_box,
                           "smallJumpMultiplier", p.small_jump_multiplier, "jumpDropXMultiplier",
                           p.jump_drop_x_multiplier, "maxFScore", p.max_f_score, "maxNodesToSearch",
                           p.max_nodes_to_search, "maxLandingVelocity", p.max_landing_velocity);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    p.return_best = return_best.value_or(p.return_best);
    p.must_end_on_ground = must_end_on_ground.value_or(p.must_end_on_ground);
    p.enable_walk_speed_jumps = enable_walk_speed_jumps.value_or(p.enable_walk_speed_jumps);
    p.enable_vertical_jump_air_control =
        enable_vertical_jump_air_control.value_or(p.enable_vertical_jump_air_control);
    return p;
}

std::expected<void, StarException> LuaConverter<ActorJumpProfile>::from(LuaStack stack,
                                                                        ActorJumpProfile const& v) {
    return makeTable(stack, "jumpSpeed", v.jump_speed, "jumpControlForce", v.jump_control_force,
                     "jumpInitialPercentage", v.jump_initial_percentage, "jumpHoldTime",
                     v.jump_hold_time, "jumpTotalHoldTime", v.jump_total_hold_time, "multiJump",
                     v.multi_jump, "reJumpDelay", v.re_jump_delay, "autoJump", v.auto_jump,
                     "collisionCancelled", v.collision_cancelled);
}

std::expected<std::optional<ActorJumpProfile>, StarException>
LuaConverter<ActorJumpProfile>::to(LuaStackValue v) {
    if (v.is<LuaNilType>())
        return ActorJumpProfile();
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    ActorJumpProfile result;
    auto read = readFields(table, "jumpSpeed", result.jump_speed, "jumpControlForce",
                           result.jump_control_force, "jumpInitialPercentage",
                           result.jump_initial_percentage, "jumpHoldTime", result.jump_hold_time,
                           "jumpTotalHoldTime", result.jump_total_hold_time, "multiJump",
                           result.multi_jump, "reJumpDelay", result.re_jump_delay, "autoJump",
                           result.auto_jump, "collisionCancelled", result.collision_cancelled);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    return result;
}

std::expected<void, StarException>
LuaConverter<ActorMovementParameters>::from(LuaStack stack, ActorMovementParameters const& v) {
    return makeTable(stack, "mass", v.mass, "gravityMultiplier", v.gravity_multiplier,
                     "liquidBuoyancy", v.liquid_buoyancy, "airBuoyancy", v.air_buoyancy,
                     "bounceFactor", v.bounce_factor, "stopOnFirstBounce", v.stop_on_first_bounce,
                     "enableSurfaceSlopeCorrection", v.enable_surface_slope_correction,
                     "slopeSlidingFactor", v.slope_sliding_factor, "maxMovementPerStep",
                     v.max_movement_per_step, "maximumCorrection", v.maximum_correction,
                     "speedLimit", v.speed_limit, "standingPoly", v.standing_poly, "crouchingPoly",
                     v.crouching_poly, "stickyCollision", v.sticky_collision, "stickyForce",
                     v.sticky_force, "walkSpeed", v.walk_speed, "runSpeed", v.run_speed, "flySpeed",
                     v.fly_speed, "airFriction", v.air_friction, "liquidFriction",
                     v.liquid_friction, "minimumLiquidPercentage", v.minimum_liquid_percentage,
                     "liquidImpedance", v.liquid_impedance, "normalGroundFriction",
                     v.normal_ground_friction, "ambulatingGroundFriction",
                     v.ambulating_ground_friction, "groundForce", v.ground_force, "airForce",
                     v.air_force, "liquidForce", v.liquid_force, "airJumpProfile",
                     v.air_jump_profile, "liquidJumpProfile", v.liquid_jump_profile,
                     "fallStatusSpeedMin", v.fall_status_speed_min, "fallThroughSustainFrames",
                     v.fall_through_sustain_frames, "maximumPlatformCorrection",
                     v.maximum_platform_correction, "maximumPlatformCorrectionVelocityFactor",
                     v.maximum_platform_correction_velocity_factor, "physicsEffectCategories",
                     v.physics_effect_categories, "groundMovementMinimumSustain",
                     v.ground_movement_minimum_sustain, "groundMovementMaximumSustain",
                     v.ground_movement_maximum_sustain, "groundMovementCheckDistance",
                     v.ground_movement_check_distance, "collisionEnabled", v.collision_enabled,
                     "frictionEnabled", v.friction_enabled, "gravityEnabled", v.gravity_enabled,
                     "pathExploreRate", v.path_explore_rate);
}

std::expected<std::optional<ActorMovementParameters>, StarException>
LuaConverter<ActorMovementParameters>::to(LuaStackValue v) {
    if (v.is<LuaNilType>())
        return ActorMovementParameters();
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    ActorMovementParameters result;
    std::optional<PolyF> standingFallback, crouchingFallback;
    auto read =
        readFields(table, "mass", result.mass, "gravityMultiplier", result.gravity_multiplier,
                   "liquidBuoyancy", result.liquid_buoyancy, "airBuoyancy", result.air_buoyancy,
                   "bounceFactor", result.bounce_factor, "stopOnFirstBounce",
                   result.stop_on_first_bounce, "enableSurfaceSlopeCorrection",
                   result.enable_surface_slope_correction, "slopeSlidingFactor",
                   result.slope_sliding_factor, "maxMovementPerStep", result.max_movement_per_step,
                   "maximumCorrection", result.maximum_correction, "speedLimit", result.speed_limit,
                   "standingPoly", result.standing_poly, "collisionPoly", standingFallback,
                   "crouchingPoly", result.crouching_poly, "collisionPoly", crouchingFallback,
                   "stickyCollision", result.sticky_collision, "stickyForce", result.sticky_force,
                   "walkSpeed", result.walk_speed, "runSpeed", result.run_speed, "flySpeed",
                   result.fly_speed, "airFriction", result.air_friction, "liquidFriction",
                   result.liquid_friction, "minimumLiquidPercentage",
                   result.minimum_liquid_percentage, "liquidImpedance", result.liquid_impedance,
                   "normalGroundFriction", result.normal_ground_friction,
                   "ambulatingGroundFriction", result.ambulating_ground_friction, "groundForce",
                   result.ground_force, "airForce", result.air_force, "liquidForce",
                   result.liquid_force, "airJumpProfile", result.air_jump_profile,
                   "liquidJumpProfile", result.liquid_jump_profile, "fallStatusSpeedMin",
                   result.fall_status_speed_min, "fallThroughSustainFrames",
                   result.fall_through_sustain_frames, "maximumPlatformCorrection",
                   result.maximum_platform_correction, "maximumPlatformCorrectionVelocityFactor",
                   result.maximum_platform_correction_velocity_factor, "physicsEffectCategories",
                   result.physics_effect_categories, "groundMovementMinimumSustain",
                   result.ground_movement_minimum_sustain, "groundMovementMaximumSustain",
                   result.ground_movement_maximum_sustain, "groundMovementCheckDistance",
                   result.ground_movement_check_distance, "collisionEnabled",
                   result.collision_enabled, "frictionEnabled", result.friction_enabled,
                   "gravityEnabled", result.gravity_enabled, "pathExploreRate",
                   result.path_explore_rate);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    if (!result.standing_poly)
        result.standing_poly = std::move(standingFallback);
    if (!result.crouching_poly)
        result.crouching_poly = std::move(crouchingFallback);
    return result;
}

std::expected<void, StarException>
LuaConverter<ActorMovementModifiers>::from(LuaStack stack, ActorMovementModifiers const& v) {
    return makeTable(stack, "groundMovementModifier", v.ground_movement_modifier,
                     "liquidMovementModifier", v.liquid_movement_modifier, "speedModifier",
                     v.speed_modifier, "airJumpModifier", v.air_jump_modifier, "liquidJumpModifier",
                     v.liquid_jump_modifier, "runningSuppressed", v.running_suppressed,
                     "jumpingSuppressed", v.jumping_suppressed, "facingSuppressed",
                     v.facing_suppressed, "movementSuppressed", v.movement_suppressed);
}

std::expected<std::optional<ActorMovementModifiers>, StarException>
LuaConverter<ActorMovementModifiers>::to(LuaStackValue v) {
    if (v.is<LuaNilType>())
        return ActorMovementModifiers();
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    std::optional<float> ground, liquid, speed, airJump, liquidJump;
    std::optional<bool> running, jumping, facing, movement;
    auto read =
        readFields(table, "groundMovementModifier", ground, "liquidMovementModifier", liquid,
                   "speedModifier", speed, "airJumpModifier", airJump, "liquidJumpModifier",
                   liquidJump, "runningSuppressed", running, "jumpingSuppressed", jumping,
                   "facingSuppressed", facing, "movementSuppressed", movement);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    ActorMovementModifiers result;
    result.ground_movement_modifier = ground.value_or(1.0f);
    result.liquid_movement_modifier = liquid.value_or(1.0f);
    result.speed_modifier = speed.value_or(1.0f);
    result.air_jump_modifier = airJump.value_or(1.0f);
    result.liquid_jump_modifier = liquidJump.value_or(1.0f);
    result.running_suppressed = running.value_or(false);
    result.jumping_suppressed = jumping.value_or(false);
    result.facing_suppressed = facing.value_or(false);
    result.movement_suppressed = movement.value_or(false);
    return result;
}

std::expected<void, StarException> LuaConverter<StatModifier>::from(LuaStack stack,
                                                                    StatModifier const& v) {
    auto json = json_from_stat_modifier(v);
    if (!json)
        return std::unexpected(std::move(json.error()));
    return stack.push(std::move(*json));
}

std::expected<std::optional<StatModifier>, StarException>
LuaConverter<StatModifier>::to(LuaStackValue v) {
    auto json = v.maybe_to<Json>();
    if (!json)
        return std::unexpected(std::move(json.error()));
    if (!*json)
        return std::nullopt;
    auto modifier = json_to_stat_modifier(**json);
    if (!modifier) {
        if (modifier.error().is<JsonException>())
            return std::nullopt;
        return std::unexpected(std::move(modifier.error()));
    }
    return std::move(*modifier);
}

std::expected<void, StarException>
LuaConverter<EphemeralStatusEffect>::from(LuaStack stack, EphemeralStatusEffect const& v) {
    return makeTable(stack, "effect", v.unique_effect, "duration", v.duration);
}

std::expected<std::optional<EphemeralStatusEffect>, StarException>
LuaConverter<EphemeralStatusEffect>::to(LuaStackValue v) {
    if (v.is<LuaString>())
        return EphemeralStatusEffect{.unique_effect = UniqueStatusEffect(v.to_string()),
                                     .duration = {}};
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    auto effect = maybeField<String>(table, "effect");
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    auto duration = maybeField<std::optional<float>>(table, "duration");
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    // Only Lua nil permits the legacy spelling; an empty outer optional is a type mismatch.
    if (*duration && !**duration) {
        duration = maybeField<std::optional<float>>(table, "duratino");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
    }
    if (*effect && *duration)
        return EphemeralStatusEffect{.unique_effect = std::move(**effect), .duration = **duration};
    return std::nullopt;
}

std::expected<void, StarException> LuaConverter<DamageRequest>::from(LuaStack stack,
                                                                     DamageRequest const& v) {
    auto hit_type = enum_name<HitTypeNames>(v.hit_type);
    if (!hit_type)
        return std::unexpected(std::move(hit_type.error()));
    auto damage_type = enum_name<DamageTypeNames>(v.damage_type);
    if (!damage_type)
        return std::unexpected(std::move(damage_type.error()));
    return makeTable(stack, "hitType", *hit_type, "damageType", *damage_type, "damage", v.damage,
                     "knockbackMomentum", v.knockback_momentum, "sourceEntityId",
                     v.source_entity_id, "damageSourceKind", v.damage_source_kind, "statusEffects",
                     v.status_effects);
}

std::expected<std::optional<DamageRequest>, StarException>
LuaConverter<DamageRequest>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    DamageRequest result;
    std::optional<String> hit_type, damage_type, damage_source_kind;
    std::optional<Vec2F> knockback;
    std::optional<EntityId> source;
    std::optional<List<EphemeralStatusEffect>> effects;
    auto read = readFields(table, "hitType", hit_type, "damageType", damage_type, "damage",
                           result.damage, "knockbackMomentum", knockback, "sourceEntityId", source,
                           "damageSourceKind", damage_source_kind, "statusEffects", effects);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    if (hit_type) {
        auto converted = maybe_enum_value<HitTypeNames>(*hit_type);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!*converted)
            return std::nullopt;
        result.hit_type = **converted;
    }
    if (damage_type) {
        auto converted = maybe_enum_value<DamageTypeNames>(*damage_type);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!*converted)
            return std::nullopt;
        result.damage_type = **converted;
    }
    if (knockback)
        result.knockback_momentum = *knockback;
    if (source)
        result.source_entity_id = *source;
    if (damage_source_kind)
        result.damage_source_kind = std::move(*damage_source_kind);
    if (effects)
        result.status_effects = std::move(*effects);
    return result;
}

std::expected<void, StarException>
LuaConverter<DamageNotification>::from(LuaStack stack, DamageNotification const& v) {
    auto hit_type = enum_name<HitTypeNames>(v.hit_type);
    if (!hit_type)
        return std::unexpected(std::move(hit_type.error()));
    return makeTable(stack, "sourceEntityId", v.source_entity_id, "targetEntityId",
                     v.target_entity_id, "position", v.position, "damageDealt", v.damage_dealt,
                     "healthLost", v.health_lost, "hitType", *hit_type, "damageSourceKind",
                     v.damage_source_kind, "targetMaterialKind", v.target_material_kind);
}

std::expected<std::optional<DamageNotification>, StarException>
LuaConverter<DamageNotification>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    DamageNotification result;
    String hit_type;
    auto read = readFields(table, "sourceEntityId", result.source_entity_id, "targetEntityId",
                           result.target_entity_id, "position", result.position, "damageDealt",
                           result.damage_dealt, "healthLost", result.health_lost, "hitType",
                           hit_type, "damageSourceKind", result.damage_source_kind,
                           "targetMaterialKind", result.target_material_kind);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    auto converted = maybe_enum_value<HitTypeNames>(hit_type);
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return std::nullopt;
    result.hit_type = **converted;
    return result;
}

std::expected<void, StarException> LuaConverter<LiquidLevel>::from(LuaStack stack,
                                                                   LiquidLevel const& v) {
    return makeTable(stack, 1, v.liquid, 2, v.level);
}

std::expected<std::optional<LiquidLevel>, StarException>
LuaConverter<LiquidLevel>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    LiquidId liquid;
    std::uint8_t level;
    auto read = readFields(table, 1, liquid, 2, level);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    return LiquidLevel(liquid, level);
}

std::expected<void, StarException> LuaConverter<Drawable>::from(LuaStack stack, Drawable const& v) {
    auto created =
        stack.create_table(0, std::holds_alternative<Drawable::PolyPart>(v.part) ? 4 : 5);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = std::move(*created);
    if (std::holds_alternative<Drawable::LinePart>(v.part)) {
        auto const& line = std::get<Drawable::LinePart>(v.part);
        auto result = setFields(table, "line", line.line, "width", line.width);
        if (!result)
            return std::unexpected(std::move(result.error()));
    } else if (std::holds_alternative<Drawable::PolyPart>(v.part)) {
        auto const& poly = std::get<Drawable::PolyPart>(v.part);
        auto result = table.set("poly", poly.poly);
        if (!result)
            return std::unexpected(std::move(result.error()));
    } else if (std::holds_alternative<Drawable::ImagePart>(v.part)) {
        auto const& image = std::get<Drawable::ImagePart>(v.part);
        auto result = setFields(table, "image", AssetPath::join(image.image), "transformation",
                                image.transformation);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto result =
        setFields(table, "position", v.position, "color", v.color, "fullbright", v.fullbright);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}

std::expected<std::optional<Drawable>, StarException> LuaConverter<Drawable>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    std::optional<Mat3F> transformation;
    auto readTransformation = readFields(table, "transformation", transformation);
    if (!readTransformation)
        return std::unexpected(std::move(readTransformation.error()));
    if (!*readTransformation)
        return std::nullopt;
    std::optional<Color> color;
    std::optional<Line2F> line;
    auto read = readFields(table, "color", color, "line", line);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    Drawable drawable;
    if (line) {
        float width;
        auto readWidth = readFields(table, "width", width);
        if (!readWidth)
            return std::unexpected(std::move(readWidth.error()));
        if (!*readWidth)
            return std::nullopt;
        drawable =
            Drawable::make_line(std::move(*line), width, color.value_or(Color::PALETTE_WHITE));
    } else {
        std::optional<PolyF> poly;
        auto readPoly = readFields(table, "poly", poly);
        if (!readPoly)
            return std::unexpected(std::move(readPoly.error()));
        if (!*readPoly)
            return std::nullopt;
        if (poly) {
            drawable = Drawable::make_poly(std::move(*poly), color.value_or(Color::PALETTE_WHITE));
        } else {
            std::optional<String> image;
            auto readImage = readFields(table, "image", image);
            if (!readImage)
                return std::unexpected(std::move(readImage.error()));
            if (!*readImage || !image)
                return std::nullopt;
            std::optional<bool> centered;
            auto readCentered = readFields(table, "centered", centered);
            if (!readCentered)
                return std::unexpected(std::move(readCentered.error()));
            if (!*readCentered)
                return std::nullopt;
            auto root = lua_execution_root(v.stack().engine());
            if (!root)
                return std::unexpected(std::move(root.error()));
            auto metadata = root->get().image_metadata_database();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto converted = Drawable::make_image(**metadata, std::move(*image), 1.0f,
                                                  !transformation && centered.value_or(true),
                                                  Vec2F(), color.value_or(Color::PALETTE_WHITE));
            if (!converted)
                return std::unexpected(std::move(converted.error()));
            drawable = std::move(*converted);
        }
    }
    if (transformation) {
        // Serialized image matrices already include centering.
        if (auto image = std::get_if<Drawable::ImagePart>(&drawable.part))
            image->transformation = *transformation;
        else
            drawable.transform(*transformation);
    }
    std::optional<float> rotation;
    auto readRotation = readFields(table, "rotation", rotation);
    if (!readRotation)
        return std::unexpected(std::move(readRotation.error()));
    if (!*readRotation)
        return std::nullopt;
    if (rotation)
        drawable.rotate(*rotation);
    bool mirrored;
    auto readMirrored = readFields(table, "mirrored", mirrored);
    if (!readMirrored)
        return std::unexpected(std::move(readMirrored.error()));
    if (!*readMirrored)
        return std::nullopt;
    if (mirrored)
        drawable.scale(Vec2F(-1, 1));
    std::optional<float> scale;
    auto readScale = readFields(table, "scale", scale);
    if (!readScale)
        return std::unexpected(std::move(readScale.error()));
    if (!*readScale)
        return std::nullopt;
    if (scale)
        drawable.scale(*scale);
    std::optional<Vec2F> position;
    auto readPosition = readFields(table, "position", position);
    if (!readPosition)
        return std::unexpected(std::move(readPosition.error()));
    if (!*readPosition)
        return std::nullopt;
    if (position)
        drawable.translate(*position);
    auto readFullbright = readFields(table, "fullbright", drawable.fullbright);
    if (!readFullbright)
        return std::unexpected(std::move(readFullbright.error()));
    if (!*readFullbright)
        return std::nullopt;
    return drawable;
}

std::expected<void, StarException> LuaConverter<Collection>::from(LuaStack stack,
                                                                  Collection const& c) {
    auto type = Star::enum_name<collection_type_names>(c.type);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return makeTable(stack, "name", c.name, "type", *type, "title", c.title);
}

std::expected<std::optional<Collection>, StarException>
LuaConverter<Collection>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    String name, type, title;
    auto read = readFields(table, "name", name, "type", type, "title", title);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    auto converted = maybe_enum_value<collection_type_names>(type);
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return std::nullopt;
    return Collection{std::move(name), std::move(title), **converted};
}

std::expected<void, StarException> LuaConverter<Collectable>::from(LuaStack stack,
                                                                   Collectable const& c) {
    return makeTable(stack, "name", c.name, "order", c.order, "title", c.title, "description",
                     c.description, "icon", c.icon);
}

std::expected<std::optional<Collectable>, StarException>
LuaConverter<Collectable>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    auto name = maybeField<String>(table, "name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (!*name)
        return std::nullopt;
    auto order = maybeField<int>(table, "order");
    if (!order)
        return std::unexpected(std::move(order.error()));
    auto title = maybeField<String>(table, "title");
    if (!title)
        return std::unexpected(std::move(title.error()));
    auto description = maybeField<String>(table, "description");
    if (!description)
        return std::unexpected(std::move(description.error()));
    auto icon = maybeField<String>(table, "icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    return Collectable{std::move(**name), order->value_or(0), std::move(*title).value_or(""),
                       std::move(*description).value_or(""), std::move(*icon).value_or("")};
}

std::expected<void, StarException>
LuaConverter<PhysicsMovingCollision>::from(LuaStack stack, PhysicsMovingCollision const& v) {
    auto created = stack.create_table(0, 4);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = *created;
    auto categoryTable = makeTable(stack,
                                   v.categoryFilter.type == PhysicsCategoryFilter::Type::Whitelist
                                       ? "categoryWhitelist"
                                       : "categoryBlacklist",
                                   v.categoryFilter.categories);
    if (!categoryTable)
        return std::unexpected(std::move(categoryTable.error()));
    auto result = setFields(table, "position", v.position, "collision", v.collision,
                            "collisionKind", v.collisionKind, "categoryFilter", stack.value(-1));
    if (!result)
        return std::unexpected(std::move(result.error()));
    stack.pop();
    return {};
}

std::expected<LuaMethods<std::weak_ptr<BehaviorState>>, StarException>
LuaUserDataMethods<std::weak_ptr<BehaviorState>>::make() {
    LuaMethods<std::weak_ptr<BehaviorState>> methods;
    auto run = methods.register_method_with_signature<
        NodeStatus, std::weak_ptr<BehaviorState> const&,
        float>("run",
               [](std::weak_ptr<BehaviorState> const& behavior,
                  float dt) -> std::expected<NodeStatus, StarException> {
                   auto state = behavior.lock();
                   if (!state)
                       return std::unexpected(StarException("Use of expired blackboard"));
                   return state->run(dt);
               });
    if (!run)
        return std::unexpected(std::move(run.error()));
    auto clear = methods.register_method_with_signature<
        void, std::weak_ptr<BehaviorState> const&>("clear",
                                                   [](std::weak_ptr<BehaviorState> const& behavior)
                                                       -> std::expected<void, StarException> {
                                                       auto state = behavior.lock();
                                                       if (!state)
                                                           return std::unexpected(StarException(
                                                               "Use of expired blackboard"));
                                                       state->clear();
                                                       return {};
                                                   });
    if (!clear)
        return std::unexpected(std::move(clear.error()));
    auto blackboard = methods.register_method_with_signature<
        std::weak_ptr<Blackboard>,
        std::weak_ptr<BehaviorState> const&>("blackboard",
                                             [](std::weak_ptr<BehaviorState> const& behavior)
                                                 -> std::expected<std::weak_ptr<Blackboard>,
                                                                  StarException> {
                                                 auto state = behavior.lock();
                                                 if (!state)
                                                     return std::unexpected(StarException(
                                                         "Use of expired blackboard"));
                                                 return state->blackboard();
                                             });
    if (!blackboard)
        return std::unexpected(std::move(blackboard.error()));
    return methods;
}

std::expected<void, StarException> LuaConverter<NodeStatus>::from(LuaStack stack,
                                                                  NodeStatus const& status) {
    if (status == NodeStatus::Success)
        return stack.push(true);
    else if (status == NodeStatus::Failure)
        return stack.push(false);
    return stack.push(LUA_NIL);
}

std::expected<NodeStatus, StarException> LuaConverter<NodeStatus>::to(LuaStackValue v) {
    if (v.is<LuaBoolean>())
        return v.as<LuaBoolean>() ? NodeStatus::Success : NodeStatus::Failure;
    return NodeStatus::Running;
}

std::expected<LuaMethods<std::weak_ptr<Blackboard>>, StarException>
LuaUserDataMethods<std::weak_ptr<Blackboard>>::make() {
    LuaMethods<std::weak_ptr<Blackboard>> methods;
    auto get = [](std::weak_ptr<Blackboard> const& board, NodeParameterType type,
                  String const& key) -> std::expected<LuaValue, StarException> {
        auto locked = board.lock();
        if (!locked)
            return std::unexpected(StarException("Use of expired blackboard"));
        return locked->get(type, key);
    };
    auto set = [](std::weak_ptr<Blackboard> const& board, NodeParameterType type, String const& key,
                  LuaValue const& value) -> std::expected<void, StarException> {
        auto locked = board.lock();
        if (!locked)
            return std::unexpected(StarException("Use of expired blackboard"));
        return locked->set(type, key, value);
    };
    auto get_method = methods.register_method_with_signature<
        LuaValue, std::weak_ptr<Blackboard> const&, String,
        String>("get",
                [get](std::weak_ptr<Blackboard> const& board, String const& type,
                      String const& key) -> std::expected<LuaValue, StarException> {
                    auto converted = Star::enum_value<node_parameter_type_names>(type);
                    if (!converted)
                        return std::unexpected(std::move(converted.error()));
                    return get(board, *converted, key);
                });
    if (!get_method)
        return std::unexpected(std::move(get_method.error()));
    auto set_method = methods.register_method_with_signature<
        void, std::weak_ptr<Blackboard> const&, String, String,
        LuaValue>("set",
                  [set](std::weak_ptr<Blackboard> const& board, String const& type,
                        String const& key,
                        LuaValue const& value) -> std::expected<void, StarException> {
                      auto converted = Star::enum_value<node_parameter_type_names>(type);
                      if (!converted)
                          return std::unexpected(std::move(converted.error()));
                      return set(board, *converted, key, value);
                  });
    if (!set_method)
        return std::unexpected(std::move(set_method.error()));
    static constexpr std::array<std::tuple<std::string_view, std::string_view, NodeParameterType>,
                                8>
        typed_methods{{{"getEntity", "setEntity", NodeParameterType::Entity},
                       {"getPosition", "setPosition", NodeParameterType::Position},
                       {"getVec2", "setVec2", NodeParameterType::Vec2},
                       {"getNumber", "setNumber", NodeParameterType::Number},
                       {"getBool", "setBool", NodeParameterType::Bool},
                       {"getList", "setList", NodeParameterType::List},
                       {"getTable", "setTable", NodeParameterType::Table},
                       {"getString", "setString", NodeParameterType::String}}};
    for (auto const& [get_name, set_name, type] : typed_methods) {
        auto getter = methods.register_method_with_signature<
            LuaValue, std::weak_ptr<Blackboard> const&,
            String>(get_name, [get, type](std::weak_ptr<Blackboard> const& board,
                                          String const& key) { return get(board, type, key); });
        if (!getter)
            return std::unexpected(std::move(getter.error()));
        auto setter = methods.register_method_with_signature<
            void, std::weak_ptr<Blackboard> const&, String,
            LuaValue>(set_name,
                      [set, type](std::weak_ptr<Blackboard> const& board, String const& key,
                                  LuaValue const& value) { return set(board, type, key, value); });
        if (!setter)
            return std::unexpected(std::move(setter.error()));
    }
    return methods;
}

std::expected<LuaMethods<std::shared_ptr<AudioInstance>>, StarException>
LuaUserDataMethods<std::shared_ptr<AudioInstance>>::make() {
    LuaMethods<std::shared_ptr<AudioInstance>> methods;
    auto position =
        methods.register_method("position", [](std::shared_ptr<AudioInstance> const& audio) {
            return audio->position();
        });
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto set_position =
        methods.register_method("setPosition", [](std::shared_ptr<AudioInstance> const& audio,
                                                  std::optional<Vec2F> const& pos) {
            return audio->set_position(pos);
        });
    if (!set_position)
        return std::unexpected(std::move(set_position.error()));
    auto translate =
        methods.register_method("translate",
                                [](std::shared_ptr<AudioInstance> const& audio,
                                   Vec2F const& distance) { return audio->translate(distance); });
    if (!translate)
        return std::unexpected(std::move(translate.error()));
    auto range_multiplier =
        methods.register_method("rangeMultiplier", [](std::shared_ptr<AudioInstance> const& audio) {
            return audio->range_multiplier();
        });
    if (!range_multiplier)
        return std::unexpected(std::move(range_multiplier.error()));
    auto set_range_multiplier =
        methods.register_method("setRangeMultiplier",
                                [](std::shared_ptr<AudioInstance> const& audio,
                                   float const& value) {
                                    return audio->set_range_multiplier(value);
                                });
    if (!set_range_multiplier)
        return std::unexpected(std::move(set_range_multiplier.error()));
    auto set_volume =
        methods.register_method("setVolume",
                                [](std::shared_ptr<AudioInstance> const& audio, float const& value,
                                   std::optional<float> const& ramp_time) {
                                    return audio->set_volume(value, ramp_time.value_or(0.0f));
                                });
    if (!set_volume)
        return std::unexpected(std::move(set_volume.error()));
    auto set_pitch =
        methods.register_method("setPitchMultiplier",
                                [](std::shared_ptr<AudioInstance> const& audio, float const& value,
                                   std::optional<float> const& ramp_time) {
                                    return audio->set_pitch_multiplier(value,
                                                                       ramp_time.value_or(0.0f));
                                });
    if (!set_pitch)
        return std::unexpected(std::move(set_pitch.error()));
    auto loops = methods.register_method("loops", [](std::shared_ptr<AudioInstance> const& audio) {
        return audio->loops();
    });
    if (!loops)
        return std::unexpected(std::move(loops.error()));
    auto set_loops =
        methods.register_method("setLoops",
                                [](std::shared_ptr<AudioInstance> const& audio, int const& value) {
                                    return audio->set_loops(value);
                                });
    if (!set_loops)
        return std::unexpected(std::move(set_loops.error()));
    auto current_time =
        methods.register_method("currentTime", [](std::shared_ptr<AudioInstance> const& audio) {
            return audio->current_time();
        });
    if (!current_time)
        return std::unexpected(std::move(current_time.error()));
    auto total_time =
        methods.register_method("totalTime", [](std::shared_ptr<AudioInstance> const& audio) {
            return audio->total_time();
        });
    if (!total_time)
        return std::unexpected(std::move(total_time.error()));
    auto seek_time =
        methods.register_method("seekTime",
                                [](std::shared_ptr<AudioInstance> const& audio,
                                   double const& time) { return audio->seek_time(time); });
    if (!seek_time)
        return std::unexpected(std::move(seek_time.error()));
    auto mixer_group =
        methods.register_method("mixerGroup",
                                [](std::shared_ptr<AudioInstance> const& audio)
                                    -> std::expected<String, StarException> {
                                    return enum_name<MIXER_GROUP_NAMES>(audio->mixer_group())
                                        .transform(
                                            [](std::string_view name) { return String(name); });
                                });
    if (!mixer_group)
        return std::unexpected(std::move(mixer_group.error()));
    auto set_mixer_group =
        methods.register_method("setMixerGroup",
                                [](std::shared_ptr<AudioInstance> const& audio,
                                   String const& group) -> std::expected<void, StarException> {
                                    auto converted = enum_value<MIXER_GROUP_NAMES>(group);
                                    if (!converted)
                                        return std::unexpected(std::move(converted.error()));
                                    audio->set_mixer_group(*converted);
                                    return {};
                                });
    if (!set_mixer_group)
        return std::unexpected(std::move(set_mixer_group.error()));
    auto set_clock_start =
        methods.register_method("setClockStart", [](std::shared_ptr<AudioInstance> const& audio,
                                                    std::optional<std::int64_t> const& time) {
            return audio->set_clock_start(time);
        });
    if (!set_clock_start)
        return std::unexpected(std::move(set_clock_start.error()));
    auto set_clock_stop =
        methods.register_method("setClockStop",
                                [](std::shared_ptr<AudioInstance> const& audio,
                                   std::optional<std::int64_t> const& time,
                                   std::optional<std::int64_t> const& fade_out_time) {
                                    return audio->set_clock_stop(time, fade_out_time.value_or(0));
                                });
    if (!set_clock_stop)
        return std::unexpected(std::move(set_clock_stop.error()));
    auto stop = methods.register_method("stop", [](std::shared_ptr<AudioInstance> const& audio,
                                                   std::optional<float> const& ramp_time) {
        return audio->stop(ramp_time.value_or(0.0f));
    });
    if (!stop)
        return std::unexpected(std::move(stop.error()));
    auto finished =
        methods.register_method("finished", [](std::shared_ptr<AudioInstance> const& audio) {
            return audio->finished();
        });
    if (!finished)
        return std::unexpected(std::move(finished.error()));
    return methods;
}
}  // namespace Star
