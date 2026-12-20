module;
import star.format;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.set;
import star.map;
import star.list;
import star.string;
import std;
import star.uuid;
import star.world_storage;

namespace Star {

class Root;

class Player;

class PlayerStorage {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

    struct SavedPlayer {
        Json data;
        std::optional<String> searchableName;
        std::size_t searchableLength = 0;
    };
public:
    class StoredPlayerSnapshot {
        friend class PlayerStorage;
    public:
        bool operator==(StoredPlayerSnapshot const&) const = default;
    private:
        StoredPlayerSnapshot(Uuid uuid, std::shared_ptr<SavedPlayer const> entry);
        Uuid uuid_;
        std::shared_ptr<SavedPlayer const> entry_;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<PlayerStorage>, StarException>
    create(Root& root, String const& storageDir);
    PlayerStorage(ConstructionKey, Root& root);
    ~PlayerStorage();

    std::size_t player_count() const;
    // Returns nothing if index is out of bounds.
    std::optional<Uuid> player_uuid_at(std::size_t index) const;
    // Capture the ordered UUIDs and their immutable save data under one lock.
    [[nodiscard]] std::vector<std::pair<Uuid, Json>> ordered_player_data() const;
    // Returns nothing if name doesn't match a player.
    [[nodiscard]] std::expected<std::optional<Uuid>, StarException>
    player_uuid_by_name(String const& name, std::optional<Uuid> except = {}) const;
    [[nodiscard]] std::expected<List<Uuid>, StarException>
    player_uuid_list_by_name(String const& name, std::optional<Uuid> except = {}) const;

    // Temporary players are not serialized or indexed; their result is null.
    [[nodiscard]] std::expected<Json, StarException> save_player(Player& player);

    std::optional<Json> maybe_get_player_data(Uuid const& uuid) const;
    [[nodiscard]] std::expected<Json, StarException> get_player_data(Uuid const& uuid) const;
    std::optional<StoredPlayerSnapshot> player_snapshot(Uuid const& uuid) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    load_player(StoredPlayerSnapshot const& snapshot);
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    load_player(Uuid const& uuid);
    // Returns false without touching files if the captured save is no longer current.
    [[nodiscard]] std::expected<bool, StarException>
    delete_player(StoredPlayerSnapshot const& snapshot);
    [[nodiscard]] std::expected<void, StarException> delete_player(Uuid const& uuid);

    [[nodiscard]] std::expected<WorldChunks, StarException> load_ship_data(Uuid const& uuid);
    [[nodiscard]] std::expected<void, StarException> apply_ship_updates(Uuid const& uuid,
                                                                        WorldChunks const& updates);

    // Move the given player to the top of the player ordering.
    [[nodiscard]] std::expected<void, StarException> move_to_front(Uuid const& uuid);

    // Copy all the player relevant files for this uuid into .bak1 .bak2 etc
    // files for however many backups are configured
    [[nodiscard]] std::expected<void, StarException> backup_cycle(Uuid const& uuid);

    // Get / Set PlayerStorage global metadata
    [[nodiscard]] std::expected<void, StarException> set_metadata(String key, Json value);
    [[nodiscard]] Json get_metadata(String const& key) const;
private:
    static SavedPlayer make_saved_player_(Json data, std::shared_ptr<String const> const& name);
    [[nodiscard]] std::expected<void, StarException> initialize_(String const& storageDir);
    Root& root_;
    [[nodiscard]] std::expected<void, StarException> write_metadata_locked_();
    [[nodiscard]] std::expected<void, StarException> delete_player_locked_(Uuid const& uuid);

    mutable std::recursive_mutex mutex_;
    bool initialized_ = false;
    String storageDirectory_;
    String backupDirectory_;
    OrderedHashMap<Uuid, std::shared_ptr<SavedPlayer const>> savedPlayers_;
    BiMap<Uuid, String> playerFileNames_;
    HashSet<String> reservedPlayerFileNames_;
    HashMap<Uuid, StringList> duplicatePlayerFiles_;
    JsonObject metadata_;
    // Only acknowledge metadata after a successful load or durable replacement.
    std::optional<Json> writtenMetadata_;
    bool orderDirty_ = true;
    bool metadataDirty_ = true;
};

}  // namespace Star

export module star.player_storage;

export namespace Star {
using ::Star::PlayerStorage;
}
