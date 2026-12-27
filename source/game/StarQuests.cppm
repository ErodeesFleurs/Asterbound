module;
import std;
import star.bi_map;
import star.drawable;
import star.format;
import star.game_types;
import star.item_descriptor;
import star.json;
import star.list;
import star.lua;
import star.lua_actor_movement_component;
import star.message_types;
import star.quest_descriptor;
import star.set;
import star.string;
import star.system_world;
import star.uuid;
import star.vector;
import star.warping;

namespace Star {

class Root;

class Player;
class UniverseClient;
class QuestTemplate;
class QuestTemplateDatabase;
class VersioningDatabase;
class World;
class Entity;

enum class QuestState {
    // New - being set up and quest hasn't been offered yet (or was offered and declined)
    New,
    // Offer - waiting on the player to accept or decline the quest
    Offer,
    // Active - the quest was accepted and is in progress
    Active,
    // Complete - the quest finished successfully
    Complete,
    // Failed - the quest finished unsuccessfully or the player abandoned it
    Failed
};
inline constexpr auto QUEST_STATE_NAMES =
    sorted_enum_names(std::to_array<std::pair<QuestState, std::string_view>>({
        {QuestState::New, "New"},
        {QuestState::Offer, "Offer"},
        {QuestState::Active, "Active"},
        {QuestState::Complete, "Complete"},
        {QuestState::Failed, "Failed"},
    }));

class Quest {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit Quest(ConstructionKey, Root& root);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    create(Root& root, QuestArcDescriptor arc, std::size_t arcPos, Player& player);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    disk_load(Root& root, Json const& record);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    [[nodiscard]] std::expected<std::shared_ptr<QuestTemplate const>, StarException>
    get_template() const;

    [[nodiscard]] std::expected<void, StarException>
    init(Player& player, World& world,
         std::optional<std::reference_wrapper<UniverseClient>> client);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool localMessage,
                                                        JsonArray const& args = {});
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException>
    call_script(String const& func, LuaVariadic<LuaValue> const& args);
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    [[nodiscard]] std::expected<void, StarException> offer();
    [[nodiscard]] std::expected<void, StarException> decline_offer();
    [[nodiscard]] std::expected<void, StarException> cancel_offer();
    [[nodiscard]] std::expected<void, StarException> start();
    // A pending completion resumes at its first unconfirmed delivery stage;
    // the original follow-up decision is retained.
    [[nodiscard]] std::expected<void, StarException>
    complete(std::optional<std::size_t> followupIndex = {});
    [[nodiscard]] std::expected<void, StarException> fail();
    [[nodiscard]] std::expected<void, StarException> abandon();

    [[nodiscard]] std::expected<bool, StarException> interact_with_entity(EntityId entity);

    // The generated ID for this instance of the quest with these specific
    // parameters. Multiple players iin a universe may have quests with the same
    // questId if the the source of the quest was the same.
    String const& quest_id() const;
    // The ID of the template this quest was created from
    String const& template_id() const;

    StringMap<QuestParam> const& parameters() const;

    QuestState state() const;
    std::uint64_t state_revision() const {
        return stateRevision_;
    }

    // Whether to show the Complete / Failed dialog
    bool show_dialog() const;
    void set_dialog_shown();

    [[nodiscard]] std::expected<void, StarException>
    set_entity_parameter(String const& paramName, std::shared_ptr<Entity const> const& entity);
    void set_parameter(String const& paramName, QuestParam const& paramValue);

    using PortraitRef = std::optional<std::reference_wrapper<List<Drawable> const>>;
    [[nodiscard]] PortraitRef portrait(String const& portraitName) const&;
    PortraitRef portrait(String const&) const&& = delete;
    std::optional<String> portrait_title(String const& portraitName) const;

    QuestDescriptor const& quest_descriptor() const;
    QuestArcDescriptor const& quest_arc_descriptor() const;
    std::size_t quest_arc_position() const;

    std::optional<WorldId> const& world_id() const&;
    std::optional<WorldId> const& world_id() const&& = delete;
    std::optional<std::pair<Vec3I, SystemLocation>> location() const;
    std::optional<Uuid> server_uuid() const;
    void set_world_id(std::optional<WorldId> worldId);
    void set_location(std::optional<std::pair<Vec3I, SystemLocation>> location);
    void set_server_uuid(std::optional<Uuid> serverUuid);

    String title() const;
    String text() const;
    String completion_text() const;
    String failure_text() const;

    std::size_t money() const;
    List<std::shared_ptr<Item const>> const& rewards() const;
    std::uint64_t presentation_revision() const;
    std::uint64_t portrait_revision() const;
    std::uint64_t rewards_revision() const;

    // The time when this quest last changed state (active/completed/failed)
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
    last_updated_on() const;
    bool unread() const;
    void mark_as_read();
    bool can_turn_in() const;

    [[nodiscard]] std::expected<String, StarException> quest_giver_indicator() const;
    [[nodiscard]] std::expected<String, StarException> quest_receiver_indicator() const;

    // The String returned by this method is an image path, not a reference to a configured indicator
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    custom_indicator(std::shared_ptr<Entity> const& entity) const;

    std::optional<JsonArray> const& objective_list() const;
    std::optional<float> progress() const;
    std::optional<float> compass_direction() const;

    void set_objective_list(std::optional<JsonArray> const& objectiveList);
    void set_progress(std::optional<float> const& progress);
    void set_compass_direction(std::optional<float> const& compassDirection);

    [[nodiscard]] std::expected<std::optional<String>, StarException> completion_cinema() const;
    [[nodiscard]] std::expected<bool, StarException> can_be_abandoned() const;
    bool ephemeral() const;
    bool show_in_log() const;
    bool show_accept_dialog() const;
    bool show_complete_dialog() const;
    bool show_fail_dialog() const;
    bool main_quest() const;
    bool hide_cross_server() const;
private:
    friend class QuestManager;
    struct DiskFields;
    friend std::expected<std::shared_ptr<Quest>, StarException>
    create_preview_quest(Root& root, String const& templateId, String const& position,
                         String const& questGiverSpecies, Player& player);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    create_from_arc_(Root& root, std::shared_ptr<QuestArcDescriptor const> arc, std::size_t arcPos,
                     Player& player,
                     std::optional<std::reference_wrapper<Json const>> portrait = {});
    void detach_player_();
    [[nodiscard]] std::expected<void, StarException> prepare_offer_(QuestState target);
    [[nodiscard]] std::expected<void, StarException> dispatch_offer_(QuestState target);
    [[nodiscard]] std::expected<void, StarException> dismiss_offer_(bool declined);
    [[nodiscard]] std::expected<void, StarException> finish_failure_(bool abandoned);
    [[nodiscard]] std::expected<void, StarException>
    finish_terminal_script_(std::expected<std::optional<LuaValue>, StarException> result);
    struct IndicatorDefaults {
        String tracked;
        String untracked;
    };

    struct DiskCatalogs {
        VersioningDatabase const& versions;
        QuestTemplateDatabase const& templates;
        std::optional<IndicatorDefaults> indicatorDefaults{};
    };
    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    disk_load_(Root& root, Json const& record,
               std::optional<std::reference_wrapper<DiskCatalogs>> catalogs);
    [[nodiscard]] static std::expected<IndicatorDefaults, StarException>
    load_indicator_defaults_(Root& root,
                             std::optional<std::reference_wrapper<DiskCatalogs>> catalogs = {});
    Root& root_;
    struct DisplayParameters {
        static DisplayParameters from_template(QuestTemplate const& config);

        bool ephemeral;
        bool showInLog;
        bool showAcceptDialog;
        bool showCompleteDialog;
        bool showFailDialog;
        bool mainQuest;
        bool hideCrossServer;
    };

    void set_state_(QuestState state);

    [[nodiscard]] std::expected<void, StarException> init_script_();
    [[nodiscard]] std::expected<void, StarException> init_script_bindings_();
    [[nodiscard]] std::expected<void, StarException> uninit_script_();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_quest_callbacks_(Player& player);

    [[nodiscard]] std::expected<void, StarException>
    set_entity_parameter_(String const& paramName, Entity const& entity,
                          std::optional<std::reference_wrapper<Json const>> fullPortrait = {});
    [[nodiscard]] std::expected<void, StarException> add_reward_(ItemDescriptor const& reward);

    String const& default_custom_indicator_() const;

    std::optional<std::reference_wrapper<Player>> player_;
    std::optional<std::reference_wrapper<World>> world_;
    std::optional<std::reference_wrapper<UniverseClient>> client_;

    QuestState state_;
    bool inited_;
    bool showDialog_;
    // The Lua-visible Complete state is published before questComplete. This
    // journal is present until delivery and follow-up publication are settled.
    struct CompletionProgress {
        std::size_t followupIndex = 0;
        std::size_t nextReward = 0;
        bool moneyDelivered = false;
        std::optional<ItemDescriptor> spill;
        // Arbitrary callbacks and partial pickup failures have no safe replay.
        std::optional<String> blocked;
    };
    std::optional<CompletionProgress> completion_;
    bool terminalInFlight_ = false;
    bool acceptCompletionRewards_ = false;

    std::shared_ptr<QuestArcDescriptor const> arc_;
    std::size_t arcPos_;
    StringMap<QuestParam> parameters_;
    DisplayParameters displayParameters_;
    std::optional<WorldId> worldId_;
    std::optional<std::pair<Vec3I, SystemLocation>> location_;
    std::optional<Uuid> serverUuid_;
    std::size_t money_;
    List<std::shared_ptr<Item const>> rewards_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastUpdatedOn_;
    bool unread_;
    bool canTurnIn_;
    StringSet indicators_;

    IndicatorDefaults indicatorDefaults_;

    String title_;
    String text_;
    String completionText_;
    String failureText_;
    StringMap<List<Drawable>> portraits_;
    StringMap<String> portraitTitles_;

    std::uint64_t presentationRevision_;
    std::uint64_t portraitRevision_;
    std::uint64_t rewardsRevision_;
    std::uint64_t stateRevision_;

    std::optional<JsonArray> objectiveList_;
    std::optional<float> progress_;
    std::optional<float> compassDirection_;

    LuaActionScript scriptComponent_;
};

// Create an instance of Quest for a specific template with all the parameters filled
// in with examples. Doesn't necessarily make a valid quest that can be completed, since
// its purpose is for previewing dialogs only.
[[nodiscard]] std::expected<std::shared_ptr<Quest>, StarException>
create_preview_quest(Root& root, String const& templateId, String const& position,
                     String const& questGiverSpecies, Player& player);
}  // namespace Star

export module star.quests;

export namespace Star {
using ::Star::create_preview_quest;
using ::Star::Player;
using ::Star::Quest;
using ::Star::QuestState;
using ::Star::QUEST_STATE_NAMES;
using ::Star::QuestTemplate;
using ::Star::UniverseClient;
}  // namespace Star
