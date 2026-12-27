#include "gtest/gtest.h"

import std;
import star.byte_array;
import star.damage;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.format;
import star.game_types;
import star.json;
import star.line;
import star.list;
import star.lua;
import star.lua_game_converters;
import star.map;
import star.poly;
import star.status_types;
import star.string;
import star.unicode;
import star.vector;

using namespace Star;

namespace {

TEST(DamageValueTest, DefaultValuesAndRepeatIdentity) {
    DamageSource source;
    EXPECT_TRUE(source.trackSourceEntity);
    EXPECT_FALSE(source.rayCheck);
    EXPECT_EQ(source.damageType, DamageType::NoDamage);
    EXPECT_EQ(source.sourceEntityId, NULL_ENTITY_ID);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(source.damageArea));
    auto stored = source.to_json();
    ASSERT_TRUE(stored);
    EXPECT_EQ(DamageSource::create(*stored), source);
    auto other = source;
    other.damageRepeatGroup = "";
    EXPECT_NE(other, source);
    other = source;
    other.damageRepeatTimeout = 0;
    EXPECT_NE(other, source);

    DamageNotification notification;
    EXPECT_EQ(notification.sourceEntityId, NULL_ENTITY_ID);
    EXPECT_EQ(notification.targetEntityId, NULL_ENTITY_ID);
    EXPECT_EQ(notification.hitType, HitType::Hit);
    auto event = notification.to_json();
    ASSERT_TRUE(event);
    EXPECT_EQ(event->get<String>("hitType"), "Hit");
    EXPECT_EQ(DamageNotification::create(*event), notification);
}

TEST(DamageValueTest, ConfigAndStoredGeometryKeepTheirType) {
    Json const points = JsonArray{JsonArray{3, 5}, JsonArray{1, 2}};
    Json const ambiguous = JsonObject{{"damage", 4}, {"damageArea", points}};
    auto rejected = DamageSource::create(ambiguous);
    ASSERT_FALSE(rejected);
    EXPECT_NE(std::string_view(rejected.error().what()).find("Ambiguous"), std::string_view::npos);
    for (String const& type : {String("poly"), String("line")}) {
        JsonObject config{{"damage", 4},
                          {type, points},
                          {"knockback", JsonArray{1, 2}},
                          {"damageRepeatGroup", "arm"},
                          {"damageRepeatTimeout", 0.5},
                          {"statusEffects", JsonArray{"slow"}}};
        auto source = DamageSource::create(config);
        ASSERT_TRUE(source);
        EXPECT_EQ(std::holds_alternative<Line2F>(source->damageArea), type == "line");
        auto stored = source->to_json();
        ASSERT_TRUE(stored);
        EXPECT_EQ(stored->get("damageArea"), points);
        EXPECT_EQ(stored->get<String>("damageAreaType"), type);
        EXPECT_EQ(DamageSource::create(*stored), *source);
        auto tagged = ambiguous.set("damageAreaType", type);
        ASSERT_TRUE(tagged);
        auto restored = DamageSource::create(*tagged);
        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->damageArea, source->damageArea);
    }
    // Config polygons retain precedence over line and presentation keys. Untagged
    // legacy polygons with a point count other than two have unambiguous winding.
    auto both = DamageSource::create(
        JsonObject{{"damage", 4}, {"line", 3}, {"poly", points}, {"damageArea", 42}});
    ASSERT_TRUE(both);
    EXPECT_TRUE(std::holds_alternative<PolyF>(both->damageArea));
    Json const clockwise = JsonArray{JsonArray{0, 0}, JsonArray{0, 1}, JsonArray{1, 0}};
    auto legacy = DamageSource::create(JsonObject{{"damage", 4}, {"damageArea", clockwise}});
    ASSERT_TRUE(legacy);
    auto stored = legacy->to_json();
    ASSERT_TRUE(stored);
    EXPECT_EQ(stored->get("damageArea"), clockwise);
    EXPECT_FALSE(DamageSource::create(
        JsonObject{{"damage", 4}, {"damageArea", clockwise}, {"damageAreaType", "line"}}));
    EXPECT_FALSE(DamageSource::create(
        JsonObject{{"damage", 4}, {"damageArea", points}, {"damageAreaType", "unknown"}}));
}

TEST(DamageValueTest, SourceWireRetainsLegacyOrderAndVariantTags) {
    PolyF const poly{Vec2F(1, 2), Vec2F(3, 4), Vec2F(5, -6)};
    Line2F const line(Vec2F(-3, 2), Vec2F(1, 8));
    Vec2F const vector(19, -2);
    for (std::uint8_t tag : std::array<std::uint8_t, 3>{0, 1, 2}) {
        SCOPED_TRACE(static_cast<unsigned>(tag));
        DamageSource source{DamageType::IgnoresDef,
                            {},
                            2.5f,
                            false,
                            31,
                            EntityDamageTeam(TeamType::PVP, 7),
                            String("arm"),
                            0.5f,
                            "frost",
                            {{"slow", 3.0f}},
                            {},
                            true};
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy << source.damageType << tag);
        if (tag == 1) {
            source.damageArea = poly;
            source.knockback = 3.5f;
            ASSERT_TRUE(legacy << poly);
        } else if (tag == 2) {
            source.damageArea = line;
            source.knockback = vector;
            ASSERT_TRUE(legacy << line);
        }
        ASSERT_TRUE(legacy << source.damage << source.trackSourceEntity << source.sourceEntityId
                           << source.team << source.damageRepeatGroup << source.damageRepeatTimeout
                           << source.damageSourceKind << source.statusEffects << tag);
        if (tag == 1)
            ASSERT_TRUE(legacy << 3.5f);
        else if (tag == 2)
            ASSERT_TRUE(legacy << vector);
        ASSERT_TRUE(legacy << source.rayCheck);
        auto encoded = DataStreamBuffer::serialize(source);
        ASSERT_TRUE(encoded);
        EXPECT_EQ(*encoded, legacy.data());
        EXPECT_EQ(DataStreamBuffer::deserialize<DamageSource>(legacy.span()), source);
    }
}

TEST(DamageValueTest, RequestAndNotificationRetainLegacyLayout) {
    DamageRequest request{HitType::Kill, DamageType::Status, 12, Vec2F(3, -1), -37,
                          "ice",         {{"slow", 1.5f}}};
    DataStreamBuffer hit;
    ASSERT_TRUE(hit << request.hitType << request.damageType << request.damage
                    << request.knockbackMomentum << request.sourceEntityId
                    << request.damageSourceKind << request.statusEffects);
    EXPECT_EQ(DataStreamBuffer::serialize(request), hit.data());
    EXPECT_EQ(DataStreamBuffer::deserialize<DamageRequest>(hit.span()), request);

    DamageNotification event{-37, 65, Vec2F(0.5f, -1), 12, 6, HitType::Kill, "ice", "metal"};
    DataStreamBuffer legacy;
    ASSERT_TRUE(legacy.viwrite(event.sourceEntityId));
    ASSERT_TRUE(legacy.viwrite(event.targetEntityId));
    ASSERT_TRUE(legacy.vfwrite(event.position[0], 0.01f));
    ASSERT_TRUE(legacy.vfwrite(event.position[1], 0.01f));
    ASSERT_TRUE(legacy << event.damageDealt << event.healthLost << event.hitType
                       << event.damageSourceKind << event.targetMaterialKind);
    EXPECT_EQ(DataStreamBuffer::serialize(event), legacy.data());
    EXPECT_EQ(DataStreamBuffer::deserialize<DamageNotification>(legacy.span()), event);
}

TEST(DamageTypesTest, JsonNullPoliciesAndNarrowIdentifiers) {
    EXPECT_FALSE(DamageRequest::create(JsonObject{{"damage", 3}, {"knockbackMomentum", Json()}}));
    auto request = DamageRequest::create(
        JsonObject{{"damage", 3}, {"sourceEntityId", 4294967297LL}, {"statusEffects", Json()}});
    ASSERT_TRUE(request);
    EXPECT_EQ(request->sourceEntityId, 1);
    EXPECT_EQ(request->knockbackMomentum, Vec2F{});
    EXPECT_TRUE(request->statusEffects.empty());

    auto team = EntityDamageTeam::create(JsonObject{{"type", "enemy"}, {"team", 65537}});
    ASSERT_TRUE(team);
    EXPECT_EQ(team->team, 1);
    auto effect = json_to_ephemeral_status_effect("burning");
    ASSERT_TRUE(effect);
    auto stored = json_from_ephemeral_status_effect(*effect);
    EXPECT_EQ(stored, Json(JsonObject{{"effect", "burning"}, {"duration", Json()}}));
    EXPECT_EQ(json_to_ephemeral_status_effect(stored), *effect);
}

TEST(DamageTypesTest, JsonDefaultsCanonicalNamesAndFirstError) {
    for (Json const& input :
         {Json(JsonObject{{"damage", 3}}),
          Json(JsonObject{{"damage", 3}, {"hitType", Json()}, {"damageType", Json()}})}) {
        auto request = DamageRequest::create(input);
        ASSERT_TRUE(request);
        EXPECT_EQ(request->hitType, HitType::Hit);
        EXPECT_EQ(request->damageType, DamageType::Damage);
        auto stored = request->to_json();
        ASSERT_TRUE(stored);
        EXPECT_EQ(stored->get<String>("hitType"), "Hit");
        EXPECT_EQ(stored->get<String>("damageType"), "Damage");
    }
    auto mixedCase = DamageRequest::create(
        JsonObject{{"damage", 3}, {"hitType", "sTrOnGhIt"}, {"damageType", "iGnOrEsDeF"}});
    ASSERT_TRUE(mixedCase);
    EXPECT_EQ(mixedCase->hitType, HitType::StrongHit);
    EXPECT_EQ(mixedCase->damageType, DamageType::IgnoresDef);
    auto stored = mixedCase->to_json();
    ASSERT_TRUE(stored);
    EXPECT_EQ(stored->get<String>("hitType"), "StrongHit");
    EXPECT_EQ(stored->get<String>("damageType"), "IgnoresDef");

    // An unknown first enum wins over a later malformed UTF-8 name or missing damage.
    for (String const& name :
         {String("unknown"), String("日本語"), String(std::string_view("Hit\0", 4))}) {
        auto rejected = DamageRequest::create(
            JsonObject{{"hitType", name},
                       {"damageType", String(std::string_view("Damage\xff", 7))}});
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().is<MapException>());
    }
    auto malformed = DamageRequest::create(
        JsonObject{{"hitType", String(std::string_view("Hit\xff", 4))}, {"damageType", "unknown"}});
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<UnicodeException>());
    auto team = EntityDamageTeam::create(JsonObject{{"type", "FrIeNdLy"}});
    ASSERT_TRUE(team);
    EXPECT_EQ(team->type, TeamType::Friendly);
    EXPECT_EQ(team->team, 0);
    EXPECT_EQ(team->to_json(), Json(JsonObject{{"type", "friendly"}, {"team", 0}}));
}

TEST(DamageTypesTest, LuaOptionalLookupAndCanonicalRoundTrip) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto defaults = context->eval<DamageRequest>("return {damage = 3}");
    ASSERT_TRUE(defaults);
    EXPECT_EQ(defaults->hitType, HitType::Hit);
    EXPECT_EQ(defaults->damageType, DamageType::Damage);
    auto request = context->eval<DamageRequest>(
        "return {damage = 3, hitType = 'sTrOnGhIt', damageType = 'iGnOrEsDeF'}");
    ASSERT_TRUE(request);
    ASSERT_TRUE(context->set_path("request", *request));
    auto rendered = context->eval<bool>(
        "return request.hitType == 'StrongHit' and request.damageType == 'IgnoresDef'");
    ASSERT_TRUE(rendered);
    EXPECT_TRUE(*rendered);

    for (String const& name :
         {String("unknown"), String("日本語"), String(std::string_view("Hit\0", 4))}) {
        ASSERT_TRUE(context->set_path("name", name));
        auto value = context->eval<LuaValue>(
            "return {damage = 3, hitType = name, damageType = string.char(255)}");
        ASSERT_TRUE(value);
        auto rejected = (*engine)->lua_maybe_to<DamageRequest>(*value);
        ASSERT_TRUE(rejected);
        EXPECT_FALSE(*rejected);
    }
    auto malformed = context->eval<LuaValue>(
        "return {damage = 3, hitType = 'Hit' .. string.char(255), damageType = 'unknown'}");
    ASSERT_TRUE(malformed);
    auto rejected = (*engine)->lua_maybe_to<DamageRequest>(*malformed);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<UnicodeException>());

    DamageNotification notification;
    notification.hitType = HitType::ShieldHit;
    ASSERT_TRUE(context->set_path("notification", notification));
    auto roundTrip = context->eval<DamageNotification>("return notification");
    ASSERT_TRUE(roundTrip);
    EXPECT_EQ(roundTrip->hitType, HitType::ShieldHit);
    auto unknown = context->eval<LuaValue>("notification.hitType = 'unknown'; return notification");
    ASSERT_TRUE(unknown);
    auto noNotification = (*engine)->lua_maybe_to<DamageNotification>(*unknown);
    ASSERT_TRUE(noNotification);
    EXPECT_FALSE(*noNotification);
}

}  // namespace
