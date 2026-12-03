module;
import std;
import star.string;
import star.format;
import star.json;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.game_types;
import star.liquid_types;
import star.vector;

import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;

namespace Star {

struct Biome;
struct TerrainSelector;

using BiomeIndex = std::uint8_t;
inline constexpr BiomeIndex NULL_BIOME_INDEX = 0;

using TerrainSelectorIndex = std::uint32_t;
inline constexpr TerrainSelectorIndex NULL_TERRAIN_SELECTOR_INDEX = 0;

struct WorldRegionLiquids {
    LiquidId caveLiquid;
    float caveLiquidSeedDensity;

    LiquidId oceanLiquid;
    int oceanLiquidLevel;

    bool encloseLiquids;
    bool fillMicrodungeons;
};

struct WorldRegion {
    WorldRegion();
    [[nodiscard]] static std::expected<WorldRegion, StarException> create(Json const& store);

    Json to_json() const;

    TerrainSelectorIndex terrainSelectorIndex;
    TerrainSelectorIndex foregroundCaveSelectorIndex;
    TerrainSelectorIndex backgroundCaveSelectorIndex;

    BiomeIndex blockBiomeIndex;
    BiomeIndex environmentBiomeIndex;

    List<TerrainSelectorIndex> subBlockSelectorIndexes;
    List<TerrainSelectorIndex> foregroundOreSelectorIndexes;
    List<TerrainSelectorIndex> backgroundOreSelectorIndexes;

    WorldRegionLiquids regionLiquids;
};

class Root;
class WorldLayout {
    Root& root_;
    Root& get_root_() const {
        return root_;
    }
public:
    struct BlockNoise {
        [[nodiscard]] static std::expected<BlockNoise, StarException> build(Json const& config,
                                                                            std::uint64_t seed);

        BlockNoise();
        [[nodiscard]] static std::expected<BlockNoise, StarException> create(Json const& store);

        [[nodiscard]] std::expected<Json, StarException> to_json() const;

        [[nodiscard]] std::expected<Vec2I, StarException> apply(Vec2I const& input,
                                                                Vec2U const& worldSize) const;

        // Individual noise only applied for horizontal / vertical biome transitions
        PerlinF horizontalNoise;
        PerlinF verticalNoise;

        // 2 dimensional biome noise field for fine grained noise
        PerlinF xNoise;
        PerlinF yNoise;
    };

    struct RegionWeighting {
        float weight;
        int xValue;
        std::reference_wrapper<WorldRegion const> region;
    };

    [[nodiscard]] static std::expected<WorldLayout, StarException>
    build_terrestrial_layout(Root& root, TerrestrialWorldParameters const& terrestrialParameters,
                             std::uint64_t seed);
    [[nodiscard]] static std::expected<WorldLayout, StarException>
    build_asteroids_layout(Root& root, AsteroidsWorldParameters const& asteroidParameters,
                           std::uint64_t seed);
    [[nodiscard]] static std::expected<WorldLayout, StarException>
    build_floating_dungeon_layout(Root& root,
                                  FloatingDungeonWorldParameters const& floatingDungeonParameters,
                                  std::uint64_t seed);

    WorldLayout(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<WorldLayout>, StarException>
    create(Root& root, Json const& store);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    std::optional<BlockNoise> const& block_noise() const;
    std::optional<PerlinF> const& blend_noise() const;

    List<RectI> player_start_search_regions() const;

    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<Biome const> const>,
                                StarException>
    get_biome(BiomeIndex index) const;
    [[nodiscard]] std::expected<
        std::reference_wrapper<std::shared_ptr<TerrainSelector const> const>, StarException>
    get_terrain_selector(TerrainSelectorIndex index) const;

    // Will return region weighting in order of greatest to least weighting.
    [[nodiscard]] std::expected<List<RegionWeighting>, StarException> get_weighting(int x,
                                                                                    int y) const;

    [[nodiscard]] std::expected<List<RectI>, StarException>
    preview_add_biome_region(Vec2I const& position, int width) const;
    [[nodiscard]] std::expected<List<RectI>, StarException>
    preview_expand_biome_region(Vec2I const& position, int width) const;

    [[nodiscard]] std::expected<void, StarException>
    add_biome_region(TerrestrialWorldParameters const& terrestrialParameters, std::uint64_t seed,
                     Vec2I const& position, String biomeName, String const& subBlockSelector,
                     int width);
    [[nodiscard]] std::expected<void, StarException> expand_biome_region(Vec2I const& position,
                                                                         int newWidth);

    // sets the environment biome index for all regions in the current layer
    // to the biome at the specified position, and returns the name of the biome
    [[nodiscard]] std::expected<String, StarException>
    set_layer_environment_biome(Vec2I const& position);

    std::pair<std::size_t, std::size_t> find_layer_and_cell(int x, int y) const;
private:
    struct WorldLayer {
        WorldLayer();

        int yStart;
        Deque<int> boundaries;
        Deque<std::shared_ptr<WorldRegion>> cells;
    };

    struct RegionParams {
        int baseHeight;
        float threatLevel;
        std::optional<String> biomeName;
        std::optional<String> terrainSelector;
        std::optional<String> fgCaveSelector;
        std::optional<String> bgCaveSelector;
        std::optional<String> fgOreSelector;
        std::optional<String> bgOreSelector;
        std::optional<String> subBlockSelector;
        WorldRegionLiquids regionLiquids;
    };

    [[nodiscard]] std::expected<std::pair<WorldLayer, List<RectI>>, StarException>
    expand_region_in_layer_(WorldLayer targetLayer, std::size_t cellIndex, int newWidth) const;

    BiomeIndex register_biome_(std::shared_ptr<Biome const> biome);
    TerrainSelectorIndex
    append_fresh_terrain_selector_(std::shared_ptr<TerrainSelector const>&& terrainSelector);

    [[nodiscard]] std::expected<WorldRegion, StarException>
    build_region_(std::uint64_t seed, RegionParams const& regionParams);
    [[nodiscard]] std::expected<void, StarException> add_layer_(std::uint64_t seed, int yStart,
                                                                RegionParams regionParams);
    [[nodiscard]] std::expected<void, StarException>
    add_layer_(std::uint64_t seed, int yStart, int yBase, String const& primaryBiome,
               RegionParams primaryRegionParams, RegionParams primarySubRegionParams,
               List<RegionParams> secondaryRegions, List<RegionParams> secondarySubRegions,
               Vec2F secondaryRegionSize, Vec2F subRegionSize);
    [[nodiscard]] std::expected<void, StarException> finalize_(Color mainSkyColor);

    std::pair<std::size_t, int> find_containing_cell_(WorldLayer const& layer, int x) const;
    std::pair<std::size_t, int> left_cell_(WorldLayer const& layer, std::size_t cellIndex,
                                           int x) const;
    std::pair<std::size_t, int> right_cell_(WorldLayer const& layer, std::size_t cellIndex,
                                            int x) const;

    Vec2U worldSize_;

    List<std::shared_ptr<Biome const>> biomes_;
    List<std::shared_ptr<TerrainSelector const>> terrainSelectors_;

    List<WorldLayer> layers_;

    float regionBlending_;
    std::optional<BlockNoise> blockNoise_;
    std::optional<PerlinF> blendNoise_;
    List<RectI> playerStartSearchRegions_;
};

[[nodiscard]] inline std::expected<std::reference_wrapper<std::shared_ptr<Biome const> const>,
                                   StarException>
WorldLayout::get_biome(BiomeIndex index) const {
    if (index == NULL_BIOME_INDEX || index > biomes_.size())
        return std::unexpected(StarException(
            "WorldLayout::getTerrainSelector called with null or out of range BiomeIndex"));
    return std::cref(biomes_[index - 1]);
}

[[nodiscard]] inline std::expected<
    std::reference_wrapper<std::shared_ptr<TerrainSelector const> const>, StarException>
WorldLayout::get_terrain_selector(TerrainSelectorIndex index) const {
    if (index == NULL_BIOME_INDEX || index > terrainSelectors_.size())
        return std::unexpected(StarException("WorldLayout::getTerrainSelector called with null or "
                                             "out of range TerrainSelectorIndex"));
    return std::cref(terrainSelectors_[index - 1]);
}

}  // namespace Star

export module star.world_layout;

export namespace Star {
using ::Star::Biome;
using ::Star::TerrainSelector;
using ::Star::WorldRegion;
using ::Star::WorldLayout;
using ::Star::BiomeIndex;
using ::Star::NULL_BIOME_INDEX;
using ::Star::TerrainSelectorIndex;
using ::Star::NULL_TERRAIN_SELECTOR_INDEX;
using ::Star::WorldRegionLiquids;
}  // namespace Star
