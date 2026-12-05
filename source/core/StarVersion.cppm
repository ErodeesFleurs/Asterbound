module;
import std;

namespace Star {

extern std::string_view const PRODUCT_VERSION;
extern std::string_view const BUNDLED_ASSETS_VERSION;
extern std::string_view const BASE_GAME_VERSION;
extern std::string_view const SOURCE_IDENTIFIER;
extern std::string_view const TARGET_ARCHITECTURE;

using VersionNumber = std::uint32_t;
}  // namespace Star

export module star.version;

export namespace Star {
using ::Star::PRODUCT_VERSION;
using ::Star::BUNDLED_ASSETS_VERSION;
using ::Star::BASE_GAME_VERSION;
using ::Star::SOURCE_IDENTIFIER;
using ::Star::TARGET_ARCHITECTURE;
using ::Star::VersionNumber;
}  // namespace Star
