import star.json;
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
        return json_to_polyf((*poly)->get());
    auto line = config.find("line");
    if (!line)
        return std::unexpected(std::move(line.error()));
    if (*line)
        return json_to_line2f((*line)->get());

    auto area = config.get("damageArea");
    if (!area)
        return std::unexpected(std::move(area.error()));
    auto type = config.opt_string("damageAreaType");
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
        return json_to_line2f(*area);
    }
    if (*type && **type != "poly")
        return std::unexpected(JsonException("Unknown DamageSource damageAreaType"));
    if (!*type && *size == 2)
        return std::unexpected(JsonException(
            "Ambiguous two-point damageArea: specify damageAreaType 'poly' or 'line'"));
    // Stored polygons already have their native winding. Only config polygons are normalized.
    auto vertices = json_to_list<Vec2F>(*area, json_to_vec2f);
    if (!vertices)
        return std::unexpected(std::move(vertices.error()));
    return PolyF(std::move(*vertices));
}

std::expected<List<EphemeralStatusEffect>, StarException> read_status_effects(Json const& config) {
    auto effects = config.find("statusEffects");
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (!*effects || (*effects)->get().is_null())
        return List<EphemeralStatusEffect>{};
    return json_to_list<EphemeralStatusEffect>((*effects)->get(), json_to_ephemeral_status_effect);
}
}  // namespace

std::expected<DamageSource, StarException> DamageSource::create(Json const& config) {
    DamageSource source;
    auto dtype = config.opt_string("damageType");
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
    auto damage = config.get_float("damage");
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    source.damage = *damage;
    auto track = config.get_bool("trackSourceEntity", true);
    if (!track)
        return std::unexpected(std::move(track.error()));
    source.trackSourceEntity = *track;
    auto id = config.get_int("sourceEntityId", NULL_ENTITY_ID);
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
        auto name = config.get_string("teamType", "passive");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto type = enum_value<TEAM_TYPE_NAMES>(*name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        source.team.type = *type;
        auto number = config.get_uint("teamNumber", 0);
        if (!number)
            return std::unexpected(std::move(number.error()));
        source.team.team = *number;
    }
    auto group = config.opt_string("damageRepeatGroup");
    if (!group)
        return std::unexpected(std::move(group.error()));
    source.damageRepeatGroup = std::move(*group);
    auto timeout = config.opt_float("damageRepeatTimeout");
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    source.damageRepeatTimeout = *timeout;
    auto kind = config.get_string("damageSourceKind", "");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    source.damageSourceKind = std::move(*kind);
    auto effects = read_status_effects(config);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    source.statusEffects = std::move(*effects);
    auto knockback = config.get("knockback", Json(0.0f));
    if (!knockback)
        return std::unexpected(std::move(knockback.error()));
    if (knockback->is_type(Json::Type::Array)) {
        auto parsed = json_to_vec2f(*knockback);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        source.knockback = *parsed;
    } else if (!knockback->is_null()) {
        auto parsed = knockback->to_float();
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        source.knockback = *parsed;
    }
    auto rayCheck = config.get_bool("rayCheck", false);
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
        return std::unexpected(std::move(teamJson.error()));
    JsonObject result{{"damageType", String(*typeName)},
                      {"damageArea", std::move(area)},
                      {"damage", damage},
                      {"trackSourceEntity", trackSourceEntity},
                      {"sourceEntityId", sourceEntityId},
                      {"team", std::move(*teamJson)},
                      {"damageRepeatGroup", json_from_optional(damageRepeatGroup)},
                      {"damageRepeatTimeout", json_from_optional(damageRepeatTimeout)},
                      {"damageSourceKind", damageSourceKind},
                      {"statusEffects",
                       statusEffects.transformed(json_from_ephemeral_status_effect)},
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

Vec2F DamageSource::knockback_momentum(WorldGeometry const& worldGeometry,
                                       Vec2F const& targetCenter) const {
    if (std::holds_alternative<Vec2F>(knockback)) {
        return std::get<Vec2F>(knockback);
    } else if (std::holds_alternative<float>(knockback)) {
        float strength = std::get<float>(knockback);
        if (strength != 0) {
            if (std::holds_alternative<PolyF>(damageArea))
                return worldGeometry.diff(targetCenter, std::get<PolyF>(damageArea).center())
                           .normalized() *
                       strength;
            else if (std::holds_alternative<Line2F>(damageArea))
                return vnorm(std::get<Line2F>(damageArea).diff()) * strength;
        }
    }

    return Vec2F();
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
    auto hitName = v.get_string("hitType", "hit");
    if (!hitName)
        return std::unexpected(std::move(hitName.error()));
    auto hit = enum_value<HIT_TYPE_NAMES>(*hitName);
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    request.hitType = *hit;
    auto typeName = v.get_string("damageType", "damage");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = enum_value<DAMAGE_TYPE_NAMES>(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    request.damageType = *type;
    auto damage = v.get_float("damage");
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    request.damage = *damage;
    auto momentumJson = v.get("knockbackMomentum", JsonArray{0, 0});
    if (!momentumJson)
        return std::unexpected(std::move(momentumJson.error()));
    auto momentum = json_to_vec2f(*momentumJson);
    if (!momentum)
        return std::unexpected(std::move(momentum.error()));
    request.knockbackMomentum = *momentum;
    auto id = v.get_int("sourceEntityId", NULL_ENTITY_ID);
    if (!id)
        return std::unexpected(std::move(id.error()));
    request.sourceEntityId = *id;
    auto kind = v.get_string("damageSourceKind", "");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    request.damageSourceKind = std::move(*kind);
    auto effects = read_status_effects(v);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    request.statusEffects = std::move(*effects);
    return request;
}

std::expected<Json, StarException> DamageRequest::to_json() const {
    auto hit = enum_name<HIT_TYPE_NAMES>(hitType);
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    auto type = enum_name<DAMAGE_TYPE_NAMES>(damageType);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return JsonObject{{"hitType", String(*hit)},
                      {"damageType", String(*type)},
                      {"damage", damage},
                      {"knockbackMomentum", json_from_vec2f(knockbackMomentum)},
                      {"sourceEntityId", sourceEntityId},
                      {"damageSourceKind", damageSourceKind},
                      {"statusEffects",
                       statusEffects.transformed(json_from_ephemeral_status_effect)}};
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
    auto source = v.get_int("sourceEntityId");
    if (!source)
        return std::unexpected(std::move(source.error()));
    notification.sourceEntityId = *source;
    auto target = v.get_int("targetEntityId");
    if (!target)
        return std::unexpected(std::move(target.error()));
    notification.targetEntityId = *target;
    auto positionJson = v.get("position");
    if (!positionJson)
        return std::unexpected(std::move(positionJson.error()));
    auto position = json_to_vec2f(*positionJson);
    if (!position)
        return std::unexpected(std::move(position.error()));
    notification.position = *position;
    auto damage = v.get_float("damageDealt");
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    notification.damageDealt = *damage;
    auto health = v.get_float("healthLost");
    if (!health)
        return std::unexpected(std::move(health.error()));
    notification.healthLost = *health;
    auto hitName = v.get_string("hitType");
    if (!hitName)
        return std::unexpected(std::move(hitName.error()));
    auto hit = enum_value<HIT_TYPE_NAMES>(*hitName);
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    notification.hitType = *hit;
    auto sourceKind = v.get_string("damageSourceKind");
    if (!sourceKind)
        return std::unexpected(std::move(sourceKind.error()));
    notification.damageSourceKind = std::move(*sourceKind);
    auto material = v.get_string("targetMaterialKind");
    if (!material)
        return std::unexpected(std::move(material.error()));
    notification.targetMaterialKind = std::move(*material);
    return notification;
}

std::expected<Json, StarException> DamageNotification::to_json() const {
    auto hit = enum_name<HIT_TYPE_NAMES>(hitType);
    if (!hit)
        return std::unexpected(std::move(hit.error()));
    return JsonObject{{"sourceEntityId", sourceEntityId},
                      {"targetEntityId", targetEntityId},
                      {"position", json_from_vec2f(position)},
                      {"damageDealt", damageDealt},
                      {"healthLost", healthLost},
                      {"hitType", String(*hit)},
                      {"damageSourceKind", damageSourceKind},
                      {"targetMaterialKind", targetMaterialKind}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DamageNotification const& notification) {
    auto source = ds.viwrite(notification.sourceEntityId);
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto target = ds.viwrite(notification.targetEntityId);
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto x = ds.vfwrite(notification.position[0], 0.01f);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = ds.vfwrite(notification.position[1], 0.01f);
    if (!y)
        return std::unexpected(std::move(y.error()));
    return ds << notification.damageDealt << notification.healthLost << notification.hitType
              << notification.damageSourceKind << notification.targetMaterialKind;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DamageNotification& notification) {
    auto source = ds.viread(notification.sourceEntityId);
    if (!source)
        return std::unexpected(std::move(source.error()));
    auto target = ds.viread(notification.targetEntityId);
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto x = ds.vfread(notification.position[0], 0.01f);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = ds.vfread(notification.position[1], 0.01f);
    if (!y)
        return std::unexpected(std::move(y.error()));
    return ds >> notification.damageDealt >> notification.healthLost >> notification.hitType >>
           notification.damageSourceKind >> notification.targetMaterialKind;
}

}  // namespace Star
