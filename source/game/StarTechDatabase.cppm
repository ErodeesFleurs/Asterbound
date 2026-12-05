module;

import std;
import star.string;
import star.format;
import star.json;
import star.bi_map;

namespace Star {

class Assets;

struct TechDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "TechDatabaseException";
    }
};
using TechDatabaseException = StarError<TechDatabaseExceptionTag, StarException>;

enum class TechType { Head, Body, Legs };
inline constexpr auto TECH_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<TechType, std::string_view>>(
        {{TechType::Head, "Head"}, {TechType::Body, "Body"}, {TechType::Legs, "Legs"}}));

struct TechConfig {
    Json parameters;

    TechType type;

    StringList scripts;
    std::optional<String> animationConfig;

    std::shared_ptr<String const> description;
    String icon;
};

class TechDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit TechDatabase(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<TechDatabase>, StarException>
    create(Assets const& assets);

    [[nodiscard]] std::optional<std::reference_wrapper<TechConfig const>>
    find_tech(String const& name) const&;
    std::optional<std::reference_wrapper<TechConfig const>>
    find_tech(String const&) const&& = delete;
    [[nodiscard]] std::expected<std::reference_wrapper<TechConfig const>, StarException>
    require_tech(String const& name) const&;
    std::expected<std::reference_wrapper<TechConfig const>, StarException>
    require_tech(String const&) const&& = delete;
private:
    StringMap<TechConfig> tech_;
};

}  // namespace Star

export module star.tech_database;

export namespace Star {
using ::Star::TechDatabaseExceptionTag;
using ::Star::TechDatabaseException;
using ::Star::TechDatabase;
using ::Star::TechType;
using ::Star::TECH_TYPE_NAMES;
using ::Star::TechConfig;
}  // namespace Star
