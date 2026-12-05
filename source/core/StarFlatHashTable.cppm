module;

import star.memory;
import star.format;
import std;

namespace Star {

template <typename Hash, typename Equal, typename Key, typename Query>
concept transparent_hash_lookup =
    requires(Hash& hash, Equal& equal, Key const& key, Query const& query) {
        typename Hash::is_transparent;
        typename Equal::is_transparent;
        { hash(query) } -> std::convertible_to<std::size_t>;
        equal(key, query) ? 0 : 0;
    };

// Keep construction checks local to operations: mapped values may be recursive,
// and constructible_from would additionally require a nothrow destructor.
template <typename Value, typename... Args>
concept flat_value_constructible = std::is_constructible_v<Value, Args...>;

template <typename Value, typename Argument>
concept flat_value_assignable = std::is_assignable_v<Value&, Argument>;

template <typename Equal, typename GetKey, typename Value, typename Query>
concept key_match = requires(Equal& equal, GetKey& getKey, Value& value, Query const& query) {
    equal(getKey(value), query) ? 0 : 0;
};

template <typename Hash, typename Equal, typename GetKey, typename Value, typename Query>
concept hash_lookup =
    key_match<Equal, GetKey, Value, Query> &&
    requires(Hash& hash, Query const& query, std::size_t const& filledHashBit) {
        requires std::is_convertible_v<decltype(hash(query) | filledHashBit), std::size_t>;
    };

template <typename Factory, typename Value>
concept value_factory =
    requires(Factory&& factory) { Value(std::invoke(std::forward<Factory>(factory))); };

template <typename Match, typename Value>
concept value_match = requires(Match& match, Value& value) { std::invoke(match, value) ? 0 : 0; };

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
struct FlatHashTable {
private:
    static std::size_t const EMPTY_HASH_VALUE = 0;
    static std::size_t const END_HASH_VALUE = 1;
    static std::size_t const FILLED_HASH_BIT = static_cast<std::size_t>(1)
                                               << (sizeof(std::size_t) * 8 - 1);

    struct Bucket {
        Bucket();
        ~Bucket();

        Bucket(Bucket const& rhs)
        requires std::is_copy_constructible_v<Value>;
        Bucket(Bucket&& rhs) noexcept(std::is_nothrow_move_constructible_v<Value>);

        Bucket& operator=(Bucket const& rhs)
        requires std::is_copy_constructible_v<Value>;
        Bucket& operator=(Bucket&& rhs);

        void set_filled(std::size_t hash, Value&& value);
        void exchange_value(Value& value);
        void set_empty();
        void set_end();

        bool is_filled() const {
            return (hash & FILLED_HASH_BIT) != 0;
        }
        bool is_empty() const;

        // Named storage avoids xclang's imported anonymous-union member IR failure.
        // Neither constructor nor destructor activates or destroys the Value.
        union ValueStorage {
            ValueStorage() {}
            ~ValueStorage() {}
            Value value;
        } storage;
        std::size_t hash;
    };

    using Buckets =
        std::vector<Bucket,
                    typename std::allocator_traits<Allocator>::template rebind_alloc<Bucket>>;
public:
    struct ConstIterator;
    using const_iterator = ConstIterator;

    struct ConstIterator {
        bool operator==(const_iterator const& rhs) const;
        bool operator!=(const_iterator const& rhs) const;

        const_iterator& operator++();
        const_iterator operator++(int);

        Value const& operator*() const;
        Value const* operator->() const;

        typename Buckets::const_iterator current{};
    };

    struct Iterator;
    using iterator = Iterator;

    struct Iterator {
        bool operator==(iterator const& rhs) const;
        bool operator!=(iterator const& rhs) const;

        iterator& operator++();
        iterator operator++(int);

        Value& operator*() const;
        Value* operator->() const;

        operator const_iterator() const;

        typename Buckets::iterator current{};
    };

    FlatHashTable(std::size_t bucketCount, GetKey const& keyExtractor, Hash const& hash,
                  Equals const& equal, Allocator const& alloc);
    FlatHashTable(FlatHashTable const&)
    requires(std::is_copy_constructible_v<GetKey> && std::is_copy_constructible_v<Hash> &&
             std::is_copy_constructible_v<Equals>)
    = default;
    FlatHashTable(FlatHashTable const& other, Allocator const& alloc)
    requires(std::is_copy_constructible_v<Value> && std::is_copy_constructible_v<GetKey> &&
             std::is_copy_constructible_v<Hash> && std::is_copy_constructible_v<Equals>)
        : buckets_(other.buckets_, alloc),
          filledCount_(other.filledCount_),
          getKey_(other.getKey_),
          hasher_(other.hasher_),
          equals_(other.equals_) {}
    FlatHashTable(FlatHashTable&& other)
        : buckets_(std::move(other.buckets_)),
          filledCount_(std::exchange(other.filledCount_, 0)),
          getKey_(std::move(other.getKey_)),
          hasher_(std::move(other.hasher_)),
          equals_(std::move(other.equals_)) {
        other.clear();
    }
    FlatHashTable(FlatHashTable&& other, Allocator const& alloc)
        : buckets_(std::move(other.buckets_), alloc),
          filledCount_(std::exchange(other.filledCount_, 0)),
          getKey_(std::move(other.getKey_)),
          hasher_(std::move(other.hasher_)),
          equals_(std::move(other.equals_)) {
        other.clear();
    }
    FlatHashTable& operator=(FlatHashTable const&)
    requires(std::is_copy_assignable_v<GetKey> && std::is_copy_assignable_v<Hash> &&
             std::is_copy_assignable_v<Equals>)
    = default;
    FlatHashTable& operator=(FlatHashTable&& other) {
        if (this == &other)
            return *this;
        buckets_ = std::move(other.buckets_);
        filledCount_ = std::exchange(other.filledCount_, 0);
        getKey_ = std::move(other.getKey_);
        hasher_ = std::move(other.hasher_);
        equals_ = std::move(other.equals_);
        other.clear();
        return *this;
    }

    iterator begin();
    iterator end();

    const_iterator begin() const;
    const_iterator end() const;

    bool empty() const noexcept;
    std::size_t size() const noexcept;
    void clear();

    std::pair<iterator, bool> insert(Value value);
    template <typename Factory>
    requires value_factory<Factory, Value>
    std::pair<iterator, bool> insert_with(Key const& key, Factory&& factory) {
        std::size_t hash = hasher_(key) | FILLED_HASH_BIT;
        auto position = find_prehashed_(key, hash);
        if (position != end())
            return {position, false};

        Value value(std::invoke(std::forward<Factory>(factory)));
        // Growth invalidates probe positions, but not the marked hash.
        if (buckets_.empty() || filledCount_ >= load_limit_(buckets_.size() - 1))
            check_capacity_(1);
        return insert_prehashed_(std::move(value), hash);
    }

    iterator erase(const_iterator pos);
    iterator erase(const_iterator first, const_iterator last);
    Value extract_value(const_iterator pos)
    requires std::is_move_constructible_v<Value>
    {
        Value value(std::move(buckets_[pos.current - buckets_.cbegin()].storage.value));
        erase(pos);
        return value;
    }

    template <typename LookupKey>
    requires hash_lookup<Hash, Equals, GetKey, Value, LookupKey>
    const_iterator find(LookupKey const& key) const;
    template <typename LookupKey>
    requires hash_lookup<Hash, Equals, GetKey, Value, LookupKey>
    iterator find(LookupKey const& key);

    void reserve(std::size_t capacity);
    Allocator get_allocator() const noexcept;
    Hash hash_function() const noexcept(std::is_nothrow_copy_constructible_v<Hash>) {
        return hasher_;
    }
    Equals key_eq() const noexcept(std::is_nothrow_copy_constructible_v<Equals>) {
        return equals_;
    }

    bool operator==(FlatHashTable const& rhs) const;
    bool operator!=(FlatHashTable const& rhs) const;
private:
    static constexpr std::size_t MIN_CAPACITY = 8;

    static constexpr std::size_t load_limit_(std::size_t buckets) noexcept {
        return buckets / 10 * 7 + buckets % 10 * 7 / 10;
    }

    // Scans for the next bucket value that is non-empty
    template <typename Position>
    static Position scan_(Position position) {
        while (position->is_empty())
            ++position;
        return position;
    }

    std::size_t hash_bucket_(std::size_t hash) const;
    std::size_t bucket_error_(std::size_t current, std::size_t target) const;
    void check_capacity_(std::size_t additionalCapacity);
    // Rebuilding unique resident values must neither rehash nor compare keys.
    template <bool unique = false>
    std::pair<iterator, bool> insert_prehashed_(Value&& value, std::size_t hash);
    template <typename LookupKey>
    requires key_match<Equals, GetKey, Value, LookupKey>
    iterator find_prehashed_(LookupKey const& key, std::size_t hash);
    template <typename Match>
    requires value_match<Match, Value>
    iterator find_prehashed_if_(std::size_t hash, Match&& match);

    Buckets buckets_;
    std::size_t filledCount_ = 0;

    [[no_unique_address]] GetKey getKey_;
    [[no_unique_address]] Hash hasher_;
    [[no_unique_address]] Equals equals_;
};

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::Bucket() {
    this->hash = EMPTY_HASH_VALUE;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::~Bucket() {
    if (is_filled())
        std::destroy_at(std::addressof(storage.value));
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::Bucket(Bucket const& rhs)
requires std::is_copy_constructible_v<Value>
{
    this->hash = rhs.hash;
    if (rhs.is_filled())
        std::construct_at(std::addressof(storage.value), rhs.storage.value);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::Bucket(Bucket&& rhs) noexcept(
    std::is_nothrow_move_constructible_v<Value>) {
    this->hash = rhs.hash;
    if (rhs.is_filled())
        std::construct_at(std::addressof(storage.value), std::move(rhs.storage.value));
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::operator=(
    Bucket const& rhs) -> Bucket&
requires std::is_copy_constructible_v<Value>
{
    if (this == &rhs)
        return *this;
    set_empty();
    if (rhs.is_filled())
        std::construct_at(std::addressof(storage.value), rhs.storage.value);
    hash = rhs.hash;
    return *this;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::operator=(Bucket&& rhs)
    -> Bucket& {
    if (this == &rhs)
        return *this;
    set_empty();
    if (rhs.is_filled())
        std::construct_at(std::addressof(storage.value), std::move(rhs.storage.value));
    hash = rhs.hash;
    return *this;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::set_filled(
    std::size_t hash, Value&& value) {
    if (is_filled())
        std::destroy_at(std::addressof(storage.value));
    std::construct_at(std::addressof(storage.value), std::move(value));
    this->hash = hash | FILLED_HASH_BIT;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::exchange_value(
    Value& value) {
    if constexpr (std::is_swappable_v<Value>) {
        using std::swap;
        swap(value, storage.value);
    } else {
        // Robin Hood displacement needs construction, not assignment. This also
        // supports nonassignable move-only keys and mapped values.
        Value displaced(std::move(storage.value));
        std::destroy_at(std::addressof(storage.value));
        std::construct_at(std::addressof(storage.value), std::move(value));
        std::destroy_at(std::addressof(value));
        std::construct_at(std::addressof(value), std::move(displaced));
    }
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::set_empty() {
    if (is_filled())
        std::destroy_at(std::addressof(storage.value));
    this->hash = EMPTY_HASH_VALUE;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::set_end() {
    if (is_filled())
        std::destroy_at(std::addressof(storage.value));
    this->hash = END_HASH_VALUE;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Bucket::is_empty() const {
    return this->hash == EMPTY_HASH_VALUE;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator==(
    const_iterator const& rhs) const {
    return current == rhs.current;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator!=(
    const_iterator const& rhs) const {
    return current != rhs.current;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator++()
    -> const_iterator& {
    current = scan_(++current);
    return *this;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator++(int)
    -> const_iterator {
    const_iterator copy(*this);
    operator++();
    return copy;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator*() const
    -> Value const& {
    return current->storage.value;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::ConstIterator::operator->() const
    -> Value const* {
    return std::addressof(**this);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator==(
    iterator const& rhs) const {
    return current == rhs.current;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator!=(
    iterator const& rhs) const {
    return current != rhs.current;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator++()
    -> iterator& {
    current = scan_(++current);
    return *this;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator++(int)
    -> iterator {
    iterator copy(*this);
    operator++();
    return copy;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator*() const
    -> Value& {
    return current->storage.value;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::operator->() const
    -> Value* {
    return std::addressof(**this);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::Iterator::
operator typename FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::const_iterator()
    const {
    return const_iterator{current};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::FlatHashTable(
    std::size_t bucketCount, GetKey const& keyExtractor, Hash const& hash, Equals const& equal,
    Allocator const& alloc)
    : buckets_(alloc),
      getKey_(keyExtractor),
      hasher_(hash),
      equals_(equal) {
    if (bucketCount != 0)
        check_capacity_(bucketCount);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::begin() -> iterator {
    if (buckets_.empty())
        return end();
    return iterator{scan_(buckets_.begin())};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::end() -> iterator {
    return iterator{buckets_.empty() ? buckets_.end() : std::prev(buckets_.end())};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::begin() const -> const_iterator {
    return buckets_.empty() ? end() : const_iterator{scan_(buckets_.begin())};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::end() const -> const_iterator {
    return const_iterator{buckets_.empty() ? buckets_.end() : std::prev(buckets_.end())};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::empty() const noexcept {
    return filledCount_ == 0;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
std::size_t FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::size() const noexcept {
    return filledCount_;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::clear() {
    if (buckets_.empty())
        return;

    for (std::size_t i = 0; i < buckets_.size() - 1; ++i)
        buckets_[i].set_empty();
    filledCount_ = 0;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::insert(Value value)
    -> std::pair<iterator, bool> {
    std::size_t hash = hasher_(getKey_(value)) | FILLED_HASH_BIT;
    // A duplicate must not reallocate: source ranges may borrow this table.
    if (buckets_.empty() || filledCount_ >= load_limit_(buckets_.size() - 1)) {
        auto position = find_prehashed_if_(hash, [&](Value& stored) {
            return equals_(getKey_(stored), getKey_(value));
        });
        if (position != end())
            return {position, false};
        check_capacity_(1);
    }
    return insert_prehashed_(std::move(value), hash);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
template <bool unique>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::insert_prehashed_(Value&& value,
                                                                                   std::size_t hash)
    -> std::pair<iterator, bool> {
    std::size_t targetBucket = hash_bucket_(hash);
    std::size_t currentBucket = targetBucket;
    std::size_t insertedBucket = npos;

    while (true) {
        auto& target = buckets_[currentBucket];
        if (target.is_filled()) {
            if constexpr (!unique) {
                // After the first displacement, every subsequent value came from
                // this table and is already known to be unique.
                if (target.hash == hash && insertedBucket == npos &&
                    equals_(getKey_(target.storage.value), getKey_(value)))
                    return std::make_pair(iterator{buckets_.begin() + currentBucket}, false);
            }

            std::size_t entryTargetBucket = hash_bucket_(target.hash);
            std::size_t entryError = bucket_error_(currentBucket, entryTargetBucket);
            std::size_t addError = bucket_error_(currentBucket, targetBucket);
            if (addError > entryError) {
                if (insertedBucket == npos)
                    insertedBucket = currentBucket;

                target.exchange_value(value);
                std::swap(hash, target.hash);
                targetBucket = entryTargetBucket;
            }
            currentBucket = hash_bucket_(currentBucket + 1);

        } else {
            target.set_filled(hash, std::move(value));
            ++filledCount_;
            if (insertedBucket == npos)
                insertedBucket = currentBucket;

            return std::make_pair(iterator{buckets_.begin() + insertedBucket}, true);
        }
    }
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::erase(const_iterator pos)
    -> iterator {
    auto const bucketIndex = static_cast<std::size_t>(pos.current - buckets_.begin());
    auto current = bucketIndex;
    while (true) {
        auto next = hash_bucket_(current + 1);
        auto& bucket = buckets_[next];
        if (!bucket.is_filled() || bucket_error_(next, bucket.hash) == 0)
            break;
        buckets_[current].set_filled(bucket.hash, std::move(bucket.storage.value));
        current = next;
    }
    buckets_[current].set_empty();
    --filledCount_;
    // A wrapped prefix is not the successor of the last physical bucket.
    if (bucketIndex == buckets_.size() - 2)
        return end();
    return iterator{scan_(buckets_.begin() + bucketIndex)};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::erase(const_iterator first,
                                                                       const_iterator last)
    -> iterator {
    if (first == last)
        return buckets_.empty() ? end()
                                : iterator{buckets_.begin() + (last.current - buckets_.cbegin())};

    auto const firstIndex = static_cast<std::size_t>(first.current - buckets_.begin());
    auto const lastIndex = static_cast<std::size_t>(last.current - buckets_.begin());
    auto resultIndex = lastIndex;

    // Clear the original interval before relocating anything. Repeated erasure
    // loses both interval boundaries when a cluster wraps through bucket zero.
    for (auto index = firstIndex; index != lastIndex; ++index) {
        if (buckets_[index].is_filled()) {
            buckets_[index].set_empty();
            --filledCount_;
        }
    }

    auto hole = firstIndex;
    auto current = hash_bucket_(lastIndex);
    while (current != firstIndex && buckets_[current].is_filled()) {
        auto& bucket = buckets_[current];
        auto const displacement = bucket_error_(current, bucket.hash);
        if (displacement == 0)
            break;
        // Robin Hood clusters have nondecreasing home buckets in cyclic order.
        // Holes before this value's home cannot be filled by later values either.
        while (hole != current &&
               (bucket_error_(current, hole) > displacement || buckets_[hole].is_filled()))
            hole = hash_bucket_(hole + 1);
        if (hole != current) {
            buckets_[hole].set_filled(bucket.hash, std::move(bucket.storage.value));
            bucket.set_empty();
            if (current == lastIndex)
                resultIndex = hole;
            hole = hash_bucket_(hole + 1);
        }
        current = hash_bucket_(current + 1);
    }
    return iterator{buckets_.begin() + resultIndex};
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
template <typename LookupKey>
requires hash_lookup<Hash, Equals, GetKey, Value, LookupKey>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::find(LookupKey const& key) const
    -> const_iterator {
    return const_cast<FlatHashTable&>(*this).find(key);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
template <typename LookupKey>
requires hash_lookup<Hash, Equals, GetKey, Value, LookupKey>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::find(LookupKey const& key)
    -> iterator {
    if (buckets_.empty())
        return end();
    return find_prehashed_(key, hasher_(key) | FILLED_HASH_BIT);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
template <typename LookupKey>
requires key_match<Equals, GetKey, Value, LookupKey>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::find_prehashed_(
    LookupKey const& key, std::size_t hash) -> iterator {
    return find_prehashed_if_(hash, [&](Value& stored) { return equals_(getKey_(stored), key); });
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
template <typename Match>
requires value_match<Match, Value>
auto FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::find_prehashed_if_(
    std::size_t hash, Match&& match) -> iterator {
    if (buckets_.empty())
        return end();

    std::size_t targetBucket = hash_bucket_(hash);
    std::size_t currentBucket = targetBucket;
    while (true) {
        auto& bucket = buckets_[currentBucket];
        if (bucket.is_filled()) {
            if (bucket.hash == hash && std::invoke(match, bucket.storage.value))
                return iterator{buckets_.begin() + currentBucket};

            std::size_t entryError = bucket_error_(currentBucket, bucket.hash);
            std::size_t findError = bucket_error_(currentBucket, targetBucket);

            if (findError > entryError)
                return end();

            currentBucket = hash_bucket_(currentBucket + 1);

        } else {
            return end();
        }
    }
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::reserve(std::size_t capacity) {
    if (capacity > filledCount_)
        check_capacity_(capacity - filledCount_);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
Allocator
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::get_allocator() const noexcept {
    return buckets_.get_allocator();
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::operator==(
    FlatHashTable const& rhs) const {
    if (size() != rhs.size())
        return false;

    auto i = begin();
    auto j = rhs.begin();
    auto e = end();

    while (i != e) {
        if (*i != *j)
            return false;
        ++i;
        ++j;
    }

    return true;
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
bool FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::operator!=(
    FlatHashTable const& rhs) const {
    return !operator==(rhs);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
std::size_t
FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::hash_bucket_(std::size_t hash) const {
    return hash & (buckets_.size() - 2);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
std::size_t FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::bucket_error_(
    std::size_t current, std::size_t target) const {
    return hash_bucket_(current - target);
}

template <typename Value, typename Key, typename GetKey, typename Hash, typename Equals,
          typename Allocator>
void FlatHashTable<Value, Key, GetKey, Hash, Equals, Allocator>::check_capacity_(
    std::size_t additionalCapacity) {
    if (additionalCapacity == 0)
        return;

    auto maximum = buckets_.max_size();
    auto maxBuckets = std::bit_floor(maximum == 0 ? 0 : maximum - 1);
    auto maxElements = load_limit_(maxBuckets);
    if (maxBuckets < MIN_CAPACITY || filledCount_ > maxElements ||
        additionalCapacity > maxElements - filledCount_) {
        Star::fatal_error("FlatHashTable capacity exceeds max_size", false);
        return;
    }

    auto required = filledCount_ + additionalCapacity;
    auto newSize = buckets_.empty() ? MIN_CAPACITY : buckets_.size() - 1;
    while (required > load_limit_(newSize))
        newSize *= 2;
    if (!buckets_.empty() && newSize == buckets_.size() - 1)
        return;

    // Allocate before changing the live table. The extra bucket terminates scans.
    Buckets oldBuckets(newSize + 1, buckets_.get_allocator());
    // Use allocator-provided spare capacity without another allocation.
    newSize = std::bit_floor(oldBuckets.capacity() - 1);
    oldBuckets.resize(newSize + 1);
    oldBuckets[newSize].set_end();
    buckets_.swap(oldBuckets);
    filledCount_ = 0;

    for (auto& entry : oldBuckets) {
        if (entry.is_filled())
            insert_prehashed_<true>(std::move(entry.storage.value), entry.hash);
    }
}
}  // namespace Star

export module star.flat_hash_table;

export namespace Star {
using ::Star::FlatHashTable;
using ::Star::transparent_hash_lookup;
using ::Star::flat_value_constructible;
using ::Star::flat_value_assignable;
}  // namespace Star
