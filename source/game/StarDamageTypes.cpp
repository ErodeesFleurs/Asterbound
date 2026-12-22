import std;
import star.json;
import star.string;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.damage_types;
import star.format;

namespace Star {

EntityDamageTeam::EntityDamageTeam(TeamType type, TeamNumber team) : type(type), team(team) {}

std::expected<EntityDamageTeam, StarException> EntityDamageTeam::create(Json const& json) {
    auto name = json.get<String>("type");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto type = enum_value<TEAM_TYPE_NAMES>(*name);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto team = json.get<std::uint64_t>("team", 0);
    if (!team)
        return std::unexpected(std::move(team.error()));
    return EntityDamageTeam(*type, *team);
}

std::expected<Json, StarException> EntityDamageTeam::to_json() const {
    auto name = enum_name<TEAM_TYPE_NAMES>(type);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return JsonObject{{"type", String(*name)}, {"team", team}};
}

bool EntityDamageTeam::can_damage(EntityDamageTeam victim, bool victimIsSelf) const {
    using enum TeamType;
    if (victimIsSelf)
        return type == Indiscriminate;

    bool const alliedTargets = victim.type == Enemy || victim.type == Passive ||
                               victim.type == Environment || victim.type == Indiscriminate;
    bool const environmentTargets =
        victim.type == Friendly || victim.type == PVP || victim.type == Indiscriminate;
    switch (type) {
        case Friendly:
        case Assistant:
            return alliedTargets;
        case PVP:
            return alliedTargets || (victim.type == PVP && (team == 0 || team != victim.team));
        case Enemy:
            return environmentTargets || (victim.type == Enemy && team != victim.team);
        case Environment:
            return environmentTargets;
        case Indiscriminate:
            return alliedTargets || environmentTargets;
        default:
            return false;
    }
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, EntityDamageTeam const& team) {
    auto result = ds << team.type << team.team;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, EntityDamageTeam& team) {
    auto result = ds >> team.type >> team.team;
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

}  // namespace Star
