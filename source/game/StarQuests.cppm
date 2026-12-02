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
extern std::expected<EnumMap<QuestState>, StarException> const quest_state_names;

class Quest {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit Quest(ConstructionKey, Root& root);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    create(Root& root, QuestArcDescriptor arc, std::size_t arc_pos, Player& player);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    disk_load(Root& root, Json const& record);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    [[nodiscard]] std::expected<std::shared_ptr<QuestTemplate const>, StarException>
    get_template() const;

    [[nodiscard]] std::expected<void, StarException>
    init(Player& player, World& world,
         std::optional<std::reference_wrapper<UniverseClient>> client);
    [[nodiscard]] std::expected<void, StarException> uninit();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool local_message,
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
    complete(std::optional<std::size_t> followup_index = {});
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
        return m_state_revision;
    }

    // Whether to show the Complete / Failed dialog
    bool show_dialog() const;
    void set_dialog_shown();

    [[nodiscard]] std::expected<void, StarException>
    set_entity_parameter(String const& param_name, std::shared_ptr<Entity const> const& entity);
    void set_parameter(String const& param_name, QuestParam const& param_value);

    using PortraitRef = std::optional<std::reference_wrapper<List<Drawable> const>>;
    [[nodiscard]] PortraitRef portrait(String const& portrait_name) const&;
    PortraitRef portrait(String const&) const&& = delete;
    std::optional<String> portrait_title(String const& portrait_name) const;

    QuestDescriptor const& quest_descriptor() const;
    QuestArcDescriptor const& quest_arc_descriptor() const;
    std::size_t quest_arc_position() const;

    std::optional<WorldId> const& world_id() const&;
    std::optional<WorldId> const& world_id() const&& = delete;
    std::optional<std::pair<Vec3I, SystemLocation>> location() const;
    std::optional<Uuid> server_uuid() const;
    void set_world_id(std::optional<WorldId> world_id);
    void set_location(std::optional<std::pair<Vec3I, SystemLocation>> location);
    void set_server_uuid(std::optional<Uuid> server_uuid);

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

    void set_objective_list(std::optional<JsonArray> const& objective_list);
    void set_progress(std::optional<float> const& progress);
    void set_compass_direction(std::optional<float> const& compass_direction);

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
    friend std::expected<std::shared_ptr<Quest>, StarException>
    create_preview_quest(Root& root, String const& template_id, String const& position,
                         String const& quest_giver_species, Player& player);

    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    create_from_arc(Root& root, std::shared_ptr<QuestArcDescriptor const> arc, std::size_t arc_pos,
                    Player& player,
                    std::optional<std::reference_wrapper<Json const>> portrait = {});
    void detach_player();
    [[nodiscard]] std::expected<void, StarException> prepare_offer(QuestState target);
    [[nodiscard]] std::expected<void, StarException> dispatch_offer(QuestState target);
    [[nodiscard]] std::expected<void, StarException> dismiss_offer(bool declined);
    [[nodiscard]] std::expected<void, StarException> finish_failure(bool abandoned);
    [[nodiscard]] std::expected<void, StarException>
    finish_terminal_script(std::expected<std::optional<LuaValue>, StarException> result);
    struct IndicatorDefaults {
        String tracked;
        String untracked;
    };

    struct DiskCatalogs {
        VersioningDatabase const& versions;
        QuestTemplateDatabase const& templates;
        std::optional<IndicatorDefaults> indicator_defaults{};
    };
    [[nodiscard]] static std::expected<std::shared_ptr<Quest>, StarException>
    disk_load(Root& root, Json const& record,
              std::optional<std::reference_wrapper<DiskCatalogs>> catalogs);
    [[nodiscard]] static std::expected<IndicatorDefaults, StarException>
    load_indicator_defaults(Root& root,
                            std::optional<std::reference_wrapper<DiskCatalogs>> catalogs = {});
    Root& m_root;
    struct DisplayParameters {
        static DisplayParameters from_template(QuestTemplate const& config);

        bool ephemeral;
        bool show_in_log;
        bool show_accept_dialog;
        bool show_complete_dialog;
        bool show_fail_dialog;
        bool main_quest;
        bool hide_cross_server;
    };

    void set_state(QuestState state);

    [[nodiscard]] std::expected<void, StarException> init_script();
    [[nodiscard]] std::expected<void, StarException> init_script_bindings();
    [[nodiscard]] std::expected<void, StarException> uninit_script();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_quest_callbacks(Player& player);

    [[nodiscard]] std::expected<void, StarException>
    set_entity_parameter(String const& param_name, Entity const& entity,
                         std::optional<std::reference_wrapper<Json const>> full_portrait = {});
    [[nodiscard]] std::expected<void, StarException> add_reward(ItemDescriptor const& reward);

    String const& default_custom_indicator() const;

    std::optional<std::reference_wrapper<Player>> m_player;
    std::optional<std::reference_wrapper<World>> m_world;
    std::optional<std::reference_wrapper<UniverseClient>> m_client;

    QuestState m_state;
    bool m_inited;
    bool m_show_dialog;
    // The Lua-visible Complete state is published before questComplete. This
    // journal is present until delivery and follow-up publication are settled.
    struct CompletionProgress {
        std::size_t followup_index = 0;
        std::size_t next_reward = 0;
        bool money_delivered = false;
        std::optional<ItemDescriptor> spill;
        // Arbitrary callbacks and partial pickup failures have no safe replay.
        std::optional<String> blocked;
    };
    std::optional<CompletionProgress> m_completion;
    bool m_terminal_in_flight = false;
    bool m_accept_completion_rewards = false;

    std::shared_ptr<QuestArcDescriptor const> m_arc;
    std::size_t m_arc_pos;
    StringMap<QuestParam> m_parameters;
    DisplayParameters m_display_parameters;
    std::optional<WorldId> m_world_id;
    std::optional<std::pair<Vec3I, SystemLocation>> m_location;
    std::optional<Uuid> m_server_uuid;
    std::size_t m_money;
    List<std::shared_ptr<Item const>> m_rewards;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> m_last_updated_on;
    bool m_unread;
    bool m_can_turn_in;
    StringSet m_indicators;

    IndicatorDefaults m_indicator_defaults;

    String m_title;
    String m_text;
    String m_completion_text;
    String m_failure_text;
    StringMap<List<Drawable>> m_portraits;
    StringMap<String> m_portrait_titles;

    std::uint64_t m_presentation_revision;
    std::uint64_t m_portrait_revision;
    std::uint64_t m_rewards_revision;
    std::uint64_t m_state_revision;

    std::optional<JsonArray> m_objective_list;
    std::optional<float> m_progress;
    std::optional<float> m_compass_direction;

    LuaActionScript m_script_component;
};

// Create an instance of Quest for a specific template with all the parameters filled
// in with examples. Doesn't necessarily make a valid quest that can be completed, since
// its purpose is for previewing dialogs only.
[[nodiscard]] std::expected<std::shared_ptr<Quest>, StarException>
create_preview_quest(Root& root, String const& template_id, String const& position,
                     String const& quest_giver_species, Player& player);
}  // namespace Star

export module star.quests;

export namespace Star {
using ::Star::create_preview_quest;
using ::Star::Player;
using ::Star::Quest;
using ::Star::QuestState;
using ::Star::quest_state_names;
using ::Star::QuestTemplate;
using ::Star::UniverseClient;
}  // namespace Star
