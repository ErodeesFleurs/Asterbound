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
    LiquidId caveLiquid = EMPTY_LIQUID_ID;
    float caveLiquidSeedDensity = 0.0f;

    LiquidId oceanLiquid = EMPTY_LIQUID_ID;
    int oceanLiquidLevel = 0;

    bool encloseLiquids = false;
    bool fillMicrodungeons = false;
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

class Assets;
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
    // Up to three cell images in each of two contributing layers.
    using RegionWeightings = SmallList<RegionWeighting, 6>;

    class SamplingWindow;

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

    List<RectI> const& player_start_search_regions() const&;
    List<RectI> const& player_start_search_regions() const&& = delete;

    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<Biome const> const>,
                                StarException>
    get_biome(BiomeIndex index) const;
    [[nodiscard]] std::expected<
        std::reference_wrapper<std::shared_ptr<TerrainSelector const> const>, StarException>
    get_terrain_selector(TerrainSelectorIndex index) const;

    // Returns region contributions in order of greatest to least weighting.
    [[nodiscard]] RegionWeightings get_weighting(int x, int y) const;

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

    [[nodiscard]] std::expected<void, StarException>
    set_layer_environment_biome(Vec2I const& position);

    // Exact starts belong to the new layer; editing below the first uses that first layer.
    [[nodiscard]] std::optional<std::size_t> find_layer(int y) const;
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>>
    find_layer_and_cell(int x, int y) const;
private:
    struct WorldLayer {
        WorldLayer();

        int yStart;
        Deque<int> boundaries;
        Deque<std::shared_ptr<WorldRegion const>> cells;
    };

    static constexpr std::size_t NO_LAYER = std::numeric_limits<std::size_t>::max();

    struct WeightingRow {
        int y;
        std::size_t layer = NO_LAYER;
        std::size_t adjacent = NO_LAYER;
        float weight = 1.0f;
        float adjacentWeight = 0.0f;
    };

    // Store raw cell weights: the row factor must divide the sum before
    // multiplying each weight. Normalizing the column first changes rounding.
    struct WeightingColumn {
        std::size_t layer = NO_LAYER;
        int x = 0;
        int wrappedX = 0;
        std::size_t cell = 0;
        float inner = 0.0f;
        float left = 0.0f;
        float right = 0.0f;
        float total = 0.0f;
    };

    [[nodiscard]] WeightingRow weighting_row_(int y) const;
    [[nodiscard]] WeightingColumn weighting_column_(std::size_t layerIndex, int x) const;
    template <typename Lookup>
    [[nodiscard]] RegionWeightings combine_weightings_(WeightingRow const& row,
                                                       Lookup&& column) const;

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

    // Read these once per layout at their original first point of use.
    struct TerrestrialLayerSettings {
        Assets const& assets;
        std::optional<bool> useSecondaryEnvironmentBiomeIndex{};
        std::optional<int> playerStartSearchYRange{};
    };

    struct RegionEdit {
        std::size_t layerIndex;
        std::size_t cellIndex;
        std::int64_t left;
        std::int64_t right;
        int previousWidth;
    };

    [[nodiscard]] RegionEdit add_region_edit_(std::size_t layerIndex, int x, int width) const;
    [[nodiscard]] std::expected<std::optional<RegionEdit>, StarException>
    expand_region_edit_(Vec2I const& position, int width) const;
    [[nodiscard]] List<RectI> region_edit_rects_(RegionEdit const& edit) const;
    void apply_region_edit_(RegionEdit const& edit, std::shared_ptr<WorldRegion const> region);

    [[nodiscard]] std::expected<BiomeIndex, StarException>
    register_biome_(std::shared_ptr<Biome const> biome);
    [[nodiscard]] std::expected<TerrainSelectorIndex, StarException>
    append_fresh_terrain_selector_(std::shared_ptr<TerrainSelector const>&& terrainSelector);

    [[nodiscard]] std::expected<WorldRegion, StarException>
    build_region_(std::uint64_t seed, RegionParams const& regionParams);
    [[nodiscard]] std::expected<void, StarException> add_layer_(std::uint64_t seed, int yStart,
                                                                RegionParams const& regionParams);
    [[nodiscard]] std::expected<void, StarException>
    add_layer_(std::uint64_t seed, TerrestrialWorldParameters const& parameters,
               TerrestrialWorldParameters::TerrestrialLayer const& terrestrialLayer,
               TerrestrialLayerSettings& settings);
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

// Partition-local scratch for one immutable layout, its noise and world size.
// Reset the window before using a revised layout. No region references are retained.
class WorldLayout::SamplingWindow {
public:
    [[nodiscard]] RegionWeightings get_weighting(WorldLayout const& layout, int x, int y);
    [[nodiscard]] std::expected<Vec2I, StarException>
    apply(BlockNoise const& noise, Vec2I const& input, Vec2U const& worldSize);

    // A weighting hit reuses the row and every contributing layer's column.
    std::uint64_t weightingCalls = 0;
    std::uint64_t weightingHits = 0;
    // Each hit avoids one successful axis sample, at its original point of use.
    std::uint64_t verticalHits = 0;
    std::uint64_t horizontalHits = 0;
private:
    static constexpr std::size_t RUN = 32;

    struct VerticalSample {
        int x;
        Vec2F projection;
        float value;
    };

    struct HorizontalSample {
        int y;
        float value;
    };

    std::array<std::optional<VerticalSample>, RUN> vertical_;
    std::array<std::optional<HorizontalSample>, RUN> horizontal_;
    // Leave room for displaced rows and two overlapping runs in adjacent layers.
    std::array<std::optional<WeightingRow>, 2 * RUN> rows_;
    std::array<WeightingColumn, 2 * RUN> columns_;
};

[[nodiscard]] inline std::expected<std::reference_wrapper<std::shared_ptr<Biome const> const>,
                                   StarException>
WorldLayout::get_biome(BiomeIndex index) const {
    if (index == NULL_BIOME_INDEX || index > biomes_.size())
        return std::unexpected(
            StarException("WorldLayout::get_biome called with null or out of range BiomeIndex"));
    return std::cref(biomes_[index - 1]);
}

[[nodiscard]] inline std::expected<
    std::reference_wrapper<std::shared_ptr<TerrainSelector const> const>, StarException>
WorldLayout::get_terrain_selector(TerrainSelectorIndex index) const {
    if (index == NULL_TERRAIN_SELECTOR_INDEX || index > terrainSelectors_.size())
        return std::unexpected(StarException("WorldLayout::get_terrain_selector called with null "
                                             "or out of range TerrainSelectorIndex"));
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
