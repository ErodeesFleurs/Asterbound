module;
import std;
import star.string;
import star.format;
import star.json;
import star.ordered_set;

namespace Star {

struct AiExceptionTag {
    static constexpr std::string_view name() {
        return "AiException";
    }
};
using AiException = StarError<AiExceptionTag, StarException>;

struct AiSpeech {
    String animation;
    String text;
    float speedModifier;
};

struct AiState {
    [[nodiscard]] static std::expected<AiState, StarException> create(Json const& config);

    Json to_json() const;

    OrderedHashSet<String> availableMissions;
    OrderedHashSet<String> completedMissions;
};

struct AiSpeciesMissionText {
    String buttonText;
    String repeatButtonText;
    AiSpeech selectSpeech;
};

struct AiMission {
    String missionName;
    String missionUniqueWorld;
    std::optional<String> warpAnimation;
    std::optional<bool> warpDeploy;
    String icon;
    StringMap<AiSpeciesMissionText> speciesText;
};

}  // namespace Star

export module star.ai_types;

export namespace Star {
using ::Star::AiExceptionTag;
using ::Star::AiException;
using ::Star::AiSpeech;
using ::Star::AiState;
using ::Star::AiSpeciesMissionText;
using ::Star::AiMission;
}  // namespace Star
