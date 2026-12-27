import star.json;
import star.json_schema;
import star.json_extra;
import star.vector;
import star.data_stream;
import star.game_types;
import star.poly;
import star.data_stream_extra;
import star.list;
import std;
import star.string;
import star.string_view;
import star.bi_map;
import star.format;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.line;
namespace Star {

namespace {
std::expected<DamageSource::DamageArea, StarException> read_damage_area(Json const& config) {
    // Configuration keys take precedence, including the historical poly-before-line rule.
    auto poly = config.find("poly");
    if (!poly)
        return std::unexpected(std::move(poly.error()));
    if (*poly)
        return json_decode<PolyF>((*poly)->get());
    auto line = config.find("line");
    if (!line)
        return std::unexpected(std::move(line.error()));
    if (*line)
        return json_decode<Line2F>((*line)->get());

    auto area = config.get("damageArea");
    if (!area)
        return std::unexpected(std::move(area.error()));
    auto type = config.opt<String>("damageAreaType");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (area->is_null() && !*type)
        return std::monostate{};

    auto size = area->size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (*type && **type == "line") {
        if (*size != 2)
            return std::unexpected(JsonException("DamageSource line requires two endpoints"));
        return area->as<Line2F>();
    }
    if (*type && **type != "poly")
        return std::unexpected(JsonException("Unknown DamageSource damageAreaType"));
    if (!*type && *size == 2)
        return std::unexpected(JsonException(
            "Ambiguous two-point damageArea: specify damageAreaType 'poly' or 'line'"));
    // Stored polygons already have their native winding. Only config polygons are normalized.
    auto vertices = area->as<List<Vec2F>>();
    if (!vertices)
        return std::unexpected(std::move(vertices.error()));
    return PolyF(std::move(*vertices));
}

using namespace json_fields;

constexpr auto STATUS_EFFECTS = converted(
    [](Json const& value) {
        return json_to_list<EphemeralStatusEffect>(value, json_to_ephemeral_status_effect);
    },
    [](List<EphemeralStatusEffect> const& effects) -> Json {
        return effects.transformed(json_from_ephemeral_status_effect);
    });

constexpr auto DAMAGE_REQUEST = json_schema(
    defaulted("hitType", &DamageRequest::hitType, HitType::Hit, enum_codec<HIT_TYPE_NAMES>()),
    defaulted("damageType", &DamageRequest::damageType, DamageType::Damage,
              enum_codec<DAMAGE_TYPE_NAMES>()),
    required("damage", &DamageRequest::damage),
    default_if_missing("knockbackMomentum", &DamageRequest::knockbackMomentum, Vec2F{}),
    defaulted("sourceEntityId", &DamageRequest::sourceEntityId, NULL_ENTITY_ID),
    defaulted("damageSourceKind", &DamageRequest::damageSourceKind),
    defaulted("statusEffects", &DamageRequest::statusEffects, {}, STATUS_EFFECTS));

constexpr auto DAMAGE_NOTIFICATION = json_schema(
    required("sourceEntityId", &DamageNotification::sourceEntityId),
    required("targetEntityId", &DamageNotification::targetEntityId),
    required("position", &DamageNotification::position),
    required("damageDealt", &DamageNotification::damageDealt),
    required("healthLost", &DamageNotification::healthLost),
    required("hitType", &DamageNotification::hitType, enum_codec<HIT_TYPE_NAMES>()),
    required("damageSourceKind", &DamageNotification::damageSourceKind),
    required("targetMaterialKind", &DamageNotification::targetMaterialKind));
}  // namespace

std::expected<DamageSource, StarException> DamageSource::create(Json const& config) {
    DamageSource source;
    auto dtype = config.opt<String>("damageType");
    if (!dtype)
        return std::unexpected(std::move(dtype.error()));
    source.damageType = DamageType::Damage;
    if (*dtype) {
        auto type = enum_value<DAMAGE_TYPE_NAMES>(**dtype);
        if (!type)
            return std::unexpected(std::move(type.error()));
        source.damageType = *type;
    }
    auto area = read_damage_area(config);
    if (!area)
        return std::unexpected(std::move(area.error()));
    source.damageArea = std::move(*area);
    auto damage = config.get<float>("damage");
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    source.damage = *damage;
    auto track = config.get<bool>("trackSourceEntity", true);
    if (!track)
        return std::unexpected(std::move(track.error()));
    source.trackSourceEntity = *track;
    auto id = config.get<std::int64_t>("sourceEntityId", NULL_ENTITY_ID);
    if (!id)
        return std::unexpected(std::move(id.error()));
    source.sourceEntityId = *id;
    auto teamConfig = config.opt("team");
    if (!teamConfig)
        return std::unexpected(std::move(teamConfig.error()));
    if (*teamConfig) {
        auto team = EntityDamageTeam::create(**teamConfig);
        if (!team)
            return std::unexpected(std::move(team.error()));
        source.team = *team;
    } else {
        auto name = config.get<String>("teamType", "passive");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto type = enum_value<TEAM_TYPE_NAMES>(*name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        source.team.type = *type;
        auto number = config.get<std::uint64_t>("teamNumber", 0);
        if (!number)
            return std::unexpected(std::move(number.error()));
        source.team.team = *number;
    }
    auto group = config.opt<String>("damageRepeatGroup");
    if (!group)
        return std::unexpected(std::move(group.error()));
    source.damageRepeatGroup = std::move(*group);
    auto timeout = config.opt<float>("damageRepeatTimeout");
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    source.damageRepeatTimeout = *timeout;
    auto kind = config.get<String>("damageSourceKind", "");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    source.damageSourceKind = std::move(*kind);
    auto effects = config.find("statusEffects");
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (*effects && !(*effects)->get().is_null()) {
        auto decoded = STATUS_EFFECTS.decode((*effects)->get());
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        source.statusEffects = std::move(*decoded);
    }
    auto knockback = config.get("knockback", Json(0.0f));
    if (!knockback)
        return std::unexpected(std::move(knockback.error()));
    if (knockback->is_type(Json::Type::Array)) {
        auto parsed = knockback->as<Vec2F>();
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        source.knockback = *parsed;
    } else if (!knockback->is_null()) {
        auto parsed = knockback->as<float>();
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        source.knockback = *parsed;
    }
    auto rayCheck = config.get<bool>("rayCheck", false);
    if (!rayCheck)
        return std::unexpected(std::move(rayCheck.error()));
    source.rayCheck = *rayCheck;
    return source;
}

std::expected<Json, StarException> DamageSource::to_json() const {
    Json area;
    if (std::holds_alternative<PolyF>(damageArea))
        area = json_from_polyf(std::get<PolyF>(damageArea));
    else if (std::holds_alternative<Line2F>(damageArea))
        area = json_from_line2f(std::get<Line2F>(damageArea));

    Json knockbackJson;
    if (std::holds_alternative<float>(knockback))
        knockbackJson = std::get<float>(knockback);
    else if (std::holds_alternative<Vec2F>(knockback))
        knockbackJson = json_from_vec2f(std::get<Vec2F>(knockback));

    auto typeName = enum_name<DAMAGE_TYPE_NAMES>(damageType);
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto teamJson = team.to_json();
    if (!teamJson)
        return teamJson;
    JsonObject result{{"damageType", String(*typeName)},
                      {"damageArea", std::move(area)},
                      {"damage", damage},
                      {"trackSourceEntity", trackSourceEntity},
                      {"sourceEntityId", sourceEntityId},
                      {"team", std::move(*teamJson)},
                      {"damageRepeatGroup", json_from_optional(damageRepeatGroup)},
                      {"damageRepeatTimeout", json_from_optional(damageRepeatTimeout)},
                      {"damageSourceKind", damageSourceKind},
                      {"statusEffects", STATUS_EFFECTS.encode(statusEffects)},
                      {"knockback", std::move(knockbackJson)},
                      {"rayCheck", rayCheck}};
    // Keep the legacy Lua-visible array. Only two-point shapes need a discriminator.
    if (std::holds_alternative<Line2F>(damageArea))
        result["damageAreaType"] = "line";
    else if (std::holds_alternative<PolyF>(damageArea) && std::get<PolyF>(damageArea).sides() == 2)
        result["damageAreaType"] = "poly";
    return result;
}

std::expected<bool, StarException>
DamageSource::intersects_with_poly(WorldGeometry const& geometry, PolyF const& targetPoly) const {
    if (std::holds_alternative<PolyF>(damageArea))
        return geometry.poly_intersects_poly(std::get<PolyF>(damageArea), targetPoly);
    else if (std::holds_alternative<Line2F>(damageArea))
        return geometry.line_intersects_poly(std::get<Line2F>(damageArea), targetPoly);
    else
        return false;
}

Vec2F DamageSource::RadialKnockback::momentum(WorldGeometry const& geometry, Vec2F target) const {
    return geometry.diff(target, center).normalized() * strength;
}

DamageSource::KnockbackPlan DamageSource::prepare_knockback() const {
    if (auto fixed = std::get_if<Vec2F>(&knockback))
        return *fixed;
    if (auto strength = std::get_if<float>(&knockback); strength && *strength != 0) {
        if (auto poly = std::get_if<PolyF>(&damageArea))
            return RadialKnockback{poly->center(), *strength};
        if (auto line = std::get_if<Line2F>(&damageArea))
            return vnorm(line->diff()) * *strength;
    }
    return Vec2F{};
}

DamageSource& DamageSource::translate(Vec2F const& position) {
    if (std::holds_alternative<PolyF>(damageArea))
        std::get<PolyF>(damageArea).translate(position);
    else if (std::holds_alternative<Line2F>(damageArea))
        std::get<Line2F>(damageArea).translate(position);
    return *this;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageSource const& source) {
    return ds << source.damageType << source.damageArea << source.damage << source.trackSourceEntity
              << source.sourceEntityId << source.team << source.damageRepeatGroup
              << source.damageRepeatTimeout << source.damageSourceKind << source.statusEffects
              << source.knockback << source.rayCheck;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            DamageSource& source) {
    return ds >> source.damageType >> source.damageArea >> source.damage >>
           source.trackSourceEntity >> source.sourceEntityId >> source.team >>
           source.damageRepeatGroup >> source.damageRepeatTimeout >> source.damageSourceKind >>
           source.statusEffects >> source.knockback >> source.rayCheck;
}

std::expected<DamageRequest, StarException> DamageRequest::create(Json const& v) {
    DamageRequest request;
    if (auto read = DAMAGE_REQUEST.read_into(v, request); !read)
        return std::unexpected(std::move(read.error()));
    return request;
}

std::expected<Json, StarException> DamageRequest::to_json() const {
    return DAMAGE_REQUEST.encode(*this);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageRequest const& request) {
    return ds << request.hitType << request.damageType << request.damage
              << request.knockbackMomentum << request.sourceEntityId << request.damageSourceKind
              << request.statusEffects;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageRequest& request) {
    return ds >> request.hitType >> request.damageType >> request.damage >>
           request.knockbackMomentum >> request.sourceEntityId >> request.damageSourceKind >>
           request.statusEffects;
}

std::expected<DamageNotification, StarException> DamageNotification::create(Json const& v) {
    DamageNotification notification;
    if (auto read = DAMAGE_NOTIFICATION.read_into(v, notification); !read)
        return std::unexpected(std::move(read.error()));
    return notification;
}

std::expected<Json, StarException> DamageNotification::to_json() const {
    return DAMAGE_NOTIFICATION.encode(*this);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageNotification const& notification) {
    if (auto source = ds.viwrite(notification.sourceEntityId); !source)
        return std::unexpected(std::move(source.error()));
    if (auto target = ds.viwrite(notification.targetEntityId); !target)
        return std::unexpected(std::move(target.error()));
    if (auto x = ds.vfwrite(notification.position[0], 0.01f); !x)
        return std::unexpected(std::move(x.error()));
    if (auto y = ds.vfwrite(notification.position[1], 0.01f); !y)
        return std::unexpected(std::move(y.error()));
    return ds << notification.damageDealt << notification.healthLost << notification.hitType
              << notification.damageSourceKind << notification.targetMaterialKind;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageNotification& notification) {
    if (auto source = ds.viread(notification.sourceEntityId); !source)
        return std::unexpected(std::move(source.error()));
    if (auto target = ds.viread(notification.targetEntityId); !target)
        return std::unexpected(std::move(target.error()));
    if (auto x = ds.vfread(notification.position[0], 0.01f); !x)
        return std::unexpected(std::move(x.error()));
    if (auto y = ds.vfread(notification.position[1], 0.01f); !y)
        return std::unexpected(std::move(y.error()));
    return ds >> notification.damageDealt >> notification.healthLost >> notification.hitType >>
           notification.damageSourceKind >> notification.targetMaterialKind;
}

}  // namespace Star
