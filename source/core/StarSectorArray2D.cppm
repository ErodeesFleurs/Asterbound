module;

import star.multi_array;
import star.list;
import star.format;
import star.set;
import star.vector;
import star.thread;
import star.worker_pool;

import std;

namespace Star {

template <std::size_t sectorSize>
concept valid_sector_size = sectorSize > 0 &&
                            sectorSize <= std::numeric_limits<std::size_t>::max() / sectorSize;

template <typename Function, typename Element>
concept sector_element_visitor = requires(Function& function, std::size_t x,
                                          std::optional<std::reference_wrapper<Element>> element) {
    {
        std::invoke(function, x, std::size_t{}, element)
    } -> std::same_as<std::expected<bool, StarException>>;
};

template <typename Function, typename Element>
concept sector_column_visitor = requires(Function& function) {
    {
        std::invoke(function, std::size_t{}, std::size_t{}, std::optional<std::span<Element>>{},
                    std::size_t{})
    } -> std::same_as<std::expected<bool, StarException>>;
};

// Pages and their sector blocks are allocated only where sectors are loaded.
template <typename ElementT, std::size_t sectorSize>
requires valid_sector_size<sectorSize>
class SectorArray2D {
public:
    using Element = ElementT;
    using Sector = Vec2S;

    struct SectorRange {
        // Lower left sector
        Vec2S min;
        // Upper right sector *non-inclusive*
        Vec2S max;
    };

    struct Array {
        Array()
        requires std::default_initializable<Element>
            : elements() {}

        explicit Array(Element const& value)
        requires(std::default_initializable<Element> && std::is_copy_assignable_v<Element>)
        {
            elements.fill(value);
        }

        template <typename Self>
        requires std::is_lvalue_reference_v<Self&&>
        decltype(auto) operator()(this Self&& self, std::size_t x, std::size_t y) {
            if constexpr (Star::DEBUG_ENABLED)
                Star::star_assert_failed(x < sectorSize && y < sectorSize);
            return self.elements[x * sectorSize + y];
        }

        std::array<Element, sectorSize * sectorSize> elements;
    };

    SectorArray2D() = default;
    SectorArray2D(std::size_t sectorsWide, std::size_t sectorsHigh) {
        init(sectorsWide, sectorsHigh);
    }

    SectorArray2D(SectorArray2D&& other)
        : sectorExtent_(std::exchange(other.sectorExtent_, Vec2S{})),
          pages_(std::move(other.pages_)),
          loadedSectors_(std::move(other.loadedSectors_)) {}
    SectorArray2D& operator=(SectorArray2D&& other) {
        sectorExtent_ = std::exchange(other.sectorExtent_, Vec2S{});
        pages_ = std::move(other.pages_);
        loadedSectors_ = std::move(other.loadedSectors_);
        return *this;
    }

    void init(std::size_t sectorsWide, std::size_t sectorsHigh) {
        constexpr auto MAX_SECTORS = std::numeric_limits<std::size_t>::max() / sectorSize;
        if (sectorsWide > MAX_SECTORS || sectorsHigh > MAX_SECTORS)
            Star::fatal_error("SectorArray2D element extent overflows", false);
        if (sectorsWide && sectorsHigh > std::numeric_limits<std::size_t>::max() / sectorsWide)
            Star::fatal_error("SectorArray2D sector extent product overflows", false);
        pages_.clear();
        auto pageCount = [](std::size_t n) { return n / PAGE_SIDE + (n % PAGE_SIDE != 0); };
        auto resized = pages_.set_size(pageCount(sectorsWide), pageCount(sectorsHigh));
        if (!resized)
            Star::fatal_error(resized.error().what(), false);
        sectorExtent_ = {sectorsWide, sectorsHigh};
        loadedSectors_.clear();
    }

    std::size_t width() const {
        return sectorExtent_[0] * sectorSize;
    }
    std::size_t height() const {
        return sectorExtent_[1] * sectorSize;
    }

    bool sector_valid(Sector const& id) const {
        return id[0] < sectorExtent_[0] && id[1] < sectorExtent_[1];
    }

    static Sector sector_for(std::size_t x, std::size_t y) {
        return {x / sectorSize, y / sectorSize};
    }

    // Empty rectangles visit nothing, regardless of origin. Nonempty rectangles
    // must fit entirely in this grid; do not wrap or clip at this layer.
    [[nodiscard]] std::expected<SectorRange, StarException>
    sector_range(std::size_t minX, std::size_t minY, std::size_t width, std::size_t height) const {
        auto first = sector_for(minX, minY);
        if (!width || !height)
            return SectorRange{first, first};
        if (minX > this->width() || width > this->width() - minX || minY > this->height() ||
            height > this->height() - minY)
            return std::unexpected(OutOfRangeException("SectorArray2D rectangle outside grid"));
        auto last = sector_for(minX + width - 1, minY + height - 1);
        return SectorRange{first, {last[0] + 1, last[1] + 1}};
    }

    static Vec2S sector_corner(Sector const& id) {
        return {id[0] * sectorSize, id[1] * sectorSize};
    }

    bool is_sector_loaded(Sector const& id) const {
        return sector(id).has_value();
    }

    // Owning snapshot: safe to iterate while unloading sectors.
    List<Sector> loaded_sectors() const {
        return loadedSectors_.values();
    }
    template <typename Predicate>
    requires std::predicate<Predicate&, Sector const&>
    List<Sector> loaded_sectors_if(Predicate&& matches) const {
        List<Sector> selected;
        for (auto const& id : loadedSectors_) {
            if (std::invoke(matches, id))
                selected.push_back(id);
        }
        return selected;
    }
    std::size_t loaded_sector_count() const {
        return loadedSectors_.size();
    }

    // All borrows expire when the block is destroyed, replaced, or reinitialized.
    template <typename Self>
    requires std::is_lvalue_reference_v<Self&&>
    auto sector(this Self&& self, Sector const& id) {
        using Block =
            std::conditional_t<std::is_const_v<std::remove_reference_t<Self>>, Array const, Array>;
        using Borrow = std::optional<std::reference_wrapper<Block>>;
        if (self.sector_valid(id)) {
            if (auto const& page = self.pages_(id[0] / PAGE_SIDE, id[1] / PAGE_SIDE)) {
                if (auto const& slot = page->slots[slot_index_(id[0], id[1])])
                    return Borrow(*slot);
            }
        }
        return Borrow{};
    }

    // Mutators require a valid sector id; passing an empty block unloads it.
    void load_sector(Sector const& id, std::unique_ptr<Array> array) {
        exchange_sector_(id, std::move(array));
    }

    std::unique_ptr<Array> copy_sector(Sector const& id) const
    requires std::is_copy_constructible_v<Array>
    {
        if (auto block = sector(id))
            return std::make_unique<Array>(block->get());
        return {};
    }

    std::unique_ptr<Array> take_sector(Sector const& id) {
        return exchange_sector_(id, {});
    }

    void discard_sector(Sector const& id) {
        take_sector(id);
    }

    template <typename Self>
    requires std::is_lvalue_reference_v<Self&&>
    auto get(this Self&& self, std::size_t x, std::size_t y) {
        auto block = self.sector(sector_for(x, y));
        using Cell = decltype(block->get()(x, y));
        using Borrow = std::optional<std::reference_wrapper<std::remove_reference_t<Cell>>>;
        if (block)
            return Borrow(std::in_place, block->get()(x % sectorSize, y % sectorSize));
        return Borrow{};
    }
private:
    template <typename Self>
    using VisitElement = std::conditional_t<std::is_const_v<Self>, Element const, Element>;
public:
    // Visits sector x, sector y, local column, then row. An unloaded cell is
    // skipped unless evalEmpty is set. The visitor borrows storage only for
    // the call; do not replace sectors or resize the grid during traversal.
    template <typename Self, typename Function>
    requires(std::same_as<std::remove_const_t<Self>, SectorArray2D> &&
             sector_element_visitor<Function, VisitElement<Self>>)
    [[nodiscard]] std::expected<bool, StarException>
    eval(this Self& self, std::size_t minX, std::size_t minY, std::size_t width, std::size_t height,
         Function&& function, bool evalEmpty = false) {
        return self.eval_columns(
            minX, minY, width, height,
            [&](std::size_t x, std::size_t y, std::optional<std::span<VisitElement<Self>>> column,
                std::size_t count) -> std::expected<bool, StarException> {
                for (std::size_t i = 0; i < count; ++i) {
                    std::optional<std::reference_wrapper<VisitElement<Self>>> element;
                    if (column)
                        element.emplace((*column)[i]);
                    auto result = std::invoke(function, x, y + i, element);
                    if (!result || !*result)
                        return result;
                }
                return true;
            },
            evalEmpty);
    }

    // Each span is a contiguous column clipped to one sector. Empty columns
    // carry the same clipped length. False or an error stops serial traversal.
    template <typename Self, typename Function>
    requires(std::same_as<std::remove_const_t<Self>, SectorArray2D> &&
             sector_column_visitor<Function, VisitElement<Self>>)
    [[nodiscard]] std::expected<bool, StarException>
    eval_columns(this Self& self, std::size_t minX, std::size_t minY, std::size_t width,
                 std::size_t height, Function&& function, bool evalEmpty = false) {
        return self.eval_columns_impl_({}, minX, minY, width, height, function, evalEmpty);
    }

    // Parallel jobs share the named visitor: concurrent invocations must be
    // safe. False stops only its x-sector strip; all submitted strips finish
    // before return. The first error in submission order takes precedence.
    template <typename Self, typename Function>
    requires(std::same_as<std::remove_const_t<Self>, SectorArray2D> &&
             sector_column_visitor<Function, VisitElement<Self>>)
    [[nodiscard]] std::expected<bool, StarException>
    eval_columns_parallel(this Self& self, WorkerPool& workers, std::size_t minX, std::size_t minY,
                          std::size_t width, std::size_t height, Function&& function,
                          bool evalEmpty = false) {
        return self.eval_columns_impl_(std::ref(workers), minX, minY, width, height, function,
                                       evalEmpty);
    }
private:
    static constexpr std::size_t PAGE_SIDE = 8;
    struct SectorPage {
        std::array<std::unique_ptr<Array>, PAGE_SIDE * PAGE_SIDE> slots;
        std::size_t occupied = 0;
    };

    static constexpr std::size_t slot_index_(std::size_t sectorX, std::size_t sectorY) {
        return (sectorX % PAGE_SIDE) * PAGE_SIDE + sectorY % PAGE_SIDE;
    }

    template <typename Self, typename Function>
    requires(std::same_as<std::remove_const_t<Self>, SectorArray2D> &&
             sector_column_visitor<Function, VisitElement<Self>>)
    [[nodiscard]] std::expected<bool, StarException>
    eval_columns_impl_(this Self& self, std::optional<std::reference_wrapper<WorkerPool>> workers,
                       std::size_t minX, std::size_t minY, std::size_t width, std::size_t height,
                       Function& function, bool evalEmpty) {
        auto range = self.sector_range(minX, minY, width, height);
        if (!range)
            return std::unexpected(std::move(range.error()));
        if (range->min[0] == range->max[0])
            return true;

        auto const maxX = minX + width;
        auto const maxY = minY + height;
        auto visitStrip = [&](std::size_t sectorX) -> std::expected<bool, StarException> {
            auto const xOrigin = sectorX * sectorSize;
            auto const firstX = std::max(minX, xOrigin) - xOrigin;
            auto const endX = std::min(maxX - xOrigin, sectorSize);
            for (auto sectorY = range->min[1]; sectorY != range->max[1];) {
                auto const& page = self.pages_(sectorX / PAGE_SIDE, sectorY / PAGE_SIDE);
                auto const pageEnd =
                    sectorY + std::min(range->max[1] - sectorY, PAGE_SIDE - sectorY % PAGE_SIDE);
                if (!page && !evalEmpty) {
                    sectorY = pageEnd;
                    continue;
                }
                for (; sectorY != pageEnd; ++sectorY) {
                    using Column = std::optional<std::span<VisitElement<Self>>>;
                    Column elements;
                    if (page) {
                        if (auto const& block = page->slots[slot_index_(sectorX, sectorY)])
                            elements.emplace(block->elements);
                    }
                    if (!elements && !evalEmpty)
                        continue;

                    auto const yOrigin = sectorY * sectorSize;
                    auto const firstY = std::max(minY, yOrigin) - yOrigin;
                    auto const endY = std::min(maxY - yOrigin, sectorSize);
                    auto const count = endY - firstY;
                    auto visitColumns = [&](std::invocable<std::size_t&> auto&& columnAt)
                        -> std::expected<bool, StarException> {
                        for (auto x = firstX; x != endX; ++x) {
                            auto result = std::invoke(function, xOrigin + x, yOrigin + firstY,
                                                      columnAt(x), std::size_t(count));
                            if (!result || !*result)
                                return result;
                        }
                        return true;
                    };
                    // Choose loaded/unloaded once per sector, outside the hot column loop.
                    auto result = elements ? visitColumns([&](std::size_t x) -> Column {
                        return elements->subspan(x * sectorSize + firstY, count);
                    })
                                           : visitColumns([](std::size_t) -> Column { return {}; });
                    if (!result || !*result)
                        return result;
                }
            }
            return true;
        };

        if (!workers || !workers->get().can_parallelize()) {
            for (auto x = range->min[0]; x != range->max[0]; ++x) {
                auto result = visitStrip(x);
                if (!result || !*result)
                    return result;
            }
            return true;
        }

        std::vector<WorkerPoolPromise<bool>> jobs;
        jobs.reserve(range->max[0] - range->min[0]);
        for (auto x = range->min[0]; x != range->max[0]; ++x)
            jobs.push_back(
                workers->get().add_producer<bool>([&visitStrip, x] { return visitStrip(x); }));

        // Every job borrows the visitor and region. Drain even rejected jobs and
        // callback failures before any of those borrows leave scope.
        std::expected<bool, StarException> result = true;
        for (auto const& job : jobs) {
            auto completion = job.get();
            if (result) {
                if (!completion)
                    result = std::unexpected(std::move(completion.error()));
                else if (!completion->get())
                    *result = false;
            }
        }
        return result;
    }

    // A slot is indexed exactly when occupied. Replacing an occupied slot
    // does not touch the sparse index.
    std::unique_ptr<Array> exchange_sector_(Sector const& id, std::unique_ptr<Array> replacement) {
        if constexpr (Star::DEBUG_ENABLED)
            Star::star_assert_failed(sector_valid(id));
        auto& page = pages_(id[0] / PAGE_SIDE, id[1] / PAGE_SIDE);
        if (!page) {
            if (!replacement)
                return {};
            page = std::make_unique<SectorPage>();
        }
        auto& slot = page->slots[slot_index_(id[0], id[1])];
        auto previous = std::exchange(slot, std::move(replacement));
        if (slot && !previous) {
            ++page->occupied;
            loadedSectors_.add(id);
        } else if (!slot && previous) {
            loadedSectors_.remove(id);
            if (--page->occupied == 0)
                page.reset();
        }
        return previous;
    }

    Vec2S sectorExtent_{};
    MultiArray<std::unique_ptr<SectorPage>, 2> pages_;
    HashSet<Sector> loadedSectors_;
};

}  // namespace Star

export module star.sector_array_2d;

export namespace Star {
using ::Star::valid_sector_size;
using ::Star::sector_column_visitor;
using ::Star::sector_element_visitor;
using ::Star::SectorArray2D;
}  // namespace Star
