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
import star.content_runtime;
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

[[nodiscard]] std::expected<void, StarException> set_fields(LuaStackValue) {
    return {};
}

template <typename Key, typename Value, typename... Rest>
[[nodiscard]] std::expected<void, StarException> set_fields(LuaStackValue table, Key&& key,
                                                            Value&& value, Rest&&... rest) {
    if (auto result = table.set(std::forward<Key>(key), std::forward<Value>(value)); !result)
        return std::unexpected(std::move(result.error()));
    return set_fields(table, std::forward<Rest>(rest)...);
}

template <typename... Fields>
[[nodiscard]] std::expected<void, StarException> make_table(LuaStack stack, Fields&&... fields) {
    constexpr auto ARRAY_FIELDS = []<std::size_t... i>(std::index_sequence<i...>) {
        return (0 + ... +
                int(std::is_integral_v<
                    std::remove_cvref_t<std::tuple_element_t<2 * i, std::tuple<Fields...>>>>));
    }(std::make_index_sequence<sizeof...(Fields) / 2>{});
    auto created =
        stack.create_table(ARRAY_FIELDS, static_cast<int>(sizeof...(Fields) / 2) - ARRAY_FIELDS);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = std::move(*created);
    if (auto result = set_fields(table, std::forward<Fields>(fields)...); !result)
        return std::unexpected(std::move(result.error()));
    return {};
}

template <typename T, typename Key>
[[nodiscard]] std::expected<std::optional<T>, StarException> maybe_field(LuaStackValue table,
                                                                         Key&& key) {
    return table.maybe_get<T>(std::forward<Key>(key));
}

[[nodiscard]] std::expected<bool, StarException> read_fields(LuaStackValue) {
    return true;
}

// A failed probe is distinct from a failed table operation or converter.
template <typename Key, typename Value, typename... Rest>
[[nodiscard]] std::expected<bool, StarException> read_fields(LuaStackValue table, Key&& key,
                                                             Value& value, Rest&&... rest) {
    auto converted = maybe_field<Value>(table, std::forward<Key>(key));
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return false;
    value = std::move(**converted);
    return read_fields(table, std::forward<Rest>(rest)...);
}

}  // namespace

std::expected<void, StarException> LuaConverter<InventorySlot>::from(LuaStack stack,
                                                                     InventorySlot const& k) {
    if (std::holds_alternative<EquipmentSlot>(k)) {
        auto name = enum_name<EQUIPMENT_SLOT_NAMES>(std::get<EquipmentSlot>(k));
        if (!name)
            return std::unexpected(std::move(name.error()));
        return stack.push(*name);
    } else if (std::holds_alternative<BagSlot>(k)) {
        auto const& bag = std::get<BagSlot>(k);
        return make_table(stack, 1, bag.bagName, 2, bag.index);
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
        auto equipment = maybe_enum_value<EQUIPMENT_SLOT_NAMES>(string);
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
    auto name = Star::enum_name<COLLISION_KIND_NAMES>(k);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return stack.push(*name);
}

std::expected<std::optional<CollisionKind>, StarException>
LuaConverter<CollisionKind>::to(LuaStackValue v) {
    if (!v.is<LuaString>())
        return std::nullopt;
    return maybe_enum_value<COLLISION_KIND_NAMES>(v.string_view());
}

std::expected<void, StarException> LuaConverter<CollisionSet>::from(LuaStack stack,
                                                                    CollisionSet const& s) {
    auto created = stack.create_table(static_cast<int>(COLLISION_KIND_NAMES.size()), 0);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto table = std::move(*created);
    int i = 1;
    for (auto const& value : COLLISION_KIND_NAMES) {
        if (s.contains(value.first)) {
            if (auto result = table.set(i++, value.second); !result)
                return result;
        }
    }
    return {};
}

std::expected<std::optional<CollisionSet>, StarException>
LuaConverter<CollisionSet>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    CollisionSet result;
    bool compatible = true;
    if (auto iterated = v.iterate(
            [&](LuaStackValue, LuaStackValue value) -> std::expected<bool, StarException> {
                // iterate already validates both stack slots before invoking us.
                auto kind = LuaConverter<CollisionKind>::to(value);
                if (!kind)
                    return std::unexpected(std::move(kind.error()));
                if (!*kind) {
                    compatible = false;
                    return false;
                }
                result.insert(**kind);
                return true;
            });
        !iterated)
        return std::unexpected(std::move(iterated.error()));
    if (!compatible)
        return std::nullopt;
    return result;
}

std::expected<void, StarException>
LuaConverter<platformer_a_star::Path>::from(LuaStack stack, platformer_a_star::Path const& path) {
    auto convertNode = [&stack](platformer_a_star::Node const& node) {
        return make_table(stack, "position", node.position, "velocity", node.velocity);
    };
    if (path.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return std::unexpected(LuaException("Too many entries for a Lua path table"));
    auto created = stack.create_table(static_cast<int>(path.size()), 0);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto pathTable = std::move(*created);
    LuaInt index = 0;
    for (auto const& edge : path) {
        auto action = platformer_a_star::action_name(edge.action);
        if (!action)
            return std::unexpected(std::move(action.error()));
        auto source = convertNode(edge.source);
        if (!source)
            return source;
        auto sourceTable = stack.value(-1);
        auto target = convertNode(edge.target);
        if (!target)
            return target;
        auto targetTable = stack.value(-1);
        if (auto converted =
                make_table(stack, "cost", edge.cost, "action", *action, "jumpVelocity",
                           edge.jumpVelocity, "source", sourceTable, "target", targetTable);
            !converted)
            return converted;
        if (auto inserted = pathTable.raw_set(++index, stack.value(-1)); !inserted)
            return inserted;
        stack.pop(3);
    }
    return {};
}

struct LuaPathFinder {
    std::shared_ptr<platformer_a_star::PathFinder> finder;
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

std::expected<void, StarException>
LuaConverter<std::shared_ptr<platformer_a_star::PathFinder>>::from(
    LuaStack stack, std::shared_ptr<platformer_a_star::PathFinder> finder) {
    return stack.push_userdata(
        LuaPathFinder{.finder = std::move(finder), .lifetime = stack.engine().promise_lifetime()});
}

std::expected<std::optional<std::shared_ptr<platformer_a_star::PathFinder>>, StarException>
LuaConverter<std::shared_ptr<platformer_a_star::PathFinder>>::to(LuaStackValue value) {
    auto finder = LuaUserDataConverter<LuaPathFinder>::to(value);
    if (!finder)
        return std::unexpected(std::move(finder.error()));
    if (!*finder)
        return std::nullopt;
    if ((*finder)->lifetime.stop_requested())
        return std::unexpected(LuaException("Lua pathfinder scope is retired"));
    return (*finder)->finder;
}

std::expected<std::optional<platformer_a_star::Parameters>, StarException>
LuaConverter<platformer_a_star::Parameters>::to(LuaStackValue v) {
    platformer_a_star::Parameters p;
    if (v.is<LuaNilType>())
        return p;
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    std::optional<bool> returnBest, mustEndOnGround, enableWalkSpeedJumps,
        enableVerticalJumpAirControl;
    auto read = read_fields(table, "maxDistance", p.maxDistance, "returnBest", returnBest,
                            "mustEndOnGround", mustEndOnGround, "enableWalkSpeedJumps",
                            enableWalkSpeedJumps, "enableVerticalJumpAirControl",
                            enableVerticalJumpAirControl, "swimCost", p.swimCost, "jumpCost",
                            p.jumpCost, "liquidJumpCost", p.liquidJumpCost, "dropCost", p.dropCost,
                            "boundBox", p.boundBox, "standingBoundBox", p.standingBoundBox,
                            "droppingBoundBox", p.droppingBoundBox, "smallJumpMultiplier",
                            p.smallJumpMultiplier, "jumpDropXMultiplier", p.jumpDropXMultiplier,
                            "maxFScore", p.maxFScore, "maxNodesToSearch", p.maxNodesToSearch,
                            "maxLandingVelocity", p.maxLandingVelocity);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    p.returnBest = returnBest.value_or(p.returnBest);
    p.mustEndOnGround = mustEndOnGround.value_or(p.mustEndOnGround);
    p.enableWalkSpeedJumps = enableWalkSpeedJumps.value_or(p.enableWalkSpeedJumps);
    p.enableVerticalJumpAirControl =
        enableVerticalJumpAirControl.value_or(p.enableVerticalJumpAirControl);
    return p;
}

std::expected<void, StarException> LuaConverter<ActorJumpProfile>::from(LuaStack stack,
                                                                        ActorJumpProfile const& v) {
    return make_table(stack, "jumpSpeed", v.jumpSpeed, "jumpControlForce", v.jumpControlForce,
                      "jumpInitialPercentage", v.jumpInitialPercentage, "jumpHoldTime",
                      v.jumpHoldTime, "jumpTotalHoldTime", v.jumpTotalHoldTime, "multiJump",
                      v.multiJump, "reJumpDelay", v.reJumpDelay, "autoJump", v.autoJump,
                      "collisionCancelled", v.collisionCancelled);
}

std::expected<std::optional<ActorJumpProfile>, StarException>
LuaConverter<ActorJumpProfile>::to(LuaStackValue v) {
    if (v.is<LuaNilType>())
        return ActorJumpProfile();
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    ActorJumpProfile result;
    auto read = read_fields(table, "jumpSpeed", result.jumpSpeed, "jumpControlForce",
                            result.jumpControlForce, "jumpInitialPercentage",
                            result.jumpInitialPercentage, "jumpHoldTime", result.jumpHoldTime,
                            "jumpTotalHoldTime", result.jumpTotalHoldTime, "multiJump",
                            result.multiJump, "reJumpDelay", result.reJumpDelay, "autoJump",
                            result.autoJump, "collisionCancelled", result.collisionCancelled);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    return result;
}

std::expected<void, StarException>
LuaConverter<ActorMovementParameters>::from(LuaStack stack, ActorMovementParameters const& v) {
    return make_table(stack, "mass", v.mass, "gravityMultiplier", v.gravityMultiplier,
                      "liquidBuoyancy", v.liquidBuoyancy, "airBuoyancy", v.airBuoyancy,
                      "bounceFactor", v.bounceFactor, "stopOnFirstBounce", v.stopOnFirstBounce,
                      "enableSurfaceSlopeCorrection", v.enableSurfaceSlopeCorrection,
                      "slopeSlidingFactor", v.slopeSlidingFactor, "maxMovementPerStep",
                      v.maxMovementPerStep, "maximumCorrection", v.maximumCorrection, "speedLimit",
                      v.speedLimit, "standingPoly", v.standingPoly, "crouchingPoly",
                      v.crouchingPoly, "stickyCollision", v.stickyCollision, "stickyForce",
                      v.stickyForce, "walkSpeed", v.walkSpeed, "runSpeed", v.runSpeed, "flySpeed",
                      v.flySpeed, "airFriction", v.airFriction, "liquidFriction", v.liquidFriction,
                      "minimumLiquidPercentage", v.minimumLiquidPercentage, "liquidImpedance",
                      v.liquidImpedance, "normalGroundFriction", v.normalGroundFriction,
                      "ambulatingGroundFriction", v.ambulatingGroundFriction, "groundForce",
                      v.groundForce, "airForce", v.airForce, "liquidForce", v.liquidForce,
                      "airJumpProfile", v.airJumpProfile, "liquidJumpProfile", v.liquidJumpProfile,
                      "fallStatusSpeedMin", v.fallStatusSpeedMin, "fallThroughSustainFrames",
                      v.fallThroughSustainFrames, "maximumPlatformCorrection",
                      v.maximumPlatformCorrection, "maximumPlatformCorrectionVelocityFactor",
                      v.maximumPlatformCorrectionVelocityFactor, "physicsEffectCategories",
                      v.physicsEffectCategories, "groundMovementMinimumSustain",
                      v.groundMovementMinimumSustain, "groundMovementMaximumSustain",
                      v.groundMovementMaximumSustain, "groundMovementCheckDistance",
                      v.groundMovementCheckDistance, "collisionEnabled", v.collisionEnabled,
                      "frictionEnabled", v.frictionEnabled, "gravityEnabled", v.gravityEnabled,
                      "pathExploreRate", v.pathExploreRate);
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
        read_fields(table, "mass", result.mass, "gravityMultiplier", result.gravityMultiplier,
                    "liquidBuoyancy", result.liquidBuoyancy, "airBuoyancy", result.airBuoyancy,
                    "bounceFactor", result.bounceFactor, "stopOnFirstBounce",
                    result.stopOnFirstBounce, "enableSurfaceSlopeCorrection",
                    result.enableSurfaceSlopeCorrection, "slopeSlidingFactor",
                    result.slopeSlidingFactor, "maxMovementPerStep", result.maxMovementPerStep,
                    "maximumCorrection", result.maximumCorrection, "speedLimit", result.speedLimit,
                    "standingPoly", result.standingPoly, "collisionPoly", standingFallback,
                    "crouchingPoly", result.crouchingPoly, "collisionPoly", crouchingFallback,
                    "stickyCollision", result.stickyCollision, "stickyForce", result.stickyForce,
                    "walkSpeed", result.walkSpeed, "runSpeed", result.runSpeed, "flySpeed",
                    result.flySpeed, "airFriction", result.airFriction, "liquidFriction",
                    result.liquidFriction, "minimumLiquidPercentage",
                    result.minimumLiquidPercentage, "liquidImpedance", result.liquidImpedance,
                    "normalGroundFriction", result.normalGroundFriction, "ambulatingGroundFriction",
                    result.ambulatingGroundFriction, "groundForce", result.groundForce, "airForce",
                    result.airForce, "liquidForce", result.liquidForce, "airJumpProfile",
                    result.airJumpProfile, "liquidJumpProfile", result.liquidJumpProfile,
                    "fallStatusSpeedMin", result.fallStatusSpeedMin, "fallThroughSustainFrames",
                    result.fallThroughSustainFrames, "maximumPlatformCorrection",
                    result.maximumPlatformCorrection, "maximumPlatformCorrectionVelocityFactor",
                    result.maximumPlatformCorrectionVelocityFactor, "physicsEffectCategories",
                    result.physicsEffectCategories, "groundMovementMinimumSustain",
                    result.groundMovementMinimumSustain, "groundMovementMaximumSustain",
                    result.groundMovementMaximumSustain, "groundMovementCheckDistance",
                    result.groundMovementCheckDistance, "collisionEnabled", result.collisionEnabled,
                    "frictionEnabled", result.frictionEnabled, "gravityEnabled",
                    result.gravityEnabled, "pathExploreRate", result.pathExploreRate);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    if (!result.standingPoly)
        result.standingPoly = std::move(standingFallback);
    if (!result.crouchingPoly)
        result.crouchingPoly = std::move(crouchingFallback);
    return result;
}

std::expected<void, StarException>
LuaConverter<ActorMovementModifiers>::from(LuaStack stack, ActorMovementModifiers const& v) {
    return make_table(stack, "groundMovementModifier", v.groundMovementModifier,
                      "liquidMovementModifier", v.liquidMovementModifier, "speedModifier",
                      v.speedModifier, "airJumpModifier", v.airJumpModifier, "liquidJumpModifier",
                      v.liquidJumpModifier, "runningSuppressed", v.runningSuppressed,
                      "jumpingSuppressed", v.jumpingSuppressed, "facingSuppressed",
                      v.facingSuppressed, "movementSuppressed", v.movementSuppressed);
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
        read_fields(table, "groundMovementModifier", ground, "liquidMovementModifier", liquid,
                    "speedModifier", speed, "airJumpModifier", airJump, "liquidJumpModifier",
                    liquidJump, "runningSuppressed", running, "jumpingSuppressed", jumping,
                    "facingSuppressed", facing, "movementSuppressed", movement);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    ActorMovementModifiers result;
    result.groundMovementModifier = ground.value_or(1.0f);
    result.liquidMovementModifier = liquid.value_or(1.0f);
    result.speedModifier = speed.value_or(1.0f);
    result.airJumpModifier = airJump.value_or(1.0f);
    result.liquidJumpModifier = liquidJump.value_or(1.0f);
    result.runningSuppressed = running.value_or(false);
    result.jumpingSuppressed = jumping.value_or(false);
    result.facingSuppressed = facing.value_or(false);
    result.movementSuppressed = movement.value_or(false);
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
    return make_table(stack, "effect", v.uniqueEffect, "duration", v.duration);
}

std::expected<std::optional<EphemeralStatusEffect>, StarException>
LuaConverter<EphemeralStatusEffect>::to(LuaStackValue v) {
    if (v.is<LuaString>())
        return EphemeralStatusEffect{.uniqueEffect = UniqueStatusEffect(v.to_string()),
                                     .duration = {}};
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    auto effect = maybe_field<String>(table, "effect");
    if (!effect)
        return std::unexpected(std::move(effect.error()));
    auto duration = maybe_field<std::optional<float>>(table, "duration");
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    // Only Lua nil permits the legacy spelling; an empty outer optional is a type mismatch.
    if (*duration && !**duration) {
        duration = maybe_field<std::optional<float>>(table, "duratino");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
    }
    if (*effect && *duration)
        return EphemeralStatusEffect{.uniqueEffect = std::move(**effect), .duration = **duration};
    return std::nullopt;
}

std::expected<void, StarException> LuaConverter<DamageRequest>::from(LuaStack stack,
                                                                     DamageRequest const& v) {
    auto hitType = enum_name<HIT_TYPE_NAMES>(v.hitType);
    if (!hitType)
        return std::unexpected(std::move(hitType.error()));
    auto damageType = enum_name<DAMAGE_TYPE_NAMES>(v.damageType);
    if (!damageType)
        return std::unexpected(std::move(damageType.error()));
    return make_table(stack, "hitType", *hitType, "damageType", *damageType, "damage", v.damage,
                      "knockbackMomentum", v.knockbackMomentum, "sourceEntityId", v.sourceEntityId,
                      "damageSourceKind", v.damageSourceKind, "statusEffects", v.statusEffects);
}

std::expected<std::optional<DamageRequest>, StarException>
LuaConverter<DamageRequest>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    DamageRequest result;
    std::optional<String> hitType, damageType, damageSourceKind;
    std::optional<Vec2F> knockback;
    std::optional<EntityId> source;
    std::optional<List<EphemeralStatusEffect>> effects;
    auto read = read_fields(table, "hitType", hitType, "damageType", damageType, "damage",
                            result.damage, "knockbackMomentum", knockback, "sourceEntityId", source,
                            "damageSourceKind", damageSourceKind, "statusEffects", effects);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    if (hitType) {
        auto converted = maybe_enum_value<HIT_TYPE_NAMES>(*hitType);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!*converted)
            return std::nullopt;
        result.hitType = **converted;
    }
    if (damageType) {
        auto converted = maybe_enum_value<DAMAGE_TYPE_NAMES>(*damageType);
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        if (!*converted)
            return std::nullopt;
        result.damageType = **converted;
    }
    if (knockback)
        result.knockbackMomentum = *knockback;
    if (source)
        result.sourceEntityId = *source;
    if (damageSourceKind)
        result.damageSourceKind = std::move(*damageSourceKind);
    if (effects)
        result.statusEffects = std::move(*effects);
    return result;
}

std::expected<void, StarException>
LuaConverter<DamageNotification>::from(LuaStack stack, DamageNotification const& v) {
    auto hitType = enum_name<HIT_TYPE_NAMES>(v.hitType);
    if (!hitType)
        return std::unexpected(std::move(hitType.error()));
    return make_table(stack, "sourceEntityId", v.sourceEntityId, "targetEntityId", v.targetEntityId,
                      "position", v.position, "damageDealt", v.damageDealt, "healthLost",
                      v.healthLost, "hitType", *hitType, "damageSourceKind", v.damageSourceKind,
                      "targetMaterialKind", v.targetMaterialKind);
}

std::expected<std::optional<DamageNotification>, StarException>
LuaConverter<DamageNotification>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    DamageNotification result;
    String hitType;
    auto read = read_fields(table, "sourceEntityId", result.sourceEntityId, "targetEntityId",
                            result.targetEntityId, "position", result.position, "damageDealt",
                            result.damageDealt, "healthLost", result.healthLost, "hitType", hitType,
                            "damageSourceKind", result.damageSourceKind, "targetMaterialKind",
                            result.targetMaterialKind);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    auto converted = maybe_enum_value<HIT_TYPE_NAMES>(hitType);
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return std::nullopt;
    result.hitType = **converted;
    return result;
}

std::expected<void, StarException> LuaConverter<LiquidLevel>::from(LuaStack stack,
                                                                   LiquidLevel const& v) {
    return make_table(stack, 1, v.liquid, 2, v.level);
}

std::expected<std::optional<LiquidLevel>, StarException>
LuaConverter<LiquidLevel>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    LiquidId liquid;
    std::uint8_t level;
    auto read = read_fields(table, 1, liquid, 2, level);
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
        if (auto result = set_fields(table, "line", line.line, "width", line.width); !result)
            return result;
    } else if (std::holds_alternative<Drawable::PolyPart>(v.part)) {
        auto const& poly = std::get<Drawable::PolyPart>(v.part);
        if (auto result = table.set("poly", poly.poly); !result)
            return result;
    } else if (std::holds_alternative<Drawable::ImagePart>(v.part)) {
        auto const& image = std::get<Drawable::ImagePart>(v.part);
        if (auto result = set_fields(table, "image", AssetPath::join(image.image), "transformation",
                                     image.transformation);
            !result)
            return result;
    }
    return set_fields(table, "position", v.position, "color", v.color, "fullbright", v.fullbright);
}

std::expected<std::optional<Drawable>, StarException> LuaConverter<Drawable>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    std::optional<Mat3F> transformation;
    auto readTransformation = read_fields(table, "transformation", transformation);
    if (!readTransformation)
        return std::unexpected(std::move(readTransformation.error()));
    if (!*readTransformation)
        return std::nullopt;
    std::optional<Color> color;
    std::optional<Line2F> line;
    auto read = read_fields(table, "color", color, "line", line);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    Drawable drawable;
    if (line) {
        float width;
        auto readWidth = read_fields(table, "width", width);
        if (!readWidth)
            return std::unexpected(std::move(readWidth.error()));
        if (!*readWidth)
            return std::nullopt;
        drawable =
            Drawable::make_line(std::move(*line), width, color.value_or(Color::PALETTE_WHITE));
    } else {
        std::optional<PolyF> poly;
        auto readPoly = read_fields(table, "poly", poly);
        if (!readPoly)
            return std::unexpected(std::move(readPoly.error()));
        if (!*readPoly)
            return std::nullopt;
        if (poly) {
            drawable = Drawable::make_poly(std::move(*poly), color.value_or(Color::PALETTE_WHITE));
        } else {
            std::optional<String> image;
            auto readImage = read_fields(table, "image", image);
            if (!readImage)
                return std::unexpected(std::move(readImage.error()));
            if (!*readImage || !image)
                return std::nullopt;
            std::optional<bool> centered;
            auto readCentered = read_fields(table, "centered", centered);
            if (!readCentered)
                return std::unexpected(std::move(readCentered.error()));
            if (!*readCentered)
                return std::nullopt;
            auto content = lua_execution_content(v.stack().engine());
            if (!content)
                return std::unexpected(std::move(content.error()));
            auto metadata = content->get().get<ImageMetadataDatabase>();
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
    auto readRotation = read_fields(table, "rotation", rotation);
    if (!readRotation)
        return std::unexpected(std::move(readRotation.error()));
    if (!*readRotation)
        return std::nullopt;
    if (rotation)
        drawable.rotate(*rotation);
    bool mirrored;
    auto readMirrored = read_fields(table, "mirrored", mirrored);
    if (!readMirrored)
        return std::unexpected(std::move(readMirrored.error()));
    if (!*readMirrored)
        return std::nullopt;
    if (mirrored)
        drawable.scale(Vec2F(-1, 1));
    std::optional<float> scale;
    auto readScale = read_fields(table, "scale", scale);
    if (!readScale)
        return std::unexpected(std::move(readScale.error()));
    if (!*readScale)
        return std::nullopt;
    if (scale)
        drawable.scale(*scale);
    std::optional<Vec2F> position;
    auto readPosition = read_fields(table, "position", position);
    if (!readPosition)
        return std::unexpected(std::move(readPosition.error()));
    if (!*readPosition)
        return std::nullopt;
    if (position)
        drawable.translate(*position);
    auto readFullbright = read_fields(table, "fullbright", drawable.fullbright);
    if (!readFullbright)
        return std::unexpected(std::move(readFullbright.error()));
    if (!*readFullbright)
        return std::nullopt;
    return drawable;
}

std::expected<void, StarException> LuaConverter<Collection>::from(LuaStack stack,
                                                                  Collection const& c) {
    auto type = Star::enum_name<COLLECTION_TYPE_NAMES>(c.type);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return make_table(stack, "name", c.name, "type", *type, "title", c.title);
}

std::expected<std::optional<Collection>, StarException>
LuaConverter<Collection>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    String name, type, title;
    auto read = read_fields(table, "name", name, "type", type, "title", title);
    if (!read)
        return std::unexpected(std::move(read.error()));
    if (!*read)
        return std::nullopt;
    auto converted = maybe_enum_value<COLLECTION_TYPE_NAMES>(type);
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    if (!*converted)
        return std::nullopt;
    return Collection{std::move(name), std::move(title), **converted};
}

std::expected<void, StarException> LuaConverter<Collectable>::from(LuaStack stack,
                                                                   Collectable const& c) {
    return make_table(stack, "name", c.name, "order", c.order, "title", c.title, "description",
                      c.description, "icon", c.icon);
}

std::expected<std::optional<Collectable>, StarException>
LuaConverter<Collectable>::to(LuaStackValue v) {
    if (!v.is<LuaTable>())
        return std::nullopt;
    auto const& table = v;
    auto name = maybe_field<String>(table, "name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (!*name)
        return std::nullopt;
    auto order = maybe_field<int>(table, "order");
    if (!order)
        return std::unexpected(std::move(order.error()));
    auto title = maybe_field<String>(table, "title");
    if (!title)
        return std::unexpected(std::move(title.error()));
    auto description = maybe_field<String>(table, "description");
    if (!description)
        return std::unexpected(std::move(description.error()));
    auto icon = maybe_field<String>(table, "icon");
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
    if (auto categoryTable =
            make_table(stack,
                       v.categoryFilter.type == PhysicsCategoryFilter::Type::Whitelist
                           ? "categoryWhitelist"
                           : "categoryBlacklist",
                       v.categoryFilter.categories);
        !categoryTable)
        return categoryTable;
    if (auto result =
            set_fields(table, "position", v.position, "collision", v.collision, "collisionKind",
                       v.collisionKind, "categoryFilter", stack.value(-1));
        !result)
        return result;
    stack.pop();
    return {};
}

std::expected<LuaMethods<std::weak_ptr<BehaviorState>>, StarException>
LuaUserDataMethods<std::weak_ptr<BehaviorState>>::make() {
    LuaMethods<std::weak_ptr<BehaviorState>> methods;
    if (auto run =
            methods.register_method_with_signature<
                NodeStatus, std::weak_ptr<BehaviorState> const&,
                float>("run",
                       [](std::weak_ptr<BehaviorState> const& behavior,
                          float dt) -> std::expected<NodeStatus, StarException> {
                           auto state = behavior.lock();
                           if (!state)
                               return std::unexpected(StarException("Use of expired blackboard"));
                           return state->run(dt);
                       });
        !run)
        return std::unexpected(std::move(run.error()));
    if (auto clear =
            methods.register_method_with_signature<
                void,
                std::weak_ptr<BehaviorState> const&>("clear",
                                                     [](std::weak_ptr<BehaviorState> const&
                                                            behavior)
                                                         -> std::expected<void, StarException> {
                                                         auto state = behavior.lock();
                                                         if (!state)
                                                             return std::unexpected(StarException(
                                                                 "Use of expired blackboard"));
                                                         state->clear();
                                                         return {};
                                                     });
        !clear)
        return std::unexpected(std::move(clear.error()));
    if (auto blackboard =
            methods.register_method_with_signature<
                std::weak_ptr<Blackboard>,
                std::weak_ptr<BehaviorState> const&>("blackboard",
                                                     [](std::weak_ptr<BehaviorState> const&
                                                            behavior)
                                                         -> std::expected<std::weak_ptr<Blackboard>,
                                                                          StarException> {
                                                         auto state = behavior.lock();
                                                         if (!state)
                                                             return std::unexpected(StarException(
                                                                 "Use of expired blackboard"));
                                                         return state->blackboard();
                                                     });
        !blackboard)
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
    if (auto getMethod =
            methods.register_method_with_signature<
                LuaValue, std::weak_ptr<Blackboard> const&, String,
                String>("get",
                        [get](std::weak_ptr<Blackboard> const& board, String const& type,
                              String const& key) -> std::expected<LuaValue, StarException> {
                            auto converted = Star::enum_value<NODE_PARAMETER_TYPE_NAMES>(type);
                            if (!converted)
                                return std::unexpected(std::move(converted.error()));
                            return get(board, *converted, key);
                        });
        !getMethod)
        return std::unexpected(std::move(getMethod.error()));
    if (auto setMethod =
            methods.register_method_with_signature<
                void, std::weak_ptr<Blackboard> const&, String, String,
                LuaValue>("set",
                          [set](std::weak_ptr<Blackboard> const& board, String const& type,
                                String const& key,
                                LuaValue const& value) -> std::expected<void, StarException> {
                              auto converted = Star::enum_value<NODE_PARAMETER_TYPE_NAMES>(type);
                              if (!converted)
                                  return std::unexpected(std::move(converted.error()));
                              return set(board, *converted, key, value);
                          });
        !setMethod)
        return std::unexpected(std::move(setMethod.error()));
    static constexpr std::array<std::tuple<std::string_view, std::string_view, NodeParameterType>,
                                8>
        TYPED_METHODS{{{"getEntity", "setEntity", NodeParameterType::Entity},
                       {"getPosition", "setPosition", NodeParameterType::Position},
                       {"getVec2", "setVec2", NodeParameterType::Vec2},
                       {"getNumber", "setNumber", NodeParameterType::Number},
                       {"getBool", "setBool", NodeParameterType::Bool},
                       {"getList", "setList", NodeParameterType::List},
                       {"getTable", "setTable", NodeParameterType::Table},
                       {"getString", "setString", NodeParameterType::String}}};
    for (auto const& [getName, setName, type] : TYPED_METHODS) {
        if (auto getter = methods.register_method_with_signature<
                          LuaValue, std::weak_ptr<Blackboard> const&,
                          String>(getName,
                                  [get, type](std::weak_ptr<Blackboard> const& board,
                                              String const& key) { return get(board, type, key); });
            !getter)
            return std::unexpected(std::move(getter.error()));
        if (auto setter = methods.register_method_with_signature<
                          void, std::weak_ptr<Blackboard> const&, String,
                          LuaValue>(setName,
                                    [set, type](std::weak_ptr<Blackboard> const& board,
                                                String const& key, LuaValue const& value) {
                                        return set(board, type, key, value);
                                    });
            !setter)
            return std::unexpected(std::move(setter.error()));
    }
    return methods;
}

std::expected<LuaMethods<std::shared_ptr<AudioInstance>>, StarException>
LuaUserDataMethods<std::shared_ptr<AudioInstance>>::make() {
    LuaMethods<std::shared_ptr<AudioInstance>> methods;
    if (auto position = methods.register_method("position",
                                                [](std::shared_ptr<AudioInstance> const& audio) {
                                                    return audio->position();
                                                });
        !position)
        return std::unexpected(std::move(position.error()));
    if (auto setPosition = methods.register_method("setPosition",
                                                   [](std::shared_ptr<AudioInstance> const& audio,
                                                      std::optional<Vec2F> const& pos) {
                                                       return audio->set_position(pos);
                                                   });
        !setPosition)
        return std::unexpected(std::move(setPosition.error()));
    if (auto translate = methods.register_method("translate",
                                                 [](std::shared_ptr<AudioInstance> const& audio,
                                                    Vec2F const& distance) {
                                                     return audio->translate(distance);
                                                 });
        !translate)
        return std::unexpected(std::move(translate.error()));
    if (auto rangeMultiplier =
            methods.register_method("rangeMultiplier",
                                    [](std::shared_ptr<AudioInstance> const& audio) {
                                        return audio->range_multiplier();
                                    });
        !rangeMultiplier)
        return std::unexpected(std::move(rangeMultiplier.error()));
    if (auto setRangeMultiplier =
            methods.register_method("setRangeMultiplier",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       float const& value) {
                                        return audio->set_range_multiplier(value);
                                    });
        !setRangeMultiplier)
        return std::unexpected(std::move(setRangeMultiplier.error()));
    if (auto setVolume =
            methods.register_method("setVolume",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       float const& value, std::optional<float> const& rampTime) {
                                        return audio->set_volume(value, rampTime.value_or(0.0f));
                                    });
        !setVolume)
        return std::unexpected(std::move(setVolume.error()));
    if (auto setPitch =
            methods.register_method("setPitchMultiplier",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       float const& value, std::optional<float> const& rampTime) {
                                        return audio->set_pitch_multiplier(value,
                                                                           rampTime.value_or(0.0f));
                                    });
        !setPitch)
        return std::unexpected(std::move(setPitch.error()));
    if (auto loops = methods.register_method("loops",
                                             [](std::shared_ptr<AudioInstance> const& audio) {
                                                 return audio->loops();
                                             });
        !loops)
        return std::unexpected(std::move(loops.error()));
    if (auto setLoops =
            methods.register_method("setLoops",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       int const& value) { return audio->set_loops(value); });
        !setLoops)
        return std::unexpected(std::move(setLoops.error()));
    if (auto currentTime = methods.register_method("currentTime",
                                                   [](std::shared_ptr<AudioInstance> const& audio) {
                                                       return audio->current_time();
                                                   });
        !currentTime)
        return std::unexpected(std::move(currentTime.error()));
    if (auto totalTime = methods.register_method("totalTime",
                                                 [](std::shared_ptr<AudioInstance> const& audio) {
                                                     return audio->total_time();
                                                 });
        !totalTime)
        return std::unexpected(std::move(totalTime.error()));
    if (auto seekTime =
            methods.register_method("seekTime",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       double const& time) { return audio->seek_time(time); });
        !seekTime)
        return std::unexpected(std::move(seekTime.error()));
    if (auto mixerGroup =
            methods.register_method("mixerGroup",
                                    [](std::shared_ptr<AudioInstance> const& audio)
                                        -> std::expected<String, StarException> {
                                        return enum_name<MIXER_GROUP_NAMES>(audio->mixer_group())
                                            .transform(
                                                [](std::string_view name) { return String(name); });
                                    });
        !mixerGroup)
        return std::unexpected(std::move(mixerGroup.error()));
    if (auto setMixerGroup =
            methods.register_method("setMixerGroup",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       String const& group) -> std::expected<void, StarException> {
                                        auto converted = enum_value<MIXER_GROUP_NAMES>(group);
                                        if (!converted)
                                            return std::unexpected(std::move(converted.error()));
                                        audio->set_mixer_group(*converted);
                                        return {};
                                    });
        !setMixerGroup)
        return std::unexpected(std::move(setMixerGroup.error()));
    if (auto setClockStart = methods.register_method("setClockStart",
                                                     [](std::shared_ptr<AudioInstance> const& audio,
                                                        std::optional<std::int64_t> const& time) {
                                                         return audio->set_clock_start(time);
                                                     });
        !setClockStart)
        return std::unexpected(std::move(setClockStart.error()));
    if (auto setClockStop =
            methods.register_method("setClockStop",
                                    [](std::shared_ptr<AudioInstance> const& audio,
                                       std::optional<std::int64_t> const& time,
                                       std::optional<std::int64_t> const& fadeOutTime) {
                                        return audio->set_clock_stop(time, fadeOutTime.value_or(0));
                                    });
        !setClockStop)
        return std::unexpected(std::move(setClockStop.error()));
    if (auto stop = methods.register_method("stop",
                                            [](std::shared_ptr<AudioInstance> const& audio,
                                               std::optional<float> const& rampTime) {
                                                return audio->stop(rampTime.value_or(0.0f));
                                            });
        !stop)
        return std::unexpected(std::move(stop.error()));
    if (auto finished = methods.register_method("finished",
                                                [](std::shared_ptr<AudioInstance> const& audio) {
                                                    return audio->finished();
                                                });
        !finished)
        return std::unexpected(std::move(finished.error()));
    return methods;
}
}  // namespace Star
