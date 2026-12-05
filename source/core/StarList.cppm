module;
import star.memory;
import star.text_formatter;
import star.hash;

import std;

import star.static_vector;
import star.small_vector;
import star.pythonic;
import star.optional;
import star.format;

import star.algorithm;
namespace Star {

// Only explicitly opted-in owning sequences participate in generic codecs.
template <typename T>
concept sequence_container =
    requires { typename std::remove_cvref_t<T>::SequenceContainerTag; } && std::ranges::range<T>;

template <typename Left, typename Right>
concept sequence_equal = requires(Left&& left, Right&& right) {
    static_cast<bool>(std::forward<Left>(left) == std::forward<Right>(right));
};

template <typename Left, typename Right>
concept sequence_less = requires(Left&& left, Right&& right) {
    static_cast<bool>(std::forward<Left>(left) < std::forward<Right>(right));
};

template <typename Function, typename... Args>
concept sequence_callable = algorithm_invocable<Function, Args...>;

template <typename Function, typename... Args>
concept sequence_predicate = algorithm_predicate<Function, Args...>;

template <typename Function, typename... Args>
concept sequence_comparator =
    sequence_predicate<Function, Args...> &&
    (!AlgorithmResultInfo<
        std::remove_cvref_t<std::invoke_result_t<Function, Args...>>>::IS_FALLIBLE);

template <typename Function, typename Reference>
concept sequence_transform =
    sequence_callable<Function, Reference> &&
    ((!AlgorithmResultInfo<
          std::remove_cvref_t<std::invoke_result_t<Function, Reference>>>::IS_FALLIBLE &&
      requires(Function function, Reference value) {
          value = std::invoke(function, std::forward<Reference>(value));
      }) ||
     (AlgorithmResultInfo<
          std::remove_cvref_t<std::invoke_result_t<Function, Reference>>>::IS_FALLIBLE &&
      requires(Function function, Reference value) {
          value = *std::invoke(function, std::forward<Reference>(value));
      }));

template <typename Function, typename Reference>
using SequenceMappedValue = typename AlgorithmResultInfo<
    std::remove_cvref_t<std::invoke_result_t<Function, Reference>>>::value_type;

template <typename Function, typename Reference>
concept sequence_mapping = sequence_callable<Function, Reference> &&
                           std::is_object_v<SequenceMappedValue<Function, Reference>> &&
                           std::is_move_constructible_v<SequenceMappedValue<Function, Reference>>;

template <typename Range>
using SequenceSourceReference = std::conditional_t<std::is_rvalue_reference_v<Range&&>,
                                                   std::ranges::range_rvalue_reference_t<Range>,
                                                   std::ranges::range_reference_t<Range>>;

template <typename Range, typename Element>
concept sequence_source = std::ranges::input_range<Range> &&
                          std::is_constructible_v<Element, SequenceSourceReference<Range>>;

template <typename Result>
concept sequence_status =
    std::same_as<Result, void> || std::same_as<Result, std::expected<void, StarException>>;

template <typename Sequence>
concept sequence_alias_target =
    sequence_container<Sequence> && std::ranges::forward_range<Sequence> &&
    std::ranges::common_range<Sequence> && std::ranges::sized_range<Sequence> &&
    requires(Sequence& sequence) {
        typename Sequence::value_type;
        typename Sequence::reference;
        typename Sequence::iterator;
        typename Sequence::const_iterator;
        { sequence.size() } -> std::convertible_to<std::size_t>;
        { sequence.empty() } -> std::convertible_to<bool>;
    };

template <typename Sequence>
concept sequence_append_target = sequence_alias_target<Sequence> && requires(Sequence& sequence) {
    typename Sequence::AppendResult;
    requires sequence_status<typename Sequence::AppendResult>;
    { sequence.max_size() } -> std::convertible_to<std::size_t>;
};

template <typename Sequence>
concept sequence_set_target =
    sequence_container<Sequence> &&
    requires(Sequence& sequence, std::size_t position, typename Sequence::value_type&& value) {
        { sequence.size() } -> std::convertible_to<std::size_t>;
        requires sequence_status<decltype(sequence.resize(position))>;
        sequence[position] = std::move(value);
    } &&
    (!std::is_void_v<decltype(std::declval<Sequence&>().resize(std::size_t{}))> ||
     requires(Sequence const& sequence) {
         { sequence.max_size() } -> std::convertible_to<std::size_t>;
     });

namespace sequence_algorithms {

template <typename Sequence>
using ElementBorrow = std::expected<
    std::reference_wrapper<std::remove_reference_t<std::ranges::range_reference_t<Sequence>>>,
    StarException>;

template <typename Sequence>
auto first(Sequence& sequence) -> ElementBorrow<Sequence> {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("first() called on empty list"));
    return ElementBorrow<Sequence>(std::in_place, *sequence.begin());
}

template <typename Sequence>
auto last(Sequence& sequence) -> ElementBorrow<Sequence> {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("last() called on empty list"));
    return ElementBorrow<Sequence>(std::in_place, *std::prev(sequence.end()));
}

template <typename Sequence>
auto front_value(Sequence const& sequence) -> std::optional<typename Sequence::value_type> {
    if (sequence.empty())
        return std::nullopt;
    return std::optional<typename Sequence::value_type>(std::in_place, *sequence.begin());
}

template <typename Sequence>
auto back_value(Sequence const& sequence) -> std::optional<typename Sequence::value_type> {
    if (sequence.empty())
        return std::nullopt;
    return std::optional<typename Sequence::value_type>(std::in_place, *std::prev(sequence.end()));
}

template <typename Sequence>
std::expected<void, StarException> pop_back_checked(Sequence& sequence) {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("pop_back_checked() called on empty list"));
    sequence.erase(std::prev(sequence.end()));
    return {};
}

template <typename Result, typename Sequence>
Result take_nonempty_back(Sequence& sequence) {
    typename Sequence::value_type value = std::move(*std::prev(sequence.end()));
    sequence.erase(std::prev(sequence.end()));
    return Result(std::in_place, std::move(value));
}

template <typename Sequence>
auto take_back(Sequence& sequence) -> std::expected<typename Sequence::value_type, StarException> {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("take_back() called on empty list"));
    return take_nonempty_back<std::expected<typename Sequence::value_type, StarException>>(
        sequence);
}

template <typename Sequence>
auto try_take_back(Sequence& sequence) -> std::optional<typename Sequence::value_type> {
    if (sequence.empty())
        return std::nullopt;
    return take_nonempty_back<std::optional<typename Sequence::value_type>>(sequence);
}

template <typename Sequence>
std::expected<void, StarException> pop_front_checked(Sequence& sequence) {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("pop_front_checked() called on empty list"));
    sequence.pop_front();
    return {};
}

template <typename Sequence>
auto take_front(Sequence& sequence) -> std::expected<typename Sequence::value_type, StarException> {
    if (sequence.empty())
        return std::unexpected(OutOfRangeException("take_front() called on empty list"));
    typename Sequence::value_type value = std::move(sequence.front());
    sequence.pop_front();
    return value;
}

template <typename Sequence>
void truncate_back(Sequence& sequence, std::size_t maximumSize) {
    while (sequence.size() > maximumSize)
        sequence.erase(std::prev(sequence.end()));
}

template <typename Sequence>
void truncate_front(Sequence& sequence, std::size_t maximumSize) {
    while (sequence.size() > maximumSize)
        sequence.pop_front();
}

template <typename Sequence>
auto at(Sequence& sequence, std::size_t n) -> ElementBorrow<Sequence> {
    if (n >= sequence.size())
        return std::unexpected(OutOfRangeException(Star::format("out of range list::at({})", n)));
    return ElementBorrow<Sequence>(std::in_place, sequence[n]);
}

template <typename Sequence>
void erase_at(Sequence& sequence, std::size_t i) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(i < sequence.size());
    sequence.erase(sequence.begin() + i);
}

// Half-open range: [size(), size()) is valid, including on an empty sequence.
template <typename Sequence>
void erase_at(Sequence& sequence, std::size_t first, std::size_t last) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(first <= last && last <= sequence.size());
    auto begin = sequence.begin();
    sequence.erase(begin + first, begin + last);
}

template <typename Sequence>
std::expected<void, StarException> move_at(Sequence& sequence, std::size_t from, std::size_t to) {
    if (from >= sequence.size() || to >= sequence.size())
        return std::unexpected(OutOfRangeException("List::move index out of range"));
    if (from == to)
        return {};
    auto begin = sequence.begin();
    auto source = begin + from;
    auto target = begin + to;
    if (from < to)
        std::rotate(source, source + 1, target + 1);
    else
        std::rotate(target, source, source + 1);
    return {};
}

template <typename Sequence>
auto take_at(Sequence& sequence, std::size_t i)
    -> std::expected<typename Sequence::value_type, StarException> {
    if (i >= sequence.size())
        return std::unexpected(OutOfRangeException("take_at index out of range"));
    typename Sequence::value_type value = std::move(sequence[i]);
    sequence.erase(sequence.begin() + i);
    return value;
}

template <typename Sequence>
auto wrap(Sequence& sequence, std::size_t n) -> ElementBorrow<Sequence> {
    auto size = sequence.size();
    if (size == 0)
        return std::unexpected(OutOfRangeException("wrap() called on empty list"));
    return ElementBorrow<Sequence>(std::in_place, sequence[n % size]);
}

template <typename Sequence, typename Value>
std::size_t index_of(Sequence const& sequence, Value const& value, std::size_t from) {
    if (from >= sequence.size())
        return npos;
    auto begin = sequence.begin();
    auto end = sequence.end();
    auto found =
        std::find(begin + static_cast<typename Sequence::difference_type>(from), end, value);
    return found == end ? npos : static_cast<std::size_t>(found - begin);
}

template <typename Sequence, typename Value>
std::size_t last_index_of(Sequence const& sequence, Value const& value, std::size_t til) {
    std::size_t index = npos;
    auto end = std::min(sequence.size(), til);
    for (std::size_t i = 0; i < end; ++i) {
        if (sequence[i] == value)
            index = i;
    }
    return index;
}

template <typename Storage, typename Value, typename Comparator>
auto sorted_insert_position(Storage& storage, Value const& value, Comparator& comparator) {
    return std::upper_bound(storage.begin(), storage.end(), value,
                            [&](auto const& left, auto const& right) {
                                return static_cast<bool>(std::invoke(comparator, left, right));
                            });
}

template <sequence_set_target Sequence>
[[nodiscard]] auto set(Sequence& sequence, std::size_t pos, typename Sequence::value_type&& value)
    -> std::expected<void, StarException> {
    if (pos == std::numeric_limits<std::size_t>::max())
        return std::unexpected(OutOfRangeException("sequence::set index overflows size"));
    if constexpr (std::is_void_v<decltype(sequence.resize(pos + 1))>) {
        if (pos >= sequence.max_size())
            return std::unexpected(OutOfRangeException("sequence::set index exceeds maximum size"));
    }
    if (pos >= sequence.size()) {
        if constexpr (std::is_void_v<decltype(sequence.resize(pos + 1))>) {
            sequence.resize(pos + 1);
        } else {
            auto resized = sequence.resize(pos + 1);
            if (!resized)
                return std::unexpected(std::move(resized.error()));
        }
    }
    sequence[pos] = std::move(value);
    return {};
}

template <sequence_alias_target Sequence, std::input_or_output_iterator Iterator>
bool iterator_aliases(Sequence& sequence, Iterator const& iterator) {
    if (sequence.empty())
        return false;
    if constexpr (std::ranges::contiguous_range<Sequence> && std::contiguous_iterator<Iterator> &&
                  std::same_as<std::iter_value_t<Iterator>, typename Sequence::value_type>) {
        auto elements = std::span(sequence);
        std::less<> less;
        return !less(std::to_address(iterator), std::to_address(elements.begin())) &&
               !less(std::to_address(elements.end()), std::to_address(iterator));
    } else if constexpr (std::same_as<Iterator, typename Sequence::iterator> ||
                         std::same_as<Iterator, typename Sequence::const_iterator>) {
        for (auto position = sequence.begin(); position != sequence.end(); ++position)
            if (position == iterator)
                return true;
        return iterator == sequence.end();
    } else if constexpr (requires { iterator.base(); }) {
        using Base = std::remove_cvref_t<decltype(iterator.base())>;
        if constexpr (std::input_or_output_iterator<Base> && !std::same_as<Base, Iterator>)
            return iterator_aliases(sequence, iterator.base());
        else
            return false;
    } else {
        return false;
    }
}

template <sequence_alias_target Sequence, std::ranges::input_range Source>
bool aliases(Sequence& sequence, Source& source) {
    if constexpr (std::same_as<std::remove_cv_t<Sequence>, std::remove_cv_t<Source>>) {
        if (std::addressof(sequence) == std::addressof(source))
            return true;
    }
    if constexpr (std::ranges::forward_range<Source>) {
        if (std::ranges::empty(source) || sequence.empty())
            return false;
        if constexpr (std::ranges::contiguous_range<Source> &&
                      std::same_as<std::ranges::range_value_t<Source>,
                                   typename Sequence::value_type> &&
                      std::is_lvalue_reference_v<typename Sequence::reference>) {
            // Contiguous data access does not evaluate an adaptor's payload projection.
            auto const& first = *std::ranges::data(source);
            if constexpr (std::ranges::contiguous_range<Sequence>) {
                auto elements = std::span(sequence);
                std::less<> less;
                return !less(std::addressof(first), std::to_address(elements.begin())) &&
                       less(std::addressof(first), std::to_address(elements.end()));
            } else {
                for (auto& element : sequence)
                    if (std::addressof(element) == std::addressof(first))
                        return true;
            }
        } else {
            return iterator_aliases(sequence, std::ranges::begin(source));
        }
    }
    return false;
}

template <sequence_append_target Sequence, std::ranges::input_range Source>
void reserve_append(Sequence& sequence, Source& source) {
    if constexpr (std::ranges::sized_range<Source> &&
                  requires { sequence.reserve(std::size_t{}); }) {
        auto added = std::ranges::size(source);
        auto maximum = static_cast<std::size_t>(sequence.max_size());
        if (added > maximum - sequence.size())
            return;  // Preserve the storage's ordinary first-error/partial-prefix behavior.
        auto needed = sequence.size() + static_cast<std::size_t>(added);
        if constexpr (requires { sequence.capacity(); }) {
            auto capacity = static_cast<std::size_t>(sequence.capacity());
            if (needed > capacity) {
                auto growth = capacity > maximum - capacity ? maximum : capacity + capacity;
                sequence.reserve(std::max(needed, growth));
            }
        } else {
            // SmallVector already applies geometric growth in reserve().
            sequence.reserve(needed);
        }
    }
}

template <typename Sequence, typename Source>
concept append_source =
    sequence_append_target<Sequence> && sequence_source<Source, typename Sequence::value_type> &&
    requires(Sequence& sequence, SequenceSourceReference<Source> value) {
        sequence.emplace_back(std::forward<SequenceSourceReference<Source>>(value));
    };

template <typename Sequence, typename Source>
requires append_source<Sequence, Source>
auto append_range(Sequence& sequence, Source&& source) -> typename Sequence::AppendResult;

template <typename Sequence, typename Source>
requires append_source<Sequence, Source>
auto append_overlapping_range(Sequence& sequence, Source&& source) ->
    typename Sequence::AppendResult {
    using Result = typename Sequence::AppendResult;
    // Keep snapshot allocation out of the ordinary append path. Bounded storage
    // must not consume elements past its successful prefix.
    std::vector<typename Sequence::value_type> snapshot;
    std::size_t limit = sequence.max_size() - sequence.size();
    if constexpr (std::ranges::sized_range<Source>) {
        auto count = std::ranges::size(source);
        snapshot.reserve(count > limit ? limit : static_cast<std::size_t>(count));
    }
    bool overflow = false;
    for (auto&& element : source) {
        if (snapshot.size() == limit) {
            overflow = true;
            break;
        }
        if constexpr (std::is_rvalue_reference_v<Source&&>)
            snapshot.emplace_back(std::move(element));
        else
            snapshot.emplace_back(std::forward<decltype(element)>(element));
    }
    if constexpr (std::is_void_v<Result>) {
        append_range(sequence, std::move(snapshot));
    } else {
        auto appended = append_range(sequence, std::move(snapshot));
        if (!appended)
            return std::unexpected(std::move(appended.error()));
        if (overflow)
            return std::unexpected(
                StaticVectorSizeException("append_range exceeds sequence capacity"));
        return {};
    }
}

template <typename Sequence, typename Source>
requires append_source<Sequence, Source>
auto append_range(Sequence& sequence, Source&& source) -> typename Sequence::AppendResult {
    using Result = typename Sequence::AppendResult;
    // Detect self, contiguous borrowed storage, and forward iterator/base overlap
    // without evaluating source payload callbacks. Opaque custom borrowing and
    // callback-produced references must not overlap destination storage unless
    // their underlying iterator/base already identifies that overlap. Single-pass
    // sources likewise must not borrow destination storage.
    if (aliases(sequence, source))
        return append_overlapping_range(sequence, std::forward<Source>(source));

    reserve_append(sequence, source);
    // Bulk construction is equivalent only when elements, conversions and the
    // allocator cannot observe the intermediate size of the destination.
    if constexpr (std::is_void_v<Result> && std::ranges::contiguous_range<Source> &&
                  std::ranges::common_range<Source> &&
                  std::same_as<std::ranges::range_value_t<Source>, typename Sequence::value_type> &&
                  std::is_trivially_copyable_v<typename Sequence::value_type> &&
                  std::is_move_assignable_v<typename Sequence::value_type> &&
                  std::is_assignable_v<typename Sequence::value_type&,
                                       SequenceSourceReference<Source>> &&
                  requires {
                      typename Sequence::allocator_type;
                      requires std::same_as<typename Sequence::allocator_type,
                                            std::allocator<typename Sequence::value_type>>;
                  }) {
        if constexpr (std::is_rvalue_reference_v<Source&&>)
            sequence.insert(sequence.end(), std::make_move_iterator(std::ranges::begin(source)),
                            std::make_move_iterator(std::ranges::end(source)));
        else
            sequence.insert(sequence.end(), std::ranges::begin(source), std::ranges::end(source));
        return;
    }
    for (auto&& element : source) {
        auto add = [&]() -> decltype(auto) {
            if constexpr (std::is_rvalue_reference_v<Source&&>)
                return sequence.emplace_back(std::move(element));
            else
                return sequence.emplace_back(std::forward<decltype(element)>(element));
        };
        if constexpr (std::is_void_v<Result>) {
            add();
        } else {
            auto added = add();
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    if constexpr (!std::is_void_v<Result>)
        return {};
}

template <typename Sequence>
void check_insert_position(Sequence const& sequence, std::size_t position) {
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed(position <= sequence.size());
}

template <typename Sequence>
auto insert_at(Sequence& sequence, std::size_t position, typename Sequence::value_type&& value) ->
    typename Sequence::AppendResult {
    check_insert_position(sequence, position);
    if constexpr (std::is_void_v<typename Sequence::AppendResult>) {
        sequence.insert(sequence.begin() + position, std::move(value));
    } else {
        auto inserted = sequence.insert(sequence.begin() + position, std::move(value));
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return {};
    }
}

template <sequence_append_target Sequence, typename Source>
requires std::ranges::random_access_range<Sequence> &&
         sequence_source<Source const&, typename Sequence::value_type> &&
         std::ranges::common_range<Source const> &&
         requires(Sequence& sequence, Source const& source, std::size_t position) {
             sequence.insert(sequence.begin() + position, std::ranges::begin(source),
                             std::ranges::end(source));
         }
auto insert_range_at(Sequence& sequence, std::size_t position, Source const& source) ->
    typename Sequence::AppendResult {
    using Result = typename Sequence::AppendResult;
    check_insert_position(sequence, position);
    if (aliases(sequence, source)) {
        std::vector<typename Sequence::value_type> snapshot(std::ranges::begin(source),
                                                            std::ranges::end(source));
        return insert_range_at(sequence, position, snapshot);
    }
    if constexpr (std::is_void_v<Result>) {
        sequence.insert(sequence.begin() + position, std::ranges::begin(source),
                        std::ranges::end(source));
    } else {
        auto inserted = sequence.insert(sequence.begin() + position, std::ranges::begin(source),
                                        std::ranges::end(source));
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return {};
    }
}

template <std::ranges::forward_range Range>
requires sequence_equal<std::ranges::range_reference_t<Range>,
                        std::ranges::range_value_t<Range> const&> &&
         requires(Range& range, std::ranges::iterator_t<Range> position) { range.erase(position); }
std::size_t remove(Range& list, std::ranges::range_value_t<Range> const& e) {
    // Erase immediately: e may alias an element, and subsequent comparisons can
    // observe each erase's moves and destructions.
    std::size_t removed = 0;
    auto i = list.begin();
    while (i != list.end()) {
        if (*i == e) {
            ++removed;
            i = list.erase(i);
        } else {
            ++i;
        }
    }
    return removed;
}

template <std::ranges::forward_range Range, typename Filter>
requires sequence_predicate<Filter&, std::ranges::range_reference_t<Range>> &&
         requires(Range& range, std::ranges::iterator_t<Range> first,
                  std::ranges::iterator_t<Range> last,
                  std::ranges::range_reference_t<Range> destination,
                  std::ranges::range_rvalue_reference_t<Range> source) {
             destination = std::forward<std::ranges::range_rvalue_reference_t<Range>>(source);
             range.erase(first, last);
         }
auto filter(Range& list, Filter&& filter) {
    using reference = std::ranges::range_reference_t<Range>;
    using Invocation = std::remove_cvref_t<std::invoke_result_t<Filter&, reference>>;
    using Status = std::conditional_t<AlgorithmResultInfo<Invocation>::IS_FALLIBLE,
                                      std::expected<void, StarException>, void>;
    if constexpr (AlgorithmResultInfo<Invocation>::IS_FALLIBLE) {
        auto destination = list.begin();
        for (auto source = list.begin(); source != list.end(); ++source) {
            auto accepted = std::invoke(filter, *source);
            if (!accepted)
                return Status(std::unexpected(std::move(accepted.error())));
            if (static_cast<bool>(*accepted)) {
                if (destination != source)
                    *destination = std::move(*source);
                ++destination;
            }
        }
        list.erase(destination, list.end());
        return Status();
    } else {
        auto tail = std::remove_if(list.begin(), list.end(), [&](auto&& value) {
            return !static_cast<bool>(std::invoke(filter, std::forward<decltype(value)>(value)));
        });
        list.erase(tail, list.end());
    }
}

template <typename Sequence, typename Filter>
auto filtered(Sequence const& source, Filter&& predicate) {
    Sequence copy(source);
    if constexpr (std::is_void_v<decltype(copy.filter(std::forward<Filter>(predicate)))>) {
        copy.filter(std::forward<Filter>(predicate));
        return copy;
    } else {
        using Result = std::expected<Sequence, StarException>;
        auto status = copy.filter(std::forward<Filter>(predicate));
        if (!status)
            return Result(std::unexpected(std::move(status.error())));
        return Result(std::move(copy));
    }
}

template <typename Sequence, typename... Comparator>
Sequence sorted(Sequence const& source, Comparator&&... comparator) {
    Sequence copy(source);
    copy.sort(std::forward<Comparator>(comparator)...);
    return copy;
}

template <std::ranges::forward_range Range, typename Function>
requires sequence_callable<Function&, std::ranges::range_reference_t<Range>>
auto exec(Range& list, Function&& function) {
    using reference = std::ranges::range_reference_t<Range>;
    using Invocation = std::remove_cvref_t<std::invoke_result_t<Function&, reference>>;
    using Status = std::conditional_t<AlgorithmResultInfo<Invocation>::IS_FALLIBLE,
                                      std::expected<void, StarException>, void>;
    if constexpr (AlgorithmResultInfo<Invocation>::IS_FALLIBLE) {
        for (auto&& e : list) {
            auto result = std::invoke(function, std::forward<decltype(e)>(e));
            if (!result)
                return Status(std::unexpected(std::move(result.error())));
        }
        return Status();
    } else {
        for (auto&& value : list)
            std::invoke(function, std::forward<decltype(value)>(value));
    }
}

template <std::ranges::forward_range Range, typename Function>
requires sequence_transform<Function&, std::ranges::range_reference_t<Range>>
auto transform(Range& list, Function&& function) {
    using reference = std::ranges::range_reference_t<Range>;
    using Invocation = std::remove_cvref_t<std::invoke_result_t<Function&, reference>>;
    using Status = std::conditional_t<AlgorithmResultInfo<Invocation>::IS_FALLIBLE,
                                      std::expected<void, StarException>, void>;
    if constexpr (AlgorithmResultInfo<Invocation>::IS_FALLIBLE) {
        for (auto&& e : list) {
            auto result = std::invoke(function, std::forward<decltype(e)>(e));
            if (!result)
                return Status(std::unexpected(std::move(result.error())));
            e = std::move(*result);
        }
        return Status();
    } else {
        for (auto&& value : list)
            value = std::invoke(function, std::forward<decltype(value)>(value));
    }
}

template <std::ranges::forward_range Range, typename Function>
requires sequence_predicate<Function const&, std::ranges::range_reference_t<Range>>
auto any(Range& list, Function&& function) {
    using const_reference = std::ranges::range_reference_t<Range>;
    using Invocation = std::remove_cvref_t<std::invoke_result_t<Function const&, const_reference>>;
    using Result = std::conditional_t<AlgorithmResultInfo<Invocation>::IS_FALLIBLE,
                                      std::expected<bool, StarException>, bool>;
    if constexpr (AlgorithmResultInfo<Invocation>::IS_FALLIBLE) {
        for (auto const& e : list) {
            decltype(auto) accepted = std::invoke(std::as_const(function), e);
            if (!accepted)
                return Result(std::unexpected(std::move(accepted.error())));
            if (static_cast<bool>(*accepted))
                return Result(true);
        }
        return Result(false);
    } else {
        return std::ranges::any_of(list, [&](auto const& value) {
            return static_cast<bool>(std::invoke(std::as_const(function), value));
        });
    }
}

template <std::ranges::forward_range Range, typename Function>
requires sequence_predicate<Function const&, std::ranges::range_reference_t<Range>>
auto all(Range& list, Function&& function) {
    using const_reference = std::ranges::range_reference_t<Range>;
    using Invocation = std::remove_cvref_t<std::invoke_result_t<Function const&, const_reference>>;
    using Result = std::conditional_t<AlgorithmResultInfo<Invocation>::IS_FALLIBLE,
                                      std::expected<bool, StarException>, bool>;
    if constexpr (AlgorithmResultInfo<Invocation>::IS_FALLIBLE) {
        for (auto const& e : list) {
            decltype(auto) accepted = std::invoke(std::as_const(function), e);
            if (!accepted)
                return Result(std::unexpected(std::move(accepted.error())));
            if (!static_cast<bool>(*accepted))
                return Result(false);
        }
        return Result(true);
    } else {
        return std::ranges::all_of(list, [&](auto const& value) {
            return static_cast<bool>(std::invoke(std::as_const(function), value));
        });
    }
}
}  // namespace sequence_algorithms

template <typename List>
requires sequence_container<List const>
class ListHasher {
public:
    std::size_t operator()(List const& l) const
    requires hash_invocable<ValueHash<typename List::value_type> const&,
                            std::ranges::range_reference_t<List const>>;
private:
    ValueHash<typename List::value_type> elementHasher_;
};

template <typename Element, typename Allocator = std::allocator<Element>>
class List {
    using Storage = std::vector<Element, Allocator>;
public:
    using SequenceContainerTag = void;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using reverse_iterator = typename Storage::reverse_iterator;
    using const_reverse_iterator = typename Storage::const_reverse_iterator;
    using size_type = typename Storage::size_type;
    using difference_type = typename Storage::difference_type;
    using pointer = typename Storage::pointer;
    using const_pointer = typename Storage::const_pointer;
    using allocator_type = typename Storage::allocator_type;
    using AppendResult = void;

    constexpr List() noexcept(std::is_nothrow_default_constructible_v<Storage>) = default;
    constexpr List(Storage const& storage) : storage_(storage) {}
    constexpr List(Storage&& storage) noexcept(std::is_nothrow_move_constructible_v<Storage>)
        : storage_(std::move(storage)) {}
    explicit List(std::size_t length, value_type const& value = value_type())
        : storage_(length, value) {}
    explicit List(std::span<value_type const> values) : storage_(values.begin(), values.end()) {}
    template <std::input_iterator Iterator>
    requires std::sentinel_for<Iterator, Iterator> &&
             std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    List(Iterator first, Iterator last) : storage_(std::move(first), std::move(last)) {}
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires(!std::same_as<Iterator, Sentinel>) &&
            std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    List(Iterator first, Sentinel last) {
        if constexpr (std::sized_sentinel_for<Sentinel, Iterator>)
            reserve(static_cast<std::size_t>(last - first));
        for (; first != last; ++first)
            emplace_back(*first);
    }
    template <typename Range>
    requires sequence_source<Range, value_type>
    explicit List(std::from_range_t, Range&& range) {
        append_range(std::forward<Range>(range));
    }
    List(std::initializer_list<value_type> values) : storage_(values) {}

    constexpr iterator begin() noexcept(noexcept(storage_.begin())) {
        return storage_.begin();
    }
    constexpr const_iterator begin() const noexcept(noexcept(storage_.begin())) {
        return storage_.begin();
    }
    constexpr const_iterator cbegin() const noexcept(noexcept(storage_.begin())) {
        return storage_.begin();
    }
    constexpr iterator end() noexcept(noexcept(storage_.end())) {
        return storage_.end();
    }
    constexpr const_iterator end() const noexcept(noexcept(storage_.end())) {
        return storage_.end();
    }
    constexpr const_iterator cend() const noexcept(noexcept(storage_.end())) {
        return storage_.end();
    }
    constexpr reverse_iterator rbegin() noexcept(noexcept(storage_.rbegin())) {
        return storage_.rbegin();
    }
    constexpr const_reverse_iterator rbegin() const noexcept(noexcept(storage_.rbegin())) {
        return storage_.rbegin();
    }
    constexpr const_reverse_iterator crbegin() const noexcept(noexcept(storage_.rbegin())) {
        return storage_.rbegin();
    }
    constexpr reverse_iterator rend() noexcept(noexcept(storage_.rend())) {
        return storage_.rend();
    }
    constexpr const_reverse_iterator rend() const noexcept(noexcept(storage_.rend())) {
        return storage_.rend();
    }
    constexpr const_reverse_iterator crend() const noexcept(noexcept(storage_.rend())) {
        return storage_.rend();
    }
    constexpr size_type size() const noexcept(noexcept(storage_.size())) {
        return storage_.size();
    }
    constexpr bool empty() const noexcept(noexcept(storage_.empty())) {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    constexpr reference front() noexcept(noexcept(*begin())) {
        return *begin();
    }
    constexpr const_reference front() const noexcept(noexcept(*begin())) {
        return *begin();
    }
    constexpr reference back() noexcept(noexcept(*std::prev(end()))) {
        return *std::prev(end());
    }
    constexpr const_reference back() const noexcept(noexcept(*std::prev(end()))) {
        return *std::prev(end());
    }
    void push_back(value_type const& value)
    requires std::is_constructible_v<value_type, value_type const&>
    {
        storage_.push_back(value);
    }
    void push_back(value_type&& value)
    requires std::is_constructible_v<value_type, value_type&&>
    {
        storage_.push_back(std::move(value));
    }
    void pop_back() noexcept(noexcept(storage_.pop_back())) {
        storage_.pop_back();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto) emplace_back(Args&&... args) noexcept(
        noexcept(storage_.emplace_back(std::forward<Args>(args)...))) {
        return storage_.emplace_back(std::forward<Args>(args)...);
    }
    decltype(auto) resize(std::size_t size)
    requires std::is_default_constructible_v<value_type>
    {
        return storage_.resize(size);
    }
    decltype(auto) resize(std::size_t size, value_type const& value)
    requires std::is_constructible_v<value_type, value_type const&>
    {
        return storage_.resize(size, value);
    }
    decltype(auto) insert(const_iterator pos, value_type const& value) {
        return storage_.insert(pos, value);
    }
    decltype(auto) insert(const_iterator pos, value_type&& value) {
        return storage_.insert(pos, std::move(value));
    }
    decltype(auto) insert(const_iterator pos, std::initializer_list<value_type> values) {
        return storage_.insert(pos, values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) insert(const_iterator pos, Iterator first, Iterator last) {
        return storage_.insert(pos, first, last);
    }
    decltype(auto) insert(const_iterator pos, std::size_t count, value_type const& value)
    requires std::is_constructible_v<value_type, value_type const&>
    {
        return storage_.insert(pos, count, value);
    }
    decltype(auto) erase(const_iterator pos) noexcept(noexcept(storage_.erase(pos))) {
        return storage_.erase(pos);
    }
    decltype(auto) erase(const_iterator first,
                         const_iterator last) noexcept(noexcept(storage_.erase(first, last))) {
        return storage_.erase(first, last);
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto)
    emplace(const_iterator pos,
            Args&&... args) noexcept(noexcept(storage_.emplace(pos, std::forward<Args>(args)...))) {
        return storage_.emplace(pos, std::forward<Args>(args)...);
    }
    decltype(auto) assign(std::initializer_list<value_type> values)
    requires std::is_constructible_v<value_type, value_type const&>
    {
        return storage_.assign(values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) assign(Iterator first, Iterator last) {
        return storage_.assign(first, last);
    }
    decltype(auto) assign(std::size_t count, value_type const& value)
    requires std::is_constructible_v<value_type, value_type const&>
    {
        return storage_.assign(count, value);
    }
    constexpr void reserve(size_type capacity) {
        storage_.reserve(capacity);
    }
    void shrink_to_fit() {
        storage_.shrink_to_fit();
    }
    constexpr size_type capacity() const noexcept(noexcept(storage_.capacity())) {
        return storage_.capacity();
    }
    constexpr size_type max_size() const noexcept(noexcept(storage_.max_size())) {
        return storage_.max_size();
    }
    constexpr allocator_type get_allocator() const noexcept(noexcept(storage_.get_allocator())) {
        return storage_.get_allocator();
    }
    constexpr value_type* data() noexcept
    requires requires(Storage& storage) { storage.data(); }
    {
        return storage_.data();
    }
    constexpr value_type const* data() const noexcept
    requires requires(Storage const& storage) { storage.data(); }
    {
        return storage_.data();
    }
    void swap(List& other) noexcept(noexcept(storage_.swap(other.storage_))) {
        storage_.swap(other.storage_);
    }
    bool operator==(List const& other) const {
        return storage_ == other.storage_;
    }
    bool operator<(List const& other) const {
        return storage_ < other.storage_;
    }
    bool operator>(List const& other) const {
        return other < *this;
    }
    bool operator<=(List const& other) const {
        return !(other < *this);
    }
    bool operator>=(List const& other) const {
        return !(*this < other);
    }

    template <typename Container>
    requires sequence_source<Container const&, Element>
    static List from(Container const& c);

    [[nodiscard]] List slice(std::optional<int> start = std::nullopt,
                             std::optional<int> stop = std::nullopt, int step = 1) const
    requires slice_result<List, List>;

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    List sorted(Comparator&& comparator) const
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this, std::forward<Comparator>(comparator));
    }
    List sorted() const
    requires sequence_less<reference, reference> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this);
    }

    template <typename Function>
    requires sequence_mapping<Function&, reference>
    [[nodiscard]] auto transformed(Function&& function) {
        using Output = List<SequenceMappedValue<Function&, reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_mapping<Function&, const_reference>
    [[nodiscard]] auto transformed(Function&& function) const {
        using Output = List<SequenceMappedValue<Function&, const_reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Container>
    requires sequence_source<Container, value_type>
    auto append_range(Container&& list) -> AppendResult {
        return sequence_algorithms::append_range(*this, std::forward<Container>(list));
    }

    auto first() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto first() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto last() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto last() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto front_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::front_value(storage_);
    }

    auto back_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::back_value(storage_);
    }

    std::expected<void, StarException> pop_back_checked() {
        return sequence_algorithms::pop_back_checked(storage_);
    }

    auto take_back() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_back(storage_);
    }

    auto try_take_back() -> std::optional<value_type> {
        return sequence_algorithms::try_take_back(storage_);
    }

    void truncate_back(std::size_t maximumSize) {
        sequence_algorithms::truncate_back(storage_, maximumSize);
    }

    bool contains(value_type const& e) const
    requires sequence_equal<const_reference, value_type const&>
    {
        return std::find_if(begin(), end(),
                            [&](auto&& value) { return static_cast<bool>(value == e); }) != end();
    }

    std::size_t remove(value_type const& e)
    requires sequence_equal<reference, value_type const&>
    {
        return sequence_algorithms::remove(*this, e);
    }

    template <typename Filter>
    requires sequence_predicate<Filter&, reference> &&
             requires(reference slot, value_type&& value) { slot = std::move(value); }
    auto filter(Filter&& filter) {
        return sequence_algorithms::filter(*this, std::forward<Filter>(filter));
    }

    template <typename Self, typename Filter>
    requires std::is_copy_constructible_v<Self> &&
             std::is_constructible_v<typename Self::value_type, typename Self::const_reference> &&
             sequence_predicate<Filter&, typename Self::reference> &&
             requires(typename Self::reference slot, typename Self::value_type&& value) {
                 slot = std::move(value);
             }
    auto filtered(this Self const& self, Filter&& filter) {
        return sequence_algorithms::filtered(self, std::forward<Filter>(filter));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, const_reference, const_reference>
    auto insert_sorted(value_type e, Comparator&& comparator) -> AppendResult {
        auto i = sequence_algorithms::sorted_insert_position(storage_, e, comparator);
        storage_.insert(i, std::move(e));
    }

    auto insert_sorted(value_type e) -> AppendResult
    requires sequence_less<const_reference, const_reference>
    {
        return insert_sorted(std::move(e), [](auto const& left, auto const& right) {
            return static_cast<bool>(left < right);
        });
    }

    template <typename Function>
    requires sequence_callable<Function&, reference>
    auto exec(Function&& function) {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_callable<Function&, const_reference>
    auto exec(Function&& function) const {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_transform<Function&, reference>
    auto transform(Function&& function) {
        return sequence_algorithms::transform(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto any(Function&& function) const {
        return sequence_algorithms::any(*this, std::forward<Function>(function));
    }

    auto any() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return any([](auto const& value) -> auto const& { return value; });
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto all(Function&& function) const {
        return sequence_algorithms::all(*this, std::forward<Function>(function));
    }

    auto all() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return all([](auto const& value) -> auto const& { return value; });
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    void sort(Comparator&& comparator) {
        std::sort(storage_.begin(), storage_.end(), [&](auto&& left, auto&& right) {
            return static_cast<bool>(std::invoke(comparator, left, right));
        });
    }

    void sort()
    requires sequence_less<reference, reference>
    {
        sort([](auto const& left, auto const& right) { return static_cast<bool>(left < right); });
    }

    void reverse() {
        std::reverse(storage_.begin(), storage_.end());
    }

    std::size_t index_of(value_type const& e, std::size_t from = 0) const
    requires sequence_equal<const_reference, value_type const&>
    {
        return sequence_algorithms::index_of(*this, e, from);
    }

    std::size_t last_index_of(value_type const& e, std::size_t til = npos) const
    requires sequence_equal<const_reference, value_type const&>
    {
        return sequence_algorithms::last_index_of(*this, e, til);
    }

    auto at(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto at(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto operator[](std::size_t n) const -> const_reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto operator[](std::size_t n) -> reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto get(std::size_t n, value_type def = value_type()) const -> value_type {
        if (n >= storage_.size())
            return def;
        return operator[](n);
    }

    auto take_at(std::size_t i) -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_at(storage_, i);
    }

    auto wrap(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    auto wrap(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    void at(std::size_t) && = delete;
    void at(std::size_t) const&& = delete;
    void wrap(std::size_t) && = delete;
    void wrap(std::size_t) const&& = delete;

    auto wrap(std::size_t n, value_type def) const -> value_type {
        if (storage_.empty())
            return def;
        else
            return operator[](n % storage_.size());
    }

    void erase_at(std::size_t i) {
        sequence_algorithms::erase_at(storage_, i);
    }

    void erase_at(std::size_t b, std::size_t e) {
        sequence_algorithms::erase_at(storage_, b, e);
    }

    auto insert_at(std::size_t pos, value_type e) -> AppendResult {
        return sequence_algorithms::insert_at(*this, pos, std::move(e));
    }

    template <typename Container>
    requires sequence_source<Container const&, value_type> &&
             std::ranges::common_range<Container const>
    auto insert_range_at(std::size_t pos, Container const& list) -> AppendResult {
        return sequence_algorithms::insert_range_at(*this, pos, list);
    }

    [[nodiscard]] auto set(std::size_t pos, value_type e) -> std::expected<void, StarException>
    requires std::is_default_constructible_v<value_type> &&
             requires(reference slot, value_type value) { slot = std::move(value); }
    {
        return sequence_algorithms::set(*this, pos, std::move(e));
    }

    void swap(std::size_t i, std::size_t j) {
        std::iter_swap(begin() + i, begin() + j);
    }

    std::expected<void, StarException> move(std::size_t from, std::size_t to) {
        return sequence_algorithms::move_at(storage_, from, to);
    }

    void first() && = delete;
    void first() const&& = delete;
    void last() && = delete;
    void last() const&& = delete;
private:
    Storage storage_;
};

template <typename Element, std::size_t fixedCapacity>
class StaticList {
    using Storage = StaticVector<Element, fixedCapacity>;
public:
    using SequenceContainerTag = void;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using reverse_iterator = typename Storage::reverse_iterator;
    using const_reverse_iterator = typename Storage::const_reverse_iterator;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using AppendResult = decltype(std::declval<Storage&>().push_back(std::declval<value_type>()));

    StaticList() = default;
    StaticList(Storage const& storage) : storage_(storage) {}
    StaticList(Storage&& storage) : storage_(std::move(storage)) {}

    iterator begin() {
        return storage_.begin();
    }
    const_iterator begin() const {
        return storage_.begin();
    }
    const_iterator cbegin() const {
        return storage_.begin();
    }
    iterator end() {
        return storage_.end();
    }
    const_iterator end() const {
        return storage_.end();
    }
    const_iterator cend() const {
        return storage_.end();
    }
    reverse_iterator rbegin() {
        return storage_.rbegin();
    }
    const_reverse_iterator rbegin() const {
        return storage_.rbegin();
    }
    const_reverse_iterator crbegin() const {
        return storage_.rbegin();
    }
    reverse_iterator rend() {
        return storage_.rend();
    }
    const_reverse_iterator rend() const {
        return storage_.rend();
    }
    const_reverse_iterator crend() const {
        return storage_.rend();
    }
    std::size_t size() const {
        return storage_.size();
    }
    bool empty() const {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    reference front() {
        return *begin();
    }
    const_reference front() const {
        return *begin();
    }
    reference back() {
        return *std::prev(end());
    }
    const_reference back() const {
        return *std::prev(end());
    }
    [[nodiscard]] AppendResult push_back(const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        auto added = emplace_back(value);
        if (!added)
            return std::unexpected(std::move(added.error()));
        return {};
    }
    [[nodiscard]] AppendResult push_back(value_type&& value)
    requires std::is_constructible_v<value_type, value_type&&>
    {
        auto added = emplace_back(std::move(value));
        if (!added)
            return std::unexpected(std::move(added.error()));
        return {};
    }
    decltype(auto) pop_back() {
        return storage_.pop_back();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    [[nodiscard]] auto emplace_back(Args&&... args)
        -> std::expected<std::reference_wrapper<value_type>, StarException> {
        auto added = storage_.emplace_back(std::forward<Args>(args)...);
        if (!added)
            return std::unexpected(std::move(added.error()));
        return std::reference_wrapper<value_type>(back());
    }
    decltype(auto) resize(std::size_t size)
    requires std::is_default_constructible_v<value_type> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size);
    }
    decltype(auto) resize(std::size_t size, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size, value);
    }
    decltype(auto) insert(iterator pos, const_reference value) {
        return storage_.insert(pos, value);
    }
    decltype(auto) insert(iterator pos, value_type&& value) {
        return storage_.insert(pos, std::move(value));
    }
    decltype(auto) insert(iterator pos, std::initializer_list<value_type> values) {
        return storage_.insert(pos, values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) insert(iterator pos, Iterator first, Iterator last) {
        return storage_.insert(pos, first, last);
    }
    decltype(auto) insert(iterator pos, std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference> &&
             requires(Storage& storage) { storage.insert(pos, count, value); }
    {
        return storage_.insert(pos, count, value);
    }
    decltype(auto) erase(iterator pos) noexcept(noexcept(storage_.erase(pos))) {
        return storage_.erase(pos);
    }
    decltype(auto) erase(iterator first,
                         iterator last) noexcept(noexcept(storage_.erase(first, last))) {
        return storage_.erase(first, last);
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto)
    emplace(iterator pos,
            Args&&... args) noexcept(noexcept(storage_.emplace(pos, std::forward<Args>(args)...))) {
        return storage_.emplace(pos, std::forward<Args>(args)...);
    }
    decltype(auto) assign(std::initializer_list<value_type> values)
    requires std::is_constructible_v<value_type, const_reference> &&
             requires(Storage& storage) { storage.assign(values); }
    {
        return storage_.assign(values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>> &&
             requires(Storage& storage, Iterator first, Iterator last) {
                 storage.assign(first, last);
             }
    decltype(auto) assign(Iterator first, Iterator last) {
        return storage_.assign(first, last);
    }
    decltype(auto) assign(std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference> &&
             requires(Storage& storage) { storage.assign(count, value); }
    {
        return storage_.assign(count, value);
    }
    void reserve(std::size_t capacity)
    requires requires(Storage& storage) { storage.reserve(capacity); }
    {
        storage_.reserve(capacity);
    }
    void shrink_to_fit()
    requires requires(Storage& storage) { storage.shrink_to_fit(); }
    {
        storage_.shrink_to_fit();
    }
    static constexpr std::size_t capacity() noexcept {
        return fixedCapacity;
    }
    static constexpr std::size_t max_size() noexcept {
        return fixedCapacity;
    }
    auto get_allocator() const
    requires requires(Storage const& storage) { storage.get_allocator(); }
    {
        return storage_.get_allocator();
    }
    value_type* data() noexcept(noexcept(storage_.data())) {
        return storage_.data();
    }
    value_type const* data() const noexcept(noexcept(storage_.data())) {
        return storage_.data();
    }
    void swap(StaticList& other) noexcept(std::is_nothrow_swappable_v<Storage>) {
        std::swap(storage_, other.storage_);
    }
    bool operator==(StaticList const& other) const {
        return storage_ == other.storage_;
    }
    bool operator<(StaticList const& other) const {
        return storage_ < other.storage_;
    }
    bool operator>(StaticList const& other) const {
        return other < *this;
    }
    bool operator<=(StaticList const& other) const {
        return !(other < *this);
    }
    bool operator>=(StaticList const& other) const {
        return !(*this < other);
    }

    template <typename Container>
    requires sequence_source<Container const&, Element>
    [[nodiscard]]
    static std::expected<StaticList, StarException> from(Container const& c);
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires std::is_constructible_v<Element, std::iter_reference_t<Iterator>>
    [[nodiscard]]
    static std::expected<StaticList, StarException> create(Iterator first, Sentinel last);
    template <typename Range>
    requires sequence_source<Range, value_type>
    [[nodiscard]] static std::expected<StaticList, StarException> create(std::from_range_t,
                                                                         Range&& range) {
        if constexpr (std::ranges::sized_range<Range>) {
            if (std::ranges::size(range) > fixedCapacity)
                return std::unexpected(
                    StaticVectorSizeException("StaticList::create exceeds capacity"));
        } else if constexpr (std::ranges::forward_range<Range>) {
            if (static_cast<std::size_t>(std::ranges::distance(range)) > fixedCapacity)
                return std::unexpected(
                    StaticVectorSizeException("StaticList::create exceeds capacity"));
        }
        StaticList result;
        auto appended = result.append_range(std::forward<Range>(range));
        if (!appended)
            return std::unexpected(std::move(appended.error()));
        return result;
    }
    [[nodiscard]]
    static std::expected<StaticList, StarException> create(std::initializer_list<Element> list);
    [[nodiscard]]
    static std::expected<StaticList, StarException> create(std::size_t size,
                                                           Element const& value = Element());

    [[nodiscard]]
    std::expected<StaticList, StarException> slice(std::optional<int> start = std::nullopt,
                                                   std::optional<int> stop = std::nullopt,
                                                   int step = 1) const
    requires slice_result<StaticList, StaticList>;

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    StaticList sorted(Comparator&& comparator) const
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this, std::forward<Comparator>(comparator));
    }
    StaticList sorted() const
    requires sequence_less<reference, reference> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this);
    }

    template <typename Function>
    requires sequence_mapping<Function&, reference>
    [[nodiscard]] auto transformed(Function&& function) {
        using Output = StaticList<SequenceMappedValue<Function&, reference>, fixedCapacity>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_mapping<Function&, const_reference>
    [[nodiscard]] auto transformed(Function&& function) const {
        using Output = StaticList<SequenceMappedValue<Function&, const_reference>, fixedCapacity>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Container>
    requires sequence_source<Container, value_type>
    auto append_range(Container&& list) -> AppendResult {
        return sequence_algorithms::append_range(*this, std::forward<Container>(list));
    }

    auto first() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto first() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto last() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto last() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto front_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::front_value(storage_);
    }

    auto back_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::back_value(storage_);
    }

    std::expected<void, StarException> pop_back_checked() {
        return sequence_algorithms::pop_back_checked(storage_);
    }

    auto take_back() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_back(storage_);
    }

    auto try_take_back() -> std::optional<value_type> {
        return sequence_algorithms::try_take_back(storage_);
    }

    void truncate_back(std::size_t maximumSize) {
        sequence_algorithms::truncate_back(storage_, maximumSize);
    }

    bool contains(const_reference e) const
    requires sequence_equal<const_reference, const_reference>
    {
        return std::find_if(begin(), end(),
                            [&](auto&& value) { return static_cast<bool>(value == e); }) != end();
    }

    std::size_t remove(const_reference e)
    requires sequence_equal<reference, const_reference>
    {
        return sequence_algorithms::remove(*this, e);
    }

    template <typename Filter>
    requires sequence_predicate<Filter&, reference> &&
             requires(reference slot, value_type&& value) { slot = std::move(value); }
    auto filter(Filter&& filter) {
        return sequence_algorithms::filter(*this, std::forward<Filter>(filter));
    }

    template <typename Self, typename Filter>
    requires std::is_copy_constructible_v<Self> &&
             std::is_constructible_v<typename Self::value_type, typename Self::const_reference> &&
             sequence_predicate<Filter&, typename Self::reference> &&
             requires(typename Self::reference slot, typename Self::value_type&& value) {
                 slot = std::move(value);
             }
    auto filtered(this Self const& self, Filter&& filter) {
        return sequence_algorithms::filtered(self, std::forward<Filter>(filter));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, const_reference, const_reference>
    auto insert_sorted(value_type e, Comparator&& comparator) -> AppendResult {
        auto i = sequence_algorithms::sorted_insert_position(storage_, e, comparator);
        auto added = storage_.insert(i, std::move(e));
        if (!added)
            return std::unexpected(std::move(added.error()));
        return {};
    }

    auto insert_sorted(value_type e) -> AppendResult
    requires sequence_less<const_reference, const_reference>
    {
        return insert_sorted(std::move(e), [](auto const& left, auto const& right) {
            return static_cast<bool>(left < right);
        });
    }

    template <typename Function>
    requires sequence_callable<Function&, reference>
    auto exec(Function&& function) {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_callable<Function&, const_reference>
    auto exec(Function&& function) const {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_transform<Function&, reference>
    auto transform(Function&& function) {
        return sequence_algorithms::transform(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto any(Function&& function) const {
        return sequence_algorithms::any(*this, std::forward<Function>(function));
    }

    auto any() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return any([](auto const& value) -> auto const& { return value; });
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto all(Function&& function) const {
        return sequence_algorithms::all(*this, std::forward<Function>(function));
    }

    auto all() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return all([](auto const& value) -> auto const& { return value; });
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    void sort(Comparator&& comparator) {
        std::sort(storage_.begin(), storage_.end(), [&](auto&& left, auto&& right) {
            return static_cast<bool>(std::invoke(comparator, left, right));
        });
    }

    void sort()
    requires sequence_less<reference, reference>
    {
        sort([](auto const& left, auto const& right) { return static_cast<bool>(left < right); });
    }

    void reverse() {
        std::reverse(storage_.begin(), storage_.end());
    }

    std::size_t index_of(const_reference e, std::size_t from = 0) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::index_of(*this, e, from);
    }

    std::size_t last_index_of(const_reference e, std::size_t til = npos) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::last_index_of(*this, e, til);
    }

    auto at(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto at(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto operator[](std::size_t n) const -> const_reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto operator[](std::size_t n) -> reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto get(std::size_t n, value_type def = value_type()) const -> value_type {
        if (n >= storage_.size())
            return def;
        return operator[](n);
    }

    auto take_at(std::size_t i) -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_at(storage_, i);
    }

    auto wrap(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    auto wrap(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    void at(std::size_t) && = delete;
    void at(std::size_t) const&& = delete;
    void wrap(std::size_t) && = delete;
    void wrap(std::size_t) const&& = delete;

    auto wrap(std::size_t n, value_type def) const -> value_type {
        if (storage_.empty())
            return def;
        else
            return operator[](n % storage_.size());
    }

    void erase_at(std::size_t i) {
        sequence_algorithms::erase_at(storage_, i);
    }

    void erase_at(std::size_t b, std::size_t e) {
        sequence_algorithms::erase_at(storage_, b, e);
    }

    auto insert_at(std::size_t pos, value_type e) -> AppendResult {
        return sequence_algorithms::insert_at(*this, pos, std::move(e));
    }

    template <typename Container>
    requires sequence_source<Container const&, value_type> &&
             std::ranges::common_range<Container const>
    auto insert_range_at(std::size_t pos, Container const& list) -> AppendResult {
        return sequence_algorithms::insert_range_at(*this, pos, list);
    }

    [[nodiscard]] auto set(std::size_t pos, value_type e) -> std::expected<void, StarException>
    requires std::is_default_constructible_v<value_type> &&
             std::is_constructible_v<value_type, const_reference> &&
             requires(reference slot, value_type value) { slot = std::move(value); }
    {
        return sequence_algorithms::set(*this, pos, std::move(e));
    }

    void swap(std::size_t i, std::size_t j) {
        std::iter_swap(begin() + i, begin() + j);
    }

    std::expected<void, StarException> move(std::size_t from, std::size_t to) {
        return sequence_algorithms::move_at(storage_, from, to);
    }

    void first() && = delete;
    void first() const&& = delete;
    void last() && = delete;
    void last() const&& = delete;
private:
    Storage storage_;
};

template <typename Element, std::size_t inlineCapacity>
class SmallList {
    using Storage = SmallVector<Element, inlineCapacity>;
public:
    using SequenceContainerTag = void;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using reverse_iterator = typename Storage::reverse_iterator;
    using const_reverse_iterator = typename Storage::const_reverse_iterator;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using AppendResult = decltype(std::declval<Storage&>().push_back(std::declval<value_type>()));

    SmallList() = default;
    SmallList(Storage const& storage) : storage_(storage) {}
    SmallList(Storage&& storage) : storage_(std::move(storage)) {}
    explicit SmallList(std::size_t length, const_reference value = value_type())
        : storage_(length, value) {}
    explicit SmallList(std::span<value_type const> values)
        : storage_(values.begin(), values.end()) {}
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    SmallList(Iterator first, Sentinel last) {
        if constexpr (std::sized_sentinel_for<Sentinel, Iterator> &&
                      requires { reserve(std::size_t{}); })
            reserve(static_cast<std::size_t>(last - first));
        for (; first != last; ++first)
            emplace_back(*first);
    }
    template <typename Range>
    requires sequence_source<Range, value_type>
    explicit SmallList(std::from_range_t, Range&& range) {
        append_range(std::forward<Range>(range));
    }
    SmallList(std::initializer_list<value_type> values) : storage_(values) {}

    iterator begin() {
        return storage_.begin();
    }
    const_iterator begin() const {
        return storage_.begin();
    }
    const_iterator cbegin() const {
        return storage_.begin();
    }
    iterator end() {
        return storage_.end();
    }
    const_iterator end() const {
        return storage_.end();
    }
    const_iterator cend() const {
        return storage_.end();
    }
    reverse_iterator rbegin() {
        return storage_.rbegin();
    }
    const_reverse_iterator rbegin() const {
        return storage_.rbegin();
    }
    const_reverse_iterator crbegin() const {
        return storage_.rbegin();
    }
    reverse_iterator rend() {
        return storage_.rend();
    }
    const_reverse_iterator rend() const {
        return storage_.rend();
    }
    const_reverse_iterator crend() const {
        return storage_.rend();
    }
    std::size_t size() const {
        return storage_.size();
    }
    bool empty() const {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    reference front() {
        return *begin();
    }
    const_reference front() const {
        return *begin();
    }
    reference back() {
        return *std::prev(end());
    }
    const_reference back() const {
        return *std::prev(end());
    }
    [[nodiscard]] AppendResult push_back(const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.push_back(value);
    }
    [[nodiscard]] AppendResult push_back(value_type&& value)
    requires std::is_constructible_v<value_type, value_type&&>
    {
        return storage_.push_back(std::move(value));
    }
    decltype(auto) pop_back() {
        return storage_.pop_back();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    reference emplace_back(Args&&... args) noexcept(
        noexcept(storage_.emplace_back(std::forward<Args>(args)...))) {
        storage_.emplace_back(std::forward<Args>(args)...);
        return back();
    }
    decltype(auto) resize(std::size_t size)
    requires std::is_default_constructible_v<value_type> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size);
    }
    decltype(auto) resize(std::size_t size, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size, value);
    }
    decltype(auto) insert(iterator pos, const_reference value) {
        return storage_.insert(pos, value);
    }
    decltype(auto) insert(iterator pos, value_type&& value) {
        return storage_.insert(pos, std::move(value));
    }
    decltype(auto) insert(iterator pos, std::initializer_list<value_type> values) {
        return storage_.insert(pos, values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) insert(iterator pos, Iterator first, Iterator last) {
        return storage_.insert(pos, first, last);
    }
    decltype(auto) insert(iterator pos, std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference> &&
             requires(Storage& storage) { storage.insert(pos, count, value); }
    {
        return storage_.insert(pos, count, value);
    }
    decltype(auto) erase(iterator pos) noexcept(noexcept(storage_.erase(pos))) {
        return storage_.erase(pos);
    }
    decltype(auto) erase(iterator first,
                         iterator last) noexcept(noexcept(storage_.erase(first, last))) {
        return storage_.erase(first, last);
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto)
    emplace(iterator pos,
            Args&&... args) noexcept(noexcept(storage_.emplace(pos, std::forward<Args>(args)...))) {
        return storage_.emplace(pos, std::forward<Args>(args)...);
    }
    void reserve(std::size_t capacity)
    requires requires(Storage& storage) { storage.reserve(capacity); }
    {
        storage_.reserve(capacity);
    }
    void shrink_to_fit()
    requires requires(Storage& storage) { storage.shrink_to_fit(); }
    {
        storage_.shrink_to_fit();
    }

    static constexpr std::size_t max_size() noexcept {
        return std::numeric_limits<difference_type>::max() / sizeof(value_type);
    }
    auto get_allocator() const
    requires requires(Storage const& storage) { storage.get_allocator(); }
    {
        return storage_.get_allocator();
    }
    value_type* data() noexcept(noexcept(storage_.data())) {
        return storage_.data();
    }
    value_type const* data() const noexcept(noexcept(storage_.data())) {
        return storage_.data();
    }
    void swap(SmallList& other) noexcept(std::is_nothrow_swappable_v<Storage>) {
        std::swap(storage_, other.storage_);
    }
    bool operator==(SmallList const& other) const {
        return storage_ == other.storage_;
    }
    bool operator<(SmallList const& other) const {
        return storage_ < other.storage_;
    }
    bool operator>(SmallList const& other) const {
        return other < *this;
    }
    bool operator<=(SmallList const& other) const {
        return !(other < *this);
    }
    bool operator>=(SmallList const& other) const {
        return !(*this < other);
    }

    template <typename Container>
    requires sequence_source<Container const&, Element>
    static SmallList from(Container const& c);

    [[nodiscard]] SmallList slice(std::optional<int> start = std::nullopt,
                                  std::optional<int> stop = std::nullopt, int step = 1) const
    requires slice_result<SmallList, SmallList>;

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    SmallList sorted(Comparator&& comparator) const
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this, std::forward<Comparator>(comparator));
    }
    SmallList sorted() const
    requires sequence_less<reference, reference> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this);
    }

    template <typename Function>
    requires sequence_mapping<Function&, reference>
    [[nodiscard]] auto transformed(Function&& function) {
        using Output = SmallList<SequenceMappedValue<Function&, reference>, inlineCapacity>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_mapping<Function&, const_reference>
    [[nodiscard]] auto transformed(Function&& function) const {
        using Output = SmallList<SequenceMappedValue<Function&, const_reference>, inlineCapacity>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Container>
    requires sequence_source<Container, value_type>
    auto append_range(Container&& list) -> AppendResult {
        return sequence_algorithms::append_range(*this, std::forward<Container>(list));
    }

    auto first() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto first() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto last() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto last() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto front_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::front_value(storage_);
    }

    auto back_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::back_value(storage_);
    }

    std::expected<void, StarException> pop_back_checked() {
        return sequence_algorithms::pop_back_checked(storage_);
    }

    auto take_back() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_back(storage_);
    }

    auto try_take_back() -> std::optional<value_type> {
        return sequence_algorithms::try_take_back(storage_);
    }

    void truncate_back(std::size_t maximumSize) {
        sequence_algorithms::truncate_back(storage_, maximumSize);
    }

    bool contains(const_reference e) const
    requires sequence_equal<const_reference, const_reference>
    {
        return std::find_if(begin(), end(),
                            [&](auto&& value) { return static_cast<bool>(value == e); }) != end();
    }

    std::size_t remove(const_reference e)
    requires sequence_equal<reference, const_reference>
    {
        return sequence_algorithms::remove(*this, e);
    }

    template <typename Filter>
    requires sequence_predicate<Filter&, reference> &&
             requires(reference slot, value_type&& value) { slot = std::move(value); }
    auto filter(Filter&& filter) {
        return sequence_algorithms::filter(*this, std::forward<Filter>(filter));
    }

    template <typename Self, typename Filter>
    requires std::is_copy_constructible_v<Self> &&
             std::is_constructible_v<typename Self::value_type, typename Self::const_reference> &&
             sequence_predicate<Filter&, typename Self::reference> &&
             requires(typename Self::reference slot, typename Self::value_type&& value) {
                 slot = std::move(value);
             }
    auto filtered(this Self const& self, Filter&& filter) {
        return sequence_algorithms::filtered(self, std::forward<Filter>(filter));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, const_reference, const_reference>
    auto insert_sorted(value_type e, Comparator&& comparator) -> AppendResult {
        auto i = sequence_algorithms::sorted_insert_position(storage_, e, comparator);
        storage_.insert(i, std::move(e));
    }

    auto insert_sorted(value_type e) -> AppendResult
    requires sequence_less<const_reference, const_reference>
    {
        return insert_sorted(std::move(e), [](auto const& left, auto const& right) {
            return static_cast<bool>(left < right);
        });
    }

    template <typename Function>
    requires sequence_callable<Function&, reference>
    auto exec(Function&& function) {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_callable<Function&, const_reference>
    auto exec(Function&& function) const {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_transform<Function&, reference>
    auto transform(Function&& function) {
        return sequence_algorithms::transform(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto any(Function&& function) const {
        return sequence_algorithms::any(*this, std::forward<Function>(function));
    }

    auto any() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return any([](auto const& value) -> auto const& { return value; });
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto all(Function&& function) const {
        return sequence_algorithms::all(*this, std::forward<Function>(function));
    }

    auto all() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return all([](auto const& value) -> auto const& { return value; });
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    void sort(Comparator&& comparator) {
        std::sort(storage_.begin(), storage_.end(), [&](auto&& left, auto&& right) {
            return static_cast<bool>(std::invoke(comparator, left, right));
        });
    }

    void sort()
    requires sequence_less<reference, reference>
    {
        sort([](auto const& left, auto const& right) { return static_cast<bool>(left < right); });
    }

    void reverse() {
        std::reverse(storage_.begin(), storage_.end());
    }

    std::size_t index_of(const_reference e, std::size_t from = 0) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::index_of(*this, e, from);
    }

    std::size_t last_index_of(const_reference e, std::size_t til = npos) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::last_index_of(*this, e, til);
    }

    auto at(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto at(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto operator[](std::size_t n) const -> const_reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto operator[](std::size_t n) -> reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto get(std::size_t n, value_type def = value_type()) const -> value_type {
        if (n >= storage_.size())
            return def;
        return operator[](n);
    }

    auto take_at(std::size_t i) -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_at(storage_, i);
    }

    auto wrap(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    auto wrap(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    void at(std::size_t) && = delete;
    void at(std::size_t) const&& = delete;
    void wrap(std::size_t) && = delete;
    void wrap(std::size_t) const&& = delete;

    auto wrap(std::size_t n, value_type def) const -> value_type {
        if (storage_.empty())
            return def;
        else
            return operator[](n % storage_.size());
    }

    void erase_at(std::size_t i) {
        sequence_algorithms::erase_at(storage_, i);
    }

    void erase_at(std::size_t b, std::size_t e) {
        sequence_algorithms::erase_at(storage_, b, e);
    }

    auto insert_at(std::size_t pos, value_type e) -> AppendResult {
        return sequence_algorithms::insert_at(*this, pos, std::move(e));
    }

    template <typename Container>
    requires sequence_source<Container const&, value_type> &&
             std::ranges::common_range<Container const>
    auto insert_range_at(std::size_t pos, Container const& list) -> AppendResult {
        return sequence_algorithms::insert_range_at(*this, pos, list);
    }

    [[nodiscard]] auto set(std::size_t pos, value_type e) -> std::expected<void, StarException>
    requires std::is_default_constructible_v<value_type> &&
             std::is_constructible_v<value_type, const_reference> &&
             requires(reference slot, value_type value) { slot = std::move(value); }
    {
        return sequence_algorithms::set(*this, pos, std::move(e));
    }

    void swap(std::size_t i, std::size_t j) {
        std::iter_swap(begin() + i, begin() + j);
    }

    std::expected<void, StarException> move(std::size_t from, std::size_t to) {
        return sequence_algorithms::move_at(storage_, from, to);
    }

    void first() && = delete;
    void first() const&& = delete;
    void last() && = delete;
    void last() const&& = delete;
private:
    Storage storage_;
};

template <typename Element, typename Allocator = std::allocator<Element>>
class Deque {
    using Storage = std::deque<Element, Allocator>;
public:
    using SequenceContainerTag = void;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using reverse_iterator = typename Storage::reverse_iterator;
    using const_reverse_iterator = typename Storage::const_reverse_iterator;
    using size_type = typename Storage::size_type;
    using difference_type = typename Storage::difference_type;
    using pointer = typename Storage::pointer;
    using const_pointer = typename Storage::const_pointer;
    using allocator_type = typename Storage::allocator_type;
    using AppendResult = void;

    Deque() = default;
    Deque(Storage const& storage) : storage_(storage) {}
    Deque(Storage&& storage) : storage_(std::move(storage)) {}
    explicit Deque(std::size_t length, const_reference value = value_type())
        : storage_(length, value) {}
    explicit Deque(std::span<value_type const> values) : storage_(values.begin(), values.end()) {}
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    Deque(Iterator first, Sentinel last) {
        for (; first != last; ++first)
            emplace_back(*first);
    }
    template <typename Range>
    requires sequence_source<Range, value_type>
    explicit Deque(std::from_range_t, Range&& range) {
        append_range(std::forward<Range>(range));
    }
    Deque(std::initializer_list<value_type> values) : storage_(values) {}

    iterator begin() {
        return storage_.begin();
    }
    const_iterator begin() const {
        return storage_.begin();
    }
    const_iterator cbegin() const {
        return storage_.begin();
    }
    iterator end() {
        return storage_.end();
    }
    const_iterator end() const {
        return storage_.end();
    }
    const_iterator cend() const {
        return storage_.end();
    }
    reverse_iterator rbegin() {
        return storage_.rbegin();
    }
    const_reverse_iterator rbegin() const {
        return storage_.rbegin();
    }
    const_reverse_iterator crbegin() const {
        return storage_.rbegin();
    }
    reverse_iterator rend() {
        return storage_.rend();
    }
    const_reverse_iterator rend() const {
        return storage_.rend();
    }
    const_reverse_iterator crend() const {
        return storage_.rend();
    }
    size_type size() const noexcept(noexcept(storage_.size())) {
        return storage_.size();
    }
    bool empty() const {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    reference front() {
        return *begin();
    }
    const_reference front() const {
        return *begin();
    }
    reference back() {
        return *std::prev(end());
    }
    const_reference back() const {
        return *std::prev(end());
    }
    void push_back(const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        storage_.push_back(value);
    }
    void push_back(value_type&& value)
    requires std::is_constructible_v<value_type, value_type&&>
    {
        storage_.push_back(std::move(value));
    }
    void pop_back() noexcept(noexcept(storage_.pop_back())) {
        storage_.pop_back();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto) emplace_back(Args&&... args) noexcept(
        noexcept(storage_.emplace_back(std::forward<Args>(args)...))) {
        return storage_.emplace_back(std::forward<Args>(args)...);
    }
    decltype(auto) resize(std::size_t size)
    requires std::is_default_constructible_v<value_type>
    {
        return storage_.resize(size);
    }
    decltype(auto) resize(std::size_t size, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size, value);
    }
    decltype(auto) insert(const_iterator pos, const_reference value) {
        return storage_.insert(pos, value);
    }
    decltype(auto) insert(const_iterator pos, value_type&& value) {
        return storage_.insert(pos, std::move(value));
    }
    decltype(auto) insert(const_iterator pos, std::initializer_list<value_type> values) {
        return storage_.insert(pos, values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) insert(const_iterator pos, Iterator first, Iterator last) {
        return storage_.insert(pos, first, last);
    }
    decltype(auto) insert(const_iterator pos, std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.insert(pos, count, value);
    }
    decltype(auto) erase(const_iterator pos) noexcept(noexcept(storage_.erase(pos))) {
        return storage_.erase(pos);
    }
    decltype(auto) erase(const_iterator first,
                         const_iterator last) noexcept(noexcept(storage_.erase(first, last))) {
        return storage_.erase(first, last);
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto)
    emplace(const_iterator pos,
            Args&&... args) noexcept(noexcept(storage_.emplace(pos, std::forward<Args>(args)...))) {
        return storage_.emplace(pos, std::forward<Args>(args)...);
    }
    decltype(auto) assign(std::initializer_list<value_type> values)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.assign(values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) assign(Iterator first, Iterator last) {
        return storage_.assign(first, last);
    }
    decltype(auto) assign(std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.assign(count, value);
    }
    void shrink_to_fit() {
        storage_.shrink_to_fit();
    }
    size_type max_size() const noexcept(noexcept(storage_.max_size())) {
        return storage_.max_size();
    }
    allocator_type get_allocator() const noexcept(noexcept(storage_.get_allocator())) {
        return storage_.get_allocator();
    }
    void push_front(const_reference value) {
        storage_.push_front(value);
    }
    void push_front(value_type&& value) {
        storage_.push_front(std::move(value));
    }
    void pop_front() {
        storage_.pop_front();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto) emplace_front(Args&&... args) noexcept(
        noexcept(storage_.emplace_front(std::forward<Args>(args)...))) {
        return storage_.emplace_front(std::forward<Args>(args)...);
    }
    void swap(Deque& other) noexcept(noexcept(storage_.swap(other.storage_))) {
        storage_.swap(other.storage_);
    }
    bool operator==(Deque const& other) const {
        return storage_ == other.storage_;
    }
    bool operator<(Deque const& other) const {
        return storage_ < other.storage_;
    }
    bool operator>(Deque const& other) const {
        return other < *this;
    }
    bool operator<=(Deque const& other) const {
        return !(other < *this);
    }
    bool operator>=(Deque const& other) const {
        return !(*this < other);
    }

    template <typename Container>
    requires sequence_source<Container const&, Element>
    static Deque from(Container const& c);

    [[nodiscard]] Deque slice(std::optional<int> start = std::nullopt,
                              std::optional<int> stop = std::nullopt, int step = 1) const
    requires slice_result<Deque, Deque>;

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    Deque sorted(Comparator&& comparator) const
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this, std::forward<Comparator>(comparator));
    }
    Deque sorted() const
    requires sequence_less<reference, reference> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this);
    }

    template <typename Function>
    requires sequence_mapping<Function&, reference>
    [[nodiscard]] auto transformed(Function&& function) {
        using Output = Deque<SequenceMappedValue<Function&, reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_mapping<Function&, const_reference>
    [[nodiscard]] auto transformed(Function&& function) const {
        using Output = Deque<SequenceMappedValue<Function&, const_reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Container>
    requires sequence_source<Container, value_type>
    auto append_range(Container&& list) -> AppendResult {
        return sequence_algorithms::append_range(*this, std::forward<Container>(list));
    }

    auto first() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto first() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto last() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto last() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto front_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::front_value(storage_);
    }

    auto back_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::back_value(storage_);
    }

    std::expected<void, StarException> pop_back_checked() {
        return sequence_algorithms::pop_back_checked(storage_);
    }

    auto take_back() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_back(storage_);
    }

    auto try_take_back() -> std::optional<value_type> {
        return sequence_algorithms::try_take_back(storage_);
    }

    void truncate_back(std::size_t maximumSize) {
        sequence_algorithms::truncate_back(storage_, maximumSize);
    }

    bool contains(const_reference e) const
    requires sequence_equal<const_reference, const_reference>
    {
        return std::find_if(begin(), end(),
                            [&](auto&& value) { return static_cast<bool>(value == e); }) != end();
    }

    std::size_t remove(const_reference e)
    requires sequence_equal<reference, const_reference>
    {
        return sequence_algorithms::remove(*this, e);
    }

    template <typename Filter>
    requires sequence_predicate<Filter&, reference> &&
             requires(reference slot, value_type&& value) { slot = std::move(value); }
    auto filter(Filter&& filter) {
        return sequence_algorithms::filter(*this, std::forward<Filter>(filter));
    }

    template <typename Self, typename Filter>
    requires std::is_copy_constructible_v<Self> &&
             std::is_constructible_v<typename Self::value_type, typename Self::const_reference> &&
             sequence_predicate<Filter&, typename Self::reference> &&
             requires(typename Self::reference slot, typename Self::value_type&& value) {
                 slot = std::move(value);
             }
    auto filtered(this Self const& self, Filter&& filter) {
        return sequence_algorithms::filtered(self, std::forward<Filter>(filter));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, const_reference, const_reference>
    auto insert_sorted(value_type e, Comparator&& comparator) -> AppendResult {
        auto i = sequence_algorithms::sorted_insert_position(storage_, e, comparator);
        storage_.insert(i, std::move(e));
    }

    auto insert_sorted(value_type e) -> AppendResult
    requires sequence_less<const_reference, const_reference>
    {
        return insert_sorted(std::move(e), [](auto const& left, auto const& right) {
            return static_cast<bool>(left < right);
        });
    }

    template <typename Function>
    requires sequence_callable<Function&, reference>
    auto exec(Function&& function) {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_callable<Function&, const_reference>
    auto exec(Function&& function) const {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_transform<Function&, reference>
    auto transform(Function&& function) {
        return sequence_algorithms::transform(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto any(Function&& function) const {
        return sequence_algorithms::any(*this, std::forward<Function>(function));
    }

    auto any() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return any([](auto const& value) -> auto const& { return value; });
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto all(Function&& function) const {
        return sequence_algorithms::all(*this, std::forward<Function>(function));
    }

    auto all() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return all([](auto const& value) -> auto const& { return value; });
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    void sort(Comparator&& comparator) {
        std::sort(storage_.begin(), storage_.end(), [&](auto&& left, auto&& right) {
            return static_cast<bool>(std::invoke(comparator, left, right));
        });
    }

    void sort()
    requires sequence_less<reference, reference>
    {
        sort([](auto const& left, auto const& right) { return static_cast<bool>(left < right); });
    }

    void reverse() {
        std::reverse(storage_.begin(), storage_.end());
    }

    std::size_t index_of(const_reference e, std::size_t from = 0) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::index_of(*this, e, from);
    }

    std::size_t last_index_of(const_reference e, std::size_t til = npos) const
    requires sequence_equal<const_reference, const_reference>
    {
        return sequence_algorithms::last_index_of(*this, e, til);
    }

    auto at(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto at(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::at(*this, n);
    }

    auto operator[](std::size_t n) const -> const_reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto operator[](std::size_t n) -> reference {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((n < storage_.size()));
        }
        return storage_.operator[](n);
    }

    auto get(std::size_t n, value_type def = value_type()) const -> value_type {
        if (n >= storage_.size())
            return def;
        return operator[](n);
    }

    auto take_at(std::size_t i) -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_at(storage_, i);
    }

    auto wrap(std::size_t n)
        const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    auto wrap(std::size_t n) & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::wrap(*this, n);
    }

    void at(std::size_t) && = delete;
    void at(std::size_t) const&& = delete;
    void wrap(std::size_t) && = delete;
    void wrap(std::size_t) const&& = delete;

    auto wrap(std::size_t n, value_type def) const -> value_type {
        if (storage_.empty())
            return def;
        else
            return operator[](n % storage_.size());
    }

    void erase_at(std::size_t i) {
        sequence_algorithms::erase_at(storage_, i);
    }

    void erase_at(std::size_t b, std::size_t e) {
        sequence_algorithms::erase_at(storage_, b, e);
    }

    auto insert_at(std::size_t pos, value_type e) -> AppendResult {
        return sequence_algorithms::insert_at(*this, pos, std::move(e));
    }

    template <typename Container>
    requires sequence_source<Container const&, value_type> &&
             std::ranges::common_range<Container const>
    auto insert_range_at(std::size_t pos, Container const& list) -> AppendResult {
        return sequence_algorithms::insert_range_at(*this, pos, list);
    }

    [[nodiscard]] auto set(std::size_t pos, value_type e) -> std::expected<void, StarException>
    requires std::is_default_constructible_v<value_type> &&
             requires(reference slot, value_type value) { slot = std::move(value); }
    {
        return sequence_algorithms::set(*this, pos, std::move(e));
    }

    void swap(std::size_t i, std::size_t j) {
        std::iter_swap(begin() + i, begin() + j);
    }

    std::expected<void, StarException> move(std::size_t from, std::size_t to) {
        return sequence_algorithms::move_at(storage_, from, to);
    }

    template <typename Container>
    requires sequence_source<Container, value_type>
    void prepend_range(Container&& list) {
        if constexpr (std::ranges::bidirectional_range<Container> &&
                      std::ranges::common_range<Container>) {
            if (!sequence_algorithms::aliases(*this, list)) {
                for (auto i = std::ranges::rbegin(list); i != std::ranges::rend(list); ++i) {
                    if constexpr (std::is_rvalue_reference_v<Container&&>)
                        storage_.emplace_front(std::move(*i));
                    else
                        storage_.emplace_front(*i);
                }
                return;
            }
        }
        std::vector<value_type> snapshot;
        if constexpr (std::ranges::sized_range<Container>)
            snapshot.reserve(std::ranges::size(list));
        for (auto&& element : list) {
            if constexpr (std::is_rvalue_reference_v<Container&&>)
                snapshot.emplace_back(std::move(element));
            else
                snapshot.emplace_back(std::forward<decltype(element)>(element));
        }
        for (auto i = snapshot.rbegin(); i != snapshot.rend(); ++i)
            storage_.emplace_front(std::move(*i));
    }

    std::expected<void, StarException> pop_front_checked() {
        return sequence_algorithms::pop_front_checked(storage_);
    }

    auto take_front() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_front(storage_);
    }

    void truncate_front(std::size_t maximumSize) {
        sequence_algorithms::truncate_front(storage_, maximumSize);
    }

    void first() && = delete;
    void first() const&& = delete;
    void last() && = delete;
    void last() const&& = delete;
private:
    Storage storage_;
};

template <typename Element, typename Allocator = std::allocator<Element>>
class LinkedList {
    using Storage = std::list<Element, Allocator>;
public:
    using SequenceContainerTag = void;
    using value_type = Element;
    using reference = typename Storage::reference;
    using const_reference = typename Storage::const_reference;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    using reverse_iterator = typename Storage::reverse_iterator;
    using const_reverse_iterator = typename Storage::const_reverse_iterator;
    using size_type = typename Storage::size_type;
    using difference_type = typename Storage::difference_type;
    using pointer = typename Storage::pointer;
    using const_pointer = typename Storage::const_pointer;
    using allocator_type = typename Storage::allocator_type;
    using AppendResult = void;

    LinkedList() = default;
    LinkedList(Storage const& storage) : storage_(storage) {}
    LinkedList(Storage&& storage) : storage_(std::move(storage)) {}
    explicit LinkedList(std::size_t length, const_reference value = value_type())
        : storage_(length, value) {}
    explicit LinkedList(std::span<value_type const> values)
        : storage_(values.begin(), values.end()) {}
    template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    LinkedList(Iterator first, Sentinel last) {
        for (; first != last; ++first)
            emplace_back(*first);
    }
    template <typename Range>
    requires sequence_source<Range, value_type>
    explicit LinkedList(std::from_range_t, Range&& range) {
        append_range(std::forward<Range>(range));
    }
    LinkedList(std::initializer_list<value_type> values) : storage_(values) {}

    iterator begin() {
        return storage_.begin();
    }
    const_iterator begin() const {
        return storage_.begin();
    }
    const_iterator cbegin() const {
        return storage_.begin();
    }
    iterator end() {
        return storage_.end();
    }
    const_iterator end() const {
        return storage_.end();
    }
    const_iterator cend() const {
        return storage_.end();
    }
    reverse_iterator rbegin() {
        return storage_.rbegin();
    }
    const_reverse_iterator rbegin() const {
        return storage_.rbegin();
    }
    const_reverse_iterator crbegin() const {
        return storage_.rbegin();
    }
    reverse_iterator rend() {
        return storage_.rend();
    }
    const_reverse_iterator rend() const {
        return storage_.rend();
    }
    const_reverse_iterator crend() const {
        return storage_.rend();
    }
    size_type size() const noexcept(noexcept(storage_.size())) {
        return storage_.size();
    }
    bool empty() const {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    reference front() {
        return *begin();
    }
    const_reference front() const {
        return *begin();
    }
    reference back() {
        return *std::prev(end());
    }
    const_reference back() const {
        return *std::prev(end());
    }
    void push_back(const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        storage_.push_back(value);
    }
    void push_back(value_type&& value)
    requires std::is_constructible_v<value_type, value_type&&>
    {
        storage_.push_back(std::move(value));
    }
    void pop_back() noexcept(noexcept(storage_.pop_back())) {
        storage_.pop_back();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto) emplace_back(Args&&... args) noexcept(
        noexcept(storage_.emplace_back(std::forward<Args>(args)...))) {
        return storage_.emplace_back(std::forward<Args>(args)...);
    }
    decltype(auto) resize(std::size_t size)
    requires std::is_default_constructible_v<value_type>
    {
        return storage_.resize(size);
    }
    decltype(auto) resize(std::size_t size, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.resize(size, value);
    }
    decltype(auto) insert(const_iterator pos, const_reference value) {
        return storage_.insert(pos, value);
    }
    decltype(auto) insert(const_iterator pos, value_type&& value) {
        return storage_.insert(pos, std::move(value));
    }
    decltype(auto) insert(const_iterator pos, std::initializer_list<value_type> values) {
        return storage_.insert(pos, values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) insert(const_iterator pos, Iterator first, Iterator last) {
        return storage_.insert(pos, first, last);
    }
    decltype(auto) insert(const_iterator pos, std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.insert(pos, count, value);
    }
    decltype(auto) erase(const_iterator pos) noexcept(noexcept(storage_.erase(pos))) {
        return storage_.erase(pos);
    }
    decltype(auto) erase(const_iterator first,
                         const_iterator last) noexcept(noexcept(storage_.erase(first, last))) {
        return storage_.erase(first, last);
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto)
    emplace(const_iterator pos,
            Args&&... args) noexcept(noexcept(storage_.emplace(pos, std::forward<Args>(args)...))) {
        return storage_.emplace(pos, std::forward<Args>(args)...);
    }
    decltype(auto) assign(std::initializer_list<value_type> values)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.assign(values);
    }
    template <std::input_iterator Iterator>
    requires std::is_constructible_v<value_type, std::iter_reference_t<Iterator>>
    decltype(auto) assign(Iterator first, Iterator last) {
        return storage_.assign(first, last);
    }
    decltype(auto) assign(std::size_t count, const_reference value)
    requires std::is_constructible_v<value_type, const_reference>
    {
        return storage_.assign(count, value);
    }
    size_type max_size() const noexcept(noexcept(storage_.max_size())) {
        return storage_.max_size();
    }
    allocator_type get_allocator() const noexcept(noexcept(storage_.get_allocator())) {
        return storage_.get_allocator();
    }
    void push_front(const_reference value) {
        storage_.push_front(value);
    }
    void push_front(value_type&& value) {
        storage_.push_front(std::move(value));
    }
    void pop_front() {
        storage_.pop_front();
    }
    template <typename... Args>
    requires std::is_constructible_v<value_type, Args...>
    decltype(auto) emplace_front(Args&&... args) noexcept(
        noexcept(storage_.emplace_front(std::forward<Args>(args)...))) {
        return storage_.emplace_front(std::forward<Args>(args)...);
    }
    void splice(const_iterator pos, LinkedList& other) {
        storage_.splice(pos, other.storage_);
    }
    void splice(const_iterator pos, LinkedList& other, const_iterator element) {
        storage_.splice(pos, other.storage_, element);
    }
    void splice(const_iterator pos, LinkedList& other, const_iterator first, const_iterator last) {
        storage_.splice(pos, other.storage_, first, last);
    }
    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    void sort(Comparator&& comparator) {
        storage_.sort([&](auto const& left, auto const& right) {
            return static_cast<bool>(std::invoke(comparator, left, right));
        });
    }
    void sort()
    requires sequence_less<reference, reference>
    {
        sort([](auto const& left, auto const& right) { return static_cast<bool>(left < right); });
    }
    void reverse() {
        storage_.reverse();
    }
    template <typename Predicate = std::equal_to<value_type>>
    auto unique(Predicate predicate = {}) {
        return storage_.unique(std::move(predicate));
    }
    template <typename Comparator = std::less<value_type>>
    void merge(LinkedList& other, Comparator comparator = {}) {
        storage_.merge(other.storage_, std::move(comparator));
    }
    void swap(LinkedList& other) noexcept(noexcept(storage_.swap(other.storage_))) {
        storage_.swap(other.storage_);
    }
    bool operator==(LinkedList const& other) const {
        return storage_ == other.storage_;
    }
    bool operator<(LinkedList const& other) const {
        return storage_ < other.storage_;
    }
    bool operator>(LinkedList const& other) const {
        return other < *this;
    }
    bool operator<=(LinkedList const& other) const {
        return !(other < *this);
    }
    bool operator>=(LinkedList const& other) const {
        return !(*this < other);
    }

    template <typename Container>
    requires sequence_source<Container const&, Element>
    static LinkedList from(Container const& c);

    void append_range(LinkedList list);
    void prepend_range(LinkedList list);

    template <typename Container>
    requires sequence_source<Container, value_type>
    void append_range(Container&& list);
    template <typename Container>
    requires sequence_source<Container, value_type>
    void prepend_range(Container&& list) {
        if constexpr (std::ranges::bidirectional_range<Container> &&
                      std::ranges::common_range<Container>) {
            if (!sequence_algorithms::aliases(*this, list)) {
                for (auto i = std::ranges::rbegin(list); i != std::ranges::rend(list); ++i) {
                    if constexpr (std::is_rvalue_reference_v<Container&&>)
                        storage_.emplace_front(std::move(*i));
                    else
                        storage_.emplace_front(*i);
                }
                return;
            }
        }
        std::vector<value_type> snapshot;
        if constexpr (std::ranges::sized_range<Container>)
            snapshot.reserve(std::ranges::size(list));
        for (auto&& element : list) {
            if constexpr (std::is_rvalue_reference_v<Container&&>)
                snapshot.emplace_back(std::move(element));
            else
                snapshot.emplace_back(std::forward<decltype(element)>(element));
        }
        for (auto i = snapshot.rbegin(); i != snapshot.rend(); ++i)
            storage_.emplace_front(std::move(*i));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, reference, reference>
    LinkedList sorted(Comparator&& comparator) const
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this, std::forward<Comparator>(comparator));
    }
    LinkedList sorted() const
    requires sequence_less<reference, reference> &&
             std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::sorted(*this);
    }

    template <typename Function>
    requires sequence_mapping<Function&, reference>
    [[nodiscard]] auto transformed(Function&& function) {
        using Output = LinkedList<SequenceMappedValue<Function&, reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_mapping<Function&, const_reference>
    [[nodiscard]] auto transformed(Function&& function) const {
        using Output = LinkedList<SequenceMappedValue<Function&, const_reference>>;
        return Star::transform<Output>(*this, std::forward<Function>(function));
    }

    auto first() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto first() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::first(storage_);
    }

    auto last() & -> std::expected<std::reference_wrapper<value_type>, StarException>
    requires std::is_lvalue_reference_v<reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto last() const& -> std::expected<std::reference_wrapper<value_type const>, StarException>
    requires std::is_lvalue_reference_v<const_reference>
    {
        return sequence_algorithms::last(storage_);
    }

    auto front_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::front_value(storage_);
    }

    auto back_value() const -> std::optional<value_type>
    requires std::is_constructible_v<value_type, const_reference>
    {
        return sequence_algorithms::back_value(storage_);
    }

    std::expected<void, StarException> pop_back_checked() {
        return sequence_algorithms::pop_back_checked(storage_);
    }

    auto take_back() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_back(storage_);
    }

    auto try_take_back() -> std::optional<value_type> {
        return sequence_algorithms::try_take_back(storage_);
    }

    void truncate_back(std::size_t maximumSize) {
        sequence_algorithms::truncate_back(storage_, maximumSize);
    }

    bool contains(const_reference e) const
    requires sequence_equal<const_reference, const_reference>
    {
        return std::find_if(begin(), end(),
                            [&](auto&& value) { return static_cast<bool>(value == e); }) != end();
    }

    std::size_t remove(const_reference e)
    requires sequence_equal<reference, const_reference>
    {
        return sequence_algorithms::remove(*this, e);
    }

    template <typename Filter>
    requires sequence_predicate<Filter&, reference> &&
             requires(reference slot, value_type&& value) { slot = std::move(value); }
    auto filter(Filter&& filter) {
        return sequence_algorithms::filter(*this, std::forward<Filter>(filter));
    }

    template <typename Self, typename Filter>
    requires std::is_copy_constructible_v<Self> &&
             std::is_constructible_v<typename Self::value_type, typename Self::const_reference> &&
             sequence_predicate<Filter&, typename Self::reference> &&
             requires(typename Self::reference slot, typename Self::value_type&& value) {
                 slot = std::move(value);
             }
    auto filtered(this Self const& self, Filter&& filter) {
        return sequence_algorithms::filtered(self, std::forward<Filter>(filter));
    }

    template <typename Comparator>
    requires sequence_comparator<Comparator&, const_reference, const_reference>
    auto insert_sorted(value_type e, Comparator&& comparator) -> AppendResult {
        auto i = sequence_algorithms::sorted_insert_position(storage_, e, comparator);
        storage_.insert(i, std::move(e));
    }

    auto insert_sorted(value_type e) -> AppendResult
    requires sequence_less<const_reference, const_reference>
    {
        return insert_sorted(std::move(e), [](auto const& left, auto const& right) {
            return static_cast<bool>(left < right);
        });
    }

    template <typename Function>
    requires sequence_callable<Function&, reference>
    auto exec(Function&& function) {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_callable<Function&, const_reference>
    auto exec(Function&& function) const {
        return sequence_algorithms::exec(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_transform<Function&, reference>
    auto transform(Function&& function) {
        return sequence_algorithms::transform(*this, std::forward<Function>(function));
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto any(Function&& function) const {
        return sequence_algorithms::any(*this, std::forward<Function>(function));
    }

    auto any() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return any([](auto const& value) -> auto const& { return value; });
    }

    template <typename Function>
    requires sequence_predicate<Function const&, const_reference>
    auto all(Function&& function) const {
        return sequence_algorithms::all(*this, std::forward<Function>(function));
    }

    auto all() const
    requires requires(const_reference value) { static_cast<bool>(value); }
    {
        return all([](auto const& value) -> auto const& { return value; });
    }

    std::expected<void, StarException> pop_front_checked() {
        return sequence_algorithms::pop_front_checked(storage_);
    }

    auto take_front() -> std::expected<value_type, StarException> {
        return sequence_algorithms::take_front(storage_);
    }

    void truncate_front(std::size_t maximumSize) {
        sequence_algorithms::truncate_front(storage_, maximumSize);
    }

    void first() && = delete;
    void first() const&& = delete;
    void last() && = delete;
    void last() const&& = delete;
private:
    Storage storage_;
};

template <typename Element, typename Allocator>
struct ValueHash<List<Element, Allocator>> : public ListHasher<List<Element, Allocator>> {};

template <typename Element, std::size_t fixedCapacity>
struct ValueHash<StaticList<Element, fixedCapacity>>
    : public ListHasher<StaticList<Element, fixedCapacity>> {};

template <typename Element, std::size_t inlineCapacity>
struct ValueHash<SmallList<Element, inlineCapacity>>
    : public ListHasher<SmallList<Element, inlineCapacity>> {};

template <typename Element, typename Allocator>
struct ValueHash<Deque<Element, Allocator>> : public ListHasher<Deque<Element, Allocator>> {};

template <typename Element, typename Allocator>
struct ValueHash<LinkedList<Element, Allocator>>
    : public ListHasher<LinkedList<Element, Allocator>> {};

template <typename Element, typename Allocator>
template <typename Container>
requires sequence_source<Container const&, Element>
List<Element, Allocator> List<Element, Allocator>::from(Container const& c) {
    return List(std::from_range, c);
}

template <typename Element, typename Allocator>
auto List<Element, Allocator>::slice(std::optional<int> start, std::optional<int> stop,
                                     int step) const -> List
requires slice_result<List, List>
{
    if (step == 1) {
        auto plan = normalize_slice(size(), start, stop, step);
        if (plan.count == 0)
            return {};
        auto first = begin() + static_cast<difference_type>(plan.start);
        return List(first, first + static_cast<difference_type>(plan.count));
    }
    return Star::slice(*this, start, stop, step);
}

template <typename Element, std::size_t fixedCapacity>
template <typename Container>
requires sequence_source<Container const&, Element>
auto StaticList<Element, fixedCapacity>::from(Container const& c)
    -> std::expected<StaticList, StarException> {
    return create(std::from_range, c);
}

template <typename Element, std::size_t fixedCapacity>
template <std::input_iterator Iterator, std::sentinel_for<Iterator> Sentinel>
requires std::is_constructible_v<Element, std::iter_reference_t<Iterator>>
auto StaticList<Element, fixedCapacity>::create(Iterator first, Sentinel last)
    -> std::expected<StaticList, StarException> {
    if constexpr (std::sized_sentinel_for<Sentinel, Iterator>) {
        if (static_cast<std::size_t>(last - first) > fixedCapacity)
            return std::unexpected(
                StaticVectorSizeException("StaticList::create exceeds capacity"));
    } else if constexpr (std::forward_iterator<Iterator>) {
        if (static_cast<std::size_t>(std::ranges::distance(first, last)) > fixedCapacity)
            return std::unexpected(
                StaticVectorSizeException("StaticList::create exceeds capacity"));
    }
    StaticList result;
    for (; first != last; ++first) {
        auto added = result.emplace_back(*first);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return result;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticList<Element, fixedCapacity>::create(std::initializer_list<Element> list)
    -> std::expected<StaticList, StarException> {
    return create(list.begin(), list.end());
}

template <typename Element, std::size_t fixedCapacity>
auto StaticList<Element, fixedCapacity>::create(std::size_t size, Element const& value)
    -> std::expected<StaticList, StarException> {
    StaticList result;
    auto resized = result.resize(size, value);
    if (!resized)
        return std::unexpected(std::move(resized.error()));
    return result;
}

template <typename Element, std::size_t fixedCapacity>
auto StaticList<Element, fixedCapacity>::slice(std::optional<int> start, std::optional<int> stop,
                                               int step) const
    -> std::expected<StaticList, StarException>
requires slice_result<StaticList, StaticList>
{
    return Star::slice(*this, start, stop, step);
}

template <typename Element, std::size_t inlineCapacity>
template <typename Container>
requires sequence_source<Container const&, Element>
SmallList<Element, inlineCapacity> SmallList<Element, inlineCapacity>::from(Container const& c) {
    return SmallList(std::from_range, c);
}

template <typename Element, std::size_t inlineCapacity>
auto SmallList<Element, inlineCapacity>::slice(std::optional<int> start, std::optional<int> stop,
                                               int step) const -> SmallList
requires slice_result<SmallList, SmallList>
{
    return Star::slice(*this, start, stop, step);
}

template <typename Element, typename Allocator>
template <typename Container>
requires sequence_source<Container const&, Element>
Deque<Element, Allocator> Deque<Element, Allocator>::from(Container const& c) {
    return Deque(std::from_range, c);
}

template <typename Element, typename Allocator>
auto Deque<Element, Allocator>::slice(std::optional<int> start, std::optional<int> stop,
                                      int step) const -> Deque
requires slice_result<Deque, Deque>
{
    return Star::slice(*this, start, stop, step);
}

template <typename Element, typename Allocator>
template <typename Container>
requires sequence_source<Container const&, Element>
LinkedList<Element, Allocator> LinkedList<Element, Allocator>::from(Container const& c) {
    return LinkedList(std::from_range, c);
}

template <typename Element, typename Allocator>
void LinkedList<Element, Allocator>::append_range(LinkedList list) {
    if (storage_.get_allocator() == list.storage_.get_allocator())
        storage_.splice(storage_.end(), list.storage_);
    else
        sequence_algorithms::append_range(*this, std::move(list));
}

template <typename Element, typename Allocator>
void LinkedList<Element, Allocator>::prepend_range(LinkedList list) {
    if (storage_.get_allocator() == list.storage_.get_allocator())
        storage_.splice(storage_.begin(), list.storage_);
    else
        for (auto i = list.rbegin(); i != list.rend(); ++i)
            storage_.emplace_front(std::move(*i));
}

template <typename Element, typename Allocator>
template <typename Container>
requires sequence_source<Container, Element>
void LinkedList<Element, Allocator>::append_range(Container&& list) {
    sequence_algorithms::append_range(*this, std::forward<Container>(list));
}

template <typename Sequence>
using ListDiagnosticResult = OptionalDiagnosticResult<typename Sequence::value_type>;

template <sequence_container Sequence>
void write_text(TextBuffer& output, Sequence const& list)
requires std::same_as<ListDiagnosticResult<Sequence>, void>;

template <sequence_container Sequence>
[[nodiscard]]
std::expected<void, StarException> write_text(TextBuffer& output, Sequence const& list)
requires std::same_as<ListDiagnosticResult<Sequence>, std::expected<void, StarException>>;

template <sequence_container Sequence>
void write_text(TextBuffer& output, Sequence const& list)
requires std::same_as<ListDiagnosticResult<Sequence>, void>
{
    output.push_back('(');
    for (auto i = list.begin(); i != list.end(); ++i) {
        if (i != list.begin())
            output.append(", ");
        // Packed-bit iterator proxies have their own boolalpha standard formatter.
        if constexpr (std::same_as<typename Sequence::value_type, bool>)
            append_text(output, static_cast<bool>(*i));
        else
            append_text(output, optional_diagnostic_value(*i));
    }
    output.push_back(')');
}

template <sequence_container Sequence>
[[nodiscard]]
std::expected<void, StarException> write_text(TextBuffer& output, Sequence const& list)
requires std::same_as<ListDiagnosticResult<Sequence>, std::expected<void, StarException>>
{
    output.push_back('(');
    for (auto i = list.begin(); i != list.end(); ++i) {
        if (i != list.begin())
            output.append(", ");
        auto written = append_text(output, optional_diagnostic_value(*i));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    output.push_back(')');
    return {};
}

template <typename List>
requires sequence_container<List const>
std::size_t ListHasher<List>::operator()(List const& l) const
requires hash_invocable<ValueHash<typename List::value_type> const&,
                        std::ranges::range_reference_t<List const>>
{
    std::size_t h = 0;
    for (auto const& e : l)
        hash_combine(h, elementHasher_(e));
    return h;
}
}  // namespace Star

export module star.list;

export namespace Star {
template <typename Element, typename Allocator>
struct ValueHash<List<Element, Allocator>>;
template <typename Element, std::size_t inlineCapacity>
struct ValueHash<StaticList<Element, inlineCapacity>>;
template <typename Element, std::size_t inlineCapacity>
struct ValueHash<SmallList<Element, inlineCapacity>>;
template <typename Element, typename Allocator>
struct ValueHash<Deque<Element, Allocator>>;
template <typename Element, typename Allocator>
struct ValueHash<LinkedList<Element, Allocator>>;
}  // namespace Star

export template <typename Element, typename Allocator>
requires Star::nonfallible_text_writer<Star::List<Element, Allocator>>
struct std::formatter<Star::List<Element, Allocator>> : Star::TextFormatter {};

export template <typename Element, std::size_t capacity>
requires Star::nonfallible_text_writer<Star::StaticList<Element, capacity>>
struct std::formatter<Star::StaticList<Element, capacity>> : Star::TextFormatter {};

export template <typename Element, std::size_t capacity>
requires Star::nonfallible_text_writer<Star::SmallList<Element, capacity>>
struct std::formatter<Star::SmallList<Element, capacity>> : Star::TextFormatter {};

export template <typename Element, typename Allocator>
requires Star::nonfallible_text_writer<Star::Deque<Element, Allocator>>
struct std::formatter<Star::Deque<Element, Allocator>> : Star::TextFormatter {};

export template <typename Element, typename Allocator>
requires Star::nonfallible_text_writer<Star::LinkedList<Element, Allocator>>
struct std::formatter<Star::LinkedList<Element, Allocator>> : Star::TextFormatter {};

export namespace Star {
using ::Star::Deque;
using ::Star::LinkedList;
using ::Star::List;
using ::Star::ListHasher;
using ::Star::sequence_container;
using ::Star::sequence_source;
using ::Star::SmallList;
using ::Star::StaticList;
using ::Star::ValueHash;
using ::Star::write_text;
}  // namespace Star
