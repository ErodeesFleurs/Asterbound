module;
import std;
import star.format;
import star.list;
import star.math_common;
import star.multi_array;
import star.rect;
import star.sector_array_2d;
import star.vector;
import star.worker_pool;

namespace Star {

template <typename Function, typename Argument, typename Result = void>
concept tile_array_callback =
    requires(Function& function, Vec2I const& position, Argument&& argument) {
        {
            std::invoke(function, position, std::forward<Argument>(argument))
        } -> std::same_as<std::expected<Result, StarException>>;
    };

template <typename Target, typename Function, typename Tile>
concept tile_array_writer =
    std::is_copy_constructible_v<std::decay_t<Function>> &&
    std::is_constructible_v<std::decay_t<Function>, Function&> &&
    requires(Target& target, std::decay_t<Function> const& splitFunction, Function& function,
             Vec2I const& position, Tile const& tile, Vec2S const& shape, std::size_t index) {
        { target.set_size(shape) } -> std::same_as<std::expected<void, StarException>>;
        { target.extent(index) } -> std::convertible_to<std::size_t>;
        {
            std::invoke(splitFunction, target[index], position, tile)
        } -> std::same_as<std::expected<void, StarException>>;
        {
            std::invoke(function, target(index, index), position, tile)
        } -> std::same_as<std::expected<void, StarException>>;
    };

// A custom target's references can alias even if neither is a proxy. Only
// the actual, non-packed MultiArray storage promises disjoint elements.
template <typename Target>
concept independent_tile_array =
    std::same_as<Target, MultiArray<typename Target::Element, 2>> &&
    std::same_as<typename Target::reference, typename Target::Element&>;

template <typename Function, typename Tile>
concept tile_array_result =
    std::invocable<Function&, Vec2I const&, Tile const&> &&
    requires { typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type; } &&
    std::is_object_v<
        typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type> &&
    tile_array_callback<
        Function, Tile const&,
        typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type> &&
    requires(MultiArray<
                 typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type,
                 2>& target,
             typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type
                 value) {
        target.set_size(Vec2S{});
        target[0] = std::move(value);
    };

// World tiles wrap horizontally. RectI bounds are right/top exclusive.
// Sector replacement, unloading and reinitialization invalidate tile/sector borrows.
template <typename TileT, unsigned sectorSizeV>
requires valid_sector_size<sectorSizeV>
class TileSectorArray {
public:
    using Tile = TileT;
    static constexpr unsigned SECTOR_SIZE = sectorSizeV;
    using SectorArray = SectorArray2D<Tile, SECTOR_SIZE>;
    using Sector = typename SectorArray::Sector;
    using Array = typename SectorArray::Array;

    enum class WrapMode { Canonical, Repeat };

    TileSectorArray() = default;
    TileSectorArray(Vec2U const& size, Tile defaultTile = Tile()) {
        init(size, std::move(defaultTile));
    }

    void init(Vec2U const& size, Tile defaultTile = Tile()) {
        // Wrapped positions and exclusive sector edges must fit the public RectI.
        if (!std::in_range<int>(size[0]) || !std::in_range<int>(size[1]))
            Star::fatal_error("TileSectorArray world dimensions exceed RectI bounds", false);
        auto sectorCount = [](unsigned n) { return n / SECTOR_SIZE + (n % SECTOR_SIZE != 0); };
        tileSectors_.init(sectorCount(size[0]), sectorCount(size[1]));
        worldSize_ = size;
        default_ = std::move(defaultTile);
    }

    Vec2U size() const {
        return worldSize_;
    }
    Tile default_tile() const
    requires std::is_copy_constructible_v<Tile>
    {
        return Tile(default_);
    }

    bool sector_valid(Sector const& sector) const {
        return tileSectors_.sector_valid(sector);
    }

    Sector sector_for(Vec2I const& pos) const {
        return tileSectors_.sector_for(wrapped_x_(pos[0]), static_cast<unsigned>(pos[1]));
    }

    [[nodiscard]] std::expected<List<Sector>, StarException>
    valid_sectors_for(RectI const& region) const {
        List<Sector> sectors;
        if (auto result = append_valid_sectors(region, sectors); !result)
            return std::unexpected(std::move(result.error()));
        return sectors;
    }

    // Lists retain traversal order across the seam; sets collapse repeated IDs.
    template <typename Target>
    requires requires(Target& target, Sector id) { target.insert(target.end(), id); }
    [[nodiscard]] std::expected<void, StarException>
    append_valid_sectors(RectI const& region, Target& sectors) const {
        for (auto const split : split_rects_(y_clamp_rect_(region))) {
            auto range = tileSectors_.sector_range(split.rect.x_min(), split.rect.y_min(),
                                                   split.rect.width(), split.rect.height());
            if (!range)
                return std::unexpected(std::move(range.error()));
            if constexpr (std::same_as<Target, List<Sector>>) {
                auto width = range->max[0] - range->min[0];
                auto height = range->max[1] - range->min[1];
                if (height && width > (sectors.max_size() - sectors.size()) / height)
                    return std::unexpected(
                        MultiArrayException("TileSectorArray sector list exceeds max_size"));
                sectors.reserve(sectors.size() + width * height);
            }
            for (std::size_t x = range->min[0]; x < range->max[0]; ++x) {
                for (std::size_t y = range->min[1]; y < range->max[1]; ++y)
                    sectors.insert(sectors.end(), Sector{x, y});
            }
        }
        return {};
    }

    RectI sector_region(Sector const& sector) const {
        if (!sector_valid(sector))
            return RectI::null();
        auto corner = tileSectors_.sector_corner(sector);
        return RectI::with_size(Vec2I(corner),
                                {static_cast<int>(
                                     std::min<std::size_t>(SECTOR_SIZE, worldSize_[0] - corner[0])),
                                 static_cast<int>(
                                     std::min<std::size_t>(SECTOR_SIZE,
                                                           worldSize_[1] - corner[1]))});
    }

    Sector adjacent_sector(Sector const& sector, Vec2I const& movement) const {
        if (!sector_valid(sector))
            return sector;
        auto columns = static_cast<std::int64_t>(tileSectors_.width() / SECTOR_SIZE);
        auto x = positive_mod(static_cast<std::int64_t>(sector[0]) + movement[0], columns);
        auto y = static_cast<std::int64_t>(sector[1]) + movement[1];
        constexpr auto INVALID_ROW = std::numeric_limits<unsigned>::max() / SECTOR_SIZE;
        return {static_cast<std::size_t>(x),
                y >= 0 && y <= INVALID_ROW ? static_cast<unsigned>(y) : INVALID_ROW};
    }

    void load_sector(Sector const& sector, std::unique_ptr<Array> array) {
        if (sector_valid(sector))
            tileSectors_.load_sector(sector, std::move(array));
    }

    void load_default_sector(Sector const& sector)
    requires std::constructible_from<Array, Tile const&>
    {
        if (sector_valid(sector))
            tileSectors_.load_sector(sector, std::make_unique<Array>(default_));
    }

    std::unique_ptr<Array> copy_sector(Sector const& sector) const
    requires std::is_copy_constructible_v<Array>
    {
        return tileSectors_.copy_sector(sector);
    }

    std::unique_ptr<Array> unload_sector(Sector const& sector) {
        if (sector_valid(sector))
            return tileSectors_.take_sector(sector);
        return {};
    }

    bool is_sector_loaded(Sector const& sector) const {
        return tileSectors_.is_sector_loaded(sector);
    }
    List<Sector> loaded_sectors() const {
        return tileSectors_.loaded_sectors();
    }
    template <typename Predicate>
    requires std::predicate<Predicate&, Sector const&>
    List<Sector> loaded_sectors_if(Predicate&& matches) const {
        return tileSectors_.loaded_sectors_if(matches);
    }
    std::size_t loaded_sector_count() const {
        return tileSectors_.loaded_sector_count();
    }

    template <typename Self>
    requires(std::same_as<std::remove_cvref_t<Self>, TileSectorArray> &&
             std::is_lvalue_reference_v<Self>)
    auto sector_array(this Self&& self, Sector const& sector) {
        return self.tileSectors_.sector(sector);
    }

    bool tile_loaded(Vec2I const& pos) const {
        return valid_row_(pos[1]) && tileSectors_.is_sector_loaded(sector_for(pos));
    }

    Tile const& tile(Vec2I const& pos) const& {
        if (valid_row_(pos[1])) {
            if (auto value = tileSectors_.get(wrapped_x_(pos[0]), static_cast<unsigned>(pos[1])))
                return value->get();
        }
        return default_;
    }
    Tile const& tile(Vec2I const&) const&& = delete;

    std::optional<std::reference_wrapper<Tile>> modify_tile(Vec2I const& pos) & {
        if (!valid_row_(pos[1]))
            return std::nullopt;
        return tileSectors_.get(wrapped_x_(pos[0]), static_cast<unsigned>(pos[1]));
    }

    // Missing tiles and out-of-world rows are read as the default tile.
    // Repeat keeps every query coordinate; Canonical visits the world once
    // for full-width queries.
    template <typename Function>
    requires tile_array_callback<Function, Tile const&>
    [[nodiscard]] std::expected<void, StarException>
    tile_each(RectI const& region, Function&& function,
              WrapMode mode = WrapMode::Canonical) const {
        auto r =
            tile_each_abortable_(region,
                                 [&](Vec2I const& pos,
                                     Tile const& tile) -> std::expected<bool, StarException> {
                                     if (auto result = std::invoke(function, pos, tile); !result)
                                         return std::unexpected(std::move(result.error()));
                                     return true;
                                 },
                                 mode);
        if (!r)
            return std::unexpected(std::move(r.error()));
        return {};
    }

    template <typename Function>
    requires tile_array_result<Function, Tile>
    [[nodiscard]] auto tile_each_result(WorkerPool& workers, RectI const& region,
                                        Function&& function) const
        -> std::expected<
            MultiArray<
                typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type, 2>,
            StarException> {
        MultiArray<typename std::invoke_result_t<Function&, Vec2I const&, Tile const&>::value_type,
                   2>
            results;
        auto r = tile_each_to(workers, results, region,
                              [&](auto&& target, Vec2I const& pos,
                                  Tile const& tile) -> std::expected<void, StarException> {
                                  auto value = std::invoke(function, pos, tile);
                                  if (!value)
                                      return std::unexpected(std::move(value.error()));
                                  target = std::move(*value);
                                  return {};
                              });
        if (!r)
            return std::unexpected(std::move(r.error()));
        return results;
    }

    template <typename Target, typename Function>
    requires tile_array_writer<Target, Function, Tile>
    [[nodiscard]] std::expected<void, StarException>
    tile_each_to(WorkerPool& workers, Target& results, RectI const& region,
                 Function&& function) const {
        if (region.is_empty())
            return results.set_size(Vec2S{0, 0});
        auto width = std::int64_t(region.x_max()) - region.x_min();
        auto height = std::int64_t(region.y_max()) - region.y_min();
        auto resized = results.set_size(
            Vec2S(static_cast<std::size_t>(width), static_cast<std::size_t>(height)));
        if (!resized)
            return std::unexpected(std::move(resized.error()));
        for (auto const split : split_rects_(region, WrapMode::Repeat)) {
            auto rect = y_clamp_rect_(split.rect);
            if (!rect.is_empty()) {
                // The original callable handles out-of-world rows. Each loaded-world
                // split uses its own const copy (including the serial proxy path).
                auto visitColumn =
                    [&, splitFunction =
                            function](std::size_t x, std::size_t y,
                                      std::optional<std::span<Tile const>> column,
                                      std::size_t count) -> std::expected<bool, StarException> {
                    int sourceX = split.source_x(x);
                    std::size_t base =
                        static_cast<std::size_t>(std::int64_t(sourceX) - region.x_min()) *
                            results.extent(1) +
                        static_cast<std::size_t>(static_cast<std::int64_t>(y) - region.y_min());
                    for (std::size_t i = 0; i < count; ++i) {
                        Vec2I const pos(sourceX, static_cast<int>(y + i));
                        if (auto r = std::invoke(splitFunction, results[base + i], pos,
                                                 column ? (*column)[i] : default_);
                            !r)
                            return std::unexpected(std::move(r.error()));
                    }
                    return true;
                };
                auto visited = [&] {
                    if constexpr (independent_tile_array<Target>)
                        return tileSectors_.eval_columns_parallel(workers, rect.x_min(),
                                                                  rect.y_min(), rect.width(),
                                                                  rect.height(), visitColumn, true);
                    else
                        return tileSectors_.eval_columns(rect.x_min(), rect.y_min(), rect.width(),
                                                         rect.height(), visitColumn, true);
                }();
                if (!visited)
                    return std::unexpected(std::move(visited.error()));
            }
            auto defaults =
                visit_default_rows_(split,
                                    [&](Vec2I const& pos,
                                        Tile const& tile) -> std::expected<bool, StarException> {
                                        auto x = static_cast<std::size_t>(std::int64_t(pos[0]) -
                                                                          region.x_min());
                                        auto y = static_cast<std::size_t>(std::int64_t(pos[1]) -
                                                                          region.y_min());
                                        if (auto r =
                                                std::invoke(function, results(x, y), pos, tile);
                                            !r)
                                            return std::unexpected(std::move(r.error()));
                                        return true;
                                    });
            if (!defaults)
                return std::unexpected(std::move(defaults.error()));
        }
        return {};
    }

    // Visit each loaded sector window once. Local bounds index the borrowed
    // sector; source_min retains query-space coordinates across the seam.
    template <typename Function>
    requires std::invocable<Function&, Array&, RectI const&, Vec2I const&> &&
             (std::same_as<std::invoke_result_t<Function&, Array&, RectI const&, Vec2I const&>,
                           void> ||
              std::same_as<std::invoke_result_t<Function&, Array&, RectI const&, Vec2I const&>,
                           std::expected<void, StarException>>)
    auto visit_loaded_sectors(RectI const& region, Function&& function)
        -> std::invoke_result_t<Function&, Array&, RectI const&, Vec2I const&> {
        using Result = std::invoke_result_t<Function&, Array&, RectI const&, Vec2I const&>;
        for (auto const split : split_rects_(y_clamp_rect_(region))) {
            auto const& rect = split.rect;
            if (rect.is_empty())
                continue;
            auto first = SectorArray::sector_for(rect.x_min(), rect.y_min());
            auto last = SectorArray::sector_for(rect.x_max() - 1, rect.y_max() - 1);
            for (std::size_t x = first[0]; x <= last[0]; ++x) {
                for (std::size_t y = first[1]; y <= last[1]; ++y) {
                    auto sector = tileSectors_.sector({x, y});
                    if (!sector)
                        continue;
                    auto corner = Vec2I(SectorArray::sector_corner({x, y}));
                    auto local = rect.translated(-corner);
                    RectI const window(std::max(local.x_min(), 0), std::max(local.y_min(), 0),
                                       std::min(local.x_max(), static_cast<int>(SECTOR_SIZE)),
                                       std::min(local.y_max(), static_cast<int>(SECTOR_SIZE)));
                    Vec2I const sourceMin(split.source_x(corner[0] + window.x_min()),
                                          corner[1] + window.y_min());
                    if constexpr (std::is_void_v<Result>)
                        std::invoke(function, sector->get(), window, sourceMin);
                    else if (auto result = std::invoke(function, sector->get(), window, sourceMin);
                             !result)
                        return result;
                }
            }
        }
        if constexpr (!std::is_void_v<Result>)
            return {};
    }

    template <typename Function>
    requires tile_array_callback<Function, Tile&>
    [[nodiscard]] std::expected<void, StarException> tile_eval(RectI const& region,
                                                               Function&& function) {
        for (auto const split : split_rects_(region)) {
            auto rect = y_clamp_rect_(split.rect);
            if (rect.is_empty())
                continue;
            auto visited =
                tileSectors_.eval(rect.x_min(), rect.y_min(), rect.width(), rect.height(),
                                  [&](std::size_t x, std::size_t y,
                                      std::optional<std::reference_wrapper<Tile>> tile)
                                      -> std::expected<bool, StarException> {
                                      Vec2I const pos(split.source_x(x), static_cast<int>(y));
                                      if (auto r = std::invoke(function, pos, tile->get()); !r)
                                          return std::unexpected(std::move(r.error()));
                                      return true;
                                  });
            if (!visited)
                return std::unexpected(std::move(visited.error()));
        }
        return {};
    }

    // Only loaded, in-world columns are visited. Repeat keeps every unwrapped
    // query coordinate; Canonical visits the world once for full-width queries.
    template <typename Function>
    requires tile_array_callback<Function, std::span<Tile const>>
    [[nodiscard]] std::expected<void, StarException>
    tile_each_columns(RectI const& region, Function&& function,
                      WrapMode mode = WrapMode::Canonical) const {
        return visit_columns_(region, function, std::nullopt, mode);
    }

    template <typename Function>
    requires tile_array_callback<Function, std::span<Tile>&>
    [[nodiscard]] std::expected<void, StarException> tile_eval_columns(RectI const& region,
                                                                       Function&& function) {
        return visit_columns_(region, function, std::nullopt, WrapMode::Canonical);
    }

    // Within one wrapped slice, callbacks may run concurrently. All jobs
    // finish before the next slice starts or the function returns on error.
    template <typename Function>
    requires tile_array_callback<Function, std::span<Tile const>>
    [[nodiscard]] std::expected<void, StarException>
    tile_each_columns_parallel(WorkerPool& workers, RectI const& region, Function&& function,
                               WrapMode mode = WrapMode::Canonical) const {
        return visit_columns_(region, function, std::ref(workers), mode);
    }

    template <typename Function>
    requires tile_array_callback<Function, Tile const&, bool>
    [[nodiscard]] std::expected<bool, StarException> tile_satisfies(RectI const& region,
                                                                    Function&& function) const {
        auto result =
            tile_each_abortable_(region,
                                 [&](Vec2I const& pos,
                                     Tile const& tile) -> std::expected<bool, StarException> {
                                     auto r = std::invoke(function, pos, tile);
                                     if (!r)
                                         return std::unexpected(std::move(r.error()));
                                     return !*r;
                                 },
                                 WrapMode::Canonical);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return !*result;
    }

    template <typename Function>
    requires tile_array_callback<Function, Tile const&, bool>
    [[nodiscard]] std::expected<bool, StarException>
    tile_satisfies(Vec2I const& pos, unsigned distance, Function&& function) const {
        auto radius = std::int64_t(distance);
        auto xMin = pos[0] - radius, yMin = pos[1] - radius;
        auto xMax = pos[0] + radius + 1, yMax = pos[1] + radius + 1;
        if (!std::in_range<int>(xMin) || !std::in_range<int>(xMax) || !std::in_range<int>(yMin) ||
            !std::in_range<int>(yMax))
            return std::unexpected(
                MultiArrayException("TileSectorArray search bounds exceed RectI"));
        return tile_satisfies(RectI(static_cast<int>(xMin), static_cast<int>(yMin),
                                    static_cast<int>(xMax), static_cast<int>(yMax)),
                              function);
    }
private:
    struct SplitRect {
        RectI rect;
        std::int64_t xOffset;
        int source_x(std::int64_t x) const {
            return static_cast<int>(xOffset + x);
        }
    };

    unsigned wrapped_x_(std::int64_t x) const {
        if (!worldSize_[0])
            return 0;
        auto remainder = x % worldSize_[0];
        return static_cast<unsigned>(remainder < 0 ? remainder + worldSize_[0] : remainder);
    }

    int row_limit_() const {
        return worldSize_[0] ? static_cast<int>(worldSize_[1]) : 0;
    }
    bool valid_row_(int y) const {
        return y >= 0 && y < row_limit_();
    }

    RectI y_clamp_rect_(RectI const& rect) const {
        auto limit = row_limit_();
        return {rect.x_min(), std::clamp(rect.y_min(), 0, limit), rect.x_max(),
                std::clamp(rect.y_max(), 0, limit)};
    }

    auto split_rects_(RectI const& rect, WrapMode mode = WrapMode::Canonical) const {
        std::int64_t worldWidth = worldSize_[0];
        std::int64_t begin = rect.x_min(), end = rect.x_max();
        if (worldWidth && mode == WrapMode::Canonical && end - begin >= worldWidth) {
            begin = 0;
            end = worldWidth;
        }
        auto offset = begin - wrapped_x_(begin);
        std::int64_t count = rect.is_empty() ? 0
                             : worldWidth    ? 1 + (end - offset - 1) / worldWidth
                                             : 1;
        return std::views::iota(std::int64_t{0}, count) |
               std::views::transform([=](std::int64_t i) -> SplitRect {
                   if (!worldWidth)
                       return {rect, 0};
                   auto origin = offset + i * worldWidth;
                   return {RectI(static_cast<int>(std::max<std::int64_t>(0, begin - origin)),
                                 rect.y_min(), static_cast<int>(std::min(worldWidth, end - origin)),
                                 rect.y_max()),
                           origin};
               });
    }

    template <typename Function>
    requires tile_array_callback<Function, Tile const&, bool>
    std::expected<bool, StarException> visit_default_rows_(SplitRect const& split,
                                                           Function&& function) const {
        auto const& rect = split.rect;
        for (auto [begin, end] : {std::pair{rect.y_min(), std::min(rect.y_max(), 0)},
                                  std::pair{std::max(rect.y_min(), row_limit_()), rect.y_max()}}) {
            if (begin >= end)
                continue;
            for (int x = rect.x_min(); x < rect.x_max(); ++x) {
                for (int y = begin; y < end; ++y) {
                    Vec2I const pos(split.source_x(x), y);
                    auto r = std::invoke(function, pos, default_);
                    if (!r || !*r)
                        return r;
                }
            }
        }
        return true;
    }

    template <typename Function>
    requires tile_array_callback<Function, Tile const&, bool>
    std::expected<bool, StarException>
    tile_each_abortable_(RectI const& region, Function&& function, WrapMode mode) const {
        for (auto const split : split_rects_(region, mode)) {
            auto rect = y_clamp_rect_(split.rect);
            if (!rect.is_empty()) {
                auto visited = tileSectors_.eval(
                    rect.x_min(), rect.y_min(), rect.width(), rect.height(),
                    [&](std::size_t x, std::size_t y,
                        std::optional<std::reference_wrapper<Tile const>> tile) {
                        Vec2I const pos(split.source_x(x), static_cast<int>(y));
                        return std::invoke(function, pos, tile ? tile->get() : default_);
                    },
                    true);
                if (!visited || !*visited)
                    return visited;
            }
            auto defaults = visit_default_rows_(split, function);
            if (!defaults || !*defaults)
                return defaults;
        }
        return true;
    }

    template <typename Self, typename Function>
    requires std::same_as<std::remove_const_t<Self>, TileSectorArray> &&
             tile_array_callback<
                 Function,
                 std::conditional_t<std::is_const_v<Self>, std::span<Tile const>, std::span<Tile>&>>
    std::expected<void, StarException>
    visit_columns_(this Self& self, RectI const& region, Function& function,
                   std::optional<std::reference_wrapper<WorkerPool>> workers, WrapMode mode) {
        using Value = std::conditional_t<std::is_const_v<Self>, Tile const, Tile>;
        for (auto const split : self.split_rects_(self.y_clamp_rect_(region), mode)) {
            auto const& rect = split.rect;
            auto columnVisitor = [&](std::size_t x, std::size_t y,
                                     std::optional<std::span<Value>> column,
                                     std::size_t) -> std::expected<bool, StarException> {
                Vec2I const pos(split.source_x(x), static_cast<int>(y));
                auto r = [&] {
                    if constexpr (std::is_const_v<Self>)
                        return std::invoke(function, pos, std::span<Value>(*column));
                    else
                        return std::invoke(function, pos, *column);
                }();
                if (!r)
                    return std::unexpected(std::move(r.error()));
                return true;
            };
            auto visited =
                workers ? self.tileSectors_.eval_columns_parallel(workers->get(), rect.x_min(),
                                                                  rect.y_min(), rect.width(),
                                                                  rect.height(), columnVisitor)
                        : self.tileSectors_.eval_columns(rect.x_min(), rect.y_min(), rect.width(),
                                                         rect.height(), columnVisitor);
            if (!visited)
                return std::unexpected(std::move(visited.error()));
        }
        return {};
    }

    Vec2U worldSize_{};
    Tile default_{};
    SectorArray tileSectors_;
};

}  // namespace Star

export module star.tile_sector_array;

export namespace Star {
using ::Star::tile_array_callback;
using ::Star::tile_array_writer;
using ::Star::tile_array_result;
using ::Star::TileSectorArray;
}  // namespace Star
