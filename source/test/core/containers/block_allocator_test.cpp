import star.block_allocator;
import std;
import star.map;

#include "gtest/gtest.h"

using namespace Star;

TEST(BlockAllocatorTest, All) {
    HashMap<int, int, std::hash<int>, std::equal_to<int>,
            BlockAllocator<std::pair<int const, int>, 4096>>
        testMap;
    testMap.reserve(32768);
    for (std::size_t i = 0; i < 65536; ++i)
        testMap[i] = i;

    for (auto const& p : testMap)
        EXPECT_EQ(p.first, p.second);
}

namespace {
template <typename T>
concept block_test_value = allocator_value<T> && requires(unsigned char value, T const& object) {
    T{value};
    { object.value } -> std::convertible_to<unsigned char>;
};

template <block_test_value T, std::size_t blockSize = 4>
requires allocator_block_size<blockSize>
void exercise_block_reuse() {
    using allocator_type = BlockAllocator<T, blockSize>;
    using Traits = std::allocator_traits<allocator_type>;
    allocator_type allocator;
    auto sharedAllocator = allocator;
    auto release = [&sharedAllocator](T* allocation) {
        Traits::destroy(sharedAllocator, allocation);
        Traits::deallocate(sharedAllocator, allocation, 1);
    };
    using Owner = std::unique_ptr<T, decltype(release)>;
    std::vector<Owner> values;
    auto count = std::max(std::size_t(160), blockSize + 2);
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        Owner allocation(Traits::allocate(allocator, 1), release);
        Traits::construct(allocator, allocation.get(), T{static_cast<unsigned char>(i)});
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(allocation.get()) % alignof(T), 0u);
        values.push_back(std::move(allocation));
    }
    std::unordered_set<std::uintptr_t> holes;
    for (std::size_t i = 1; i < count; i += 2) {
        holes.insert(reinterpret_cast<std::uintptr_t>(values[i].get()));
        values[i].reset();
    }
    for (std::size_t i = 1; i < count; i += 2) {
        Owner allocation(Traits::allocate(allocator, 1), release);
        // With every block initially filled, refill must consume the existing holes.
        if (count % blockSize == 0)
            EXPECT_EQ(holes.erase(reinterpret_cast<std::uintptr_t>(allocation.get())), 1u);
        Traits::construct(allocator, allocation.get(), T{static_cast<unsigned char>(i)});
        values[i].reset(allocation.release());
    }
    for (std::size_t i = 0; i < count; ++i)
        EXPECT_EQ(values[i]->value, static_cast<unsigned char>(i));

    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0);
    std::uint32_t random = 0x31415926;
    for (std::size_t i = count; i > 1; --i) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        std::swap(order[i - 1], order[random % i]);
    }
    for (auto index : order)
        values[index].reset();
    Owner reused(Traits::allocate(allocator, 1), release);
    Traits::construct(allocator, reused.get(), T{42});
    EXPECT_EQ(reused->value, 42);
}
}  // namespace

TEST(BlockAllocatorTest, ChunkStrideAndBlockLookup) {
    struct Tiny {
        unsigned char value;
    };
    struct Odd {
        unsigned char value;
        std::array<unsigned char, 2> padding{};
    };
    struct alignas(64) Aligned {
        unsigned char value;
    };
    exercise_block_reuse<Tiny>();
    exercise_block_reuse<Odd>();
    exercise_block_reuse<Aligned>();
    exercise_block_reuse<Tiny, 255>();
    exercise_block_reuse<Tiny, 256>();
}

TEST(BlockAllocatorTest, MultipleElementFallback) {
    using allocator_type = BlockAllocator<int, 4>;
    using Traits = std::allocator_traits<allocator_type>;
    allocator_type allocator;
    auto release = [&allocator](int* allocation) {
        std::destroy_n(allocation, 3);
        Traits::deallocate(allocator, allocation, 3);
    };
    std::unique_ptr<int[], decltype(release)> elements(Traits::allocate(allocator, 3), release);
    for (int i = 0; i < 3; ++i)
        Traits::construct(allocator, elements.get() + i, i + 10);
    for (int i = 0; i < 3; ++i)
        EXPECT_EQ(elements[i], i + 10);
}

TEST(BlockAllocatorTest, RebindingPreservesFamilyAndInterchangeableDeallocation) {
    using allocator_type = BlockAllocator<int, 4>;
    using Traits = std::allocator_traits<allocator_type>;
    allocator_type original;
    auto copiedBeforeAllocation = original;
    BlockAllocator<std::byte, 4> rebound(original);
    allocator_type roundTrip(rebound);
    allocator_type separate;
    EXPECT_EQ(original, copiedBeforeAllocation);
    EXPECT_EQ(original, roundTrip);
    EXPECT_NE(original, separate);
    auto release = [&roundTrip](int* allocation) {
        Traits::destroy(roundTrip, allocation);
        Traits::deallocate(roundTrip, allocation, 1);
    };
    std::unique_ptr<int, decltype(release)> value(Traits::allocate(copiedBeforeAllocation, 1),
                                                  release);
    Traits::construct(original, value.get(), 73);
    EXPECT_EQ(*value, 73);
    auto address = reinterpret_cast<std::uintptr_t>(value.get());
    value.reset();
    value.reset(Traits::allocate(original, 1));
    Traits::construct(roundTrip, value.get(), 91);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(value.get()), address);
    EXPECT_EQ(*value, 91);
}

TEST(BlockAllocatorTest, MovedListSourceRemainsUsableAfterDestinationDestruction) {
    using ListType = std::list<int, BlockAllocator<int, 4>>;
    ListType source{1, 2, 3, 4, 5, 6};
    {
        ListType destination(std::move(source));
        source.clear();
        source.push_back(71);
        EXPECT_EQ(std::vector<int>(destination.begin(), destination.end()),
                  (std::vector<int>{1, 2, 3, 4, 5, 6}));
    }
    source.push_back(72);
    EXPECT_EQ(std::vector<int>(source.begin(), source.end()), (std::vector<int>{71, 72}));
    source.clear();
    source.push_back(73);
    EXPECT_EQ(source.front(), 73);
}

TEST(BlockAllocatorTest, MoveAssignmentAndSwapPreserveAllocationOwnership) {
    using ListType = std::list<int, BlockAllocator<int, 4>>;
    ListType source{1, 2, 3, 4, 5};
    {
        ListType destination{91, 92};
        destination = std::move(source);
        source.clear();
        source.push_back(61);
        ListType separate{81, 82};
        destination.swap(separate);
        EXPECT_EQ(std::vector<int>(destination.begin(), destination.end()),
                  (std::vector<int>{81, 82}));
        EXPECT_EQ(std::vector<int>(separate.begin(), separate.end()),
                  (std::vector<int>{1, 2, 3, 4, 5}));
    }
    source.push_back(62);
    EXPECT_EQ(std::vector<int>(source.begin(), source.end()), (std::vector<int>{61, 62}));
}

TEST(BlockAllocatorTest, MoveConstructionPreservesFamilyAndOutstandingAllocations) {
    using Alloc = BlockAllocator<int, 4>;
    Alloc source;
    auto original = source;
    auto allocation = source.allocate(1);
    Alloc destination(std::move(source));
    ASSERT_EQ(source, original);
    ASSERT_EQ(destination, original);
    destination.deallocate(allocation, 1);
    auto reused = source.allocate(1);
    EXPECT_EQ(reused, allocation);
    original.deallocate(reused, 1);
}

TEST(BlockAllocatorTest, ColdReboundMoveReleasesNodesAfterOriginalOwnersExpire) {
    using Alloc = BlockAllocator<int, 4>;
    std::optional<Alloc> survivor;
    auto allocation = [&] {
        Alloc original;
        auto node = original.allocate(1);
        std::construct_at(node, 42);
        BlockAllocator<std::byte, 4> rebound(original);
        Alloc cold(rebound);
        survivor.emplace(std::move(cold));
        return node;
    }();
    EXPECT_EQ(*allocation, 42);
    std::destroy_at(allocation);
    survivor->deallocate(allocation, 1);
    auto reused = survivor->allocate(1);
    EXPECT_EQ(reused, allocation);
    survivor->deallocate(reused, 1);
}

TEST(BlockAllocatorTest, CopiedMovedSourceSharesFamilyBeforeAllocation) {
    using allocator_type = BlockAllocator<int, 4>;
    using Traits = std::allocator_traits<allocator_type>;
    allocator_type source;
    {
        allocator_type destination(std::move(source));
        ASSERT_EQ(source, destination);
        auto release = [&destination](int* allocation) {
            Traits::destroy(destination, allocation);
            Traits::deallocate(destination, allocation, 1);
        };
        std::unique_ptr<int, decltype(release)> value(Traits::allocate(destination, 1), release);
        Traits::construct(destination, value.get(), 13);
        EXPECT_EQ(*value, 13);
    }
    allocator_type copied(source);
    EXPECT_EQ(source, copied);
    auto release = [&source](int* allocation) {
        Traits::destroy(source, allocation);
        Traits::deallocate(source, allocation, 1);
    };
    std::unique_ptr<int, decltype(release)> value(Traits::allocate(copied, 1), release);
    Traits::construct(copied, value.get(), 97);
    EXPECT_EQ(*value, 97);
    value.reset();
    value.reset(Traits::allocate(source, 1));
    Traits::construct(copied, value.get(), 101);
    EXPECT_EQ(*value, 101);
}
