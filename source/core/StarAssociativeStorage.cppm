export module star.associative_storage;

export namespace Star::associative_storage {

template <typename Storage, typename Key>
concept lookup = requires(Storage& storage, Key const& key) { storage.find(key); };

// Unavailable vocabulary is void; the adapters constrain the operations separately.
template <typename Storage>
struct Types {
    using key_compare = void;
    using value_compare = void;
    using Hasher = typename Storage::hasher;
    using key_equal = typename Storage::key_equal;
};

template <typename Storage>
requires requires {
    typename Storage::key_compare;
    typename Storage::value_compare;
}
struct Types<Storage> {
    using key_compare = typename Storage::key_compare;
    using value_compare = typename Storage::value_compare;
    using Hasher = void;
    using key_equal = void;
};

}  // namespace Star::associative_storage
