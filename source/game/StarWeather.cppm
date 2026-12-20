module;
import std;
import star.format;
import star.string;
import star.json;
import star.net_compatibility;
import star.byte_array;

import star.random;
import star.weighted_pool;
import star.color;
import star.bi_map;
import star.list;
import star.rect;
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
import star.world_geometry;

import star.net_element;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_system;

import star.vector;
namespace Star {

class Assets;
class BiomeDatabase;
class Clock;
class Projectile;
class Root;

// Callback used to determine whether weather effects should be spawned in
// the given tile location.  Other checks that enable / disable weather such as
// whether or not the region is below the underground level are performed
// separately of this, this is just to check the actual tile data.
using WeatherEffectsActiveQuery = std::function<std::expected<bool, StarException>(Vec2I)>;

struct WeatherNetState {
    NetElementBytes pool;
    NetElementFloat undergroundLevel;
    NetElementSize index;
    NetElementFloat intensity;
    NetElementFloat wind;
    NetElementTopGroup group;

    [[nodiscard]] std::expected<void, StarException> register_fields() {
        // Wire field numbers are determined by registration order.
        std::initializer_list<std::reference_wrapper<NetElement>> fields{pool, undergroundLevel,
                                                                         index, intensity, wind};
        for (auto field : fields) {
            if (auto added = group.add_net_element(field.get()); !added)
                return added;
        }
        return {};
    }
};

class ServerWeather {
public:
    [[nodiscard]]
    static std::expected<std::shared_ptr<ServerWeather>, StarException> create(Root& root);

    void setup(WeatherPool weatherPool, float undergroundLevel, WorldGeometry worldGeometry,
               WeatherEffectsActiveQuery weatherEffectsActiveQuery);

    void set_reference_clock(std::shared_ptr<Clock const> referenceClock = {});

    void set_client_visible_regions(List<RectI> regions);

    [[nodiscard]]
    std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_update(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {});

    [[nodiscard]]
    std::expected<void, StarException> update(double dt);

    // Immediately sets the active weather index. If the index is npos or out of
    // range, weather is cleared. Forced weather does not change automatically.
    [[nodiscard]]
    std::expected<void, StarException> set_weather_index(std::size_t weatherIndex,
                                                         bool force = false);
    // Immediately sets the active weather type by name. If not found, weather is
    // cleared.  Behavior of |force| is the same as above.
    [[nodiscard]]
    std::expected<void, StarException> set_weather(String const& weatherName, bool force = false);

    StringList weather_list() const;

    // Keep the current weather; clearing forcing schedules its next change.
    [[nodiscard]]
    std::expected<void, StarException> force_weather(bool force);

    float wind() const;
    float weather_intensity() const;

    StringList status_effects() const;

    List<std::shared_ptr<Projectile>> pull_new_projectiles();

    [[nodiscard]]
    std::expected<std::optional<String>, StarException> active_weather() const;
private:
    explicit ServerWeather(Root& root);
    void sync_scalar_states_();

    [[nodiscard]]
    std::expected<WeatherType, StarException> load_weather_type_(std::size_t index) const;

    [[nodiscard]]
    std::expected<double, StarException> sample_weather_duration_(WeatherType const& type) const;

    [[nodiscard]]
    std::expected<void, StarException> spawn_weather_projectiles_(float dt);

    std::reference_wrapper<Root> root_;
    WeatherPool weatherPool_;
    float undergroundLevel_;
    WorldGeometry worldGeometry_;
    WeatherEffectsActiveQuery weatherEffectsActiveQuery_;

    List<RectI> clientVisibleRegions_;
    std::uint64_t regionRevision_ = 0;
    struct SpawnCoverage {
        struct Region {
            int left;
            int right;
            int height;
        };
        using BaseRegions = SmallList<Region, 16>;

        [[nodiscard]] std::expected<void, StarException>
        gather(WorldGeometry const& geometry, List<RectI> const& clientRegions, int pad);
        void split_degenerate(BaseRegions const& baseRegions, SmallList<int, 32> const& edges);

        std::uint64_t revision = 0;
        std::optional<int> coveredPad;
        List<Region> regions;
    };
    SpawnCoverage spawnCoverage_;

    std::size_t currentWeatherIndex_;
    std::optional<WeatherType> currentWeatherType_;
    float currentWeatherIntensity_;
    float currentWind_;

    bool forceWeather_;

    std::shared_ptr<Clock const> referenceClock_;
    std::optional<double> clockTrackingTime_;

    double currentTime_;
    double lastWeatherChangeTime_;
    double nextWeatherChangeTime_;

    struct Timing {
        std::weak_ptr<Assets const> assets;
        std::uint64_t epoch;
        double cooldown;
        double warmup;
    };
    std::optional<Timing> timing_;

    List<std::shared_ptr<Projectile>> newProjectiles_;

    WeatherNetState net_;
    bool poolNeedsSync_ = true;
};

class ClientWeather {
public:
    [[nodiscard]]
    static std::expected<std::shared_ptr<ClientWeather>, StarException> create(Root& root);

    void setup(WorldGeometry worldGeometry, WeatherEffectsActiveQuery weatherEffectsActiveQuery);

    [[nodiscard]]
    std::expected<void, StarException> read_update(ByteArray const& data,
                                                   NetCompatibilityRules rules);

    [[nodiscard]]
    std::expected<void, StarException> clear();

    void set_visible_region(RectI visibleRegion);

    [[nodiscard]]
    std::expected<void, StarException> update(double dt);

    float wind() const;
    float weather_intensity() const;

    StringList status_effects() const;

    List<Particle> pull_new_particles();
    // Borrowed until the next weather update or clear; consume synchronously.
    [[nodiscard]] std::span<String const> weather_track_options() const;
    // Borrowed until the next weather update or clear.
    [[nodiscard]] std::optional<std::reference_wrapper<String const>> weather_parallax() const;

    [[nodiscard]]
    std::expected<std::optional<String>, StarException> active_weather() const;
private:
    explicit ClientWeather(Root& root);
    [[nodiscard]]
    std::expected<void, StarException> get_net_states_();

    [[nodiscard]]
    std::expected<void, StarException> spawn_weather_particles_(RectF newClientRegion, float dt);

    std::reference_wrapper<Root> root_;
    WeatherPool weatherPool_;
    float undergroundLevel_;
    WorldGeometry worldGeometry_;
    WeatherEffectsActiveQuery weatherEffectsActiveQuery_;

    std::size_t currentWeatherIndex_;
    std::optional<WeatherType> currentWeatherType_;
    std::weak_ptr<BiomeDatabase const> resolvedWeatherBiomes_;
    float currentWeatherIntensity_;
    float currentWind_;

    RectI visibleRegion_;

    List<Particle> particles_;
    RectF lastParticleVisibleRegion_;

    WeatherNetState net_;
};

}  // namespace Star

export module star.weather;

export namespace Star {
using ::Star::Clock;
using ::Star::Projectile;
using ::Star::ServerWeather;
using ::Star::ClientWeather;
using ::Star::WeatherEffectsActiveQuery;
}  // namespace Star
