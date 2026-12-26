module;
import std;
import star.format;
import star.string;
import star.json;
import star.ordered_map;
import star.lru_cache;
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
import star.material_types;
import star.vector;
import star.poly;
import star.id_map;
import star.set;
import star.casting;
import star.strong_typedef;

import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.celestial_types;
import star.sky_parameters;

namespace Star {

class CelestialDatabase;
class WorldServer;
struct AmbientNoisesDescription;

// Reference object that describes the generation of a single world, and all
// of the world metadata.  Meant to remain static (or relatively static)
// throughout the life of a World.
class Root;
class WorldTemplate {
    Root& root_;
    Root& get_root_() const {
        return root_;
    }
public:
    struct WeatherDomain {
        String name;
        WeatherPool pool;
        int effectsMinHeight;
    };

    struct WeatherLayer {
        String name;
        std::optional<String> domain;
        int minHeight;
        int maxHeight;
    };

    struct Dungeon {
        String dungeon;
        int baseHeight;
        int baseX;
        int xVariance;
        bool force;
        bool blendWithTerrain;
    };

    struct BlockInfo {
        BiomeIndex blockBiomeIndex = NULL_BIOME_INDEX;
        BiomeIndex environmentBiomeIndex = NULL_BIOME_INDEX;

        bool biomeTransition = false;

        bool terrain = false;
        bool foregroundCave = false;
        bool backgroundCave = false;

        MaterialId foreground = EMPTY_MATERIAL_ID;
        ModId foregroundMod = NO_MOD_ID;

        MaterialId background = EMPTY_MATERIAL_ID;
        ModId backgroundMod = NO_MOD_ID;

        LiquidId caveLiquid = EMPTY_LIQUID_ID;
        float caveLiquidSeedDensity = 0.0f;

        LiquidId oceanLiquid = EMPTY_LIQUID_ID;
        int oceanLiquidLevel = 0;

        bool encloseLiquids = false;
        bool fillMicrodungeons = false;

        Json to_json() const;
    };

    // An eligible site may lack a natural biome and still accept a queued
    // distribution. Disengaged means the terrain itself forbids placement.
    struct BiomeItemSites {
        std::optional<BiomeIndex> surface, caveFloor, caveCeiling, caveBackground, ocean;
    };

    struct MicroDungeonItem {
        Vec2I position;
        float priority;
        std::shared_ptr<StringSet const> dungeonNames;
        // Zero means natural; other values index the sector's queue snapshot.
        std::size_t queueOrder;
    };

    // Creates a blank world with the given size
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, Vec2U const& size);
    // Creates a world from the given visitable celestial object.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, CelestialCoordinate const& celestialCoordinate,
           std::shared_ptr<CelestialDatabase> const& celestialDatabase);
    // Creates a world from a bare VisitableWorldParameters structure
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, std::shared_ptr<VisitableWorldParameters const> const& worldParameters,
           SkyParameters const& skyParameters, std::uint64_t seed);
    // Load a world template from the given stored data.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, Json const& store);

    [[nodiscard]] std::expected<Json, StarException> store() const;

    std::optional<CelestialParameters> const& celestial_parameters() const;
    std::shared_ptr<VisitableWorldParameters const> world_parameters() const;
    SkyParameters const& sky_parameters() const&;
    SkyParameters const& sky_parameters() const&& = delete;
    std::shared_ptr<WorldLayout> world_layout() const;

    [[nodiscard]] std::expected<void, StarException>
    set_world_parameters(std::shared_ptr<VisitableWorldParameters const> parameters);
    void set_world_layout(std::shared_ptr<WorldLayout> newLayout);

    std::uint64_t world_seed() const;
    String world_name() const;

    Vec2U size() const;

    // The average (ish) surface level for this world, off of which terrain
    // generators modify the surface height.
    float surface_level() const;

    // The constant height at which everything below is considered "underground"
    float underground_level() const;

    // returns true if the world is terrestrial and the specified position is within the
    // planet's surface layer
    bool in_surface_layer(Vec2I const& position) const;

    // If it is specified, searches the player start search region for an
    // acceptable player start area.  The block returned will be an empty block
    // above a terrain block, in a region of free space.  If no such block can be
    // found or the player start search region is not specified, returns nothing.
    [[nodiscard]] std::expected<std::optional<Vec2I>, StarException>
    find_sensible_player_start() const;

    // Add either a solid region hint or a space region hint for the given
    // polygonal region.  Blending size and weighting is configured in the
    // WorldTemplate config file.
    void add_custom_terrain_region(PolyF poly);
    void add_custom_space_region(PolyF poly);
    void clear_custom_terrains();

    [[nodiscard]] std::expected<List<RectI>, StarException>
    preview_add_biome_region(Vec2I const& position, int width);
    [[nodiscard]] std::expected<List<RectI>, StarException>
    preview_expand_biome_region(Vec2I const& position, int newWidth);

    [[nodiscard]] std::expected<void, StarException>
    add_biome_region(Vec2I const& position, String const& biomeName, String const& subBlockSelector,
                     int width);
    [[nodiscard]] std::expected<void, StarException> expand_biome_region(Vec2I const& position,
                                                                         int newWidth);
    [[nodiscard]] std::expected<void, StarException>
    set_layer_environment_biome(Vec2I const& position);

    [[nodiscard]] std::expected<List<Dungeon>, StarException> dungeons() const;

    // Is this tile block naturally outside the terrain?
    [[nodiscard]] std::expected<bool, StarException> is_outside(int x, int y) const;
    // Is this integral region of blocks outside the terrain?
    [[nodiscard]] std::expected<bool, StarException> is_outside(RectI const& region) const;

    [[nodiscard]] std::expected<BlockInfo, StarException> block_info(int x, int y) const;

    // Partial blockinfo that doesn't use terrain selectors.
    [[nodiscard]] std::expected<BlockInfo, StarException> block_biome_info(int x, int y) const;

    [[nodiscard]] std::expected<BiomeIndex, StarException> block_biome_index(int x, int y) const;
    [[nodiscard]] std::expected<BiomeIndex, StarException> environment_biome_index(int x,
                                                                                   int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    biome(BiomeIndex biomeIndex) const;

    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    block_biome(int x, int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    environment_biome(int x, int y) const;

    // Material and mod hue shifts for this biome.
    [[nodiscard]] std::expected<MaterialHue, StarException>
    biome_material_hue_shift(BiomeIndex biomeIndex, MaterialId material) const;
    [[nodiscard]] std::expected<MaterialHue, StarException>
    biome_mod_hue_shift(BiomeIndex biomeIndex, ModId mod) const;

    [[nodiscard]] std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
    ambient_noises(int x, int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
    music_track(int x, int y) const;

    StringList environment_status_effects(int x, int y) const;
    bool breathable(int x, int y) const;

    WeatherPool weathers() const;

    List<WeatherDomain> const& weather_domains() const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WeatherDomain const>>,
                                StarException>
    weather_domain(String const& name) const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WeatherLayer const>>,
                                StarException>
    weather_layer_at(Vec2I const& position) const;

    [[nodiscard]] std::expected<BiomeItemSites, StarException>
    biome_item_sites_at(Vec2I position) const;
    [[nodiscard]] std::expected<void, StarException>
    append_decorations(Vec2I position, BiomeItemSites const& sites,
                       List<BiomeItemPlacement>& output) const;
    [[nodiscard]] std::expected<void, StarException>
    append_micro_dungeons(Vec2I position, BiomeItemSites const& sites,
                          List<MicroDungeonItem>& output, std::size_t queueOrder = 0,
                          std::span<BiomeItemDistribution const> queued = {}) const;
    [[nodiscard]] std::expected<List<BiomeItemPlacement>, StarException>
    surface_decorations(Vec2I position) const;

    [[nodiscard]] std::expected<float, StarException> gravity() const;
    float threat_level() const;

    // For consistently seeding object generation at this position
    std::uint64_t seed_for(int x, int y) const;
private:
    friend class WorldServer;

    struct WorldParametersUpdate {
        std::shared_ptr<VisitableWorldParameters const> parameters;
        std::shared_ptr<AmbientNoisesDescription const> ambientOverride;
        std::shared_ptr<AmbientNoisesDescription const> musicOverride;
        List<WeatherDomain> weatherDomains;
        List<WeatherLayer> weatherLayers;
    };

    template <typename Item>
    [[nodiscard]] std::expected<void, StarException>
    append_items_(Vec2I position, BiomeItemSites const& sites, List<Item>& output,
                  std::size_t queueOrder, std::span<BiomeItemDistribution const> queued) const;

    struct CustomTerrainRegion {
        PolyF region;
        RectF paddedBounds;
        bool solid;
    };

    WorldTemplate(Root& root);

    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException> finish_generation_();
    [[nodiscard]] std::expected<WorldParametersUpdate, StarException>
    prepare_world_parameters_(std::shared_ptr<VisitableWorldParameters const> parameters) const;
    void commit_world_parameters_(WorldParametersUpdate&& update);
    [[nodiscard]] std::expected<void, StarException> determine_world_name_();

    void append_custom_terrain_region_(PolyF&& poly, bool solid);

    [[nodiscard]] std::expected<std::pair<float, float>, StarException>
    custom_terrain_weighting_(int x, int y) const;

    // Calculates block info and adds to cache
    [[nodiscard]] std::expected<BlockInfo, StarException> get_block_info_(std::uint32_t x,
                                                                          std::uint32_t y) const;
    [[nodiscard]] std::expected<BlockInfo, StarException>
    sample_block_info_(WorldLayout const& layout, std::uint32_t x, std::uint32_t y) const;

    Json templateConfig_;
    float customTerrainBlendSize_;
    float customTerrainBlendWeight_;
    // Decode once, but report malformed fields only when their sampling branches use them.
    std::expected<float, StarException> biomeTransitionThreshold_;
    std::expected<float, StarException> surfaceCaveAttenuationDist_;
    std::expected<float, StarException> surfaceCaveAttenuationFactor_;

    std::optional<CelestialParameters> celestialParameters_;
    std::shared_ptr<VisitableWorldParameters const> worldParameters_;
    std::shared_ptr<AmbientNoisesDescription const> ambientOverride_;
    std::shared_ptr<AmbientNoisesDescription const> musicOverride_;
    SkyParameters skyParameters_;
    std::uint64_t seed_;
    WorldGeometry geometry_;
    std::shared_ptr<WorldLayout> layout_;
    String worldName_;

    List<WeatherDomain> weatherDomains_;
    List<WeatherLayer> weatherLayers_;

    List<CustomTerrainRegion> customTerrainRegions_;

    struct BlockCache {
        std::mutex mutex;
        HashLruCache<Vector<std::uint32_t, 2>, BlockInfo> samples;
    };
    mutable std::array<BlockCache, 8> blockCaches_;
    std::size_t blockCacheMask_ = 0;
    void clear_block_cache_();
};

}  // namespace Star

export module star.world_template;

export namespace Star {
using ::Star::WorldTemplate;
using ::Star::CelestialDatabase;
using ::Star::AmbientNoisesDescription;
}  // namespace Star
