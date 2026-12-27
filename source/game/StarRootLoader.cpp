import std;
import star.assets;
import star.bi_map;
import star.file;
import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.logging;
import star.math_common;
import star.option_parser;
import star.ordered_set;
import star.resource_budget;
import star.root;
import star.root_loader;
import star.string;
import star.version;
import star.version_option_parser;

namespace Star {

namespace {

Json const& base_assets_settings() {
    static Json const settings =
        JsonObject{{"assetTimeToLive", 30},
                   {"referenceImageTimeToLive", 300},
                   {"referenceImagePixelBudget", 16777216},
                   {"audioDecompressLimit", 4.0},
                   {"workerPoolSize", 2},
                   {"pathIgnore",
                    JsonArray{R"(/\.)", "/~", R"(thumbs\.db$)", R"(\.bak$)", R"(\.tmp$)",
                              R"(\.zip$)", R"(\.orig$)", R"(\.fail$)", R"(\.psd$)", R"(\.tmx$)"}},
                   {"digestIgnore", JsonArray{R"(\.ogg$)", R"(\.wav$)", R"(\.abc$)"}}};
    return settings;
}

Json const& base_default_configuration() {
    static Json const configuration = [] {
        // star.version exposes the configured target as "<system> <architecture>".
        bool const windows = TARGET_ARCHITECTURE.starts_with("windows ");
        JsonObject defaults{{"configurationVersion", JsonObject{{"basic", 2}}},
                            {"gameServerPort", 21025},
                            {"gameServerBind", windows ? Json("*") : Json("::")},
                            {"serverUsers", JsonObject{}},
                            {"allowAnonymousConnections", true},
                            {"bannedUuids", JsonArray{}},
                            {"bannedIPs", JsonArray{}},
                            {"serverName", "A Starbound Server"},
                            {"maxPlayers", 8},
                            {"maxTeamSize", 4},
                            {"serverFidelity", "automatic"},
                            {"checkAssetsDigest", false},
                            {"safeScripts", true},
                            {"scriptRecursionLimit", 100},
                            {"scriptInstructionLimit", 10000000},
                            {"scriptProfilingEnabled", false},
                            {"scriptInstructionMeasureInterval", 10000},
                            {"allowAdminCommands", true},
                            {"allowAdminCommandsFromAnyone", false},
                            {"anonymousConnectionsAreAdmin", false},
                            {"connectionSettings", JsonObject{{"compression", "Zstd"}}},
                            {"clientP2PJoinable", true},
                            {"clientIPJoinable", false},
                            {"clearUniverseFiles", false},
                            {"clearPlayerFiles", false},
                            {"playerBackupFileCount", 3},
                            {"tutorialMessages", true},
                            {"interactiveHighlight", true},
                            {"monochromeLighting", false},
                            {"safe",
                             JsonObject{{"allowRemoteAssets", true},
                                        {"alwaysAllowClipboard", false},
                                        {"enableImGui", false},
                                        {"luaHttp", JsonObject{{"enabled", false},
                                                               {"trustedSites", JsonArray{}}}}}},
                            {"crafting", JsonObject{{"filterHaveMaterials", false}}},
                            {"inventory", JsonObject{{"pickupToActionBar", true}}},
                            {"discord",
                             JsonObject{{"activityDetails", "<playerName> | <worldName>"}}}};
        if (windows) {
            defaults["queryServerBind"] = "*";
            defaults["rconServerBind"] = "*";
        }
        return Json(std::move(defaults));
    }();
    return configuration;
}

std::expected<Json, StarException> read_boot_config(String const& path) {
    auto contents = File::read_file_string(path);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    return Json::parse_json(*contents);
}

template <typename T>
concept boot_count =
    std::unsigned_integral<T> && !std::same_as<T, bool> && std::numeric_limits<T>::digits <= 64;

template <boot_count T>
std::expected<T, StarException> read_count(Json const& object, String const& key,
                                           std::optional<T> fallback = {}) {
    auto field = object.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()).with_context(key.utf8()));
    if (*field && !(*field)->get().is_null()) {
        auto const& value = (*field)->get();
        if (value.type() == Json::Type::Int) {
            auto integer = *value.as<std::int64_t>();
            if (std::in_range<T>(integer))
                return static_cast<T>(integer);
        } else if (value.type() == Json::Type::Float) {
            auto number = *value.as<double>();
            // An exclusive power of two stays exact even when max(T) rounds up as a double.
            if (is_finite(number) && number >= 0 &&
                number < std::ldexp(1.0, std::numeric_limits<T>::digits) &&
                number == std::trunc(number))
                return static_cast<T>(number);
        }
    } else if (fallback) {
        return *fallback;
    }
    return std::unexpected(JsonException::format("{} must be a whole number between 0 and {}", key,
                                                 std::numeric_limits<T>::max()));
}

std::expected<float, StarException> read_seconds(Json const& object, String const& key) {
    auto number = object.get<double>(key);
    if (!number)
        return std::unexpected(std::move(number.error()).with_context(key.utf8()));
    if (!is_finite(*number) || std::abs(*number) > std::numeric_limits<float>::max())
        return std::unexpected(JsonException::format("{} exceeds the finite float range", key));
    return static_cast<float>(*number);
}

std::expected<StringList, StarException> read_string_list(Json const& object, String const& key,
                                                          bool required) {
    auto field = object.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()).with_context(key.utf8()));
    if (!*field) {
        if (required)
            return std::unexpected(JsonException::format("Missing {}", key));
        return StringList{};
    }
    auto list = json_decode<StringList>((*field)->get());
    if (!list)
        return std::unexpected(std::move(list.error()).with_context(key.utf8()));
    return list;
}

std::expected<ResourceBudget, StarException> decode_budget(Json const& settings) {
    auto limits = settings.get("budget", JsonObject{});
    if (!limits)
        return std::unexpected(std::move(limits.error()));
    if (!limits->is_type(Json::Type::Object))
        return std::unexpected(JsonException("budget must be an object"));
    ResourceBudget result;
    for (auto const& [key, field] : {std::pair{String("rawBytes"), std::ref(result.rawBytes)},
                                     {"jsonBytes", std::ref(result.jsonBytes)},
                                     {"imageBytes", std::ref(result.imageBytes)},
                                     {"audioBytes", std::ref(result.audioBytes)},
                                     {"fontBytes", std::ref(result.fontBytes)},
                                     {"textureBytes", std::ref(result.textureBytes)},
                                     {"glyphBytes", std::ref(result.glyphBytes)},
                                     {"atlasBytes", std::ref(result.atlasBytes)}}) {
        auto value = read_count<std::uint64_t>(*limits, key, field.get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.get() = *value;
    }
    auto retire = read_count<std::size_t>(*limits, "retirePerFrame", result.retirePerFrame);
    if (!retire)
        return std::unexpected(std::move(retire.error()));
    if (!*retire)
        return std::unexpected(JsonException("retirePerFrame must be positive"));
    result.retirePerFrame = *retire;
    return result;
}

std::expected<Assets::Settings, StarException> decode_assets_settings(Json const& settings) {
    auto ttl = read_seconds(settings, "assetTimeToLive");
    if (!ttl)
        return std::unexpected(std::move(ttl.error()));
    auto referenceTtl = read_seconds(settings, "referenceImageTimeToLive");
    if (!referenceTtl)
        return std::unexpected(std::move(referenceTtl.error()));
    auto budget = read_count<std::uint64_t>(settings, "referenceImagePixelBudget");
    if (!budget)
        return std::unexpected(std::move(budget.error()));
    auto decompress = read_seconds(settings, "audioDecompressLimit");
    if (!decompress)
        return std::unexpected(std::move(decompress.error()));
    auto workers = read_count<unsigned>(settings, "workerPoolSize");
    if (!workers)
        return std::unexpected(std::move(workers.error()));
    auto image = settings.opt<String>("missingImage");
    if (!image)
        return std::unexpected(std::move(image.error()).with_context("missingImage"));
    auto audio = settings.opt<String>("missingAudio");
    if (!audio)
        return std::unexpected(std::move(audio.error()).with_context("missingAudio"));
    auto paths = read_string_list(settings, "pathIgnore", true);
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    auto digests = read_string_list(settings, "digestIgnore", true);
    if (!digests)
        return std::unexpected(std::move(digests.error()));
    auto limits = decode_budget(settings);
    if (!limits)
        return std::unexpected(std::move(limits.error()).with_context("budget"));
    auto incremental = settings.get<bool>("incrementalDiscovery", true);
    if (!incremental)
        return std::unexpected(std::move(incremental.error()).with_context("incrementalDiscovery"));
    auto automatic = settings.get<bool>("autoReload", false);
    if (!automatic)
        return std::unexpected(std::move(automatic.error()).with_context("autoReload"));
    return Assets::Settings{.assetTimeToLive = *ttl,
                            .audioDecompressLimit = *decompress,
                            .workerPoolSize = *workers,
                            .missingImage = std::move(*image),
                            .missingAudio = std::move(*audio),
                            .pathIgnore = std::move(*paths),
                            .digestIgnore = std::move(*digests),
                            .referenceImageTimeToLive = *referenceTtl,
                            .referenceImagePixelBudget = *budget,
                            .budget = *limits,
                            .incrementalDiscovery = *incremental,
                            .autoReload = *automatic};
}

std::expected<Root::Settings, StarException>
decode_boot_settings(Json const& boot, RootLoader::Defaults const& defaults,
                     OptionParser::Options const& options) {
    auto extraAssets = boot.get("assetsSettings", {});
    if (!extraAssets)
        return std::unexpected(std::move(extraAssets.error()).with_context("assetsSettings"));
    auto assets = decode_assets_settings(
        json_merge(base_assets_settings(), defaults.additionalAssetsSettings, *extraAssets));
    if (!assets)
        return std::unexpected(std::move(assets.error()).with_context("assetsSettings"));
    auto directories = read_string_list(boot, "assetDirectories", false);
    if (!directories)
        return std::unexpected(std::move(directories.error()));
    auto sources = read_string_list(boot, "assetSources", false);
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    auto extraDefaults = boot.get("defaultConfiguration", {});
    if (!extraDefaults)
        return std::unexpected(
            std::move(extraDefaults.error()).with_context("defaultConfiguration"));
    auto storage = boot.get<String>("storageDirectory");
    if (!storage)
        return std::unexpected(std::move(storage.error()).with_context("storageDirectory"));
    auto logDirectory = boot.opt<String>("logDirectory");
    if (!logDirectory)
        return std::unexpected(std::move(logDirectory.error()).with_context("logDirectory"));
    Root::Settings result;
    auto backups = read_count<unsigned>(boot, "logFileBackups", 10);
    if (!backups)
        return std::unexpected(std::move(backups.error()));
    auto limit = read_count<std::uint64_t>(boot, "logFileSizeLimit", result.logFileSizeLimit);
    if (!limit)
        return std::unexpected(std::move(limit.error()));
    auto ugc = boot.get<bool>("includeUGC", true);
    if (!ugc)
        return std::unexpected(std::move(ugc.error()).with_context("includeUGC"));
    result.assetsSettings = std::move(*assets);
    result.assetDirectories = std::move(*directories);
    result.assetSources = std::move(*sources);
    result.defaultConfiguration =
        json_merge(base_default_configuration(), defaults.additionalDefaultConfiguration,
                   *extraDefaults);
    result.storageDirectory = std::move(*storage);
    result.logDirectory = std::move(*logDirectory);
    result.logFileBackups = *backups;
    result.logFileSizeLimit = *limit;
    result.includeUGC = *ugc;
    auto logfile = options.first_parameter("logfile");
    result.logFile = logfile ? logfile->get() : defaults.logFile;
    result.logLevel = defaults.logLevel;
    if (auto level = options.first_parameter("loglevel")) {
        auto parsed = enum_value<LOG_LEVEL_NAMES>(level->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()).with_context("-loglevel"));
        result.logLevel = *parsed;
    }
    result.quiet = options.switches.contains("quiet") ||
                   (defaults.quiet && !options.switches.contains("verbose"));
    auto runtime = options.first_parameter("runtimeconfig");
    result.runtimeConfigFile = runtime ? runtime->get() : defaults.runtimeConfigFile;
    return result;
}

}  // namespace

RootLoader::RootLoader(Defaults defaults) : defaults_(std::move(defaults)) {}

std::expected<RootLoader, StarException> RootLoader::create(Defaults defaults) {
    RootLoader loader(std::move(defaults));
    if (auto base = loader.initialize(); !base)
        return std::unexpected(std::move(base.error()));
    if (auto boot = loader.add_parameter("bootconfig", "bootconfig", Optional,
                                         "Boot time configuration file, defaults to sbinit.config");
        !boot)
        return std::unexpected(std::move(boot.error()));
    if (auto logfile =
            loader.add_parameter("logfile", "logfile", Optional,
                                 Star::format("Log to the given filename in the configured log "
                                              "directory, defaults to {}",
                                              loader.defaults_.logFile ? *loader.defaults_.logFile
                                                                       : "no log file"));
        !logfile)
        return std::unexpected(std::move(logfile.error()));
    auto levelName = enum_name<LOG_LEVEL_NAMES>(loader.defaults_.logLevel);
    if (!levelName)
        return std::unexpected(std::move(levelName.error()));
    if (auto loglevel = loader.add_parameter("loglevel", "level", Optional,
                                             Star::format("Sets the logging level "
                                                          "(debug|info|warn|error), defaults to {}",
                                                          *levelName));
        !loglevel)
        return std::unexpected(std::move(loglevel.error()));
    auto quiet = loader.add_switch("quiet", Star::format("Do not log to stdout, defaults to {}",
                                                         loader.defaults_.quiet));
    if (!quiet)
        return std::unexpected(std::move(quiet.error()));
    if (auto verbose = loader.add_switch("verbose", Star::format("Log to stdout, defaults to {}",
                                                                 !loader.defaults_.quiet));
        !verbose)
        return std::unexpected(std::move(verbose.error()));
    if (auto runtime =
            loader.add_parameter("runtimeconfig", "path", Optional,
                                 Star::format("Sets the runtime configuration file relative "
                                              "to the storage directory, defaults to {}",
                                              loader.defaults_.runtimeConfigFile
                                                  ? *loader.defaults_.runtimeConfigFile
                                                  : "no storage file"));
        !runtime)
        return std::unexpected(std::move(runtime.error()));
    return loader;
}

std::expected<std::pair<Root::Settings, RootLoader::Options>, StarException>
RootLoader::parse_or_die(std::span<String const> arguments) const {
    auto options = VersionOptionParser::parse_or_die(arguments);
    if (!options)
        return std::unexpected(std::move(options.error()));
    static String const defaultPath = "sbinit.config";
    auto selected = options->first_parameter("bootconfig");
    auto const& path = selected ? selected->get() : defaultPath;
    auto settings = read_boot_config(path).and_then(
        [&](Json const& boot) { return decode_boot_settings(boot, defaults_, *options); });
    if (!settings)
        return std::unexpected(
            std::move(settings.error())
                .with_context(Star::format("Could not perform initial Root load from '{}'", path)));
    return std::pair{std::move(*settings), std::move(*options)};
}

std::expected<std::pair<std::unique_ptr<Root>, RootLoader::Options>, StarException>
RootLoader::init_or_die(std::span<String const> arguments) const {
    auto parsed = parse_or_die(arguments);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto root = Root::create(std::move(parsed->first));
    if (!root)
        return std::unexpected(std::move(root.error()));
    return std::pair{std::move(*root), std::move(parsed->second)};
}

std::expected<std::pair<Root::Settings, RootLoader::Options>, StarException>
RootLoader::command_parse_or_die(std::span<String const> argv) {
    return parse_or_die(command_arguments(argv));
}

std::expected<std::pair<std::unique_ptr<Root>, RootLoader::Options>, StarException>
RootLoader::command_init_or_die(std::span<String const> argv) {
    return init_or_die(command_arguments(argv));
}

}  // namespace Star
