module;
import std;
import star.resource_graph;
import star.format;
import star.string;
import star.json;
import star.weather_types;
import star.sky_types;
import star.spawn_type_database;

namespace Star {
class Root;

struct Biome;

class BiomeDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    BiomeDatabase(ConstructionKey, Root& root) : root_(root) {}
    [[nodiscard]]
    static std::expected<std::shared_ptr<BiomeDatabase>, StarException>
    create(ResourceInputs<BiomeDatabase> const& inputs, Root& root);

    StringList biome_names() const;

    [[nodiscard]]
    std::expected<float, StarException> biome_hue_shift(String const& biomeName,
                                                        std::uint64_t seed) const;
    [[nodiscard]]
    std::expected<bool, StarException> biome_has_weather(String const& biomeName) const;
    [[nodiscard]]
    std::expected<WeatherPool, StarException>
    biome_weathers(String const& biomeName, std::uint64_t seed, float threatLevel) const;
    [[nodiscard]]
    std::expected<bool, StarException> biome_is_airless(String const& biomeName) const;
    [[nodiscard]]
    std::expected<SkyColoring, StarException> biome_sky_coloring(String const& biomeName,
                                                                 std::uint64_t seed) const;
    [[nodiscard]]
    std::expected<String, StarException> biome_friendly_name(String const& biomeName) const;
    [[nodiscard]]
    std::expected<StringList, StarException> biome_status_effects(String const& biomeName) const;
    [[nodiscard]]
    std::expected<StringList, StarException> biome_ores(String const& biomeName,
                                                        float threatLevel) const;

    StringList weather_names() const;
    [[nodiscard]]
    std::expected<WeatherType, StarException> weather_type(String const& weatherName) const;

    [[nodiscard]]
    std::expected<std::shared_ptr<Biome>, StarException>
    create_biome(String const& biomeName, std::uint64_t seed, float verticalMidPoint,
                 float threatLevel) const;

    [[nodiscard]]
    std::expected<Json, StarException> biome_config(String const& biomeName) const;
private:
    Root& root_;
    struct Config {
        String path;
        Json parameters;
    };
    using ConfigMap = StringMap<Config>;

    ConfigMap biomes_;
    ConfigMap weathers_;
    SpawnProfileCache spawnProfileCache_;
};

}  // namespace Star

export module star.biome_database;

export namespace Star {
using ::Star::Biome;
using ::Star::BiomeDatabase;
}  // namespace Star
