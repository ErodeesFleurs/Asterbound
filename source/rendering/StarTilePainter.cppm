module;
import std;
import star.format;
import star.xx_hash;
import star.json;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.image;
import star.list;
import star.map;
import star.bi_map;
import star.game_types;
import star.matrix3;
import star.material_types;
import star.math_common;
import star.rect;
import star.vector;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.plant_database;
import star.parallax;
import star.animation;
import star.particle;
import star.weather_types;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.material_render_profile;
import star.ref_ptr;
import star.renderer;

import star.tile_drawer;

namespace Star {

class WorldCamera;

class Assets;
class ContentSnapshot;
class MaterialDatabase;
class Root;

// Exact legacy draw geometry for one liquid tile. `bottomExpanded` records the
// bottom-neighbor override (empty foreground and sub-full liquid below), which
// uses a centered square of side drawLevel instead of a bottom-anchored column.
struct SurfaceLiquidGeometry {
    float drawLevel = 0.0f;
    RectF rect;
    bool bottomExpanded = false;
};

[[nodiscard]] float surface_liquid_draw_level(float liquidLevel, Vec2F const& drawLevels);
[[nodiscard]] SurfaceLiquidGeometry surface_liquid_geometry(RenderTile const& tile,
                                                            RenderTile const& bottom,
                                                            Vec2I const& position,
                                                            Vec2F const& drawLevels);

// Opt-in liquid shading metadata parsed from a liquid config's optional
// opticalProperties object. Absent means legacy rendering.
struct SurfaceLiquidOptics {
    Vec3F absorption{0.0f, 0.0f, 0.0f};
    float reflectivity = 0.0f;
    float refractionStrength = 0.0f;
    float roughness = 0.5f;
};

[[nodiscard]] std::expected<std::optional<SurfaceLiquidOptics>, StarException>
parse_surface_liquid_optics(Json const& config);

using RenderTileReference = std::optional<std::reference_wrapper<RenderTile const>>;

enum class SurfaceLiquidExposure : std::uint8_t { None, Open, Sealed, Unknown };

struct SurfaceLiquidSurface {
    SurfaceLiquidExposure exposure = SurfaceLiquidExposure::None;
    // World Y of the body surface, valid only when exposure is Open.
    float surfaceY = -1.0f;
    // Highest observed liquid even when the cap is sealed or outside the snapshot.
    float wetTop = -1.0f;
};

// Walk upward from a liquid run to its body surface. A missing snapshot tile is
// Unknown (never open); a solid cap or another liquid is Sealed. `tileAt`
// returns an empty reference where the snapshot has no coverage.
template <typename TileAt>
requires std::invocable<TileAt&, Vec2I const&>
[[nodiscard]] SurfaceLiquidSurface
surface_liquid_column_surface(Vec2I const& start, LiquidId liquidId, Vec2F const& drawLevels,
                              TileAt&& tileAt);

// Borrow a tile from the visible snapshot, preserving horizontal wrapping.
[[nodiscard]] RenderTileReference snapshot_tile(WorldRenderData const& renderData,
                                                Vec2I const& position);

class TilePainter : public TileDrawer {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    TilePainter(ConstructionKey, Root& root, std::shared_ptr<Renderer> renderer);

    // The rendered tiles are split and cached in chunks of RenderChunkSize x
    // RenderChunkSize.  This means that, around the border, there may be as many
    // as RenderChunkSize - 1 tiles rendered outside of the viewing area from
    // chunk alignment.  In addition to this, there is also a region around each
    // tile that is used for neighbor based rendering rules which has a max of
    // material_render_profile_max_neighbor_distance. If the given tile data does not
    // extend RenderChunkSize + material_render_profile_max_neighbor_distance - 1
    // around the viewing area, then border chunks can continuously change hash,
    // and will be recomputed too often.
    static unsigned const RENDER_CHUNK_SIZE = 16;
    static unsigned const BORDER_TILE_SIZE =
        RENDER_CHUNK_SIZE + MATERIAL_RENDER_PROFILE_MAX_NEIGHBOR_DISTANCE - 1;

    [[nodiscard]] static std::expected<std::shared_ptr<TilePainter>, StarException>
    create(Root& root, std::shared_ptr<Renderer> renderer);

    // One render only: count the effects needing a new map before the first upload.
    // The view borrows either the pristine base or this painter's scratch storage.
    struct LightmapUploads {
        WorldRenderData const& renderData;
        std::uint64_t liquidRevision;
        unsigned count = 0;
        std::optional<ImageView> composed{};
    };
    [[nodiscard]] std::expected<LightmapUploads, StarException>
    prepare_lighting(WorldRenderData const& renderData, bool enabled);
    [[nodiscard]] std::expected<void, StarException> upload_lighting(LightmapUploads& uploads);

    // Retain CPU semantic maps for the padded visible region. Materials only
    // describe terrain tiles with explicit optical metadata; water only
    // describes liquids whose config opts in through opticalProperties. Both
    // flags are explicit so disabled features never bind stale world data.
    [[nodiscard]] std::expected<void, StarException>
    prepare_surface_maps(WorldCamera const& camera, WorldRenderData const& renderData,
                         bool materials, bool water);
    // Bind the retained map textures and geometry to the effect that is current
    // (world/worldReflection for materials, water for water maps).
    [[nodiscard]] bool has_material_optics() const {
        return hasMaterialOptics_;
    }
    [[nodiscard]] std::expected<void, StarException> bind_material_maps(bool opticalMaps);
    [[nodiscard]] std::expected<void, StarException> bind_water_maps();
    // World terrain behind an opted liquid pixel defers its direct shadow to
    // the water composite; the exact fill also handles partial liquid tiles.
    [[nodiscard]] std::expected<void, StarException> bind_submerged_receiver_maps();
    [[nodiscard]] std::expected<void, StarException> bind_surface_lights();
    [[nodiscard]] std::expected<void, StarException>
    bind_terrain_pass(bool bounce, std::span<RectF const> casterBounds = {});
    // Screen bounds of changed foreground geometry or bounce response, including the halo.
    [[nodiscard]] RectF terrain_changes() const;
    [[nodiscard]] bool has_surface_water() const;
    [[nodiscard]] bool has_surface_reflection() const {
        return hasSurfaceReflection_;
    }

    // The prepared frame remains drawable until the next successful setup or cleanup.
    [[nodiscard]] std::expected<void, StarException> setup(WorldCamera const& camera,
                                                           WorldRenderData const& renderData);

    // Compute once per draw and share the transform across the interleaved layers.
    [[nodiscard]] static Mat3F tile_transformation(WorldCamera const& camera);

    [[nodiscard]] std::expected<void, StarException> render_background(Mat3F const& transformation);
    [[nodiscard]] std::expected<void, StarException> render_midground(Mat3F const& transformation);
    [[nodiscard]] std::expected<void, StarException> render_liquid(Mat3F const& transformation);
    [[nodiscard]] std::expected<void, StarException> render_foreground(Mat3F const& transformation);

    // Clears any render data, as well as cleaning up old cached textures and
    // chunks.
    void cleanup();
private:
    friend struct TilePainterPerformanceAccess;

    [[nodiscard]] std::expected<void, StarException> bind_surface_geometry_();
    void update_shadow_grid_(std::span<RectF const> casterBounds);

    using ChunkHash = std::uint64_t;

    static constexpr std::size_t TERRAIN_LAYER_COUNT = 3;

    struct LiquidInfo {
        TexturePtr texture;
        Vec4B color;
        Vec3F bottomLightMix;
        std::optional<SurfaceLiquidOptics> surfaceOptics;
    };

    // A prepared frame keeps these catalogs even if a publication arrives
    // between setup, surface sampling and the last lighting upload.
    struct Resources {
        std::uint64_t publication;
        std::shared_ptr<Assets const> assets;
        std::shared_ptr<MaterialDatabase const> materials;
        LayerSettings layers;
        std::chrono::milliseconds chunkTimeout;
        std::chrono::milliseconds textureTimeout;
        List<LiquidInfo> liquids;
    };
    [[nodiscard]] std::expected<Resources, StarException>
    load_resources_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> refresh_unprepared_();
    void reset_caches_();
    void invalidate_maps_();
    [[nodiscard]] std::expected<void, StarException>
    setup_chunks_(WorldCamera const& camera, WorldRenderData const& renderData);

    struct TerrainBuild {
        WorldRenderData const& renderData;
        Assets const& assets;
        MaterialDatabase const& materialDatabase;
        std::array<HashMap<QuadZLevel, List<RenderPrimitive>>, TERRAIN_LAYER_COUNT> layers{};
        // Reuse capacity across profiles; the material catalog owns the pieces.
        MaterialPieceResultList pieces{};
    };
    using TerrainChunk =
        std::array<List<std::pair<QuadZLevel, std::shared_ptr<RenderBuffer>>>, TERRAIN_LAYER_COUNT>;
    using LiquidChunk = HashMap<LiquidId, std::shared_ptr<RenderBuffer>>;

    // The cache owns whole textures: a directive slot changes pixels, while an
    // atlas rectangle only changes where the quad samples that texture.
    using MaterialPieceTextureKey =
        std::tuple<MaterialRenderPieceIndex, MaterialId, MaterialHue, MaterialColorVariant, bool>;
    using AssetTextureKey = String;
    using TextureKey = std::variant<MaterialPieceTextureKey, AssetTextureKey>;

    struct TextureKeyHash {
        std::size_t operator()(TextureKey const& key) const;
    };

    // chunkIndex here is the index of the render chunk such that chunkIndex *
    // RenderChunkSize results in the coordinate of the lower left most tile in
    // the render chunk.

    using ChunkHashes = std::pair<ChunkHash, ChunkHash>;
    [[nodiscard]] static std::expected<ChunkHashes, StarException>
    chunk_hashes_(WorldRenderData const& renderData, Vec2I chunkIndex);

    void discard_visible_chunks_();
    [[nodiscard]] std::expected<void, StarException>
    render_terrain_layer_(Mat3F const& transformation, TerrainLayer terrainLayer);
    [[nodiscard]] std::expected<void, StarException>
    render_terrain_chunks_(Mat3F const& transformation, TerrainLayer terrainLayer);

    [[nodiscard]] std::expected<std::shared_ptr<TerrainChunk const>, StarException>
    get_terrain_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex, ChunkHash hash);
    [[nodiscard]] std::expected<std::shared_ptr<LiquidChunk const>, StarException>
    get_liquid_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex, ChunkHash hash);

    [[nodiscard]] std::expected<std::shared_ptr<TerrainChunk const>, StarException>
    build_terrain_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex);
    [[nodiscard]] std::expected<std::shared_ptr<LiquidChunk const>, StarException>
    build_liquid_chunk_(WorldRenderData const& renderData, Vec2I chunkIndex);
    [[nodiscard]] std::expected<bool, StarException>
    produce_terrain_primitives_(TerrainBuild& build, TileLayer tileLayer, RenderTile const& tile,
                                Vec2I const& pos, int wrappedX);
    // Multiple material keys can resolve to the same image in a setup. Only
    // the last cache alias releases the charge, independently of draw pins.
    struct TileTexture {
        TileTexture(TextureCacheUsage& usage, TexturePtr texture, std::uint64_t bytes)
            : usage(usage),
              texture(std::move(texture)),
              bytes(bytes) {
            usage.retain(bytes);
        }
        TileTexture(TileTexture const&) = delete;
        TileTexture& operator=(TileTexture const&) = delete;
        ~TileTexture() {
            usage.evict(bytes);
        }
        TextureCacheUsage& usage;
        TexturePtr texture;
        std::uint64_t bytes;
    };
    [[nodiscard]] std::expected<std::shared_ptr<TileTexture>, StarException>
    setup_texture_(std::shared_ptr<Image const> const& image);

    float liquid_draw_level_(float liquidLevel) const;

    [[nodiscard]] std::expected<bool, StarException>
    sample_surface_tiles_(WorldRenderData const& renderData, Vec2I const& origin, Vec2I const& size,
                          RectF const& visible, bool materials, bool water);
    [[nodiscard]] RectF water_bounds_(Vec2I const& texel, std::size_t width) const;
    void prepare_water_maps_(WorldRenderData const& renderData, Vec2I const& origin,
                             Vec2I const& size, RectF const& visible);
    void fill_covered_water_(std::size_t width);

    std::vector<ChunkHashes> preparedHashes_;

    Resources resources_{};
    bool framePrepared_ = false;
    struct LightTint {
        std::size_t channel;
        float level;
        LiquidId id;
        bool operator==(LightTint const&) const = default;
    };
    std::vector<LightTint> lightTints_;
    std::uint64_t lightTintRevision_ = 0;
    Lightmap composedLight_;

    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<TextureGroup> textureGroup_;

    TextureCacheUsage textureUsage_;
    HashTtlCache<TextureKey, std::shared_ptr<TileTexture>, TextureKeyHash> textureCache_;
    using TerrainChunkKey = std::tuple<Vec2I, ChunkHash, unsigned>;
    HashTtlCache<TerrainChunkKey, std::shared_ptr<TerrainChunk const>> terrainChunkCache_;
    HashTtlCache<std::pair<Vec2I, ChunkHash>, std::shared_ptr<LiquidChunk const>> liquidChunkCache_;

    // One world-aligned window, including the neighbor halo. Frame slots can
    // be overwritten in place, so neither an address nor a tick is a tile key.
    struct VisibleChunks {
        std::optional<RectI> range;
        unsigned worldWidth = 0;
        std::chrono::steady_clock::time_point refreshedAt{};
        std::vector<std::pair<Vec2I, std::size_t>> columns;
        std::vector<RenderTile> tiles;

        bool matches(RectI const& chunks, WorldRenderData const& data) const;
        void capture(RectI const& chunks, WorldRenderData const& data);
    };
    VisibleChunks visible_;
    List<std::shared_ptr<TerrainChunk const>> pendingTerrainChunks_;
    List<std::shared_ptr<LiquidChunk const>> pendingLiquidChunks_;
    using BufferRef = std::reference_wrapper<std::shared_ptr<RenderBuffer> const>;
    struct TerrainSubmission {
        QuadZLevel z;
        std::size_t chunkOrder;
        BufferRef buffer;
    };
    // All passes borrow immutable buffers inside the retained chunks.
    struct TerrainOrder {
        std::vector<TerrainSubmission> entries;
        bool ready = false;

        void clear() {
            entries.clear();
            ready = false;
        }
    };
    std::array<TerrainOrder, TERRAIN_LAYER_COUNT> terrainOrders_;
    std::vector<BufferRef> liquidOrder_;
    // Only deduplicates uploads within setup; never retains an extra frame owner.
    HashMap<std::shared_ptr<Image const>, std::shared_ptr<TileTexture>> setupTextures_;

    // Retained CPU surface maps. Sentinels keep a stable 1x1 binding while a
    // feature is disabled without discarding the larger retained storage.
    Image materialBackground_;
    Image materialForeground_;
    Image shadowGrid_;
    bool shadowTerrainDirty_ = true;
    std::vector<RectI> shadowCasterCells_;
    RectI changedTerrain_ = RectI::null();
    Image materialResponse_;
    Image liquidMap_;
    Image liquidOptics_;
    Image occlusionMap_;
    Image surfaceEmitters_;
    std::size_t surfaceEmitterCount_ = 0;
    Image emptyMaterialMap_;
    Image emptyResponseMap_;
    Image emptyLiquidMap_;
    Image emptyOpticsMap_;
    Image emptyOcclusionMap_;
    Vec2I surfaceRegionOrigin_{0, 0};
    Vec2F surfaceMapOffset_{0.0f, 0.0f};
    Vec2F surfaceMapScale_{1.0f, 1.0f};
    float surfaceWorldWidth_ = 0.0f;
    bool surfaceMaterialsValid_ = false;
    bool hasMaterialOptics_ = false;
    bool hasSurfaceWater_ = false;
    bool hasSurfaceReflection_ = false;
    // Keep only the sampled values needed after we know the region contains opted water.
    enum class WaterReach : std::uint8_t { Pending, Open, Covered };
    struct WaterSample {
        float drawLevel;
        LiquidId liquidId;
        std::uint8_t shoreDistance;
        bool allowsDropletAbove;
        bool opted;
        WaterReach reach = WaterReach::Pending;
        float levelY = 0.0f;
    };
    std::vector<WaterSample> waterSamples_;
    std::vector<std::size_t> waterFrontier_;
};

template <typename TileAt>
requires std::invocable<TileAt&, Vec2I const&>
SurfaceLiquidSurface surface_liquid_column_surface(Vec2I const& start, LiquidId liquidId,
                                                   Vec2F const& drawLevels, TileAt&& tileAt) {
    auto first = tileAt(start);
    if (!first || first->get().liquidId != liquidId)
        return {};
    float topLevel = surface_liquid_draw_level(byte_to_float(first->get().liquidLevel), drawLevels);
    if (topLevel <= 0.0f)
        return {};

    Vec2I topPosition = start;
    RenderTileReference top = first;
    for (;;) {
        auto above = tileAt(topPosition + Vec2I(0, 1));
        float const aboveLevel =
            above ? surface_liquid_draw_level(byte_to_float(above->get().liquidLevel), drawLevels)
                  : 0.0f;
        if (topLevel == 1.0f && aboveLevel > 0.0f && above->get().liquidId == liquidId) {
            top = above;
            topLevel = aboveLevel;
            topPosition += Vec2I(0, 1);
            continue;
        }
        float wetTop = static_cast<float>(topPosition.y()) + 1.0f;
        if (topLevel < 1.0f) {
            auto bottom = tileAt(topPosition - Vec2I(0, 1));
            RenderTile empty{};
            auto geometry = surface_liquid_geometry(top->get(), bottom ? bottom->get() : empty,
                                                    topPosition, drawLevels);
            wetTop = geometry.rect.max().y();
        }
        if (!above)
            return {SurfaceLiquidExposure::Unknown, -1.0f, wetTop};
        if (aboveLevel > 0.0f || above->get().foreground != EMPTY_MATERIAL_ID)
            return {SurfaceLiquidExposure::Sealed, -1.0f, wetTop};
        return {SurfaceLiquidExposure::Open, wetTop, wetTop};
    }
}

}  // namespace Star

export module star.tile_painter;

export namespace Star {
using ::Star::WorldCamera;
using ::Star::Assets;
using ::Star::MaterialDatabase;
using ::Star::TilePainter;
using ::Star::SurfaceLiquidGeometry;
using ::Star::SurfaceLiquidOptics;
using ::Star::SurfaceLiquidExposure;
using ::Star::SurfaceLiquidSurface;
using ::Star::RenderTileReference;
using ::Star::surface_liquid_draw_level;
using ::Star::surface_liquid_geometry;
using ::Star::parse_surface_liquid_optics;
using ::Star::surface_liquid_column_surface;
using ::Star::snapshot_tile;
}  // namespace Star
