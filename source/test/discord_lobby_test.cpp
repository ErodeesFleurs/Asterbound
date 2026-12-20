#include "discord/ffi.h"

import std;
import star.format;
import star.logging;
import star.string;
import star.list;
import star.byte_array;
import star.host_address;
import star.rpc_promise;
import star.p2p_networking_service;
import star.p2p_networking_service_pc;
import star.platform_services_pc;

#include "gtest/gtest.h"

namespace {

// Only the SDK C ABI is replaced. The SDK C++ wrappers and both PC services are
// real. Completions are delivered by the real platform event thread, never
// inline under a service lock. Tests explicitly release asynchronous completions.
class DiscordApi {
public:
    using LobbyCallback = void(DISCORD_API*)(void*, EDiscordResult, DiscordLobby*);
    struct LobbyCompletion {
        void* data;
        LobbyCallback callback;
    };
    struct ActivityCompletion {
        void* data;
        void(DISCORD_API* callback)(void*, EDiscordResult);
    };
    struct Calls {
        unsigned transactions = 0;
        unsigned creations = 0;
        unsigned remoteConnections = 0;
        std::vector<DiscordLobbyId> networks;
        std::vector<std::tuple<DiscordLobbyId, uint8_t, bool>> channels;
        std::vector<DiscordLobbyId> disconnectedNetworks;
        std::vector<DiscordLobbyId> deletedLobbies;
        std::vector<DiscordLobbyId> departedLobbies;
        std::vector<DiscordActivity> activities;
        std::vector<std::pair<DiscordUserId, EDiscordActivityJoinRequestReply>> replies;
    };

    DiscordApi() {
        core.destroy = destroy_;
        core.run_callbacks = run_callbacks_;
        core.set_log_hook = set_log_hook_;
        core.get_user_manager = get_user_manager_;
        core.get_activity_manager = get_activity_manager_;
        core.get_lobby_manager = get_lobby_manager_;
        user_.get_current_user = get_current_user_;
        activity_.register_command = register_command_;
        activity_.update_activity = update_activity_;
        activity_.send_request_reply = send_request_reply_;
        lobby_.get_lobby_create_transaction = get_create_transaction_;
        lobby_.create_lobby = create_lobby_;
        lobby_.delete_lobby = delete_lobby_;
        lobby_.disconnect_lobby = disconnect_lobby_;
        lobby_.connect_lobby = connect_lobby_;
        lobby_.connect_network = connect_network_;
        lobby_.disconnect_network = disconnect_network_;
        lobby_.open_network_channel = open_network_channel_;
        lobby_.flush_network = flush_network_;
        transaction_.set_capacity = set_capacity_;
        transaction_.set_type = set_type_;
    }

    void enqueue(std::function<void()> callback) {
        std::lock_guard lock(mutex_);
        callbacks_.push_back(std::move(callback));
    }

    bool synchronize() {
        auto completed = std::make_shared<std::promise<void>>();
        auto future = completed->get_future();
        enqueue([completed] { completed->set_value(); });
        return future.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
    }

    void fail_cycle(std::function<void()> nextCycle) {
        enqueue([this, nextCycle = std::move(nextCycle)]() mutable {
            callbackResult_ = DiscordResult_InternalError;
            flushResult_ = DiscordResult_NotFound;
            afterFailedFlush_ = std::move(nextCycle);
        });
    }

    void stop(bool duringFlush) {
        enqueue([this, duringFlush] {
            (duringFlush ? flushResult_ : callbackResult_) = DiscordResult_NotRunning;
        });
    }

    void publish_user(EDiscordResult result = DiscordResult_Ok, DiscordUserId id = 7) {
        enqueue([this, result, id] {
            userResult_ = result;
            userId_ = id;
            params.user_events->on_current_user_update(params.event_data);
        });
    }

    bool complete_creation(EDiscordResult result) {
        LobbyCompletion creation;
        {
            std::lock_guard lock(mutex_);
            if (pendingCreations_.empty())
                return false;
            creation = pendingCreations_.front();
            pendingCreations_.pop_front();
        }
        enqueue([creation, result] {
            DiscordLobby created{};
            created.id = 42;
            created.owner_id = 7;
            std::strcpy(created.secret, "test-lobby-secret");
            // The SDK wrapper dereferences this pointer even on failed completions.
            creation.callback(creation.data, result, &created);
        });
        return true;
    }

    bool complete_connection(EDiscordResult result) {
        LobbyCompletion connection;
        {
            std::lock_guard lock(mutex_);
            if (pendingConnections_.empty())
                return false;
            connection = pendingConnections_.front();
            pendingConnections_.pop_front();
        }
        enqueue([connection, result] {
            DiscordLobby value{};
            connection.callback(connection.data, result, &value);
        });
        return true;
    }

    bool complete_activity(EDiscordResult result) {
        ActivityCompletion completion;
        {
            std::lock_guard lock(mutex_);
            if (pendingActivities_.empty())
                return false;
            completion = pendingActivities_.front();
            pendingActivities_.pop_front();
        }
        enqueue([completion, result] { completion.callback(completion.data, result); });
        return true;
    }

    Calls snapshot() {
        std::lock_guard lock(mutex_);
        return calls_;
    }

    static DiscordApi* gActive;
    IDiscordCore core{};
    DiscordCreateParams params{};
    bool destroyed = false;
    EDiscordResult registrationResult = DiscordResult_Ok;
    bool rejectNextCapacity = false;
private:
    // Used exclusively inside the SDK callback thread.
    EDiscordResult userResult_ = DiscordResult_Ok;
    DiscordUserId userId_ = 7;
    EDiscordResult callbackResult_ = DiscordResult_Ok;
    EDiscordResult flushResult_ = DiscordResult_Ok;
    std::function<void()> afterFailedFlush_;
    bool stopped_ = false;
    static void DISCORD_API destroy_(IDiscordCore*) {
        std::lock_guard lock(gActive->mutex_);
        EXPECT_TRUE(gActive->callbacks_.empty());
        EXPECT_TRUE(gActive->pendingCreations_.empty());
        EXPECT_TRUE(gActive->pendingConnections_.empty());
        EXPECT_TRUE(gActive->pendingActivities_.empty());
        gActive->destroyed = true;
    }

    static EDiscordResult DISCORD_API run_callbacks_(IDiscordCore*) {
        EXPECT_FALSE(gActive->stopped_) << "Polled Discord after it stopped";
        for (;;) {
            std::function<void()> callback;
            {
                std::lock_guard lock(gActive->mutex_);
                if (gActive->callbacks_.empty())
                    break;
                callback = std::move(gActive->callbacks_.front());
                gActive->callbacks_.pop_front();
            }
            callback();
        }
        auto result = std::exchange(gActive->callbackResult_, DiscordResult_Ok);
        if (result == DiscordResult_NotRunning)
            gActive->stopped_ = true;
        return result;
    }

    static void DISCORD_API set_log_hook_(IDiscordCore*, EDiscordLogLevel, void*,
                                          void(DISCORD_API*)(void*, EDiscordLogLevel,
                                                             char const*)) {}
    static IDiscordUserManager* DISCORD_API get_user_manager_(IDiscordCore*) {
        return &gActive->user_;
    }
    static IDiscordActivityManager* DISCORD_API get_activity_manager_(IDiscordCore*) {
        return &gActive->activity_;
    }
    static IDiscordLobbyManager* DISCORD_API get_lobby_manager_(IDiscordCore*) {
        return &gActive->lobby_;
    }
    static EDiscordResult DISCORD_API get_current_user_(IDiscordUserManager*, DiscordUser* out) {
        if (gActive->userResult_ != DiscordResult_Ok)
            return gActive->userResult_;
        *out = {};
        out->id = gActive->userId_;
        std::strcpy(out->username, "regression-user");
        return DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API register_command_(IDiscordActivityManager*, char const*) {
        return gActive->registrationResult;
    }
    static void DISCORD_API update_activity_(IDiscordActivityManager*, DiscordActivity* value,
                                             void* data,
                                             void(DISCORD_API* callback)(void*, EDiscordResult)) {
        std::lock_guard lock(gActive->mutex_);
        gActive->calls_.activities.push_back(*value);
        gActive->pendingActivities_.push_back({data, callback});
    }
    static void DISCORD_API send_request_reply_(IDiscordActivityManager*, DiscordUserId id,
                                                EDiscordActivityJoinRequestReply reply, void* data,
                                                void(DISCORD_API* callback)(void*,
                                                                            EDiscordResult)) {
        {
            std::lock_guard lock(gActive->mutex_);
            gActive->calls_.replies.emplace_back(id, reply);
        }
        gActive->enqueue([data, callback] { callback(data, DiscordResult_NotFound); });
    }
    static EDiscordResult DISCORD_API get_create_transaction_(IDiscordLobbyManager*,
                                                              IDiscordLobbyTransaction** out) {
        std::lock_guard lock(gActive->mutex_);
        ++gActive->calls_.transactions;
        *out = &gActive->transaction_;
        return DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API set_capacity_(IDiscordLobbyTransaction*, uint32_t) {
        return std::exchange(gActive->rejectNextCapacity, false) ? DiscordResult_InvalidPayload
                                                                 : DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API set_type_(IDiscordLobbyTransaction*, EDiscordLobbyType) {
        return DiscordResult_Ok;
    }
    static void DISCORD_API create_lobby_(IDiscordLobbyManager*, IDiscordLobbyTransaction*,
                                          void* data, LobbyCallback callback) {
        std::lock_guard lock(gActive->mutex_);
        ++gActive->calls_.creations;
        gActive->pendingCreations_.push_back({data, callback});
    }
    static void DISCORD_API delete_lobby_(IDiscordLobbyManager*, DiscordLobbyId id, void* data,
                                          void(DISCORD_API* callback)(void*, EDiscordResult)) {
        {
            std::lock_guard lock(gActive->mutex_);
            gActive->calls_.deletedLobbies.push_back(id);
        }
        gActive->enqueue([data, callback] { callback(data, DiscordResult_Ok); });
    }
    static void DISCORD_API disconnect_lobby_(IDiscordLobbyManager*, DiscordLobbyId id, void* data,
                                              void(DISCORD_API* callback)(void*, EDiscordResult)) {
        {
            std::lock_guard lock(gActive->mutex_);
            gActive->calls_.departedLobbies.push_back(id);
        }
        gActive->enqueue([data, callback] { callback(data, DiscordResult_Ok); });
    }
    static void DISCORD_API connect_lobby_(IDiscordLobbyManager*, DiscordLobbyId,
                                           DiscordLobbySecret, void* data, LobbyCallback callback) {
        std::lock_guard lock(gActive->mutex_);
        ++gActive->calls_.remoteConnections;
        gActive->pendingConnections_.push_back({data, callback});
    }
    static EDiscordResult DISCORD_API connect_network_(IDiscordLobbyManager*, DiscordLobbyId id) {
        std::lock_guard lock(gActive->mutex_);
        gActive->calls_.networks.push_back(id);
        return DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API disconnect_network_(IDiscordLobbyManager*,
                                                          DiscordLobbyId id) {
        std::lock_guard lock(gActive->mutex_);
        gActive->calls_.disconnectedNetworks.push_back(id);
        return DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API open_network_channel_(IDiscordLobbyManager*,
                                                            DiscordLobbyId id, uint8_t channel,
                                                            bool reliable) {
        std::lock_guard lock(gActive->mutex_);
        gActive->calls_.channels.emplace_back(id, channel, reliable);
        return DiscordResult_Ok;
    }
    static EDiscordResult DISCORD_API flush_network_(IDiscordLobbyManager*) {
        EXPECT_FALSE(gActive->stopped_) << "Flushed Discord after it stopped";
        auto result = std::exchange(gActive->flushResult_, DiscordResult_Ok);
        if (result == DiscordResult_NotRunning)
            gActive->stopped_ = true;
        else if (result != DiscordResult_Ok)
            gActive->enqueue(std::move(gActive->afterFailedFlush_));
        return result;
    }

    IDiscordUserManager user_{};
    IDiscordActivityManager activity_{};
    IDiscordLobbyManager lobby_{};
    IDiscordLobbyTransaction transaction_{};
    std::mutex mutex_;
    std::deque<std::function<void()>> callbacks_;
    std::deque<LobbyCompletion> pendingCreations_;
    std::deque<LobbyCompletion> pendingConnections_;
    std::deque<ActivityCompletion> pendingActivities_;
    Calls calls_;
};

DiscordApi* DiscordApi::gActive = nullptr;

class DiscordLobbyTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(DiscordApi::gActive, nullptr);
        DiscordApi::gActive = &api;
        logger.remove_stdout_sink();
        logger.add_sink(disconnectSink);
        auto created = Star::PcPlatformServices::create(logger, "test-starbound", {});
        ASSERT_TRUE(created) << created.error().what();
        platform = std::move(*created);
        networking = platform->p2p_networking_service();
        ASSERT_TRUE(networking);
        api.publish_user();
        ASSERT_TRUE(api.synchronize());
        ASSERT_TRUE(platform->update());
    }

    void TearDown() override {
        if (networking)
            EXPECT_TRUE(networking->withdraw_join_policy());
        if (networking && !disconnected) {
            // Drain every SDK-owned std::function before releasing its service/state.
            while (api.complete_creation(DiscordResult_InvalidCommand)) {}
            while (api.complete_connection(DiscordResult_InvalidCommand)) {}
            while (api.complete_activity(DiscordResult_Ok)) {}
            EXPECT_TRUE(api.synchronize());
            EXPECT_TRUE(api.synchronize());
        }
        networking.reset();
        platform.reset();
        EXPECT_TRUE(api.destroyed);
        DiscordApi::gActive = nullptr;
    }

    void enqueue_join(char const* command) {
        api.enqueue([this, command] {
            api.params.activity_events->on_activity_join(api.params.event_data, command);
        });
    }

    void enqueue_request(DiscordUserId id) {
        api.enqueue([this, id] {
            DiscordUser requester{};
            requester.id = id;
            api.params.activity_events->on_activity_join_request(api.params.event_data, &requester);
        });
    }

    // A stopped worker cannot service synchronize(). Wait for its disconnect
    // diagnostic instead, then cross the SDK lock before observing platform state.
    struct DisconnectSink final : Star::LogSink {
        std::promise<void> stopped;
        unsigned warnings = 0;
        std::expected<void, Star::StarException> log(std::string_view message,
                                                     Star::LogLevel) override {
            if (message.contains("Discord stopped") && ++warnings == 1)
                stopped.set_value();
            return {};
        }
    };

    void wait_for_disconnect() {
        disconnected = true;
        ASSERT_EQ(disconnectSink->stopped.get_future().wait_for(std::chrono::seconds(5)),
                  std::future_status::ready);
        ASSERT_TRUE(networking->set_activity_data("Playing", "After disconnect", 123, {}));
        EXPECT_TRUE(api.snapshot().activities.empty());
        EXPECT_TRUE(platform->update());
        EXPECT_TRUE(platform->update());
        EXPECT_EQ(disconnectSink->warnings, 1u);
    }

    bool disconnected = false;
    std::shared_ptr<DisconnectSink> disconnectSink = std::make_shared<DisconnectSink>();
    DiscordApi api;
    Star::Logger logger;
    std::unique_ptr<Star::PcPlatformServices> platform;
    std::shared_ptr<Star::P2PNetworkingService> networking;
};

using Networking = Star::P2PNetworkingService;
using JoinDecision = Star::P2PJoinRequestReply;
using JoinResult = std::expected<void, Star::StarException>;
using SdkJoinReply = std::pair<DiscordUserId, EDiscordActivityJoinRequestReply>;

JoinResult unexpected_join(Networking::JoinDestination&&) {
    return std::unexpected(Star::StarException("Unexpected join destination"));
}

JoinResult ignore_join_request(Networking::JoinRequest&& request) {
    return request.second.fulfill(JoinDecision::Ignore);
}

struct DiscordRegistrationFailure : DiscordLobbyTest {
    DiscordRegistrationFailure() {
        api.registrationResult = DiscordResult_InvalidCommand;
    }
};

}  // namespace

extern "C" EDiscordResult DISCORD_API DiscordCreate(DiscordVersion version,
                                                    DiscordCreateParams* params,
                                                    IDiscordCore** result) {
    if (!DiscordApi::gActive || version != DISCORD_VERSION)
        return DiscordResult_InternalError;
    EXPECT_EQ(params->flags, DiscordCreateFlags_NoRequireDiscord);
    DiscordApi::gActive->params = *params;
    *result = &DiscordApi::gActive->core;
    return DiscordResult_Ok;
}

TEST_F(DiscordRegistrationFailure, CanStillPublishActivity) {
    ASSERT_TRUE(networking->set_activity_data("In Game", "On ship", 123, {}));
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    auto calls = api.snapshot();
    ASSERT_EQ(calls.activities.size(), 1u);
    EXPECT_STREQ(calls.activities.front().details, "On ship");
}

TEST_F(DiscordLobbyTest, UnsupportedCreationKeepsPlatformAndRichPresenceAliveWithoutRetrying) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(networking->set_activity_data("Exploring", "Before downgrade", 123, {}));
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(api.complete_creation(DiscordResult_InvalidCommand));
    ASSERT_TRUE(api.synchronize());

    // This is the consumer-visible failure boundary that used to terminate play.
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(networking->poll());

    for (unsigned capacity : {4u, 8u, 16u}) {
        ASSERT_TRUE(networking->set_join_policy(false, {}));
        ASSERT_TRUE(
            networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{capacity}));
        ASSERT_TRUE(platform->update());
    }
    ASSERT_TRUE(networking->set_activity_data("Exploring", "After downgrade", 123, {}));
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());

    auto calls = api.snapshot();
    EXPECT_EQ(calls.transactions, 1u);
    EXPECT_EQ(calls.creations, 1u);
    EXPECT_TRUE(calls.networks.empty());
    ASSERT_EQ(calls.activities.size(), 2u);
    EXPECT_STREQ(calls.activities.back().state, "Exploring");
    EXPECT_STREQ(calls.activities.back().details, "After downgrade");
    EXPECT_STREQ(calls.activities.back().secrets.join, "");

    auto connected = networking->connect_to_peer(Star::P2PNetworkingPeerId("discord_9_42_secret"));
    ASSERT_FALSE(connected);
    EXPECT_EQ(api.snapshot().remoteConnections, 0u);
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest,
       ActivityFailureAfterUnsupportedLobbyIsNonfatalAndDoesNotRetryUnchangedPayload) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_InvalidCommand));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());

    ASSERT_TRUE(networking->set_activity_data("Exploring", "Failed presence", 123, {}));
    // Identical requests must not add work while the RPC is outstanding.
    ASSERT_TRUE(networking->set_activity_data("Exploring", "Failed presence", 123, {}));
    ASSERT_EQ(api.snapshot().activities.size(), 1u);
    ASSERT_TRUE(api.complete_activity(DiscordResult_InternalError));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(networking->poll());

    // A failed optional publish is still the last attempted payload, not a retry
    // trigger on every game update.
    for (unsigned i = 0; i != 3; ++i) {
        ASSERT_TRUE(networking->set_activity_data("Exploring", "Failed presence", 123, {}));
        ASSERT_TRUE(platform->update());
        ASSERT_TRUE(networking->poll());
    }
    EXPECT_EQ(api.snapshot().activities.size(), 1u);

    // Failure must release the in-flight guard so a changed payload can publish.
    ASSERT_TRUE(networking->set_activity_data("Exploring", "Recovered presence", 123, {}));
    ASSERT_EQ(api.snapshot().activities.size(), 2u);
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(networking->poll());
    ASSERT_TRUE(networking->set_activity_data("Exploring", "Recovered presence", 123, {}));
    auto calls = api.snapshot();
    ASSERT_EQ(calls.activities.size(), 2u);
    EXPECT_STREQ(calls.activities.back().details, "Recovered presence");
    EXPECT_STREQ(calls.activities.back().secrets.join, "");
    EXPECT_EQ(calls.creations, 1u);
    EXPECT_TRUE(calls.networks.empty());
}

TEST_F(DiscordLobbyTest, SuccessfulCreationConnectsReliableChannelAndPublishesJoinSecret) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(networking->set_activity_data("Hosting", "A local game", 456, {}));
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());

    auto calls = api.snapshot();
    EXPECT_EQ(calls.creations, 1u);
    EXPECT_EQ(calls.networks, (std::vector<DiscordLobbyId>{42}));
    EXPECT_EQ(calls.channels,
              (std::vector<std::tuple<DiscordLobbyId, uint8_t, bool>>{{42, 0, true}}));
    ASSERT_EQ(calls.activities.size(), 1u);
    EXPECT_STREQ(calls.activities.back().party.id, "42");
    EXPECT_STREQ(calls.activities.back().secrets.join, "connect:discord_7_42_test-lobby-secret");

    ASSERT_TRUE(networking->withdraw_join_policy());
    ASSERT_TRUE(api.synchronize());
    EXPECT_EQ(api.snapshot().disconnectedNetworks, (std::vector<DiscordLobbyId>{42}));
    EXPECT_EQ(api.snapshot().deletedLobbies, (std::vector<DiscordLobbyId>{42}));
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest, CancelledCreationFailureDoesNotDisableTheNextGeneration) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{4}));
    ASSERT_TRUE(networking->set_join_policy(false, {}));
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_InvalidCommand));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());

    ASSERT_TRUE(networking->set_join_policy(false, {}));
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{16}));
    EXPECT_EQ(api.snapshot().creations, 3u);
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(platform->update());
    EXPECT_EQ(api.snapshot().networks, (std::vector<DiscordLobbyId>{42, 42}));
}

TEST_F(DiscordLobbyTest, OtherCreationFailuresRemainDiagnosedAtThePlatformBoundary) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_InternalError));
    ASSERT_TRUE(api.synchronize());
    auto updated = platform->update();
    ASSERT_FALSE(updated);
    EXPECT_NE(std::string_view(updated.error().what()).find("Failed to create Discord lobby"),
              std::string_view::npos);
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest, ClosingDiscordDuringDispatchKeepsAddressJoinAndDropsDiscordRequests) {
    enqueue_request(9);
    ASSERT_TRUE(api.synchronize());
    auto request = networking->poll();
    ASSERT_TRUE(request && std::holds_alternative<Networking::JoinRequest>(*request));
    enqueue_request(10);
    enqueue_join("connect:address_127.0.0.1:21025");
    api.stop(false);
    ASSERT_NO_FATAL_FAILURE(wait_for_disconnect());

    ASSERT_TRUE(std::get<Networking::JoinRequest>(*request).second.fulfill(JoinDecision::Yes));
    auto event = networking->poll();
    ASSERT_TRUE(event && std::holds_alternative<Networking::JoinDestination>(*event));
    auto& destination = std::get<Networking::JoinDestination>(*event);
    ASSERT_TRUE(std::holds_alternative<Star::HostAddressWithPort>(destination));
    EXPECT_EQ(std::get<Star::HostAddressWithPort>(destination).port(), 21025);
    auto next = networking->poll();
    ASSERT_TRUE(next && std::holds_alternative<std::monostate>(*next));
    EXPECT_TRUE(api.snapshot().replies.empty());
    ASSERT_TRUE(networking->set_join_policy(true, Networking::JoinLocal{8}));
    EXPECT_EQ(api.snapshot().transactions, 0u);
}

TEST_F(DiscordLobbyTest, ClosingDiscordDuringFlushRetiresPeersWithoutCallingTheDeadLobby) {
    ASSERT_TRUE(networking->set_join_policy(true, Networking::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 9); });
    ASSERT_TRUE(api.synchronize());
    auto peers = networking->accept_p2_p_connections();
    ASSERT_EQ(peers.size(), 1u);
    ASSERT_TRUE(peers.front()->is_open());

    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 10); });
    enqueue_join("connect:discord_9_42_secret");
    api.stop(true);
    ASSERT_NO_FATAL_FAILURE(wait_for_disconnect());

    EXPECT_FALSE(peers.front()->is_open());
    auto sent = peers.front()->send_message(Star::ByteArray::from_string("test"));
    ASSERT_TRUE(sent);
    EXPECT_FALSE(*sent);
    EXPECT_TRUE(networking->accept_p2_p_connections().empty());
    EXPECT_FALSE(networking->connect_to_peer(Star::P2PNetworkingPeerId("discord_9_42_secret")));
    auto event = networking->poll();
    ASSERT_TRUE(event && std::holds_alternative<std::monostate>(*event));
    ASSERT_TRUE(networking->withdraw_join_policy());
    EXPECT_TRUE(api.snapshot().disconnectedNetworks.empty());
    EXPECT_TRUE(api.snapshot().deletedLobbies.empty());
}

TEST_F(DiscordLobbyTest, ClosingDiscordDuringLobbyCreationDoesNotFailTheSession) {
    ASSERT_TRUE(networking->set_join_policy(true, Networking::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_NotRunning));
    ASSERT_NO_FATAL_FAILURE(wait_for_disconnect());
    ASSERT_TRUE(networking->set_join_policy(true, Networking::JoinLocal{16}));
    EXPECT_EQ(api.snapshot().transactions, 1u);
    EXPECT_TRUE(api.snapshot().networks.empty());
}

TEST_F(DiscordLobbyTest, UpdateTakesOnlyTheLatestFailureWhileTheSdkIsBusy) {
    auto entered = std::make_shared<std::promise<void>>();
    auto enteredSdk = entered->get_future();
    std::promise<void> release;
    // The next callback cycle cannot enter until the worker has published both errors.
    api.fail_cycle([entered, released = release.get_future().share()] {
        entered->set_value();
        released.wait();
    });
    if (enteredSdk.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        release.set_value();
        FAIL() << "The Discord callback thread did not enter the SDK gate";
    }
    auto completed = std::async(std::launch::async,
                                [&] { return std::pair{platform->update(), platform->update()}; });
    auto finishedWithoutSdk = completed.wait_for(std::chrono::seconds(1));
    release.set_value();
    EXPECT_EQ(finishedWithoutSdk, std::future_status::ready);
    auto [latest, drained] = completed.get();
    ASSERT_FALSE(latest);
    EXPECT_NE(std::string_view(latest.error().what())
                  .find(std::format("Discord network flush failed (err {})",
                                    static_cast<int>(DiscordResult_NotFound))),
              std::string_view::npos);
    EXPECT_TRUE(drained);
}

TEST_F(DiscordLobbyTest, IdentityWarningSinkFailureIsReportedOnce) {
    class FailingIdentityWarningSink final : public Star::LogSink {
    public:
        std::expected<void, Star::StarException> log(std::string_view message,
                                                     Star::LogLevel) override {
            if (message.contains("Discord identity unavailable"))
                return std::unexpected(
                    Star::StarException("Could not log Discord identity", false));
            return {};
        }
    };
    logger.add_sink(std::make_shared<FailingIdentityWarningSink>());
    api.publish_user(DiscordResult_NotFound);
    ASSERT_TRUE(api.synchronize());
    auto updated = platform->update();
    ASSERT_FALSE(updated);
    EXPECT_NE(std::string_view(updated.error().what()).find("Could not log Discord identity"),
              std::string_view::npos);
    api.publish_user();
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest, InvalidInvitationsPreservePendingDestination) {
    api.enqueue([&] {
        auto join = api.params.activity_events->on_activity_join;
        join(api.params.event_data, "connect:address_127.0.0.1:21025");
        join(api.params.event_data, "connect:address_127.0.0.1:not-a-port");
        join(api.params.event_data, "connect:discord_9_42_");
        join(api.params.event_data, "connect:unknown_9");
    });
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    auto pending = networking->poll();
    ASSERT_TRUE(pending);
    auto join = std::get_if<Networking::JoinDestination>(&*pending);
    ASSERT_NE(join, nullptr);
    auto destination = std::get_if<Star::HostAddressWithPort>(join);
    ASSERT_NE(destination, nullptr);
    EXPECT_EQ(destination->port(), 21025);
    auto empty = networking->poll();
    ASSERT_TRUE(empty);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(*empty));
}

TEST(DiscordUnavailable, PollStillDeliversPlatformAddressInvitation) {
    ASSERT_EQ(DiscordApi::gActive, nullptr);
    Star::Logger logger;
    logger.remove_stdout_sink();
    auto state = Star::PcPlatformServicesState::create(logger);
    ASSERT_TRUE(state) << state.error().what();
    Star::PcP2PNetworkingService service(std::move(*state));
    ASSERT_TRUE(service.add_pending_join("+platform:connect:address_127.0.0.1:21025"));

    for (auto phase : {Networking::PollPhase::Request, Networking::PollPhase::Update}) {
        auto idle = service.poll(phase);
        ASSERT_TRUE(idle) << idle.error().what();
        EXPECT_TRUE(std::holds_alternative<std::monostate>(*idle));
    }

    auto event = service.poll(Networking::PollPhase::Join);
    ASSERT_TRUE(event) << event.error().what();
    auto join = std::get_if<Networking::JoinDestination>(&*event);
    ASSERT_NE(join, nullptr);
    auto address = std::get_if<Star::HostAddressWithPort>(join);
    ASSERT_NE(address, nullptr);
    EXPECT_EQ(address->port(), 21025);
}

TEST(DiscordUnavailable, InitializationFailureDoesNotFailPlatformUpdates) {
    ASSERT_EQ(DiscordApi::gActive, nullptr);
    Star::Logger logger;
    logger.remove_stdout_sink();
    auto platform = Star::PcPlatformServices::create(logger, "test-starbound", {});
    ASSERT_TRUE(platform) << platform.error().what();
    EXPECT_FALSE((*platform)->p2p_networking_service());
    EXPECT_TRUE((*platform)->update());
}

TEST_F(DiscordLobbyTest, IdleAndPendingPollDoNotWaitForTheSdk) {
    auto pollWhileSdkIsBusy = [&] {
        auto entered = std::make_shared<std::promise<void>>();
        auto enteredSdk = entered->get_future();
        std::promise<void> release;
        api.enqueue([entered, released = release.get_future().share()] {
            entered->set_value();
            released.wait();
        });
        if (enteredSdk.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
            release.set_value();
            FAIL() << "The Discord callback thread did not enter the SDK gate";
        }
        auto completed = std::async(std::launch::async, [&] { return networking->poll(); });
        auto finishedWithoutSdk = completed.wait_for(std::chrono::seconds(1));
        release.set_value();
        EXPECT_EQ(finishedWithoutSdk, std::future_status::ready);
        auto event = completed.get();
        ASSERT_TRUE(event) << event.error().what();
        EXPECT_TRUE(std::holds_alternative<std::monostate>(*event));
        EXPECT_TRUE(api.snapshot().replies.empty());
        EXPECT_TRUE(api.synchronize());
    };

    pollWhileSdkIsBusy();
    enqueue_request(9);
    ASSERT_TRUE(api.synchronize());
    auto event = networking->poll();
    ASSERT_TRUE(event) << event.error().what();
    auto request = std::get_if<Networking::JoinRequest>(&*event);
    ASSERT_NE(request, nullptr);
    pollWhileSdkIsBusy();

    ASSERT_TRUE(request->second.fulfill(JoinDecision::No));
    ASSERT_TRUE(networking->poll_events(unexpected_join, ignore_join_request));
    ASSERT_TRUE(networking->poll_events(unexpected_join, ignore_join_request));
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{9, DiscordActivityJoinRequestReply_No}}));
}

TEST_F(DiscordLobbyTest, UndeliverableRepliesAreConsumedOnce) {
    for (auto decision : {JoinDecision::Yes, JoinDecision::Ignore}) {
        enqueue_request(9);
        ASSERT_TRUE(api.synchronize());
        ASSERT_TRUE(
            networking->poll_events(unexpected_join, [decision](Networking::JoinRequest&& request) {
                return request.second.fulfill(decision);
            }));
        ASSERT_TRUE(api.synchronize());
        ASSERT_TRUE(platform->update());
        ASSERT_TRUE(networking->poll());
    }
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<std::pair<
                   DiscordUserId,
                   EDiscordActivityJoinRequestReply>>{{9, DiscordActivityJoinRequestReply_Yes},
                                                      {9,
                                                       DiscordActivityJoinRequestReply_Ignore}}));
}

TEST_F(DiscordLobbyTest, PollPreservesRequestWhenTitleTransitionFails) {
    enqueue_join("connect:address_127.0.0.1:21025");
    enqueue_request(9);
    ASSERT_TRUE(api.synchronize());
    Star::StarException blocked("Title transition failed", false);

    auto failed = networking->poll_events(
        [&](Networking::JoinDestination&& join) -> JoinResult {
            EXPECT_EQ(std::get<Star::HostAddressWithPort>(join).port(), 21025);
            return std::unexpected(blocked);
        },
        [](Networking::JoinRequest&& request) {
            ADD_FAILURE() << "Join request was handled after the title transition failed";
            return ignore_join_request(std::move(request));
        });
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().what(), blocked.what());
    EXPECT_TRUE(api.snapshot().replies.empty());

    ASSERT_TRUE(networking->poll_events(unexpected_join, ignore_join_request));
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{9, DiscordActivityJoinRequestReply_Ignore}}));
}

TEST_F(DiscordLobbyTest, PollHandlesBothEventsInOrderAndRepliesBeforeNextTick) {
    enqueue_join("connect:address_127.0.0.1:21025");
    enqueue_request(9);
    enqueue_request(10);
    ASSERT_TRUE(api.synchronize());

    auto tick = [&](unsigned port) {
        bool joined = false;
        auto polled = networking->poll_events(
            [&](Networking::JoinDestination&& join) -> JoinResult {
                EXPECT_FALSE(joined);
                auto destination = std::get_if<Star::HostAddressWithPort>(&join);
                EXPECT_NE(destination, nullptr);
                if (destination)
                    EXPECT_EQ(destination->port(), port);
                if (port == 21025) {
                    // An invitation arriving during the transition belongs to the next tick.
                    enqueue_join("connect:address_127.0.0.1:21026");
                    EXPECT_TRUE(api.synchronize());
                }
                joined = true;
                return {};
            },
            [&](Networking::JoinRequest&& request) {
                EXPECT_TRUE(joined);
                return ignore_join_request(std::move(request));
            });
        ASSERT_TRUE(polled) << polled.error().what();
        EXPECT_TRUE(joined);
    };
    tick(21025);
    EXPECT_EQ(api.snapshot().replies.size(), 1u);
    tick(21026);
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{10, DiscordActivityJoinRequestReply_Ignore},
                                         {9, DiscordActivityJoinRequestReply_Ignore}}));
}

TEST_F(DiscordLobbyTest, PollDefersBackendUpdateWhenRequestHandlingFails) {
    enqueue_request(9);
    ASSERT_TRUE(api.synchronize());
    std::optional<Star::RpcPromiseKeeper<JoinDecision>> firstReply;
    ASSERT_TRUE(networking->poll_events(unexpected_join,
                                        [&](Networking::JoinRequest&& request) -> JoinResult {
                                            firstReply = std::move(request.second);
                                            return {};
                                        }));
    ASSERT_TRUE(firstReply);
    ASSERT_TRUE(firstReply->fulfill(JoinDecision::Yes));

    enqueue_request(10);
    ASSERT_TRUE(api.synchronize());
    Star::StarException blocked("Could not queue join request", false);
    auto failed =
        networking->poll_events(unexpected_join, [&](Networking::JoinRequest&&) -> JoinResult {
            return std::unexpected(blocked);
        });
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().what(), blocked.what());
    EXPECT_TRUE(api.snapshot().replies.empty());

    ASSERT_TRUE(networking->poll_events(unexpected_join, ignore_join_request));
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{9, DiscordActivityJoinRequestReply_Yes}}));
}

TEST_F(DiscordLobbyTest, PollPropagatesBackendErrorAndRetriesPendingReply) {
    for (auto id : {8, 9, 10})
        enqueue_request(id);
    ASSERT_TRUE(api.synchronize());
    bool ready = false;
    Star::StarException unavailable("Reply unavailable", false);
    auto reply =
        Star::RpcPromise<JoinDecision>::make_fulfilled(JoinDecision::Yes)
            .wrap([&](JoinDecision decision) -> std::expected<JoinDecision, Star::StarException> {
                if (!ready)
                    return std::unexpected(unavailable);
                return decision;
            });
    ASSERT_TRUE(reply);

    // Queue three pending decisions in LIFO delivery order. The middle one
    // fails observation; its predecessor must not replay or let the last overtake it.
    for (auto id : {10, 9, 8}) {
        auto event = networking->poll(Networking::PollPhase::Request);
        ASSERT_TRUE(event) << event.error().what();
        auto request = std::get_if<Networking::JoinRequest>(&*event);
        ASSERT_NE(request, nullptr);
        if (id == 9)
            ASSERT_TRUE(request->second.chain(std::move(*reply)));
        else
            ASSERT_TRUE(
                request->second.fulfill(id == 10 ? JoinDecision::No : JoinDecision::Ignore));
    }
    auto failed = networking->poll_events(unexpected_join, ignore_join_request);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().what(), unavailable.what());
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{10, DiscordActivityJoinRequestReply_No}}));

    ready = true;
    ASSERT_TRUE(networking->poll_events(unexpected_join, ignore_join_request));
    EXPECT_EQ(api.snapshot().replies,
              (std::vector<SdkJoinReply>{{10, DiscordActivityJoinRequestReply_No},
                                         {9, DiscordActivityJoinRequestReply_Yes},
                                         {8, DiscordActivityJoinRequestReply_Ignore}}));
}

TEST_F(DiscordLobbyTest, IdentityLossWithdrawsSecretWithoutDisconnectingPeer) {
    ASSERT_TRUE(networking->set_join_policy(true, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 9); });
    ASSERT_TRUE(api.synchronize());
    auto peers = networking->accept_p2_p_connections();
    ASSERT_EQ(peers.size(), 1u);

    auto publish = [&] { return networking->set_activity_data("Hosting", "On ship", 123, {}); };
    ASSERT_TRUE(publish());
    api.publish_user(DiscordResult_NotFound);
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));  // Old secret was already in flight.
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(publish());
    auto activities = api.snapshot().activities;
    ASSERT_EQ(activities.size(), 2u);
    EXPECT_STREQ(activities[0].secrets.join, "connect:discord_7_42_test-lobby-secret");
    EXPECT_STREQ(activities[1].secrets.join, "");
    ASSERT_TRUE(api.complete_activity(DiscordResult_Ok));

    api.enqueue([&] {
        auto events = api.params.lobby_events;
        events->on_member_update(api.params.event_data, 42, 10);
        uint8_t payload = 42;
        events->on_network_message(api.params.event_data, 42, 10, 0, &payload, 1);
        events->on_network_message(api.params.event_data, 42, 9, 0, &payload, 1);
    });
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    EXPECT_TRUE(networking->accept_p2_p_connections().empty());
    EXPECT_TRUE(peers.front()->is_open());
    auto received = peers.front()->receive_message();
    ASSERT_TRUE(received && *received);
    EXPECT_EQ((**received).size(), 1u);

    api.enqueue(
        [&] { api.params.lobby_events->on_member_disconnect(api.params.event_data, 42, 9); });
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    EXPECT_FALSE(peers.front()->is_open());
    api.publish_user();
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(publish());
    activities = api.snapshot().activities;
    ASSERT_EQ(activities.size(), 3u);
    EXPECT_STREQ(activities.back().secrets.join, "connect:discord_7_42_test-lobby-secret");
}

TEST_F(DiscordLobbyTest, ClosedAdmissionDrainsLobbyAfterLastSocket) {
    ASSERT_TRUE(networking->set_join_policy(true, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    api.enqueue([&] {
        for (int id : {8, 9})
            api.params.lobby_events->on_member_connect(api.params.event_data, 42, id);
    });
    ASSERT_TRUE(api.synchronize());
    auto peers = networking->accept_p2_p_connections();
    ASSERT_EQ(peers.size(), 2u);

    ASSERT_TRUE(networking->set_join_policy(false, {}));
    ASSERT_TRUE(networking->set_activity_data("Hosting", "On ship", 123, {}));
    auto calls = api.snapshot();
    ASSERT_EQ(calls.activities.size(), 1u);
    EXPECT_STREQ(calls.activities.front().secrets.join, "");
    EXPECT_TRUE(calls.disconnectedNetworks.empty());
    api.enqueue([&] {
        api.params.lobby_events->on_member_connect(api.params.event_data, 42, 10);
        api.params.lobby_events->on_member_disconnect(api.params.event_data, 42, 8);
        uint8_t payload = 1;
        api.params.lobby_events->on_network_message(api.params.event_data, 42, 9, 0, &payload, 1);
    });
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());
    EXPECT_TRUE(networking->accept_p2_p_connections().empty());
    EXPECT_FALSE(peers[0]->is_open());
    EXPECT_TRUE(peers[1]->is_open());
    auto received = peers[1]->receive_message();
    ASSERT_TRUE(received && *received);
    EXPECT_TRUE(api.snapshot().deletedLobbies.empty());
    peers.clear();
    ASSERT_TRUE(api.synchronize());
    calls = api.snapshot();
    EXPECT_EQ(calls.disconnectedNetworks, (std::vector<DiscordLobbyId>{42}));
    EXPECT_EQ(calls.deletedLobbies, (std::vector<DiscordLobbyId>{42}));
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest, PolicyRejectsPendingPeerBeforeAttemptingPublicationAndCanRetry) {
    using Star::P2PNetworkingService;
    ASSERT_TRUE(networking->set_join_policy(true, P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 9); });
    ASSERT_TRUE(api.synchronize());

    // The pending socket would keep the original lobby and suppress the transaction if
    // publication ran before rejection. A failed transaction must leave the old lobby intact.
    api.rejectNextCapacity = true;
    ASSERT_FALSE(networking->set_join_policy(false, P2PNetworkingService::JoinLocal{16}));
    EXPECT_TRUE(networking->accept_p2_p_connections().empty());
    EXPECT_TRUE(api.snapshot().disconnectedNetworks.empty());
    EXPECT_FALSE(api.complete_creation(DiscordResult_Ok));

    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 10); });
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(networking->accept_p2_p_connections().empty());

    ASSERT_TRUE(networking->set_join_policy(false, P2PNetworkingService::JoinLocal{16}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    auto calls = api.snapshot();
    EXPECT_EQ(calls.deletedLobbies, (std::vector<DiscordLobbyId>{42}));
    EXPECT_EQ(calls.networks, (std::vector<DiscordLobbyId>{42, 42}));
    EXPECT_TRUE(platform->update());
}

TEST_F(DiscordLobbyTest, ReceiveDistinguishesAnEmptyQueueFromZeroByteMessagesInOrder) {
    ASSERT_TRUE(networking->set_join_policy(true, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    api.enqueue([&] { api.params.lobby_events->on_member_connect(api.params.event_data, 42, 9); });
    ASSERT_TRUE(api.synchronize());
    auto peers = networking->accept_p2_p_connections();
    ASSERT_EQ(peers.size(), 1u);
    auto& socket = *peers.front();

    auto idle = socket.receive_message();
    ASSERT_TRUE(idle) << idle.error().what();
    EXPECT_FALSE(idle->has_value());

    api.enqueue([&] {
        auto receive = api.params.lobby_events->on_network_message;
        uint8_t first[] = {'h', 0, 0xff};
        uint8_t last = 'x';
        receive(api.params.event_data, 42, 9, 0, first, sizeof(first));
        receive(api.params.event_data, 42, 9, 0, nullptr, 0);
        receive(api.params.event_data, 42, 9, 0, &last, 1);
    });
    ASSERT_TRUE(api.synchronize());
    ASSERT_TRUE(platform->update());

    for (auto bytes : {std::string_view("h\0\xff", 3), std::string_view{}, std::string_view("x")}) {
        auto received = socket.receive_message();
        ASSERT_TRUE(received) << received.error().what();
        ASSERT_TRUE(received->has_value());
        EXPECT_EQ(**received, Star::ByteArray::from_string(bytes));
    }
    auto drained = socket.receive_message();
    ASSERT_TRUE(drained) << drained.error().what();
    EXPECT_FALSE(drained->has_value());
}

TEST_F(DiscordLobbyTest, RemoteJoinFailureTakesPriorityOverBufferedMessages) {
    ASSERT_TRUE(networking->set_join_policy(false, Star::P2PNetworkingService::JoinLocal{8}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());

    auto connection =
        networking->connect_to_peer(Star::P2PNetworkingPeerId("discord_9_42_test-lobby-secret"));
    ASSERT_TRUE(connection);
    auto& socket = **connection;
    // A lobby already being serviced can dispatch packets to the peer while its join is pending.
    api.enqueue([&] {
        auto receive = api.params.lobby_events->on_network_message;
        for (uint8_t payload : {'a', 'b'})
            receive(api.params.event_data, 42, 9, 0, &payload, 1);
    });
    ASSERT_TRUE(api.synchronize());
    auto received = socket.receive_message();
    ASSERT_TRUE(received && *received);
    EXPECT_EQ(**received, Star::ByteArray::from_string("a"));

    ASSERT_TRUE(api.complete_connection(DiscordResult_InvalidCommand));
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(platform->update());
    EXPECT_FALSE(socket.is_open());
    for (int attempt = 0; attempt != 2; ++attempt) {
        auto failed = socket.receive_message();
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what()).find("connection failed"),
                  std::string_view::npos);
    }
}

TEST_F(DiscordLobbyTest, StaleSuccessfulJoinOnlyLeavesAnUnusedLobby) {
    auto connect = [&](std::string_view id) {
        return networking->connect_to_peer(Star::P2PNetworkingPeerId(id));
    };
    auto first = connect("discord_9_42_first");
    auto replacement = connect("discord_9_42_second");
    auto other = connect("discord_10_42_other");
    ASSERT_TRUE(first && replacement && other);
    ASSERT_TRUE(api.complete_connection(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(api.snapshot().departedLobbies.empty());
    EXPECT_TRUE((*replacement)->is_open());

    // Move both peers away before their old callbacks arrive. Only lobby 42 is unused.
    auto moved = connect("discord_9_43_moved");
    ASSERT_TRUE(moved);
    other->reset();
    ASSERT_TRUE(api.complete_connection(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_EQ(api.snapshot().departedLobbies, (std::vector<DiscordLobbyId>{42}));
    ASSERT_TRUE(api.complete_connection(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_EQ(api.snapshot().departedLobbies, (std::vector<DiscordLobbyId>{42, 42}));
    ASSERT_TRUE(api.complete_connection(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE((*moved)->is_open());
    EXPECT_EQ(api.snapshot().networks, (std::vector<DiscordLobbyId>{43}));
}

TEST_F(DiscordLobbyTest, StaleSuccessfulJoinDoesNotLeaveTheCurrentHostLobby) {
    ASSERT_TRUE(networking->set_join_policy(true, Networking::JoinLocal{4}));
    ASSERT_TRUE(api.complete_creation(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    auto old = networking->connect_to_peer(Star::P2PNetworkingPeerId("discord_9_42_old"));
    auto next = networking->connect_to_peer(Star::P2PNetworkingPeerId("discord_9_43_next"));
    ASSERT_TRUE(old && next);
    ASSERT_TRUE(api.complete_connection(DiscordResult_Ok));
    ASSERT_TRUE(api.synchronize());
    EXPECT_TRUE(api.snapshot().departedLobbies.empty());
    EXPECT_TRUE(api.snapshot().disconnectedNetworks.empty());
    ASSERT_TRUE(api.complete_connection(DiscordResult_InvalidCommand));
    ASSERT_TRUE(api.synchronize());
    EXPECT_FALSE((*next)->is_open());
}
