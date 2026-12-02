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
    String templateId;
    String title;
    String text;
    String completionText;
    String failureText;
    StringMap<ParameterExample> parameterExamples;
    Vec2U moneyRange;
    List<List<ItemDescriptor>> rewards;
    List<String> rewardParameters;
    std::optional<String> completionCinema;
    bool canBeAbandoned;
    // Whether the quest is cleared from the quest log when it is
    // completed/failed.
    bool ephemeral;
    // determine whether to show the quest in the quest log
    bool showInLog;
    // whether to show the quest accept, quest complete, and/or quest fail popups
    bool showAcceptDialog;
    bool showCompleteDialog;
    bool showFailDialog;
    // main quests are listed separately in the quest log
    bool mainQuest;
    // hide from log when the quest server uuid doesn't match the current client context server uuid
    bool hideCrossServer;
    String questGiverIndicator;
    String questReceiverIndicator;

    List<String> prerequisiteQuests;
    std::optional<unsigned> requiredShipLevel;
    List<ItemDescriptor> requiredItems;

    unsigned updateDelta;
    std::optional<String> script;
    Json scriptConfig;

    std::optional<String> newQuestGuiConfig;
    std::optional<String> questCompleteGuiConfig;
    std::optional<String> questFailedGuiConfig;
};

// Stores the published templates for one asset generation.
class QuestTemplateDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    using TemplateMap = StringMap<std::shared_ptr<QuestTemplate const>>;
public:
    explicit QuestTemplateDatabase(ConstructionKey, Logger& logger) : logger_(logger) {}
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
    lookup_template_(String const& id) const;

    Logger& logger_;
    TemplateMap templates_;
};

}  // namespace Star

export module star.quest_template_database;

export namespace Star {
using ::Star::QuestTemplate;
using ::Star::QuestTemplateDatabase;
}  // namespace Star
