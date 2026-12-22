#include "gtest/gtest.h"

import std;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.json;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.status_types;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(StatusTypesTest, LuaDurationUsesLegacySpellingOnlyForNil) {
    auto engine = LuaEngine::create();
    if (!test_check(bool(engine), "create a Lua engine"))
        return;
    auto context = (*engine)->create_context();
    if (!test_check(bool(context), "create a Lua context"))
        return;

    const std::pair<std::string_view, std::optional<float>> accepted[] = {
        {"return 'probe'", std::nullopt},
        {"return {effect = 'probe'}", std::nullopt},
        {"return {effect = 'probe', duration = nil}", std::nullopt},
        {"return {effect = 'probe', duration = 0}", 0.0f},
        {"return {effect = 'probe', duratino = 5}", 5.0f},
        {"return {effect = 'probe', duration = nil, duratino = 0}", 0.0f},
        {"return {effect = 'probe', duration = 2.5, duratino = 5}", 2.5f},
        {"return {effect = 'probe', duration = 0, duratino = {}}", 0.0f},
    };
    for (auto const& [script, duration] : accepted) {
        auto converted = context->eval<EphemeralStatusEffect>(String(script));
        test_check(converted && converted->uniqueEffect == "probe" &&
                       converted->duration == duration,
                   script);
    }

    for (std::string_view script : {
             "return {effect = 'probe', duration = {}}",
             "return {effect = 'probe', duration = false, duratino = 5}",
             "return {effect = 'probe', duration = {}, duratino = 5}",
             "return {effect = 'probe', duratino = {}}",
             "return {effect = {}, duration = 5}",
             "return {duration = 5}",
         }) {
        auto value = context->eval<LuaValue>(String(script));
        if (!test_check(bool(value), script))
            continue;
        auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*value);
        test_check(converted && !*converted, script);
    }

    if (test_check(context->set_path("effect", EphemeralStatusEffect{"probe", 0.0f}) &&
                       context->set_path("default_effect",
                                         EphemeralStatusEffect{"probe", std::nullopt}),
                   "export both explicit and default durations to Lua")) {
        test_check(context->eval<bool>(R"(
      return effect.effect == 'probe' and effect.duration == 0 and effect.duratino == nil
        and default_effect.effect == 'probe' and default_effect.duration == nil and default_effect.duratino == nil
    )") == true,
                   "Lua export uses only canonical field names and distinguishes zero from "
                   "nil");
    }
}

TEST(StatusTypesTest, LuaDurationLooksUpEachEligibleFieldOnceAndPropagatesErrors) {
    auto engine = LuaEngine::create();
    if (!test_check(bool(engine), "create a Lua engine"))
        return;
    auto context = (*engine)->create_context();
    if (!test_check(context && context->load(R"(
    function proxy(canonical, legacy)
      duration_reads, legacy_reads = 0, 0
      return setmetatable({effect = 'probe'}, {__index = function(_, field)
        if field == 'duration' then
          duration_reads = duration_reads + 1
          return canonical
        elseif field == 'duratino' then
          legacy_reads = legacy_reads + 1
          return legacy
        end
      end})
    end

    function failing_field(field)
      local effect = {effect = 'probe', duratino = 5}
      effect[field] = nil
      return setmetatable(effect, {__index = function(_, key)
        if key == field then error('field read failed: ' .. key) end
      end})
    end
  )"),
                    "create real Lua metatable field lookups"))
        return;

    auto fallback = context->eval<EphemeralStatusEffect>("return proxy(nil, 5)");
    test_check(fallback && fallback->duration == 5.0f &&
                   context->eval<bool>("return duration_reads == 1 and legacy_reads == 1") ==
                       true,
               "a nil canonical lookup reads the legacy key, exactly once per key");
    auto canonical = context->eval<EphemeralStatusEffect>("return proxy(0, 5)");
    test_check(canonical && canonical->duration == 0.0f &&
                   context->eval<bool>("return duration_reads == 1 and legacy_reads == 0") ==
                       true,
               "a canonical zero reads once and does not touch the legacy key");
    auto wrongType = context->eval<LuaValue>("return proxy({}, 5)");
    if (test_check(bool(wrongType),
                   "create a proxy with a wrongly typed canonical duration")) {
        auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*wrongType);
        test_check(converted && !*converted &&
                       context->eval<bool>(
                           "return duration_reads == 1 and legacy_reads == 0") == true,
                   "a canonical type mismatch reads once and does not touch the legacy key");
    }

    for (String const& field : {String("effect"), String("duration"), String("duratino")}) {
        auto value = context->invoke_path<LuaValue>("failing_field", field);
        if (!test_check(bool(value), "create a table whose selected field raises on access"))
            continue;
        auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*value);
        auto marker = std::string("field read failed: ");
        marker.append(field.utf8());
        test_check(!converted && converted.error().is<LuaException>() &&
                       std::string_view(converted.error().what()).contains(marker),
                   marker);
    }
}

TEST(StatusTypesTest, PersistentJsonPreservesModifierPrecedenceAndMonostates) {
    struct ModifierCase {
        std::string_view source;
        StatModifier expected;
        Json canonical;
    };
    const ModifierCase accepted[] = {
        {R"({"stat":"cap","baseMultiplier":0,"amount":4,"effectiveMultiplier":2})",
         StatBaseMultiplier{"cap", 0.0f},
         JsonObject{{"stat", "cap"}, {"baseMultiplier", 0.0f}}},
        {R"({"stat":"cap","baseMultiplier":0.5,"amount":[],"effectiveMultiplier":false})",
         StatBaseMultiplier{"cap", 0.5f},
         JsonObject{{"stat", "cap"}, {"baseMultiplier", 0.5f}}},
        {R"({"stat":"cap","baseMultiplier":null,"amount":0,"effectiveMultiplier":{}})",
         StatValueModifier{"cap", 0.0f}, JsonObject{{"stat", "cap"}, {"amount", 0.0f}}},
        {R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":1.25})",
         StatEffectiveMultiplier{"cap", 1.25f},
         JsonObject{{"stat", "cap"}, {"effectiveMultiplier", 1.25f}}},
    };
    for (auto const& [source, expected, canonical] : accepted) {
        auto json = Json::parse(String(source));
        if (!test_check(bool(json), source))
            continue;
        auto effect = PersistentStatusEffect{expected};
        test_check(json_to_stat_modifier(*json) == expected &&
                       json_to_persistent_status_effect(*json) == effect,
                   source);
        test_check(json_from_stat_modifier(expected) == canonical &&
                       json_from_persistent_status_effect(effect) == canonical,
                   "export just the selected modifier key");
    }

    for (
        std::string_view source : {
            R"({"stat":"cap","baseMultiplier":{},"amount":4,"effectiveMultiplier":2})",
            R"({"stat":"cap","baseMultiplier":null,"amount":[],"effectiveMultiplier":2})",
            R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":false})",
            R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":null})",
        }) {
        auto json = Json::parse(String(source));
        test_check(json && !json_to_stat_modifier(*json) &&
                       !json_to_persistent_status_effect(*json),
                   source);
    }

    auto missingStat = json_to_stat_modifier(JsonObject{{"baseMultiplier", JsonArray{}}});
    test_check(!missingStat &&
                   std::string_view(missingStat.error().what()).contains("\"stat\""),
               "a bad multiplier must not mask the missing stat name");
    auto unique = PersistentStatusEffect{UniqueStatusEffect("probe")};
    test_check(json_to_persistent_status_effect(Json("probe")) == unique &&
                   json_from_persistent_status_effect(unique) == Json("probe"),
               "a unique persistent effect uses the JSON string representation");
    test_check(json_from_persistent_status_effect(PersistentStatusEffect{}) == Json() &&
                   !json_to_persistent_status_effect(Json()),
               "the outer monostate encodes as null, which is not accepted as input");
    test_check(!json_from_stat_modifier(StatModifier{}) &&
                   !json_from_persistent_status_effect(
                       PersistentStatusEffect{StatModifier{}}),
               "the nested modifier monostate cannot be exported as JSON");
}

TEST(StatusTypesTest, EphemeralJsonUsesCanonicalDurationAndPreservesNull) {
    const EphemeralStatusEffect defaultEffect{"probe", std::nullopt};
    const EphemeralStatusEffect zeroEffect{"probe", 0.0f};
    test_check(json_to_ephemeral_status_effect(Json("probe")) == defaultEffect &&
                   json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"}}) ==
                       defaultEffect &&
                   json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"},
                                                              {"duration", Json()},
                                                              {"duratino", 5}}) ==
                       defaultEffect,
               "ephemeral JSON string, missing duration and null all use the default "
               "without a legacy spelling fallback");
    test_check(json_to_ephemeral_status_effect(
                   JsonObject{{"effect", "probe"}, {"duration", 0}, {"duratino", 5}}) ==
                   zeroEffect,
               "canonical zero stays present");
    test_check(!json_to_ephemeral_status_effect(Json()) &&
                   !json_to_ephemeral_status_effect(JsonObject{{"duration", 5}}) &&
                   !json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"},
                                                               {"duration", JsonArray{}},
                                                               {"duratino", 5}}),
               "reject null input, missing effect name and wrong canonical duration type");
    test_check(json_from_ephemeral_status_effect(defaultEffect) ==
                       Json(JsonObject{{"effect", "probe"}, {"duration", Json()}}) &&
                   json_from_ephemeral_status_effect(zeroEffect) ==
                       Json(JsonObject{{"effect", "probe"}, {"duration", 0.0f}}),
               "JSON output explicitly distinguishes null and zero for duration");
}

TEST(StatusTypesTest, LegacyBytesPreserveNestedVariantTagsAndOptionalFloats) {
    using namespace std::string_view_literals;
    // Outer tags, nested tags, VLQ string lengths, and big-endian binary32 payloads.
    constexpr auto OLD_BYTES = "\x00"
                               "\x01\x00"
                               "\x01\x01\x03"
                               "cap"
                               "\xc0\x60\x00\x00"
                               "\x01\x02\x03"
                               "cap"
                               "\x3f\x20\x00\x00"
                               "\x01\x03\x03"
                               "cap"
                               "\x3f\xa0\x00\x00"
                               "\x02\x05"
                               "probe"
                               "\x05"
                               "probe"
                               "\x00"
                               "\x05"
                               "probe"
                               "\x01\x00\x00\x00\x00"
                               "\x05"
                               "probe"
                               "\x01\x40\x30\x00\x00"sv;
    const PersistentStatusEffect persistent[] = {
        std::monostate{},
        StatModifier{},
        StatModifier{StatValueModifier{"cap", -3.5f}},
        StatModifier{StatBaseMultiplier{"cap", 0.625f}},
        StatModifier{StatEffectiveMultiplier{"cap", 1.25f}},
        UniqueStatusEffect("probe"),
    };
    const EphemeralStatusEffect ephemeral[] = {
        {"probe", std::nullopt},
        {"probe", 0.0f},
        {"probe", 2.75f},
    };

    DataStreamExternalBuffer legacy{std::span<char const>(OLD_BYTES)};
    DataStreamBuffer encoded;
    for (auto const& effect : persistent) {
        PersistentStatusEffect decoded = UniqueStatusEffect("old");
        if (!test_check((legacy >> decoded) && decoded == effect,
                        "decode the exact persistent variant and payload") ||
            !test_check(bool(encoded << effect), "encode the persistent effect"))
            return;
    }
    for (auto const& effect : ephemeral) {
        EphemeralStatusEffect decoded{"old", -1.0f};
        if (!test_check((legacy >> decoded) && decoded == effect,
                        "decode the exact effect name and optional duration") ||
            !test_check(bool(encoded << effect), "encode the ephemeral effect"))
            return;
    }
    test_check(legacy.at_end() == true && std::ranges::equal(encoded.span(), OLD_BYTES),
               "the decoder consumes all independent legacy bytes and the encoder "
               "reproduces them");
}

}  // namespace
