module;

import std;
import star.string;
import star.format;
import star.json;
import star.perlin;

namespace Star {
class Assets;
class RandomService;

struct TerrainExceptionTag {
    static constexpr std::string_view name() {
        return "TerrainException";
    }
};
using TerrainException = StarError<TerrainExceptionTag, StarException>;

struct TerrainSelectorParameters {
    explicit TerrainSelectorParameters(RandomService& random);
    [[nodiscard]] static std::expected<TerrainSelectorParameters, StarException>
    create(Json const& v);

    Json to_json() const;

    TerrainSelectorParameters with_seed(std::uint64_t seed) const;
    TerrainSelectorParameters with_commonality(float commonality) const;

    unsigned worldWidth;
    float baseHeight;
    std::uint64_t seed;
    float commonality;
private:
    TerrainSelectorParameters() = default;
};

struct TerrainSelector {
    TerrainSelector(String type, Json config, TerrainSelectorParameters parameters);
    virtual ~TerrainSelector();

    // Returns a float signifying the "solid-ness" of a block, >= 0.0 should be
    // considered solid, < 0.0 should be considered open space.
    [[nodiscard]] virtual std::expected<float, StarException> get(int x, int y) const = 0;

    // Private to one selector and one x during a vertical scan. General 2-D
    // selectors still evaluate each y; only axis-independent terms are reusable.
    struct Column {
        std::optional<float> xShift, yShift;
        std::optional<std::pair<float, float>> islandLevels;
    };
    [[nodiscard]] virtual std::expected<float, StarException>
    get_in_column(int x, int y, Column&) const {
        return get(x, y);
    }

    // Only the terrain channel opts into this contract. Exact selectors may
    // contain discrete features; Affine and Smooth accept floating coordinates.
    // Warped maps each tile exactly before sampling a smooth child field.
    enum class Density { Exact, Affine, Smooth, Warped };
    struct DensityPoint {
        std::reference_wrapper<TerrainSelector const> field;
        int x;
        int y;
    };

    bool has_continuous_density() const {
        return density == Density::Affine || density == Density::Smooth;
    }
    [[nodiscard]] virtual std::expected<float, StarException> continuous(float x, float y) const;
    [[nodiscard]] virtual std::expected<DensityPoint, StarException>
    density_point(int x, int y, Column& column) const;

    String type;
    Json config;
    TerrainSelectorParameters parameters;
    Density density = Density::Exact;
    bool smoothMask = false;  // Also smooth after clamping to the mix interval [-1, 1].
protected:
    enum class NoiseBand { Unsafe, Rough, Smooth, Gentle };
    static NoiseBand noise_band(PerlinF const& noise, float const& x, float const& y);
};

class TerrainDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit TerrainDatabase(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<TerrainDatabase>, StarException>
    create(Assets const& assets);

    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    create_selector_type(String const& type, Json const& config,
                         TerrainSelectorParameters const& parameters) const;

    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    create_named_selector(String const& name, TerrainSelectorParameters const& parameters) const;

    Json store_selector(std::shared_ptr<TerrainSelector const> const& selector) const;
    [[nodiscard]] std::expected<std::shared_ptr<TerrainSelector const>, StarException>
    load_selector(Json const& store) const;
private:
    struct Config {
        String type;
        Json parameters;
    };

    StringMap<Config> terrainSelectors_;
};

}  // namespace Star

export module star.terrain_database;

export namespace Star {
using ::Star::TerrainExceptionTag;
using ::Star::TerrainException;
using ::Star::TerrainSelectorParameters;
using ::Star::TerrainSelector;
using ::Star::TerrainDatabase;
}  // namespace Star
