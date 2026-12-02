module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.item_descriptor;
import star.vector;

namespace Star {

class Assets;
class Logger;

// Used to check quest prerequisites and to instantiate quests.
class QuestTemplate {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    struct ParameterExample {
        String type;
        Json example;
    };

    explicit QuestTemplate(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<QuestTemplate const>, StarException>
    create(Json const& config);

    Json config;
    String template_id;
    String title;
    String text;
    String completion_text;
    String failure_text;
    StringMap<ParameterExample> parameter_examples;
    Vec2U money_range;
    List<List<ItemDescriptor>> rewards;
    List<String> reward_parameters;
    std::optional<String> completion_cinema;
    bool can_be_abandoned;
    // Whether the quest is cleared from the quest log when it is
    // completed/failed.
    bool ephemeral;
    // determine whether to show the quest in the quest log
    bool show_in_log;
    // whether to show the quest accept, quest complete, and/or quest fail popups
    bool show_accept_dialog;
    bool show_complete_dialog;
    bool show_fail_dialog;
    // main quests are listed separately in the quest log
    bool main_quest;
    // hide from log when the quest server uuid doesn't match the current client context server uuid
    bool hide_cross_server;
    String quest_giver_indicator;
    String quest_receiver_indicator;

    List<String> prerequisite_quests;
    std::optional<unsigned> required_ship_level;
    List<ItemDescriptor> required_items;

    unsigned update_delta;
    std::optional<String> script;
    Json script_config;

    std::optional<String> new_quest_gui_config;
    std::optional<String> quest_complete_gui_config;
    std::optional<String> quest_failed_gui_config;
};

// Stores the published templates for one asset generation.
class QuestTemplateDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    using TemplateMap = StringMap<std::shared_ptr<QuestTemplate const>>;
public:
    explicit QuestTemplateDatabase(ConstructionKey, Logger& logger) : m_logger(logger) {}
    [[nodiscard]] static std::expected<std::shared_ptr<QuestTemplateDatabase>, StarException>
    create(Assets const& assets, Logger& logger);

    // A missing template is logged and returned as a null handle.
    [[nodiscard]] std::expected<std::shared_ptr<QuestTemplate const>, StarException>
    quest_template(String const& id) const;

    // Synchronous borrow: keep this database generation alive for the entire use.
    // A missing template is logged and returned as an empty optional.
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<QuestTemplate const>>,
                                StarException>
    find_quest_template(String const& id) const&;
    std::expected<std::optional<std::reference_wrapper<QuestTemplate const>>, StarException>
    find_quest_template(String const&) const&& = delete;
private:
    [[nodiscard]] std::expected<TemplateMap::const_iterator, StarException>
    lookup_template(String const& id) const;

    Logger& m_logger;
    TemplateMap m_templates;
};

}  // namespace Star

export module star.quest_template_database;

export namespace Star {
using ::Star::QuestTemplate;
using ::Star::QuestTemplateDatabase;
}  // namespace Star
