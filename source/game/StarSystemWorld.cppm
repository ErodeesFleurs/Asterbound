module;
import star.format;
import std;
import star.string;
import star.map;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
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
import star.strong_typedef;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.uuid;
import star.warping;
import star.sky_parameters;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_system;

namespace Star {

class CelestialDatabase;
class Celestial;
class Clock;
class ClientContext;
class SystemWorldServer;
class SystemWorldClient;
class SystemObject;

struct SystemObjectConfig;

struct CelestialOrbit {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, CelestialOrbit& orbit);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, CelestialOrbit const& orbit);
    [[nodiscard]] static std::expected<CelestialOrbit, StarException> from_json(Json const& json);
    Json to_json() const;

    CelestialCoordinate target;
    int direction;
    double enterTime;
    Vec2F enterPosition;

    [[nodiscard]] std::expected<void, StarException> write(DataStream& ds) const;
    [[nodiscard]] std::expected<void, StarException> read(DataStream& ds);

    bool operator==(CelestialOrbit const& rhs) const;
};
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, CelestialOrbit& orbit);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, CelestialOrbit const& orbit);

// in transit, at a planet, orbiting a planet,, at a system object, or at a vector position
using SystemLocation =
    std::variant<std::monostate, CelestialCoordinate, CelestialOrbit, Uuid, Vec2F>;
Json json_from_system_location(SystemLocation const& location);
[[nodiscard]] std::expected<SystemLocation, StarException>
json_to_system_location(Json const& json);

struct SystemWorldConfig {
    [[nodiscard]] static std::expected<SystemWorldConfig, StarException>
    from_json(Json const& config);

    float starGravitationalConstant;
    float planetGravitationalConstant;

    Map<unsigned, float> planetSizes;
    float emptyOrbitSize;
    float unvisitablePlanetSize;
    StringMap<float> floatingDungeonWorldSizes;

    float starSize;
    Vec2F planetaryOrbitPadding;
    Vec2F satelliteOrbitPadding;

    Vec2F arrivalRange;

    float objectSpawnPadding;
    float clientObjectSpawnPadding;
    Vec2F objectSpawnInterval;
    double objectSpawnCycle;
    float minObjectOrbitTime;

    float asteroidBeamDistance;

    SkyParameters emptySkyParameters;
};

class Root;
class SystemWorld {
    Root& root_;
public:
    Root& root() const {
        return root_;
    }
public:
    SystemWorld(Root& root, std::shared_ptr<Clock const> universeClock,
                std::shared_ptr<CelestialDatabase> celestialDatabase);

    virtual ~SystemWorld() = default;

    SystemWorldConfig const& system_config() const;
    double time() const;
    Vec3I location() const;
    [[nodiscard]] std::expected<List<CelestialCoordinate>, StarException> planets() const;

    [[nodiscard]] std::expected<std::uint64_t, StarException>
    coordinate_seed(CelestialCoordinate const& coord, String const& seedMix) const;
    [[nodiscard]] std::expected<float, StarException>
    planet_orbit_distance(CelestialCoordinate const& coord) const;
    // assumes circular orbit
    float orbit_interval(float distance, bool isMoon) const;
    [[nodiscard]] std::expected<Vec2F, StarException>
    orbit_position(CelestialOrbit const& orbit) const;
    [[nodiscard]] std::expected<float, StarException>
    cluster_size(CelestialCoordinate const& planet) const;
    [[nodiscard]] std::expected<float, StarException>
    planet_size(CelestialCoordinate const& planet) const;
    [[nodiscard]] std::expected<Vec2F, StarException>
    planet_position(CelestialCoordinate const& planet) const;
    [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
    system_location_position(SystemLocation const& position) const;
    Vec2F random_arrival_position() const;
    [[nodiscard]] std::expected<std::optional<WarpAction>, StarException>
    object_warp_action(Uuid const& uuid) const;

    virtual List<std::shared_ptr<SystemObject>> objects() const = 0;
    virtual List<Uuid> object_keys() const = 0;
    virtual std::shared_ptr<SystemObject> get_object(Uuid const& uuid) const = 0;

    [[nodiscard]] std::expected<SystemObjectConfig, StarException>
    system_object_config(String const& name, Uuid const& uuid) const;
    [[nodiscard]] static std::expected<Json, StarException>
    system_object_type_config(Root& root, String const& typeName);
protected:
    [[nodiscard]] std::expected<void, StarException> initialize();
    Vec3I systemLocation;
    std::shared_ptr<CelestialDatabase> celestialDatabase;
private:
    std::shared_ptr<Clock const> universeClock_;
    SystemWorldConfig config_;
};

struct SystemObjectConfig {
    String name;

    bool moving;
    float speed;
    float orbitDistance;
    float lifeTime;

    // permanent system objects may only have a solar orbit and can never be removed
    bool permanent;

    WarpAction warpAction;
    std::optional<float> threatLevel;
    SkyParameters skyParameters;
    StringMap<String> generatedParameters;
    JsonObject parameters;
};

class SystemObject {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

    Root& root_;
    Root& get_root_() const {
        return root_;
    }
public:
    SystemObject(ConstructionKey, Root& root, SystemObjectConfig&& config, Uuid const& uuid,
                 Vec2F const& position, double spawnTime, JsonObject&& parameters);

    [[nodiscard]] static std::expected<std::shared_ptr<SystemObject>, StarException>
    create(Root& root, SystemObjectConfig config, Uuid uuid, Vec2F const& position,
           JsonObject parameters = {});
    [[nodiscard]] static std::expected<std::shared_ptr<SystemObject>, StarException>
    create(Root& root, SystemObjectConfig config, Uuid uuid, Vec2F const& position,
           double spawnTime, JsonObject parameters = {});
    [[nodiscard]] static std::expected<std::shared_ptr<SystemObject>, StarException>
    create(Root& root, SystemWorld& system, Json const& diskStore);

    Uuid uuid() const;
    String name() const;
    bool permanent() const;
    Vec2F position() const;

    WarpAction warp_action() const;
    std::optional<float> threat_level() const;
    SkyParameters sky_parameters() const;
    [[nodiscard]] std::expected<JsonObject, StarException> parameters() const;

    bool should_destroy() const;

    void enter_orbit(CelestialCoordinate const& target, Vec2F const& targetPosition, double time);
    std::optional<CelestialCoordinate> orbit_target() const;
    std::optional<CelestialOrbit> orbit() const;

    [[nodiscard]] std::expected<void, StarException> client_update(float dt);
    [[nodiscard]] std::expected<void, StarException> server_update(SystemWorldServer& system,
                                                                   float dt);

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules = {});
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<ByteArray, StarException> net_store() const;
    [[nodiscard]] std::expected<Json, StarException> disk_store() const;
private:
    friend class SystemWorldClient;
    String const& name_ref_() const {
        return config_.name;
    }
    std::optional<CelestialOrbit> const& orbit_ref_() const {
        return orbit_.get();
    }
    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<JsonObject const> const>,
                                StarException>
    mapped_parameters_();

    [[nodiscard]] std::expected<void, StarException> init_();

    void set_position_(Vec2F const& position);

    SystemObjectConfig config_;
    Uuid uuid_;
    double spawnTime_;
    JsonObject parameters_;
    std::shared_ptr<JsonObject const> mappedParameters_;

    std::optional<CelestialCoordinate> approach_;

    bool shouldDestroy_;

    NetElementTopGroup netGroup_;
    NetElementFloat xPosition_;
    NetElementFloat yPosition_;
    NetElementData<std::optional<CelestialOrbit>> orbit_;
};

class SystemClientShip {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit SystemClientShip(ConstructionKey, Uuid const& uuid);

    [[nodiscard]] static std::expected<std::shared_ptr<SystemClientShip>, StarException>
    create(SystemWorld& world, Uuid uuid, float speed, SystemLocation const& position);
    [[nodiscard]] static std::expected<std::shared_ptr<SystemClientShip>, StarException>
    create(SystemWorld& world, Uuid uuid, SystemLocation const& position);

    Uuid uuid() const;
    Vec2F position() const;
    SystemLocation system_location() const;
    SystemLocation destination() const;
    void set_destination(SystemLocation const& destination);
    void set_speed(float speed);

    bool flying() const;

    // update is only called on master
    [[nodiscard]] std::expected<void, StarException> client_update(float dt);
    [[nodiscard]] std::expected<void, StarException> server_update(SystemWorld& system, float dt);

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules = {});
    [[nodiscard]] std::expected<void, StarException>
    read_net_state(ByteArray const& data, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {});

    [[nodiscard]] std::expected<ByteArray, StarException> net_store() const;
private:
    friend class SystemWorldClient;
    SystemLocation const& system_location_ref_() const {
        return systemLocation_.get();
    }

    [[nodiscard]] std::expected<void, StarException> initialize_(SystemWorld& system, float speed,
                                                                 SystemLocation const& position);
    struct ClientShipConfig {
        float orbitDistance;
        float departTime;
        float spaceDepartTime;
    };

    void set_position_(Vec2F const& position);

    Uuid uuid_;

    ClientShipConfig config_;
    float departTimer_;
    float speed_;

    std::optional<CelestialOrbit> orbit_;

    NetElementTopGroup netGroup_;
    NetElementData<SystemLocation> systemLocation_;
    NetElementData<SystemLocation> destination_;
    NetElementFloat xPosition_;
    NetElementFloat yPosition_;
};

}  // namespace Star

export module star.system_world;

export namespace Star {
using ::Star::CelestialDatabase;
using ::Star::Celestial;
using ::Star::Clock;
using ::Star::ClientContext;
using ::Star::SystemWorld;
using ::Star::SystemWorldServer;
using ::Star::SystemClientShip;
using ::Star::SystemObject;
using ::Star::SystemObjectConfig;
using ::Star::CelestialOrbit;
using ::Star::SystemLocation;
using ::Star::json_from_system_location;
using ::Star::json_to_system_location;
using ::Star::SystemWorldConfig;
}  // namespace Star
