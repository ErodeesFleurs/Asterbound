import std;
import star.persistence_runtime;
import star.assets;
import star.configuration;
import star.mod_storage;
import star.logging;
import star.format;
import star.json;
import star.string;
import star.string_view;
import star.list;
import star.ordered_map;
import star.byte_array;
import star.encode;
import star.file;
import star.sha256;

namespace Star {

PersistenceRuntime::PersistenceRuntime(Logger& logger, String const& storageDirectory,
                                       Json const& defaults,
                                       std::optional<String> const& runtimeConfigFile)
    : logger_(logger),
      storageDirectory_(storageDirectory),
      defaults_(defaults) {
    if (runtimeConfigFile)
        runtimeConfigFile_ = to_storage_path(*runtimeConfigFile);
}

PersistenceRuntime::~PersistenceRuntime() = default;

std::expected<void, StarException> PersistenceRuntime::initialize() {
    auto exists = File::is_directory(storageDirectory_);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (!*exists)
        return File::create_directory(storageDirectory_);
    return {};
}

void PersistenceRuntime::shutdown() {
    modStorage_.reset();
}

String PersistenceRuntime::to_storage_path(String const& path) const {
    return File::relative_to(storageDirectory_, File::convert_dir_separators(path));
}

std::shared_ptr<Configuration> PersistenceRuntime::configuration_copy(Json current) const {
    return std::make_shared<Configuration>(defaults_, std::move(current));
}

std::expected<Json, StarException>
PersistenceRuntime::read_configuration_(String const& path) const {
    auto contents = File::read_file_string(path);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    auto parsed = Json::parse_json(*contents);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    if (!parsed->is_type(Json::Type::Object))
        return std::unexpected(ConfigurationException("User config is not of JSON type Object"));
    auto version = parsed->get("configurationVersion", {});
    if (!version)
        return std::unexpected(std::move(version.error()));
    auto defaultVersion = defaults_.get("configurationVersion", {});
    if (!defaultVersion)
        return std::unexpected(std::move(defaultVersion.error()));
    if (*version != *defaultVersion)
        return std::unexpected(
            ConfigurationException("User config version does not match default config version"));
    auto config = parsed->as<JsonObject>();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto defaults = defaults_.object_ptr();
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    for (auto const& entry : **defaults) {
        if (!config->contains(entry.first))
            config->insert(entry.first, entry.second);
    }
    return Json(std::move(*config));
}

std::expected<std::shared_ptr<Configuration>, StarException>
PersistenceRuntime::load_configuration_() {
    if (!runtimeConfigFile_)
        return configuration_copy(defaults_);
    auto const& path = *runtimeConfigFile_;
    auto exists = File::is_regular_file(path);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (!*exists) {
        auto logged =
            logger_.info("Root: no runtime config file, creating new default runtime config");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    } else {
        auto loaded = read_configuration_(path);
        if (loaded)
            return configuration_copy(std::move(*loaded));
        auto logged = logger_.warn_exception(Star::format("Root: Failed to load user configuration "
                                                          "file {}, resetting user config",
                                                          path),
                                             ExceptionDiagnostic(loaded.error()));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        if (auto backup = File::rename(path, path + ".old"); !backup)
            return std::unexpected(std::move(backup.error()));
    }
    return configuration_copy(defaults_);
}

PersistenceRuntime::ConfigurationLock::ConfigurationLock(PersistenceRuntime& owner)
    : owner_(owner),
      configuration_(owner.configurationMutex_),
      storage_(owner.modStorageMutex_, std::defer_lock) {}

PersistenceRuntime::ConfigurationLock PersistenceRuntime::lock_configuration() & {
    return ConfigurationLock(*this);
}

std::expected<void, StarException>
PersistenceRuntime::ConfigurationLock::write_config(std::shared_ptr<Configuration> const& config) {
    if (!owner_.runtimeConfigFile_ || !config)
        return {};
    return owner_.write_config_(*config);
}

std::expected<void, StarException> PersistenceRuntime::write_config_(Configuration const& config) {
    auto snapshot = config.snapshot();
    if (savedConfigRevision_ == snapshot.revision)
        return {};

    auto root = snapshot.value.object_ptr();
    if (!root)
        return std::unexpected(std::move(root.error()));
    if (*root == lastSavedConfigRoot_.lock()) {
        savedConfigRevision_ = snapshot.revision;
        return {};
    }
    // Numeric equality does not imply identical persisted tokens (e.g. 1e+15).
    auto contents = snapshot.value.print_json(2, true);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    if (!lastWrittenConfigText_ || *lastWrittenConfigText_ != *contents) {
        auto logged =
            logger_.info("Root: Writing runtime configuration to '{}'", *runtimeConfigFile_);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        auto written = File::overwrite_file_with_rename(*contents, *runtimeConfigFile_);
        if (!written)
            return std::unexpected(std::move(written.error()));
        lastWrittenConfigText_ = std::move(*contents);
    }
    lastSavedConfigRoot_ = *root;
    savedConfigRevision_ = snapshot.revision;
    return {};
}

std::expected<void, StarException>
PersistenceRuntime::ConfigurationLock::commit(SourceIds& provisional, bool replaceConfig) {
    storage_.lock();
    for (auto const& [path, name] : provisional)
        if (owner_.modStorageIds_.contains(path) || owner_.modStorageUsedIds_.contains(name.utf8()))
            return std::unexpected(StarException("Mod storage identities changed during reload"));
    for (auto const& entry : provisional)
        owner_.modStorageUsedIds_.insert(entry.second.utf8());
    // Node transfer preserves outstanding name references and the views above.
    owner_.modStorageIds_.merge(provisional);
    if (replaceConfig)
        owner_.savedConfigRevision_.reset();
    return {};
}

std::expected<std::reference_wrapper<ModStorage>, StarException>
PersistenceRuntime::mod_storage() & {
    std::lock_guard lock(modStorageMutex_);
    if (!modStorage_) {
        auto storage = ModStorage::create(logger_, to_storage_path("modstorage"));
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        modStorage_ = std::move(*storage);
    }
    return std::ref(*modStorage_);
}

std::expected<std::reference_wrapper<String const>, StarException>
PersistenceRuntime::assign_source_id_(Assets const& assets, String const& sourcePath,
                                      ProvisionalIds provisional) {
    auto& ids = provisional ? provisional->get() : modStorageIds_;
    if (provisional)
        if (auto it = ids.find(sourcePath.utf8()); it != ids.end())
            return std::cref(it->second);
    std::unordered_set<std::string_view> pendingNames;
    auto used = [&](String const& name) {
        return modStorageUsedIds_.contains(name.utf8()) || pendingNames.contains(name.utf8());
    };

    auto paths = assets.asset_sources();
    if (std::ranges::find(paths, sourcePath) == paths.end())
        return std::unexpected(StarException("Mod storage source is not loaded"));

    // Reserve natural names before assigning generated names, so a duplicate's
    // suffix cannot take another loaded source's real metadata name.
    std::vector<std::pair<String, String>> sources;
    sources.reserve(paths.size());
    for (auto& path : paths) {
        auto metadata = assets.asset_source_metadata(path);
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        String name = File::base_name(path);
        if (auto value = metadata->find_ref("name");
            value && value->get().is_type(Json::Type::String)) {
            auto named = value->get().as<String>();
            if (!named)
                return std::unexpected(std::move(named.error()));
            if (!named->empty())
                name = std::move(*named);
        }
        sources.emplace_back(std::move(path), std::move(name));
    }
    std::unordered_set<std::string_view> naturalNames;
    naturalNames.reserve(sources.size());
    for (auto const& source : sources)
        naturalNames.insert(source.second.utf8());

    for (auto const& [path, name] : sources) {
        if (modStorageIds_.contains(path.utf8()))
            continue;
        String id = name;
        if (used(id)) {
            auto base = Star::format("{} ({})", name, File::base_name(path));
            id = base;
            if (used(id) || naturalNames.contains(id.utf8())) {
                auto digest = hex_encode(sha256(path));
                id = Star::format("{} [{}]", base, digest);
                for (std::size_t suffix = 1; used(id) || naturalNames.contains(id.utf8()); ++suffix)
                    id = Star::format("{} [{}:{}]", base, digest, suffix);
            }
        }
        auto entry = ids.emplace(path.utf8(), std::move(id)).first;
        (provisional ? pendingNames : modStorageUsedIds_).insert(entry->second.utf8());
    }
    return std::cref(ids.at(sourcePath.utf8()));
}

}  // namespace Star
