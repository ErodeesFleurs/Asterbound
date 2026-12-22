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
    auto id = (*player)->unique_id();
    if (!id)
        return std::unexpected(PlayerException("Player has no unique id"));
    auto playerUuid = parse_player_uuid(*id);
    if (!playerUuid)
        return std::unexpected(std::move(playerUuid.error()));
    if (*playerUuid != uuid)
        return std::unexpected(PlayerException(
            Star::format("Uuid mismatch in loaded player with filename uuid '{}'", uuid.hex())));
    return std::move(*player);
}

}  // namespace

PlayerStorage::StoredPlayerSnapshot::StoredPlayerSnapshot(Uuid uuid,
                                                          std::shared_ptr<SavedPlayer const> entry)
    : uuid_(uuid),
      entry_(std::move(entry)) {}

PlayerStorage::SavedPlayer
PlayerStorage::make_saved_player_(Json data, std::shared_ptr<String const> const& name) {
    SavedPlayer saved{std::move(data), {}, 0};
    if (name) {
        if (auto normalized = normalize_search_name(*name)) {
            saved.searchableName = std::move(normalized->first);
            saved.searchableLength = normalized->second;
        }
    }
    return saved;
}

PlayerStorage::PlayerStorage(ConstructionKey, Root& root) : root_(root) {}

std::expected<std::shared_ptr<PlayerStorage>, StarException>
PlayerStorage::create(Root& root, String const& storageDir) {
    auto storage = std::make_shared<PlayerStorage>(ConstructionKey{}, root);
    auto initialized = storage->initialize_(storageDir);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    storage->initialized_ = true;
    return storage;
}

std::expected<void, StarException> PlayerStorage::initialize_(String const& storageDir) {
    storageDirectory_ = storageDir;
    backupDirectory_ = File::relative_to(storageDirectory_, "backup");
    auto directory = File::is_directory(storageDirectory_);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (!*directory) {
        auto logged = root_.logger().info("Creating player storage directory");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return File::create_directory(storageDirectory_);
    }

    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto clearSetting = (*configuration)->get("clearPlayerFiles");
    if (!clearSetting)
        return std::unexpected(std::move(clearSetting.error()));
    auto clearPlayerFiles = clearSetting->as<bool>();
    if (!clearPlayerFiles)
        return std::unexpected(std::move(clearPlayerFiles.error()));
    auto files = File::directory_entries(storageDirectory_);
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (*clearPlayerFiles) {
        auto logged = root_.logger().info("Clearing all player files");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        for (auto const& [file, isDirectory] : *files) {
            if (!isDirectory) {
                auto removed = File::remove(File::relative_to(storageDirectory_, file));
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    } else {
        auto entityFactory = root_.content().get<EntityFactory>();
        if (!entityFactory)
            return std::unexpected(std::move(entityFactory.error()));
        constexpr std::string_view EXTENSION = ".player";
        struct ValidatedSave {
            Uuid uuid;
            Json data;
            std::shared_ptr<String const> name;
        };
        for (auto const& [file, isDirectory] : *files) {
            std::string_view bytes = file.utf8();
            if (isDirectory || !bytes.ends_with(EXTENSION))
                continue;

            String basename(bytes.substr(0, bytes.size() - EXTENSION.size()));
            String filename = File::relative_to(storageDirectory_, file);
            std::optional<Uuid> validatingUuid;
            auto loaded = [&]() -> std::expected<ValidatedSave, StarException> {
                auto json = VersionedJson::read_file(filename);
                if (!json)
                    return std::unexpected(std::move(json.error()));
                auto uuidText = json->content.get<String>("uuid");
                if (!uuidText)
                    return std::unexpected(std::move(uuidText.error()));
                auto uuid = parse_player_uuid(*uuidText);
                if (!uuid)
                    return std::unexpected(std::move(uuid.error()));
                auto data = (*entityFactory)->load_versioned_json(*json, EntityType::Player);
                if (!data)
                    return std::unexpected(std::move(data.error()));

                validatingUuid = *uuid;
                auto name = stored_name(*data);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                if (*name) {
                    if (auto length = (*name)->size(); !length)
                        return std::unexpected(std::move(length.error()));
                }
                if (auto validated = load_validated_player(**entityFactory, *uuid, *data);
                    !validated)
                    return std::unexpected(std::move(validated.error()));
                return ValidatedSave{*uuid, std::move(*data), std::move(*name)};
            }();
            if (!loaded) {
                auto message = [&] {
                    if (!validatingUuid)
                        return Star::format("Error loading player file {}, ignoring", filename);
                    auto hex = validatingUuid->hex();
                    if (hex == basename)
                        return Star::format("Failed to validate player with uuid {}", hex);
                    return Star::format("Failed to validate player with uuid {} ({}.player)", hex,
                                        basename);
                }();
                auto logged =
                    root_.logger().error_exception(message, ExceptionDiagnostic(loaded.error()));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                reservedPlayerFileNames_.insert(std::move(basename));
                continue;
            }
            auto& [uuid, data, name] = *loaded;
            if (auto existing = playerFileNames_.find_right_ref(uuid)) {
                auto logged = root_.logger().warn("Duplicate player? Skipping player file {} "
                                                  "because it has the same UUID as {}.player ({})",
                                                  file, existing->get(), uuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                reservedPlayerFileNames_.insert(basename);
                duplicatePlayerFiles_[uuid].push_back(std::move(basename));
                continue;
            }
            auto named = playerFileNames_.add(uuid, std::move(basename));
            if (!named)
                return std::unexpected(std::move(named.error()));
            savedPlayers_.try_emplace(uuid, std::make_shared<SavedPlayer const>(
                                                make_saved_player_(std::move(data), name)));
        }
    }

    auto metadata = [&]() -> std::expected<void, StarException> {
        auto contents = File::read_file_string(File::relative_to(storageDirectory_, "metadata"));
        if (!contents)
            return std::unexpected(std::move(contents.error()));
        auto json = Json::parse_json(*contents);
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto object = json->as<JsonObject>();
        if (!object)
            return std::unexpected(std::move(object.error()));
        // Validate the entire ordering before moving its first player or publishing metadata.
        std::vector<decltype(savedPlayers_.begin())> order;
        bool canonicalOrder = false;
        if (auto field = object->find("order");
            field != object->end() && !field->second.is_null()) {
            auto entries = field->second.array_ptr();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            canonicalOrder = (*entries)->size() == savedPlayers_.size();
            order.reserve(std::min((*entries)->size(), savedPlayers_.size()));
            for (auto const& item : **entries) {
                auto text = item.string_ptr();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                auto uuid = parse_player_uuid(**text);
                if (!uuid)
                    return std::unexpected(
                        std::move(uuid.error())
                            .with_context("Invalid player storage metadata order"));
                canonicalOrder =
                    canonicalOrder && (*text)->utf8().find_first_of("ABCDEF") == std::string::npos;
                auto entry = savedPlayers_.find(*uuid);
                if (entry != savedPlayers_.end())
                    order.push_back(entry);
            }
        }
        for (auto entry : order)
            savedPlayers_.move_to_back(entry);
        auto next = savedPlayers_.begin();
        orderDirty_ = !canonicalOrder || order.size() != savedPlayers_.size() ||
                      !std::ranges::all_of(order, [&](auto entry) { return entry == next++; });
        metadata_ = std::move(*object);
        writtenMetadata_ = std::move(*json);
        metadataDirty_ = false;
        return {};
    }();
    if (!metadata)
        return root_.logger()
            .warn_exception("Error loading player storage metadata file, resetting",
                            ExceptionDiagnostic(metadata.error()));
    return {};
}

PlayerStorage::~PlayerStorage() {
    if (initialized_) {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto written = write_metadata_locked_();
        locker.unlock();
        if (!written)
            EmergencyLog::error("Error saving player storage metadata: {}",
                                Star::output_exception(ExceptionDiagnostic(written.error()),
                                                       false));
    }
}

std::size_t PlayerStorage::player_count() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return savedPlayers_.size();
}

std::optional<Uuid> PlayerStorage::player_uuid_at(std::size_t index) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (index < savedPlayers_.size())
        return std::next(savedPlayers_.begin(), index)->first;
    return {};
}

std::vector<std::pair<Uuid, Json>> PlayerStorage::ordered_player_data() const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::vector<std::pair<Uuid, Json>> result;
    result.reserve(savedPlayers_.size());
    for (auto const& [uuid, entry] : savedPlayers_)
        result.emplace_back(uuid, entry->data);
    return result;
}

std::expected<std::optional<Uuid>, StarException>
PlayerStorage::player_uuid_by_name(String const& name, std::optional<Uuid> except) const {
    auto normalized = normalize_search_name(name);
    if (!normalized)
        return std::unexpected(std::move(normalized.error()));
    std::string_view query = normalized->first.utf8();
    std::optional<Uuid> uuid;
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    std::size_t shortest = std::numeric_limits<std::size_t>::max();
    for (auto const& [id, saved] : savedPlayers_) {
        if (except == id || !saved->searchableName || saved->searchableLength >= shortest)
            continue;
        // The legacy single lookup requires the last occurrence to be at offset 0.
        if (query.empty() ? saved->searchableLength == 0
                          : saved->searchableName->utf8().rfind(query) == 0) {
            shortest = saved->searchableLength;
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    List<Uuid> list;
    if (query.empty())
        list.reserve(savedPlayers_.size());
    for (auto const& [id, saved] : savedPlayers_) {
        if (except == id || !saved->searchableName)
            continue;
        if (query.empty() || std::string_view(saved->searchableName->utf8()).contains(query))
            list.push_back(id);
    }
    return list;
}

std::expected<Json, StarException> PlayerStorage::save_player(Player& player) {
    if (player.is_temporary())
        return Json();

    auto entityFactory = root_.content().get<EntityFactory>();
    if (!entityFactory)
        return std::unexpected(std::move(entityFactory.error()));
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto uuid = player.uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto data = player.disk_store();
    if (!data)
        return std::unexpected(std::move(data.error()));
    auto cached = savedPlayers_.find(*uuid);
    if (cached != savedPlayers_.end() && cached->second->data == *data)
        return std::move(*data);

    auto versionedJson = (*entityFactory)->store_versioned_json(EntityType::Player, *data);
    if (!versionedJson)
        return std::unexpected(std::move(versionedJson.error()));

    auto activeBasename = playerFileNames_.find_right_ref(*uuid);
    String newBasename;
    String filename;
    String path;
    if (activeBasename) {
        filename = activeBasename->get() + ".player";
        path = File::relative_to(storageDirectory_, filename);
    } else {
        auto hex = uuid->hex();
        newBasename = hex;
        for (std::size_t suffix = 1;; ++suffix) {
            if (!reservedPlayerFileNames_.contains(newBasename) &&
                !playerFileNames_.contains_right(newBasename)) {
                filename = newBasename + ".player";
                path = File::relative_to(storageDirectory_, filename);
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
            newBasename = Star::format("{}-{}", hex, suffix);
        }
    }

    auto name = stored_name(*data);
    auto saved = std::make_shared<SavedPlayer const>(
        make_saved_player_(*data, name ? *name : std::shared_ptr<String const>{}));
    auto written = VersionedJson::write_file(*versionedJson, path);
    if (!written)
        return std::unexpected(std::move(written.error()));
    if (cached != savedPlayers_.end()) {
        cached->second = std::move(saved);
    } else {
        auto entry = savedPlayers_.try_emplace(*uuid, std::move(saved)).first;
        auto rollback = make_scope_exit([&] { savedPlayers_.erase(entry); });
        auto named = playerFileNames_.add(*uuid, std::move(newBasename));
        if (!named)
            return std::unexpected(std::move(named.error()));
        rollback.release();
        orderDirty_ = true;
    }
    auto playerName = player.name();
    if (!playerName)
        return std::unexpected(std::move(playerName.error()));
    auto logged = root_.logger().debug("Saved player {} to {}",
                                       text::strip_escape_codes(*playerName), filename);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return std::move(*data);
}

std::optional<Json> PlayerStorage::maybe_get_player_data(Uuid const& uuid) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto saved = savedPlayers_.find_ref(uuid))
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (auto saved = savedPlayers_.find_ref(uuid))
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
    auto uuid = snapshot.uuid_;
    auto entry = snapshot.entry_;
    {
        std::unique_lock locker(mutex_, std::defer_lock);
        lock_with_diagnostics(locker);
        auto current = savedPlayers_.find_ref(uuid);
        if (!current || current->get() != entry)
            return std::shared_ptr<Player>{};
    }

    auto entityFactory = root_.content().get<EntityFactory>();
    if (!entityFactory)
        return std::unexpected(std::move(entityFactory.error()));
    auto loaded = load_validated_player(**entityFactory, uuid, entry->data);
    if (!loaded) {
        auto logged = root_.logger().error_exception("Error loading player file, ignoring",
                                                     ExceptionDiagnostic(loaded.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }

    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto current = savedPlayers_.find(uuid);
    if (current == savedPlayers_.end() || current->second != entry)
        return std::shared_ptr<Player>{};
    if (loaded)
        return std::move(*loaded);

    auto basename = playerFileNames_.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    reservedPlayerFileNames_.insert(basename->get());
    playerFileNames_.erase_left(uuid);
    savedPlayers_.erase(current);
    orderDirty_ = true;
    return std::shared_ptr<Player>{};
}

namespace {

constexpr std::array PLAYER_FILE_EXTENSIONS{std::string_view("player"),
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
        auto lastNondigit = name.find_last_not_of("0123456789");
        if (lastNondigit == std::string::npos || lastNondigit < 3 ||
            lastNondigit + 1 == name.size() || name[lastNondigit + 1] == '0' ||
            name[lastNondigit - 3] != '.')
            continue;
        auto b = name[lastNondigit - 2];
        auto a = name[lastNondigit - 1];
        auto k = name[lastNondigit];
        if ((b != 'b' && b != 'B') || (a != 'a' && a != 'A') || (k != 'k' && k != 'K'))
            continue;
        unsigned index = 0;
        bool inRange = true;
        for (char digit : std::string_view(name).substr(lastNondigit + 1)) {
            auto value = static_cast<unsigned>(digit - '0');
            if (value > maximum || index > (maximum - value) / 10) {
                inRange = false;
                break;
            }
            index = index * 10 + value;
        }
        if (inRange)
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

std::expected<bool, StarException>
PlayerStorage::delete_player(StoredPlayerSnapshot const& snapshot) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto current = savedPlayers_.find_ref(snapshot.uuid_);
    if (!current || current->get() != snapshot.entry_)
        return false;
    if (auto deleted = delete_player_locked_(snapshot.uuid_); !deleted)
        return std::unexpected(std::move(deleted.error()));
    return true;
}

std::expected<void, StarException> PlayerStorage::delete_player(Uuid const& uuid) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!savedPlayers_.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    return delete_player_locked_(uuid);
}

std::expected<void, StarException> PlayerStorage::delete_player_locked_(Uuid const& uuid) {
    auto count = player_backup_count(root_);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto basename = playerFileNames_.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));

    // Do not delete files we did not publish, or let a skipped copy resurrect the character.
    auto aliases = duplicatePlayerFiles_.find(uuid);
    if (aliases != duplicatePlayerFiles_.end()) {
        for (auto const& alias : aliases->second) {
            auto filename = File::relative_to(storageDirectory_, alias + ".player");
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
        auto directory = File::is_directory(backupDirectory_);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        if (*directory) {
            auto indices = player_backup_indices(backupDirectory_, *count);
            if (!indices)
                return std::unexpected(std::move(indices.error()));
            auto const backupPrefix = File::relative_to(backupDirectory_, basename->get());
            for (auto index : *indices) {
                for (auto extension : PLAYER_FILE_EXTENSIONS) {
                    auto removed = remove_player_file_if_present(
                        Star::format("{}.{}.bak{}", backupPrefix, extension, index));
                    if (!removed)
                        return std::unexpected(std::move(removed.error()));
                }
            }
        }
    }
    auto const storagePrefix = File::relative_to(storageDirectory_, basename->get());
    for (auto extension : PLAYER_FILE_EXTENSIONS | std::views::drop(1)) {
        auto removed =
            remove_player_file_if_present(Star::format("{}.{}", storagePrefix, extension));
        if (!removed)
            return std::unexpected(std::move(removed.error()));
    }
    // Keep the primary save until backups and sidecars are gone, so a failed
    // delete can be retried even after storage is reopened.
    auto removed = remove_player_file_if_present(storagePrefix + ".player");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    // Keep both indices intact until all removals succeed, including after partial I/O.
    savedPlayers_.remove(uuid);
    playerFileNames_.erase_left(uuid);
    if (aliases != duplicatePlayerFiles_.end())
        duplicatePlayerFiles_.erase(aliases);
    orderDirty_ = true;
    return {};
}

std::expected<WorldChunks, StarException> PlayerStorage::load_ship_data(Uuid const& uuid) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!savedPlayers_.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    auto basename = playerFileNames_.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    String filename =
        File::relative_to(storageDirectory_, Star::format("{}.shipworld", basename->get()));
    auto exists = File::exists(filename);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists) {
        auto chunks = WorldStorage::get_world_chunks_from_file(root_.logger(), filename);
        if (chunks)
            return std::move(*chunks);
        auto logged =
            root_.logger()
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
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!savedPlayers_.contains(uuid))
        return std::unexpected(
            PlayerException(Star::format("No such stored player with uuid '{}'", uuid.hex())));
    if (updates.empty())
        return {};
    auto basename = playerFileNames_.get_right(uuid);
    if (!basename)
        return std::unexpected(std::move(basename.error()));
    String filePath =
        File::relative_to(storageDirectory_, Star::format("{}.shipworld", basename->get()));
    return WorldStorage::apply_world_chunks_update_to_file(root_.logger(), filePath, updates);
}

std::expected<void, StarException> PlayerStorage::move_to_front(Uuid const& uuid) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (savedPlayers_.empty() || savedPlayers_.begin()->first != uuid) {
        auto moved = savedPlayers_.move_to_front(uuid);
        if (!moved)
            return std::unexpected(std::move(moved.error()));
        orderDirty_ = true;
    }
    return write_metadata_locked_();
}

std::expected<void, StarException> PlayerStorage::backup_cycle(Uuid const& uuid) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto count = player_backup_count(root_);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto basename = playerFileNames_.find_right_ref(uuid);
    if (!basename || !*count)
        return {};
    auto directory = File::is_directory(backupDirectory_);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    std::vector<unsigned> indices;
    if (*directory) {
        auto listed = player_backup_indices(backupDirectory_, *count - 1);
        if (!listed)
            return std::unexpected(std::move(listed.error()));
        indices = std::move(*listed);
    } else {
        auto created = File::create_directory(backupDirectory_);
        if (!created)
            return std::unexpected(std::move(created.error()));
    }
    for (auto extension : PLAYER_FILE_EXTENSIONS) {
        auto filename = Star::format("{}.{}", basename->get(), extension);
        auto target = File::relative_to(backupDirectory_, filename);
        auto backupPath = [&](unsigned index) { return Star::format("{}.bak{}", target, index); };
        for (auto index : indices | std::views::reverse) {
            auto rotated = copy_player_backup_if_regular(backupPath(index), backupPath(index + 1));
            if (!rotated)
                return std::unexpected(std::move(rotated.error()));
        }
        auto backedUp =
            copy_player_backup_if_regular(File::relative_to(storageDirectory_, filename),
                                          backupPath(1));
        if (!backedUp)
            return std::unexpected(std::move(backedUp.error()));
    }
    return {};
}

std::expected<void, StarException> PlayerStorage::set_metadata(String key, Json value) {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    // The order key is owned by the player list, not by metadata callers.
    if (key != "order") {
        auto [entry, inserted] = metadata_.try_emplace(std::move(key), std::move(value));
        if (inserted) {
            metadataDirty_ = true;
        } else {
            metadataDirty_ = metadataDirty_ || entry->second != value;
            entry->second = std::move(value);
        }
    }
    return write_metadata_locked_();
}

Json PlayerStorage::get_metadata(String const& key) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto entry = metadata_.find_ref(key);
    return entry ? entry->get() : Json();
}

std::expected<void, StarException> PlayerStorage::write_metadata_locked_() {
    if (orderDirty_) {
        JsonArray order;
        order.reserve(savedPlayers_.size());
        for (auto const& [uuid, player] : savedPlayers_)
            order.emplace_back(uuid.hex());

        auto orderValue = Json(std::move(order));
        auto [entry, inserted] = metadata_.try_emplace("order", std::move(orderValue));
        if (!inserted && entry->second != orderValue) {
            entry->second = std::move(orderValue);
            metadataDirty_ = true;
        }
        metadataDirty_ = metadataDirty_ || inserted;
        orderDirty_ = false;
    }
    if (!metadataDirty_)
        return {};
    Json metadata(metadata_);
    if (writtenMetadata_ && *writtenMetadata_ == metadata) {
        metadataDirty_ = false;
        return {};
    }
    auto contents = metadata.print_json(0);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    String filename = File::relative_to(storageDirectory_, "metadata");
    auto written = File::overwrite_file_with_rename(*contents, filename);
    if (!written) {
        // Rename can succeed before directory sync fails. No old snapshot may
        // suppress the next attempt until durable state is acknowledged again.
        writtenMetadata_.reset();
        return std::unexpected(std::move(written.error()));
    }
    writtenMetadata_ = std::move(metadata);
    metadataDirty_ = false;
    return {};
}

}  // namespace Star
