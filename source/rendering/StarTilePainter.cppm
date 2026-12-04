module;
import std;
import star.format;
import star.xx_hash;
import star.byte_array;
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
class MaterialDatabase;
class Root;

class TilePainter : public TileDrawer {
public:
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

    // Compose preview light and liquid tint for the upload without changing the retained base.
    [[nodiscard]] std::expected<void, StarException> upload_lighting(WorldRenderData& renderData);

    // Sets up chunk data for every chunk that intersects the rendering region
    // and prepares it for rendering.  Do not call cleanup in between calling
    // setup and each render method.
    [[nodiscard]] std::expected<void, StarException> setup(WorldCamera const& camera,
                                                           WorldRenderData& renderData);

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

    TilePainter(Root& root, std::shared_ptr<Renderer> renderer);

    using ChunkHash = std::uint64_t;

    static constexpr std::size_t TERRAIN_LAYER_COUNT = 3;

    struct LiquidInfo {
        TexturePtr texture;
        Vec4B color;
        Vec3F bottomLightMix;
        float textureMovementFactor;
    };

    using TerrainPrimitives = std::array<HashMap<QuadZLevel, List<RenderPrimitive>>, TERRAIN_LAYER_COUNT>;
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

    [[nodiscard]] std::expected<std::pair<ChunkHash, ChunkHash>, StarException>
    chunk_hashes_(WorldRenderData const& renderData, Vec2I chunkIndex);

    [[nodiscard]] std::expected<void, StarException>
    render_terrain_chunks_(Mat3F const& transformation, TerrainLayer terrainLayer);

    [[nodiscard]] std::expected<std::shared_ptr<TerrainChunk const>, StarException>
    get_terrain_chunk_(WorldRenderData& renderData, Vec2I chunkIndex, ChunkHash hash);
    [[nodiscard]] std::expected<std::shared_ptr<LiquidChunk const>, StarException>
    get_liquid_chunk_(WorldRenderData& renderData, Vec2I chunkIndex, ChunkHash hash);

    [[nodiscard]] std::expected<bool, StarException> produce_terrain_primitives_(
        TerrainPrimitives& layers, MaterialPieceResultList& pieces, TileLayer tileLayer,
        RenderTile const& tile, Vec2I const& pos, WorldRenderData const& renderData,
        std::shared_ptr<Assets const> const& assets, MaterialDatabase const& materialDatabase);
    [[nodiscard]] std::expected<void, StarException>
    produce_liquid_primitives_(HashMap<LiquidId, List<RenderPrimitive>>& primitives,
                               Vec2I const& pos, WorldRenderData const& renderData);
    [[nodiscard]] std::expected<TexturePtr, StarException>
    setup_texture_(std::shared_ptr<Image const> const& image);

    float liquid_draw_level_(float liquidLevel) const;

    ByteArray terrainHashBuffer_;
    ByteArray liquidHashBuffer_;

    List<LiquidInfo> liquids_;
    struct LightEdit {
        std::size_t channel;
        Vec3F original;
    };
    List<LightEdit> lightEdits_;

    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<TextureGroup> textureGroup_;

    HashTtlCache<TextureKey, TexturePtr, TextureKeyHash> textureCache_;
    using TerrainChunkKey = std::tuple<Vec2I, ChunkHash, unsigned>;
    HashTtlCache<TerrainChunkKey, std::shared_ptr<TerrainChunk const>> terrainChunkCache_;
    HashTtlCache<std::pair<Vec2I, ChunkHash>, std::shared_ptr<LiquidChunk const>> liquidChunkCache_;

    List<std::shared_ptr<TerrainChunk const>> pendingTerrainChunks_;
    List<std::shared_ptr<LiquidChunk const>> pendingLiquidChunks_;
    List<std::shared_ptr<TerrainChunk const>> setupTerrainChunks_;
    List<std::shared_ptr<LiquidChunk const>> setupLiquidChunks_;
    struct TerrainSubmission {
        QuadZLevel z;
        std::size_t chunkOrder;
        std::reference_wrapper<std::shared_ptr<RenderBuffer> const> buffer;
    };
    // Borrows pending chunks only during one terrain pass; retain the capacity, not the entries.
    std::vector<TerrainSubmission> terrainSubmissions_;
    // Only deduplicates uploads within setup; never retains an extra frame owner.
    HashMap<std::shared_ptr<Image const>, TexturePtr> setupTextures_;

    std::optional<Vec2F> lastCameraCenter_;
    Vec2F cameraPan_;
};

}  // namespace Star

export module star.tile_painter;

export namespace Star {
using ::Star::WorldCamera;
using ::Star::Assets;
using ::Star::MaterialDatabase;
using ::Star::TilePainter;
}  // namespace Star
