module;

import std;
import star.string;
import star.string_view;
import star.algorithm;
import star.map;
import star.list;
import star.hash;
import star.perfect_hash;
import star.format;

import star.output_proxy;
namespace Star {

// Links do not own their target. A slot is unbound only while a new pair is
// being inserted; every observable entry links to the other index's key.
template <typename T>
using BiMapLink = std::optional<std::reference_wrapper<T const>>;

template <typename Index, typename Key, typename Other>
concept bimap_index = std::same_as<typename Index::key_type, Key> &&
                      std::same_as<typename Index::mapped_type, BiMapLink<Other>> &&
                      std::is_nothrow_move_constructible_v<Index> &&
                      requires(Index& index, typename Index::const_iterator position) {
                          { index.extract(position).key() } -> std::same_as<Key&>;
                      };

template <typename Query, typename Index>
concept bimap_query = requires(Index const& index, Query const& key) {
    { index.find(key) } -> std::same_as<typename Index::const_iterator>;
};

template <typename It, typename Left, typename Right>
concept bimap_pair_iterator = std::input_iterator<It> && requires(It it) {
    requires std::constructible_from<Left, decltype(((*it).first))>;
    requires std::constructible_from<Right, decltype(((*it).second))>;
};

template <typename Collection, typename Left, typename Right>
concept bimap_pair_range =
    std::ranges::input_range<Collection const> &&
    bimap_pair_iterator<std::ranges::iterator_t<Collection const>, Left, Right>;

// Both indices must own stable key nodes. Insertion, unrelated erasure and
// ordinary move construction must preserve their addresses (Map and
// StableHashMap do). A retained key keeps its address through overwrite.
template <typename LeftT, typename RightT,
          bimap_index<LeftT, RightT> LeftMapT = Map<LeftT, BiMapLink<RightT>>,
          bimap_index<RightT, LeftT> RightMapT = Map<RightT, BiMapLink<LeftT>>>
class BiMap {
public:
    using Left = LeftT;
    using Right = RightT;
    using LeftMap = LeftMapT;
    using RightMap = RightMapT;
    using value_type = std::pair<Left, Right>;

    struct BiMapIterator {
        using value_type = std::pair<Left, Right>;
        using difference_type = std::ptrdiff_t;
        using iterator_concept = std::forward_iterator_tag;

        typename LeftMap::const_iterator position;
        BiMapIterator& operator++() {
            ++position;
            return *this;
        }
        BiMapIterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }
        bool operator==(BiMapIterator const&) const = default;
        std::pair<Left const&, Right const&> operator*() const {
            return {position->first, position->second->get()};
        }
    };

    using iterator = BiMapIterator;
    using const_iterator = iterator;

    BiMap() = default;
    BiMap(BiMap const& other) : indices_(other.indices_) {
        for (auto& [left, rightLink] : indices_.left) {
            auto right = indices_.right.find(rightLink->get());
            rightLink = std::cref(right->first);
            right->second = std::cref(left);
        }
    }

    BiMap(BiMap&&) noexcept = default;
    BiMap& operator=(BiMap&& other) noexcept {
        if (this != std::addressof(other)) {
            // Move *construct* both indices, never move-assign their containers:
            // unequal non-propagating allocators could otherwise relocate keys.
            std::destroy_at(std::addressof(indices_));
            std::construct_at(std::addressof(indices_), std::move(other.indices_));
        }
        return *this;
    }
    BiMap& operator=(BiMap const& other) {
        if (this != std::addressof(other))
            *this = BiMap(other);
        return *this;
    }

    template <bimap_pair_iterator<Left, Right> It, std::sentinel_for<It> End>
    BiMap(It first, End last) {
        if constexpr (std::sized_sentinel_for<End, It>)
            reserve(static_cast<std::size_t>(last - first));
        for (; first != last; ++first)
            insert_entry_(first);
    }

    template <bimap_pair_range<Left, Right> Collection>
    static BiMap from(Collection const& values) {
        BiMap result;
        if constexpr (std::ranges::sized_range<Collection const>)
            result.reserve(std::ranges::size(values));
        auto it = std::ranges::begin(values);
        auto last = std::ranges::end(values);
        for (; it != last; ++it)
            result.insert_entry_(it);
        return result;
    }

    [[nodiscard]] static std::expected<BiMap, StarException>
    create(std::initializer_list<value_type> values) {
        BiMap result;
        result.reserve(values.size());
        for (auto const& pair : values) {
            auto added = result.add(pair);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        return result;
    }

    List<Left> left_values() const {
        return indices_.left.keys();
    }
    List<Right> right_values() const {
        return indices_.right.keys();
    }
    List<value_type> pairs() const {
        List<value_type> result;
        result.reserve(size());
        for (auto [left, right] : *this)
            result.emplace_back(left, right);
        return result;
    }

    template <bimap_query<LeftMap> Key = Left>
    bool contains_left(Key const& key) const {
        return indices_.left.contains(key);
    }
    template <bimap_query<RightMap> Key = Right>
    bool contains_right(Key const& key) const {
        return indices_.right.contains(key);
    }

    template <bimap_query<LeftMap> Key = Left>
    [[nodiscard]] auto get_right(Key const& key) const& {
        return indices_.left.get(key).transform([](auto slot) { return *slot.get(); });
    }
    template <bimap_query<RightMap> Key = Right>
    [[nodiscard]] auto get_left(Key const& key) const& {
        return indices_.right.get(key).transform([](auto slot) { return *slot.get(); });
    }
    template <typename Key = Left>
    void get_right(Key const&) const&& = delete;
    template <typename Key = Right>
    void get_left(Key const&) const&& = delete;

    template <bimap_query<LeftMap> Key = Left>
    BiMapLink<Right> find_right_ref(Key const& key) const& {
        return lookup_(indices_.left, key);
    }
    template <bimap_query<RightMap> Key = Right>
    BiMapLink<Left> find_left_ref(Key const& key) const& {
        return lookup_(indices_.right, key);
    }
    template <typename Key = Left>
    void find_right_ref(Key const&) const&& = delete;
    template <typename Key = Right>
    void find_left_ref(Key const&) const&& = delete;

    template <bimap_query<LeftMap> Key = Left>
    Right value_right(Key const& key, Right const& fallback = Right()) const {
        auto match = find_right_ref(key);
        return match ? match->get() : fallback;
    }
    template <bimap_query<RightMap> Key = Right>
    Left value_left(Key const& key, Left const& fallback = Left()) const {
        auto match = find_left_ref(key);
        return match ? match->get() : fallback;
    }
    template <bimap_query<LeftMap> Key = Left>
    std::optional<Right> maybe_right(Key const& key) const {
        return find_right_ref(key).transform([](auto right) { return right.get(); });
    }
    template <bimap_query<RightMap> Key = Right>
    std::optional<Left> maybe_left(Key const& key) const {
        return find_left_ref(key).transform([](auto left) { return left.get(); });
    }

    template <bimap_query<LeftMap> Key = Left>
    std::optional<Right> try_extract_right(Key const& key) {
        return extract_pair_(indices_.left, indices_.right, key);
    }
    template <bimap_query<RightMap> Key = Right>
    std::optional<Left> try_extract_left(Key const& key) {
        return extract_pair_(indices_.right, indices_.left, key);
    }

    template <bimap_query<LeftMap> Key = Left>
    [[nodiscard]] std::expected<Right, StarException> extract_right(Key const& key) {
        if (auto right = try_extract_right(key))
            return std::move(*right);
        return std::unexpected(map_diagnostic_error("No such key '{}' in BiMap::extract_right",
                                                    "BiMap::extract_right: key not found while "
                                                    "rendering its diagnostic",
                                                    key));
    }
    template <bimap_query<RightMap> Key = Right>
    [[nodiscard]] std::expected<Left, StarException> extract_left(Key const& key) {
        if (auto left = try_extract_left(key))
            return std::move(*left);
        return std::unexpected(map_diagnostic_error("No such key '{}' in BiMap::extract_left",
                                                    "BiMap::extract_left: key not found while "
                                                    "rendering its diagnostic",
                                                    key));
    }

    // The position overload preserves both keys on conflict. Two-argument
    // insert and add try the right key first: a left-only conflict rolls back
    // the right node, not a move into it. Conversions can also consume inputs.
    std::pair<iterator, bool> insert(value_type const& pair) & {
        return insert_impl_<InsertUse::Position>(pair.first, pair.second);
    }
    std::pair<iterator, bool> insert(value_type&& pair) & {
        return insert_impl_<InsertUse::Position>(std::move(pair.first), std::move(pair.second));
    }
    template <typename L = Left, typename R = Right>
    requires std::constructible_from<Left, L&&> && std::constructible_from<Right, R&&>
    bool insert(L&& left, R&& right) {
        return insert_inputs_<InsertUse::Flag>(std::forward<L>(left), std::forward<R>(right));
    }

    template <typename L = Left, typename R = Right>
    requires std::constructible_from<Left, L&&> && std::constructible_from<Right, R&&>
    [[nodiscard]] std::expected<void, StarException> add(L&& left, R&& right) {
        return insert_inputs_<InsertUse::Checked>(std::forward<L>(left), std::forward<R>(right));
    }
    [[nodiscard]] auto add(value_type const& pair) {
        return add(pair.first, pair.second);
    }
    [[nodiscard]] auto add(value_type&& pair) {
        return add(std::move(pair.first), std::move(pair.second));
    }

    template <typename L = Left, typename R = Right>
    requires std::constructible_from<Left, L&&> && std::constructible_from<Right, R&&>
    void overwrite(L&& left, R&& right) {
        // Insert before erasing: the inputs can themselves borrow indexed keys.
        // Keep references, not iterators, to keys across a possible hash rehash.
        auto [r, newRight] = indices_.right.try_emplace(as_key_<Right>(std::forward<R>(right)));
        auto rollback = make_scope_exit([&] {
            if (newRight)
                indices_.right.erase(r);
        });
        auto [l, newLeft] = indices_.left.try_emplace(as_key_<Left>(std::forward<L>(left)));
        rollback.release();
        if (!newLeft && !newRight && std::addressof(l->second->get()) == std::addressof(r->first))
            return;
        if (!newLeft)
            indices_.right.erase(l->second->get());
        if (!newRight)
            indices_.left.erase(r->second->get());
        l->second = std::cref(r->first);
        r->second = std::cref(l->first);
    }
    void overwrite(value_type const& pair) {
        overwrite(pair.first, pair.second);
    }
    void overwrite(value_type&& pair) {
        overwrite(std::move(pair.first), std::move(pair.second));
    }

    template <bimap_query<LeftMap> Key = Left>
    bool erase_left(Key const& key) {
        return erase_pair_(indices_.left, indices_.right, key);
    }
    template <bimap_query<RightMap> Key = Right>
    bool erase_right(Key const& key) {
        return erase_pair_(indices_.right, indices_.left, key);
    }

    const_iterator begin() const& {
        return {indices_.left.begin()};
    }
    const_iterator end() const& {
        return {indices_.left.end()};
    }
    const_iterator begin() const&& = delete;
    const_iterator end() const&& = delete;
    std::size_t size() const {
        return indices_.left.size();
    }
    bool empty() const {
        return indices_.left.empty();
    }
    void clear() {
        indices_.left.clear();
        indices_.right.clear();
    }
    void reserve(std::size_t capacity) {
        if constexpr (requires { indices_.left.reserve(capacity); })
            indices_.left.reserve(capacity);
        if constexpr (requires { indices_.right.reserve(capacity); })
            indices_.right.reserve(capacity);
    }

    bool operator==(BiMap const& other) const {
        if (this == std::addressof(other))
            return true;
        if (size() != other.size())
            return false;
        for (auto [left, right] : *this) {
            auto match = other.find_right_ref(left);
            if (!match || match->get() != right)
                return false;
        }
        return true;
    }
private:
    template <typename Key, typename T>
    requires std::constructible_from<Key, T&&>
    static decltype(auto) as_key_(T&& value) {
        if constexpr (std::same_as<Key, std::remove_cvref_t<T>>)
            return std::forward<T>(value);
        else
            return Key(std::forward<T>(value));
    }

    // Project once, preserving reference members even for a prvalue proxy.
    template <typename It>
    void insert_entry_(It& it) {
        auto&& pair = *it;
        insert(std::forward<decltype(((*it).first))>(pair.first),
               std::forward<decltype(((*it).second))>(pair.second));
    }

    enum class InsertUse { Flag, Position, Checked };
    template <InsertUse use>
    using InsertResult = std::conditional_t<
        use == InsertUse::Checked, std::expected<void, StarException>,
        std::conditional_t<use == InsertUse::Position, std::pair<iterator, bool>, bool>>;

    static auto left_conflict_(Left const& key) {
        return std::unexpected(map_diagnostic_error("BiMap already contains left side value '{}'",
                                                    "BiMap::add: left side value already present "
                                                    "while rendering its diagnostic",
                                                    key));
    }
    static auto right_conflict_(Right const& key) {
        return std::unexpected(map_diagnostic_error("BiMap already contains right side value '{}'",
                                                    "BiMap::add: right side value already present "
                                                    "while rendering its diagnostic",
                                                    key));
    }

    template <InsertUse use, typename L, typename R>
    InsertResult<use> insert_inputs_(L&& left, R&& right) {
        using Source = std::remove_cvref_t<L>;
        // An exact left key is consumed last. A conversion, however, may
        // consume its source before either index is probed.
        constexpr bool MOVES_RIGHT = std::same_as<R, Source>;
        constexpr bool CONVERTS_LEFT = std::same_as<L, Source> && !std::same_as<Left, Source>;
        if constexpr (std::same_as<Source, std::remove_cvref_t<R>> &&
                      (MOVES_RIGHT || CONVERTS_LEFT)) {
            if (std::addressof(left) == std::addressof(right)) {
                if constexpr (std::same_as<Left, Source> &&
                              std::constructible_from<Right, Source const&>) {
                    // Copy directly into the right node, then move at most once.
                    return insert_impl_<use>(std::forward<R>(right),
                                             as_key_<Right>(std::as_const(left)));
                } else if constexpr (std::constructible_from<Left, Source const&>) {
                    Left key(std::as_const(left));
                    return insert_impl_<use>(std::move(key),
                                             as_key_<Right>(std::forward<R>(right)));
                } else if constexpr (std::constructible_from<Right, Source const&>) {
                    Right key(std::as_const(right));
                    return insert_impl_<use>(as_key_<Left>(std::forward<L>(left)), std::move(key));
                } else if constexpr (use == InsertUse::Checked) {
                    if constexpr (std::same_as<Left, Source> && std::same_as<Right, Source>) {
                        if (indices_.left.find(left) != indices_.left.end())
                            return left_conflict_(left);
                        if (indices_.right.find(right) != indices_.right.end())
                            return right_conflict_(right);
                    }
                    return std::unexpected(
                        MapException("BiMap::add: cannot consume the same input twice"));
                } else {
                    return false;
                }
            }
        }
        return insert_impl_<use>(as_key_<Left>(std::forward<L>(left)),
                                 as_key_<Right>(std::forward<R>(right)));
    }

    template <InsertUse use, typename L, typename R>
    requires std::same_as<std::remove_cvref_t<L>, Left> &&
             std::same_as<std::remove_cvref_t<R>, Right>
    InsertResult<use> insert_impl_(L&& left, R&& right) {
        if constexpr (use == InsertUse::Position) {
            auto existing = indices_.left.find(left);
            if (existing != indices_.left.end())
                return {iterator{existing}, false};
        }
        // A failed try_emplace leaves its input intact for the diagnostic.
        auto [r, newRight] = indices_.right.try_emplace(std::forward<R>(right));
        if (!newRight) {
            if constexpr (use == InsertUse::Checked) {
                if (indices_.left.find(left) != indices_.left.end())
                    return left_conflict_(left);
                return right_conflict_(right);
            } else if constexpr (use == InsertUse::Position) {
                return {iterator{indices_.left.find(r->second->get())}, false};
            } else {
                return false;
            }
        }
        auto [l, newLeft] = indices_.left.try_emplace(std::forward<L>(left), std::cref(r->first));
        if (newLeft) {
            r->second = std::cref(l->first);
        } else {
            indices_.right.erase(r);
            if constexpr (use == InsertUse::Checked)
                return left_conflict_(left);
        }
        if constexpr (use == InsertUse::Position)
            return {iterator{l}, newLeft};
        else if constexpr (use == InsertUse::Flag)
            return newLeft;
        else
            return {};
    }

    template <typename Index, bimap_query<Index> Key>
    static auto lookup_(Index const& index, Key const& key) -> typename Index::mapped_type {
        auto position = index.find(key);
        if (position == index.end())
            return std::nullopt;
        return position->second;
    }
    template <typename Index, typename Other, bimap_query<Index> Key>
    static bool erase_pair_(Index& index, Other& other, Key const& key) {
        auto position = index.find(key);
        if (position == index.end())
            return false;
        other.erase(position->second->get());
        index.erase(position);
        return true;
    }
    template <typename Index, typename Other, bimap_query<Index> Key>
    static auto extract_pair_(Index& index, Other& other, Key const& key)
        -> std::optional<typename Other::key_type> {
        auto position = index.find(key);
        if (position == index.end())
            return std::nullopt;
        auto node = other.extract(other.find(position->second->get()));
        index.erase(position);
        return std::optional<typename Other::key_type>(std::in_place, std::move(node.key()));
    }

    struct Indices {
        LeftMap left;
        RightMap right;
    };
    Indices indices_;
};

template <typename Left, typename Right, typename LeftHash = Star::ValueHash<Left>,
          typename RightHash = Star::ValueHash<Right>>
using BiHashMap = BiMap<Left, Right, StableHashMap<Left, BiMapLink<Right>, LeftHash>,
                        StableHashMap<Right, BiMapLink<Left>, RightHash>>;

// Fixed ASCII enum spellings share the same Unicode-aware comparison and UTF-8
// error boundary as StringView. Storage and reverse indices are constant data.
constexpr unsigned char enum_lower(unsigned char c) noexcept {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

constexpr bool equal_enum_names(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (enum_lower(a[i]) != enum_lower(b[i]))
            return false;
    return true;
}

constexpr std::optional<std::uint64_t> enum_fingerprint(std::string_view text) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : text) {
        if (c >= 0x80)
            return std::nullopt;
        hash = (hash ^ enum_lower(c)) * 1099511628211ULL;
    }
    return hash;
}

template <typename Key>
concept ordered_name_key = requires(Key const& left, Key const& right) {
    { left < right } -> std::convertible_to<bool>;
};

template <typename Table>
concept fixed_name_table =
    std::ranges::random_access_range<Table const> && requires(Table const& names) {
        requires ordered_name_key<typename std::remove_cvref_t<Table>::value_type::first_type>;
        { names.size() } -> std::convertible_to<std::size_t>;
        { names[0].second } -> std::convertible_to<std::string_view>;
    };

template <ordered_name_key Enum, std::size_t size>
consteval auto sorted_enum_names(std::array<std::pair<Enum, std::string_view>, size> names) {
    std::sort(names.begin(), names.end(),
              [](auto const& a, auto const& b) { return a.first < b.first; });
    return names;
}

template <auto const& names>
requires fixed_name_table<std::remove_cvref_t<decltype(names)>>
consteval bool valid_enum_names() {
    std::array<std::uint64_t, names.size()> keys{};
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i && !(names[i - 1].first < names[i].first))
            return false;
        auto key = enum_fingerprint(names[i].second);
        if (!key)
            return false;
        keys[i] = *key;
    }
    std::sort(keys.begin(), keys.end());
    return std::adjacent_find(keys.begin(), keys.end()) == keys.end();
}

template <auto const& names>
requires fixed_name_table<std::remove_cvref_t<decltype(names)>>
class PerfectEnumMap {
public:
    using Enum = typename std::remove_cvref_t<decltype(names)>::value_type::first_type;
private:
    static constexpr auto SIZE = names.size();
    static_assert(valid_enum_names<names>(),
                  "Expected ordered unique keys and ASCII names with distinct folded hashes");

    static constexpr std::uint64_t number_(Enum value) noexcept {
        if constexpr (std::is_enum_v<Enum>)
            return static_cast<std::uint64_t>(std::to_underlying(value));
        else
            return static_cast<std::uint64_t>(value);
    }

    template <bool reverse>
    static consteval auto make_index_() {
        std::array<std::uint64_t, SIZE> keys{};
        for (std::size_t i = 0; i < SIZE; ++i) {
            if constexpr (reverse)
                keys[i] = *enum_fingerprint(names[i].second);
            else
                keys[i] = number_(names[i].first);
        }
        return PerfectHashIndex<SIZE>::build(keys);
    }

    static constexpr auto SPAN =
        SIZE ? number_(names[SIZE - 1].first) - number_(names[0].first) : 0;

    static constexpr std::size_t forward_(Enum value) noexcept {
        // Unsigned subtraction also covers signed domains spanning zero.
        auto offset = number_(value) - number_(names[0].first);
        if constexpr (SPAN == SIZE - 1) {
            return offset < SIZE ? offset : SIZE;
        } else if constexpr (SPAN < 2 * SIZE) {
            static constexpr auto INDEX = [] {
                std::array<PerfectSlot<SIZE>, SPAN + 1> index{};
                index.fill(SIZE);
                for (std::size_t i = 0; i < SIZE; ++i)
                    index[number_(names[i].first) - number_(names[0].first)] =
                        static_cast<PerfectSlot<SIZE>>(i);
                return index;
            }();
            return offset <= SPAN ? INDEX[offset] : SIZE;
        } else {
            static constexpr auto INDEX = make_index_<false>();
            static_assert(INDEX.has_value(), "Cannot place sparse enum keys");
            auto i = INDEX->lookup(number_(value));
            return i != SIZE && names[i].first == value ? i : SIZE;
        }
    }
public:
    [[nodiscard]] static constexpr std::optional<std::string_view> find_name(Enum value) noexcept {
        if constexpr (SIZE != 0) {
            auto i = forward_(value);
            if (i != SIZE)
                return names[i].second;
        }
        return std::nullopt;
    }

    [[nodiscard]] static constexpr std::optional<Enum>
    find_value(std::string_view text, std::uint64_t fingerprint) noexcept {
        if constexpr (SIZE != 0) {
            static constexpr auto INDEX = make_index_<true>();
            static_assert(INDEX.has_value(), "Cannot place enum name fingerprints");
            auto i = INDEX->lookup(fingerprint);
            if (i != SIZE && equal_enum_names(names[i].second, text))
                return names[i].first;
        }
        return std::nullopt;
    }

    [[nodiscard]] static constexpr std::optional<Enum> find_value(std::string_view text) noexcept {
        auto key = enum_fingerprint(text);
        return key ? find_value(text, *key) : std::nullopt;
    }
};

template <auto const& names>
requires fixed_name_table<std::remove_cvref_t<decltype(names)>>
[[nodiscard]] std::expected<std::string_view, StarException>
enum_name(typename std::remove_cvref_t<decltype(names)>::value_type::first_type value) {
    if (auto name = PerfectEnumMap<names>::find_name(value))
        return *name;
    return std::unexpected(
        map_diagnostic_error("Key '{}' not found in Map::get()",
                             "enum_name: key not found while rendering its diagnostic", value));
}

template <auto const& names>
requires fixed_name_table<std::remove_cvref_t<decltype(names)>>
[[nodiscard]] auto maybe_enum_value(StringView name) -> std::expected<
    std::optional<typename std::remove_cvref_t<decltype(names)>::value_type::first_type>,
    StarException> {
    auto bytes = name.utf8();
    if (auto key = enum_fingerprint(bytes))
        return PerfectEnumMap<names>::find_value(bytes, *key);
    // Even a known miss must report a malformed UTF-8 suffix.
    if (auto length = name.size(); !length)
        return std::unexpected(std::move(length.error()));
    return std::nullopt;
}

template <auto const& names>
requires fixed_name_table<std::remove_cvref_t<decltype(names)>>
[[nodiscard]] auto enum_value(StringView name)
    -> std::expected<typename std::remove_cvref_t<decltype(names)>::value_type::first_type,
                     StarException> {
    auto lookup = maybe_enum_value<names>(name);
    if (!lookup)
        return std::unexpected(std::move(lookup.error()));
    if (!*lookup)
        return std::unexpected(
            map_diagnostic_error("Key '{}' not found in Map::get()",
                                 "enum_value: key not found while rendering its diagnostic", name));
    return **lookup;
}

template <typename Query>
concept enum_name_query =
    std::same_as<Query, CaseInsensitiveStringView> || std::same_as<Query, CaseInsensitiveString> ||
    std::same_as<Query, String> || std::same_as<Query, StringView> ||
    std::convertible_to<Query const&, std::string_view>;

// Case insensitive Enum <-> String map. Only validated, hash-stable keys enter
// the reverse index; public text lookup validates before touching the index.
template <ordered_name_key EnumType>
class EnumMap {
    using Storage =
        BiMap<EnumType, CaseInsensitiveString, Map<EnumType, BiMapLink<CaseInsensitiveString>>,
              StableHashMap<CaseInsensitiveString, BiMapLink<EnumType>, CaseInsensitiveStringHash,
                            CaseInsensitiveStringCompare>>;
public:
    using Left = EnumType;
    using Right = String;
    using value_type = std::pair<Left, Right>;

    struct Iterator {
        using difference_type = std::ptrdiff_t;
        using value_type = std::pair<Left, Right>;
        using iterator_concept = std::forward_iterator_tag;

        typename Storage::const_iterator inner;
        Iterator& operator++() {
            ++inner;
            return *this;
        }
        Iterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }
        bool operator==(Iterator const&) const = default;
        std::pair<Left const&, Right const&> operator*() const {
            auto pair = *inner;
            return {pair.first, pair.second.string()};
        }
    };
    using iterator = Iterator;
    using const_iterator = Iterator;

    [[nodiscard]] static std::expected<EnumMap, StarException>
    create(std::initializer_list<value_type> values) {
        EnumMap result;
        result.storage_.reserve(values.size());
        for (auto const& value : values) {
            auto added = result.add(value);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        return result;
    }

    template <typename Collection>
    requires bimap_pair_range<Collection, Left, Right>
    [[nodiscard]] static std::expected<EnumMap, StarException> from(Collection const& values) {
        EnumMap result;
        if constexpr (std::ranges::sized_range<Collection const>)
            result.storage_.reserve(std::ranges::size(values));
        auto it = std::ranges::begin(values);
        auto last = std::ranges::end(values);
        for (; it != last; ++it) {
            auto&& value = *it;
            auto inserted =
                result.insert(std::forward<decltype(((*it).first))>(value.first),
                              Right(std::forward<decltype(((*it).second))>(value.second)));
            if (!inserted)
                return std::unexpected(std::move(inserted.error()));
        }
        return result;
    }

    List<Left> left_values() const {
        return storage_.left_values();
    }
    List<Right> right_values() const {
        List<Right> result;
        result.reserve(size());
        for (auto const& pair : *this)
            result.push_back(pair.second);
        return result;
    }
    List<value_type> pairs() const {
        List<value_type> result;
        result.reserve(size());
        for (auto const& pair : *this)
            result.emplace_back(pair.first, pair.second);
        return result;
    }

    bool contains_left(Left const& left) const {
        return storage_.contains_left(left);
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<bool, StarException> contains_right(Query const& right) const {
        return validated_name_(right).transform(
            [this](auto const& key) { return storage_.contains_right(key); });
    }
    [[nodiscard]] std::expected<std::reference_wrapper<Right const>, StarException>
    get_right(Left const& left) const& {
        return storage_.get_right(left).transform(
            [](auto const& stored) { return std::cref(stored.get().string()); });
    }
    void get_right(Left const&) const&& = delete;

    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<std::reference_wrapper<Left const>, StarException>
    get_left(Query const& right) const& {
        return validated_name_(right).and_then(
            [this](auto const& key) { return storage_.get_left(key); });
    }
    template <enum_name_query Query = Right>
    void get_left(Query const&) const&& = delete;
    Right value_right(Left const& left, Right const& fallback = Right()) const {
        if (auto value = find_right_ref(left))
            return value->get();
        return fallback;
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<Left, StarException>
    value_left(Query const& right, Left const& fallback = Left()) const {
        return validated_name_(right).transform(
            [&](auto const& key) { return storage_.value_left(key, fallback); });
    }
    std::optional<Right> maybe_right(Left const& left) const {
        if (auto value = find_right_ref(left))
            return value->get();
        return {};
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<std::optional<Left>, StarException>
    maybe_left(Query const& right) const {
        return validated_name_(right).transform(
            [this](auto const& key) { return storage_.maybe_left(key); });
    }
    [[nodiscard]] std::expected<Right, StarException> extract_right(Left const& left) {
        auto value = storage_.extract_right(left);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return std::move(*value).take_string();
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<Left, StarException> extract_left(Query const& right) {
        return validated_name_(right).and_then(
            [this](auto const& key) { return storage_.extract_left(key); });
    }
    std::optional<Right> try_extract_right(Left const& left) {
        if (auto value = storage_.try_extract_right(left))
            return std::move(*value).take_string();
        return {};
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<std::optional<Left>, StarException>
    try_extract_left(Query const& right) {
        return validated_name_(right).transform(
            [this](auto const& key) { return storage_.try_extract_left(key); });
    }
    std::optional<std::reference_wrapper<Right const>> find_right_ref(Left const& left) const& {
        auto value = storage_.find_right_ref(left);
        if (value)
            return std::cref(value->get().string());
        return std::nullopt;
    }
    void find_right_ref(Left const&) const&& = delete;

    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<Left const>>, StarException>
    find_left_ref(Query const& right) const& {
        return validated_name_(right).transform(
            [this](auto const& key) { return storage_.find_left_ref(key); });
    }
    template <enum_name_query Query = Right>
    void find_left_ref(Query const&) const&& = delete;

    [[nodiscard]] std::expected<std::pair<iterator, bool>, StarException>
    insert(value_type value) & {
        auto key = CaseInsensitiveString::create(std::move(value.second));
        if (!key)
            return std::unexpected(std::move(key.error()));
        auto result =
            storage_.insert(typename Storage::value_type(std::move(value.first), std::move(*key)));
        return std::pair<iterator, bool>{iterator{result.first}, result.second};
    }
    template <typename Key = Left>
    requires std::constructible_from<Left, Key&&>
    [[nodiscard]] std::expected<bool, StarException> insert(Key&& left, Right right) {
        auto key = CaseInsensitiveString::create(std::move(right));
        if (!key)
            return std::unexpected(std::move(key.error()));
        return storage_.insert(std::forward<Key>(left), std::move(*key));
    }
    template <typename Key = Left>
    requires std::constructible_from<Left, Key&&>
    [[nodiscard]] std::expected<void, StarException> add(Key&& left, Right right) {
        auto key = CaseInsensitiveString::create(std::move(right));
        if (!key)
            return std::unexpected(std::move(key.error()));
        return storage_.add(std::forward<Key>(left), std::move(*key));
    }
    [[nodiscard]] std::expected<void, StarException> add(value_type const& value) {
        return add(value.first, value.second);
    }
    [[nodiscard]] std::expected<void, StarException> add(value_type&& value) {
        return add(std::move(value.first), std::move(value.second));
    }
    template <typename Key = Left>
    requires std::constructible_from<Left, Key&&>
    [[nodiscard]] std::expected<void, StarException> overwrite(Key&& left, Right right) {
        auto key = CaseInsensitiveString::create(std::move(right));
        if (!key)
            return std::unexpected(std::move(key.error()));
        storage_.overwrite(std::forward<Key>(left), std::move(*key));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> overwrite(value_type const& value) {
        return overwrite(value.first, value.second);
    }
    [[nodiscard]] std::expected<void, StarException> overwrite(value_type&& value) {
        return overwrite(std::move(value.first), std::move(value.second));
    }
    bool erase_left(Left const& left) {
        return storage_.erase_left(left);
    }
    template <enum_name_query Query = Right>
    [[nodiscard]] std::expected<bool, StarException> erase_right(Query const& right) {
        return validated_name_(right).transform(
            [this](auto const& key) { return storage_.erase_right(key); });
    }
    iterator begin() const& {
        return {storage_.begin()};
    }
    iterator begin() const&& = delete;
    iterator end() const& {
        return {storage_.end()};
    }
    iterator end() const&& = delete;
    std::size_t size() const {
        return storage_.size();
    }
    bool empty() const {
        return storage_.empty();
    }
    void clear() {
        storage_.clear();
    }
    bool operator==(EnumMap const& rhs) const {
        return storage_ == rhs.storage_;
    }
private:
    template <enum_name_query Query>
    static std::expected<CaseInsensitiveStringView, StarException>
    validated_name_(Query const& name) {
        if constexpr (std::same_as<Query, CaseInsensitiveStringView>)
            return name;
        else if constexpr (std::same_as<Query, CaseInsensitiveString>)
            return name.view();
        else if constexpr (std::same_as<Query, String> || std::same_as<Query, StringView>)
            return CaseInsensitiveStringView::create(std::string_view(name.utf8()));
        else if constexpr (requires { bounded_array_text(name); })
            return CaseInsensitiveStringView::create(name);
        else
            return CaseInsensitiveStringView::create(std::string_view(name));
    }

    Storage storage_;
};

}  // namespace Star

export module star.bi_map;

export namespace Star {
using ::Star::BiMap;
using ::Star::BiMapLink;
using ::Star::bimap_index;
using ::Star::bimap_pair_iterator;
using ::Star::bimap_pair_range;
using ::Star::BiHashMap;
using ::Star::EnumMap;
using ::Star::PerfectEnumMap;
using ::Star::sorted_enum_names;
using ::Star::valid_enum_names;
using ::Star::enum_name;
using ::Star::maybe_enum_value;
using ::Star::enum_value;
}  // namespace Star
