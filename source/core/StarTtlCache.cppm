module;
import std;
import star.format;
import star.memory;
import star.list;
import star.hash;
import star.ordered_map;
import star.block_allocator;
import star.lru_cache;
import star.random;

import star.algorithm;
namespace Star {

using TtlTimestamp = std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;

template <typename Value>
concept ttl_cache_value = cache_value<Value>;

template <ttl_cache_value Value>
using TtlEntry = std::pair<TtlTimestamp, Value>;

template <typename Storage>
concept ttl_storage =
    requires {
        typename Storage::key_type;
        typename Storage::mapped_type::second_type;
        requires ttl_cache_value<typename Storage::mapped_type::second_type>;
        requires std::same_as<typename Storage::mapped_type,
                              TtlEntry<typename Storage::mapped_type::second_type>>;
    } &&
    requires(Storage& storage, Storage const& constStorage, typename Storage::key_type const& key,
             std::size_t capacity,
             std::function<typename Storage::mapped_type(typename Storage::key_type const&)>
                 producer,
             std::function<bool(typename Storage::key_type const&, typename Storage::mapped_type&)>
                 filter) {
        Storage{};
        { constStorage.capacity() } -> std::same_as<std::size_t>;
        { storage.set_capacity(capacity) } -> std::same_as<void>;
        { constStorage.size() } -> std::same_as<std::size_t>;
        {
            storage.find_ref(key)
        } -> std::same_as<std::optional<std::reference_wrapper<typename Storage::mapped_type>>>;
        {
            constStorage.find_ref(key)
        }
        -> std::same_as<std::optional<std::reference_wrapper<typename Storage::mapped_type const>>>;
        {
            storage.get(key, producer)
        } -> std::same_as<
            std::expected<std::reference_wrapper<typename Storage::mapped_type>, StarException>>;
        { storage.erase(key) } -> std::same_as<bool>;
        { storage.erase_if(filter) } -> std::same_as<void>;
        { storage.clear() } -> std::same_as<void>;
    };

template <typename Storage>
concept ttl_key_snapshot =
    ttl_storage<Storage> && std::is_copy_constructible_v<typename Storage::key_type> &&
    requires(Storage const& storage) {
        { storage.keys() } -> std::same_as<List<typename Storage::key_type>>;
    };

inline constexpr auto TTL_ENTRY_VALUE = [](auto const& entry) -> auto const& {
    return entry.second;
};

template <typename Storage>
concept ttl_projected_value_snapshot = requires(Storage const& storage) {
    {
        storage.project_values(TTL_ENTRY_VALUE)
    } -> std::same_as<List<typename Storage::mapped_type::second_type>>;
};

template <typename Storage>
concept ttl_value_snapshot =
    ttl_storage<Storage> && std::is_copy_constructible_v<typename Storage::mapped_type> &&
    (ttl_projected_value_snapshot<Storage> || requires(Storage const& storage) {
        { storage.values() } -> std::same_as<List<typename Storage::mapped_type>>;
    });

template <typename Storage>
concept ttl_assignable_storage =
    ttl_storage<Storage> && requires(Storage& storage, typename Storage::key_type const& key,
                                     typename Storage::mapped_type entry) {
        { storage.insert_or_assign(key, std::move(entry)) } -> std::same_as<void>;
    };

template <ttl_storage LruCacheType>
class TtlCacheBase {
public:
    using key_type = typename LruCacheType::key_type;
    using mapped_type = typename LruCacheType::mapped_type::second_type;

    explicit TtlCacheBase(RandomService& random);
    TtlCacheBase(RandomService& random, std::chrono::milliseconds timeToLive,
                 std::chrono::milliseconds timeSmear = std::chrono::milliseconds(1000),
                 std::size_t capacity = npos, bool ttlUpdateEnabled = true);

    std::chrono::milliseconds time_to_live() const;
    void set_time_to_live(std::chrono::milliseconds timeToLive);

    std::chrono::milliseconds time_smear() const;
    void set_time_smear(std::chrono::milliseconds timeSmear);

    // A finite capacity also enables least-recently-used eviction on get misses.
    std::size_t capacity() const;
    void set_capacity(std::size_t capacity = npos);

    std::size_t size() const;

    List<key_type> keys() const
    requires ttl_key_snapshot<LruCacheType>;
    List<mapped_type> values() const
    requires ttl_value_snapshot<LruCacheType>;

    // If disabled, accessing an entry does not refresh its time to live.
    bool ttl_update_enabled() const;
    void set_ttl_update_enabled(bool enabled);

    // A mutable lookup marks the entry as accessed and optionally refreshes TTL.
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<mapped_type>>, StarException>
    find_ref(key_type const& key);
    std::optional<std::reference_wrapper<mapped_type const>> find_ref(key_type const& key) const;

    // Insertion does not trim capacity; get misses and set_capacity do.
    [[nodiscard]] std::expected<void, StarException> insert_or_assign(key_type const& key,
                                                                      mapped_type value)
    requires ttl_assignable_storage<LruCacheType>;
    bool erase(key_type const& key);

    template <typename Filter>
    requires cache_filter<Filter, key_type, mapped_type>
    void erase_if(Filter&& filter);

    template <typename Producer>
    requires cache_producer<Producer, key_type, mapped_type>
    [[nodiscard]] std::expected<std::reference_wrapper<mapped_type>, StarException>
    get(key_type const& key, Producer&& producer);

    void clear();

    // Expiration is enforced only here. Matching refresh filters refresh TTL
    // instead of removing entries, without sampling random smear.
    void cleanup();
    template <typename Filter>
    requires cache_filter<Filter, key_type, mapped_type const>
    void cleanup(Filter&& refreshFilter);
private:
    using EntryType = typename LruCacheType::mapped_type;

    [[nodiscard]] std::expected<TtlTimestamp, StarException> sample_timestamp_();
    void track_timestamp_(TtlTimestamp timestamp);

    template <typename Filter>
    requires cache_filter<Filter, key_type, mapped_type const>
    void cleanup_at_(TtlTimestamp currentTime, Filter&& refreshFilter);

    template <typename Callback>
    requires cache_filter<Callback, key_type, mapped_type const>
    static bool callback_present_(Callback const& callback) {
        if constexpr (std::is_pointer_v<Callback> || std::is_member_pointer_v<Callback>)
            return callback != nullptr;
        else
            return true;
    }

    template <typename Result, typename... Args>
    requires cache_filter<std::function<Result(Args...)>, key_type, mapped_type const>
    static bool callback_present_(std::function<Result(Args...)> const& callback) {
        return static_cast<bool>(callback);
    }

    // The owning service must outlive this cache.
    std::reference_wrapper<RandomService> random_;
    LruCacheType cache_;
    std::chrono::milliseconds timeToLive_;
    // Sampling retains the historical int endpoint conversion for random smear.
    std::chrono::milliseconds timeSmear_;
    bool ttlUpdateEnabled_;
    // A known bound never exceeds any retained timestamp; stale earlier bounds
    // are harmless. Absence is unknown (or empty), so cleanup must scan.
    std::optional<TtlTimestamp> earliestTimestamp_;
};

template <typename Key, ttl_cache_value Value, typename Compare = std::less<Key>,
          typename Allocator = BlockAllocator<std::pair<Key const, TtlEntry<Value>>, 1024>>
requires requires { typename LruCache<Key, TtlEntry<Value>, Compare, Allocator>; }
using TtlCache = TtlCacheBase<LruCache<Key, TtlEntry<Value>, Compare, Allocator>>;

template <typename Key, ttl_cache_value Value, typename Hash = Star::ValueHash<Key>,
          typename Equals = std::equal_to<Key>,
          typename Allocator = BlockAllocator<std::pair<Key const, TtlEntry<Value>>, 1024>>
requires requires { typename HashLruCache<Key, TtlEntry<Value>, Hash, Equals, Allocator>; }
using HashTtlCache = TtlCacheBase<HashLruCache<Key, TtlEntry<Value>, Hash, Equals, Allocator>>;

template <ttl_storage LruCacheType>
TtlCacheBase<LruCacheType>::TtlCacheBase(RandomService& random)
    : TtlCacheBase(random, std::chrono::milliseconds(10000), std::chrono::milliseconds(1000), npos,
                   true) {}

template <ttl_storage LruCacheType>
TtlCacheBase<LruCacheType>::TtlCacheBase(RandomService& random,
                                         std::chrono::milliseconds timeToLive,
                                         std::chrono::milliseconds timeSmear, std::size_t capacity,
                                         bool ttlUpdateEnabled)
    : random_(random) {
    cache_.set_capacity(capacity);
    timeToLive_ = timeToLive;
    timeSmear_ = timeSmear;
    ttlUpdateEnabled_ = ttlUpdateEnabled;
}

template <ttl_storage LruCacheType>
std::chrono::milliseconds TtlCacheBase<LruCacheType>::time_to_live() const {
    return timeToLive_;
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::set_time_to_live(std::chrono::milliseconds timeToLive) {
    timeToLive_ = timeToLive;
}

template <ttl_storage LruCacheType>
std::chrono::milliseconds TtlCacheBase<LruCacheType>::time_smear() const {
    return timeSmear_;
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::set_time_smear(std::chrono::milliseconds timeSmear) {
    timeSmear_ = timeSmear;
}

template <ttl_storage LruCacheType>
bool TtlCacheBase<LruCacheType>::ttl_update_enabled() const {
    return ttlUpdateEnabled_;
}

template <ttl_storage LruCacheType>
std::size_t TtlCacheBase<LruCacheType>::capacity() const {
    return cache_.capacity();
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::set_capacity(std::size_t capacity) {
    cache_.set_capacity(capacity);
}

template <ttl_storage LruCacheType>
std::size_t TtlCacheBase<LruCacheType>::size() const {
    return cache_.size();
}

template <ttl_storage LruCacheType>
auto TtlCacheBase<LruCacheType>::keys() const -> List<key_type>
requires ttl_key_snapshot<LruCacheType>
{
    return cache_.keys();
}

template <ttl_storage LruCacheType>
auto TtlCacheBase<LruCacheType>::values() const -> List<mapped_type>
requires ttl_value_snapshot<LruCacheType>
{
    if constexpr (ttl_projected_value_snapshot<LruCacheType>) {
        return cache_.project_values(TTL_ENTRY_VALUE);
    } else {
        // Custom stores may expose only an owning entry snapshot.
        auto entries = cache_.values();
        List<mapped_type> snapshot;
        snapshot.reserve(entries.size());
        for (auto& entry : entries)
            snapshot.emplace_back(std::move(entry.second));
        return snapshot;
    }
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::set_ttl_update_enabled(bool enabled) {
    ttlUpdateEnabled_ = enabled;
}

template <ttl_storage LruCacheType>
[[nodiscard]] auto TtlCacheBase<LruCacheType>::find_ref(key_type const& key)
    -> std::expected<std::optional<std::reference_wrapper<mapped_type>>, StarException> {
    if (auto entry = cache_.find_ref(key)) {
        if (ttlUpdateEnabled_) {
            auto timestamp = sample_timestamp_();
            if (!timestamp)
                return std::unexpected(std::move(timestamp.error()));
            entry->get().first = *timestamp;
        }
        track_timestamp_(entry->get().first);
        return std::optional{std::reference_wrapper<mapped_type>(entry->get().second)};
    }
    return std::nullopt;
}

template <ttl_storage LruCacheType>
auto TtlCacheBase<LruCacheType>::find_ref(key_type const& key) const
    -> std::optional<std::reference_wrapper<mapped_type const>> {
    if (auto entry = cache_.find_ref(key))
        return std::reference_wrapper<mapped_type const>(entry->get().second);
    return std::nullopt;
}

template <ttl_storage LruCacheType>
[[nodiscard]] std::expected<void, StarException>
TtlCacheBase<LruCacheType>::insert_or_assign(key_type const& key, mapped_type value)
requires ttl_assignable_storage<LruCacheType>
{
    auto timestamp = sample_timestamp_();
    if (!timestamp)
        return std::unexpected(std::move(timestamp.error()));
    cache_.insert_or_assign(key, EntryType(*timestamp, std::move(value)));
    track_timestamp_(*timestamp);
    return {};
}

template <ttl_storage LruCacheType>
bool TtlCacheBase<LruCacheType>::erase(key_type const& key) {
    return cache_.erase(key);
}

template <ttl_storage LruCacheType>
template <typename Filter>
requires cache_filter<Filter, typename LruCacheType::key_type,
                      typename LruCacheType::mapped_type::second_type>
void TtlCacheBase<LruCacheType>::erase_if(Filter&& filter) {
    cache_.erase_if([&filter](key_type const& key, EntryType& entry) {
        return std::invoke(filter, key, entry.second);
    });
}

template <ttl_storage LruCacheType>
template <typename Producer>
requires cache_producer<Producer, typename LruCacheType::key_type,
                        typename LruCacheType::mapped_type::second_type>
[[nodiscard]] auto TtlCacheBase<LruCacheType>::get(key_type const& key, Producer&& producer)
    -> std::expected<std::reference_wrapper<mapped_type>, StarException> {
    auto result =
        cache_.get(key,
                   [&producer](key_type const& key) -> std::expected<EntryType, StarException> {
                       if constexpr (!std::is_function_v<std::remove_reference_t<Producer>> &&
                                     requires { producer == nullptr; }) {
                           if (producer == nullptr)
                               return std::unexpected(
                                   StarException("Cannot invoke an empty cache producer"));
                       }
                       if constexpr (std::same_as<std::invoke_result_t<Producer&, key_type const&>,
                                                  std::expected<mapped_type, StarException>>) {
                           auto produced = std::invoke(producer, key);
                           if (!produced)
                               return std::unexpected(std::move(produced.error()));
                           return EntryType(TtlTimestamp{}, std::move(*produced));
                       } else {
                           return EntryType(TtlTimestamp{}, std::invoke(producer, key));
                       }
                   });
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto& entry = result->get();
    if (entry.first == TtlTimestamp{} || ttlUpdateEnabled_) {
        auto timestamp = sample_timestamp_();
        if (!timestamp) {
            // A miss has already inserted the zero timestamp, even on this error.
            track_timestamp_(entry.first);
            return std::unexpected(std::move(timestamp.error()));
        }
        entry.first = *timestamp;
    }
    track_timestamp_(entry.first);
    return std::reference_wrapper<mapped_type>(entry.second);
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::clear() {
    cache_.clear();
    earliestTimestamp_.reset();
}

template <ttl_storage LruCacheType>
std::expected<TtlTimestamp, StarException> TtlCacheBase<LruCacheType>::sample_timestamp_() {
    auto smear = random_.get().uniform_int(-static_cast<int>(timeSmear_.count()),
                                           static_cast<int>(timeSmear_.count()));
    if (!smear)
        return std::unexpected(std::move(smear.error()));
    return std::chrono::time_point_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() + std::chrono::microseconds(500)) +
           std::chrono::milliseconds(*smear);
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::track_timestamp_(TtlTimestamp timestamp) {
    if (earliestTimestamp_) {
        if (timestamp < *earliestTimestamp_)
            earliestTimestamp_ = timestamp;
    } else if (cache_.size() == 1) {
        // An unknown nonempty store cannot be made known by observing just one
        // of several entries.
        earliestTimestamp_ = timestamp;
    }
}

template <ttl_storage LruCacheType>
void TtlCacheBase<LruCacheType>::cleanup() {
    auto currentTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (earliestTimestamp_ && currentTime - *earliestTimestamp_ <= timeToLive_)
        return;
    cleanup_at_(currentTime, [](key_type const&, mapped_type const&) { return false; });
}

template <ttl_storage LruCacheType>
template <typename Filter>
requires cache_filter<Filter, typename LruCacheType::key_type,
                      typename LruCacheType::mapped_type::second_type const>
void TtlCacheBase<LruCacheType>::cleanup(Filter&& refreshFilter) {
    auto currentTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    cleanup_at_(currentTime, std::forward<Filter>(refreshFilter));
}

template <ttl_storage LruCacheType>
template <typename Filter>
requires cache_filter<Filter, typename LruCacheType::key_type,
                      typename LruCacheType::mapped_type::second_type const>
void TtlCacheBase<LruCacheType>::cleanup_at_(TtlTimestamp currentTime, Filter&& refreshFilter) {
    std::optional<TtlTimestamp> earliestTimestamp;
    cache_.erase_if([&](key_type const& key, EntryType& entry) {
        if (callback_present_(refreshFilter) &&
            std::invoke(refreshFilter, key, std::as_const(entry.second))) {
            entry.first = currentTime;
        } else {
            if (currentTime - entry.first > timeToLive_)
                return true;
        }
        if (!earliestTimestamp || entry.first < *earliestTimestamp)
            earliestTimestamp = entry.first;
        return false;
    });
    earliestTimestamp_ = earliestTimestamp;
}
}  // namespace Star

export module star.ttl_cache;

export namespace Star {
using ::Star::HashTtlCache;
using ::Star::ttl_cache_value;
using ::Star::ttl_storage;
using ::Star::TtlCache;
using ::Star::TtlCacheBase;
}  // namespace Star
