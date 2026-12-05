module;
import std;
import star.list;
import star.format;

namespace Star {

// Storage owns the opaque index/leaf representation and persistence policy.
// Loads, stores, root changes and leaf deletion preserve their checked errors;
// index deletion is deliberately infallible.  Next-leaf hooks may return no
// pointer and do nothing, leaving traversal to the index.
// Key/data reads may own their result or borrow it from the retained node.
// A leaf can be move-only. Returning false from leaf_shift leaves both leaves
// unchanged so the pending mutation can be stored without touching its sibling.
template <typename Storage>
concept btree_storage =
    requires(Storage& storage, typename Storage::Pointer pointer, typename Storage::Key key,
             typename Storage::Data data, typename Storage::Index& index,
             typename Storage::Index const& constIndex, typename Storage::Leaf& leaf,
             typename Storage::Leaf const& constLeaf, std::size_t i,
             std::optional<typename Storage::Pointer> next) {
        { storage.root_pointer() } -> std::same_as<typename Storage::Pointer>;
        { storage.root_is_leaf() } -> std::same_as<bool>;
        { storage.set_new_root(pointer, true) } -> std::same_as<std::expected<void, StarException>>;
        { storage.create_index(pointer) } -> std::same_as<typename Storage::Index>;
        {
            storage.load_index(pointer)
        } -> std::same_as<std::expected<typename Storage::Index, StarException>>;
        { storage.index_pointer_count(constIndex) } -> std::same_as<std::size_t>;
        { storage.index_pointer(constIndex, i) } -> std::same_as<typename Storage::Pointer>;
        { storage.index_update_pointer(index, i, pointer) } -> std::same_as<void>;
        requires std::same_as<
            std::remove_cvref_t<decltype(storage.index_key_before(constIndex, i))>,
            typename Storage::Key>;
        { storage.index_update_key_before(index, i, key) } -> std::same_as<void>;
        { storage.index_erase_before(index, i) } -> std::same_as<void>;
        { storage.index_insert_after(index, i, key, pointer) } -> std::same_as<void>;
        { storage.index_level(constIndex) } -> std::same_as<std::size_t>;
        { storage.set_index_level(index, i) } -> std::same_as<void>;
        { storage.index_needs_shift(index) } -> std::same_as<bool>;
        { storage.index_shift(index, key, index) } -> std::same_as<bool>;
        {
            storage.index_split(index)
        } -> std::same_as<std::optional<std::pair<typename Storage::Key, typename Storage::Index>>>;
        {
            storage.store_index(std::move(index))
        } -> std::same_as<std::expected<typename Storage::Pointer, StarException>>;
        { storage.delete_index(std::move(index)) } -> std::same_as<void>;
        { storage.create_leaf() } -> std::same_as<typename Storage::Leaf>;
        {
            storage.load_leaf(pointer)
        } -> std::same_as<std::expected<typename Storage::Leaf, StarException>>;
        { storage.leaf_element_count(constLeaf) } -> std::same_as<std::size_t>;
        requires std::same_as<std::remove_cvref_t<decltype(storage.leaf_key(constLeaf, i))>,
                              typename Storage::Key>;
        requires std::same_as<std::remove_cvref_t<decltype(storage.leaf_data(constLeaf, i))>,
                              typename Storage::Data>;
        { storage.leaf_insert(leaf, i, key, std::move(data)) } -> std::same_as<void>;
        { storage.leaf_erase(leaf, i) } -> std::same_as<void>;
        { storage.next_leaf(constLeaf) } -> std::same_as<std::optional<typename Storage::Pointer>>;
        { storage.set_next_leaf(leaf, next) } -> std::same_as<void>;
        { storage.set_next_leaf(leaf, pointer) } -> std::same_as<void>;
        { storage.leaf_needs_shift(leaf) } -> std::same_as<bool>;
        { storage.leaf_shift(leaf, leaf) } -> std::same_as<bool>;
        { storage.leaf_split(leaf) } -> std::same_as<std::optional<typename Storage::Leaf>>;
        {
            storage.store_leaf(std::move(leaf))
        } -> std::same_as<std::expected<typename Storage::Pointer, StarException>>;
        {
            storage.store_leaf(storage.create_leaf())
        } -> std::same_as<std::expected<typename Storage::Pointer, StarException>>;
        {
            storage.delete_leaf(std::move(leaf))
        } -> std::same_as<std::expected<void, StarException>>;
        { std::as_const(key) < std::as_const(key) } -> std::convertible_to<bool>;
        { pointer != storage.root_pointer() } -> std::convertible_to<bool>;
        { pointer != storage.index_pointer(constIndex, i) } -> std::convertible_to<bool>;
    } &&
    std::default_initializable<typename Storage::Key> &&
    std::default_initializable<typename Storage::Data> &&
    std::default_initializable<typename Storage::Pointer> &&
    std::default_initializable<typename Storage::Index> &&
    std::default_initializable<typename Storage::Leaf> && std::copyable<typename Storage::Key> &&
    std::copy_constructible<typename Storage::Data> && std::copyable<typename Storage::Pointer> &&
    std::copyable<typename Storage::Index> && std::movable<typename Storage::Leaf> &&
    (!std::same_as<typename Storage::Index, typename Storage::Leaf>);

// Callbacks are borrowed and invoked as lvalues, including mutable visitors.
template <typename Visitor, typename Key, typename Data>
concept btree_record_visitor = requires(Visitor& visitor, Key const& key, Data const& data) {
    { std::invoke(visitor, key, data) } -> std::same_as<std::expected<void, StarException>>;
};

template <typename ErrorHandler>
concept btree_error_handler = requires(ErrorHandler& error, ExceptionDiagnostic const& diagnostic) {
    {
        std::invoke(error, std::string_view{}, diagnostic)
    } -> std::same_as<std::expected<void, StarException>>;
};

template <typename Visitor, typename Index, typename Leaf>
concept btree_node_visitor = requires(Visitor& visitor, Index const& index, Leaf const& leaf) {
    { std::invoke(visitor, index) } -> std::same_as<std::expected<bool, StarException>>;
    { std::invoke(visitor, leaf) } -> std::same_as<std::expected<bool, StarException>>;
};

// B+ tree algorithms with an owned storage policy, not a public storage API.
template <btree_storage Storage>
class BTree {
public:
    using Key = typename Storage::Key;
    using Data = typename Storage::Data;
    using Pointer = typename Storage::Pointer;
    using Index = typename Storage::Index;
    using Leaf = typename Storage::Leaf;

    template <typename... Args>
    requires std::constructible_from<Storage, Args...>
    explicit BTree(std::in_place_t, Args&&... args) : storage_(std::forward<Args>(args)...) {}

    [[nodiscard]] std::expected<bool, StarException> contains(Key const& k);

    [[nodiscard]] std::expected<std::optional<Data>, StarException> find(Key const& k);

    // Range is inclusive on lower bound and exclusive on upper bound.
    [[nodiscard]] std::expected<List<std::pair<Key, Data>>, StarException> find(Key const& lower,
                                                                                Key const& upper);

    // Visitor returns expected<void, StarException> as visitor(key, data).
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<void, StarException> for_each(Key const& lower, Key const& upper,
                                                              Visitor&& visitor);

    // Visitor is called as visitor(key, data).
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<void, StarException> for_all(Visitor&& visitor);

    // Recover all key value pairs possible, reporting node errors during scan and
    // reading as much data as possible.  Visitor is called as visitor(key, data),
    // ErrorHandler returns expected<void, StarException> as
    // error(std::string_view, ExceptionDiagnostic const&).
    template <typename Visitor, typename ErrorHandler>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
             btree_error_handler<ErrorHandler>
    [[nodiscard]] std::expected<void, StarException> recover_all(Visitor&& visitor,
                                                                 ErrorHandler&& error);

    // Visitor is called either as visitor(Index const&) or visitor(Leaf const&).
    // False on an index prunes only its subtree. False on a leaf skips the
    // remaining leaf siblings under its lowest-level parent; ancestor siblings
    // continue. False is not a global stop signal. Errors always propagate.
    template <typename Visitor>
    requires btree_node_visitor<Visitor, typename Storage::Index, typename Storage::Leaf>
    [[nodiscard]] std::expected<void, StarException> for_all_nodes(Visitor&& visitor);

    // returns true if old value overwritten.
    [[nodiscard]] std::expected<bool, StarException> insert(Key k, Data data);

    // returns true if key was found.
    [[nodiscard]] std::expected<bool, StarException> erase(Key k);

    // Removes and returns the key/value pairs in the half-open range.
    // Uses separate mutations for each matching key.
    [[nodiscard]] std::expected<List<std::pair<Key, Data>>, StarException> erase(Key const& lower,
                                                                                 Key const& upper);

    [[nodiscard]] std::expected<std::uint64_t, StarException> index_count();
    [[nodiscard]] std::expected<std::uint64_t, StarException> leaf_count();
    [[nodiscard]] std::expected<std::uint64_t, StarException> record_count();

    [[nodiscard]] std::expected<std::uint32_t, StarException> index_levels();

    [[nodiscard]] std::expected<void, StarException> create_new_root();
private:
    struct DataElement {
        Key key;
        Data data;
    };

    struct DataCollector {
        [[nodiscard]] std::expected<void, StarException> operator()(Key const& k, Data const& d);

        List<std::pair<Key, Data>> list;
    };

    struct RecordCounter {
        [[nodiscard]] std::expected<bool, StarException> operator()(Index const& index);
        [[nodiscard]] std::expected<bool, StarException> operator()(Leaf const& leaf);

        BTree& parent;
        std::uint64_t count;
    };

    struct IndexCounter {
        [[nodiscard]] std::expected<bool, StarException> operator()(Index const& index);
        [[nodiscard]] std::expected<bool, StarException> operator()(Leaf const&);

        BTree& parent;
        std::uint64_t count;
    };

    struct LeafCounter {
        [[nodiscard]] std::expected<bool, StarException> operator()(Index const& index);
        [[nodiscard]] std::expected<bool, StarException> operator()(Leaf const&);

        BTree& parent;
        std::uint64_t count;
    };

    enum ModifyAction { InsertAction, EraseAction };

    enum ModifyState {
        LeafNeedsJoin,
        IndexNeedsJoin,
        LeafSplit,
        IndexSplit,
        LeafNeedsUpdate,
        IndexNeedsUpdate,
        Done
    };

    struct ModifyInfo {
        ModifyInfo(ModifyAction a, DataElement e);

        DataElement targetElement;
        ModifyAction action;
        bool found;
        ModifyState state;

        Key newKey;
        Pointer newPointer;
    };

    [[nodiscard]] std::expected<bool, StarException> contains_(Index const& index, Key const& k);
    [[nodiscard]] std::expected<bool, StarException> contains_(Leaf const& leaf, Key const& k);

    [[nodiscard]] std::expected<std::optional<Data>, StarException> find_(Index const& index,
                                                                          Key const& k);
    [[nodiscard]] std::expected<std::optional<Data>, StarException> find_(Leaf const& leaf,
                                                                          Key const& k);

    // Returns the highest key for the last leaf we have searched
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<Key, StarException> for_each_(Index const& index, Key const& lower,
                                                              Key const& upper, Visitor&& o);
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<Key, StarException> for_each_(Leaf const& leaf, Key const& lower,
                                                              Key const& upper, Visitor&& o);

    // Returns the highest key for the last leaf we have searched
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<Key, StarException> for_all_(Index const& index, Visitor&& o);
    template <typename Visitor>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
    [[nodiscard]] std::expected<Key, StarException> for_all_(Leaf const& leaf, Visitor&& o);

    template <typename Visitor, typename ErrorHandler>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
             btree_error_handler<ErrorHandler>
    [[nodiscard]] std::expected<void, StarException> recover_all_(Index const& index, Visitor&& o,
                                                                  ErrorHandler&& error);
    template <typename Visitor, typename ErrorHandler>
    requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
             btree_error_handler<ErrorHandler>
    [[nodiscard]] std::expected<void, StarException> recover_all_(Leaf const& leaf, Visitor&& o,
                                                                  ErrorHandler&& error);

    // Variable size values mean that merges can happen on inserts, so can't
    // split up into insert / erase methods
    [[nodiscard]] std::expected<void, StarException> modify_(Leaf& leafNode, ModifyInfo& info);
    [[nodiscard]] std::expected<void, StarException> modify_(Index& indexNode, ModifyInfo& info);
    [[nodiscard]] std::expected<bool, StarException> modify_(DataElement e, ModifyAction action);

    // Traverses Indexes down the tree on the left side to get the least valued
    // key that is pointed to by any leaf under this index.  Needed when joining.
    [[nodiscard]] std::expected<Key, StarException> leftmost_key_(Index const& index);

    template <typename Visitor>
    requires btree_node_visitor<Visitor, typename Storage::Index, typename Storage::Leaf>
    [[nodiscard]] std::expected<void, StarException> for_all_nodes_(Index const& index,
                                                                    Visitor&& visitor);

    std::pair<std::size_t, bool> leaf_lower_bound_(Leaf const& leaf, Key const& key);
    std::size_t index_upper_bound_(Index const& index, Key const& key);

    Storage storage_;
};

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::contains(Key const& k) {
    if (storage_.root_is_leaf()) {
        auto leaf = storage_.load_leaf(storage_.root_pointer());
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        return contains_(*leaf, k);
    } else {
        auto index = storage_.load_index(storage_.root_pointer());
        if (!index)
            return std::unexpected(std::move(index.error()));
        return contains_(*index, k);
    }
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::find(Key const& k)
    -> std::expected<std::optional<Data>, StarException> {
    if (storage_.root_is_leaf()) {
        auto leaf = storage_.load_leaf(storage_.root_pointer());
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        return find_(*leaf, k);
    } else {
        auto index = storage_.load_index(storage_.root_pointer());
        if (!index)
            return std::unexpected(std::move(index.error()));
        return find_(*index, k);
    }
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::find(Key const& lower, Key const& upper)
    -> std::expected<List<std::pair<Key, Data>>, StarException> {
    DataCollector collector;
    auto visited = for_each(lower, upper, collector);
    if (!visited)
        return std::unexpected(std::move(visited.error()));

    return std::move(collector.list);
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] std::expected<void, StarException>
BTree<Storage>::for_each(Key const& lower, Key const& upper, Visitor&& visitor) {
    if (storage_.root_is_leaf()) {
        auto rootLeaf = storage_.load_leaf(storage_.root_pointer());
        if (!rootLeaf)
            return std::unexpected(std::move(rootLeaf.error()));
        auto visited = for_each_((*rootLeaf), lower, upper, visitor);
        if (!visited)
            return std::unexpected(std::move(visited.error()));

    } else {
        auto rootIndex = storage_.load_index(storage_.root_pointer());
        if (!rootIndex)
            return std::unexpected(std::move(rootIndex.error()));
        auto visited = for_each_((*rootIndex), lower, upper, visitor);
        if (!visited)
            return std::unexpected(std::move(visited.error()));
    }
    return {};
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::for_all(Visitor&& visitor) {
    if (storage_.root_is_leaf()) {
        auto rootLeaf = storage_.load_leaf(storage_.root_pointer());
        if (!rootLeaf)
            return std::unexpected(std::move(rootLeaf.error()));
        auto visited = for_all_((*rootLeaf), visitor);
        if (!visited)
            return std::unexpected(std::move(visited.error()));

    } else {
        auto rootIndex = storage_.load_index(storage_.root_pointer());
        if (!rootIndex)
            return std::unexpected(std::move(rootIndex.error()));
        auto visited = for_all_((*rootIndex), visitor);
        if (!visited)
            return std::unexpected(std::move(visited.error()));
    }
    return {};
}

template <btree_storage Storage>
template <typename Visitor, typename ErrorHandler>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
         btree_error_handler<ErrorHandler>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::recover_all(Visitor&& visitor,
                                                                             ErrorHandler&& error) {
    if (storage_.root_is_leaf()) {
        auto node = storage_.load_leaf(storage_.root_pointer());
        if (!node) {
            ExceptionDiagnostic const diagnostic(node.error());
            return std::invoke(error, std::string_view("Error loading root index or leaf node"),
                               diagnostic);
        }
        return recover_all_(*node, visitor, error);
    }
    auto node = storage_.load_index(storage_.root_pointer());
    if (!node) {
        ExceptionDiagnostic const diagnostic(node.error());
        return std::invoke(error, std::string_view("Error loading root index or leaf node"),
                           diagnostic);
    }
    return recover_all_(*node, visitor, error);
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_node_visitor<Visitor, typename Storage::Index, typename Storage::Leaf>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::for_all_nodes(Visitor&& visitor) {
    if (storage_.root_is_leaf()) {
        auto leaf = storage_.load_leaf(storage_.root_pointer());
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        if (auto visited = std::invoke(visitor, std::as_const(*leaf)); !visited)
            return std::unexpected(std::move(visited.error()));
    } else {
        auto index = storage_.load_index(storage_.root_pointer());
        if (!index)
            return std::unexpected(std::move(index.error()));
        return for_all_nodes_(*index, visitor);
    }
    return {};
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::insert(Key k, Data data) {
    return modify_(DataElement{std::move(k), std::move(data)}, InsertAction);
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::erase(Key k) {
    return modify_(DataElement{std::move(k), Data()}, EraseAction);
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::erase(Key const& lower, Key const& upper)
    -> std::expected<List<std::pair<Key, Data>>, StarException> {
    DataCollector collector;
    auto visited = for_each(lower, upper, collector);
    if (!visited)
        return std::unexpected(std::move(visited.error()));

    for (auto const& elem : collector.list) {
        auto erased = erase(elem.first);
        if (!erased)
            return std::unexpected(std::move(erased.error()));
    }

    return std::move(collector.list);
}

template <btree_storage Storage>
[[nodiscard]] std::expected<std::uint64_t, StarException> BTree<Storage>::index_count() {
    IndexCounter counter = {*this, 0};
    auto visited = for_all_nodes(counter);
    if (!visited)
        return std::unexpected(std::move(visited.error()));

    return counter.count;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<std::uint64_t, StarException> BTree<Storage>::leaf_count() {
    LeafCounter counter = {*this, 0};
    auto visited = for_all_nodes(counter);
    if (!visited)
        return std::unexpected(std::move(visited.error()));

    return counter.count;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<std::uint64_t, StarException> BTree<Storage>::record_count() {
    RecordCounter counter = {*this, 0};
    auto visited = for_all_nodes(counter);
    if (!visited)
        return std::unexpected(std::move(visited.error()));

    return counter.count;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<std::uint32_t, StarException> BTree<Storage>::index_levels() {
    if (storage_.root_is_leaf()) {
        return 0;
    } else {
        auto rootIndex = storage_.load_index(storage_.root_pointer());
        if (!rootIndex)
            return std::unexpected(std::move(rootIndex.error()));
        return storage_.index_level((*rootIndex)) + 1;
    }
}

template <btree_storage Storage>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::create_new_root() {
    auto rootPointer = storage_.store_leaf(storage_.create_leaf());
    if (!rootPointer)
        return std::unexpected(std::move(rootPointer.error()));
    return storage_.set_new_root(*rootPointer, true);
}

template <btree_storage Storage>
[[nodiscard]] std::expected<void, StarException>
BTree<Storage>::DataCollector::operator()(Key const& k, Data const& d) {
    list.push_back({k, d});
    return {};
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::RecordCounter::operator()(Index const&) {
    return true;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::RecordCounter::operator()(Leaf const& leaf) {
    count += parent.storage_.leaf_element_count(leaf);
    return true;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::IndexCounter::operator()(Index const& index) {
    ++count;
    if (parent.storage_.index_level(index) == 0) {
        return false;
    } else {
        return true;
    }
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::IndexCounter::operator()(Leaf const&) {
    return false;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::LeafCounter::operator()(Index const& index) {
    if (parent.storage_.index_level(index) == 0) {

        count += parent.storage_.index_pointer_count(index);
        return false;
    } else {

        return true;
    }
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException>
BTree<Storage>::LeafCounter::operator()(Leaf const&) {
    ++count;
    return false;
}

template <btree_storage Storage>
BTree<Storage>::ModifyInfo::ModifyInfo(ModifyAction a, DataElement e)
    : targetElement(std::move(e)),
      action(a) {
    found = false;
    state = Done;
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::contains_(Index const& index,
                                                                           Key const& k) {
    std::size_t i = index_upper_bound_(index, k);
    if (storage_.index_level(index) == 0) {
        auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        return contains_(*leaf, k);
    } else {
        auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
        if (!childIndex)
            return std::unexpected(std::move(childIndex.error()));
        return contains_(*childIndex, k);
    }
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::contains_(Leaf const& leaf,
                                                                           Key const& k) {
    return leaf_lower_bound_(leaf, k).second;
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::find_(Index const& index, Key const& k)
    -> std::expected<std::optional<Data>, StarException> {
    std::size_t i = index_upper_bound_(index, k);
    if (storage_.index_level(index) == 0) {
        auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        return find_(*leaf, k);
    } else {
        auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
        if (!childIndex)
            return std::unexpected(std::move(childIndex.error()));
        return find_(*childIndex, k);
    }
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::find_(Leaf const& leaf, Key const& k)
    -> std::expected<std::optional<Data>, StarException> {
    std::pair<std::size_t, bool> res = leaf_lower_bound_(leaf, k);
    if (res.second) {
        return std::optional<Data>(std::in_place, storage_.leaf_data(leaf, res.first));
    } else {
        return {};
    }
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] auto BTree<Storage>::for_each_(Index const& index, Key const& lower, Key const& upper,
                                             Visitor&& o) -> std::expected<Key, StarException> {
    std::size_t i = index_upper_bound_(index, lower);
    Key lastKey;

    if (storage_.index_level(index) == 0) {
        auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        auto visited = for_each_((*leaf), lower, upper, o);
        if (!visited)
            return std::unexpected(std::move(visited.error()));
        lastKey = std::move(*visited);
    } else {
        auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
        if (!childIndex)
            return std::unexpected(std::move(childIndex.error()));
        auto visited = for_each_((*childIndex), lower, upper, o);
        if (!visited)
            return std::unexpected(std::move(visited.error()));
        lastKey = std::move(*visited);
    }

    if (!(lastKey < upper)) {
        return lastKey;
    }

    while (i < storage_.index_pointer_count(index) - 1) {

        ++i;

        // We're visiting the right side of the key, so if lastKey >=
        // index_key_before(index, i), we have already visited this node via next_leaf
        // pointers, so skip it.
        if (!(lastKey < storage_.index_key_before(index, i))) {
            continue;
        }

        if (storage_.index_level(index) == 0) {
            auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
            if (!leaf)
                return std::unexpected(std::move(leaf.error()));
            auto visited = for_each_((*leaf), lower, upper, o);
            if (!visited)
                return std::unexpected(std::move(visited.error()));
            lastKey = std::move(*visited);
        } else {
            auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
            if (!childIndex)
                return std::unexpected(std::move(childIndex.error()));
            auto visited = for_each_((*childIndex), lower, upper, o);
            if (!visited)
                return std::unexpected(std::move(visited.error()));
            lastKey = std::move(*visited);
        }

        if (!(lastKey < upper)) {
            break;
        }
    }

    return lastKey;
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] auto BTree<Storage>::for_each_(Leaf const& leaf, Key const& lower, Key const& upper,
                                             Visitor&& o) -> std::expected<Key, StarException> {
    if (storage_.leaf_element_count(leaf) == 0) {
        return Key();
    }

    std::size_t lowerIndex = leaf_lower_bound_(leaf, lower).first;

    for (std::size_t i = lowerIndex; i != storage_.leaf_element_count(leaf); ++i) {

        decltype(auto) currentKey = storage_.leaf_key(leaf, i);
        auto const& key = currentKey;
        if (!(key < lower)) {

            if (key < upper) {
                auto const& data = storage_.leaf_data(leaf, i);
                if (auto visited = std::invoke(o, key, data); !visited)
                    return std::unexpected(std::move(visited.error()));
            } else {
                return Key(std::forward<decltype(currentKey)>(currentKey));
            }
        }
    }

    if (auto nextLeafPointer = storage_.next_leaf(leaf)) {
        auto nextLeaf = storage_.load_leaf(*nextLeafPointer);
        if (!nextLeaf)
            return std::unexpected(std::move(nextLeaf.error()));
        return for_each_(*nextLeaf, lower, upper, o);
    } else {
        return storage_.leaf_key(leaf, storage_.leaf_element_count(leaf) - 1);
    }
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] auto BTree<Storage>::for_all_(Index const& index, Visitor&& o)
    -> std::expected<Key, StarException> {
    Key lastKey;
    for (std::size_t i = 0; i < storage_.index_pointer_count(index); ++i) {

        // If we're to the right of a given key, but lastKey >= this key, then we
        // must have already visited this node via next_leaf pointers, so we can
        // skip it.
        if (i > 0 && !(lastKey < storage_.index_key_before(index, i))) {
            continue;
        }

        if (storage_.index_level(index) == 0) {
            auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
            if (!leaf)
                return std::unexpected(std::move(leaf.error()));
            auto visited = for_all_((*leaf), o);
            if (!visited)
                return std::unexpected(std::move(visited.error()));
            lastKey = std::move(*visited);
        } else {
            auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
            if (!childIndex)
                return std::unexpected(std::move(childIndex.error()));
            auto visited = for_all_((*childIndex), o);
            if (!visited)
                return std::unexpected(std::move(visited.error()));
            lastKey = std::move(*visited);
        }
    }

    return lastKey;
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data>
[[nodiscard]] auto BTree<Storage>::for_all_(Leaf const& leaf, Visitor&& o)
    -> std::expected<Key, StarException> {
    if (storage_.leaf_element_count(leaf) == 0) {
        return Key();
    }

    for (std::size_t i = 0; i != storage_.leaf_element_count(leaf); ++i) {

        auto const& key = storage_.leaf_key(leaf, i);
        auto const& data = storage_.leaf_data(leaf, i);
        if (auto visited = std::invoke(o, key, data); !visited)
            return std::unexpected(std::move(visited.error()));
    }

    if (auto nextLeafPointer = storage_.next_leaf(leaf)) {
        auto nextLeaf = storage_.load_leaf(*nextLeafPointer);
        if (!nextLeaf)
            return std::unexpected(std::move(nextLeaf.error()));
        return for_all_(*nextLeaf, o);
    } else {
        return storage_.leaf_key(leaf, storage_.leaf_element_count(leaf) - 1);
    }
}

template <btree_storage Storage>
template <typename Visitor, typename ErrorHandler>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
         btree_error_handler<ErrorHandler>
[[nodiscard]] std::expected<void, StarException>
BTree<Storage>::recover_all_(Index const& index, Visitor&& visitor, ErrorHandler&& error) {
    for (std::size_t i = 0; i < storage_.index_pointer_count(index); ++i) {
        if (storage_.index_level(index) == 0) {
            auto node = storage_.load_leaf(storage_.index_pointer(index, i));
            if (!node) {
                ExceptionDiagnostic const diagnostic(node.error());
                auto reported =
                    std::invoke(error, std::string_view("Error loading leaf node"), diagnostic);
                if (!reported)
                    return std::unexpected(std::move(reported.error()));
                continue;
            }
            auto recovered = recover_all_(*node, visitor, error);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));
        } else {
            auto node = storage_.load_index(storage_.index_pointer(index, i));
            if (!node) {
                ExceptionDiagnostic const diagnostic(node.error());
                auto reported =
                    std::invoke(error, std::string_view("Error loading index node"), diagnostic);
                if (!reported)
                    return std::unexpected(std::move(reported.error()));
                continue;
            }
            auto recovered = recover_all_(*node, visitor, error);
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));
        }
    }
    return {};
}

template <btree_storage Storage>
template <typename Visitor, typename ErrorHandler>
requires btree_record_visitor<Visitor, typename Storage::Key, typename Storage::Data> &&
         btree_error_handler<ErrorHandler>
[[nodiscard]] std::expected<void, StarException>
BTree<Storage>::recover_all_(Leaf const& leaf, Visitor&& visitor, ErrorHandler&& error) {
    for (std::size_t i = 0; i != storage_.leaf_element_count(leaf); ++i) {
        auto const& key = storage_.leaf_key(leaf, i);
        auto const& data = storage_.leaf_data(leaf, i);
        auto visited = std::invoke(visitor, key, data);
        if (!visited) {
            ExceptionDiagnostic const diagnostic(visited.error());
            return std::invoke(error, std::string_view("Error reading leaf node"), diagnostic);
        }
    }
    return {};
}

template <btree_storage Storage>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::modify_(Leaf& leafNode,
                                                                         ModifyInfo& info) {
    info.state = Done;

    std::pair<std::size_t, bool> res = leaf_lower_bound_(leafNode, info.targetElement.key);
    std::size_t i = res.first;
    if (res.second) {

        info.found = true;
        storage_.leaf_erase(leafNode, i);
    }

    // No change necessary.
    if (info.action == EraseAction && !info.found) {
        return {};
    }

    if (info.action == InsertAction) {
        storage_.leaf_insert(leafNode, i, info.targetElement.key,
                             std::move(info.targetElement.data));
    }

    auto splitResult = storage_.leaf_split(leafNode);
    if (splitResult) {

        storage_.set_next_leaf(*splitResult, storage_.next_leaf(leafNode));
        info.newKey = storage_.leaf_key(*splitResult, 0);
        auto storedLeaf = storage_.store_leaf(std::move(*splitResult));
        if (!storedLeaf)
            return std::unexpected(std::move(storedLeaf.error()));
        info.newPointer = std::move(*storedLeaf);

        storage_.set_next_leaf(leafNode, info.newPointer);
        info.state = LeafSplit;
    } else {
        if (storage_.leaf_needs_shift(leafNode)) {

            info.state = LeafNeedsJoin;
        } else {

            info.state = LeafNeedsUpdate;
        }
    }
    return {};
}

template <btree_storage Storage>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::modify_(Index& indexNode,
                                                                         ModifyInfo& info) {
    std::size_t i = index_upper_bound_(indexNode, info.targetElement.key);
    Pointer nextPointer = storage_.index_pointer(indexNode, i);

    Leaf lowerLeaf;
    Index lowerIndex;
    if (storage_.index_level(indexNode) == 0) {

        auto loadedLeaf = storage_.load_leaf(nextPointer);
        if (!loadedLeaf)
            return std::unexpected(std::move(loadedLeaf.error()));
        lowerLeaf = std::move(*loadedLeaf);
        auto modified = modify_(lowerLeaf, info);
        if (!modified)
            return std::unexpected(std::move(modified.error()));

    } else {

        auto loadedIndex = storage_.load_index(nextPointer);
        if (!loadedIndex)
            return std::unexpected(std::move(loadedIndex.error()));
        lowerIndex = std::move(*loadedIndex);
        auto modified = modify_(lowerIndex, info);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
    }

    if (info.state == Done) {
        return {};
    }

    bool selfUpdated = false;

    std::size_t left = 0;
    std::size_t right = 0;
    if (i != 0 && i == storage_.index_pointer_count(indexNode) - 1) {

        left = i - 1;
        right = i;
    } else {

        left = i;
        right = i + 1;
    }

    if (info.state == LeafNeedsJoin) {

        if (storage_.index_pointer_count(indexNode) < 2) {

            // Don't have enough leaves to join, just do the pending update.
            info.state = LeafNeedsUpdate;
        } else {

            auto siblingLeaf =
                storage_.load_leaf(storage_.index_pointer(indexNode, left == i ? right : left));
            if (!siblingLeaf)
                return std::unexpected(std::move(siblingLeaf.error()));

            Leaf& leftLeaf = left == i ? lowerLeaf : *siblingLeaf;
            Leaf& rightLeaf = left == i ? *siblingLeaf : lowerLeaf;

            if (!storage_.leaf_shift(leftLeaf, rightLeaf)) {

                // Leaves not modified, just do the pending update.
                info.state = LeafNeedsUpdate;
            } else {
                if (storage_.leaf_element_count(rightLeaf) == 0) {

                    // Leaves merged.
                    storage_.set_next_leaf(leftLeaf, storage_.next_leaf(rightLeaf));
                    auto deletedLeaf = storage_.delete_leaf(std::move(rightLeaf));
                    if (!deletedLeaf)
                        return std::unexpected(std::move(deletedLeaf.error()));

                    // Replace two sibling pointer elements with one pointing to merged
                    // leaf.
                    if (left != 0) {
                        storage_.index_update_key_before(indexNode, left,
                                                         storage_.leaf_key(leftLeaf, 0));
                    }

                    auto storedLeftLeaf = storage_.store_leaf(std::move(leftLeaf));
                    if (!storedLeftLeaf)
                        return std::unexpected(std::move(storedLeftLeaf.error()));
                    storage_.index_update_pointer(indexNode, left, (*storedLeftLeaf));
                    storage_.index_erase_before(indexNode, right);

                    selfUpdated = true;
                } else {

                    // Leaves shifted.
                    auto storedLeftLeaf = storage_.store_leaf(std::move(leftLeaf));
                    if (!storedLeftLeaf)
                        return std::unexpected(std::move(storedLeftLeaf.error()));
                    storage_.index_update_pointer(indexNode, left, (*storedLeftLeaf));

                    // Right leaf first key changes on shift, so always need to update
                    // left index node.
                    storage_.index_update_key_before(indexNode, right,
                                                     storage_.leaf_key(rightLeaf, 0));

                    auto storedRightLeaf = storage_.store_leaf(std::move(rightLeaf));
                    if (!storedRightLeaf)
                        return std::unexpected(std::move(storedRightLeaf.error()));
                    storage_.index_update_pointer(indexNode, right, (*storedRightLeaf));

                    selfUpdated = true;
                }
            }
        }
    }

    if (info.state == IndexNeedsJoin) {

        if (storage_.index_pointer_count(indexNode) < 2) {

            // Don't have enough indexes to join, just do the pending update.
            info.state = IndexNeedsUpdate;
        } else {

            auto siblingIndex =
                storage_.load_index(storage_.index_pointer(indexNode, left == i ? right : left));
            if (!siblingIndex)
                return std::unexpected(std::move(siblingIndex.error()));

            Index& leftIndex = left == i ? lowerIndex : *siblingIndex;
            Index& rightIndex = left == i ? *siblingIndex : lowerIndex;

            auto rightKey = leftmost_key_(rightIndex);
            if (!rightKey)
                return std::unexpected(std::move(rightKey.error()));
            if (!storage_.index_shift(leftIndex, (*rightKey), rightIndex)) {

                // Indexes not modified, just do the pending update.
                info.state = IndexNeedsUpdate;
            } else {
                if (storage_.index_pointer_count(rightIndex) == 0) {

                    // Indexes merged.
                    storage_.delete_index(std::move(rightIndex));

                    // Replace two sibling pointer elements with one pointing to merged
                    // index.
                    if (left != 0) {
                        auto leftKey = leftmost_key_(leftIndex);
                        if (!leftKey)
                            return std::unexpected(std::move(leftKey.error()));
                        storage_.index_update_key_before(indexNode, left, (*leftKey));
                    }

                    auto storedLeftIndex = storage_.store_index(std::move(leftIndex));
                    if (!storedLeftIndex)
                        return std::unexpected(std::move(storedLeftIndex.error()));
                    storage_.index_update_pointer(indexNode, left, (*storedLeftIndex));
                    storage_.index_erase_before(indexNode, right);

                    selfUpdated = true;
                } else {

                    // Indexes shifted.
                    auto storedLeftIndex = storage_.store_index(std::move(leftIndex));
                    if (!storedLeftIndex)
                        return std::unexpected(std::move(storedLeftIndex.error()));
                    storage_.index_update_pointer(indexNode, left, (*storedLeftIndex));

                    // Right index first key changes on shift, so always need to update
                    // right index node.
                    auto rightKey = leftmost_key_(rightIndex);
                    if (!rightKey)
                        return std::unexpected(std::move(rightKey.error()));
                    Key keyForRight = std::move(*rightKey);
                    auto storedRightIndex = storage_.store_index(std::move(rightIndex));
                    if (!storedRightIndex)
                        return std::unexpected(std::move(storedRightIndex.error()));
                    storage_.index_update_pointer(indexNode, right, (*storedRightIndex));
                    storage_.index_update_key_before(indexNode, right, keyForRight);

                    selfUpdated = true;
                }
            }
        }
    }

    if (info.state == LeafSplit) {

        auto storedLeaf = storage_.store_leaf(std::move(lowerLeaf));
        if (!storedLeaf)
            return std::unexpected(std::move(storedLeaf.error()));
        storage_.index_update_pointer(indexNode, i, (*storedLeaf));
        storage_.index_insert_after(indexNode, i, info.newKey, info.newPointer);
        selfUpdated = true;
    }

    if (info.state == IndexSplit) {

        auto storedIndex = storage_.store_index(std::move(lowerIndex));
        if (!storedIndex)
            return std::unexpected(std::move(storedIndex.error()));
        storage_.index_update_pointer(indexNode, i, (*storedIndex));
        storage_.index_insert_after(indexNode, i, info.newKey, info.newPointer);
        selfUpdated = true;
    }

    if (info.state == LeafNeedsUpdate) {

        auto storedLeaf = storage_.store_leaf(std::move(lowerLeaf));
        if (!storedLeaf)
            return std::unexpected(std::move(storedLeaf.error()));
        Pointer lowerLeafPointer = std::move(*storedLeaf);
        if (lowerLeafPointer != storage_.index_pointer(indexNode, i)) {

            storage_.index_update_pointer(indexNode, i, lowerLeafPointer);
            selfUpdated = true;
        }
    }

    if (info.state == IndexNeedsUpdate) {

        auto storedIndex = storage_.store_index(std::move(lowerIndex));
        if (!storedIndex)
            return std::unexpected(std::move(storedIndex.error()));
        Pointer lowerIndexPointer = std::move(*storedIndex);
        if (lowerIndexPointer != storage_.index_pointer(indexNode, i)) {

            storage_.index_update_pointer(indexNode, i, lowerIndexPointer);
            selfUpdated = true;
        }
    }

    auto splitResult = storage_.index_split(indexNode);
    if (splitResult) {

        info.newKey = splitResult->first;
        auto storedIndex = storage_.store_index(std::move(*splitResult).second);
        if (!storedIndex)
            return std::unexpected(std::move(storedIndex.error()));
        info.newPointer = std::move(*storedIndex);
        info.state = IndexSplit;
        selfUpdated = true;
    } else {
        if (storage_.index_needs_shift(indexNode)) {

            info.state = IndexNeedsJoin;
        } else {
            if (selfUpdated) {

                info.state = IndexNeedsUpdate;
            } else {

                info.state = Done;
            }
        }
    }
    return {};
}

template <btree_storage Storage>
[[nodiscard]] std::expected<bool, StarException> BTree<Storage>::modify_(DataElement e,
                                                                         ModifyAction action) {
    ModifyInfo info(action, std::move(e));

    Leaf lowerLeaf;
    Index lowerIndex;
    if (storage_.root_is_leaf()) {

        auto loadedLeaf = storage_.load_leaf(storage_.root_pointer());
        if (!loadedLeaf)
            return std::unexpected(std::move(loadedLeaf.error()));
        lowerLeaf = std::move(*loadedLeaf);
        auto modified = modify_(lowerLeaf, info);
        if (!modified)
            return std::unexpected(std::move(modified.error()));

    } else {

        auto loadedIndex = storage_.load_index(storage_.root_pointer());
        if (!loadedIndex)
            return std::unexpected(std::move(loadedIndex.error()));
        lowerIndex = std::move(*loadedIndex);
        auto modified = modify_(lowerIndex, info);
        if (!modified)
            return std::unexpected(std::move(modified.error()));
    }

    if (info.state == IndexNeedsJoin) {

        if (storage_.index_pointer_count(lowerIndex) == 1) {

            // If root index has single pointer, then make that the new root.

            // release index first (to support the common use case of delaying
            // removes until set_new_root)
            Pointer pointer = storage_.index_pointer(lowerIndex, 0);
            std::size_t level = storage_.index_level(lowerIndex);
            storage_.delete_index(std::move(lowerIndex));
            auto rootChanged = storage_.set_new_root(pointer, level == 0);
            if (!rootChanged)
                return std::unexpected(std::move(rootChanged.error()));

        } else {

            // Else just update.
            info.state = IndexNeedsUpdate;
        }
    }

    if (info.state == LeafNeedsJoin) {

        // Ignore NeedsJoin on LeafNode root, just update.
        info.state = LeafNeedsUpdate;
    }

    if (info.state == LeafSplit || info.state == IndexSplit) {

        Index newRoot;
        if (info.state == IndexSplit) {

            auto rootIndexLevel = storage_.index_level(lowerIndex) + 1;
            auto storedIndex = storage_.store_index(std::move(lowerIndex));
            if (!storedIndex)
                return std::unexpected(std::move(storedIndex.error()));
            newRoot = storage_.create_index((*storedIndex));
            storage_.set_index_level(newRoot, rootIndexLevel);
        } else {

            auto storedLeaf = storage_.store_leaf(std::move(lowerLeaf));
            if (!storedLeaf)
                return std::unexpected(std::move(storedLeaf.error()));
            newRoot = storage_.create_index((*storedLeaf));
            storage_.set_index_level(newRoot, 0);
        }
        storage_.index_insert_after(newRoot, 0, info.newKey, info.newPointer);
        auto storedRoot = storage_.store_index(std::move(newRoot));
        if (!storedRoot)
            return std::unexpected(std::move(storedRoot.error()));
        auto rootChanged = storage_.set_new_root((*storedRoot), false);
        if (!rootChanged)
            return std::unexpected(std::move(rootChanged.error()));
    }

    if (info.state == IndexNeedsUpdate) {

        auto storedIndex = storage_.store_index(std::move(lowerIndex));
        if (!storedIndex)
            return std::unexpected(std::move(storedIndex.error()));
        Pointer newRootPointer = std::move(*storedIndex);
        if (newRootPointer != storage_.root_pointer()) {
            auto rootChanged = storage_.set_new_root(newRootPointer, false);
            if (!rootChanged)
                return std::unexpected(std::move(rootChanged.error()));
        }
    }

    if (info.state == LeafNeedsUpdate) {

        auto storedLeaf = storage_.store_leaf(std::move(lowerLeaf));
        if (!storedLeaf)
            return std::unexpected(std::move(storedLeaf.error()));
        Pointer newRootPointer = std::move(*storedLeaf);
        if (newRootPointer != storage_.root_pointer()) {
            auto rootChanged = storage_.set_new_root(newRootPointer, true);
            if (!rootChanged)
                return std::unexpected(std::move(rootChanged.error()));
        }
    }

    return info.found;
}

template <btree_storage Storage>
[[nodiscard]] auto BTree<Storage>::leftmost_key_(Index const& index)
    -> std::expected<Key, StarException> {
    if (storage_.index_level(index) == 0) {

        auto leaf = storage_.load_leaf(storage_.index_pointer(index, 0));
        if (!leaf)
            return std::unexpected(std::move(leaf.error()));
        return storage_.leaf_key(*leaf, 0);
    } else {

        auto childIndex = storage_.load_index(storage_.index_pointer(index, 0));
        if (!childIndex)
            return std::unexpected(std::move(childIndex.error()));
        return leftmost_key_(*childIndex);
    }
}

template <btree_storage Storage>
template <typename Visitor>
requires btree_node_visitor<Visitor, typename Storage::Index, typename Storage::Leaf>
[[nodiscard]] std::expected<void, StarException> BTree<Storage>::for_all_nodes_(Index const& index,
                                                                                Visitor&& visitor) {
    auto visited = std::invoke(visitor, index);
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    if (!(*visited)) {
        return {};
    }

    for (std::size_t i = 0; i < storage_.index_pointer_count(index); ++i) {

        if (storage_.index_level(index) != 0) {

            auto childIndex = storage_.load_index(storage_.index_pointer(index, i));
            if (!childIndex)
                return std::unexpected(std::move(childIndex.error()));
            auto visitedChild = for_all_nodes_((*childIndex), visitor);
            if (!visitedChild)
                return std::unexpected(std::move(visitedChild.error()));

        } else {

            auto leaf = storage_.load_leaf(storage_.index_pointer(index, i));
            if (!leaf)
                return std::unexpected(std::move(leaf.error()));
            auto visitedLeaf = std::invoke(visitor, std::as_const(*leaf));
            if (!visitedLeaf)
                return std::unexpected(std::move(visitedLeaf.error()));
            if (!(*visitedLeaf)) {
                return {};
            }
        }
    }
    return {};
}

template <btree_storage Storage>
std::pair<std::size_t, bool> BTree<Storage>::leaf_lower_bound_(Leaf const& leaf, Key const& key) {
    auto const size = storage_.leaf_element_count(leaf);
    auto indices = std::views::iota(std::size_t{0}, size);
    auto found = std::ranges::lower_bound(
        indices, key, [](Key const& left, Key const& right) { return left < right; },
        [&](std::size_t i) -> decltype(auto) { return storage_.leaf_key(leaf, i); });
    auto const position = static_cast<std::size_t>(found - indices.begin());
    return {position, position < size && !(key < storage_.leaf_key(leaf, position))};
}

template <btree_storage Storage>
std::size_t BTree<Storage>::index_upper_bound_(Index const& index, Key const& key) {
    auto const size = storage_.index_pointer_count(index);
    if (size == 0)
        return 0;

    // Explicit < preserves the storage contract without totally_ordered keys.
    auto indices = std::views::iota(std::size_t{1}, size);
    auto found = std::ranges::upper_bound(
        indices, key, [](Key const& left, Key const& right) { return left < right; },
        [&](std::size_t i) -> decltype(auto) { return storage_.index_key_before(index, i); });
    return static_cast<std::size_t>(found - indices.begin());
}

}  // namespace Star

export module star.btree;

export namespace Star {
using ::Star::BTree;
using ::Star::btree_storage;
using ::Star::btree_record_visitor;
using ::Star::btree_error_handler;
using ::Star::btree_node_visitor;
}  // namespace Star
