import std;
import star.json;
import star.json_schema;
import star.data_stream;
import star.game_types;
import star.damage_types;
import star.format;

namespace Star {

namespace {
using namespace json_fields;

constexpr auto DAMAGE_TEAM = json_schema(
    required("type", &EntityDamageTeam::type, enum_codec<TEAM_TYPE_NAMES>()),
    defaulted("team", &EntityDamageTeam::team, 0,
              converted([](Json const& value) -> std::expected<TeamNumber, StarException> {
                  return value.as<std::uint64_t>();
              }, [](TeamNumber number) { return Json(number); })));
}  // namespace

EntityDamageTeam::EntityDamageTeam(TeamType type, TeamNumber team) : type(type), team(team) {}

std::expected<EntityDamageTeam, StarException> EntityDamageTeam::create(Json const& json) {
    EntityDamageTeam team;
    if (auto read = DAMAGE_TEAM.read_into(json, team); !read)
        return std::unexpected(std::move(read.error()));
    return team;
}

std::expected<Json, StarException> EntityDamageTeam::to_json() const {
    return DAMAGE_TEAM.encode(*this);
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
    if (auto result = ds << team.type << team.team; !result)
        return result;
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, EntityDamageTeam& team) {
    if (auto result = ds >> team.type >> team.team; !result)
        return result;
    return std::ref(ds);
}

}  // namespace Star
