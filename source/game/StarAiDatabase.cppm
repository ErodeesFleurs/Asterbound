module;
import std;
import star.ai_types;
import star.animation;
import star.format;
import star.json;
import star.map;
import star.resource_graph;
import star.string;

namespace Star {

class Root;

class AiDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    AiDatabase(ConstructionKey, Animation&& staticAnimation, Animation&& scanlineAnimation);
    [[nodiscard]] static std::expected<std::shared_ptr<AiDatabase>, StarException>
    create(ResourceInputs<AiDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::reference_wrapper<AiMission const>, StarException>
    mission(String const& missionName) const;
    [[nodiscard]] AiSpeciesMissionText const& mission_text(AiMission const& mission,
                                                           String const& species) const;

    [[nodiscard]] std::expected<AiSpeech, StarException> ship_status(unsigned shipLevel) const;
    AiSpeech no_missions_speech() const;
    AiSpeech no_crew_speech() const;

    [[nodiscard]] std::expected<String, StarException>
    portrait_image(String const& species, String const& frame = "idle.0") const;
    [[nodiscard]] std::expected<Animation, StarException>
    animation(String const& species, String const& animationName) const;
    [[nodiscard]] std::expected<Animation, StarException>
    static_animation(String const& species) const;
    Animation scanline_animation() const;

    float characters_per_second() const;
    String default_animation() const;
private:
    struct AiAnimationConfig {
        AiAnimationConfig(Animation&& staticAnimation, Animation&& scanlineAnimation)
            : staticAnimation(std::move(staticAnimation)),
              scanlineAnimation(std::move(scanlineAnimation)) {}

        StringMap<Animation> aiAnimations;
        String defaultAnimation;
        float charactersPerSecond;

        Animation staticAnimation;
        float staticOpacity;

        Animation scanlineAnimation;
        float scanlineOpacity;
    };

    struct AiSpeciesParameters {
        String aiFrames;
        String portraitFrames;
        String staticFrames;
    };

    [[nodiscard]] static std::expected<AiSpeech, StarException> parse_speech_(Json const& v);
    [[nodiscard]] static std::expected<AiSpeciesParameters, StarException>
    parse_species_parameters_(Json const& vm);

    [[nodiscard]] static std::expected<AiSpeciesMissionText, StarException>
    parse_species_mission_text_(Json const& vm);
    [[nodiscard]] static std::expected<AiMission, StarException> parse_mission_(Json const& vm);

    StringMap<AiMission> missions_;
    StringMap<AiSpeciesParameters> speciesParameters_;
    Map<unsigned, AiSpeech> shipStatus_;
    AiSpeech noMissionsSpeech_;
    AiSpeech noCrewSpeech_;

    AiAnimationConfig animationConfig_;
};

}  // namespace Star

export module star.ai_database;

export namespace Star {
using ::Star::AiDatabase;
}
