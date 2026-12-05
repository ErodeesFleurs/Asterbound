#include <stdio.h>

import std;
import star.string;
import star.list;
import star.io_device;
import star.memory;
import star.format;
import star.set;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.data_stream_devices;
import star.thread;
import star.btree_database;
import star.logging;

import star.sha256;

import star.vlq;

import star.byte_array;
import star.algorithm;
namespace Star {

BTreeDatabase::BTreeDatabase(Logger& logger) : logger_(logger), impl_(std::in_place, *this) {
    open_ = false;
    deviceSize_ = 0;
    blockSize_ = 2048;
    headFreeIndexBlock_ = INVALID_BLOCK_INDEX;
    keySize_ = 0;
    autoCommit_ = true;
    indexCache_.set_capacity(64);
    root_ = INVALID_BLOCK_INDEX;
    rootIsLeaf_ = false;
    usingAltRoot_ = false;
}

BTreeDatabase::BTreeDatabase(Logger& logger, String const& contentIdentifier, std::size_t keySize)
    : BTreeDatabase(logger) {
    contentIdentifier_ = contentIdentifier;
    keySize_ = keySize;
}

BTreeDatabase::~BTreeDatabase() noexcept {
    // Destruction cannot report a failed transaction to its caller.  In
    // particular, never retry a failed close/commit while unwinding.
    if (open_ &&
        (!availableBlocks_.empty() || !uncommitted_.empty() || !uncommittedWrites_.empty())) {
        if (auto written = Star::print(*stderr,
                                       "BTreeDatabase '{}' destroyed with uncommitted changes; "
                                       "call commit() or close() explicitly\n",
                                       contentIdentifier_.utf8().c_str());
            !written)
            std::_Exit(1);
    }
}

std::uint32_t BTreeDatabase::block_size() const {
    std::shared_lock readLock(lock_);
    return blockSize_;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::set_block_size(std::uint32_t blockSize) {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("set_block_size", false); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    blockSize_ = blockSize;
    return {};
}

std::uint32_t BTreeDatabase::key_size() const {
    std::shared_lock readLock(lock_);
    return keySize_;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::set_key_size(std::uint32_t keySize) {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("set_key_size", false); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    keySize_ = keySize;
    return {};
}

String BTreeDatabase::content_identifier() const {
    std::shared_lock readLock(lock_);
    return contentIdentifier_;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::set_content_identifier(String contentIdentifier) {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("set_content_identifier", false); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    contentIdentifier_ = std::move(contentIdentifier);
    return {};
}

std::uint32_t BTreeDatabase::index_cache_size() const {
    std::shared_lock readLock(lock_);
    std::lock_guard lock(indexCacheSpinLock_);
    return indexCache_.capacity();
}

void BTreeDatabase::set_index_cache_size(std::uint32_t indexCacheSize) {
    std::unique_lock writeLock(lock_);
    std::lock_guard lock(indexCacheSpinLock_);
    indexCache_.set_capacity(indexCacheSize);
}

bool BTreeDatabase::auto_commit() const {
    std::shared_lock readLock(lock_);
    return autoCommit_;
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::set_auto_commit(bool autoCommit) {
    std::unique_lock writeLock(lock_);
    autoCommit_ = autoCommit;
    if (autoCommit_)
        return do_commit_();
    return {};
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::set_io_device(std::unique_ptr<IODevice> device) {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("set_io_device", false); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    ownedDevice_ = std::move(device);
    if (ownedDevice_)
        deviceRef_.emplace(*ownedDevice_);
    else
        deviceRef_.reset();
    return {};
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::borrow_io_device(IODevice& device) {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("borrow_io_device", false); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    ownedDevice_.reset();
    deviceRef_.emplace(device);
    return {};
}

bool BTreeDatabase::is_open() const {
    std::shared_lock readLock(lock_);
    return open_;
}

[[nodiscard]] std::expected<bool, StarException> BTreeDatabase::open() {
    std::unique_lock writeLock(lock_);
    if (open_) {
        return false;
    }
    if (!deviceRef_)
        return std::unexpected(DBException("BlockStorage::open called with no IODevice set"));
    auto& device = device_();
    auto oldBlockSize = blockSize_;
    auto oldKeySize = keySize_;
    auto oldIdentifier = contentIdentifier_;
    bool openedDevice = !device.is_open();
    std::optional<StreamOffset> initialDeviceSize;
    auto initialize = [&]() -> std::expected<bool, StarException> {
        if (!device.is_open()) {
            if (auto opened = device.open(IOMode::ReadWrite); !opened)
                return std::unexpected(std::move(opened.error()));
        }

        auto deviceSize = device.size();
        if (!deviceSize)
            return std::unexpected(std::move(deviceSize.error()));
        initialDeviceSize = *deviceSize;
        if ((*deviceSize) > 0) {

            DataStreamIODevice ds(device);
            if (auto positioned = ds.seek(0); !positioned)
                return std::unexpected(std::move(positioned.error()));

            auto storedMagic = ds.read_bytes(VERSION_MAGIC.size());
            if (!storedMagic)
                return std::unexpected(std::move(storedMagic.error()));
            if (!std::ranges::equal(storedMagic->span(), VERSION_MAGIC)) {
                return std::unexpected(DBException("Device is not a valid BTreeDatabase file"));
            }

            auto blockSize = ds.read<std::uint32_t>();
            if (!blockSize)
                return std::unexpected(std::move(blockSize.error()));
            blockSize_ = (*blockSize);
            if (blockSize_ < 44) {
                return std::unexpected(DBException("Invalid database block size"));
            }

            auto identifierBytes = ds.read_bytes(CONTENT_IDENTIFIER_STRING_SIZE);
            if (!identifierBytes)
                return std::unexpected(std::move(identifierBytes.error()));
            auto contentIdentifier = std::move(*identifierBytes);
            auto identifierView = contentIdentifier.span();
            contentIdentifier_ = String(
                std::string_view(identifierView.begin(), std::ranges::find(identifierView, '\0')));
            auto keySize = ds.read<std::uint32_t>();
            if (!keySize)
                return std::unexpected(std::move(keySize.error()));
            keySize_ = (*keySize);
            if (keySize_ == 0 || keySize_ > blockSize_ - 11) {
                return std::unexpected(DBException("Invalid database key size"));
            }

            if (auto rootRead = read_root_(); !rootRead)
                return std::unexpected(std::move(rootRead.error()));

            if (device.is_writable()) {
                if (auto resized = device.resize(deviceSize_); !resized)
                    return std::unexpected(std::move(resized.error()));
            }

            return false;
        } else {

            if (contentIdentifier_.empty()) {
                return std::unexpected(
                    DBException("Opening new database and no content identifier set!"));
            }
            if (contentIdentifier_.utf8_size() > CONTENT_IDENTIFIER_STRING_SIZE) {
                return std::unexpected(
                    DBException("content_identifier in BTreeDatabase implementation is greater "
                                "than maximum identifier length"));
            }
            if (keySize_ == 0 || blockSize_ < 44 || keySize_ > blockSize_ - 11) {
                return std::unexpected(
                    DBException("Invalid key or block size opening a new BTreeDatabase"));
            }
            deviceSize_ = HEADER_SIZE;
            if (auto resized = device.resize(deviceSize_); !resized)
                return std::unexpected(std::move(resized.error()));

            headFreeIndexBlock_ = INVALID_BLOCK_INDEX;

            DataStreamIODevice ds(device);
            if (auto positioned = ds.seek(0); !positioned)
                return std::unexpected(std::move(positioned.error()));

            if (auto magicWritten = ds.write_data(VERSION_MAGIC); !magicWritten)
                return std::unexpected(std::move(magicWritten.error()));

            if (auto blockSizeWritten = ds.write<std::uint32_t>(blockSize_); !blockSizeWritten)
                return std::unexpected(std::move(blockSizeWritten.error()));

            std::array<char, CONTENT_IDENTIFIER_STRING_SIZE> contentIdentifier{};
            std::ranges::copy(contentIdentifier_.utf8(), contentIdentifier.begin());
            if (auto identifierWritten = ds.write_data(std::span<char const>(contentIdentifier));
                !identifierWritten)
                return std::unexpected(std::move(identifierWritten.error()));

            if (auto keySizeWritten = ds.write(keySize_); !keySizeWritten)
                return std::unexpected(std::move(keySizeWritten.error()));

            auto createdRoot = impl_.create_new_root();
            if (!createdRoot)
                return std::unexpected(std::move(createdRoot.error()));
            if (auto committed = do_commit_(); !committed)
                return std::unexpected(std::move(committed.error()));

            return true;
        }
    };
    auto initialized = initialize();
    if (!initialized) {

        auto failure = std::move(initialized.error());
        if (initialDeviceSize == 0 && device.is_open() && device.is_writable()) {
            auto truncated = device.resize(0);
            if (!truncated)
                failure = DBException(Star::format("Opening database failed; removing the partial "
                                                   "new database also failed: {}",
                                                   truncated.error().what()),
                                      ExceptionDiagnostic(failure));
        }
        open_ = false;
        blockSize_ = oldBlockSize;
        keySize_ = oldKeySize;
        contentIdentifier_ = std::move(oldIdentifier);
        deviceSize_ = 0;
        root_ = INVALID_BLOCK_INDEX;
        headFreeIndexBlock_ = INVALID_BLOCK_INDEX;
        rootIsLeaf_ = false;
        usingAltRoot_ = false;
        availableBlocks_.clear();
        uncommitted_.clear();
        uncommittedWrites_.clear();
        indexCache_.clear();
        if (openedDevice && device.is_open()) {
            auto closed = device.close();
            if (!closed)
                failure = DBException(Star::format("Opening database failed; closing its device "
                                                   "also failed: {}",
                                                   closed.error().what()),
                                      ExceptionDiagnostic(failure));
        }
        return std::unexpected(std::move(failure));
    }
    open_ = true;
    return initialized;
}

[[nodiscard]] std::expected<bool, StarException> BTreeDatabase::contains(ByteArray const& k) {
    std::shared_lock readLock(lock_);
    if (auto keyChecked = check_key_size_(k); !keyChecked)
        return std::unexpected(std::move(keyChecked.error()));

    return impl_.contains(k);
}

[[nodiscard]] std::expected<std::optional<ByteArray>, StarException>
BTreeDatabase::find(ByteArray const& k) {
    std::shared_lock readLock(lock_);
    if (auto keyChecked = check_key_size_(k); !keyChecked)
        return std::unexpected(std::move(keyChecked.error()));

    return impl_.find(k);
}

[[nodiscard]] std::expected<List<std::pair<ByteArray, ByteArray>>, StarException>
BTreeDatabase::find(ByteArray const& lower, ByteArray const& upper) {
    std::shared_lock readLock(lock_);
    if (auto lowerKeyChecked = check_key_size_(lower); !lowerKeyChecked)
        return std::unexpected(std::move(lowerKeyChecked.error()));

    if (auto upperKeyChecked = check_key_size_(upper); !upperKeyChecked)
        return std::unexpected(std::move(upperKeyChecked.error()));

    return impl_.find(lower, upper);
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::for_each(
    ByteArray const& lower, ByteArray const& upper,
    std::function<std::expected<void, StarException>(ByteArray const&, ByteArray const&)> v) {
    if (!v) {
        return std::unexpected(DBException("Missing database visitor"));
    }
    std::shared_lock readLock(lock_);
    if (auto lowerKeyChecked = check_key_size_(lower); !lowerKeyChecked)
        return std::unexpected(std::move(lowerKeyChecked.error()));

    if (auto upperKeyChecked = check_key_size_(upper); !upperKeyChecked)
        return std::unexpected(std::move(upperKeyChecked.error()));

    return impl_.for_each(lower, upper, std::move(v));
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::for_all(
    std::function<std::expected<void, StarException>(ByteArray const&, ByteArray const&)> v) {
    if (!v) {
        return std::unexpected(DBException("Missing database visitor"));
    }
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("for_all", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    return impl_.for_all(std::move(v));
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::recover_all(
    std::function<std::expected<void, StarException>(ByteArray const&, ByteArray const&)> v,
    std::function<std::expected<void, StarException>(String const&, ExceptionDiagnostic const&)>
        e) {
    if (!v || !e) {
        return std::unexpected(DBException("Missing database recovery callback"));
    }
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("recover_all", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    return impl_.recover_all(std::move(v), std::move(e));
}

[[nodiscard]] std::expected<bool, StarException> BTreeDatabase::insert(ByteArray const& k,
                                                                       ByteArray const& data) {
    std::unique_lock writeLock(lock_);
    auto keyChecked = check_key_size_(k);
    if (!keyChecked)
        return std::unexpected(std::move(keyChecked.error()));
    auto modified = impl_.insert(k, data);
    if (!modified)
        return std::unexpected(std::move(modified.error()));
    if (autoCommit_) {
        auto committed = do_commit_();
        if (!committed)
            return std::unexpected(std::move(committed.error()));
    }
    return modified;
}

[[nodiscard]] std::expected<bool, StarException> BTreeDatabase::erase(ByteArray const& k) {
    std::unique_lock writeLock(lock_);
    auto keyChecked = check_key_size_(k);
    if (!keyChecked)
        return std::unexpected(std::move(keyChecked.error()));
    auto modified = impl_.erase(k);
    if (!modified)
        return std::unexpected(std::move(modified.error()));
    if (autoCommit_) {
        auto committed = do_commit_();
        if (!committed)
            return std::unexpected(std::move(committed.error()));
    }
    return modified;
}

[[nodiscard]] std::expected<List<ByteArray>, StarException>
BTreeDatabase::erase(ByteArray const& lower, ByteArray const& upper) {
    List<ByteArray> keys;
    auto collected = for_each(lower, upper,
                              [&keys](ByteArray const& key,
                                      ByteArray const&) -> std::expected<void, StarException> {
                                  keys.push_back(key);
                                  return {};
                              });
    if (!collected)
        return std::unexpected(std::move(collected.error()));
    List<ByteArray> removed;
    removed.reserve(keys.size());
    for (auto& key : keys) {
        auto erased = erase(key);
        if (!erased)
            return std::unexpected(std::move(erased.error()));
        if (*erased)
            removed.push_back(std::move(key));
    }
    return removed;
}

[[nodiscard]] std::expected<std::uint64_t, StarException> BTreeDatabase::record_count() {
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("record_count", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    return impl_.record_count();
}

[[nodiscard]] std::expected<std::uint8_t, StarException> BTreeDatabase::index_levels() {
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("index_levels", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    auto levels = impl_.index_levels();
    if (!levels)
        return std::unexpected(std::move(levels.error()));
    return std::move(*levels);
}

[[nodiscard]] std::expected<std::uint32_t, StarException> BTreeDatabase::total_block_count() {
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("total_block_count", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    auto deviceSize = device_().size();
    if (!deviceSize)
        return std::unexpected(std::move(deviceSize.error()));
    return ((*deviceSize) - HEADER_SIZE) / blockSize_;
}

[[nodiscard]] std::expected<std::uint32_t, StarException> BTreeDatabase::free_block_count() {
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("free_block_count", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    // Go through every FreeIndexBlock in the chain and count all of the tracked
    // free blocks.
    BlockIndex count = 0;
    BlockIndex indexBlockIndex = headFreeIndexBlock_;
    while (indexBlockIndex != INVALID_BLOCK_INDEX) {

        auto freeIndex = read_free_index_block_(indexBlockIndex);
        if (!freeIndex)
            return std::unexpected(std::move(freeIndex.error()));
        FreeIndexBlock indexBlock = std::move(*freeIndex);
        count += 1 + indexBlock.freeBlocks.size();
        indexBlockIndex = indexBlock.nextFreeBlock;
    }

    count += availableBlocks_.size();

    // Include untracked blocks at the end of the file in the free count.
    auto deviceSize = device_().size();
    if (!deviceSize)
        return std::unexpected(std::move(deviceSize.error()));
    count += ((*deviceSize) - deviceSize_) / blockSize_;

    return count;
}

[[nodiscard]] std::expected<std::uint32_t, StarException> BTreeDatabase::index_block_count() {
    std::shared_lock readLock(lock_);
    if (auto stateChecked = check_if_open_("index_block_count", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    // Indexes are simply one index per block
    auto indexCount = impl_.index_count();
    if (!indexCount)
        return std::unexpected(std::move(indexCount.error()));
    return (*indexCount);
}

[[nodiscard]] std::expected<std::uint32_t, StarException> BTreeDatabase::leaf_block_count() {
    std::unique_lock writeLock(lock_);
    if (auto stateChecked = check_if_open_("leaf_block_count", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    struct LeafBlocksVisitor {
        [[nodiscard]] std::expected<bool, StarException>
        operator()(std::shared_ptr<IndexNode> const&) {
            return true;
        }

        [[nodiscard]] std::expected<bool, StarException> operator()(LeafNode const& leaf) {
            auto tailBlocks = parent.leaf_tail_blocks_(leaf.self);
            if (!tailBlocks)
                return std::unexpected(std::move(tailBlocks.error()));
            leafBlockCount += 1 + (*tailBlocks).size();
            return true;
        }

        BTreeDatabase& parent;
        BlockIndex leafBlockCount = 0;
    };

    LeafBlocksVisitor visitor{.parent = *this};
    if (auto visited = impl_.for_all_nodes(visitor); !visited)
        return std::unexpected(std::move(visited.error()));

    return visitor.leafBlockCount;
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::commit() {
    std::unique_lock writeLock(lock_);
    return do_commit_();
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::rollback() {
    std::unique_lock writeLock(lock_);
    auto stateChecked = check_if_open_("rollback", true);
    if (!stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    availableBlocks_.clear();
    indexCache_.clear();
    uncommittedWrites_.clear();
    uncommitted_.clear();

    if (auto rootRead = read_root_(); !rootRead)
        return std::unexpected(std::move(rootRead.error()));

    if (device_().is_writable())
        return device_().resize(deviceSize_);
    return {};
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::close(bool closeDevice) {
    std::unique_lock writeLock(lock_);
    if (open_) {

        auto flattened = try_flatten_();
        if (!flattened)
            return std::unexpected(std::move(flattened.error()));
        if (!*flattened) {
            if (auto committed = do_commit_(); !committed)
                return std::unexpected(std::move(committed.error()));
        }

        indexCache_.clear();

        open_ = false;
        if (closeDevice && device_().is_open())
            return device_().close();
    }
    return {};
}

BTreeDatabase::BlockIndex const BTreeDatabase::INVALID_BLOCK_INDEX;
std::uint32_t const BTreeDatabase::HEADER_SIZE;
std::array<char, 8> const BTreeDatabase::VERSION_MAGIC = {'B', 'T', 'r', 'e', 'e', 'D', 'B', '5'};
std::array<char, 2> const BTreeDatabase::INDEX_MAGIC = {'I', 'I'};
std::array<char, 2> const BTreeDatabase::LEAF_MAGIC = {'L', 'L'};
std::array<char, 2> const BTreeDatabase::FREE_INDEX_MAGIC = {'F', 'F'};
std::size_t const BTreeDatabase::BTREE_ROOT_SELECTOR_BIT;
std::size_t const BTreeDatabase::BTREE_ROOT_INFO_START;
std::size_t const BTreeDatabase::BTREE_ROOT_INFO_SIZE;

std::size_t BTreeDatabase::IndexNode::pointer_count() const {
    // If no begin pointer is set then the index is simply uninitialized.
    if (!beginPointer)
        return 0;
    else
        return pointers.size() + 1;
}

auto BTreeDatabase::IndexNode::pointer(std::size_t i) const -> BlockIndex {
    if (i == 0)
        return *beginPointer;
    else
        return pointers[i - 1].pointer;
}

void BTreeDatabase::IndexNode::update_pointer(std::size_t i, BlockIndex p) {
    if (i == 0)
        *beginPointer = p;
    else
        pointers[i - 1].pointer = p;
}

ByteArray const& BTreeDatabase::IndexNode::key_before(std::size_t i) const {
    return pointers[i - 1].key;
}

void BTreeDatabase::IndexNode::update_key_before(std::size_t i, ByteArray k) {
    pointers[i - 1].key = std::move(k);
}

void BTreeDatabase::IndexNode::erase_before(std::size_t i) {
    if (i == 0) {
        beginPointer = pointers[0].pointer;
        pointers.erase_at(0);
    } else {
        pointers.erase_at(i - 1);
    }
}

void BTreeDatabase::IndexNode::insert_after(std::size_t i, ByteArray k, BlockIndex p) {
    pointers.insert_at(i, Element{.key = std::move(k), .pointer = p});
}

std::uint8_t BTreeDatabase::IndexNode::index_level() const {
    return level;
}

void BTreeDatabase::IndexNode::set_index_level(std::uint8_t indexLevel) {
    level = indexLevel;
}

void BTreeDatabase::IndexNode::shift_left(ByteArray const& mid, IndexNode& right,
                                          std::size_t count) {
    count = std::min(right.pointer_count(), count);

    if (count == 0)
        return;

    pointers.push_back(Element{.key = mid, .pointer = *right.beginPointer});

    ElementList::iterator s = right.pointers.begin();
    std::advance(s, count - 1);
    pointers.insert(pointers.end(), std::make_move_iterator(right.pointers.begin()),
                    std::make_move_iterator(s));

    right.pointers.erase(right.pointers.begin(), s);
    if (right.pointers.size() != 0) {
        right.beginPointer = right.pointers[0].pointer;
        right.pointers.erase_at(0);
    } else {
        right.beginPointer.reset();
    }
}

void BTreeDatabase::IndexNode::shift_right(ByteArray const& mid, IndexNode& left,
                                           std::size_t count) {
    count = std::min(left.pointer_count(), count);

    if (count == 0)
        return;
    --count;

    pointers.insert(pointers.begin(), Element{.key = mid, .pointer = *beginPointer});

    ElementList::iterator s = left.pointers.begin();
    std::advance(s, left.pointers.size() - count);
    pointers.insert(pointers.begin(), std::make_move_iterator(s),
                    std::make_move_iterator(left.pointers.end()));

    left.pointers.erase(s, left.pointers.end());
    if (left.pointers.size() != 0) {
        beginPointer = left.pointers[left.pointers.size() - 1].pointer;
        left.pointers.erase_at(left.pointers.size() - 1);
    } else {
        beginPointer = std::exchange(left.beginPointer, std::nullopt);
    }
}

ByteArray BTreeDatabase::IndexNode::split(IndexNode& right, std::size_t i) {
    ElementList::iterator s = pointers.begin();
    std::advance(s, i - 1);

    right.beginPointer = s->pointer;
    ByteArray midKey = std::move(s->key);
    right.level = level;
    ++s;

    right.pointers.insert(right.pointers.begin(), std::make_move_iterator(s),
                          std::make_move_iterator(pointers.end()));
    --s;

    pointers.erase(s, pointers.end());

    return midKey;
}

std::size_t BTreeDatabase::LeafNode::size() const {
    return elements.size();
}

ByteArray const& BTreeDatabase::LeafNode::key(std::size_t i) const {
    return elements[i].key;
}

ByteArray const& BTreeDatabase::LeafNode::data(std::size_t i) const {
    return elements[i].data;
}

std::uint32_t BTreeDatabase::LeafNode::element_size(Element const& element) {
    return element.key.size() + vlq_u_size(element.data.size()) + element.data.size();
}

void BTreeDatabase::LeafNode::insert(std::size_t i, ByteArray k, ByteArray d) {
    elements.insert_at(i, Element{.key = std::move(k), .data = std::move(d)});
    encodedSize += element_size(elements[i]);
}

void BTreeDatabase::LeafNode::erase(std::size_t i) {
    encodedSize -= element_size(elements[i]);
    elements.erase_at(i);
}

void BTreeDatabase::LeafNode::shift_left(LeafNode& right, std::size_t count) {
    count = std::min(right.size(), count);

    if (count == 0)
        return;

    ElementList::iterator s = right.elements.begin();
    std::advance(s, count);

    std::uint32_t transferredSize = right.encodedSize - 6;
    if (count != right.size()) {
        transferredSize = 0;
        for (auto current = right.elements.begin(); current != s; ++current)
            transferredSize += element_size(*current);
    }
    elements.insert(elements.end(), std::make_move_iterator(right.elements.begin()),
                    std::make_move_iterator(s));
    encodedSize += transferredSize;
    right.encodedSize -= transferredSize;
    right.elements.erase(right.elements.begin(), s);
}

void BTreeDatabase::LeafNode::shift_right(LeafNode& left, std::size_t count) {
    count = std::min(left.size(), count);

    if (count == 0)
        return;

    ElementList::iterator s = left.elements.begin();
    std::advance(s, left.elements.size() - count);

    std::uint32_t transferredSize = left.encodedSize - 6;
    if (count != left.size()) {
        transferredSize = 0;
        for (auto current = s; current != left.elements.end(); ++current)
            transferredSize += element_size(*current);
    }
    elements.insert(elements.begin(), std::make_move_iterator(s),
                    std::make_move_iterator(left.elements.end()));
    encodedSize += transferredSize;
    left.encodedSize -= transferredSize;
    left.elements.erase(s, left.elements.end());
}

void BTreeDatabase::LeafNode::split(LeafNode& right, std::size_t i) {
    ElementList::iterator s = elements.begin();
    std::advance(s, i);

    std::uint32_t transferredSize = 0;
    for (auto current = s; current != elements.end(); ++current)
        transferredSize += element_size(*current);
    right.elements.insert(right.elements.begin(), std::make_move_iterator(s),
                          std::make_move_iterator(elements.end()));
    encodedSize -= transferredSize;
    right.encodedSize += transferredSize;
    elements.erase(s, elements.end());
}

auto BTreeDatabase::BTreeImpl::root_pointer() -> Pointer {
    return parent.root_;
}

bool BTreeDatabase::BTreeImpl::root_is_leaf() {
    return parent.rootIsLeaf_;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::BTreeImpl::set_new_root(Pointer pointer, bool isLeaf) {
    parent.root_ = pointer;
    parent.rootIsLeaf_ = isLeaf;
    return {};
}

auto BTreeDatabase::BTreeImpl::create_index(Pointer beginPointer) -> Index {
    auto index = std::make_shared<IndexNode>();
    index->self = INVALID_BLOCK_INDEX;
    index->level = 0;
    index->beginPointer = beginPointer;
    return index;
}

[[nodiscard]] auto BTreeDatabase::BTreeImpl::load_index(Pointer pointer)
    -> std::expected<Index, StarException> {
    std::unique_lock lock(parent.indexCacheSpinLock_);
    if (auto index = parent.indexCache_.find_ref(pointer)) {
        return index->get();
    }
    lock.unlock();

    auto index = std::make_shared<IndexNode>();

    auto blockBytes = parent.read_block_(pointer);
    if (!blockBytes)
        return std::unexpected(std::move(blockBytes.error()));
    DataStreamBuffer buffer(std::move(*blockBytes));

    auto magic = buffer.read_bytes(2);
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (!std::ranges::equal(magic->span(), INDEX_MAGIC)) {
        return std::unexpected(DBException("Error, incorrect index block signature."));
    }

    index->self = pointer;

    auto level = buffer.read<std::uint8_t>();
    if (!level)
        return std::unexpected(std::move(level.error()));
    index->level = (*level);
    auto pointerCount = buffer.read<std::uint32_t>();
    if (!pointerCount)
        return std::unexpected(std::move(pointerCount.error()));
    std::uint32_t s = (*pointerCount);
    auto beginPointer = buffer.read<BlockIndex>();
    if (!beginPointer)
        return std::unexpected(std::move(beginPointer.error()));
    index->beginPointer = (*beginPointer);
    if (s >= parent.max_index_pointers_())
        return std::unexpected(DBException("Invalid index node pointer count"));
    index->pointers.resize(s);
    for (std::uint32_t i = 0; i < s; ++i) {

        auto& e = index->pointers[i];
        auto keyBytes = buffer.read_bytes(parent.keySize_);
        if (!keyBytes)
            return std::unexpected(std::move(keyBytes.error()));
        e.key = std::move(*keyBytes);
        auto childPointer = buffer.read<BlockIndex>();
        if (!childPointer)
            return std::unexpected(std::move(childPointer.error()));
        e.pointer = (*childPointer);
    }

    lock.lock();
    // Decode without the spinlock; only the cheap shared-owner publication is locked.
    auto cached =
        parent.indexCache_.get(pointer, [&index](BlockIndex const&) { return std::move(index); });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    return cached->get();
}

bool BTreeDatabase::BTreeImpl::index_needs_shift(Index const& index) {
    return index->pointer_count() < (parent.max_index_pointers_() + 1) / 2;
}

bool BTreeDatabase::BTreeImpl::index_shift(Index const& left, Key const& mid, Index const& right) {
    if (left->pointer_count() + right->pointer_count() <= parent.max_index_pointers_()) {
        left->shift_left(mid, *right, right->pointer_count());
        return true;
    } else {
        if (index_needs_shift(right)) {
            right->shift_right(mid, *left, 1);
            return true;
        } else if (index_needs_shift(left)) {
            left->shift_left(mid, *right, 1);
            return true;
        } else {
            return false;
        }
    }
}

auto BTreeDatabase::BTreeImpl::index_split(Index const& index)
    -> std::optional<std::pair<Key, Index>> {
    if (index->pointer_count() <= parent.max_index_pointers_())
        return {};

    auto right = std::make_shared<IndexNode>();
    right->self = INVALID_BLOCK_INDEX;
    Key k = index->split(*right, (index->pointer_count() + 1) / 2);
    return std::make_pair(std::move(k), std::move(right));
}

[[nodiscard]] auto BTreeDatabase::BTreeImpl::store_index(Index index)
    -> std::expected<Pointer, StarException> {
    if (index->self != INVALID_BLOCK_INDEX) {

        if (!parent.uncommitted_.contains(index->self)) {

            parent.free_block_(index->self);
            parent.indexCache_.erase(index->self);
            index->self = INVALID_BLOCK_INDEX;
        }
    }

    if (index->self == INVALID_BLOCK_INDEX) {
        auto reserved = parent.reserve_block_();
        if (!reserved)
            return std::unexpected(std::move(reserved.error()));
        index->self = (*reserved);
    }

    DataStreamBuffer buffer(parent.blockSize_);
    if (auto magicWritten = buffer.write_data(INDEX_MAGIC); !magicWritten)
        return std::unexpected(std::move(magicWritten.error()));

    if (auto levelWritten = buffer.write<std::uint8_t>(index->level); !levelWritten)
        return std::unexpected(std::move(levelWritten.error()));

    if (auto pointerCountWritten = buffer.write<std::uint32_t>(index->pointers.size());
        !pointerCountWritten)
        return std::unexpected(std::move(pointerCountWritten.error()));

    if (auto beginPointerWritten = buffer.write<BlockIndex>(*index->beginPointer);
        !beginPointerWritten)
        return std::unexpected(std::move(beginPointerWritten.error()));

    for (auto i = index->pointers.begin(); i != index->pointers.end(); ++i) {

        if (auto keyWritten = buffer.write_bytes(i->key); !keyWritten)
            return std::unexpected(std::move(keyWritten.error()));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((i->key.size() == parent.keySize_));
        }
        if (auto pointerWritten = buffer.write<BlockIndex>(i->pointer); !pointerWritten)
            return std::unexpected(std::move(pointerWritten.error()));
    }

    if (auto staged = parent.update_block_(index->self, buffer.take_data()); !staged)
        return std::unexpected(std::move(staged.error()));

    auto const block = index->self;
    auto cached =
        parent.indexCache_.get(block, [&index](BlockIndex const&) { return std::move(index); });
    if (!cached)
        return std::unexpected(std::move(cached.error()));
    if (index)  // On a hit the cache did not invoke the producer.
        cached->get() = std::move(index);
    return block;
}

void BTreeDatabase::BTreeImpl::delete_index(Index index) {
    free_index_block(index->self);
}

void BTreeDatabase::BTreeImpl::free_index_block(BlockIndex block) {
    parent.indexCache_.erase(block);
    parent.free_block_(block);
}

auto BTreeDatabase::BTreeImpl::create_leaf() -> Leaf {
    return {};
}

[[nodiscard]] auto BTreeDatabase::BTreeImpl::load_leaf(Pointer pointer)
    -> std::expected<Leaf, StarException> {
    Leaf leaf;
    leaf.self = pointer;

    BlockIndex currentLeafBlock = pointer;
    ByteArray leafBytes;
    leafBytes.resize(parent.blockSize_);
    DataStreamBuffer leafBuffer(std::move(leafBytes));
    if (auto read = parent.read_block_(currentLeafBlock, 0, leafBuffer.span()); !read)
        return std::unexpected(std::move(read.error()));

    auto magic = leafBuffer.read_bytes(2);
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (!std::ranges::equal(magic->span(), LEAF_MAGIC)) {
        return std::unexpected(DBException("Error, incorrect leaf block signature."));
    }

    DataStreamFunctions leafInput(
        [&](std::span<char> data) -> std::expected<std::size_t, StarException> {
            std::size_t pos = 0;
            std::size_t left = data.size();

            while (left > 0) {

                auto position = leafBuffer.pos();
                if (!position)
                    return std::unexpected(std::move(position.error()));
                if ((*position) + left < parent.blockSize_ - sizeof(BlockIndex)) {

                    if (auto read = leafBuffer.read_data(data.subspan(pos, left)); !read)
                        return std::unexpected(std::move(read.error()));

                    pos += left;
                    left = 0;
                } else {

                    auto tailPosition = leafBuffer.pos();
                    if (!tailPosition)
                        return std::unexpected(std::move(tailPosition.error()));
                    std::size_t toRead = parent.blockSize_ - sizeof(BlockIndex) - (*tailPosition);
                    if (auto read = leafBuffer.read_data(data.subspan(pos, toRead)); !read)
                        return std::unexpected(std::move(read.error()));

                    pos += toRead;
                    left -= toRead;
                }

                auto nextPosition = leafBuffer.pos();
                if (!nextPosition)
                    return std::unexpected(std::move(nextPosition.error()));
                if ((*nextPosition) == (parent.blockSize_ - sizeof(BlockIndex)) && left > 0) {

                    auto nextBlock = leafBuffer.read<BlockIndex>();
                    if (!nextBlock)
                        return std::unexpected(std::move(nextBlock.error()));
                    currentLeafBlock = (*nextBlock);
                    if (currentLeafBlock != INVALID_BLOCK_INDEX) {

                        if (auto positioned = leafBuffer.seek(0); !positioned)
                            return std::unexpected(std::move(positioned.error()));
                        if (auto read = parent.read_block_(currentLeafBlock, 0, leafBuffer.span());
                            !read)
                            return std::unexpected(std::move(read.error()));

                        auto magic = leafBuffer.read_bytes(2);
                        if (!magic)
                            return std::unexpected(std::move(magic.error()));
                        if (!std::ranges::equal(magic->span(), LEAF_MAGIC)) {
                            return std::unexpected(
                                DBException("Error, incorrect leaf block signature."));
                        }
                    } else {

                        return std::unexpected(DBException("Leaf read off end of Leaf list."));
                    }
                }
            }

            return data.size();
        },
        {});

    auto elementCount = leafInput.read<std::uint32_t>();
    if (!elementCount)
        return std::unexpected(std::move(elementCount.error()));
    std::uint32_t count = (*elementCount);
    if (count >
        static_cast<std::uint64_t>(parent.deviceSize_ - HEADER_SIZE) / (parent.keySize_ + 1))
        return std::unexpected(DBException("Invalid leaf element count"));
    leaf.elements.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {

        auto& element = leaf.elements[i];
        auto keyBytes = leafInput.read_bytes(parent.keySize_);
        if (!keyBytes)
            return std::unexpected(std::move(keyBytes.error()));
        element.key = std::move(*keyBytes);
        auto dataBytes = leafInput.read<ByteArray>();
        if (!dataBytes)
            return std::unexpected(std::move(dataBytes.error()));
        element.data = std::move(*dataBytes);
        leaf.encodedSize += LeafNode::element_size(element);
    }

    return leaf;
}

bool BTreeDatabase::BTreeImpl::leaf_needs_shift(Leaf const& leaf) {
    return leaf.encodedSize < parent.blockSize_ / 2;
}

bool BTreeDatabase::BTreeImpl::leaf_shift(Leaf& left, Leaf& right) {
    if (left.size() == 0) {
        left.shift_left(right, right.size());
        return true;
    }

    if (right.size() == 0)
        return true;

    std::uint32_t leftSize = left.encodedSize;
    std::uint32_t rightSize = right.encodedSize;
    if (leftSize + rightSize < parent.blockSize_) {
        left.shift_left(right, right.size());
        return true;
    }

    // TODO: Shifting algorithm is bad, could potentially want to shift more
    // than one element here.
    std::uint32_t rightBeginSize = parent.keySize_ + parent.data_size_(right.elements.front().data);
    std::uint32_t leftEndSize = parent.keySize_ + parent.data_size_(left.elements.back().data);
    if (leftSize < rightSize - rightBeginSize && leftSize + rightBeginSize < parent.blockSize_) {
        left.shift_left(right, 1);
        return true;
    } else if (rightSize < leftSize - leftEndSize && rightSize + leftEndSize < parent.blockSize_) {
        right.shift_right(left, 1);
        return true;
    }

    return false;
}

auto BTreeDatabase::BTreeImpl::leaf_split(Leaf& leaf) -> std::optional<Leaf> {
    if (leaf.elements.size() < 2)
        return {};

    std::uint32_t size = leaf.encodedSize;
    if (size < parent.blockSize_ * 2 - 2 * sizeof(BlockIndex) - 4)
        return {};
    std::uint32_t prefixSize = 6;
    std::uint32_t boundary = 0;
    for (std::uint32_t i = 0; i < leaf.elements.size(); ++i) {
        prefixSize += parent.keySize_;
        prefixSize += parent.data_size_(leaf.elements[i].data);
        if (prefixSize > parent.blockSize_ - sizeof(BlockIndex)) {
            boundary = i;
            break;
        }
    }
    if (boundary == 0)
        boundary = 1;

    Leaf right;
    leaf.split(right, boundary);
    return right;
}

[[nodiscard]] auto BTreeDatabase::BTreeImpl::store_leaf(Leaf leaf)
    -> std::expected<Pointer, StarException> {
    if (leaf.self != INVALID_BLOCK_INDEX) {

        auto tailBlocks = parent.leaf_tail_blocks_(leaf.self);
        if (!tailBlocks)
            return std::unexpected(std::move(tailBlocks.error()));
        for (auto block : *tailBlocks)
            parent.free_block_(block);

        if (!parent.uncommitted_.contains(leaf.self)) {

            parent.free_block_(leaf.self);
            leaf.self = INVALID_BLOCK_INDEX;
        }
    }

    if (leaf.self == INVALID_BLOCK_INDEX) {
        auto reserved = parent.reserve_block_();
        if (!reserved)
            return std::unexpected(std::move(reserved.error()));
        leaf.self = (*reserved);
    }

    BlockIndex currentLeafBlock = leaf.self;
    DataStreamBuffer leafBuffer;
    leafBuffer.reset(parent.blockSize_);
    if (auto magicWritten = leafBuffer.write_data(LEAF_MAGIC); !magicWritten)
        return std::unexpected(std::move(magicWritten.error()));

    DataStreamFunctions
        leafOutput({},
                   [&](std::span<char const> data) -> std::expected<std::size_t, StarException> {
                       std::size_t pos = 0;
                       std::size_t left = data.size();

                       while (true) {
                           auto bufferPosition = leafBuffer.pos();
                           if (!bufferPosition)
                               return std::unexpected(std::move(bufferPosition.error()));
                           std::size_t toWrite =
                               std::min(left,
                                        parent.blockSize_ - *bufferPosition - sizeof(BlockIndex));

                           if (toWrite != 0) {
                               auto written = leafBuffer.write_data(data.subspan(pos, toWrite));
                               if (!written)
                                   return std::unexpected(std::move(written.error()));
                               left -= toWrite;
                               pos += toWrite;
                           }

                           if (left == 0)
                               break;

                           if (*bufferPosition + toWrite ==
                               parent.blockSize_ - sizeof(BlockIndex)) {
                               auto nextBlock = parent.reserve_block_();
                               if (!nextBlock)
                                   return std::unexpected(std::move(nextBlock.error()));
                               auto linked = leafBuffer.write<BlockIndex>(*nextBlock);
                               if (!linked)
                                   return std::unexpected(std::move(linked.error()));
                               auto updated =
                                   parent.update_block_(currentLeafBlock, leafBuffer.data());
                               if (!updated)
                                   return std::unexpected(std::move(updated.error()));
                               currentLeafBlock = *nextBlock;
                               leafBuffer.reset(parent.blockSize_);
                               auto marked = leafBuffer.write_data(LEAF_MAGIC);
                               if (!marked)
                                   return std::unexpected(std::move(marked.error()));
                           }
                       }

                       return data.size();
                   });

    if (auto countWritten = leafOutput.write<std::uint32_t>(leaf.elements.size()); !countWritten)
        return std::unexpected(std::move(countWritten.error()));

    for (auto const& element : leaf.elements) {
        if (auto keyWritten = leafOutput.write_bytes(element.key); !keyWritten)
            return std::unexpected(std::move(keyWritten.error()));
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((element.key.size() == parent.keySize_));
        }
        if (auto dataWritten = leafOutput.write(element.data); !dataWritten)
            return std::unexpected(std::move(dataWritten.error()));
    }

    if (auto tailPositioned = leafBuffer.seek(parent.blockSize_ - sizeof(BlockIndex));
        !tailPositioned)
        return std::unexpected(std::move(tailPositioned.error()));

    if (auto tailTerminated = leafBuffer.write<BlockIndex>(INVALID_BLOCK_INDEX); !tailTerminated)
        return std::unexpected(std::move(tailTerminated.error()));

    if (auto staged = parent.update_block_(currentLeafBlock, leafBuffer.take_data()); !staged)
        return std::unexpected(std::move(staged.error()));

    return leaf.self;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::BTreeImpl::delete_leaf(Leaf const& leaf) {
    auto tailBlocks = parent.leaf_tail_blocks_(leaf.self);
    if (!tailBlocks)
        return std::unexpected(std::move(tailBlocks.error()));
    for (auto block : *tailBlocks)
        parent.free_block_(block);

    parent.free_block_(leaf.self);
    return {};
}

std::size_t BTreeDatabase::BTreeImpl::index_pointer_count(Index const& index) {
    return index->pointer_count();
}

auto BTreeDatabase::BTreeImpl::index_pointer(Index const& index, std::size_t i) -> Pointer {
    return index->pointer(i);
}

void BTreeDatabase::BTreeImpl::index_update_pointer(Index& index, std::size_t i, Pointer p) {
    index->update_pointer(i, p);
}

auto BTreeDatabase::BTreeImpl::index_key_before(Index const& index, std::size_t i) -> Key const& {
    return index->key_before(i);
}

void BTreeDatabase::BTreeImpl::index_update_key_before(Index& index, std::size_t i, Key k) {
    index->update_key_before(i, std::move(k));
}

void BTreeDatabase::BTreeImpl::index_erase_before(Index& index, std::size_t i) {
    index->erase_before(i);
}

void BTreeDatabase::BTreeImpl::index_insert_after(Index& index, std::size_t i, Key k, Pointer p) {
    index->insert_after(i, std::move(k), p);
}

std::size_t BTreeDatabase::BTreeImpl::index_level(Index const& index) {
    return index->index_level();
}

void BTreeDatabase::BTreeImpl::set_index_level(Index& index, std::size_t indexLevel) {
    index->set_index_level(indexLevel);
}

std::size_t BTreeDatabase::BTreeImpl::leaf_element_count(Leaf const& leaf) {
    return leaf.size();
}

auto BTreeDatabase::BTreeImpl::leaf_key(Leaf const& leaf, std::size_t i) -> Key const& {
    return leaf.key(i);
}

auto BTreeDatabase::BTreeImpl::leaf_data(Leaf const& leaf, std::size_t i) -> Data const& {
    return leaf.data(i);
}

void BTreeDatabase::BTreeImpl::leaf_insert(Leaf& leaf, std::size_t i, Key k, Data d) {
    leaf.insert(i, std::move(k), std::move(d));
}

void BTreeDatabase::BTreeImpl::leaf_erase(Leaf& leaf, std::size_t i) {
    leaf.erase(i);
}

auto BTreeDatabase::BTreeImpl::next_leaf(Leaf const&) -> std::optional<Pointer> {
    return {};
}

void BTreeDatabase::BTreeImpl::set_next_leaf(Leaf&, std::optional<Pointer>) {}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::read_block_(BlockIndex blockIndex, std::size_t blockOffset,
                           std::span<char> block) const {
    if (auto blockChecked = check_block_index_(blockIndex); !blockChecked)
        return std::unexpected(std::move(blockChecked.error()));

    return raw_read_block_(blockIndex, blockOffset, block);
}

[[nodiscard]] std::expected<ByteArray, StarException>
BTreeDatabase::read_block_(BlockIndex blockIndex) const {
    ByteArray block;
    block.resize(blockSize_);
    if (auto read = read_block_(blockIndex, 0, block.span()); !read)
        return std::unexpected(std::move(read.error()));

    return block;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::update_block_(BlockIndex blockIndex, ByteArray const& block) {
    if (auto blockChecked = check_block_index_(blockIndex); !blockChecked)
        return std::unexpected(std::move(blockChecked.error()));

    return raw_write_block_(blockIndex, 0, block.span());
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::update_block_(BlockIndex blockIndex,
                                                                              ByteArray&& block) {
    if (auto blockChecked = check_block_index_(blockIndex); !blockChecked)
        return std::unexpected(std::move(blockChecked.error()));
    if (block.size() != blockSize_)
        return raw_write_block_(blockIndex, 0, block.span());
    uncommittedWrites_.insert_or_assign(blockIndex, std::move(block));
    return {};
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::raw_read_block_(BlockIndex blockIndex, std::size_t blockOffset,
                               std::span<char> block) const {
    auto size = block.size();
    if (blockOffset > blockSize_ || size > blockSize_ - blockOffset) {
        return std::unexpected(
            DBException::format("Read past end of block, offset: {} size {}", blockOffset, size));
    }

    if (size <= 0) {
        return {};
    }

    if (auto buffer = uncommittedWrites_.find_ref(blockIndex)) {
        buffer->get().copy_to(block, blockOffset);
    } else {
        return device_().read_full_absolute(HEADER_SIZE +
                                                blockIndex * static_cast<StreamOffset>(blockSize_) +
                                                blockOffset,
                                            block);
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::raw_write_block_(BlockIndex blockIndex, std::size_t blockOffset,
                                std::span<char const> block) {
    auto size = block.size();
    if (blockOffset > blockSize_ || size > blockSize_ - blockOffset) {
        return std::unexpected(
            DBException::format("Write past end of block, offset: {} size {}", blockOffset, size));
    }

    if (size <= 0) {
        return {};
    }

    if (blockOffset == 0 && size == blockSize_) {
        if (auto staged = uncommittedWrites_.find_ref(blockIndex)) {
            auto& destination = staged->get();
            if (std::as_const(destination).span().begin() != block.begin())
                destination.write_from(block, 0);
        } else {
            uncommittedWrites_.emplace(blockIndex, ByteArray(block));
        }
        return {};
    }

    StreamOffset blockStart = HEADER_SIZE + blockIndex * static_cast<StreamOffset>(blockSize_);
    auto buffer = uncommittedWrites_.find(blockIndex);
    if (buffer == uncommittedWrites_.end()) {
        auto originalBlock = device_().read_bytes_absolute(blockStart, blockSize_);
        if (!originalBlock)
            return std::unexpected(std::move(originalBlock.error()));
        buffer = uncommittedWrites_.emplace(blockIndex, std::move(*originalBlock)).first;
    }

    buffer->second.write_from(block, blockOffset);
    return {};
}

[[nodiscard]] auto BTreeDatabase::read_free_index_block_(BlockIndex blockIndex)
    -> std::expected<FreeIndexBlock, StarException> {
    auto block = read_block_(blockIndex);
    if (!block)
        return std::unexpected(std::move(block.error()));
    DataStreamReader buffer(block->span());
    auto magic = buffer.read_bytes(2);
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (!std::ranges::equal(magic->span(), FREE_INDEX_MAGIC))
        return std::unexpected(
            DBException::format("Internal exception! block {} missing free index block marker!",
                                blockIndex));

    FreeIndexBlock freeIndexBlock;
    auto next = buffer.read<BlockIndex>();
    if (!next)
        return std::unexpected(std::move(next.error()));
    freeIndexBlock.nextFreeBlock = *next;
    auto count = buffer.read<std::uint32_t>();
    if (!count)
        return std::unexpected(std::move(count.error()));
    for (std::uint32_t i = 0; i < *count; ++i) {
        // Keep the checked block-bound diagnostic of the former field reads.
        std::size_t offset =
            6 + sizeof(BlockIndex) + sizeof(BlockIndex) * static_cast<std::size_t>(i);
        if (offset > blockSize_ || sizeof(BlockIndex) > blockSize_ - offset)
            return std::unexpected(DBException::format("Read past end of block, offset: {} size {}",
                                                       offset, sizeof(BlockIndex)));
        auto freeBlock = buffer.read<BlockIndex>();
        if (!freeBlock)
            return std::unexpected(std::move(freeBlock.error()));
        freeIndexBlock.freeBlocks.push_back(*freeBlock);
    }
    return freeIndexBlock;
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::write_free_index_block_(BlockIndex blockIndex, FreeIndexBlock const& indexBlock) {
    // Preserve old padding and acquire the complete old payload before staging
    // any fields, exactly as the first partial write previously did.
    auto block = read_block_(blockIndex);
    if (!block)
        return std::unexpected(std::move(block.error()));
    DataStreamBuffer buffer(std::move(*block));
    if (auto magic = buffer.write_data(FREE_INDEX_MAGIC); !magic)
        return std::unexpected(std::move(magic.error()));
    if (auto next = buffer.write<BlockIndex>(indexBlock.nextFreeBlock); !next)
        return std::unexpected(std::move(next.error()));
    if (auto count = buffer.write<std::uint32_t>(indexBlock.freeBlocks.size()); !count)
        return std::unexpected(std::move(count.error()));
    for (auto freeBlock : indexBlock.freeBlocks) {
        if (auto written = buffer.write<BlockIndex>(freeBlock); !written)
            return std::unexpected(std::move(written.error()));
    }
    return update_block_(blockIndex, buffer.take_data());
}

std::uint32_t BTreeDatabase::max_index_pointers_() const {
    // 2 for magic, 1 byte for level, sizeof(BlockIndex) for beginPointer, 4
    // for size.
    return (blockSize_ - 2 - 1 - sizeof(BlockIndex) - 4) / (keySize_ + sizeof(BlockIndex)) + 1;
}

std::uint32_t BTreeDatabase::data_size_(ByteArray const& d) const {
    return vlq_u_size(d.size()) + d.size();
}

[[nodiscard]] auto BTreeDatabase::leaf_tail_blocks_(BlockIndex leafPointer)
    -> std::expected<List<BlockIndex>, StarException> {
    List<BlockIndex> tailBlocks;
    DataStreamBuffer pointerBuffer(sizeof(BlockIndex));
    while (leafPointer != INVALID_BLOCK_INDEX) {

        if (auto tailRead = read_block_(leafPointer, blockSize_ - sizeof(BlockIndex),
                                        pointerBuffer.span().first(sizeof(BlockIndex)));
            !tailRead)
            return std::unexpected(std::move(tailRead.error()));

        if (auto positioned = pointerBuffer.seek(0); !positioned)
            return std::unexpected(std::move(positioned.error()));

        auto nextBlock = pointerBuffer.read<BlockIndex>();
        if (!nextBlock)
            return std::unexpected(std::move(nextBlock.error()));
        leafPointer = (*nextBlock);
        if (leafPointer != INVALID_BLOCK_INDEX) {
            tailBlocks.push_back(leafPointer);
        }
    }
    return tailBlocks;
}

void BTreeDatabase::free_block_(BlockIndex b) {
    uncommitted_.remove(b);
    if (uncommittedWrites_.contains(b))
        uncommittedWrites_.remove(b);

    availableBlocks_.add(b);
}

[[nodiscard]] auto BTreeDatabase::reserve_block_() -> std::expected<BlockIndex, StarException> {
    if (availableBlocks_.empty()) {

        if (headFreeIndexBlock_ != INVALID_BLOCK_INDEX) {

            // If available, make available all the blocks in the first free index
            // block.
            auto freeIndex = read_free_index_block_(headFreeIndexBlock_);
            if (!freeIndex)
                return std::unexpected(std::move(freeIndex.error()));
            FreeIndexBlock indexBlock = std::move(*freeIndex);
            for (auto const& b : indexBlock.freeBlocks) {
                availableBlocks_.add(b);
            }
            availableBlocks_.add(headFreeIndexBlock_);
            headFreeIndexBlock_ = indexBlock.nextFreeBlock;
        }

        if (availableBlocks_.empty()) {

            // If we still don't have any available blocks, just add a block to the
            // end of the file.
            auto appended = make_end_block_();
            if (!appended)
                return std::unexpected(std::move(appended.error()));
            availableBlocks_.add((*appended));
        }
    }

    auto available = availableBlocks_.take_first();
    if (!available)
        return std::unexpected(std::move(available.error()));
    BlockIndex block = (*available);
    uncommitted_.add(block);
    return block;
}

[[nodiscard]] auto BTreeDatabase::make_end_block_() -> std::expected<BlockIndex, StarException> {
    BlockIndex blockCount = (deviceSize_ - HEADER_SIZE) / blockSize_;
    if (auto resized = device_().resize(deviceSize_ + blockSize_); !resized)
        return std::unexpected(std::move(resized.error()));

    deviceSize_ += blockSize_;
    return blockCount;
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::write_root_() {
    DataStreamIODevice ds(device_());
    // commit_writes_() has already synchronized staged blocks. Serialize only the
    // inactive root's 4 + 8 + 4 + 1 bytes; the other root and reserved header
    // padding must not be rewritten. Keep the existing DataStream encodings.
    if (auto rootPositioned =
            ds.seek(BTREE_ROOT_INFO_START + (usingAltRoot_ ? 0 : BTREE_ROOT_INFO_SIZE));
        !rootPositioned)
        return std::unexpected(std::move(rootPositioned.error()));

    static_assert(2 * sizeof(BlockIndex) + sizeof(StreamOffset) + 1 == BTREE_ROOT_INFO_SIZE);
    std::array<char, BTREE_ROOT_INFO_SIZE> rootInfo;
    std::span<char> remaining(rootInfo);
    DataStreamFunctions fields({},
                               [&remaining](std::span<char const> data)
                                   -> std::expected<std::size_t, StarException> {
                                   if (data.size() > remaining.size())
                                       return std::unexpected(
                                           IOException("BTree root info exceeds reserved size"));
                                   std::ranges::copy(data, remaining.begin());
                                   remaining = remaining.subspan(data.size());
                                   return data.size();
                               });

    if (auto freeIndexWritten = fields.write<BlockIndex>(headFreeIndexBlock_); !freeIndexWritten)
        return std::unexpected(std::move(freeIndexWritten.error()));

    if (auto sizeWritten = fields.write<StreamOffset>(deviceSize_); !sizeWritten)
        return std::unexpected(std::move(sizeWritten.error()));

    if (auto rootWritten = fields.write<BlockIndex>(root_); !rootWritten)
        return std::unexpected(std::move(rootWritten.error()));

    if (auto leafFlagWritten = fields.write<bool>(rootIsLeaf_); !leafFlagWritten)
        return std::unexpected(std::move(leafFlagWritten.error()));

    if (auto rootWritten = ds.write_data(rootInfo); !rootWritten)
        return std::unexpected(std::move(rootWritten.error()));

    // Barrier 2: the complete inactive root must be durable before selecting it.
    if (auto changesSynced = device_().sync(); !changesSynced)
        return std::unexpected(std::move(changesSynced.error()));

    // Then switch headers by writing the single bit that switches them
    bool usingAltRoot = !usingAltRoot_;
    if (auto selectorPositioned = ds.seek(BTREE_ROOT_SELECTOR_BIT); !selectorPositioned)
        return std::unexpected(std::move(selectorPositioned.error()));

    if (auto selectorWritten = ds.write(usingAltRoot); !selectorWritten)
        return std::unexpected(std::move(selectorWritten.error()));

    usingAltRoot_ = usingAltRoot;

    // Barrier 3: acknowledge the selector only after its own synchronization.
    // Preserve the selector update even on sync failure: durability is uncertain.
    return device_().sync();
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::read_root_() {
    DataStreamIODevice ds(device_());
    if (auto selectorPositioned = ds.seek(BTREE_ROOT_SELECTOR_BIT); !selectorPositioned)
        return std::unexpected(std::move(selectorPositioned.error()));

    auto selector = ds.read<bool>();
    if (!selector)
        return std::unexpected(std::move(selector.error()));
    auto usingAltRoot = std::move(*selector);
    if (auto rootPositioned =
            ds.seek(BTREE_ROOT_INFO_START + (usingAltRoot ? BTREE_ROOT_INFO_SIZE : 0));
        !rootPositioned)
        return std::unexpected(std::move(rootPositioned.error()));

    auto freeHead = ds.read<BlockIndex>();
    if (!freeHead)
        return std::unexpected(std::move(freeHead.error()));
    auto head = std::move(*freeHead);
    auto committedSize = ds.read<StreamOffset>();
    if (!committedSize)
        return std::unexpected(std::move(committedSize.error()));
    auto size = std::move(*committedSize);
    auto rootPointer = ds.read<BlockIndex>();
    if (!rootPointer)
        return std::unexpected(std::move(rootPointer.error()));
    auto root = std::move(*rootPointer);
    auto leafFlag = ds.read<bool>();
    if (!leafFlag)
        return std::unexpected(std::move(leafFlag.error()));
    auto rootIsLeaf = std::move(*leafFlag);
    auto deviceSize = device_().size();
    if (!deviceSize)
        return std::unexpected(std::move(deviceSize.error()));
    auto physicalSize = std::move(*deviceSize);
    if (size < HEADER_SIZE || size > physicalSize || (size - HEADER_SIZE) % blockSize_ != 0) {
        return std::unexpected(DBException("Invalid database root size"));
    }
    auto blockCount = (size - HEADER_SIZE) / blockSize_;
    if (root >= blockCount || (head != INVALID_BLOCK_INDEX && head >= blockCount)) {
        return std::unexpected(DBException("Invalid database root block"));
    }
    usingAltRoot_ = usingAltRoot;
    headFreeIndexBlock_ = head;
    deviceSize_ = size;
    root_ = root;
    rootIsLeaf_ = rootIsLeaf;
    return {};
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::do_commit_() {
    if (availableBlocks_.empty() && uncommitted_.empty()) {
        return {};
    }

    if (!availableBlocks_.empty()) {
        auto head = headFreeIndexBlock_;
        FreeIndexBlock indexBlock{.nextFreeBlock = INVALID_BLOCK_INDEX, .freeBlocks = {}};
        if (head != INVALID_BLOCK_INDEX) {
            auto existing = read_free_index_block_(head);
            if (!existing)
                return std::unexpected(std::move(existing.error()));
            indexBlock = std::move(*existing);
        }

        auto capacity = max_free_index_length_();
        while (!availableBlocks_.empty()) {
            auto first = availableBlocks_.begin();
            auto next = first;
            if (head == INVALID_BLOCK_INDEX || indexBlock.freeBlocks.size() >= capacity) {
                indexBlock.nextFreeBlock = head;
                head = *next++;
                indexBlock.freeBlocks.clear();
            }
            while (next != availableBlocks_.end() && indexBlock.freeBlocks.size() < capacity)
                indexBlock.freeBlocks.push_back(*next++);

            // Until the padding read and serialization succeed, these blocks
            // remain available and the previous (possibly staged) head is valid.
            if (auto staged = write_free_index_block_(head, indexBlock); !staged)
                return std::unexpected(std::move(staged.error()));
            headFreeIndexBlock_ = head;
            availableBlocks_.erase(first, next);
        }
    }

    if (auto blocksCommitted = commit_writes_(); !blocksCommitted)
        return std::unexpected(std::move(blocksCommitted.error()));

    if (auto rootPublished = write_root_(); !rootPublished)
        return std::unexpected(std::move(rootPublished.error()));

    uncommitted_.clear();
    return {};
}

[[nodiscard]] std::expected<void, StarException> BTreeDatabase::commit_writes_() {
    for (auto& write : uncommittedWrites_) {
        if (auto written =
                device_().write_full_absolute(HEADER_SIZE + write.first * static_cast<StreamOffset>(
                                                                              blockSize_),
                                              write.second.span().first(blockSize_));
            !written)
            return std::unexpected(std::move(written.error()));
    }

    // Barrier 1: keep staged bytes until every block write and this sync succeed.
    // Root publication must not cross this barrier, even on a retry.
    if (auto synced = device_().sync(); !synced)
        return std::unexpected(std::move(synced.error()));

    uncommittedWrites_.clear();
    return {};
}

[[nodiscard]] std::expected<bool, StarException> BTreeDatabase::try_flatten_() {
    if (headFreeIndexBlock_ == INVALID_BLOCK_INDEX || rootIsLeaf_ || !device_().is_writable()) {
        return false;
    }

    BlockIndex freeBlockCount = 0;
    BlockIndex indexBlockIndex = headFreeIndexBlock_;
    while (indexBlockIndex != INVALID_BLOCK_INDEX) {

        auto freeIndex = read_free_index_block_(indexBlockIndex);
        if (!freeIndex)
            return std::unexpected(std::move(freeIndex.error()));
        FreeIndexBlock indexBlock = std::move(*freeIndex);
        freeBlockCount += 1 + indexBlock.freeBlocks.size();
        indexBlockIndex = indexBlock.nextFreeBlock;
    }

    BlockIndex expectedBlockCount = (deviceSize_ - HEADER_SIZE) / blockSize_;
    float free = float(freeBlockCount) / float(expectedBlockCount);
    if (free < 0.05f) {
        return false;
    }

    auto initialDeviceName = device_().device_name();
    if (!initialDeviceName)
        return std::unexpected(std::move(initialDeviceName.error()));
    auto flattenLogged = logger_.info("[BTreeDatabase] File '{}' is {:.2f}% free space, flattening",
                                      *initialDeviceName, free * 100.f);
    if (!flattenLogged)
        return std::unexpected(std::move(flattenLogged.error()));

    indexBlockIndex = headFreeIndexBlock_;
    {

        List<BlockIndex> availableBlocksList;
        do {
            auto freeIndex = read_free_index_block_(indexBlockIndex);
            if (!freeIndex)
                return std::unexpected(std::move(freeIndex.error()));
            FreeIndexBlock indexBlock = std::move(*freeIndex);
            availableBlocksList.append_range(indexBlock.freeBlocks);
            availableBlocksList.push_back(indexBlockIndex);
            indexBlockIndex = indexBlock.nextFreeBlock;
        } while (indexBlockIndex != INVALID_BLOCK_INDEX);
        headFreeIndexBlock_ = INVALID_BLOCK_INDEX;

        std::sort(availableBlocksList.begin(), availableBlocksList.end(), std::less<BlockIndex>());
        for (auto& availableBlock : availableBlocksList) {
            availableBlocks_.insert(availableBlocks_.end(), availableBlock);
        }
    }

    BlockIndex count = 1;  // 1 to include root index

    auto start = std::chrono::steady_clock::now();
    BTreeImpl storage(*this);
    auto rootIndex = storage.load_index(storage.root_pointer());
    if (!rootIndex)
        return std::unexpected(std::move(rootIndex.error()));
    auto index = std::move(*rootIndex);
    auto relocated = flatten_visitor_(index, count);
    if (!relocated)
        return std::unexpected(std::move(relocated.error()));
    if ((*relocated)) {

        storage.free_index_block(index->self);
        index->self = INVALID_BLOCK_INDEX;
        auto storedRoot = storage.store_index(std::move(index));
        if (!storedRoot)
            return std::unexpected(std::move(storedRoot.error()));
        root_ = (*storedRoot);
    }

    availableBlocks_.clear();
    auto flattenedSize = HEADER_SIZE + static_cast<StreamOffset>(blockSize_) * count;
    deviceSize_ = flattenedSize;

    indexCache_.clear();
    if (auto blocksCommitted = commit_writes_(); !blocksCommitted)
        return std::unexpected(std::move(blocksCommitted.error()));

    if (auto rootPublished = write_root_(); !rootPublished)
        return std::unexpected(std::move(rootPublished.error()));

    uncommitted_.clear();

    if (auto resized = device_().resize(flattenedSize); !resized)
        return std::unexpected(std::move(resized.error()));

    auto finishedDeviceName = device_().device_name();
    if (!finishedDeviceName)
        return std::unexpected(std::move(finishedDeviceName.error()));
    auto finishedLogged =
        logger_.info("[BTreeDatabase] Finished flattening '{}' in {:.2f} milliseconds",
                     *finishedDeviceName,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                               start)
                         .count());
    if (!finishedLogged)
        return std::unexpected(std::move(finishedLogged.error()));
    return true;
}

[[nodiscard]] std::expected<bool, StarException>
BTreeDatabase::flatten_visitor_(BTreeImpl::Index& index, BlockIndex& count) {
    BTreeImpl storage(*this);
    auto pointerCount = index->pointer_count();
    count += pointerCount;
    bool canStore = !availableBlocks_.empty();

    bool needsStore = false;
    if (storage.index_level(index) == 0) {

        for (std::size_t i = 0; i != pointerCount; ++i) {

            auto indexPointer = index->pointer(i);
            auto loadedTails = leaf_tail_blocks_(indexPointer);
            if (!loadedTails)
                return std::unexpected(std::move(loadedTails.error()));
            auto tailBlocks = std::move(*loadedTails);
            if (canStore) {

                bool leafNeedsStore = *availableBlocks_.begin() < indexPointer;

                if (!leafNeedsStore) {
                    for (std::size_t i = 0; !leafNeedsStore && i != tailBlocks.size(); ++i) {
                        if (*availableBlocks_.begin() < tailBlocks[i]) {
                            leafNeedsStore = true;
                        }
                    }
                }

                if (leafNeedsStore) {

                    auto loadedLeaf = storage.load_leaf(indexPointer);
                    if (!loadedLeaf)
                        return std::unexpected(std::move(loadedLeaf.error()));
                    auto& leaf = *loadedLeaf;
                    for (auto block : tailBlocks)
                        free_block_(block);
                    free_block_(indexPointer);

                    leaf.self = INVALID_BLOCK_INDEX;
                    auto storedLeaf = storage.store_leaf(std::move(leaf));
                    if (!storedLeaf)
                        return std::unexpected(std::move(storedLeaf.error()));
                    index->update_pointer(i, (*storedLeaf));
                    auto newTailBlocks = leaf_tail_blocks_(*storedLeaf);
                    if (!newTailBlocks)
                        return std::unexpected(std::move(newTailBlocks.error()));
                    tailBlocks = std::move(*newTailBlocks);
                    needsStore = true;
                }
                canStore = !availableBlocks_.empty();
            }
            count += tailBlocks.size();
        }
    } else {

        for (std::size_t i = 0; i != pointerCount; ++i) {

            auto loadedChild = storage.load_index(index->pointer(i));
            if (!loadedChild)
                return std::unexpected(std::move(loadedChild.error()));
            auto childIndex = std::move(*loadedChild);
            if (canStore) {

                auto relocated = flatten_visitor_(childIndex, count);
                if (!relocated)
                    return std::unexpected(std::move(relocated.error()));
                if ((*relocated)) {

                    storage.free_index_block(childIndex->self);
                    childIndex->self = INVALID_BLOCK_INDEX;
                    auto storedChild = storage.store_index(std::move(childIndex));
                    if (!storedChild)
                        return std::unexpected(std::move(storedChild.error()));
                    index->update_pointer(i, (*storedChild));
                    canStore = !availableBlocks_.empty();
                    needsStore = true;
                }
            }
        }
    }
    return needsStore || (canStore && *availableBlocks_.begin() < index->self);
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::check_if_open_(std::string_view methodName, bool shouldBeOpen) const {
    if (shouldBeOpen && !open_) {
        return std::unexpected(
            DBException::format("BTreeDatabase method '{}' called when not open, must be open.",
                                methodName));
    } else {
        if (!shouldBeOpen && open_) {
            return std::unexpected(
                DBException::
                    format("BTreeDatabase method '{}' called when open, cannot call when open.",
                           methodName));
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::check_block_index_(std::size_t blockIndex) const {
    BlockIndex blockCount = (deviceSize_ - HEADER_SIZE) / blockSize_;
    if (blockIndex >= blockCount) {
        return std::unexpected(
            DBException::format("blockIndex: {} out of block range", blockIndex));
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
BTreeDatabase::check_key_size_(ByteArray const& k) const {
    if (auto stateChecked = check_if_open_("key access", true); !stateChecked)
        return std::unexpected(std::move(stateChecked.error()));

    if (k.size() != keySize_) {
        return std::unexpected(DBException::format("Wrong key size {}", k.size()));
    }
    return {};
}

std::uint32_t BTreeDatabase::max_free_index_length_() const {
    return (blockSize_ / sizeof(BlockIndex)) - 2 - sizeof(BlockIndex) - 4;
}

BTreeSha256Database::BTreeSha256Database(Logger& logger) : BTreeDatabase(logger, {}, 32) {}

[[nodiscard]] std::expected<std::unique_ptr<BTreeSha256Database>, StarException>
BTreeSha256Database::create(Logger& logger, String const& contentIdentifier) {
    auto database = std::make_unique<BTreeSha256Database>(logger);
    if (contentIdentifier.empty())
        return std::unexpected(DBException("Opening new database and no content identifier set!"));
    if (contentIdentifier.utf8_size() > database->CONTENT_IDENTIFIER_STRING_SIZE)
        return std::unexpected(DBException("content_identifier in BTreeDatabase implementation is "
                                           "greater than maximum identifier length"));
    auto configured = database->set_content_identifier(contentIdentifier);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return database;
}

[[nodiscard]] std::expected<bool, StarException>
BTreeSha256Database::contains(ByteArray const& key) {
    return BTreeDatabase::contains(sha256(key));
}

[[nodiscard]] std::expected<std::optional<ByteArray>, StarException>
BTreeSha256Database::find(ByteArray const& key) {
    return BTreeDatabase::find(sha256(key));
}

[[nodiscard]] std::expected<bool, StarException>
BTreeSha256Database::insert(ByteArray const& key, ByteArray const& value) {
    return BTreeDatabase::insert(sha256(key), value);
}

[[nodiscard]] std::expected<bool, StarException> BTreeSha256Database::erase(ByteArray const& key) {
    return BTreeDatabase::erase(sha256(key));
}

[[nodiscard]] std::expected<bool, StarException> BTreeSha256Database::contains(String const& key) {
    return BTreeDatabase::contains(sha256(key));
}

[[nodiscard]] std::expected<std::optional<ByteArray>, StarException>
BTreeSha256Database::find(String const& key) {
    return BTreeDatabase::find(sha256(key));
}

[[nodiscard]] std::expected<bool, StarException>
BTreeSha256Database::insert(String const& key, ByteArray const& value) {
    return BTreeDatabase::insert(sha256(key), value);
}

[[nodiscard]] std::expected<bool, StarException> BTreeSha256Database::erase(String const& key) {
    return BTreeDatabase::erase(sha256(key));
}

}  // namespace Star
