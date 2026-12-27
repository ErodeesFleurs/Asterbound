import std;
import star.ai_types;
import star.format;
import star.json;
import star.json_extra;
import star.json_schema;
import star.json_value_codec;
import star.ordered_set;
import star.string;

namespace Star {

namespace {
constexpr auto MISSIONS = json_fields::converted(
    [](Json const& value) {
        return json_to_set<OrderedHashSet<String>>(value, json_decode<String>);
    },
    [](OrderedHashSet<String> const& missions) -> Json {
        JsonArray result;
        result.reserve(missions.size());
        for (auto const& mission : missions)
            result.emplace_back(mission);
        return result;
    });

constexpr auto AI_STATE = json_schema(
    json_fields::if_present("availableMissions", &AiState::availableMissions, MISSIONS),
    json_fields::if_present("completedMissions", &AiState::completedMissions, MISSIONS));
}  // namespace

std::expected<AiState, StarException> AiState::create(Json const& config) {
    AiState state;
    if (auto read = AI_STATE.read_into(config, state); !read)
        return std::unexpected(std::move(read.error()));
    return state;
}

Json AiState::to_json() const {
    return AI_STATE.encode_infallible(*this);
}

}  // namespace Star
