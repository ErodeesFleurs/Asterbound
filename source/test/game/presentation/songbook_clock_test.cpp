import std;
import star.songbook;
import star.string;
import star.test_check;

#include "gtest/gtest.h"

using namespace Star;

TEST(SongbookTest, NamedClockGraceAndBackwardTime) {
    SongbookSynchronization clocks;
    auto old = clocks.acquire("named", 88000, 10000);
    test_check(clocks.acquire("named", 0, 5000) == old,
               "backward wall time must not expire a named clock");

    old->heartbeat(4000);
    test_check(clocks.acquire("named", 0, 9000) == old,
               "five seconds of grace are inclusive after a backward heartbeat");
    auto replacement = clocks.acquire("named", 9100, 9001);
    test_check(replacement != old && replacement->epoch == 9100 && old->epoch == 88000,
               "expiry must replace the registry entry without mutating an existing timeline");
    old->heartbeat(9100);
    test_check(clocks.acquire("named", 0, 9190) == replacement,
               "retired owners cannot restore their timeline in the registry");

    auto minimum = std::numeric_limits<std::int64_t>::min();
    auto maximum = std::numeric_limits<std::int64_t>::max();
    auto rangeStart = clocks.acquire("full range", minimum, minimum);
    test_check(clocks.acquire("full range", maximum, maximum) != rangeStart,
               "expiry must not overflow the signed epoch range");
}

TEST(SongbookTest, RemoteWireEpochsAreIndependent) {
    SongbookSynchronization clocks;
    auto local = clocks.acquire("named", 1000, 1000);
    test_check(clocks.acquire_remote("named", 5000, 1001, 1001) == local,
               "an unbound local timeline can bind a remote epoch within one millisecond of the "
               "translated start");
    test_check(local->wire_epoch_for(5200) == 5000,
               "the first wire epoch binding must survive a later local publication");
    test_check(clocks.acquire_remote("named", 5000, 1250, 1002) == local,
               "a bound timeline must match by wire identity despite a different translation");
    auto changed = clocks.acquire_remote("named", 5200, 1000, 1003);
    test_check(changed != local && changed->epoch == 1000 && local->epoch == 1000,
               "a distinct published wire epoch must use its own timeline even for the same "
               "translated start");
    test_check(clocks.acquire_remote("named", 5200, 1020, 1004) == changed,
               "subsequent members of the authoritative generation must share that timeline");
    test_check(clocks.acquire("named", 0, 1004) == local,
               "a separate remote generation must not displace an active locally created named "
               "timeline");

    auto firstRemote = clocks.acquire_remote("remote only", 6100, 1000, 1005);
    auto secondRemote = clocks.acquire_remote("remote only", 6200, 1070, 1006);
    test_check(clocks.acquire_remote("remote only", 6100, 1080, 1007) == firstRemote &&
                   firstRemote->epoch == 1000,
               "an older authoritative generation stays usable for peers still playing it");
    test_check(clocks.acquire("remote only", 0, 1008) == secondRemote,
               "the new remote-only generation remains the named default when an older peer joins");
}

TEST(SongbookTest, AnonymousJoinAndIncrementalRetirement) {
    SongbookSynchronization clocks;
    using WeakClock = std::weak_ptr<SongbookSynchronization::TimeSource>;
    WeakClock anonymous;
    {
        auto first = clocks.acquire_anonymous("19838241", 1000, 1000);
        anonymous = first;
        test_check(clocks.acquire("19838241", 0, 1001) == first,
                   "the advertised anonymous label must be joinable by name");
        test_check(first->wire_epoch_for(5000) == 5000 &&
                       clocks.acquire_remote("19838241", 5000, 1090, 1001) == first,
                   "a peer using the advertised label and wire epoch must also find the anonymous "
                   "timeline");
    }
    test_check(anonymous.expired(),
               "the registry must not own an anonymous timeline after all players leave");
    test_check(clocks.acquire("19838241", 2100, 1002)->epoch == 2100,
               "a dead anonymous label can select a fresh timeline");

    std::vector<WeakClock> retired;
    for (std::int64_t wireEpoch = 0; wireEpoch != 64; ++wireEpoch)
        retired.emplace_back(clocks.acquire_remote("retire", wireEpoch, wireEpoch, 1000));
    auto expired = [](WeakClock const& clock) { return clock.expired(); };
    test_check(std::ranges::none_of(retired, expired),
               "named remote generations must retain the five-second grace");
    auto pump = clocks.acquire("sweep", 7000, 7000);
    test_check(!std::ranges::all_of(retired, expired),
               "a single join must not sweep a whole backlog of generations");
    for (int join = 0; join != 64; ++join)
        test_check(clocks.acquire("sweep", 0, 7000) == pump,
                   "sweeping must not retire a fresh unrelated generation");
    test_check(std::ranges::all_of(retired, expired),
               "bounded acquisition sweeps must eventually free expired generations");
}
