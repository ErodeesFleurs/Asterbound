module;

import std;
import star.format;
import star.memory;
import star.list;
import star.math_common;
import star.random;
import star.static_random;

namespace Star {

struct WeightedPoolExceptionTag {
    static constexpr std::string_view name() {
        return "WeightedPoolException";
    }
};
using WeightedPoolException = StarError<WeightedPoolExceptionTag, StarException>;

template <typename Item, typename Source>
concept weighted_pool_item_source =
    std::is_constructible_v<Item, Source> &&
    (std::is_constructible_v<Item, Item&&> || std::is_constructible_v<Item, Item const&>);

template <typename Item>
concept weighted_pool_copyable_item = std::is_constructible_v<Item, Item const&>;

template <typename Item>
concept weighted_pool_selectable_item =
    weighted_pool_copyable_item<Item> && std::is_default_constructible_v<Item>;

// The owning List<Item> result must also support vector reserve relocation.
template <typename Item>
concept weighted_pool_unique_item =
    weighted_pool_copyable_item<Item> && std::is_constructible_v<Item, Item&&>;

namespace weighted_pool_detail {
using std::get;

template <std::size_t index, typename Entry>
requires requires(Entry&& entry) { get<index>(std::forward<Entry>(entry)); }
decltype(auto) entry_get(Entry&& entry) {
    return get<index>(std::forward<Entry>(entry));
}

// Use iter_move's type, not its value: calling it can consume the entire entry
// or dereference the iterator again. Zip-like proxies can store T& even when
// their move projection yields T&&; move just that field in this case.
template <typename Source, typename Reference>
requires requires(Reference& entry) { entry_get<1>(std::forward_like<Source>(entry)); }
decltype(auto) entry_payload(Reference& entry) {
    using Field = decltype(entry_get<1>(std::forward_like<Source>(entry)));
    if constexpr (std::is_lvalue_reference_v<Field> && requires {
                      {
                          entry_get<1>(std::declval<Source>())
                      } -> std::same_as<std::remove_reference_t<Field>&&>;
                  })
        return std::move(entry_get<1>(std::forward_like<Source>(entry)));
    else
        return entry_get<1>(std::forward_like<Source>(entry));
}

// Keep the exponential race in log space: fast-math must not turn this
// difference into a ratio that can overflow for a tiny positive weight.
#pragma float_control(precise, on, push)
inline double unique_race_key(double weight, std::uint64_t randomBits) {
    double unit = (static_cast<double>(randomBits >> 12) + 0.5) * 0x1p-52;
    return std::log(-std::log(unit)) - std::log(weight);
}
#pragma float_control(pop)
}  // namespace weighted_pool_detail

template <typename Range>
requires std::ranges::input_range<Range>
using WeightedPoolSourceReference = std::conditional_t<std::is_rvalue_reference_v<Range&&>,
                                                       std::ranges::range_rvalue_reference_t<Range>,
                                                       std::ranges::range_reference_t<Range>>;

template <typename Entry, typename Item, typename Reference = Entry>
concept weighted_pool_entry_source = requires(Reference& entry) {
    static_cast<double>(weighted_pool_detail::entry_get<0>(entry));
    requires weighted_pool_item_source<Item,
                                       decltype(weighted_pool_detail::entry_payload<Entry>(entry))>;
};

template <typename Range, typename Item>
concept weighted_pool_source = std::ranges::input_range<Range> &&
                               weighted_pool_entry_source<WeightedPoolSourceReference<Range>, Item,
                                                          std::ranges::range_reference_t<Range>>;

template <typename Item>
class WeightedPool {
public:
    using value_type = std::pair<double, Item>;
    using container_type = List<value_type>;
    using size_type = typename container_type::size_type;

    WeightedPool() = default;
    WeightedPool(WeightedPool const&)
    requires weighted_pool_copyable_item<Item>
    = default;
    WeightedPool& operator=(WeightedPool const& other)
    requires weighted_pool_copyable_item<Item>
    {
        if (this != std::addressof(other)) {
            WeightedPool copy(other);
            *this = std::move(copy);
        }
        return *this;
    }

    WeightedPool(WeightedPool&& other) noexcept(
        std::is_nothrow_move_constructible_v<container_type>)
        : items_(std::move(other.items_)),
          totalWeight_(std::exchange(other.totalWeight_, 0.0)) {
        other.items_.clear();
    }

    WeightedPool&
    operator=(WeightedPool&& other) noexcept(std::is_nothrow_move_assignable_v<container_type>) {
        if (this != std::addressof(other)) {
            items_ = std::move(other.items_);
            totalWeight_ = std::exchange(other.totalWeight_, 0.0);
            other.items_.clear();
        }
        return *this;
    }

    // Dereference and lvalue get<0> must expose the weight without consuming
    // the payload. Only accepted entries use the range's payload category.
    template <typename Range>
    requires weighted_pool_source<Range, Item>
    [[nodiscard]] static std::expected<WeightedPool, StarException> from_range(Range&& range) {
        WeightedPool pool;
        if constexpr (std::ranges::sized_range<Range>)
            pool.items_.reserve(std::ranges::size(range));
        using Source = WeightedPoolSourceReference<Range>;
        auto position = std::ranges::begin(range);
        auto end = std::ranges::end(range);
        for (; position != end; ++position) {
            auto&& entry = *position;
            double weight = static_cast<double>(weighted_pool_detail::entry_get<0>(entry));
            auto total = pool.checked_total_(weight);
            if (!total)
                return std::unexpected(std::move(total.error()));
            if (weight <= 0.0)
                continue;
            pool.items_.emplace_back(weight, weighted_pool_detail::entry_payload<Source>(entry));
            pool.totalWeight_ = *total;
        }
        return pool;
    }

    template <typename Value>
    requires weighted_pool_item_source<Item, Value&&>
    [[nodiscard]] std::expected<void, StarException> insert(double weight, Value&& value) {
        auto total = checked_total_(weight);
        if (!total)
            return std::unexpected(std::move(total.error()));
        if (weight <= 0.0)
            return {};
        items_.emplace_back(weight, std::forward<Value>(value));
        totalWeight_ = *total;
        return {};
    }

    void clear() {
        items_.clear();
        totalWeight_ = 0.0;
    }

    container_type const& items() const& {
        return items_;
    }
    container_type const& items() && = delete;
    container_type const& items() const&& = delete;

    size_type size() const {
        return items_.size();
    }
    bool empty() const {
        return items_.empty();
    }

    [[nodiscard]] std::expected<std::reference_wrapper<value_type const>, StarException>
    at(size_type index) const& {
        return items_.at(index);
    }
    std::expected<std::reference_wrapper<value_type const>, StarException>
    at(size_type) && = delete;
    std::expected<std::reference_wrapper<value_type const>, StarException>
        at(size_type) const&& = delete;

    [[nodiscard]] std::expected<double, StarException> weight(size_type index) const {
        auto entry = at(index);
        if (!entry)
            return std::unexpected(std::move(entry.error()));
        return entry->get().first;
    }

    [[nodiscard]] std::expected<std::reference_wrapper<Item const>, StarException>
    item(size_type index) const& {
        auto entry = at(index);
        if (!entry)
            return std::unexpected(std::move(entry.error()));
        return std::reference_wrapper<Item const>(entry->get().second);
    }
    std::expected<std::reference_wrapper<Item const>, StarException> item(size_type) && = delete;
    std::expected<std::reference_wrapper<Item const>, StarException>
        item(size_type) const&& = delete;

    // Owning selection copies the chosen item. An empty pool consumes no randomness.
    Item select(RandomSource& rand) const
    requires weighted_pool_selectable_item<Item>
    {
        if (items_.empty())
            return Item{};
        return Item(items_[select_index(rand)].second);
    }

    Item select(RandomService& rand) const
    requires weighted_pool_selectable_item<Item>
    {
        if (items_.empty())
            return Item{};
        return Item(items_[select_index(rand)].second);
    }

    Item select(std::uint64_t seed) const
    requires weighted_pool_selectable_item<Item>
    {
        if (items_.empty())
            return Item{};
        return Item(items_[select_index(seed)].second);
    }

    // Bounded weighted sampling without replacement, unique by original index.
    // Results retain original pool order, independently of item equality.
    List<Item> select_unique(size_type desiredCount, RandomService& rand) const
    requires weighted_pool_unique_item<Item>
    {
        return select_unique(desiredCount, rand.next_u64());
    }

    List<Item> select_unique(size_type desiredCount, std::uint64_t seed) const
    requires weighted_pool_unique_item<Item>
    {
        size_type targetCount = std::min(desiredCount, size());
        List<Item> result;
        result.reserve(targetCount);
        if (targetCount == 0)
            return result;
        if (targetCount == size()) {
            for (auto const& entry : items_)
                result.emplace_back(entry.second);
            return result;
        }
        if (targetCount == 1) {
            result.emplace_back(items_[select_index(++seed)].second);
            return result;
        }

        struct Candidate {
            size_type index;
            double key;
        };
        List<Candidate> candidates;
        candidates.reserve(size());
        // Independent exponential clocks give weighted sampling without replacement.
        // Midpoint uniforms exclude both endpoints, keeping every log-space key finite.
        for (size_type index = 0; index < size(); ++index)
            candidates.emplace_back(index,
                                    weighted_pool_detail::unique_race_key(items_[index].first,
                                                                          static_random_u64(
                                                                              ++seed)));
        auto keyLess = [](Candidate const& left, Candidate const& right) {
            if (left.key != right.key)
                return left.key < right.key;
            return left.index < right.index;
        };
        auto selectedEnd = candidates.begin() + targetCount;
        std::ranges::nth_element(candidates, selectedEnd, keyLess);
        std::ranges::sort(candidates.begin(), selectedEnd, std::ranges::less{}, &Candidate::index);
        for (auto position = candidates.begin(); position != selectedEnd; ++position)
            result.emplace_back(items_[position->index].second);
        return result;
    }

    // Index selection consumes one uniform_double even when the pool is empty.
    size_type select_index(RandomSource& rand) const {
        return select_target_(rand.uniform_double());
    }
    size_type select_index(RandomService& rand) const {
        return select_target_(rand.uniform_double());
    }
    size_type select_index(std::uint64_t seed) const {
        return select_target_(static_random_double(seed));
    }
private:
    [[nodiscard]] std::expected<double, StarException> checked_total_(double weight) const {
        // is_finite uses an integer-bit, non-inlined reference boundary, which is
        // required under production fast-math flags for both inputs and overflow.
        if (!is_finite(weight))
            return std::unexpected(WeightedPoolException("Weighted pool weights must be finite"));
        if (weight <= 0.0)
            return totalWeight_;
        double total = totalWeight_ + weight;
        if (!is_finite(total))
            return std::unexpected(WeightedPoolException("Weighted pool total weight overflow"));
        return total;
    }

    size_type select_target_(double target) const {
        if (items_.empty())
            return npos;
        // Preserve the original normalized scan and final-index rounding fallback.
        double accumulatedWeight = 0.0;
        for (size_type index = 0; index < items_.size(); ++index) {
            accumulatedWeight += items_[index].first / totalWeight_;
            if (target <= accumulatedWeight)
                return index;
        }
        return items_.size() - 1;
    }

    container_type items_;
    double totalWeight_ = 0.0;
};

}  // namespace Star

export module star.weighted_pool;

export namespace Star {
using ::Star::WeightedPool;
using ::Star::WeightedPoolException;
using ::Star::WeightedPoolExceptionTag;
using ::Star::weighted_pool_copyable_item;
using ::Star::weighted_pool_entry_source;
using ::Star::weighted_pool_item_source;
using ::Star::weighted_pool_selectable_item;
using ::Star::weighted_pool_source;
using ::Star::WeightedPoolSourceReference;
using ::Star::weighted_pool_unique_item;
}  // namespace Star
