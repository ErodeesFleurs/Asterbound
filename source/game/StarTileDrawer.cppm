module;
import std;
import star.array;
import star.drawable;
import star.format;
import star.game_types;
import star.list;
import star.material_render_profile;
import star.material_types;
import star.rect;
import star.vector;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;

namespace Star {

class Assets;
class MaterialDatabase;
class TilePainter;
class Root;

class TileDrawer {
public:
    using QuadZLevel = std::uint64_t;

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
    [[nodiscard]] bool uses_root(Root const& root) const noexcept {
        return std::addressof(root_) == std::addressof(root);
    }

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    material_preview(MaterialId material, MaterialHue hue, bool isBlock,
                     Vec2I const& position) const;

    // Appends in draw order and returns whether any match succeeded. Keep the
    // profile alive and unchanged while using the resulting piece references.
    [[nodiscard]] static std::expected<bool, StarException> determine_matching_pieces(
        MaterialPieceResultList& resultList, std::optional<std::reference_wrapper<bool>> occlude,
        MaterialDatabase const& materialDatabase, MaterialRenderProfile const& profile,
        WorldRenderData const& renderData, Vec2I const& basePos, TileLayer layer, bool isMod);

    // Visits present tiles in x-major order, keeping the requested world coordinates.
    template <typename Function>
    requires std::same_as<std::invoke_result_t<Function&, Vec2I, RenderTile const&>,
                          std::expected<void, StarException>>
    [[nodiscard]] static std::expected<void, StarException>
    for_each_render_tile(WorldRenderData const& renderData, RectI const& worldCoordRange,
                         Function&& function);
protected:
    explicit TileDrawer(Root& root) : root_(root) {}
    struct LayerSettings {
        Vec4B background;
        Vec4B foreground;
        Vec2F liquidDrawLevels;
    };
    [[nodiscard]] static std::expected<LayerSettings, StarException>
    layer_settings(Assets const& assets);
private:
    friend class TilePainter;

    template <typename TileAt>
    struct MatchEvaluator;

    static RenderTile const& get_render_tile_(WorldRenderData const& renderData,
                                              Vec2I const& worldPos);

    [[nodiscard]] static std::expected<bool, StarException>
    match_tile_pieces_(MaterialPieceResultList& resultList,
                       std::optional<std::reference_wrapper<bool>> occlude,
                       MaterialDatabase const& materialDatabase,
                       MaterialRenderProfile const& profile, WorldRenderData const& renderData,
                       RenderTile const& tile, Vec2I const& basePos, TileLayer layer, bool isMod);

    static QuadZLevel material_z_level_(std::uint32_t zLevel, MaterialId material, MaterialHue hue,
                                        MaterialColorVariant colorVariant);
    static QuadZLevel mod_z_level_(std::uint32_t zLevel, ModId mod, MaterialHue hue,
                                   MaterialColorVariant colorVariant);
    static QuadZLevel damage_z_level_();

    Root& root_;
};

template <typename Function>
requires std::same_as<std::invoke_result_t<Function&, Vec2I, RenderTile const&>,
                      std::expected<void, StarException>>
std::expected<void, StarException>
TileDrawer::for_each_render_tile(WorldRenderData const& renderData, RectI const& worldCoordRange,
                                 Function&& function) {
    if (worldCoordRange.is_empty())
        return {};

    int const xMin = worldCoordRange.x_min();
    int const xMax = worldCoordRange.x_max();
    int const yMin = worldCoordRange.y_min();
    int const yMax = worldCoordRange.y_max();
    auto const tileMinY = renderData.tileMinPosition.y();
    auto const& tiles = renderData.tiles;
    auto const tileHeight = tiles.extent(1);
    int const firstY = std::max(yMin, tileMinY);
    int const lastY = static_cast<int>(
        tileMinY + std::min(std::int64_t{yMax} - tileMinY, static_cast<std::int64_t>(tileHeight)));

    if (tiles.empty() || firstY >= lastY)
        return {};

    // A wrapped snapshot can only expose its first period, as in point sampling.
    // Walk contiguous runs, resetting the storage column only at the wrap boundary.
    auto const period = static_cast<std::int64_t>(renderData.geometry.width());
    auto tileWidth = static_cast<std::int64_t>(tiles.extent(0));
    auto tileX = std::int64_t{xMin} - renderData.tileMinPosition.x();
    if (period) {
        tileWidth = std::min(tileWidth, period);
        if (tileX < 0 || tileX >= period) {
            tileX %= period;
            if (tileX < 0)
                tileX += period;
        }
    }

    auto const firstTileY = static_cast<std::size_t>(std::int64_t{firstY} - tileMinY);
    for (int x = xMin; x < xMax;) {
        auto run = std::int64_t{xMax} - x;
        bool const present = tileX >= 0 && tileX < tileWidth;
        if (present)
            run = std::min(run, tileWidth - tileX);
        else if (tileX < 0)
            run = std::min(run, -tileX);
        else if (period)
            run = std::min(run, period - tileX);

        int const endX = static_cast<int>(x + run);
        if (present) {
            auto column = static_cast<std::size_t>(tileX) * tileHeight + firstTileY;
            for (; x < endX; ++x, column += tileHeight) {
                auto index = column;
                for (int y = firstY; y < lastY; ++y, ++index)
                    if (auto result = std::invoke(function, Vec2I{x, y}, tiles[index]); !result)
                        return result;
            }
        } else {
            x = endX;
        }
        tileX += run;
        if (period && tileX == period)
            tileX = 0;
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
