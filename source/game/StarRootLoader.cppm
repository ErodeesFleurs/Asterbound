module;
import std;
import star.format;
import star.json;
import star.logging;
import star.root;
import star.string;
import star.version_option_parser;

namespace Star {

// Parses command line flags and returns an owned Root instance configured from
// them.
//
// It is designed to load settings first from the settings passed into the
// factory, then from the required boot config file, then from any passed
// in command line flags.  Besides -version, the accepted command line flags
// are:
//
// -bootconfig <bootconfig> - sets path to the boot configuration file, defaults to sbinit.config
// -logfile <logfile> - sets the log filename relative to logDirectory, or storageDirectory if unset
// -loglevel <level> - sets logging level
// -quiet - turns off stdout logging
// -verbose - turns on stdout logging
// -runtimeconfig <path> - sets the runtime configuration file relative to the root storage directory
//
// The boot config file can contain the following options:
// 'assetDirectories' - Asset source search directories
// 'logFileBackups' - Number of backups shared by startup and size-based rotation (default 10)
// 'logFileSizeLimit' - Maximum active log bytes before rotation (default 33554432; 0 disables)
// 'storageDirectory' - Primary Root storage directory
// 'assetsSettings' - Merged with base assets settings
// 'defaultConfiguration' - Merged with base default configuration
class RootLoader : public VersionOptionParser {
public:
    struct Defaults {
        // Merged on top of the base assets settings hard-coded in RootLoader.
        Json additional_assets_settings;

        // Merged on top of the base default configuration hard-coded in RootLoader.
        Json additional_default_configuration;

        // Relative to logDirectory, or storageDirectory if unset.
        std::optional<String> log_file;

        // The minimum log level to write to any log sink
        LogLevel log_level;

        // If true, doesn't write any logging to stdout, only to the log file if
        // given.
        bool quiet;

        // If given, will write changed configuration to the given file within the
        // storage directory.
        std::optional<String> runtime_config_file;
    };

    [[nodiscard]] static std::expected<RootLoader, StarException> create(Defaults defaults);

    [[nodiscard]] std::expected<std::pair<Root::Settings, Options>, StarException>
    parse_or_die(std::span<String const> arguments) const;
    [[nodiscard]] std::expected<std::pair<std::unique_ptr<Root>, Options>, StarException>
    init_or_die(std::span<String const> arguments) const;

    [[nodiscard]] std::expected<std::pair<Root::Settings, Options>, StarException>
    command_parse_or_die(std::span<String const> argv);
    [[nodiscard]] std::expected<std::pair<std::unique_ptr<Root>, Options>, StarException>
    command_init_or_die(std::span<String const> argv);
private:
    explicit RootLoader(Defaults defaults);

    Defaults m_defaults;
};

}  // namespace Star

export module star.root_loader;

export namespace Star {
using ::Star::RootLoader;
}
