#include <cstdio>
import star.io_device;
import star.json;
import star.json_schema;
import star.asset_source;
import star.string;
import star.directory_asset_source;
import star.thread;
import star.json_extra;
import star.file;
import star.ordered_map;
import star.ordered_set;
import star.option_parser;
import std;
import star.format;
import star.output_proxy;
import star.version_option_parser;
import star.packed_asset_source;
import star.logging;
import star.native_runtime;

using namespace Star;

[[nodiscard]]
static std::expected<int, StarException> pack_assets(std::span<String const> argv) {
    Logger logger;
    auto startTime = std::chrono::steady_clock::now();

    auto parser = VersionOptionParser::create();
    if (!parser)
        return std::unexpected(std::move(parser.error()));
    auto& optionParser = *parser;
    optionParser.set_version_name("Asset Packer");
    optionParser.set_summary("Packs asset folder into a starbound .pak file");
    if (auto configParameter =
            optionParser.add_parameter("c", "configFile", OptionParser::Optional,
                                       "JSON file with ignore lists and ordering info");
        !configParameter)
        return std::unexpected(std::move(configParameter.error()));
    if (auto serverSwitch = optionParser.add_switch("s", "Enable server mode"); !serverSwitch)
        return std::unexpected(std::move(serverSwitch.error()));
    if (auto verboseSwitch = optionParser.add_switch("v", "Verbose, list each file added");
        !verboseSwitch)
        return std::unexpected(std::move(verboseSwitch.error()));
    optionParser.add_argument("assets folder path", OptionParser::Required,
                              "Path to the assets to be packed");
    optionParser.add_argument("output filename", OptionParser::Required, "Output pak file");

    auto parsed = optionParser.command_parse_or_die(argv);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto& opts = *parsed;
    auto assetsArgument = opts.arguments.at(0);
    if (!assetsArgument)
        return std::unexpected(std::move(assetsArgument.error()));
    auto const& assetsFolderPath = assetsArgument->get();
    auto outputArgument = opts.arguments.at(1);
    if (!outputArgument)
        return std::unexpected(std::move(outputArgument.error()));
    String outputFilename = std::move(outputArgument->get());

    struct PackConfig {
        StringList globalIgnore;
        StringList serverIgnore;
        StringList extensionOrdering;
    } config;
    if (auto configArgument = opts.first_parameter("c")) {
        auto const& configFile = configArgument->get();
        auto configFileContents = File::read_file_string(configFile);
        if (!configFileContents) {
            if (!configFileContents.error().is<IOException>())
                return std::unexpected(std::move(configFileContents.error()));
            if (auto written =
                    Star::print(*stderr, "Could not open specified configFile: {}\n", configFile);
                !written)
                return std::unexpected(std::move(written.error()));
            if (auto written = Star::print(*stderr, "For the following reason: {}\n",
                                           Star::output_exception(ExceptionDiagnostic(
                                                                      configFileContents.error()),
                                                                  false));
                !written)
                return std::unexpected(std::move(written.error()));
            return 1;
        }

        auto configFileJson = Json::parse_json(*configFileContents);
        if (!configFileJson) {
            if (!configFileJson.error().is<JsonParsingException>())
                return std::unexpected(std::move(configFileJson.error()));
            if (auto written =
                    Star::print(*stderr, "Could not parse the specified configFile: {}\n",
                                configFile);
                !written)
                return std::unexpected(std::move(written.error()));
            if (auto written =
                    Star::print(*stderr, "For the following reason: {}\n",
                                Star::output_exception(ExceptionDiagnostic(configFileJson.error()),
                                                       false));
                !written)
                return std::unexpected(std::move(written.error()));
            return 1;
        }

        using namespace json_fields;
        constexpr auto GLOBAL = read_if_present("globalIgnore", &PackConfig::globalIgnore);
        constexpr auto ORDER = read_if_present("extensionOrdering", &PackConfig::extensionOrdering);
        constexpr auto CLIENT = json_read_schema(GLOBAL, ORDER);
        constexpr auto SERVER =
            json_read_schema(GLOBAL, read_if_present("serverIgnore", &PackConfig::serverIgnore),
                             ORDER);
        auto configRead = opts.switches.contains("s") ? SERVER.read_into(*configFileJson, config)
                                                      : CLIENT.read_into(*configFileJson, config);
        if (!configRead) {
            if (!configRead.error().is<JsonException>())
                return std::unexpected(std::move(configRead.error()));
            if (auto written =
                    Star::print(*stderr, "Could not read the asset_packer config file {}\n",
                                configFile);
                !written)
                return std::unexpected(std::move(written.error()));
            if (auto written =
                    Star::print(*stderr, "{}\n",
                                Star::output_exception(ExceptionDiagnostic(configRead.error()),
                                                       false));
                !written)
                return std::unexpected(std::move(written.error()));
            return 1;
        }
    }

    PackedAssetSource::BuildProgressCallback progressCallback;
    if (opts.switches.contains("v"))
        progressCallback = [](std::size_t, std::size_t, String const& filePath,
                              String const& assetPath) {
            return Star::print("Adding file '{}' to the target pak as '{}'\n", filePath, assetPath);
        };

    auto outputDirectory = File::full_path(File::dir_name(outputFilename));
    if (!outputDirectory)
        return std::unexpected(std::move(outputDirectory.error()));
    outputFilename = File::relative_to(*outputDirectory, File::base_name(outputFilename));
    if (!config.serverIgnore.empty())
        config.globalIgnore.append_range(std::move(config.serverIgnore));
    auto directorySource = DirectoryAssetSource::create(logger, assetsFolderPath, config.globalIgnore);
    if (!directorySource)
        return std::unexpected(std::move(directorySource.error()));
    if (auto built = PackedAssetSource::build(**directorySource, outputFilename, config.extensionOrdering,
                                              progressCallback);
        !built)
        return std::unexpected(std::move(built.error()));

    if (auto written =
            Star::print("Output packed assets to {} in {}s\n", outputFilename,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime)
                            .count());
        !written)
        return std::unexpected(std::move(written.error()));
    return 0;
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    if (!nativeRuntime) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(nativeRuntime.error()),
                                                   true));
            !written)
            return 1;
        return 1;
    }
    auto result = pack_assets(native_arguments(argc, argv));
    if (!result) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return *result;
}
