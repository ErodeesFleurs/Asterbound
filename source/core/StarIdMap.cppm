module;
import std;
import star.output_proxy;
import star.format;
import star.map;
import star.data_stream;

namespace Star {

struct IdMapExceptionTag {
    static constexpr std::string_view name() {
        return "IdMapException";
    }
};
using IdMapException = StarError<IdMapExceptionTag, StarException>;

template <typename Key>
concept id_key =
    std::integral<Key> && std::same_as<Key, std::remove_cv_t<Key>> && !std::same_as<Key, bool>;

template <typename Base>
concept id_map_storage = map_container<Base> && id_key<typename Base::key_type>;

// Only these comparators put consecutive integral IDs next to each other in ascending order.
template <typename Base>
concept ascending_id_map =
    id_map_storage<Base> && requires(Base const& base, typename Base::key_type id) {
        base.lower_bound(id);
        requires(std::same_as<typename Base::key_compare, std::less<typename Base::key_type>> ||
                 std::same_as<typename Base::key_compare, std::less<>> ||
                 std::same_as<typename Base::key_compare, std::ranges::less>);
    };

// Maps key ids to values with auto generated ids in a given id range.  Tries
// to cycle through ids as new values are added and avoid re-using ids until
// the id space wraps around.
template <id_map_storage BaseMap>
class IdMapWrapper : private BaseMap {
public:
    using iterator = typename BaseMap::iterator;
    using const_iterator = typename BaseMap::const_iterator;
    using key_type = typename BaseMap::key_type;
    using value_type = typename BaseMap::value_type;
    using mapped_type = typename BaseMap::mapped_type;

    IdMapWrapper()
        : IdMapWrapper(std::numeric_limits<key_type>::lowest(),
                       std::numeric_limits<key_type>::max()) {}

    [[nodiscard]] static std::expected<IdMapWrapper, StarException> create(key_type minId,
                                                                           key_type maxId) {
        if (maxId <= minId)
            return std::unexpected(IdMapException("Invalid id range in IdMapWrapper"));
        return IdMapWrapper(minId, maxId);
    }

    template <key_type minId, key_type maxId>
    requires(minId < maxId)
    static IdMapWrapper with_range() {
        return IdMapWrapper(minId, maxId);
    }

    // Advance the cursor but do not reserve the chosen ID.
    [[nodiscard]] std::expected<key_type, StarException> next_id() {
        key_type id = nextId_;
        if constexpr (ascending_id_map<BaseMap>) {
            const_iterator position = BaseMap::lower_bound(id);
            if (find_gap_(id, position))
                return advance_cursor_(id);
        } else {
            do {
                if (!BaseMap::contains(id))
                    return advance_cursor_(id);
                id = increment_id_(id);
            } while (id != nextId_);
        }
        return exhausted_();
    }

    // Returns an error if the key already exists.
    // Explicit ids retain the legacy contract: they need not be in the automatic
    // allocation range and do not advance its cursor.
    template <typename... Args>
    requires std::constructible_from<mapped_type, Args...>
    [[nodiscard]] std::expected<void, StarException> try_emplace(key_type id, Args&&... args) {
        if (!BaseMap::try_emplace(id, std::forward<Args>(args)...).second)
            return std::unexpected(
                map_diagnostic_error<
                    IdMapException>("IdMapWrapper::try_emplace called with pre-existing id '{}'",
                                    "IdMapWrapper::try_emplace: id already present while rendering "
                                    "its diagnostic",
                                    id));
        return {};
    }

    // Construct only at a free ID; neither collisions nor a throwing constructor commit the cursor.
    template <typename... Args>
    requires std::constructible_from<mapped_type, Args...>
    [[nodiscard]] std::expected<key_type, StarException> emplace(Args&&... args) {
        key_type id = nextId_;
        do {
            auto [position, inserted] = BaseMap::try_emplace(id, std::forward<Args>(args)...);
            if (inserted)
                return advance_cursor_(id);
            if constexpr (ascending_id_map<BaseMap>) {
                const_iterator hint = position;
                if (!find_gap_(id, hint))
                    break;
                BaseMap::emplace_hint(hint, std::piecewise_construct, std::forward_as_tuple(id),
                                      std::forward_as_tuple(std::forward<Args>(args)...));
                return advance_cursor_(id);
            } else {
                // Once a run of occupied keys starts, probe without preparing an insertion.
                do {
                    id = increment_id_(id);
                } while (id != nextId_ && BaseMap::contains(id));
            }
        } while (id != nextId_);
        return exhausted_();
    }

    void clear() {
        BaseMap::clear();
        nextId_ = min_;
    }

    bool operator==(IdMapWrapper const& other) const {
        return min_ == other.min_ && max_ == other.max_ && BaseMap::operator==(other);
    }

    using BaseMap::begin;
    using BaseMap::contains;
    using BaseMap::empty;
    using BaseMap::end;
    using BaseMap::erase;
    using BaseMap::extract_value;
    using BaseMap::find_ref;
    using BaseMap::get;
    using BaseMap::keys;
    using BaseMap::maybe;
    using BaseMap::pairs;
    using BaseMap::remove;
    using BaseMap::size;
    using BaseMap::try_extract_value;
    using BaseMap::value;
    using BaseMap::values;

    template <id_map_storage Base>
    requires(stream_read_factory<typename Base::key_type> &&
             stream_read_factory<typename Base::mapped_type>)
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, IdMapWrapper<Base>& map);
    template <id_map_storage Base>
    requires(stream_writable<typename Base::key_type> &&
             stream_writable<typename Base::mapped_type>)
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, IdMapWrapper<Base> const& map);
private:
    IdMapWrapper(key_type minId, key_type maxId) : min_(minId), max_(maxId), nextId_(minId) {}

    key_type increment_id_(key_type id) const {
        return id == max_ ? min_ : static_cast<key_type>(id + 1);
    }

    key_type advance_cursor_(key_type id) {
        nextId_ = increment_id_(id);
        return id;
    }

    static auto exhausted_() {
        return std::unexpected(IdMapException("No id space left in IdMapWrapper"));
    }

    // position is lower_bound(id), or the equivalent iterator from a failed try_emplace.
    // On success it is the insertion hint immediately after the gap.
    bool find_gap_(key_type& id, const_iterator& position) const
    requires ascending_id_map<BaseMap>
    {
        auto scanThrough = [&](key_type last) {
            while (position != BaseMap::end() && position->first == id) {
                if (id == last)
                    return false;
                ++id;
                ++position;
            }
            return true;
        };
        if (scanThrough(max_))
            return true;
        if (min_ == nextId_)
            return false;
        id = min_;
        position = BaseMap::lower_bound(id);
        return scanThrough(static_cast<key_type>(nextId_ - 1));
    }

    key_type min_;
    key_type max_;
    key_type nextId_;
};

template <id_key Key, typename Value>
using IdMap = IdMapWrapper<Map<Key, Value>>;

template <id_key Key, typename Value>
using IdHashMap = IdMapWrapper<HashMap<Key, Value>>;

template <id_map_storage BaseMap>
requires(stream_read_factory<typename BaseMap::key_type> &&
         stream_read_factory<typename BaseMap::mapped_type>)
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, IdMapWrapper<BaseMap>& map) {
    // Decode into empty storage with this owner's policies. Neither truncated
    // entries nor invalid metadata may replace the existing map.
    auto const& base = static_cast<BaseMap const&>(map);
    auto entriesMap = [&] {
        if constexpr (requires {
                          base.hash_function();
                          base.key_eq();
                      }) {
            BaseMap empty(0, base.hash_function(), base.key_eq(), base.get_allocator());
            if constexpr (requires { empty.max_load_factor(base.max_load_factor()); })
                empty.max_load_factor(base.max_load_factor());
            return empty;
        } else {
            return BaseMap(base.key_comp(), base.get_allocator());
        }
    }();
    auto entries = ds.read_map_container(entriesMap);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    typename BaseMap::key_type minId, maxId, nextId;
    auto metadata = ds >> minId >> maxId >> nextId;
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (maxId <= minId || nextId < minId || nextId > maxId)
        return std::unexpected(
            IdMapException("Invalid id range or cursor in serialized IdMapWrapper"));
    // Explicit ids outside the automatic range are valid legacy entries.
    static_cast<BaseMap&>(map) = std::move(entriesMap);
    map.min_ = minId;
    map.max_ = maxId;
    map.nextId_ = nextId;
    return std::ref(ds);
}

template <id_map_storage BaseMap>
requires(stream_writable<typename BaseMap::key_type> &&
         stream_writable<typename BaseMap::mapped_type>)
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, IdMapWrapper<BaseMap> const& map) {
    auto entries = ds.write_map_container(static_cast<BaseMap const&>(map));
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    return ds << map.min_ << map.max_ << map.nextId_;
}

}  // namespace Star

export module star.id_map;

export namespace Star {
using ::Star::id_key;
using ::Star::IdMapExceptionTag;
using ::Star::IdMapException;
using ::Star::IdMapWrapper;
using ::Star::IdMap;
using ::Star::IdHashMap;
using ::Star::operator>>;
using ::Star::operator<<;
}  // namespace Star
