#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.configuration;
import star.file;
import star.game_test;
import star.json;
import star.logging;
import star.lua;
import star.option_parser;
import star.root;
import star.root_loader;
import star.resource_budget;
import star.root_lua_bindings;
import star.string;

using namespace Star;

namespace {

template <typename Result>
concept boot_test_result = requires(Result const& result) {
    { result.has_value() } -> std::same_as<bool>;
    { result.error().what() } -> std::convertible_to<std::string_view>;
};

bool check_result(boot_test_result auto const& result, std::string_view operation,
                  std::source_location at = std::source_location::current()) {
    return result.has_value() ||
           GameTest::check(false, std::format("{}: {}", operation, result.error().what()), at);
}

const GameTestRegistration
    BOOT_NUMERIC_VALUES("RootLoaderTest", "BootNumericValuesAndReread", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_result(directory, "create private boot fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(File::remove_all(*directory), "remove boot fixture directory"); });
        auto boot = File::relative_to(*directory, "numeric.boot.config");
        auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
        if (!check_result(loader, "create Root loader"))
            return;
        String const arguments[] = {"-bootconfig", boot};

        if (!check_result(File::write_file(String(R"({
    "storageDirectory": "first-storage",
    "assetsSettings": {
      "assetTimeToLive": 0.25,
      "referenceImageTimeToLive": 12.75,
      "workerPoolSize": 3.0,
      "referenceImagePixelBudget": 123.0,
      "autoReload": true, "incrementalDiscovery": false,
      "budget": {"jsonBytes": 0, "imageBytes": 1234.0, "retirePerFrame": 7}
    },
    "logFileBackups": 4.0,
    "logFileSizeLimit": 9223372036854775808.0
  })"),
                                           boot),
                          "write fractional TTLs and integral floating-point counts"))
            return;
        auto first = loader->parse_or_die(arguments);
        if (!check_result(first, "parse fractional TTLs and integral floating-point counts"))
            return;
        auto const& settings = first->first;
        fixture.check(settings.assetsSettings.assetTimeToLive == 0.25f,
                      "retain a fractional asset TTL");
        fixture.check(settings.assetsSettings.referenceImageTimeToLive == 12.75f,
                      "retain a fractional reference image TTL");
        fixture.check(settings.assetsSettings.workerPoolSize == 3 &&
                          settings.assetsSettings.referenceImagePixelBudget == 123,
                      "accept integral floating-point asset counts without changing their values");
        auto const& assets = settings.assetsSettings;
        fixture.check(assets.autoReload && !assets.incrementalDiscovery &&
                          assets.budget.jsonBytes == 0 && assets.budget.imageBytes == 1234 &&
                          assets.budget.retirePerFrame == 7,
                      "read separate watch, byte retention and GPU retirement settings");
        fixture.check(settings.logFileBackups == 4 &&
                          settings.logFileSizeLimit == (std::uint64_t{1} << 63),
                      "accept integral floating-point log counts without changing their values");

        if (!check_result(File::write_file(String(R"({
    "storageDirectory": "second-storage",
    "assetsSettings": {"workerPoolSize": 0, "referenceImagePixelBudget": 0},
    "logFileBackups": 0,
    "logFileSizeLimit": 0
  })"),
                                           boot),
                          "replace boot file with literal zero counts"))
            return;
        auto zeros = loader->parse_or_die(arguments);
        if (!check_result(zeros, "reparse the changed file through the same loader"))
            return;
        fixture.check(settings.storageDirectory == "first-storage" &&
                          zeros->first.storageDirectory == "second-storage",
                      "reread the boot file without modifying earlier results");
        fixture.check(zeros->first.assetsSettings.workerPoolSize == 0 &&
                          zeros->first.assetsSettings.referenceImagePixelBudget == 0,
                      "preserve zero worker and pixel counts");
        fixture.check(zeros->first.logFileBackups == 0 && zeros->first.logFileSizeLimit == 0,
                      "preserve zero log counts rather than falling back to defaults");

        if (!check_result(File::write_file(String(R"({
    "storageDirectory": "third-storage",
    "logFileBackups": null,
    "logFileSizeLimit": null
  })"),
                                           boot),
                          "replace boot file with null log counts"))
            return;
        auto nullLogs = loader->parse_or_die(arguments);
        if (!check_result(nullLogs, "parse null log counts"))
            return;
        fixture.check(nullLogs->first.logFileBackups == 10 &&
                          nullLogs->first.logFileSizeLimit == 32u * 1024u * 1024u,
                      "use the numeric boot log defaults for explicit null");
    });

const GameTestRegistration BOOT_INVALID_VALUES(
    "RootLoaderTest", "BootInvalidValuesReportPathAndKey", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_result(directory, "create private boot fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(File::remove_all(*directory), "remove boot fixture directory"); });
        auto boot = File::relative_to(*directory, "invalid.boot.config");
        auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
        if (!check_result(loader, "create Root loader"))
            return;
        String const arguments[] = {"-bootconfig", boot};

        auto const aboveUnsigned =
            std::to_string(std::uint64_t(std::numeric_limits<unsigned>::max()) + 1);
        struct Case {
            std::string_view key;
            std::string_view value;
            bool assetSetting;
        };
        Case const cases[] = {
            {"budget", R"({"imageBytes":1.5})", true},
            {"budget", R"({"retirePerFrame":0})", true},
            {"budget", R"({"textureBytes":-1})", true},
            {"budget", "[]", true},
            {"autoReload", "1", true},
            {"workerPoolSize", "-1", true},
            {"workerPoolSize", aboveUnsigned, true},
            {"workerPoolSize", "1.5", true},
            {"logFileBackups", "-1", false},
            {"logFileBackups", aboveUnsigned, false},
            {"logFileBackups", "1.5", false},
            {"referenceImagePixelBudget", "-1", true},
            {"referenceImagePixelBudget", "1.5", true},
            {"logFileSizeLimit", "-1", false},
            {"logFileSizeLimit", "1.5", false},
            {"logFileSizeLimit", "18446744073709551616.0", false},
            {"audioDecompressLimit", "-1e39", true},
            {"assetTimeToLive", "1e39", true},
            {"referenceImageTimeToLive", "1e39", true},
            {"assetDirectories", "null", false},
            {"assetSources", "null", false},
            {"pathIgnore", R"(["/valid",17])", true},
        };
        for (auto const& [key, value, assetSetting] : cases) {
            auto field = std::format(R"("{}":{})", key, value);
            if (assetSetting)
                field = std::format(R"("assetsSettings":{{{}}})", field);
            auto contents = String(std::format(R"({{"storageDirectory":"storage",{}}})", field));
            if (!check_result(File::write_file(contents, boot), "write invalid boot field"))
                return;
            auto parsed = loader->parse_or_die(arguments);
            if (!fixture.check(!parsed, std::format("reject {} = {}", key, value)))
                continue;
            auto const& message = parsed.error().what();
            fixture.check(message.contains(boot.utf8()) && message.contains(key),
                          std::format("diagnose {} = {} with its boot path and key: {}", key, value,
                                      message));
        }

        if (!check_result(File::write_file(String(R"({"storageDirectory":)"), boot),
                          "write malformed boot JSON"))
            return;
        auto malformed = loader->parse_or_die(arguments);
        if (!fixture.check(!malformed, "reject malformed boot JSON"))
            return;
        auto const& message = malformed.error().what();
        fixture.check(message.contains(boot.utf8()) && malformed.error().is<JsonParsingException>(),
                      std::format("retain the parse error and boot path for malformed JSON: {}",
                                  message));
    });

const GameTestRegistration BOOT_DEFAULTS_LAYERING(
    "RootLoaderTest", "BootDefaultsLayeringAndQuietPrecedence", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_result(directory, "create private boot fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(File::remove_all(*directory), "remove boot fixture directory"); });
        auto boot = File::relative_to(*directory, "layers.boot.config");
        auto loader = RootLoader::create(
            {JsonObject{{"workerPoolSize", 5},
                        {"referenceImagePixelBudget", 123},
                        {"pathIgnore", JsonArray{"factory-path"}}},
             JsonObject{{"maxPlayers", 12},
                        {"safe", JsonObject{{"luaHttp", JsonObject{{"enabled", true},
                                                                   {"trustedSites",
                                                                    JsonArray{"factory-site"}}}}}}},
             String("factory.log"),
             LogLevel::Error,
             true,
             {}});
        if (!check_result(loader, "create Root loader with factory defaults"))
            return;
        if (!check_result(File::write_file(String(R"({
    "storageDirectory": "storage",
    "assetsSettings": {"workerPoolSize": 7, "pathIgnore": ["boot-path"], "digestIgnore": null},
    "defaultConfiguration": {"safe": {"luaHttp": {"trustedSites": ["boot-site"]}}}
  })"),
                                           boot),
                          "write boot overrides"))
            return;

        String const arguments[] = {"-bootconfig", boot};
        auto parsed = loader->parse_or_die(arguments);
        if (!check_result(parsed, "parse the layered boot settings"))
            return;
        auto const& settings = parsed->first;
        fixture.check(settings.assetDirectories.empty() && settings.assetSources.empty(),
                      "default omitted boot lists to empty");
        fixture.check(settings.logFileBackups == 10 &&
                          settings.logFileSizeLimit == 32u * 1024u * 1024u,
                      "default omitted boot log counts");
        fixture.check(settings.assetsSettings.workerPoolSize == 7 &&
                          settings.assetsSettings.referenceImagePixelBudget == 123 &&
                          settings.assetsSettings.assetTimeToLive == 30,
                      "layer base, factory and boot asset scalars in that order");
        fixture.check(settings.assetsSettings.pathIgnore == StringList{"boot-path"},
                      "replace the inherited asset array");
        fixture.check(settings.assetsSettings.digestIgnore ==
                          StringList{R"(\.ogg$)", R"(\.wav$)", R"(\.abc$)"},
                      "inherit the asset array when the boot asset override is null");
        fixture.check(settings.defaultConfiguration.get<std::int64_t>("maxPlayers") == 12,
                      "retain unoverridden factory configuration");
        auto safe = settings.defaultConfiguration.get("safe");
        if (!check_result(safe, "read the merged safe configuration"))
            return;
        auto http = safe->get("luaHttp");
        if (!check_result(http, "read the merged HTTP configuration"))
            return;
        fixture.check(safe->get<bool>("alwaysAllowClipboard") == false &&
                          http->get<bool>("enabled") == true,
                      "retain nested base and factory fields next to a boot override");
        fixture.check(http->get("trustedSites") == Json(JsonArray{"boot-site"}),
                      "replace the inherited nested configuration array");
        fixture.check(settings.quiet && settings.logFile == String("factory.log") &&
                          settings.logLevel == LogLevel::Error,
                      "retain command-option defaults when no flags are supplied");

        String const verboseArguments[] = {"-bootconfig", boot, "-verbose"};
        auto verbose = loader->parse_or_die(verboseArguments);
        if (!check_result(verbose, "parse verbose flag"))
            return;
        fixture.check(!verbose->first.quiet, "verbose overrides quiet factory default");
        String const bothArguments[] = {"-bootconfig", boot,      "-quiet",    "-verbose",
                                        "-logfile",    "cli.log", "-loglevel", "warn"};
        auto both = loader->parse_or_die(bothArguments);
        if (!check_result(both, "parse quiet and verbose flags together"))
            return;
        fixture.check(both->first.quiet, "quiet wins even when verbose is supplied later");
        fixture.check(both->first.logFile == String("cli.log") &&
                          both->first.logLevel == LogLevel::Warn,
                      "command-line logging options override factory defaults");
    });

const GameTestRegistration
    RUNTIME_CONFIG_REQUIRES_PATH("RootLoaderTest", "RuntimeConfigRequiresPath", [](GameTest&) {
        auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
        ASSERT_TRUE(loader) << loader.error().what();
        String const arguments[] = {"-runtimeconfig"};
        auto parsed = loader->parse_options(arguments);
        ASSERT_TRUE(parsed) << parsed.error().what();
        ASSERT_EQ(parsed->errors.size(), 1u);
        EXPECT_EQ(parsed->errors.front(),
                  "Option '-runtimeconfig' must be followed by an argument");
        EXPECT_FALSE(parsed->options.switches.contains("runtimeconfig"));
    });

const GameTestRegistration RUNTIME_CONFIG_OVERRIDE(
    "RootLoaderTest", "RuntimeConfigOverridePersistsAndReloadsHeadRotation", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto storage = File::relative_to(*directory, "storage");
        auto boot = File::relative_to(*directory, "sbinit.config");
        auto bootConfig =
            Json(JsonObject{{"storageDirectory", storage}, {"includeUGC", false}}).print_json();
        ASSERT_TRUE(bootConfig) << bootConfig.error().what();
        ASSERT_TRUE(File::write_file(*bootConfig, boot));

        String const defaultFile = "default.config";
        auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, defaultFile});
        ASSERT_TRUE(loader) << loader.error().what();
        String const defaultArguments[] = {"-bootconfig", boot};
        auto defaults = loader->parse_or_die(defaultArguments);
        ASSERT_TRUE(defaults) << defaults.error().what();
        EXPECT_EQ(defaults->first.runtimeConfigFile, defaultFile);

        String const overrideFile = "custom profile.config";
        String const arguments[] = {"-bootconfig", boot, "-runtimeconfig", overrideFile};
        auto initialized = loader->init_or_die(arguments);
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto selected = initialized->second.first_parameter("runtimeconfig");
        ASSERT_TRUE(selected);
        EXPECT_EQ(selected->get(), overrideFile);
        auto& root = *initialized->first;
        String const key = "humanoidHeadRotation";

        EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);  // Missing.
        auto current = root.configuration();
        ASSERT_TRUE(current) << current.error().what();
        ASSERT_TRUE((*current)->set(key, false));
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
        ASSERT_TRUE(root.reload());

        auto path = File::relative_to(storage, overrideFile);
        auto contents = File::read_file_string(path);
        ASSERT_TRUE(contents) << contents.error().what();
        auto saved = Json::parse_json(*contents);
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->get<bool>(key), false);
        EXPECT_EQ(File::is_regular_file(File::relative_to(storage, defaultFile)), false);
        auto original = root.configuration();
        ASSERT_TRUE(original) << original.error().what();
        ASSERT_NE(*current, *original);
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);

        auto replacement =
            saved->set(key, Json());  // Explicit null on disk, not an in-memory erase.
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto encoded = replacement->print_json();
        ASSERT_TRUE(encoded) << encoded.error().what();
        ASSERT_TRUE(File::overwrite_file_with_rename(*encoded, path));
        ASSERT_TRUE(root.reload());
        auto reloaded = root.configuration();
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        ASSERT_NE(*original, *reloaded);
        EXPECT_EQ((*original)->humanoid_head_rotation_enabled(), false);
        EXPECT_EQ((*reloaded)->get(key, Json(false)), Json());
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);

        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto callbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(lua->set_callbacks("root", *callbacks));
        ASSERT_TRUE(lua->eval<void>("root.setConfiguration('humanoidHeadRotation', false)"));
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
        ASSERT_TRUE(
            lua->eval<void>("root.setConfigurationPath('humanoidHeadRotation', 'invalid')"));
        auto invalid = root.humanoid_head_rotation_enabled();
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>());

        std::array const keys{std::cref(key)};
        ASSERT_TRUE((*reloaded)->set_object_path(keys, false));
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
        ASSERT_TRUE(lua->eval<void>("root.setConfigurationPath('humanoidHeadRotation', nil)"));
        EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);

        auto configuration = *reloaded;
        String const number = "fixture.numbers[0]";
        Json const initialNumber(std::int64_t{1000000000000000});
        auto reloadNumber = [&] {
            return root.reload()
                .and_then([&] { return root.configuration(); })
                .and_then([&](auto next) {
                    configuration = std::move(next);
                    return configuration->get_path(number);
                });
        };
        ASSERT_TRUE(
            configuration->set("fixture", JsonObject{{"numbers", JsonArray{initialNumber}}}));
        auto initial = reloadNumber();
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_EQ(initial->type(), Json::Type::Int);
        ASSERT_TRUE(configuration->set_path(number, 1e15));
        // A failed rename must not acknowledge this revision.
        ASSERT_TRUE(File::rename(path, path + ".backup"));
        ASSERT_TRUE(File::create_directory(path));
        EXPECT_FALSE(root.reload());
        ASSERT_TRUE(File::remove_all(path));
        auto floating = reloadNumber();
        ASSERT_TRUE(floating) << floating.error().what();
        EXPECT_EQ(floating->type(), Json::Type::Float);
        ASSERT_TRUE(configuration->set_path(number, initialNumber));
        auto integral = reloadNumber();
        ASSERT_TRUE(integral) << integral.error().what();
        EXPECT_EQ(integral->type(), Json::Type::Int);

        ASSERT_TRUE(configuration->set_path(number, 1));
        auto one = reloadNumber();
        ASSERT_TRUE(one);
        // Both 1 and 1.0 print as "1"; neither this edit nor an edit reverted
        // before saving may replace a valid external change to the file.
        auto bytes = File::read_file_string(path);
        ASSERT_TRUE(bytes);
        auto external = Json::parse_json(*bytes);
        ASSERT_TRUE(external);
        auto marker = external->set("externalMarker", true);
        ASSERT_TRUE(marker);
        auto text = marker->print_json();
        ASSERT_TRUE(text);
        ASSERT_TRUE(File::overwrite_file_with_rename(*text, path));
        ASSERT_TRUE(configuration->set_path(number, 2));
        ASSERT_TRUE(configuration->set_path(number, 1.0));
        auto normalized = reloadNumber();
        ASSERT_TRUE(normalized);
        EXPECT_EQ(normalized->type(), Json::Type::Int);
        EXPECT_EQ(configuration->get("externalMarker"), Json(true));
    });

}  // namespace
