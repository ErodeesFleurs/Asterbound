import std;
import star.assets;
import star.bi_map;
import star.file;
import star.format;
import star.json;
import star.json_extra;
import star.json_schema;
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
std::expected<T, StarException> read_count(Json const& value) {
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
    return std::unexpected(JsonException::format("Expected a whole number between 0 and {}",
                                                 std::numeric_limits<T>::max()));
}

std::expected<float, StarException> read_seconds(Json const& value) {
    auto number = value.as<double>();
    if (!number)
        return std::unexpected(std::move(number.error()));
    if (!is_finite(*number) || std::abs(*number) > std::numeric_limits<float>::max())
        return std::unexpected(JsonException("Value exceeds the finite float range"));
    return static_cast<float>(*number);
}

std::expected<ResourceBudget, StarException> decode_budget(Json const& limits) {
    if (!limits.is_type(Json::Type::Object))
        return std::unexpected(JsonException("budget must be an object"));
    using B = ResourceBudget;
    constexpr auto LIMIT = []<typename T>(std::string_view key, T B::* member) {
        return json_fields::read_defaulted(key, member, B{}.*member, read_count<T>);
    };
    static constexpr auto SPEC =
        json_read_schema(LIMIT("rawBytes", &B::rawBytes), LIMIT("jsonBytes", &B::jsonBytes),
                         LIMIT("imageBytes", &B::imageBytes), LIMIT("audioBytes", &B::audioBytes),
                         LIMIT("fontBytes", &B::fontBytes), LIMIT("textureBytes", &B::textureBytes),
                         LIMIT("glyphBytes", &B::glyphBytes), LIMIT("atlasBytes", &B::atlasBytes),
                         LIMIT("retirePerFrame", &B::retirePerFrame));
    ResourceBudget result;
    if (auto read = SPEC.read_into(limits, result); !read)
        return std::unexpected(std::move(read.error()));
    if (!result.retirePerFrame)
        return std::unexpected(JsonException("retirePerFrame must be positive"));
    return result;
}

std::expected<Assets::Settings, StarException> decode_assets_settings(Json const& settings) {
    using namespace json_fields;
    using S = Assets::Settings;
    static constexpr auto SPEC =
        json_read_schema(read_required("assetTimeToLive", &S::assetTimeToLive, read_seconds),
                         read_required("referenceImageTimeToLive", &S::referenceImageTimeToLive,
                                       read_seconds),
                         read_required("referenceImagePixelBudget", &S::referenceImagePixelBudget,
                                       read_count<std::uint64_t>),
                         read_required("audioDecompressLimit", &S::audioDecompressLimit,
                                       read_seconds),
                         read_required("workerPoolSize", &S::workerPoolSize, read_count<unsigned>),
                         read_optional("missingImage", &S::missingImage),
                         read_optional("missingAudio", &S::missingAudio),
                         read_required("pathIgnore", &S::pathIgnore),
                         read_required("digestIgnore", &S::digestIgnore),
                         read_if_present("budget", &S::budget, decode_budget),
                         read_defaulted("incrementalDiscovery", &S::incrementalDiscovery, true),
                         read_defaulted("autoReload", &S::autoReload, false));
    S result;
    if (auto read = SPEC.read_into(settings, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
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
    using namespace json_fields;
    using S = Root::Settings;
    static constexpr auto SPEC =
        json_read_schema(read_if_present("assetDirectories", &S::assetDirectories),
                         read_if_present("assetSources", &S::assetSources),
                         read_if_present("defaultConfiguration", &S::defaultConfiguration),
                         read_required("storageDirectory", &S::storageDirectory),
                         read_optional("logDirectory", &S::logDirectory),
                         read_defaulted("logFileBackups", &S::logFileBackups, 10u,
                                        read_count<unsigned>),
                         read_defaulted(
                             "logFileSizeLimit", &S::logFileSizeLimit,
                             [](S const& settings) { return settings.logFileSizeLimit; },
                             read_count<std::uint64_t>),
                         read_defaulted("includeUGC", &S::includeUGC, true));
    S result;
    result.assetsSettings = std::move(*assets);
    if (auto read = SPEC.read_into(boot, result); !read)
        return std::unexpected(std::move(read.error()));
    result.defaultConfiguration =
        json_merge(base_default_configuration(), defaults.additionalDefaultConfiguration,
                   result.defaultConfiguration);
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
