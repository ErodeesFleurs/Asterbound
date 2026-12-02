module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;

import star.set;
import star.game_types;
import star.message_types;
import star.strong_typedef;
import star.data_stream;
import star.bi_map;
import star.item_descriptor;
import star.vector;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.warping;

namespace Star {

class Root;

class Quest;
enum class QuestState;
class QuestTemplate;
class QuestTemplateDatabase;
class Player;
class World;
class UniverseClient;
class Entity;

struct QuestIndicator {
    String indicator_image;
    Vec2F world_position;
};

class QuestManager {
public:
    QuestManager(Root& root, Player& player);

    [[nodiscard]] std::expected<void, StarException> disk_load(Json const& quests);
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;

    void set_universe_client(std::optional<std::reference_wrapper<UniverseClient>> client);

    [[nodiscard]] std::expected<void, StarException> init(Player& player, World& world);
    [[nodiscard]] std::expected<void, StarException> uninit();
    // Terminal borrow clearing after world/script uninitialization.
    void detach_player();

    [[nodiscard]] std::expected<bool, StarException> can_start(QuestArcDescriptor const& arc) const;

    // Show a dialog offering the player a quest, and later start it if they
    // accept it.
    [[nodiscard]] std::expected<void, StarException> offer(std::shared_ptr<Quest> quest);
    StringList quest_ids() const;
    // IDs of quests permitted on the current server.
    StringList server_quest_ids() const;
    [[nodiscard]] std::expected<std::shared_ptr<Quest>, StarException>
    get_quest(String const& id) const;
    std::shared_ptr<Quest> find_quest(String const& id) const;

    bool has_quest(String const& id) const;
    bool has_accepted_quest(String const& id) const;
    bool is_active(String const& id) const;
    bool is_current(String const& id) const;
    bool is_tracked(String const& id) const;
    void set_as_tracked(std::optional<String> id);
    void mark_as_read(String const& id);
    bool has_completed(String const& id) const;
    bool can_turn_in(String const& id) const;
    std::shared_ptr<Quest> turn_in_quest(String const& id) const;

    std::shared_ptr<Quest> first_main_quest() const;

    // Decision leases retain the exact quest allocation, independently of its
    // public ID and of ephemeral quest removal after acknowledgment.
    [[nodiscard]] std::expected<Json, StarException> pending_dialog(String const& kind);
    // The first available kind in priority order wins; omitted kinds are not polled.
    [[nodiscard]] std::expected<Json, StarException>
    pending_dialog(std::span<String const> priority);
    [[nodiscard]] std::expected<void, StarException> preview_dialog(std::shared_ptr<Quest> quest,
                                                                    String const& kind);
    bool dialog_valid(std::uint64_t token) const;
    bool acknowledge_dialog(std::uint64_t token);
    [[nodiscard]] std::expected<Json, StarException> dialog_cinema(std::uint64_t token) const;
    [[nodiscard]] std::expected<bool, StarException> finish_dialog(std::uint64_t token,
                                                                   String const& decision);

    List<std::shared_ptr<Quest>> list_active_quests() const;
    List<std::shared_ptr<Quest>> list_completed_quests() const;

    std::shared_ptr<Quest> current_quest() const;
    // The manual selection, not the temporary automatic world selection.
    std::optional<String> tracked_quest_id() const;
    std::shared_ptr<Quest> tracked_quest() const;
    [[nodiscard]] std::expected<std::optional<QuestIndicator>, StarException>
    get_quest_indicator(std::shared_ptr<Entity> const& entity) const;

    // Handled at this level to allow multiple active quests to specify interestingObjects
    [[nodiscard]] std::expected<StringSet, StarException> interesting_objects();

    [[nodiscard]] MessageResponseResult receive_message(String const& message, bool local_message,
                                                        JsonArray const& args = {});
    [[nodiscard]] std::expected<void, StarException> update(float dt);
private:
    friend class Quest;
    struct OfferFailure {
        StarException error;
        bool retryable;
    };
    [[nodiscard]] std::expected<void, OfferFailure>
    publish_offer(std::shared_ptr<Quest> const& quest,
                  std::optional<std::reference_wrapper<Quest const>> completing = {});
    [[nodiscard]] static std::expected<StringMap<std::shared_ptr<Quest>>, StarException>
    read_quests(Root& root, Json const& json);
    using TemplateRef = std::optional<std::reference_wrapper<QuestTemplate const>>;
    [[nodiscard]] std::expected<TemplateRef, StarException>
    first_template_if_startable(QuestArcDescriptor const& arc,
                                QuestTemplateDatabase const& database) const;
    Root& m_root;
    [[nodiscard]] std::expected<void, StarException> start_initial_quests();
    bool quest_valid_on_server(Quest const& quest) const;
    using QuestRef = std::optional<std::reference_wrapper<std::shared_ptr<Quest> const>>;
    QuestRef find_active_quest(String const& id) const;
    QuestRef find_turn_in_quest(String const& id) const;
    std::shared_ptr<Quest> visible_active_quest(std::optional<String> const& id) const;
    std::optional<String> const& effective_quest_id() const;
    List<std::shared_ptr<Quest>> list_log_quests(QuestState state) const;
    void select_on_world_quest(WorldId const& world);

    std::optional<std::reference_wrapper<Player>> m_player;
    std::optional<std::reference_wrapper<World>> m_world;
    std::optional<std::reference_wrapper<UniverseClient>> m_client;
    bool m_publishing_followup = false;

    StringMap<std::shared_ptr<Quest>> m_quests;
    using QuestList = List<std::shared_ptr<Quest>>;
    std::shared_ptr<QuestList const> quest_snapshot();
    std::shared_ptr<QuestList const> m_snapshot;
    enum class DialogKind { Preview, Failed, Complete, Offer };
    static constexpr std::array<std::string_view, 4> dialog_kind_names{"preview", "failed",
                                                                       "complete", "offer"};
    static std::optional<DialogKind> parse_dialog_kind(std::string_view kind);
    struct DialogLease {
        std::shared_ptr<Quest> quest;
        DialogKind kind;
        std::uint64_t state_revision;
        bool preview;
        bool acknowledged = false;
    };
    [[nodiscard]] std::expected<Json, StarException> dialog_view(std::uint64_t token,
                                                                 DialogLease const& lease) const;
    bool dialog_lease_valid(DialogLease const& lease) const;
    std::map<std::uint64_t, DialogLease> m_dialogs;

    std::optional<String> m_tracked_quest_id;
    bool m_track_on_world_quests = false;
    std::optional<String> m_on_world_quest_id;
};

}  // namespace Star

export module star.quest_manager;

export namespace Star {
using ::Star::Entity;
using ::Star::Player;
using ::Star::Quest;
using ::Star::QuestIndicator;
using ::Star::QuestManager;
using ::Star::UniverseClient;
using ::Star::World;
}  // namespace Star
