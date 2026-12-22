import std;
import star.format;
import star.logging;
import star.map;
import star.string;
import star.thread;

#include "gtest/gtest.h"

using namespace Star;

TEST(LogMapTest, SortedSnapshotsAndFailedDrainsPreserveNewWrites) {
    LogMap logMap;
    logMap.set_value("z", "initial");
    logMap.set_value("a", "retry");
    auto snapshot = logMap.snapshot();
    ASSERT_EQ(snapshot.size(), 2u);
    EXPECT_EQ(snapshot.begin()->first, "a");
    EXPECT_EQ(snapshot.rbegin()->first, "z");

    logMap.set_value("z", "before drain");
    auto drained = logMap.drain();
    ASSERT_EQ(drained.size(), 2u);
    EXPECT_EQ(drained.begin()->first, "a");
    EXPECT_EQ(drained.rbegin()->second, "before drain");
    EXPECT_EQ(snapshot.value("z"), "initial");
    EXPECT_TRUE(logMap.snapshot().empty());

    logMap.set_value("z", "after drain");
    logMap.set_value("b", "new key");
    logMap.restore_missing(drained);
    Map<String, String> expected{{"a", "retry"}, {"b", "new key"}, {"z", "after drain"}};
    EXPECT_EQ(logMap.drain(), expected);
    EXPECT_TRUE(logMap.drain().empty());
}

TEST(LogMapTest, ConcurrentWriterAndDrainsAccountForEveryKeyOnce) {
    LogMap logMap;
    constexpr unsigned ROUNDS = 256;
    std::barrier rendezvous(2);
    auto writer = ThreadFunction<void>::create(
        [&]() -> std::expected<void, StarException> {
            for (unsigned i = 0; i < ROUNDS; ++i) {
                rendezvous.arrive_and_wait();
                logMap.set_value(Star::format("k{}", i), "written");
            }
            return {};
        },
        "LogMapWriter");
    ASSERT_TRUE(writer) << writer.error().what();

    Map<String, String> collected;
    for (unsigned i = 0; i < ROUNDS; ++i) {
        rendezvous.arrive_and_wait();
        EXPECT_TRUE(collected.merge(logMap.drain()));
    }
    ASSERT_TRUE(writer->finish());
    EXPECT_TRUE(collected.merge(logMap.drain()));
    EXPECT_EQ(collected.size(), ROUNDS);
    for (unsigned i = 0; i < ROUNDS; ++i)
        EXPECT_EQ(collected.value(Star::format("k{}", i)), "written");
}
