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
        std::optional<String> searchable_name;
        std::size_t searchable_length = 0;
    };
public:
    class StoredPlayerSnapshot {
        friend class PlayerStorage;
    public:
        bool operator==(StoredPlayerSnapshot const&) const = default;
    private:
        StoredPlayerSnapshot(Uuid uuid, std::shared_ptr<SavedPlayer const> entry);
        Uuid m_uuid;
        std::shared_ptr<SavedPlayer const> m_entry;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<PlayerStorage>, StarException>
    create(Root& root, String const& storage_dir);
    PlayerStorage(ConstructionKey, Root& root);
    ~PlayerStorage();

    std::size_t player_count() const;
    // Returns nothing if index is out of bounds.
    std::optional<Uuid> player_uuid_at(std::size_t index) const;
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
    static SavedPlayer make_saved_player(Json data, std::shared_ptr<String const> const& name);
    [[nodiscard]] std::expected<void, StarException> initialize(String const& storage_dir);
    Root& m_root;
    [[nodiscard]] std::expected<void, StarException> write_metadata_locked();

    mutable std::recursive_mutex m_mutex;
    bool m_initialized = false;
    String m_storage_directory;
    String m_backup_directory;
    OrderedHashMap<Uuid, std::shared_ptr<SavedPlayer const>> m_saved_players;
    BiMap<Uuid, String> m_player_file_names;
    HashSet<String> m_reserved_player_file_names;
    HashMap<Uuid, StringList> m_duplicate_player_files;
    JsonObject m_metadata;
    // Only acknowledge metadata after a successful load or durable replacement.
    std::optional<Json> m_written_metadata;
    bool m_order_dirty = true;
    bool m_metadata_dirty = true;
};

}  // namespace Star

export module star.player_storage;

export namespace Star {
using ::Star::PlayerStorage;
}
