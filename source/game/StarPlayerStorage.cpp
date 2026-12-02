import star.output_proxy;
import std;
import star.algorithm;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.byte_array;
import star.set;
import star.casting;
import star.list;
import star.game_types;
import star.file;
import star.logging;
import star.format;
import star.map;
import star.string;
import star.text;

import star.uuid;
import star.entity;
import star.world_storage;
import star.configuration;
import star.player;
import star.root_base;
import star.root;

import star.versioning_database;
import star.player_storage;
import star.player_factory;
import star.entity_factory;

namespace Star {
namespace {

std::expected<std::shared_ptr<String const>, StarException> stored_name(Json const& player) {
    auto identity = player.find("identity");
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    if (!*identity || (*identity)->get().is_null())
        return {};
    auto field = (*identity)->get().find("name");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return {};
    return (*field)->get().string_ptr();
}

// Match String::to_lower's ASCII folding, but count UTF-8 characters while
// validating once and reuse the buffer returned by escape stripping.
std::expected<std::pair<String, std::size_t>, StarException>
normalize_search_name(String const& name) {
    if (name.empty())
        return std::pair<String, std::size_t>{};
    auto stripped = text::strip_escape_codes(name);
    auto length = stripped.size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    auto bytes = stripped.take_utf8();
    for (auto& byte : bytes) {
        if (byte >= 'A' && byte <= 'Z')
            byte += 'a' - 'A';
    }
    return std::pair{String(std::move(bytes)), *length};
}

std::expected<Uuid, StarException> parse_player_uuid(String const& text) {
    auto const& hex = text.utf8();
    if (hex.size() != 2 * UUID_SIZE ||
        hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        return std::unexpected(
            UuidException(Star::format("Invalid UUID in player save: '{}'", text)));
    return Uuid::from_hex(hex);
}

std::expected<std::shared_ptr<Player>, StarException>
load_validated_player(EntityFactory const& factory, Uuid const& uuid, Json const& data) {
    auto entity = factory.disk_load_entity(EntityType::Player, data);
    if (!entity)
        return std::unexpected(std::move(entity.error()));
    auto player = convert<Player>(std::move(*entity));
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto id = (*player)->uniqueId();
    if (!id)
        return std::unexpected(PlayerException("Player has no unique id"));
    auto player_uuid = parse_player_uuid(*id);
    if (!player_uuid)
        return std::unexpected(std::move(player_uuid.error()));
    if (*player_uuid != uuid)
        return std::unexpected(PlayerException(
            Star::format("Uuid mismatch in loaded player with filename uuid '{}'", uuid.hex())));
    return std::move(*player);
}

}  // namespace

PlayerStorage::StoredPlayerSnapshot::StoredPlayerSnapshot(Uuid uuid,
                                                          std::shared_ptr<SavedPlayer const> entry)
    : m_uuid(uuid),
      m_entry(std::move(entry)) {}

PlayerStorage::SavedPlayer
PlayerStorage::make_saved_player(Json data, std::shared_ptr<String const> const& name) {
    SavedPlayer saved{std::move(data), {}, 0};
    if (name) {
        if (auto normalized = normalize_search_name(*name)) {
            saved.searchable_name = std::move(normalized->first);
            saved.searchable_length = normalized->second;
        }
    }
    return saved;
}

PlayerStorage::PlayerStorage(ConstructionKey, Root& root) : m_root(root) {}

std::expected<std::shared_ptr<PlayerStorage>, StarException>
PlayerStorage::create(Root& root, String const& storage_dir) {
    auto storage = std::make_shared<PlayerStorage>(ConstructionKey{}, root);
    auto initialized = storage->initialize(storage_dir);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    storage->m_initialized = true;
    return storage;
}

std::expected<void, StarException> PlayerStorage::initialize(String const& storage_dir) {
    m_storage_directory = storage_dir;
    m_backup_directory = File::relative_to(m_storage_directory, "backup");
    auto directory = File::is_directory(m_storage_directory);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (!*directory) {
        auto logged = m_root.logger().info("Creating player storage directory");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return File::create_directory(m_storage_directory);
    }

    auto configuration = m_root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto clear_setting = (*configuration)->get("clearPlayerFiles");
    if (!clear_setting)
        return std::unexpected(std::move(clear_setting.error()));
    auto clear_player_files = clear_setting->to_bool();
    if (!clear_player_files)
        return std::unexpected(std::move(clear_player_files.error()));
    auto files = File::directory_entries(m_storage_directory);
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (*clear_player_files) {
        auto logged = m_root.logger().info("Clearing all player files");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        for (auto const& [file, is_directory] : *files) {
            if (!is_directory) {
                auto removed = File::remove(File::relative_to(m_storage_directory, file));
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    } else {
        auto entity_factory = m_root.entity_factory();
        if (!entity_factory)
            return std::unexpected(std::move(entity_factory.error()));
        constexpr std::string_view extension = ".player";
        struct ValidatedSave {
            Uuid uuid;
            Json data;
            std::shared_ptr<String const> name;
        };
        for (auto const& [file, is_directory] : *files) {
            std::string_view bytes = file.utf8();
            if (is_directory || !bytes.ends_with(extension))
                continue;

            String basename(bytes.substr(0, bytes.size() - extension.size()));
            String filename = File::relative_to(m_storage_directory, file);
            std::optional<Uuid> validating_uuid;
            auto loaded = [&]() -> std::expected<ValidatedSave, StarException> {
                auto json = VersionedJson::read_file(filename);
                if (!json)
                    return std::unexpected(std::move(json.error()));
                auto uuid_text = json->content.get_string("uuid");
                if (!uuid_text)
                    return std::unexpected(std::move(uuid_text.error()));
                auto uuid = parse_player_uuid(*uuid_text);
                if (!uuid)
                    return std::unexpected(std::move(uuid.error()));
                auto data = (*entity_factory)->load_versioned_json(*json, EntityType::Player);
                if (!data)
                    return std::unexpected(std::move(data.error()));

                validating_uuid = *uuid;
                auto name = stored_name(*data);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (*name) {
                    if (auto length = (*name)->size(); !length)
                        return std::unexpected(std::move(length.error()));
                }
                if (auto validated = load_validated_player(**entity_factory, *uuid, *data);
                    !validated)
                    return std::unexpected(std::move(validated.error()));
                return ValidatedSave{*uuid, std::move(*data), std::move(*name)};
            }();
            if (!loaded) {
                auto message = [&] {
                    if (!validating_uuid)
                        return Star::format("Error loading player file {}, ignoring", filename);
                    auto hex = validating_uuid->hex();
                    if (hex == basename)
                        return Star::format("Failed to validate player with uuid {}", hex);
                    return Star::format("Failed to validate player with uuid {} ({}.player)", hex,
                                        basename);
                }();
                auto logged =
                    m_root.logger().error_exception(message, ExceptionDiagnostic(loaded.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                m_reserved_player_file_names.insert(std::move(basename));
                continue;
            }
            auto& [uuid, data, name] = *loaded;
            if (auto existing = m_player_file_names.find_right_ref(uuid)) {
                auto logged = m_root.logger().warn("Duplicate player? Skipping player file {} "
                                                   "because it has the same UUID as {}.player ({})",
                                                   file, existing->get(), uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                m_reserved_player_file_names.insert(basename);
                m_duplicate_player_files[uuid].push_back(std::move(basename));
                continue;
            }
            auto named = m_player_file_names.add(uuid, std::move(basename));
            if (!named)
                return std::unexpected(std::move(named.error()));
            m_saved_players.try_emplace(uuid, std::make_shared<SavedPlayer const>(
                                                  make_saved_player(std::move(data), name)));
        }
    }

    auto metadata = [&]() -> std::expected<void, StarException> {
        auto contents = File::read_file_string(File::relative_to(m_storage_directory, "metadata"));
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        auto json = Json::parse_json(*contents);
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto object = json->to_object();
        if (!object)
            return std::unexpected(std::move(object.error()));
        // Validate the entire ordering before moving its first player or publishing metadata.
        std::vector<decltype(m_saved_players.begin())> order;
        bool canonical_order = false;
        if (auto field = object->find("order");
            field != object->end() && !field->second.is_null()) {
            auto entries = field->second.array_ptr();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            canonical_order = (*entries)->size() == m_saved_players.size();
            order.reserve(std::min((*entries)->size(), m_saved_players.size()));
            for (auto const& item : **entries) {
                auto text = item.string_ptr();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                auto uuid = parse_player_uuid(**text);
                if (!uuid)
                    return std::unexpected(
                        std::move(uuid.error())
                            .with_context("Invalid player storage metadata order"));
                canonical_order =
                    canonical_order && (*text)->utf8().find_first_of("ABCDEF") == std::string::npos;
                auto entry = m_saved_players.find(*uuid);
                if (entry != m_saved_players.end())
                    order.push_back(entry);
            }
        }
        for (auto entry : order)
            m_saved_players.move_to_back(entry);
        auto next = m_saved_players.begin();
        m_order_dirty = !canonical_order || order.size() != m_saved_players.size() ||
                        !std::ranges::all_of(order, [&](auto entry) { return entry == next++; });
        m_metadata = std::move(*object);
        m_written_metadata = std::move(*json);
        m_metadata_dirty = false;
        return {};
    }();
    if (!metadata)
        return m_root.logger()
            .warn_exception("Error loading player storage metadata file, resetting",
                            ExceptionDiagnostic(metadata.error()));
    return {};
}

PlayerStorage::~PlayerStorage() {
    if (m_initialized) {
        std::unique_lock locker(m_mutex, std::defer_lock);
        lock_with_diagnostics(locker);
        auto written = write_metadata_locked();
        locker.unlock();
        if (!written)
            EmergencyLog::error("Error saving player storage metadata: {}",
                                Star::output_exception(ExceptionDiagnostic(written.error()),
                                                       false));
    }
}

std::size_t PlayerStorage::player_count() const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    return m_saved_players.size();
}

std::optional<Uuid> PlayerStorage::player_uuid_at(std::size_t index) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (index < m_saved_players.size())
        return std::next(m_saved_players.begin(), index)->first;
    return {};
}

std::expected<std::optional<Uuid>, StarException>
PlayerStorage::player_uuid_by_name(String const& name, std::optional<Uuid> except) const {
    auto normalized = normalize_search_name(name);
    if (!normalized)
        return std::unexpected(std::move(normalized.error()));
    std::string_view query = normalized->first.utf8();
    std::optional<Uuid> uuid;
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    std::size_t shortest = std::numeric_limits<std::size_t>::max();
    for (auto const& [id, saved] : m_saved_players) {
        if (except == id || !saved->searchable_name || saved->searchable_length >= shortest)
            continue;
        // The legacy single lookup requires the last occurrence to be at offset 0.
        if (query.empty() ? saved->searchable_length == 0
                          : saved->searchable_name->utf8().rfind(query) == 0) {
            shortest = saved->searchable_length;
            uuid = id;
            if (shortest == normalized->second)
                break;
        }
    }
    return uuid;
}

std::expected<List<Uuid>, StarException>
PlayerStorage::player_uuid_list_by_name(String const& name, std::optional<Uuid> except) const {
    auto normalized = normalize_search_name(name);
    if (!normalized)
        return std::unexpected(std::move(normalized.error()));
    std::string_view query = normalized->first.utf8();
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    List<Uuid> list;
    if (query.empty())
        list.reserve(m_saved_players.size());
    for (auto const& [id, saved] : m_saved_players) {
        if (except == id || !saved->searchable_name)
            continue;
        if (query.empty() || std::string_view(saved->searchable_name->utf8()).contains(query))
            list.push_back(id);
    }
    return list;
}

std::expected<Json, StarException> PlayerStorage::save_player(Player& player) {
    if (player.is_temporary())
        return Json();

    auto entity_factory = m_root.entity_factory();
    if (!entity_factory)
        return std::unexpected(std::move(entity_factory.error()));
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto uuid = player.uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto data = player.disk_store();
    if (!data)
        return std::unexpected(std::move(data.error()));
    auto cached = m_saved_players.find(*uuid);
    if (cached != m_saved_players.end() && cached->second->data == *data)
        return std::move(*data);

    auto versioned_json = (*entity_factory)->store_versioned_json(EntityType::Player, *data);
    if (!versioned_json)
        return std::unexpected(std::move(versioned_json.error()));

    auto active_basename = m_player_file_names.find_right_ref(*uuid);
    String new_basename;
    String filename;
    String path;
    if (active_basename) {
        filename = active_basename->get() + ".player";
        path = File::relative_to(m_storage_directory, filename);
    } else {
        auto hex = uuid->hex();
        new_basename = hex;
        for (std::size_t suffix = 1;; ++suffix) {
            if (!m_reserved_player_file_names.contains(new_basename) &&
                !m_player_file_names.contains_right(new_basename)) {
                filename = new_basename + ".player";
                path = File::relative_to(m_storage_directory, filename);
                auto exists = File::exists(path);
                if (!exists)
                    return std::unexpected(std::move(exists.error()));
                if (!*exists) {
                    auto symlink = File::is_symlink(path);
                    if (!symlink)
                        return std::unexpected(std::move(symlink.error()));
                    if (!*symlink)
                        break;
                }
            }
            new_basename = Star::format("{}-{}", hex, suffix);
        }
    }

    auto name = stored_name(*data);
    auto saved = std::make_shared<SavedPlayer const>(
        make_saved_player(*data, name ? *name : std::shared_ptr<String const>{}));
    auto written = VersionedJson::write_file(*versioned_json, path);
    if (!written)
        return std::unexpected(std::move(written.error()));
    if (cached != m_saved_players.end()) {
        cached->second = std::move(saved);
    } else {
        auto entry = m_saved_players.try_emplace(*uuid, std::move(saved)).first;
        auto rollback = make_scope_exit([&] { m_saved_players.erase(entry); });
        auto named = m_player_file_names.add(*uuid, std::move(new_basename));
        if (!named)
            return std::unexpected(std::move(named.error()));
        rollback.release();
        m_order_dirty = true;
    }
    auto player_name = player.name();
    if (!player_name)
        return std::unexpected(std::move(player_name.error()));
    auto logged = m_root.logger().debug("Saved player {} to {}",
                                        text::strip_escape_codes(*player_name), filename);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return std::move(*data);
}

std::optional<Json> PlayerStorage::maybe_get_player_data(Uuid const& uuid) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto saved = m_saved_players.find_ref(uuid))
        return saved->get()->data;
    return {};
}

std::expected<Json, StarException> PlayerStorage::get_player_data(Uuid const& uuid) const {
    auto data = maybe_get_player_data(uuid);
    if (!data)
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    return std::move(*data);
}

std::optional<PlayerStorage::StoredPlayerSnapshot>
PlayerStorage::player_snapshot(Uuid const& uuid) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto saved = m_saved_players.find_ref(uuid))
        return StoredPlayerSnapshot(uuid, saved->get());
    return {};
}

std::expected<std::shared_ptr<Player>, StarException> PlayerStorage::load_player(Uuid const& uuid) {
    auto snapshot = player_snapshot(uuid);
    if (!snapshot)
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    return load_player(*snapshot);
}

std::expected<std::shared_ptr<Player>, StarException>
PlayerStorage::load_player(StoredPlayerSnapshot const& snapshot) {
    // Hold the exact version independently of the caller and release the lock
    // during construction: asset repair and logging can reenter storage.
    auto uuid = snapshot.m_uuid;
    auto entry = snapshot.m_entry;
    {
        std::unique_lock locker(m_mutex, std::defer_lock);
        lock_with_diagnostics(locker);
        auto current = m_saved_players.find_ref(uuid);
        if (!current || current->get() != entry)
            return std::shared_ptr<Player>{};
    }

    auto entity_factory = m_root.entity_factory();
    if (!entity_factory)
        return std::unexpected(std::move(entity_factory.error()));
    auto loaded = load_validated_player(**entity_factory, uuid, entry->data);
    if (!loaded) {
        auto logged = m_root.logger().error_exception("Error loading player file, ignoring",
                                                      ExceptionDiagnostic(loaded.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }

    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto current = m_saved_players.find(uuid);
    if (current == m_saved_players.end() || current->second != entry)
        return std::shared_ptr<Player>{};
    if (loaded)
        return std::move(*loaded);

    auto basename = m_player_file_names.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    m_reserved_player_file_names.insert(basename->get());
    m_player_file_names.erase_left(uuid);
    m_saved_players.erase(current);
    m_order_dirty = true;
    return std::shared_ptr<Player>{};
}

namespace {

constexpr std::array player_file_extensions{std::string_view("player"),
                                            std::string_view("shipworld"),
                                            std::string_view("metadata")};

std::expected<unsigned, StarException> player_backup_count(Root& root) {
    auto configuration = root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto setting = (*configuration)->get("playerBackupFileCount");
    if (!setting)
        return std::unexpected(std::move(setting.error()));
    auto count = setting->exact_int();
    if (!count || !std::in_range<unsigned>(*count))
        return std::unexpected(PlayerException(
            "playerBackupFileCount must be a nonnegative integer in the backup index range"));
    return static_cast<unsigned>(*count);
}

// Discover possible indices only, then probe the selected basename's canonical
// paths. This retains the filesystem's own case matching without scanning
// hundreds of millions of absent slots at large configured counts.
std::expected<std::vector<unsigned>, StarException> player_backup_indices(String const& directory,
                                                                          unsigned maximum) {
    std::vector<unsigned> indices;
    if (maximum == 0)
        return indices;
    auto files = File::directory_entries(directory);
    if (!files)
        return std::unexpected(std::move(files.error()));
    for (auto const& entry : *files) {
        auto const& name = entry.first.utf8();
        auto last_nondigit = name.find_last_not_of("0123456789");
        if (last_nondigit == std::string::npos || last_nondigit < 3 ||
            last_nondigit + 1 == name.size() || name[last_nondigit + 1] == '0' ||
            name[last_nondigit - 3] != '.')
            continue;
        auto b = name[last_nondigit - 2];
        auto a = name[last_nondigit - 1];
        auto k = name[last_nondigit];
        if ((b != 'b' && b != 'B') || (a != 'a' && a != 'A') || (k != 'k' && k != 'K'))
            continue;
        unsigned index = 0;
        bool in_range = true;
        for (char digit : std::string_view(name).substr(last_nondigit + 1)) {
            auto value = static_cast<unsigned>(digit - '0');
            if (value > maximum || index > (maximum - value) / 10) {
                in_range = false;
                break;
            }
            index = index * 10 + value;
        }
        if (in_range)
            indices.push_back(index);
    }
    std::ranges::sort(indices);
    auto duplicates = std::ranges::unique(indices);
    indices.erase(duplicates.begin(), duplicates.end());
    return indices;
}

std::expected<void, StarException> remove_player_file_if_present(String const& path) {
    // Ordinary existence follows links; also remove dangling links at owned paths.
    auto exists = File::exists(path);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists) {
        auto directory = File::is_directory(path);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        if (!*directory)
            return File::remove(path);
    }
    auto symlink = File::is_symlink(path);
    if (!symlink)
        return std::unexpected(std::move(symlink.error()));
    if (*symlink)
        return File::remove(path);
    if (*exists)
        return std::unexpected(
            IOException::format("Cannot delete player file '{}': the path is a directory", path));
    return {};
}

std::expected<void, StarException> copy_player_backup_if_regular(String const& source,
                                                                 String const& target) {
    auto regular = File::is_regular_file(source);
    if (!regular)
        return std::unexpected(std::move(regular.error()));
    if (*regular)
        return File::copy(source, target);
    return {};
}

}  // namespace

std::expected<void, StarException> PlayerStorage::delete_player(Uuid const& uuid) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!m_saved_players.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    auto count = player_backup_count(m_root);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto basename = m_player_file_names.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));

    // Do not delete files we did not publish, or let a skipped copy resurrect the character.
    auto aliases = m_duplicate_player_files.find(uuid);
    if (aliases != m_duplicate_player_files.end()) {
        for (auto const& alias : aliases->second) {
            auto filename = File::relative_to(m_storage_directory, alias + ".player");
            auto exists = File::exists(filename);
            if (exists && !*exists)
                exists = File::is_symlink(filename);
            if (!exists)
                return std::unexpected(std::move(exists.error()));
            if (*exists)
                return std::unexpected(PlayerException(
                    Star::format("Cannot delete '{}.player' while duplicate '{}' exists",
                                 basename->get(), filename)));
        }
    }

    if (*count != 0) {
        auto directory = File::is_directory(m_backup_directory);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        if (*directory) {
            auto indices = player_backup_indices(m_backup_directory, *count);
            if (!indices)
                return std::unexpected(std::move(indices.error()));
            auto const backup_prefix = File::relative_to(m_backup_directory, basename->get());
            for (auto index : *indices) {
                for (auto extension : player_file_extensions) {
                    auto removed = remove_player_file_if_present(
                        Star::format("{}.{}.bak{}", backup_prefix, extension, index));
                    if (!removed)
                        return std::unexpected(std::move(removed.error()));
                }
            }
        }
    }
    auto const storage_prefix = File::relative_to(m_storage_directory, basename->get());
    for (auto extension : player_file_extensions | std::views::drop(1)) {
        auto removed =
            remove_player_file_if_present(Star::format("{}.{}", storage_prefix, extension));
        if (!removed)
            return std::unexpected(std::move(removed.error()));
    }
    // Keep the primary save until backups and sidecars are gone, so a failed
    // delete can be retried even after storage is reopened.
    auto removed = remove_player_file_if_present(storage_prefix + ".player");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    // Keep both indices intact until all removals succeed, including after partial I/O.
    m_saved_players.remove(uuid);
    m_player_file_names.erase_left(uuid);
    if (aliases != m_duplicate_player_files.end())
        m_duplicate_player_files.erase(aliases);
    m_order_dirty = true;
    return {};
}

std::expected<WorldChunks, StarException> PlayerStorage::load_ship_data(Uuid const& uuid) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!m_saved_players.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    auto basename = m_player_file_names.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    String filename =
        File::relative_to(m_storage_directory, Star::format("{}.shipworld", basename->get()));
    auto exists = File::exists(filename);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists) {
        auto chunks = WorldStorage::getWorldChunksFromFile(m_root.logger(), filename);
        if (chunks)
            return std::move(*chunks);
        auto logged =
            m_root.logger()
                .error_exception(Star::format("Failed to load shipworld file {}, removing",
                                              filename),
                                 ExceptionDiagnostic(chunks.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        auto removed = File::remove(filename);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
    }
    return WorldChunks();
}

std::expected<void, StarException> PlayerStorage::apply_ship_updates(Uuid const& uuid,
                                                                     WorldChunks const& updates) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!m_saved_players.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    if (updates.empty())
        return {};
    auto basename = m_player_file_names.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    String file_path =
        File::relative_to(m_storage_directory, Star::format("{}.shipworld", basename->get()));
    return WorldStorage::applyWorldChunksUpdateToFile(m_root.logger(), file_path, updates);
}

std::expected<void, StarException> PlayerStorage::move_to_front(Uuid const& uuid) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (m_saved_players.empty() || m_saved_players.begin()->first != uuid) {
        auto moved = m_saved_players.move_to_front(uuid);
        if (!moved)
            return std::unexpected(std::move(moved.error()));
        m_order_dirty = true;
    }
    return write_metadata_locked();
}

std::expected<void, StarException> PlayerStorage::backup_cycle(Uuid const& uuid) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto count = player_backup_count(m_root);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto basename = m_player_file_names.find_right_ref(uuid);
    if (!basename || !*count)
        return {};
    auto directory = File::is_directory(m_backup_directory);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    std::vector<unsigned> indices;
    if (*directory) {
        auto listed = player_backup_indices(m_backup_directory, *count - 1);
        if (!listed)
            return std::unexpected(std::move(listed.error()));
        indices = std::move(*listed);
    } else {
        auto created = File::create_directory(m_backup_directory);
        if (!created)
            return std::unexpected(std::move(created.error()));
    }
    for (auto extension : player_file_extensions) {
        auto filename = Star::format("{}.{}", basename->get(), extension);
        auto target = File::relative_to(m_backup_directory, filename);
        auto backup_path = [&](unsigned index) { return Star::format("{}.bak{}", target, index); };
        for (auto index : indices | std::views::reverse) {
            auto rotated =
                copy_player_backup_if_regular(backup_path(index), backup_path(index + 1));
            if (!rotated)
                return std::unexpected(std::move(rotated.error()));
        }
        auto backed_up =
            copy_player_backup_if_regular(File::relative_to(m_storage_directory, filename),
                                          backup_path(1));
        if (!backed_up)
            return std::unexpected(std::move(backed_up.error()));
    }
    return {};
}

std::expected<void, StarException> PlayerStorage::set_metadata(String key, Json value) {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    // The order key is owned by the player list, not by metadata callers.
    if (key != "order") {
        auto [entry, inserted] = m_metadata.try_emplace(std::move(key), std::move(value));
        if (inserted) {
            m_metadata_dirty = true;
        } else {
            m_metadata_dirty = m_metadata_dirty || entry->second != value;
            entry->second = std::move(value);
        }
    }
    return write_metadata_locked();
}

Json PlayerStorage::get_metadata(String const& key) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto entry = m_metadata.find_ref(key);
    return entry ? entry->get() : Json();
}

std::expected<void, StarException> PlayerStorage::write_metadata_locked() {
    if (m_order_dirty) {
        JsonArray order;
        order.reserve(m_saved_players.size());
        for (auto const& [uuid, player] : m_saved_players)
            order.emplace_back(uuid.hex());

        auto order_value = Json(std::move(order));
        auto [entry, inserted] = m_metadata.try_emplace("order", std::move(order_value));
        if (!inserted && entry->second != order_value) {
            entry->second = std::move(order_value);
            m_metadata_dirty = true;
        }
        m_metadata_dirty = m_metadata_dirty || inserted;
        m_order_dirty = false;
    }
    if (!m_metadata_dirty)
        return {};
    Json metadata(m_metadata);
    if (m_written_metadata && *m_written_metadata == metadata) {
        m_metadata_dirty = false;
        return {};
    }
    auto contents = metadata.print_json(0);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    String filename = File::relative_to(m_storage_directory, "metadata");
    auto written = File::overwrite_file_with_rename(*contents, filename);
    if (!written) {
        // Rename can succeed before directory sync fails. No old snapshot may
        // suppress the next attempt until durable state is acknowledged again.
        m_written_metadata.reset();
        return std::unexpected(std::move(written.error()));
    }
    m_written_metadata = std::move(metadata);
    m_metadata_dirty = false;
    return {};
}

}  // namespace Star
