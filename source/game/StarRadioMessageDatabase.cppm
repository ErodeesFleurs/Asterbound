module;

import std;
import star.string;
import star.format;
import star.json;

namespace Star {

class Assets;

struct RadioMessageDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "RadioMessageDatabaseException";
    }
};
using RadioMessageDatabaseException = StarError<RadioMessageDatabaseExceptionTag, StarException>;

enum class RadioMessageType { Generic, Mission, Quest, Tutorial };

struct RadioMessage {
    String messageId;
    RadioMessageType type;
    bool unique;
    bool important;
    String text;
    String senderName;
    String portraitImage;
    int portraitFrames;
    float portraitSpeed;
    float textSpeed;
    float persistTime;
    String chatterSound;
};

struct RadioMessageDefinition {
    // Break the default-construction trait cycle in the recursive StringMap members.
    RadioMessageDefinition() = default;

    RadioMessage payload;

    StringMap<RadioMessageDefinition> speciesAiMessage;
    StringMap<RadioMessageDefinition> speciesMessage;
};

class RadioMessageDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<RadioMessageDatabase>, StarException>
    create(Assets const& assets);

    [[nodiscard]] std::expected<RadioMessage, StarException>
    resolve_radio_message(Json const& config, String const& shipSpecies,
                          String const& playerSpecies) const;
    [[nodiscard]] std::expected<void, StarException>
    validate_radio_message(Json const& config) const;
private:
    explicit RadioMessageDatabase(Json defaults);

    [[nodiscard]] std::expected<std::reference_wrapper<RadioMessageDefinition const>, StarException>
    find_radio_message_(Json const& name) const;
    [[nodiscard]] std::expected<void, StarException> parse_radio_message_(
        Json const& config, Json const& defaults,
        std::optional<std::reference_wrapper<String const>> messageId,
        std::optional<std::reference_wrapper<RadioMessageDefinition>> output) const;

    Json defaults_;
    Json inheritedDefaults_;
    StringMap<RadioMessageDefinition> radioMessages_;
};

}  // namespace Star

export module star.radio_message_database;

export namespace Star {
using ::Star::RadioMessageDatabaseExceptionTag;
using ::Star::RadioMessageDatabaseException;
using ::Star::RadioMessageType;
using ::Star::RadioMessage;
using ::Star::RadioMessageDefinition;
using ::Star::RadioMessageDatabase;
}  // namespace Star
