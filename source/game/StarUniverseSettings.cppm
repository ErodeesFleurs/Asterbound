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

class UniverseSettings {
    using ActionCatalog = StringMap<List<PlaceDungeonFlagAction>>;
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    struct Stored {
        Uuid uuid;
        StringSet flags;
    };

    [[nodiscard]] static std::expected<Stored, StarException> decode(Json const& json);
    [[nodiscard]] static std::expected<std::shared_ptr<UniverseSettings>, StarException>
    create(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<UniverseSettings>, StarException>
    create(Root& root, Stored stored);
    UniverseSettings(ConstructionKey, Root& root, Stored stored,
                     std::shared_ptr<ActionCatalog const> catalog);
    // A standalone world under construction shares definitions, not live flags or its UUID.
    std::shared_ptr<UniverseSettings> create_isolated() const;

    Json to_json() const;

    Uuid uuid() const;
    StringSet flags() const;
    bool has_flag(String const& flag) const;
    [[nodiscard]] std::expected<void, StarException> set_flag(String const& flag);
    List<PlaceDungeonFlagAction> pull_pending_flag_actions();
    List<PlaceDungeonFlagAction>
    current_flag_actions_for_instance_world(String const& instanceName) const;
    void reset_flags();
private:
    Root& root_;

    mutable std::mutex lock_;

    Uuid const uuid_;
    StringSet flags_;

    std::shared_ptr<ActionCatalog const> const catalog_;
    List<PlaceDungeonFlagAction> pendingFlagActions_;
};

}  // namespace Star

export module star.universe_settings;

export namespace Star {
using ::Star::PlaceDungeonFlagAction;
using ::Star::UniverseSettings;
}  // namespace Star
