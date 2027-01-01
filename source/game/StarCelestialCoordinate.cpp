import star.json_extra;
import std;
import star.text_formatter;
import star.string;
import star.format;
import star.json;
import star.json_schema;
import star.vector;
import star.celestial_coordinate;
import star.ordered_map;
import star.game_types;
import star.color;
import star.bi_map;
import star.sky_types;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.static_random;
import star.data_stream_extra;

namespace Star {

CelestialCoordinate::CelestialCoordinate() : planetaryOrbitNumber_(0), satelliteOrbitNumber_(0) {}

CelestialCoordinate::CelestialCoordinate(Vec3I location, int planetaryOrbitNumber,
                                         int satelliteOrbitNumber)
    : location_(location),
      planetaryOrbitNumber_(planetaryOrbitNumber),
      satelliteOrbitNumber_(satelliteOrbitNumber) {}

namespace {

constexpr bool valid_orbits(int planet, int satellite) noexcept {
    return planet >= 0 && satellite >= 0 && (planet != 0 || satellite == 0);
}

std::expected<CelestialCoordinate, StarException> parse_coordinate(String const& text) {
    auto nullName = text.equals_ignore_case("null");
    if (!nullName)
        return std::unexpected(std::move(nullName.error()));
    if (text.empty() || *nullName)
        return CelestialCoordinate();

    // split_any historically accepts runs of any of these three separators.
    constexpr std::string_view SEPARATORS = " _:";
    std::string_view remaining(text.utf8());
    std::array<int, 5> components{};
    std::size_t count = 0;
    for (;;) {
        auto start = remaining.find_first_not_of(SEPARATORS);
        if (start == std::string_view::npos)
            break;
        remaining.remove_prefix(start);
        auto token = remaining.substr(0, remaining.find_first_of(SEPARATORS));
        if (count == components.size())
            return std::unexpected(CelestialException("Too many celestial coordinate components"));
        auto parsed =
            std::from_chars(token.data(), token.data() + token.size(), components[count++]);
        if (parsed.ec != std::errc() || parsed.ptr != token.data() + token.size())
            return std::unexpected(CelestialException(
                Star::format("Invalid integer coordinate component '{}'", token)));
        remaining.remove_prefix(token.size());
    }
    if (count < 3 || !valid_orbits(components[3], components[4]))
        return std::unexpected(CelestialException("Invalid celestial coordinate hierarchy"));
    return CelestialCoordinate({components[0], components[1], components[2]}, components[3],
                               components[4]);
}

}  // namespace

constexpr auto CelestialCoordinate::disk_schema_() {
    constexpr auto ORBIT =
        json_fields::converted(celestial_integer<>, [](int n) { return Json(n); });
    return json_schema(json_fields::required("location", &CelestialCoordinate::location_,
                                             json_fields::converted(celestial_integer_vector<3>,
                                                                    json_from_vec3i)),
                       json_fields::defaulted("planet", &CelestialCoordinate::planetaryOrbitNumber_,
                                              0, ORBIT),
                       json_fields::defaulted("satellite",
                                              &CelestialCoordinate::satelliteOrbitNumber_, 0,
                                              ORBIT));
}

std::expected<CelestialCoordinate, StarException> CelestialCoordinate::create(Json const& value) {
    if (value.is_null())
        return CelestialCoordinate();
    if (value.is_type(Json::Type::String)) {
        auto text = value.string_ptr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto parsed = parse_coordinate(**text);
        if (!parsed)
            return std::unexpected(
                CelestialException(Star::format("Error parsing CelestialCoordinate from '{}'",
                                                **text),
                                   parsed.error()));
        return parsed;
    }
    if (!value.is_type(Json::Type::Object))
        return std::unexpected(CelestialException(
            Star::format("Improper celestial coordinate type {}", value.type_name())));

    CelestialCoordinate result;
    if (auto read = disk_schema_().read_into(value, result); !read)
        return std::unexpected(std::move(read.error()));
    if (!valid_orbits(result.planetaryOrbitNumber_, result.satelliteOrbitNumber_))
        return std::unexpected(CelestialException("Invalid celestial coordinate hierarchy"));
    return result;
}

bool CelestialCoordinate::is_null() const {
    return location_ == Vec3I() && planetaryOrbitNumber_ == 0 && satelliteOrbitNumber_ == 0;
}

bool CelestialCoordinate::is_system() const {
    return planetaryOrbitNumber_ == 0 && satelliteOrbitNumber_ == 0 && location_ != Vec3I();
}

bool CelestialCoordinate::is_planetary_body() const {
    return planetaryOrbitNumber_ > 0 && satelliteOrbitNumber_ == 0;
}

bool CelestialCoordinate::is_satellite_body() const {
    return planetaryOrbitNumber_ > 0 && satelliteOrbitNumber_ > 0;
}

Vec3I CelestialCoordinate::location() const {
    return location_;
}

std::expected<CelestialCoordinate, StarException> CelestialCoordinate::system() const {
    if (is_null())
        return std::unexpected(
            CelestialException("CelestialCoordinate::system() called on null coordinate"));
    return CelestialCoordinate(location_, 0, 0);
}

std::expected<CelestialCoordinate, StarException> CelestialCoordinate::planet() const {
    if (is_planetary_body())
        return *this;
    if (is_satellite_body())
        return CelestialCoordinate(location_, planetaryOrbitNumber_, 0);
    return std::unexpected(CelestialException(
        "CelestialCoordinate::planet() called on null or system coordinate type"));
}

std::expected<int, StarException> CelestialCoordinate::orbit_number() const {
    if (is_satellite_body())
        return satelliteOrbitNumber_;
    if (is_planetary_body())
        return planetaryOrbitNumber_;
    if (is_system())
        return 0;
    return std::unexpected(
        CelestialException("CelestialCoordinate::orbit_number() called on null coordinate"));
}

std::expected<CelestialCoordinate, StarException> CelestialCoordinate::parent() const {
    if (is_satellite_body())
        return CelestialCoordinate(location_, planetaryOrbitNumber_, 0);
    if (is_planetary_body())
        return CelestialCoordinate(location_, 0, 0);
    return std::unexpected(
        CelestialException("CelestialCoordinate::parent() called on null or system coordinate"));
}

std::expected<CelestialCoordinate, StarException>
CelestialCoordinate::child(int orbitNumber) const {
    if (orbitNumber <= 0)
        return std::unexpected(CelestialException("Child orbit number must be positive"));
    if (is_system())
        return CelestialCoordinate(location_, orbitNumber, 0);
    if (is_planetary_body())
        return CelestialCoordinate(location_, planetaryOrbitNumber_, orbitNumber);
    return std::unexpected(
        CelestialException("CelestialCoordinate::child called on null or satellite coordinate"));
}

Json CelestialCoordinate::to_json() const {
    return is_null() ? Json() : disk_schema_().encode_infallible(*this);
}

String CelestialCoordinate::id() const {
    return Star::to_string(*this);
}

double CelestialCoordinate::distance(CelestialCoordinate const& rhs) const {
    return Vec2D(double(location_[0]) - rhs.location_[0], double(location_[1]) - rhs.location_[1])
        .magnitude();
}

String CelestialCoordinate::filename() const {
    auto filename = id().utf8();
    std::replace(filename.begin(), filename.end(), ':', '_');
    return filename;
}

CelestialCoordinate::operator bool() const {
    return !is_null();
}

bool CelestialCoordinate::operator<(CelestialCoordinate const& rhs) const {
    return std::tie(location_, planetaryOrbitNumber_, satelliteOrbitNumber_) <
           std::tie(rhs.location_, rhs.planetaryOrbitNumber_, rhs.satelliteOrbitNumber_);
}

bool CelestialCoordinate::operator==(CelestialCoordinate const& rhs) const {
    return std::tie(location_, planetaryOrbitNumber_, satelliteOrbitNumber_) ==
           std::tie(rhs.location_, rhs.planetaryOrbitNumber_, rhs.satelliteOrbitNumber_);
}

bool CelestialCoordinate::operator!=(CelestialCoordinate const& rhs) const {
    return std::tie(location_, planetaryOrbitNumber_, satelliteOrbitNumber_) !=
           std::tie(rhs.location_, rhs.planetaryOrbitNumber_, rhs.satelliteOrbitNumber_);
}

void write_text(TextBuffer& buffer, CelestialCoordinate const& coord) {
    if (coord.is_null()) {
        append_text(buffer, "null");
    } else {
        std::format_to(std::back_inserter(buffer), "{}:{}:{}", coord.location_[0],
                       coord.location_[1], coord.location_[2]);

        if (coord.planetaryOrbitNumber_) {
            std::format_to(std::back_inserter(buffer), ":{}", coord.planetaryOrbitNumber_);
            if (coord.satelliteOrbitNumber_)
                std::format_to(std::back_inserter(buffer), ":{}", coord.satelliteOrbitNumber_);
        }
    }
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, CelestialCoordinate& coordinate) {
    CelestialCoordinate decoded;
    if (auto location = ds.read(decoded.location_); !location)
        return std::unexpected(std::move(location.error()));
    if (auto planet = ds.read(decoded.planetaryOrbitNumber_); !planet)
        return std::unexpected(std::move(planet.error()));
    if (auto satellite = ds.read(decoded.satelliteOrbitNumber_); !satellite)
        return std::unexpected(std::move(satellite.error()));
    if (!valid_orbits(decoded.planetaryOrbitNumber_, decoded.satelliteOrbitNumber_))
        return std::unexpected(
            CelestialException("Invalid celestial coordinate hierarchy in stream"));
    coordinate = decoded;
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialCoordinate const& coordinate) {
    if (auto location = ds.write(coordinate.location_); !location)
        return std::unexpected(std::move(location.error()));
    if (auto planet = ds.write(coordinate.planetaryOrbitNumber_); !planet)
        return std::unexpected(std::move(planet.error()));
    if (auto satellite = ds.write(coordinate.satelliteOrbitNumber_); !satellite)
        return std::unexpected(std::move(satellite.error()));
    return std::ref(ds);
}

}  // namespace Star
