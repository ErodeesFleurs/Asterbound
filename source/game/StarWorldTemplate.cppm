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

template <typename Sink, typename... Args>
concept biome_item_sink = requires(Sink& sink, Args&&... args) {
    { sink(std::forward<Args>(args)...) } -> std::same_as<void>;
};

template <typename Visitor>
concept natural_biome_distribution_visitor =
    requires(Visitor& visit, int x, int y, List<BiomeItemDistribution> const& distributions,
             BiomePlacementArea area, BiomePlacementMode mode) {
        {
            visit(x, y, distributions, area, mode)
        } -> std::same_as<std::expected<void, StarException>>;
    };

// Reference object that describes the generation of a single world, and all
// of the world metadata.  Meant to remain static (or relatively static)
// throughout the life of a World.
class Root;
class WorldTemplate {
    Root& m_root;
    Root& root() const {
        return m_root;
    }

    // Declaration order is the order in which valid items enter the placement sort.
    enum class BiomeItemSite { Surface, CaveFloor, CaveCeiling, CaveBackground, Ocean, Count };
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
        int base_height;
        int base_x;
        int x_variance;
        bool force;
        bool blend_with_terrain;
    };

    struct BlockInfo {
        BiomeIndex blockBiomeIndex = NullBiomeIndex;
        BiomeIndex environmentBiomeIndex = NullBiomeIndex;

        bool biomeTransition = false;

        bool terrain = false;
        bool foregroundCave = false;
        bool backgroundCave = false;

        MaterialId foreground = empty_material_id;
        ModId foregroundMod = no_mod_id;

        MaterialId background = empty_material_id;
        ModId backgroundMod = no_mod_id;

        LiquidId caveLiquid = empty_liquid_id;
        float caveLiquidSeedDensity = 0.0f;

        LiquidId oceanLiquid = empty_liquid_id;
        int oceanLiquidLevel = 0;

        bool encloseLiquids = false;
        bool fillMicrodungeons = false;

        Json toJson() const;
    };

    using BiomeItemValidity = std::array<bool, static_cast<std::size_t>(BiomeItemSite::Count)>;

    struct MicroDungeonItem {
        Vec2I position;
        float priority;
        // Null marks a non-dungeon sample that must still participate in sorting.
        std::shared_ptr<StringSet const> dungeon_names;
    };
private:
    template <typename Item>
    requires(std::same_as<Item, BiomeItemPlacement> || std::same_as<Item, MicroDungeonItem>)
    struct BiomeItemBuckets {
        // Potential items that would spawn at the given block assuming it is at
        // the surface.
        List<Item> surface_biome_items;
        // ... Or on a cave surface.
        List<Item> cave_surface_biome_items;
        // ... Or on a cave ceiling.
        List<Item> cave_ceiling_biome_items;
        // ... Or on a cave background wall.
        List<Item> cave_background_biome_items;
        // ... Or in the ocean
        List<Item> ocean_items;

        template <biome_item_sink<Item> Sink>
        void append_valid(BiomeItemValidity const& validity, Sink&& sink) {
            for (std::size_t index = 0; index < validity.size(); ++index) {
                auto& items = bucket(static_cast<BiomeItemSite>(index));
                if (validity[index]) {
                    for (auto& item : items)
                        sink(std::move(item));
                }
                items.clear();
            }
        }

        List<Item>& bucket(BiomeItemSite site) {
            switch (site) {
                case BiomeItemSite::Surface:
                    return surface_biome_items;
                case BiomeItemSite::CaveFloor:
                    return cave_surface_biome_items;
                case BiomeItemSite::CaveCeiling:
                    return cave_ceiling_biome_items;
                case BiomeItemSite::CaveBackground:
                    return cave_background_biome_items;
                case BiomeItemSite::Ocean:
                    return ocean_items;
                case BiomeItemSite::Count:
                    break;
            }
            std::unreachable();
        }
    };
public:
    using PotentialBiomeItems = BiomeItemBuckets<BiomeItemPlacement>;
    using PotentialMicroDungeonItems = BiomeItemBuckets<MicroDungeonItem>;

    // Creates a blank world with the given size
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, Vec2U const& size);
    // Creates a world from the given visitable celestial object.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, CelestialCoordinate const& celestialCoordinate,
           std::shared_ptr<CelestialDatabase> const& celestial_database);
    // Creates a world from a bare VisitableWorldParameters structure
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, std::shared_ptr<VisitableWorldParameters const> const& worldParameters,
           SkyParameters const& skyParameters, std::uint64_t seed);
    // Load a world template from the given stored data.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldTemplate>, StarException>
    create(Root& root, Json const& store);

    [[nodiscard]] std::expected<Json, StarException> store() const;

    std::optional<CelestialParameters> const& celestial_parameters() const;
    std::shared_ptr<VisitableWorldParameters const> worldParameters() const;
    SkyParameters const& sky_parameters() const&;
    SkyParameters const& sky_parameters() const&& = delete;
    std::shared_ptr<WorldLayout> worldLayout() const;

    [[nodiscard]] std::expected<void, StarException>
    set_world_parameters(std::shared_ptr<VisitableWorldParameters const> parameters);
    void setWorldLayout(std::shared_ptr<WorldLayout> newLayout);

    std::uint64_t worldSeed() const;
    String worldName() const;

    Vec2U size() const;

    // The average (ish) surface level for this world, off of which terrain
    // generators modify the surface height.
    float surfaceLevel() const;

    // The constant height at which everything below is considered "underground"
    float undergroundLevel() const;

    // returns true if the world is terrestrial and the specified position is within the
    // planet's surface layer
    bool inSurfaceLayer(Vec2I const& position) const;

    // If it is specified, searches the player start search region for an
    // acceptable player start area.  The block returned will be an empty block
    // above a terrain block, in a region of free space.  If no such block can be
    // found or the player start search region is not specified, returns nothing.
    [[nodiscard]] std::expected<std::optional<Vec2I>, StarException>
    findSensiblePlayerStart() const;

    // Add either a solid region hint or a space region hint for the given
    // polygonal region.  Blending size and weighting is configured in the
    // WorldTemplate config file.
    void addCustomTerrainRegion(PolyF poly);
    void addCustomSpaceRegion(PolyF poly);
    void clearCustomTerrains();

    [[nodiscard]] std::expected<List<RectI>, StarException>
    previewAddBiomeRegion(Vec2I const& position, int width);
    [[nodiscard]] std::expected<List<RectI>, StarException>
    previewExpandBiomeRegion(Vec2I const& position, int newWidth);

    [[nodiscard]] std::expected<void, StarException> addBiomeRegion(Vec2I const& position,
                                                                    String const& biomeName,
                                                                    String const& subBlockSelector,
                                                                    int width);
    [[nodiscard]] std::expected<void, StarException> expandBiomeRegion(Vec2I const& position,
                                                                       int newWidth);

    [[nodiscard]] std::expected<List<Dungeon>, StarException> dungeons() const;

    // Is this tile block naturally outside the terrain?
    [[nodiscard]] std::expected<bool, StarException> isOutside(int x, int y) const;
    // Is this integral region of blocks outside the terrain?
    [[nodiscard]] std::expected<bool, StarException> isOutside(RectI const& region) const;

    [[nodiscard]] std::expected<BlockInfo, StarException> blockInfo(int x, int y) const;

    // Partial blockinfo that doesn't use terrain selectors.
    [[nodiscard]] std::expected<BlockInfo, StarException> blockBiomeInfo(int x, int y) const;

    [[nodiscard]] std::expected<BiomeIndex, StarException> blockBiomeIndex(int x, int y) const;
    [[nodiscard]] std::expected<BiomeIndex, StarException> environmentBiomeIndex(int x,
                                                                                 int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    biome(BiomeIndex biomeIndex) const;

    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    blockBiome(int x, int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<Biome const>, StarException>
    environmentBiome(int x, int y) const;

    // Material and mod hue shifts for this biome.
    [[nodiscard]] std::expected<MaterialHue, StarException>
    biome_material_hue_shift(BiomeIndex biome_index, MaterialId material) const;
    [[nodiscard]] std::expected<MaterialHue, StarException> biomeModHueShift(BiomeIndex biomeIndex,
                                                                             ModId mod) const;

    [[nodiscard]] std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
    ambient_noises(int x, int y) const;
    [[nodiscard]] std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
    music_track(int x, int y) const;

    StringList environmentStatusEffects(int x, int y) const;
    bool breathable(int x, int y) const;

    WeatherPool weathers() const;

    List<WeatherDomain> const& weatherDomains() const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WeatherDomain const>>,
                                StarException>
    weatherDomain(String const& name) const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<WeatherLayer const>>,
                                StarException>
    weatherLayerAt(Vec2I const& position) const;

    // Return potential items that would spawn at the given block.
    [[nodiscard]] std::expected<void, StarException> add_potential_biome_items(
        int x, int y, PotentialBiomeItems& items, List<BiomeItemDistribution> const& distributions,
        BiomePlacementArea area, std::optional<BiomePlacementMode> mode = {}) const;
    [[nodiscard]] std::expected<PotentialBiomeItems, StarException>
    potential_biome_items_at(int x, int y) const;

    // Return only the potential items that can spawn at the given block.
    [[nodiscard]] std::expected<List<BiomeItemPlacement>, StarException>
    valid_biome_items(int x, int y, PotentialBiomeItems potential_biome_items) const;

    // Sample before checking terrain so rejected sites still surface sampling errors.
    [[nodiscard]] std::expected<void, StarException>
    potential_micro_dungeon_items_at(int x, int y, PotentialMicroDungeonItems& items) const;
    [[nodiscard]] std::expected<void, StarException>
    add_potential_micro_dungeon_items(int x, int y, PotentialMicroDungeonItems& items,
                                      List<BiomeItemDistribution> const& distributions) const;
    [[nodiscard]] std::expected<BiomeItemValidity, StarException>
    biome_item_validity_at(int x, int y) const;

    [[nodiscard]] std::expected<float, StarException> gravity() const;
    float threatLevel() const;

    // For consistently seeding object generation at this position
    std::uint64_t seedFor(int x, int y) const;
private:
    friend class WorldServer;

    struct WorldParametersUpdate {
        std::shared_ptr<VisitableWorldParameters const> parameters;
        std::shared_ptr<AmbientNoisesDescription const> ambient_override;
        std::shared_ptr<AmbientNoisesDescription const> music_override;
        List<WeatherDomain> weather_domains;
        List<WeatherLayer> weather_layers;
    };

    template <typename Sink>
    [[nodiscard]] static std::expected<void, StarException>
    sample_biome_items(int x, int y, List<BiomeItemDistribution> const& distributions,
                       BiomePlacementArea area, std::optional<BiomePlacementMode> mode, Sink&& sink)
    requires biome_item_sink<Sink, BiomeItemSite&, Vec2I, float, BiomeItem const&>;

    [[nodiscard]] static std::expected<void, StarException>
    sample_micro_dungeon_items(int x, int y, PotentialMicroDungeonItems& items,
                               List<BiomeItemDistribution> const& distributions,
                               BiomePlacementArea area, std::optional<BiomePlacementMode> mode);

    template <natural_biome_distribution_visitor Visitor>
    [[nodiscard]] std::expected<void, StarException>
    visit_natural_biome_distributions(int x, int y, Visitor&& visitor) const;

    struct CustomTerrainRegion {
        PolyF region;
        RectF regionBounds;
        bool solid;
    };

    WorldTemplate(Root& root);

    [[nodiscard]] std::expected<void, StarException> initialize();
    [[nodiscard]] std::expected<WorldParametersUpdate, StarException>
    prepare_world_parameters(std::shared_ptr<VisitableWorldParameters const> parameters) const;
    void commit_world_parameters(WorldParametersUpdate&& update);
    [[nodiscard]] std::expected<void, StarException> determineWorldName();

    [[nodiscard]] std::expected<std::pair<float, float>, StarException>
    customTerrainWeighting(int x, int y) const;

    // Calculates block info and adds to cache
    [[nodiscard]] std::expected<BlockInfo, StarException> getBlockInfo(std::uint32_t x,
                                                                       std::uint32_t y) const;

    Json m_templateConfig;
    float m_customTerrainBlendSize;
    float m_customTerrainBlendWeight;

    std::optional<CelestialParameters> m_celestial_parameters;
    std::shared_ptr<VisitableWorldParameters const> m_worldParameters;
    std::shared_ptr<AmbientNoisesDescription const> m_ambient_override;
    std::shared_ptr<AmbientNoisesDescription const> m_music_override;
    SkyParameters m_skyParameters;
    std::uint64_t m_seed;
    WorldGeometry m_geometry;
    std::shared_ptr<WorldLayout> m_layout;
    String m_worldName;

    List<WeatherDomain> m_weatherDomains;
    List<WeatherLayer> m_weatherLayers;

    List<CustomTerrainRegion> m_customTerrainRegions;

    mutable HashLruCache<Vector<std::uint32_t, 2>, BlockInfo> m_blockCache;
};

}  // namespace Star

export module star.world_template;

export namespace Star {
using ::Star::WorldTemplate;
using ::Star::CelestialDatabase;
using ::Star::AmbientNoisesDescription;
using ::Star::biome_item_sink;
using ::Star::natural_biome_distribution_visitor;
}  // namespace Star
