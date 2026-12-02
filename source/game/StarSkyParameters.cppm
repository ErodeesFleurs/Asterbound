module;
import star.format;
import std;
import star.string;
import star.list;
import star.data_stream;
import star.json;

import star.color;
import star.bi_map;
import star.sky_types;
import star.either;
import star.vector;
import star.celestial_coordinate;

namespace Star {

class CelestialParameters;
class CelestialDatabase;
class Root;

struct VisitableWorldParameters;

struct SkyBody {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyBody& body);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyBody const& body);

    List<std::pair<String, float>> layers;
    Vec2F position;
};

// This struct is a stripped down version of CelestialParameters that only
// contains the required information to generate a sky.  It's constructable
// from a CelestialParameters or importantly from Json.  This allows places
// without a coordinate (and therefore without CelestialParameters) to have a
// valid sky. (Instances, outposts and the like.)
// Additionally, a copy-ish constructor is provided to allow changing elements
// derived from the visitableworldparameters without reconstructing all sky
// parameters, e.g. for terraforming
struct SkyParameters {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyParameters& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyParameters const& value);
    SkyParameters();
    [[nodiscard]] static std::expected<SkyParameters, StarException>
    create(Root& root, CelestialCoordinate const& coordinate,
           std::shared_ptr<CelestialDatabase> const& celestial_database);
    [[nodiscard]] static std::expected<SkyParameters, StarException>
    create(Root& root, CelestialCoordinate const& coordinate, CelestialDatabase& celestial_database,
           CelestialParameters const& body);
    SkyParameters(SkyParameters const& old_sky_parameters,
                  std::shared_ptr<VisitableWorldParameters const> new_visitable_parameters);
    [[nodiscard]] static std::expected<SkyParameters, StarException> create(Json const& config);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds);
    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const;

    void
    read_visitable_parameters(std::shared_ptr<VisitableWorldParameters const> visitable_parameters);

    std::uint64_t seed;
    std::optional<float> day_length;
    std::optional<SkyBody> nearby_planet;
    List<SkyBody> nearby_moons;
    List<std::pair<String, String>> horizon_images;
    bool horizon_clouds = true;
    SkyType sky_type = SkyType::Barren;
    Either<SkyColoring, Color> sky_coloring;
    std::optional<float> space_level;
    std::optional<float> surface_level;
    String sun_type;
    Json settings;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyParameters& sky);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyParameters const& sky);
}  // namespace Star

export module star.sky_parameters;

export namespace Star {
using ::Star::SkyBody;
using ::Star::SkyParameters;
using ::Star::CelestialParameters;
using ::Star::CelestialDatabase;
using ::Star::VisitableWorldParameters;
}  // namespace Star
