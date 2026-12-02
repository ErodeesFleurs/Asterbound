module;
import std;
import star.array;
import star.drawable;
import star.format;
import star.game_types;
import star.list;
import star.map;
import star.material_render_profile;
import star.material_types;
import star.rect;
import star.vector;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;

namespace Star {

class MaterialDatabase;
class TilePainter;
class Root;

class TileDrawer {
public:
    using QuadZLevel = std::uint64_t;
    using Drawables = HashMap<QuadZLevel, List<Drawable>>;

    using MaterialRenderPieceIndex = std::size_t;
    // Pieces borrow the profile that owns them.
    using MaterialPieceResultList =
        List<std::pair<std::reference_wrapper<MaterialRenderPiece const>, Vec2F>>;

    enum class TerrainLayer { Background, Midground, Foreground };

    static RenderTile const DEFAULT_RENDER_TILE;

    // Root must outlive this drawer. Runtime consumers borrow this instance
    // explicitly; an absent renderer does not require constructing a drawer.
    [[nodiscard]] static std::expected<std::shared_ptr<TileDrawer>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<bool, StarException>
    produce_terrain_drawables(Drawables& drawables, TerrainLayer terrainLayer, Vec2I const& pos,
                              WorldRenderData const& renderData, float scale = 1.0f,
                              Vec2I variantOffset = {},
                              std::optional<TerrainLayer> variantLayer = {});

    WorldRenderData& render_data();
    std::unique_lock<std::mutex> lock_render_data();

    // Appends in draw order and returns whether any match succeeded. Keep the
    // profile alive and unchanged while using the resulting piece references.
    [[nodiscard]] static std::expected<bool, StarException> determine_matching_pieces(
        MaterialPieceResultList& resultList, std::optional<std::reference_wrapper<bool>> occlude,
        MaterialDatabase const& materialDatabase, MaterialRenderProfile const& profile,
        WorldRenderData const& renderData, Vec2I const& basePos, TileLayer layer, bool isMod);

    template <typename Function>
    requires std::same_as<std::invoke_result_t<Function&, Vec2I, RenderTile const&>,
                          std::expected<void, StarException>>
    [[nodiscard]] static std::expected<void, StarException>
    for_each_render_tile(WorldRenderData const& renderData, RectI const& worldCoordRange,
                         Function&& function);
protected:
    explicit TileDrawer(Root& root) : root_(root) {}
    [[nodiscard]] std::expected<void, StarException> initialize_tile_drawer();
private:
    friend class TilePainter;

    struct MatchEvaluator;

    static RenderTile const& get_render_tile_(WorldRenderData const& renderData,
                                              Vec2I const& worldPos);

    static QuadZLevel material_z_level_(std::uint32_t zLevel, MaterialId material, MaterialHue hue,
                                        MaterialColorVariant colorVariant);
    static QuadZLevel mod_z_level_(std::uint32_t zLevel, ModId mod, MaterialHue hue,
                                   MaterialColorVariant colorVariant);
    static QuadZLevel damage_z_level_();

    Root& root_;
    Vec4B backgroundLayerColor_;
    Vec4B foregroundLayerColor_;
    Vec2F liquidDrawLevels_;

    WorldRenderData tempRenderData_;
    std::mutex tempRenderDataMutex_;
};

template <typename Function>
requires std::same_as<std::invoke_result_t<Function&, Vec2I, RenderTile const&>,
                      std::expected<void, StarException>>
std::expected<void, StarException>
TileDrawer::for_each_render_tile(WorldRenderData const& renderData, RectI const& worldCoordRange,
                                 Function&& function) {
    auto const& rangeMin = worldCoordRange.min();
    auto const& tileMin = renderData.tileMinPosition;
    auto indexRect = RectI::with_size(Vec2I(renderData.geometry.pdiff(rangeMin[0], tileMin[0]),
                                            rangeMin[1] - tileMin[1]),
                                      worldCoordRange.size());
    indexRect.limit(RectI::with_size(Vec2I(0, 0), Vec2I(renderData.tiles.extents())));
    if (!indexRect.is_empty()) {
        auto const& clippedMin = indexRect.min();
        for (int x = indexRect.x_min(); x < indexRect.x_max(); ++x) {
            for (int y = indexRect.y_min(); y < indexRect.y_max(); ++y) {
                auto applied = std::invoke(function, rangeMin + (Vec2I(x, y) - clippedMin),
                                           renderData.tiles(Array2S(x, y)));
                if (!applied)
                    return std::unexpected(std::move(applied.error()));
            }
        }
    }
    return {};
}

}  // namespace Star

export module star.tile_drawer;

export namespace Star {
using ::Star::MaterialDatabase;
using ::Star::TilePainter;
using ::Star::TileDrawer;
}  // namespace Star
