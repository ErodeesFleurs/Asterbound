#define STEAM_API_EXPORTS
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
import star.steam_dispatch;
import star.format;

import std;

#include "gtest/gtest.h"

namespace {
struct Packet {
    int callback;
    std::vector<unsigned char> payload;
};

struct ApiResult {
    Packet packet;
    bool failed;
};

struct ManualApi {
    std::deque<Packet> callbacks;
    std::map<SteamAPICall_t, ApiResult> results;
    bool outstanding = false;

    template <typename Event>
    static Packet packet(Event const& event) {
        Packet packet{Event::k_iCallback, std::vector<unsigned char>(sizeof(event))};
        std::memcpy(packet.payload.data(), &event, sizeof(event));
        return packet;
    }

    template <typename Event>
    void enqueue(Event const& event) {
        callbacks.push_back(packet(event));
    }

    void stats(uint64 game) {
        UserStatsReceived_t event{};
        event.m_nGameID = game;
        enqueue(event);
    }

    void result(SteamAPICall_t call, PublishedFileId_t file, bool failed) {
        CreateItemResult_t event{};
        event.m_eResult = failed ? k_EResultFail : k_EResultOK;
        event.m_nPublishedFileId = file;
        results.emplace(call, ApiResult{packet(event), failed});
    }

    void complete(SteamAPICall_t call, uint32 size = sizeof(CreateItemResult_t)) {
        SteamAPICallCompleted_t event{};
        event.m_hAsyncCall = call;
        event.m_iCallback = CreateItemResult_t::k_iCallback;
        event.m_cubParam = size;
        enqueue(event);
    }
};

thread_local std::optional<std::reference_wrapper<ManualApi>> gApi;

struct StatsObserver {
    std::vector<uint64> received;
    std::function<std::expected<void, Star::StarException>()> action;
    [[nodiscard]] std::expected<void, Star::StarException> receive(UserStatsReceived_t& event) {
        uint64 game = event.m_nGameID;
        received.push_back(game);
        if (action)
            return action();
        return {};
    }
};

struct ResultObserver {
    std::vector<std::pair<PublishedFileId_t, bool>> received;
    std::function<std::expected<void, Star::StarException>(PublishedFileId_t)> action;
    [[nodiscard]] std::expected<void, Star::StarException> receive(CreateItemResult_t& event,
                                                                   bool failed) {
        PublishedFileId_t file = event.m_nPublishedFileId;
        received.emplace_back(file, failed);
        if (action)
            return action(file);
        return {};
    }
};

class SteamDispatchTest : public testing::Test {
protected:
    void SetUp() override {
        gApi = std::ref(runtime);
        ASSERT_TRUE(dispatch.initialize());
    }
    void TearDown() override {
        EXPECT_FALSE(runtime.outstanding);
        EXPECT_TRUE(runtime.callbacks.empty());
        gApi.reset();
    }
    ManualApi runtime;
    Star::SteamDispatch dispatch;
};
}  // namespace

// A stateful C-ABI fixture: callback storage remains outstanding until freed.
// It deliberately refuses a second fetch during delivery, as the SDK requires.
S_API void S_CALLTYPE SteamAPI_ManualDispatch_Init() {}
S_API HSteamPipe S_CALLTYPE SteamAPI_GetHSteamPipe() {
    return 1;
}
S_API void S_CALLTYPE SteamAPI_ReleaseCurrentThreadMemory() {}
S_API void S_CALLTYPE SteamAPI_ManualDispatch_RunFrame(HSteamPipe) {}
S_API bool S_CALLTYPE SteamAPI_ManualDispatch_GetNextCallback(HSteamPipe, CallbackMsg_t* out) {
    EXPECT_FALSE(gApi->get().outstanding);
    if (gApi->get().outstanding || gApi->get().callbacks.empty())
        return false;
    auto& packet = gApi->get().callbacks.front();
    out->m_hSteamUser = 1;
    out->m_iCallback = packet.callback;
    out->m_pubParam = packet.payload.data();
    out->m_cubParam = static_cast<int>(packet.payload.size());
    gApi->get().outstanding = true;
    return true;
}
S_API void S_CALLTYPE SteamAPI_ManualDispatch_FreeLastCallback(HSteamPipe) {
    EXPECT_TRUE(gApi->get().outstanding);
    if (gApi->get().outstanding) {
        gApi->get().callbacks.pop_front();
        gApi->get().outstanding = false;
    }
}
S_API bool S_CALLTYPE SteamAPI_ManualDispatch_GetAPICallResult(HSteamPipe, SteamAPICall_t call,
                                                               void* out, int size, int callback,
                                                               bool* failed) {
    auto found = gApi->get().results.find(call);
    if (found == gApi->get().results.end() || found->second.packet.callback != callback ||
        found->second.packet.payload.size() != static_cast<std::size_t>(size))
        return false;
    std::memcpy(out, found->second.packet.payload.data(), size);
    *failed = found->second.failed;
    return true;
}

TEST_F(SteamDispatchTest, InvalidCompletionHandleCannotSelectABroadcastSubscriber) {
    StatsObserver observer;
    Star::SteamCallback<StatsObserver, UserStatsReceived_t> subscription(dispatch, observer,
                                                                         &StatsObserver::receive);
    SteamAPICallCompleted_t completion{};
    completion.m_hAsyncCall = k_uAPICallInvalid;
    completion.m_iCallback = UserStatsReceived_t::k_iCallback;
    completion.m_cubParam = sizeof(UserStatsReceived_t);
    runtime.enqueue(completion);
    runtime.stats(41);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(observer.received, (std::vector<uint64>{41}));
}

TEST_F(SteamDispatchTest, NewSubscriptionStartsWithTheNextEvent) {
    using Callback = Star::SteamCallback<StatsObserver, UserStatsReceived_t>;
    StatsObserver older, newer, added;
    std::optional<Callback> late;
    std::vector<int> order;
    older.action = [&] {
        order.push_back(1);
        return std::expected<void, Star::StarException>{};
    };
    newer.action = [&] {
        order.push_back(2);
        if (!late)
            late.emplace(dispatch, added, &StatsObserver::receive);
        return std::expected<void, Star::StarException>{};
    };
    added.action = [&] {
        order.push_back(3);
        return std::expected<void, Star::StarException>{};
    };
    Callback first(dispatch, older, &StatsObserver::receive);
    Callback second(dispatch, newer, &StatsObserver::receive);
    runtime.stats(41);
    runtime.stats(42);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(order, (std::vector<int>{2, 1, 3, 2, 1}));
    EXPECT_EQ(added.received, (std::vector<uint64>{42}));
}

TEST_F(SteamDispatchTest, UnavailableCallResultDeliversFailureOnlyOnce) {
    ResultObserver observer;
    Star::SteamCallResult<ResultObserver, CreateItemResult_t> call(dispatch, 5, observer,
                                                                   &ResultObserver::receive);
    runtime.complete(5);
    ASSERT_TRUE(dispatch.run_callbacks());
    ASSERT_EQ(observer.received.size(), 1u);
    EXPECT_TRUE(observer.received.front().second);
    runtime.result(5, 505, false);
    runtime.complete(5);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(observer.received.size(), 1u);
}

TEST_F(SteamDispatchTest, CancellationDuringDeliveryPreservesRemainingCallbacks) {
    using Callback = Star::SteamCallback<StatsObserver, UserStatsReceived_t>;
    StatsObserver survivor, victim, controller;
    auto surviving = std::make_unique<Callback>(dispatch, survivor, &StatsObserver::receive);
    auto removed = std::make_unique<Callback>(dispatch, victim, &StatsObserver::receive);
    auto current = std::make_unique<Callback>(dispatch, controller, &StatsObserver::receive);
    controller.action = [&]() -> std::expected<void, Star::StarException> {
        current.reset();
        removed.reset();
        return dispatch.run_callbacks();
    };
    runtime.stats(11);
    runtime.stats(12);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(controller.received, (std::vector<uint64>{11}));
    EXPECT_EQ(victim.received, (std::vector<uint64>{}));
    EXPECT_EQ(survivor.received, (std::vector<uint64>{11, 12}));
}

TEST_F(SteamDispatchTest, ErrorDoesNotPoisonNextPumpOrRetainCallbackStorage) {
    StatsObserver observer;
    Star::SteamCallback<StatsObserver, UserStatsReceived_t> callback(dispatch, observer,
                                                                     &StatsObserver::receive);
    observer.action = []() -> std::expected<void, Star::StarException> {
        return std::unexpected(Star::StarException("handler failure"));
    };
    runtime.stats(13);
    runtime.stats(14);
    auto failed = dispatch.run_callbacks();
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<Star::StarException>());
    EXPECT_NE(std::string_view(failed.error().what()).find("handler failure"),
              std::string_view::npos);
    EXPECT_FALSE(runtime.outstanding);
    observer.action = {};
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(observer.received, (std::vector<uint64>{13, 14}));
}

TEST_F(SteamDispatchTest, OneShotResultsCanRearmAndPropagateIoFailure) {
    using Result = Star::SteamCallResult<ResultObserver, CreateItemResult_t>;
    ResultObserver observer;
    auto current = std::make_unique<Result>(dispatch, 1, observer, &ResultObserver::receive);
    observer.action = [&](PublishedFileId_t file) -> std::expected<void, Star::StarException> {
        if (file == 101)
            current = std::make_unique<Result>(dispatch, 2, observer, &ResultObserver::receive);
        return {};
    };
    auto abandonedObserver = std::make_unique<ResultObserver>();
    auto abandoned =
        std::make_unique<Result>(dispatch, 3, *abandonedObserver, &ResultObserver::receive);
    abandoned.reset();
    abandonedObserver.reset();
    runtime.result(1, 101, false);
    runtime.result(2, 202, true);
    runtime.result(3, 303, false);
    runtime.complete(1);
    runtime.complete(2);
    runtime.complete(1);
    runtime.complete(3);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(observer.received,
              (std::vector<std::pair<PublishedFileId_t, bool>>{{101, false}, {202, true}}));
}

TEST_F(SteamDispatchTest, IncorrectPayloadSizesReportErrorsWithoutLosingValidResults) {
    StatsObserver stats;
    ResultObserver result;
    Star::SteamCallback<StatsObserver, UserStatsReceived_t> callback(dispatch, stats,
                                                                     &StatsObserver::receive);
    Star::SteamCallResult<ResultObserver, CreateItemResult_t> call(dispatch, 4, result,
                                                                   &ResultObserver::receive);
    runtime.stats(15);
    runtime.callbacks.back().payload.resize(sizeof(UserStatsReceived_t) - 1);
    runtime.stats(16);
    runtime.result(4, 404, false);
    runtime.complete(4, sizeof(CreateItemResult_t) - 1);
    runtime.complete(4);
    auto invalidStats = dispatch.run_callbacks();
    ASSERT_FALSE(invalidStats);
    EXPECT_TRUE(invalidStats.error().is<Star::StarException>());
    EXPECT_FALSE(runtime.outstanding);
    auto invalidResult = dispatch.run_callbacks();
    ASSERT_FALSE(invalidResult);
    EXPECT_TRUE(invalidResult.error().is<Star::StarException>());
    EXPECT_FALSE(runtime.outstanding);
    ASSERT_TRUE(dispatch.run_callbacks());
    EXPECT_EQ(stats.received, (std::vector<uint64>{16}));
    EXPECT_EQ(result.received, (std::vector<std::pair<PublishedFileId_t, bool>>{{404, false}}));
}
