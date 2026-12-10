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

    if (!showVersion && !showHelp && errors.empty())
        return std::move(options);

    if (showVersion && !Star::println("{}", version_string()))
        std::exit(1);

    bool const reportErrors = !showVersion && !showHelp;
    if (reportErrors) {
        for (auto const& error : errors)
            if (!Star::println("Error: {}", error))
                std::exit(1);
        if (!write_text(*stdout, "\n"))
            std::exit(1);
    }
    if ((showHelp || reportErrors) && !print_help(*stdout))
        std::exit(1);
    std::exit(reportErrors ? 1 : 0);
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
