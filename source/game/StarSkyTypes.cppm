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
extern std::expected<EnumMap<SkyType>, StarException> const sky_type_names;

enum class FlyingType : std::uint8_t { None, Disembarking, Warp, Arriving };
extern std::expected<EnumMap<FlyingType>, StarException> const flying_type_names;

enum class WarpPhase : std::int8_t { SlowingDown = -1, Maintain = 0, SpeedingUp = 1 };
extern std::expected<EnumMap<WarpPhase>, StarException> const warp_phase_names;

struct SkyColoring {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyColoring& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyColoring const& value);
    SkyColoring();
    [[nodiscard]] static std::expected<SkyColoring, StarException> create(Json const& variant);

    Json to_json() const;

    Color main_color;

    std::pair<Color, Color> morning_colors;
    std::pair<Color, Color> day_colors;
    std::pair<Color, Color> evening_colors;
    std::pair<Color, Color> night_colors;

    Color morning_light_color;
    Color day_light_color;
    Color evening_light_color;
    Color night_light_color;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyColoring& sky_coloring);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyColoring const& sky_coloring);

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
    std::shared_ptr<SkyRenderDefinition const> owner;
};

}  // namespace Star

export module star.sky_types;

export namespace Star {
using ::Star::SkyExceptionTag;
using ::Star::SkyException;
using ::Star::SkyType;
using ::Star::sky_type_names;
using ::Star::FlyingType;
using ::Star::flying_type_names;
using ::Star::WarpPhase;
using ::Star::warp_phase_names;
using ::Star::SkyColoring;
using ::Star::SkyOrbiterType;
using ::Star::SkyOrbiter;
using ::Star::SkyWorldHorizon;
}  // namespace Star
