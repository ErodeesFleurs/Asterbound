module;

import std;
import star.string;
import star.format;
import star.json;

namespace Star {

class Root;

struct RadioMessageDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "RadioMessageDatabaseException";
    }
};
using RadioMessageDatabaseException = StarError<RadioMessageDatabaseExceptionTag, StarException>;

enum class RadioMessageType { Generic, Mission, Quest, Tutorial };

struct RadioMessage {
    String message_id;
    RadioMessageType type;
    bool unique;
    bool important;
    String text;
    String sender_name;
    String portrait_image;
    int portrait_frames;
    float portrait_speed;
    float text_speed;
    float persist_time;
    String chatter_sound;
};

struct RadioMessageDefinition {
    // Break the default-construction trait cycle in the recursive StringMap members.
    RadioMessageDefinition() = default;

    RadioMessage payload;

    StringMap<RadioMessageDefinition> species_ai_message;
    StringMap<RadioMessageDefinition> species_message;
};

class RadioMessageDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<RadioMessageDatabase>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<RadioMessage, StarException>
    resolve_radio_message(Json const& config, String const& ship_species,
                          String const& player_species) const;
    [[nodiscard]] std::expected<void, StarException>
    validate_radio_message(Json const& config) const;
private:
    explicit RadioMessageDatabase(Json defaults);

    [[nodiscard]] std::expected<std::reference_wrapper<RadioMessageDefinition const>, StarException>
    find_radio_message(Json const& name) const;
    [[nodiscard]] std::expected<void, StarException>
    parse_radio_message(Json const& config, Json const& defaults,
                        std::optional<std::reference_wrapper<String const>> message_id,
                        std::optional<std::reference_wrapper<RadioMessageDefinition>> output) const;

    Json m_defaults;
    Json m_inherited_defaults;
    StringMap<RadioMessageDefinition> m_radio_messages;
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
