module;
import std;
import star.string;
import star.list;
import star.data_stream;
import star.format;
import star.json;

import star.vector;
import star.color;
import star.bi_map;

namespace Star {

struct SkyExceptionTag {
    static constexpr std::string_view name() {
        return "SkyException";
    }
};
using SkyException = StarError<SkyExceptionTag, StarException>;

enum class SkyType : std::uint8_t { Barren, Atmospheric, Atmosphereless, Orbital, Warp, Space };
inline constexpr auto SKY_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<SkyType, std::string_view>>({
        {SkyType::Barren, "barren"},
        {SkyType::Atmospheric, "atmospheric"},
        {SkyType::Atmosphereless, "atmosphereless"},
        {SkyType::Orbital, "orbital"},
        {SkyType::Warp, "warp"},
        {SkyType::Space, "space"},
    }));

enum class FlyingType : std::uint8_t { None, Disembarking, Warp, Arriving };
inline constexpr auto FLYING_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<FlyingType, std::string_view>>({
        {FlyingType::None, "none"},
        {FlyingType::Disembarking, "disembarking"},
        {FlyingType::Warp, "warp"},
        {FlyingType::Arriving, "arriving"},
    }));

enum class WarpPhase : std::int8_t { SlowingDown = -1, Maintain = 0, SpeedingUp = 1 };
inline constexpr auto WARP_PHASE_NAMES =
    sorted_enum_names(std::to_array<std::pair<WarpPhase, std::string_view>>({
        {WarpPhase::SlowingDown, "slowingdown"},
        {WarpPhase::Maintain, "maintain"},
        {WarpPhase::SpeedingUp, "speedingup"},
    }));

struct SkyColoring {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyColoring& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyColoring const& value);
    SkyColoring();
    [[nodiscard]] static std::expected<SkyColoring, StarException> create(Json const& variant);

    Json to_json() const;

    Color mainColor;

    std::pair<Color, Color> morningColors;
    std::pair<Color, Color> dayColors;
    std::pair<Color, Color> eveningColors;
    std::pair<Color, Color> nightColors;

    Color morningLightColor;
    Color dayLightColor;
    Color eveningLightColor;
    Color nightLightColor;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyColoring& skyColoring);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyColoring const& skyColoring);

enum class SkyOrbiterType { Sun, Moon, HorizonCloud, SpaceDebris };

struct SkyOrbiter {
    SkyOrbiter();
    SkyOrbiter(SkyOrbiterType type, float scale, float angle, String const& image, Vec2F position);

    SkyOrbiterType type;
    float scale;
    float angle;
    String image;
    Vec2F position;
};

struct SkyRenderData;
struct SkyRenderDefinition;

struct SkyWorldHorizon {
    SkyWorldHorizon() = default;

    bool empty() const;
    // List of L/R images for each layer of the world horizon, bottom to top.
    std::span<std::pair<String, String> const> layers() const&;
    std::span<std::pair<String, String> const> layers() const&& = delete;

    Vec2F center;

    float scale = 0;
    float rotation = 0;
private:
    friend struct SkyRenderData;
    std::shared_ptr<SkyRenderDefinition const> owner_;
};

}  // namespace Star

export module star.sky_types;

export namespace Star {
using ::Star::SkyExceptionTag;
using ::Star::SkyException;
using ::Star::SkyType;
using ::Star::SKY_TYPE_NAMES;
using ::Star::FlyingType;
using ::Star::FLYING_TYPE_NAMES;
using ::Star::WarpPhase;
using ::Star::WARP_PHASE_NAMES;
using ::Star::SkyColoring;
using ::Star::SkyOrbiterType;
using ::Star::SkyOrbiter;
using ::Star::SkyWorldHorizon;
}  // namespace Star
