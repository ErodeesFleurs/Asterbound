module;

import std;
import star.format;
import star.ref_ptr;
import star.type_identity;

namespace Star {

// Keep incomplete node types valid during allocator rebinding.
template <typename T>
concept allocator_value =
    std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

template <std::size_t size>
concept allocator_block_size = size > 0;

namespace block_allocator_detail {
struct PoolBase {
    virtual ~PoolBase() = default;
};

// A thread handoff must serialize the whole family, including destruction of
// moved-from containers. Copies and rebinds also touch the non-atomic count.
struct Family final : RefCounter {
    std::unordered_map<TypeKey, std::unique_ptr<PoolBase>, TypeKey::Hash> pools;
};
}  // namespace block_allocator_detail

// Copies and rebinds share a non-thread-safe family, with one pool per type.
// Only single-element requests use the pool; arrays use std::allocator.
template <allocator_value T, std::size_t blockSize>
requires allocator_block_size<blockSize>
class BlockAllocator {
public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using propagate_on_container_copy_assignment = std::false_type;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;

    template <allocator_value U>
    struct Rebind {
        using other = BlockAllocator<U, blockSize>;
    };
    template <allocator_value U>
    using rebind = Rebind<U>;

    BlockAllocator() = default;
    BlockAllocator(BlockAllocator const& other) noexcept
        : family_(other.get_family_()),
          data_(other.data_) {
        if (!data_)
            inherit_data_(other);
    }
    BlockAllocator& operator=(BlockAllocator const& other) noexcept {
        if (this != &other)
            *this = BlockAllocator(other);
        return *this;
    }

    // Allocator move construction must leave the source unchanged and equal.
    BlockAllocator(BlockAllocator&& other) noexcept : BlockAllocator(other) {}
    BlockAllocator& operator=(BlockAllocator&& other) noexcept {
        if (this != &other) {
            family_ = std::move(other.family_);
            data_ = std::exchange(other.data_, std::nullopt);
        }
        return *this;
    }

    template <allocator_value U>
    BlockAllocator(BlockAllocator<U, blockSize> const& other) noexcept
        : family_(other.get_family_()) {}

    [[nodiscard]] value_type* allocate(size_type count) {
        if (count != 1)
            return std::allocator<value_type>{}.allocate(count);

        auto& data = get_data_();
        if (data.available.empty())
            add_block_(data);

        auto& selected = data.available.back().get();
        auto index = selected.allocate();
        if (selected.full())
            data.available.pop_back();
        return reinterpret_cast<value_type*>(std::addressof(selected.at(index)));
    }

    void deallocate(value_type* address, size_type count) {
        if (count != 1) {
            std::allocator<value_type>{}.deallocate(address, count);
            return;
        }

        auto& data = get_data_();
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(address);
        auto position =
            std::upper_bound(data.blocks.begin(), data.blocks.end(), address,
                             [](value_type* allocated, std::unique_ptr<Block> const& owner) {
                                 return std::less<void const*>{}(allocated,
                                                                 std::addressof(owner->at(0)));
                             });
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(position != data.blocks.begin());
        --position;
        auto& owner = **position;
        // Slots contain storage, not an array of T; use their byte stride.
        auto offset = reinterpret_cast<std::uintptr_t>(address) -
                      reinterpret_cast<std::uintptr_t>(std::addressof(owner.at(0)));
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(offset < sizeof(owner.slots) && offset % sizeof(Slot) == 0);
        if (owner.full()) {
            owner.availableIndex = data.available.size();
            data.available.push_back(std::ref(owner));
        }
        owner.deallocate(static_cast<IndexType>(offset / sizeof(Slot)));

        if (owner.empty() && data.available.size() > 1) {
            auto index = owner.availableIndex;
            data.available[index] = data.available.back();
            data.available[index].get().availableIndex = index;
            data.available.pop_back();
            data.blocks.erase(position);
        }
    }

    template <allocator_value U>
    bool operator==(BlockAllocator<U, blockSize> const& other) const noexcept {
        return get_family_() == other.get_family_();
    }
private:
    template <allocator_value U, std::size_t size>
    requires allocator_block_size<size>
    friend class BlockAllocator;

    using IndexType = std::conditional_t<
        blockSize <= std::numeric_limits<std::uint8_t>::max(), std::uint8_t,
        std::conditional_t<
            blockSize <= std::numeric_limits<std::uint16_t>::max(), std::uint16_t,
            std::conditional_t<blockSize <= std::numeric_limits<std::uint32_t>::max(),
                               std::uint32_t, std::uintmax_t>>>;
    static constexpr IndexType NULL_INDEX = std::numeric_limits<IndexType>::max();

    struct FreeNode {
        IndexType next;
    };

    struct alignas(value_type) alignas(FreeNode) Slot {
        std::array<std::byte, std::max(sizeof(value_type), sizeof(FreeNode))> bytes;

        FreeNode& free_entry() {
            return *std::launder(reinterpret_cast<FreeNode*>(bytes.data()));
        }
    };

    struct Block {
        IndexType allocate() {
            if constexpr (DEBUG_ENABLED)
                star_assert_failed(!full());
            auto index = firstFree == NULL_INDEX ? allocated : firstFree;
            if (firstFree != NULL_INDEX) {
                auto& entry = at(index).free_entry();
                firstFree = entry.next;
                std::destroy_at(std::addressof(entry));
            }
            ++allocated;
            return index;
        }

        void deallocate(IndexType index) {
            if constexpr (DEBUG_ENABLED)
                star_assert_failed(!empty());
            std::construct_at(reinterpret_cast<FreeNode*>(std::addressof(at(index))),
                              FreeNode{firstFree});
            firstFree = index;
            --allocated;
        }

        bool full() const {
            return allocated == blockSize;
        }
        bool empty() const {
            return allocated == 0;
        }
        Slot& at(IndexType index) {
            if constexpr (DEBUG_ENABLED)
                star_assert_failed(index < blockSize);
            return slots.data()[index];
        }

        std::array<Slot, blockSize> slots;
        IndexType firstFree = NULL_INDEX;
        IndexType allocated = 0;
        // Valid only while the block is non-full.
        size_type availableIndex = 0;
    };

    struct PoolData : block_allocator_detail::PoolBase {
        std::vector<std::unique_ptr<Block>> blocks;
        std::vector<std::reference_wrapper<Block>> available;
    };
    using Family = block_allocator_detail::Family;

    [[gnu::noinline]] void add_block_(PoolData& data) {
        // Any owned block may become available during deallocation, which must not allocate.
        if (data.available.capacity() == data.blocks.size())
            data.available.reserve(std::max(size_type{1}, data.blocks.size() * 2));
        auto owner = std::make_unique_for_overwrite<Block>();
        auto& added = *owner;
        auto position =
            std::lower_bound(data.blocks.begin(), data.blocks.end(), std::ref(added),
                             [](std::unique_ptr<Block> const& existing,
                                std::reference_wrapper<Block> incoming) {
                                 return std::less<void const*>{}(std::addressof(existing->at(0)),
                                                                 std::addressof(
                                                                     incoming.get().at(0)));
                             });
        data.blocks.insert(position, std::move(owner));
        data.available.push_back(std::ref(added));
    }

    PoolData& get_data_() {
        if (!data_)
            initialize_data_();
        return data_->get();
    }
    [[gnu::noinline]] void initialize_data_() {
        auto& owner = get_family_()->pools[type_key<PoolData>()];
        if (!owner)
            owner = std::make_unique<PoolData>();
        // The family owns this type-erased state; the cached handle only borrows.
        data_ = std::ref(static_cast<PoolData&>(*owner));
    }

    RefPtr<Family> const& get_family_() const noexcept {
        if (!family_)
            initialize_family_();
        return family_;
    }
    [[gnu::noinline]] void initialize_family_() const noexcept {
        family_ = make_ref<Family>();
    }
    [[gnu::noinline]] void inherit_data_(BlockAllocator const& other) noexcept {
        auto found = family_->pools.find(type_key<PoolData>());
        if (found != family_->pools.end())
            data_ = other.data_ = std::ref(static_cast<PoolData&>(*found->second));
    }

    mutable RefPtr<Family> family_;
    mutable std::optional<std::reference_wrapper<PoolData>> data_;
};

}  // namespace Star

export module star.block_allocator;

export namespace Star {
using ::Star::allocator_block_size;
using ::Star::allocator_value;
using ::Star::BlockAllocator;
}  // namespace Star
