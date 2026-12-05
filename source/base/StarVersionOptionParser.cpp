#include <cstdio>
import std;
import star.string;
import star.ordered_map;
import star.ordered_set;
import star.option_parser;
import star.format;
import star.version;
import star.version_option_parser;
import star.file;

namespace Star {

String VersionOptionParser::version_string() const {
    return Star::format("Asterbound{}{} v{} for v{} ({}) Source ID: {}",
                        versionName_.empty() ? "" : " ", versionName_, PRODUCT_VERSION,
                        BASE_GAME_VERSION, TARGET_ARCHITECTURE, SOURCE_IDENTIFIER);
}

void VersionOptionParser::set_version_name(String name) {
    versionName_ = std::move(name);
}

std::expected<VersionOptionParser, StarException> VersionOptionParser::create() {
    VersionOptionParser parser;
    auto initialized = parser.initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return parser;
}

std::expected<void, StarException> VersionOptionParser::initialize() {
    auto help = add_switch("help", "Show help text");
    if (!help)
        return std::unexpected(std::move(help.error()));
    return add_switch("version", "Print version info");
}

std::expected<VersionOptionParser::Options, StarException>
VersionOptionParser::parse_or_die(std::span<String const> arguments) const {
    auto parsed = OptionParser::parse_options(arguments);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto& [options, errors] = *parsed;
    bool const showVersion = options.switches.contains("version");
    bool const showHelp = options.switches.contains("help");

    if (showVersion) {
        auto written = Star::print("{}\n", version_string());
        if (!written)
            std::exit(1);
    }

    if (showHelp) {
        auto written = print_help(*stdout);
        if (!written)
            std::exit(1);
    }

    if (showVersion || showHelp)
        std::exit(0);

    if (!errors.empty()) {
        for (auto const& err : errors) {
            auto written = Star::print("Error: {}\n", err);
            if (!written)
                std::exit(1);
        }
        auto written = Star::print("\n");
        if (!written)
            std::exit(1);
        written = print_help(*stdout);
        if (!written)
            std::exit(1);
        std::exit(1);
    }

    return std::move(options);
}

std::span<String const> VersionOptionParser::command_arguments(std::span<String const> argv) {
    if (argv.empty())
        return {};
    set_command_name(File::base_name(argv.front()));
    return argv.subspan(1);
}

std::expected<VersionOptionParser::Options, StarException>
VersionOptionParser::command_parse_or_die(std::span<String const> argv) {
    return parse_or_die(command_arguments(argv));
}

}  // namespace Star
