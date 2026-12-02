import std;
import star.memory;

#include "gtest/gtest.h"

TEST(MemoryTest, FailedReallocationPreservesOwnedBytes) {
    constexpr std::size_t SIZE = 513;
    Star::MemoryAllocation data;
    ASSERT_TRUE(data.resize(SIZE));
    for (std::size_t i = 0; i < SIZE; ++i)
        data.span()[i] = static_cast<char>(i);

    ASSERT_FALSE(data.resize(std::numeric_limits<std::size_t>::max()));
    ASSERT_EQ(data.size(), SIZE);
    for (std::size_t i = 0; i < SIZE; ++i)
        EXPECT_EQ(data.span()[i], static_cast<char>(i));
}

TEST(MemoryTest, FirstAllocationOnFreshThreadCanShrinkTransferredBytes) {
    constexpr std::size_t SIZE = 1024;
    constexpr std::size_t RESIZED_SIZE = 768;
    Star::MemoryAllocation data;
    ASSERT_TRUE(data.resize(SIZE));
    for (std::size_t i = 0; i < SIZE; ++i)
        data.span()[i] = static_cast<char>(i);

    std::thread consumer([owned = std::move(data), &data]() mutable {
        ASSERT_TRUE(owned.resize(RESIZED_SIZE));
        data = std::move(owned);
        EXPECT_TRUE(owned.span().empty());
    });
    consumer.join();
    ASSERT_EQ(data.size(), RESIZED_SIZE);
    for (std::size_t i = 0; i < RESIZED_SIZE; ++i)
        EXPECT_EQ(data.span()[i], static_cast<char>(i));
    EXPECT_TRUE(data.resize(0));
    EXPECT_TRUE(data.span().empty());
}

TEST(MemoryTest, LargeAlignedObjectsTransferAcrossThreads) {
    // Keep type alignment within the Windows x64 ABI limit; test larger allocations below.
    struct alignas(8192) Value {
        std::array<unsigned char, 257> bytes{};
    };
    auto values = std::make_unique<Value[]>(2);
    for (std::size_t i = 0; i < values[0].bytes.size(); ++i) {
        values[0].bytes[i] = static_cast<unsigned char>(i);
        values[1].bytes[i] = static_cast<unsigned char>(i + 17);
    }
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(values.get()) % alignof(Value), 0u);

    bool intact = true;
    std::thread consumer([owned = std::move(values), &intact] {
        for (std::size_t i = 0; i < owned[0].bytes.size(); ++i) {
            intact &= owned[0].bytes[i] == static_cast<unsigned char>(i);
            intact &= owned[1].bytes[i] == static_cast<unsigned char>(i + 17);
        }
    });
    consumer.join();
    EXPECT_TRUE(intact);
}

TEST(MemoryTest, LargeDynamicAlignmentTransfersAcrossThreads) {
    constexpr std::size_t ALIGNMENT = 131072;
    constexpr std::size_t PAYLOAD_SIZE = 257;
    auto release = [](unsigned char* ptr) {
        ::operator delete[](ptr, std::align_val_t{ALIGNMENT});
    };
    std::unique_ptr<unsigned char[], decltype(release)> bytes(static_cast<unsigned char*>(
                                                                  ::operator new[](2 * ALIGNMENT,
                                                                                   std::align_val_t{
                                                                                       ALIGNMENT})),
                                                              release);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(bytes.get()) % ALIGNMENT, 0u);
    for (std::size_t i = 0; i < PAYLOAD_SIZE; ++i) {
        bytes[i] = static_cast<unsigned char>(i);
        bytes[ALIGNMENT + i] = static_cast<unsigned char>(i + 17);
    }

    bool intact = true;
    std::thread consumer([owned = std::move(bytes), &intact] {
        for (std::size_t i = 0; i < PAYLOAD_SIZE; ++i) {
            intact &= owned[i] == static_cast<unsigned char>(i);
            intact &= owned[ALIGNMENT + i] == static_cast<unsigned char>(i + 17);
        }
    });
    consumer.join();
    EXPECT_TRUE(intact);
}

TEST(MemoryTest, ImpossibleNothrowAllocationsReturnNull) {
    auto size = std::numeric_limits<std::size_t>::max();
    auto plain = ::operator new(size, std::nothrow);
    auto aligned = ::operator new(size, std::align_val_t{128}, std::nothrow);
    EXPECT_EQ(plain, nullptr);
    EXPECT_EQ(aligned, nullptr);
    ::operator delete(plain, std::nothrow);
    ::operator delete(aligned, std::align_val_t{128}, std::nothrow);
}

#if GTEST_HAS_DEATH_TEST
TEST(MemoryTest, ImpossibleThrowingAllocationsTerminate) {
    auto oldStyle = GTEST_FLAG_GET(death_test_style);
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            std::set_terminate([] { std::_Exit(73); });
            auto ptr = ::operator new(std::numeric_limits<std::size_t>::max());
            ::operator delete(ptr);
            std::_Exit(1);
        },
        testing::ExitedWithCode(73), "");
    EXPECT_EXIT(
        {
            std::set_terminate([] { std::_Exit(73); });
            auto ptr =
                ::operator new(std::numeric_limits<std::size_t>::max(), std::align_val_t{128});
            ::operator delete(ptr, std::align_val_t{128});
            std::_Exit(1);
        },
        testing::ExitedWithCode(73), "");
    GTEST_FLAG_SET(death_test_style, std::move(oldStyle));
}
#endif
