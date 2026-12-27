import std;
import star.entity_message_promise_queue;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.message_types;
import star.rpc_promise;
import star.string;
import star.test_check;
import star.uuid;
import star.world;
import star.world_actor;
import star.world_server;

#include "gtest/gtest.h"

using namespace Star;

TEST(WorldEntityMessageQueue, ReentrantReplacementSurvivesNestedDrainAndGrowth) {
    Logger logger;
    EntityMessagePromiseQueue<Uuid> queue;
    auto const key = Uuid::nil();
    auto pending = RpcPromise<Json>::make_pair().first;
    std::vector<Json> replies;
    auto deliver = [&](Uuid const& uuid, std::expected<Json, String> reply) {
        test_check(uuid == key, "reply has the original UUID");
        if (test_check(reply.has_value(), "reply succeeds"))
            replies.push_back(std::move(*reply));
    };
    int calls = 0;
    auto original = RpcPromise<Json>::make_fulfilled(Json(1)).wrap(
        [&](Json value) -> std::expected<Json, StarException> {
            ++calls;
            for (char byte = 1; byte <= 64; ++byte) {
                std::array<char, UUID_SIZE> bytes{};
                bytes.front() = byte;
                auto anotherKey = Uuid::from_bytes(bytes);
                if (!anotherKey)
                    return std::unexpected(std::move(anotherKey.error()));
                queue.insert_or_assign(*anotherKey, pending);
            }
            queue.insert_or_assign(key, RpcPromise<Json>::make_fulfilled(Json(2)));
            test_check(queue.drain(logger, deliver).has_value(), "nested drain does not poll");
            return value;
        });
    if (!test_check(original.has_value(), "wrap original promise"))
        return;
    queue.insert_or_assign(key, std::move(*original));

    test_check(queue.drain(logger, deliver).has_value(), "drain original snapshot");
    test_check(calls == 1, "observe original once");
    test_check(replies.empty(), "do not deliver old or new reply in the original snapshot");
    test_check(queue.drain(logger, deliver).has_value(), "drain replacement");
    test_check(replies == std::vector<Json>{Json(2)}, "only the replacement reply was delivered");
    queue.clear();
    test_check(queue.empty(), "clear removes the pending registrations");
}

TEST(WorldEntityMessageQueue, DisconnectInvalidatesOldRegistrationButNotOtherClient) {
    Logger logger;
    using Key = std::pair<ConnectionId, Uuid>;
    EntityMessagePromiseQueue<Key> queue;
    auto const uuid = Uuid::nil();
    Key const disconnected{1, uuid};
    Key const other{2, uuid};
    auto [pending, keeper] = RpcPromise<Json>::make_pair();
    queue.insert_or_assign(other, std::move(pending));
    auto original = RpcPromise<Json>::make_fulfilled(Json(1)).wrap(
        [&](Json value) -> std::expected<Json, StarException> {
            queue.discard_if([&](Key const& key) { return key.first == disconnected.first; });
            queue.insert_or_assign(disconnected, RpcPromise<Json>::make_fulfilled(Json(2)));
            return value;
        });
    if (!test_check(original.has_value(), "wrap original client's promise"))
        return;
    queue.insert_or_assign(disconnected, std::move(*original));

    std::optional<Json> disconnectedReply;
    std::optional<Json> otherReply;
    auto deliver = [&](Key const& key, std::expected<Json, String> reply) {
        if (!test_check(reply.has_value() && key.second == uuid,
                        "reply succeeds with the shared UUID") ||
            !test_check(key == disconnected || key == other,
                        "reply targets one of the registered clients"))
            return;
        auto& slot = key == disconnected ? disconnectedReply : otherReply;
        test_check(!slot, "reply delivered only once");
        slot = std::move(*reply);
    };
    test_check(queue.drain(logger, deliver).has_value(), "drain across disconnect");
    test_check(!disconnectedReply && !otherReply, "no stale or still pending reply delivered");
    test_check(keeper.fulfill(Json(3)).has_value(), "fulfill other client's reply");
    test_check(queue.drain(logger, deliver).has_value(), "drain both completed registrations");
    test_check(disconnectedReply == Json(2), "reused connection receives only its own reply");
    test_check(otherReply == Json(3), "other client retains its registration for the same UUID");
    test_check(queue.empty(), "completed registrations are removed");
}

TEST(WorldEntityMessageQueue, BadDeferredPayloadFailsOnlyItsOwnRequestOnce) {
    Logger logger;
    logger.remove_stdout_sink();
    using Key = std::pair<ConnectionId, Uuid>;
    EntityMessagePromiseQueue<Key> queue;
    Key const bad{1, Uuid::nil()};
    Key const good{2, Uuid::nil()};
    unsigned polls = 0;
    auto broken = RpcPromise<Json>::make_fulfilled(JsonObject{}).wrap(
        [&](Json value) -> std::expected<Json, StarException> {
            ++polls;
            return value.get("privateMissingField");
        });
    ASSERT_TRUE(broken);
    queue.insert_or_assign(bad, std::move(*broken));
    queue.insert_or_assign(good, RpcPromise<Json>::make_fulfilled(Json(12)));
    unsigned rejected = 0, accepted = 0;
    auto deliver = [&](Key const& key, std::expected<Json, String> reply) {
        if (key == bad) {
            ++rejected;
            ASSERT_FALSE(reply);
            EXPECT_EQ(reply.error(), "Entity message handling failed");
        } else {
            ++accepted;
            EXPECT_EQ(key, good);
            ASSERT_TRUE(reply);
            EXPECT_EQ(*reply, Json(12));
        }
    };
    ASSERT_TRUE(queue.drain(logger, deliver));
    EXPECT_EQ(rejected, 1u);
    EXPECT_EQ(accepted, 1u);
    ASSERT_TRUE(queue.drain(logger, deliver));
    EXPECT_EQ(polls, 1u);
    EXPECT_EQ(rejected, 1u);
    EXPECT_EQ(accepted, 1u);
}

TEST(WorldEntityMessageQueue, FailedDiagnosticsDoNotBecomeRemoteRejections) {
    class FailingSink final : public LogSink {
    public:
        std::expected<void, StarException> log(std::string_view, LogLevel) override {
            return std::unexpected(StarException("injected sink failure"));
        }
    };
    Logger logger;
    logger.remove_stdout_sink();
    logger.add_sink(std::make_shared<FailingSink>());
    EntityMessagePromiseQueue<Uuid> queue;
    auto broken = RpcPromise<Json>::make_fulfilled(Json()).wrap(
        [](Json) -> std::expected<Json, StarException> {
            return std::unexpected(JsonException("bad result"));
        });
    ASSERT_TRUE(broken);
    queue.insert_or_assign(Uuid::nil(), std::move(*broken));
    auto drained = queue.drain(logger, [](Uuid const&, std::expected<Json, String>) {
        ADD_FAILURE() << "log failure must propagate, not deliver a reply";
    });
    ASSERT_FALSE(drained);
    EXPECT_TRUE(drained.error().has_related_error());
    EXPECT_NE(std::string_view(drained.error().what()).find("injected sink failure"),
              std::string_view::npos);
}

TEST(WorldEntityMessageQueue, DiagnosticsRetryUnlessClearedDuringObservation) {
    Logger logger;
    EntityMessagePromiseQueue<Uuid> queue;
    auto const key = Uuid::nil();
    int calls = 0;
    auto retry = RpcPromise<Json>::make_fulfilled(Json()).wrap(
        [&](Json value) -> std::expected<Json, StarException> {
            if (++calls == 1)
                return std::unexpected(StarException("transient diagnostic"));
            return value;
        });
    if (!test_check(retry.has_value(), "wrap retryable promise"))
        return;
    queue.insert_or_assign(key, std::move(*retry));
    int replies = 0;
    auto deliver = [&](Uuid const& uuid, std::expected<Json, String> reply) {
        test_check(uuid == key, "reply has the registered UUID");
        test_check(reply && *reply == Json(), "reply is a successful JSON null");
        ++replies;
    };
    auto diagnostic = queue.drain(logger, deliver);
    test_check(!diagnostic, "current diagnostic is reported");
    test_check(!queue.empty() && calls == 1 && replies == 0,
               "diagnostic keeps registration for retry");
    test_check(queue.drain(logger, deliver).has_value(), "next drain retries");
    test_check(calls == 2 && replies == 1, "retry delivers exactly one reply");

    auto stale = RpcPromise<Json>::make_fulfilled(Json()).wrap(
        [&](Json) -> std::expected<Json, StarException> {
            queue.clear();
            queue.insert_or_assign(key, RpcPromise<Json>::make_fulfilled(Json()));
            return std::unexpected(StarException("obsolete diagnostic"));
        });
    if (!test_check(stale.has_value(), "wrap promise that clears the queue"))
        return;
    queue.insert_or_assign(key, std::move(*stale));
    test_check(queue.drain(logger, deliver).has_value(),
               "diagnostic for cleared registration is discarded");
    test_check(replies == 1, "replacement survives until the next drain");
    test_check(queue.drain(logger, deliver).has_value(), "next drain delivers replacement");
    test_check(replies == 2 && queue.empty(), "replacement is delivered once and removed");
}

TEST(WorldSnapshot, WorldMessageBatchDrainsAfterFailure) {
    for (bool handlerFailure : {true, false}) {
        List<WorldRequest<WorldServer>> messages;
        List<RpcPromise<Json>> promises;
        for (unsigned i = 0; i != 5; ++i) {
            auto [promise, keeper] = RpcPromise<Json>::make_pair();
            promises.push_back(std::move(promise));
            messages.push_back({"batchRegression", {}, std::move(keeper)});
        }
        // Exercise an already-settled keeper both at the failure boundary and
        // during draining: neither error may leave the final request pending.
        if (!handlerFailure)
            ASSERT_TRUE(messages[1].promise.fulfill(Json(9)));
        ASSERT_TRUE(messages[3].promise.fail("Already settled"));
        unsigned handled = 0;
        auto settled =
            settle_world_message_batch(messages,
                                       [&](String const&,
                                           JsonArray const&) -> MessageResponseResult {
                                           ++handled;
                                           if (handlerFailure && handled == 2)
                                               return std::unexpected(
                                                   StarException("Injected world handler failure"));
                                           return std::optional<ChainableJsonMessageResponse>(
                                               Json(17));
                                       });
        ASSERT_FALSE(settled);
        EXPECT_EQ(handled, 2u);
        if (handlerFailure)
            EXPECT_NE(std::string_view(settled.error().what())
                          .find("Injected world handler failure"),
                      std::string_view::npos);
        else
            EXPECT_TRUE(settled.error().is<RpcPromiseException>());
        for (auto const& promise : promises)
            EXPECT_EQ(promise.finished(), true);
        auto first = promises[0].result();
        ASSERT_TRUE(first);
        EXPECT_EQ(*first, std::optional<Json>(Json(17)));
        auto failed = promises[1].error();
        ASSERT_TRUE(failed);
        EXPECT_EQ(*failed, handlerFailure ? std::optional<String>("World message handling failed")
                                          : std::nullopt);
        for (unsigned i : {2u, 4u}) {
            auto drained = promises[i].error();
            ASSERT_TRUE(drained);
            EXPECT_EQ(*drained, std::optional<String>("World message handling stopped"));
        }
        auto alreadySettled = promises[3].error();
        ASSERT_TRUE(alreadySettled);
        EXPECT_EQ(*alreadySettled, std::optional<String>("Already settled"));
    }
}
