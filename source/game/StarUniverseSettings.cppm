module;
import star.format;
import std;
import star.string;
import star.list;
import star.json;

import star.thread;
import star.data_stream;
import star.uuid;
import star.vector;
import star.game_types;

namespace Star {

class Root;

struct PlaceDungeonFlagAction {
    String dungeonId;
    String targetInstance;
    Vec2I targetPosition;
};

using UniverseFlagAction = std::variant<std::monostate, PlaceDungeonFlagAction>;

[[nodiscard]] std::expected<UniverseFlagAction, StarException>
parse_universe_flag_action(Json const& json);

class UniverseSettings {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<UniverseSettings>, StarException>
    create(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<UniverseSettings>, StarException>
    create(Root& root, Json const& json);

    Json to_json() const;

    Uuid uuid() const;
    StringSet flags() const;
    [[nodiscard]] std::expected<void, StarException> set_flag(String const& flag);
    std::optional<List<UniverseFlagAction>> pull_pending_flag_actions();
    List<UniverseFlagAction> current_flag_actions() const;
    List<UniverseFlagAction>
    current_flag_actions_for_instance_world(String const& instanceName) const;
    void reset_flags();
private:
    explicit UniverseSettings(Root& root);
    [[nodiscard]] std::expected<void, StarException> load_flag_actions_();

    Root& root_;

    mutable std::mutex lock_;

    Uuid uuid_;
    StringSet flags_;

    StringMap<List<UniverseFlagAction>> flagActions_;
    List<UniverseFlagAction> pendingFlagActions_;
};

}  // namespace Star

export module star.universe_settings;

export namespace Star {
using ::Star::PlaceDungeonFlagAction;
using ::Star::UniverseFlagAction;
using ::Star::parse_universe_flag_action;
using ::Star::UniverseSettings;
}  // namespace Star
