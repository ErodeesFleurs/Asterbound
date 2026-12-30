import std;
import star.rpc_promise;
import star.string;
import star.json;
import star.json_rpc;
import star.task;
import star.unique_function;
import star.byte_array;
import star.data_stream_devices;
import star.list;
import star.logging;
import star.format;

#include "gtest/gtest.h"

using namespace Star;

namespace {
struct NonDefaultValue {
    explicit NonDefaultValue(int value) : value(value) {}
    int value;
};
}  // namespace

TEST(RpcPromiseTest, SharedObservationAndSingleResolution) {
    auto [promise, keeper] = RpcPromise<int>::make_pair();
    auto observer = promise;
    auto otherKeeper = keeper;
    EXPECT_EQ(observer.finished(), false);
    EXPECT_EQ(observer.succeeded(), false);
    EXPECT_EQ(observer.failed(), false);
    auto pendingResult = observer.result();
    ASSERT_TRUE(pendingResult);
    EXPECT_EQ(*pendingResult, std::optional<int>{});
    auto pendingError = observer.error();
    ASSERT_TRUE(pendingError);
    EXPECT_EQ(*pendingError, std::optional<String>{});

    ASSERT_TRUE(keeper.fulfill(42));
    EXPECT_EQ(observer.finished(), true);
    EXPECT_EQ(observer.succeeded(), true);
    EXPECT_EQ(observer.failed(), false);
    auto observedResult = observer.result();
    ASSERT_TRUE(observedResult);
    EXPECT_EQ(*observedResult, std::optional<int>{42});
    auto observedError = observer.error();
    ASSERT_TRUE(observedError);
    EXPECT_EQ(*observedError, std::optional<String>{});
    auto fulfilledAgain = otherKeeper.fulfill(9);
    ASSERT_FALSE(fulfilledAgain);
    EXPECT_TRUE(fulfilledAgain.error().is<RpcPromiseException>());
    auto failedAfterFulfill = otherKeeper.fail("late failure");
    ASSERT_FALSE(failedAfterFulfill);
    EXPECT_TRUE(failedAfterFulfill.error().is<RpcPromiseException>());
    auto chainedAfterFulfill = otherKeeper.chain(RpcPromise<int>::make_fulfilled(1));
    ASSERT_FALSE(chainedAfterFulfill);
    EXPECT_TRUE(chainedAfterFulfill.error().is<RpcPromiseException>());
    auto resolvedResult = promise.result();
    ASSERT_TRUE(resolvedResult);
    EXPECT_EQ(*resolvedResult, std::optional<int>{42});

    auto [failure, failureKeeper] = RpcPromise<int>::make_pair();
    ASSERT_TRUE(failureKeeper.fail("failed"));
    EXPECT_EQ(failure.finished(), true);
    EXPECT_EQ(failure.succeeded(), false);
    EXPECT_EQ(failure.failed(), true);
    auto failureResult = failure.result();
    ASSERT_TRUE(failureResult);
    EXPECT_EQ(*failureResult, std::optional<int>{});
    auto failureError = failure.error();
    ASSERT_TRUE(failureError);
    EXPECT_EQ(*failureError, std::optional<String>{"failed"});
    auto fulfilledAfterFailure = failureKeeper.fulfill(1);
    ASSERT_FALSE(fulfilledAfterFailure);
    EXPECT_TRUE(fulfilledAfterFailure.error().is<RpcPromiseException>());
    auto failedAgain = failureKeeper.fail("again");
    ASSERT_FALSE(failedAgain);
    EXPECT_TRUE(failedAgain.error().is<RpcPromiseException>());
}

TEST(RpcPromiseTest, DelegationIsResolutionEvenBeforeTargetFinishes) {
    auto [outer, outerKeeper] = RpcPromise<int>::make_pair();
    auto [middle, middleKeeper] = RpcPromise<int>::make_pair();
    auto [inner, innerKeeper] = RpcPromise<int>::make_pair();
    ASSERT_TRUE(outerKeeper.chain(middle));
    ASSERT_TRUE(middleKeeper.chain(inner));
    EXPECT_EQ(outer.finished(), false);
    EXPECT_EQ(outer.succeeded(), false);
    EXPECT_EQ(outer.failed(), false);
    auto pendingResult = outer.result();
    ASSERT_TRUE(pendingResult);
    EXPECT_EQ(*pendingResult, std::optional<int>{});
    auto pendingError = outer.error();
    ASSERT_TRUE(pendingError);
    EXPECT_EQ(*pendingError, std::optional<String>{});
    auto fulfilled = outerKeeper.fulfill(1);
    ASSERT_FALSE(fulfilled);
    EXPECT_TRUE(fulfilled.error().is<RpcPromiseException>());
    auto failed = outerKeeper.fail("late");
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<RpcPromiseException>());
    auto chained = outerKeeper.chain(inner);
    ASSERT_FALSE(chained);
    EXPECT_TRUE(chained.error().is<RpcPromiseException>());
    ASSERT_TRUE(innerKeeper.fulfill(73));
    EXPECT_EQ(outer.finished(), true);
    EXPECT_EQ(outer.succeeded(), true);
    auto completedResult = outer.result();
    ASSERT_TRUE(completedResult);
    EXPECT_EQ(*completedResult, std::optional<int>{73});

    auto [failedOuter, failedKeeper] = RpcPromise<int>::make_pair();
    ASSERT_TRUE(failedKeeper.chain(RpcPromise<int>::make_failed("delegated error")));
    EXPECT_EQ(failedOuter.finished(), true);
    EXPECT_EQ(failedOuter.failed(), true);
    auto failedResult = failedOuter.result();
    ASSERT_TRUE(failedResult);
    EXPECT_EQ(*failedResult, std::optional<int>{});
    auto failedError = failedOuter.error();
    ASSERT_TRUE(failedError);
    EXPECT_EQ(*failedError, std::optional<String>{"delegated error"});
}

TEST(RpcPromiseTest, LazyWrapperCachesAcrossAllObservers) {
    auto [source, keeper] = RpcPromise<int>::make_pair();
    int calls = 0;
    auto wrapping = source.wrap([&calls](int value) -> std::expected<String, StarException> {
        ++calls;
        return String(std::to_string(value));
    });
    ASSERT_TRUE(wrapping);
    auto wrapped = *wrapping;
    auto observer = wrapped;
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(wrapped.finished(), false);
    auto pendingResult = wrapped.result();
    ASSERT_TRUE(pendingResult);
    EXPECT_EQ(*pendingResult, std::optional<String>{});
    auto pendingError = wrapped.error();
    ASSERT_TRUE(pendingError);
    EXPECT_EQ(*pendingError, std::optional<String>{});
    EXPECT_EQ(calls, 0);
    ASSERT_TRUE(keeper.fulfill(21));
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(observer.finished(), true);
    EXPECT_EQ(wrapped.succeeded(), true);
    EXPECT_EQ(observer.failed(), false);
    auto wrappedResult = wrapped.result();
    ASSERT_TRUE(wrappedResult);
    EXPECT_EQ(*wrappedResult, std::optional<String>{"21"});
    auto observerError = observer.error();
    ASSERT_TRUE(observerError);
    EXPECT_EQ(*observerError, std::optional<String>{});
    auto observerResult = observer.result();
    ASSERT_TRUE(observerResult);
    EXPECT_EQ(*observerResult, std::optional<String>{"21"});
    EXPECT_EQ(calls, 1);
}

TEST(RpcPromiseTest, LazyFailureKeepsItsDelegatedObserverWithoutTaggingOtherConsumers) {
    auto source = RpcPromise<int>::make_fulfilled(3);
    auto sender = source;
    auto trace = std::make_shared<ExceptionSummary::TriggerChain>();
    trace->frames.push_back({42, "object", {}, "sendEntityMessage", {}});
    sender.set_trigger_trace(trace);
    auto fail = [](int) -> std::expected<int, StarException> {
        return std::unexpected(StarException("failed projection", false));
    };
    auto projected = sender.wrap(fail);
    ASSERT_TRUE(projected);
    auto [reply, keeper] = RpcPromise<int>::make_pair();
    ASSERT_TRUE(keeper.chain(*projected));
    std::stop_source lifetime;
    auto view = reply.with_cancellation(lifetime.get_token(), "closed");
    ASSERT_TRUE(view);
    auto result = view->result();
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().what().contains("object #42: sendEntityMessage"));
    auto unrelated = source.wrap(fail);
    ASSERT_TRUE(unrelated);
    auto other = unrelated->status();
    ASSERT_FALSE(other);
    EXPECT_FALSE(other.error().diagnostic_summary()->triggers);
}

TEST(RpcPromiseTest, FailingWrapperRemainsQueryable) {
    auto source = RpcPromise<int>::make_fulfilled(8);
    int calls = 0;
    auto wrapping = source.wrap([&calls](int value) -> std::expected<int, StarException> {
        if (++calls < 3)
            return std::unexpected(StarException("wrapper failed"));
        return value * 2;
    });
    ASSERT_TRUE(wrapping);
    auto wrapped = *wrapping;
    auto observer = wrapped;
    auto finished = wrapped.finished();
    ASSERT_FALSE(finished);
    EXPECT_TRUE(finished.error().is<StarException>());
    EXPECT_NE(std::string_view(finished.error().what()).find("wrapper failed"),
              std::string_view::npos);
    auto error = observer.error();
    ASSERT_FALSE(error);
    EXPECT_TRUE(error.error().is<StarException>());
    EXPECT_NE(std::string_view(error.error().what()).find("wrapper failed"),
              std::string_view::npos);
    EXPECT_EQ(calls, 2);
    auto recoveredResult = observer.result();
    ASSERT_TRUE(recoveredResult);
    EXPECT_EQ(*recoveredResult, std::optional<int>{16});
    EXPECT_EQ(wrapped.succeeded(), true);
    EXPECT_EQ(wrapped.failed(), false);
    EXPECT_EQ(calls, 3);
}

namespace {

class PollResultTest : public testing::Test {
    static bool check_(bool passed, std::string_view message,
                       std::source_location at = std::source_location::current()) {
        if (!passed)
            ADD_FAILURE_AT(at.file_name(), static_cast<int>(at.line())) << message;
        return passed;
    }

    void TestBody() override {
        struct Progress {
            std::reference_wrapper<int> polls;
            std::expected<void, StarException> poll() {
                ++polls.get();
                return {};
            }
            std::expected<void, StarException> cancel() {
                return {};
            }
        };

        auto [source, keeper] = RpcPromise<Json>::make_pair();
        int polls = 0;
        auto promise =
            source.with_cancellation(std::stop_token{}, String("cancelled"), Progress{polls});
        if (!check_(promise.has_value(), "create observable promise"))
            return;
        auto pending = promise->poll_result();
        check_(pending && !*pending && polls == 1, "one poll reports pending without a reply");

        if (!check_(keeper.fulfill(Json()).has_value(), "fulfill with JSON null"))
            return;
        auto completed = promise->poll_result();
        check_(completed && *completed && **completed && ***completed == Json() && polls == 2,
               "one more poll reports a successful JSON null");

        auto failed = RpcPromise<Json>::make_failed("remote error").poll_result();
        check_(failed && *failed && !(**failed) && (**failed).error() == String("remote error"),
               "remote error is a terminal reply, not a query diagnostic");

        auto [aborted, abortKeeper] = RpcPromise<Json>::make_pair();
        check_(abortKeeper.cancel("local cancellation") == true, "cancel pending promise");
        auto cancelled = aborted.poll_result();
        check_(cancelled && *cancelled && !(**cancelled) &&
                   (**cancelled).error() == String("local cancellation"),
               "local cancellation is a terminal reply, not a query diagnostic");
    }
};

auto const POLL_RESULT_REGISTRATION = [] {
    auto location = std::source_location::current();
    return testing::RegisterTest("RpcPromiseTest", "PollResultPreservesNullAndTerminalFailures",
                                 nullptr, nullptr, location.file_name(),
                                 static_cast<int>(location.line()), [] {
                                     std::unique_ptr<testing::Test> test =
                                         std::make_unique<PollResultTest>();
                                     return test.release();
                                 });
}();

}  // namespace

TEST(RpcPromiseTest, WrappedFailureAndWrappedDelegation) {
    int calls = 0;
    auto [source, keeper] = RpcPromise<int, int>::make_pair();
    auto wrapped = source.wrap([&calls](int value) -> std::expected<int, StarException> {
        ++calls;
        return value + 1;
    });
    ASSERT_TRUE(wrapped);
    auto [outer, outerKeeper] = RpcPromise<int, int>::make_pair();
    ASSERT_TRUE(outerKeeper.chain(*wrapped));
    EXPECT_EQ(outer.finished(), false);
    ASSERT_TRUE(keeper.fail(19));
    EXPECT_EQ(outer.finished(), true);
    EXPECT_EQ(outer.failed(), true);
    auto failedResult = outer.result();
    ASSERT_TRUE(failedResult);
    EXPECT_EQ(*failedResult, std::optional<int>{});
    auto failedError = outer.error();
    ASSERT_TRUE(failedError);
    EXPECT_EQ(*failedError, std::optional<int>{19});
    EXPECT_EQ(calls, 0);

    auto [success, successKeeper] = RpcPromise<int, int>::make_pair();
    auto transformed = success.wrap([&calls](int value) -> std::expected<int, StarException> {
        ++calls;
        return value + 1;
    });
    ASSERT_TRUE(transformed);
    auto [delegated, delegatedKeeper] = RpcPromise<int, int>::make_pair();
    ASSERT_TRUE(delegatedKeeper.chain(*transformed));
    ASSERT_TRUE(successKeeper.fulfill(10));
    EXPECT_EQ(calls, 0);
    auto delegatedResult = delegated.result();
    ASSERT_TRUE(delegatedResult);
    EXPECT_EQ(*delegatedResult, std::optional<int>{11});
    EXPECT_EQ(delegated.finished(), true);
    EXPECT_EQ(calls, 1);
}

TEST(RpcPromiseTest, ArbitraryPayloadTypesDoNotNeedDefaultConstruction) {
    auto [promise, keeper] = RpcPromise<NonDefaultValue, NonDefaultValue>::make_pair();
    ASSERT_TRUE(keeper.fulfill(NonDefaultValue(7)));
    auto result = promise.result();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_EQ((*result)->value, 7);
    auto noError = promise.error();
    ASSERT_TRUE(noError);
    EXPECT_FALSE(*noError);
    auto failed = RpcPromise<NonDefaultValue, NonDefaultValue>::make_failed(NonDefaultValue(12));
    EXPECT_EQ(failed.failed(), true);
    auto error = failed.error();
    ASSERT_TRUE(error);
    ASSERT_TRUE(*error);
    EXPECT_EQ((*error)->value, 12);

    auto [moveOnly, moveOnlyKeeper] =
        RpcPromise<std::unique_ptr<int>, std::unique_ptr<int>>::make_pair();
    ASSERT_TRUE(moveOnlyKeeper.fulfill(std::make_unique<int>(3)));
    EXPECT_EQ(moveOnly.succeeded(), true);
    auto moveOnlyFailure = RpcPromise<std::unique_ptr<int>, std::unique_ptr<int>>::make_failed(
        std::make_unique<int>(4));
    EXPECT_EQ(moveOnlyFailure.failed(), true);
}

TEST(RpcPromiseTest, ConcurrentKeepersChooseExactlyOneOutcome) {
    auto [promise, keeper] = RpcPromise<int, int>::make_pair();
    std::barrier start(3);
    std::atomic<int> rejected = 0;
    auto fulfillKeeper = keeper;
    auto failKeeper = keeper;
    std::thread fulfill([&] {
        start.arrive_and_wait();
        auto decision = fulfillKeeper.fulfill(5);
        if (!decision) {
            EXPECT_TRUE(decision.error().is<RpcPromiseException>());
            ++rejected;
        }
    });
    std::thread fail([&] {
        start.arrive_and_wait();
        auto decision = failKeeper.fail(6);
        if (!decision) {
            EXPECT_TRUE(decision.error().is<RpcPromiseException>());
            ++rejected;
        }
    });
    start.arrive_and_wait();
    fulfill.join();
    fail.join();
    EXPECT_EQ(rejected.load(), 1);
    EXPECT_EQ(promise.finished(), true);
    auto succeeded = promise.succeeded();
    auto failed = promise.failed();
    ASSERT_TRUE(succeeded);
    ASSERT_TRUE(failed);
    EXPECT_NE(*succeeded, *failed);
    if (*succeeded) {
        auto result = promise.result();
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, std::optional<int>{5});
    } else {
        auto error = promise.error();
        ASSERT_TRUE(error);
        EXPECT_EQ(*error, std::optional<int>{6});
    }
}

TEST(RpcPromiseTest, AutoFailOwnershipAndExplicitDecisions) {
    auto [abandoned, keeper] = RpcPromise<int>::make_pair();
    auto automatic = std::make_shared<AutoFailRpcPromiseKeeper<int>>(keeper);
    auto alias = automatic;
    automatic.reset();
    EXPECT_EQ(abandoned.finished(), false);
    alias.reset();
    EXPECT_EQ(abandoned.failed(), true);
    auto abandonedError = abandoned.error();
    ASSERT_TRUE(abandonedError);
    EXPECT_EQ(*abandonedError, std::optional<String>{"Keeper destroyed"});

    auto [fulfilled, fulfilledKeeper] = RpcPromise<int>::make_pair();
    {
        AutoFailRpcPromiseKeeper<int> automaticKeeper(fulfilledKeeper);
        ASSERT_TRUE(automaticKeeper.fulfill(10));
        auto second = automaticKeeper.fail("second decision");
        ASSERT_FALSE(second);
        EXPECT_TRUE(second.error().is<RpcPromiseException>());
    }
    auto fulfilledResult = fulfilled.result();
    ASSERT_TRUE(fulfilledResult);
    EXPECT_EQ(*fulfilledResult, std::optional<int>{10});

    auto [failed, failedKeeper] = RpcPromise<int>::make_pair();
    {
        AutoFailRpcPromiseKeeper<int> automaticKeeper(failedKeeper);
        ASSERT_TRUE(automaticKeeper.fail("explicit failure"));
    }
    auto failedError = failed.error();
    ASSERT_TRUE(failedError);
    EXPECT_EQ(*failedError, std::optional<String>{"explicit failure"});

    auto [delegated, delegatedKeeper] = RpcPromise<int>::make_pair();
    auto [target, targetKeeper] = RpcPromise<int>::make_pair();
    {
        AutoFailRpcPromiseKeeper<int> automaticKeeper(delegatedKeeper);
        ASSERT_TRUE(automaticKeeper.chain(target));
    }
    EXPECT_EQ(delegated.finished(), false);
    ASSERT_TRUE(targetKeeper.fulfill(17));
    auto delegatedResult = delegated.result();
    ASSERT_TRUE(delegatedResult);
    EXPECT_EQ(*delegatedResult, std::optional<int>{17});
}

TEST(RpcPromiseTest, WrapperRetainsCaptureUntilLastObserverDies) {
    std::weak_ptr<int> capture;
    {
        auto resource = std::make_shared<int>(9);
        capture = resource;
        auto wrapping = RpcPromise<int>::make_fulfilled(2).wrap(
            [resource](int value) -> std::expected<int, StarException> {
                return value + *resource;
            });
        ASSERT_TRUE(wrapping);
        auto wrapped = std::move(*wrapping);
        resource.reset();
        {
            auto observer = wrapped;
            auto result = observer.result();
            ASSERT_TRUE(result);
            EXPECT_EQ(*result, std::optional<int>{11});
        }
        EXPECT_FALSE(capture.expired());
    }
    EXPECT_TRUE(capture.expired());
}

TEST(RpcPromiseTest, EmptyHandlesReportDomainErrors) {
    RpcPromise<int> promise;
    RpcPromiseKeeper<int> keeper;
    auto finished = promise.finished();
    ASSERT_FALSE(finished);
    EXPECT_TRUE(finished.error().is<RpcPromiseException>());
    auto result = promise.result();
    ASSERT_FALSE(result);
    EXPECT_TRUE(result.error().is<RpcPromiseException>());
    auto fulfilled = keeper.fulfill(1);
    ASSERT_FALSE(fulfilled);
    EXPECT_TRUE(fulfilled.error().is<RpcPromiseException>());
    auto failed = keeper.fail("error");
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<RpcPromiseException>());
}

namespace {

std::expected<void, StarException> transfer_rpc(JsonRpc& from, JsonRpc& to) {
    auto packet = from.send();
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    return to.receive(packet->span());
}

Task<Json> collect_replies(Task<Json> first, Task<Json> second) {
    auto left = co_await std::move(first);
    if (!left)
        co_return std::move(left);
    auto right = co_await std::move(second);
    if (!right)
        co_return std::move(right);
    co_return Json(JsonArray{*left, *right});
}

}  // namespace

TEST(JsonRpcTest, ColdTasksResumeReentrantlyAndDistinguishFailureFromNull) {
    Logger logger;
    logger.remove_stdout_sink();
    std::optional<TaskResult<Json>> replies;
    int failures = 0;
    JsonRpc client(logger), server(logger);
    ASSERT_TRUE(
        server.register_handler("lookup", [](Json const& args) { return args.get("value"); }));
    JsonRpcInterface& rpc = client;
    Json payload = JsonObject{{"members", JsonArray{"Ada", "Lin"}}};
    auto pair =
        collect_replies(rpc.invoke_remote_task("lookup", JsonObject{{"value", Json()}}, {}),
                        rpc.invoke_remote_task("lookup", JsonObject{{"value", payload}}, {}));
    EXPECT_FALSE(client.has_pending());
    std::move(pair).start([&](TaskResult<Json> result) { replies.emplace(std::move(result)); });
    rpc.invoke_remote_task("lookup", JsonObject{}, {}).start([&](TaskResult<Json> result) {
        ++failures;
        ASSERT_FALSE(result);
        ASSERT_TRUE(std::holds_alternative<StarException>(result.error()));
        EXPECT_TRUE(std::get<StarException>(result.error()).is<JsonRpcException>());
        // The first reply started the second lookup. Deliver it while still
        // dispatching this batch, before its remaining legacy response.
        EXPECT_FALSE(replies);
        ASSERT_TRUE(client.has_pending());
        ASSERT_TRUE(transfer_rpc(client, server));
        ASSERT_TRUE(transfer_rpc(server, client));
    });
    auto legacy = rpc.invoke_remote("lookup", JsonObject{});
    ASSERT_TRUE(legacy);
    ASSERT_TRUE(transfer_rpc(client, server));
    EXPECT_FALSE(client.has_pending());
    EXPECT_FALSE(replies);
    EXPECT_EQ(failures, 0);
    ASSERT_TRUE(transfer_rpc(server, client));
    ASSERT_TRUE(replies && *replies);
    EXPECT_EQ(**replies, Json(JsonArray{Json(), payload}));
    EXPECT_EQ(failures, 1);
    EXPECT_EQ(legacy->result().value_or(std::nullopt), Json());
}

TEST(JsonRpcTest, InheritedAndExplicitStopWithdrawExactlyOnce) {
    Logger logger;
    JsonRpc client(logger);
    std::stop_source explicitStop, inherited;
    unsigned calls = 0;
    client.invoke_remote_task("pending", {}, explicitStop.get_token())
        .start(
            [&](TaskResult<Json> result) {
                ++calls;
                EXPECT_TRUE(!result && std::holds_alternative<TaskStopped>(result.error()));
            },
            inherited.get_token());
    ASSERT_TRUE(client.has_pending());
    inherited.request_stop();
    EXPECT_FALSE(client.has_pending());
    explicitStop.request_stop();
    EXPECT_EQ(calls, 1u);
}

TEST(JsonRpcTest, StopWithdrawsOnlyUnsentRequestsAndDiscardsLateReplies) {
    Logger logger;
    int stopped = 0;
    int remoteCalls = 0;
    JsonRpc client(logger), server(logger);
    ASSERT_TRUE(
        client.register_handler("local", [](Json const&) -> std::expected<Json, StarException> {
            return Json("local reply");
        }));
    ASSERT_TRUE(
        server.register_handler("count", [&](Json const&) -> std::expected<Json, StarException> {
            return Json(++remoteCalls);
        }));
    auto onStop = [&](TaskResult<Json> result) {
        ++stopped;
        EXPECT_TRUE(!result && std::holds_alternative<TaskStopped>(result.error()));
    };

    std::stop_source before;
    auto cold = client.invoke_remote_task("count", {}, before.get_token());
    before.request_stop();
    std::move(cold).start(onStop);
    EXPECT_EQ(stopped, 1);
    EXPECT_FALSE(client.has_pending());

    std::stop_source queued;
    client.invoke_remote_task("count", {}, queued.get_token()).start(onStop);
    auto opposite = server.invoke_remote("local", {});
    ASSERT_TRUE(opposite);
    ASSERT_TRUE(transfer_rpc(server, client));
    queued.request_stop();
    EXPECT_EQ(stopped, 2);
    ASSERT_TRUE(transfer_rpc(client, server));
    EXPECT_EQ(opposite->result().value_or(std::nullopt), Json("local reply"));
    EXPECT_EQ(remoteCalls, 0);

    std::stop_source sent;
    client.invoke_remote_task("count", {}, sent.get_token()).start(onStop);
    ASSERT_TRUE(transfer_rpc(client, server));
    EXPECT_EQ(remoteCalls, 1);
    std::thread cancel([&] { sent.request_stop(); });
    cancel.join();
    EXPECT_EQ(stopped, 3);
    ASSERT_TRUE(transfer_rpc(server, client));
    EXPECT_EQ(stopped, 3);
}

TEST(JsonRpcTest, EndpointRetirementDuringDispatchStopsOnlyItsOwnRequests) {
    Logger logger;
    int successes = 0;
    int stopped = 0;
    auto client = std::make_unique<JsonRpc>(logger);
    JsonRpc server(logger);
    ASSERT_TRUE(
        server.register_handler("next",
                                [n = 0](Json const&) mutable -> std::expected<Json, StarException> {
                                    return Json(++n);
                                }));
    auto onStop = [&](TaskResult<Json> result) {
        ++stopped;
        EXPECT_TRUE(!result && std::holds_alternative<TaskStopped>(result.error()));
    };
    auto cold = client->invoke_remote_task("next", {}, {});
    std::stop_source stop;
    client->invoke_remote_task("next", {}, stop.get_token()).start([&](TaskResult<Json> result) {
        ++successes;
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, Json(1));
        stop.request_stop();
        client.reset();
    });
    client->invoke_remote_task("next", {}, {}).start(onStop);
    auto legacy = client->invoke_remote("next", {});
    ASSERT_TRUE(legacy);
    JsonRpc copy = *client;
    EXPECT_FALSE(copy.has_pending());
    auto independent = copy.invoke_remote("next", {});
    ASSERT_TRUE(independent);
    ASSERT_TRUE(transfer_rpc(*client, server));
    auto reply = server.send();
    ASSERT_TRUE(reply);
    ASSERT_TRUE(copy.receive(reply->span()));
    EXPECT_EQ(successes, 0);
    EXPECT_EQ(stopped, 0);
    EXPECT_EQ(independent->finished(), false);

    ASSERT_TRUE(client->receive(reply->span()));
    EXPECT_FALSE(client);
    EXPECT_EQ(successes, 1);
    EXPECT_EQ(stopped, 1);
    EXPECT_EQ(legacy->cancelled(), true);
    std::move(cold).start(onStop);
    EXPECT_EQ(stopped, 2);
    ASSERT_TRUE(transfer_rpc(copy, server));
    ASSERT_TRUE(transfer_rpc(server, copy));
    EXPECT_EQ(independent->result().value_or(std::nullopt), Json(4));
}

TEST(JsonRpcTest, RemoteFailureStillFulfillsNull) {
    class FailingSink final : public LogSink {
    public:
        explicit FailingSink(JsonRpc const& receiver) : receiver(receiver) {}

        std::expected<void, StarException> log(std::string_view, LogLevel level) override {
            EXPECT_EQ(level, LogLevel::Error);
            EXPECT_FALSE(receiver.has_pending());
            ++calls;
            return std::unexpected(StarException("RPC log sink failed"));
        }

        JsonRpc const& receiver;
        int calls = 0;
    };

    Logger logger;
    JsonRpc sender(logger);
    JsonRpc receiver(logger);
    logger.remove_stdout_sink();
    auto sink = std::make_shared<FailingSink>(receiver);
    logger.add_sink(sink);
    auto response = sender.invoke_remote("remote", JsonArray{1, 2});
    ASSERT_TRUE(response);
    EXPECT_EQ(response->finished(), false);
    auto request = sender.send();
    ASSERT_TRUE(request);
    auto received = receiver.receive(request->span());
    ASSERT_FALSE(received);
    EXPECT_NE(std::string_view(received.error().what()).find("RPC log sink failed"),
              std::string_view::npos);
    EXPECT_TRUE(received.error().has_related_error());
    EXPECT_EQ(sink->calls, 1);
    EXPECT_TRUE(receiver.has_pending());

    auto reply = receiver.send();
    ASSERT_TRUE(reply);
    DataStreamBuffer legacy;
    ASSERT_TRUE(legacy.write_container(
        List<Json>{JsonObject{{"command", "fail"}, {"id", std::uint64_t{0}}}}));
    EXPECT_EQ(*reply, legacy.data());
    ASSERT_TRUE(sender.receive(reply->span()));
    EXPECT_EQ(response->finished(), true);
    EXPECT_EQ(response->succeeded(), true);
    EXPECT_EQ(response->failed(), false);
    auto result = response->result();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_TRUE((*result)->is_null());
    auto error = response->error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, std::optional<String>{});
}

TEST(JsonRpcTest, FailedCleanupStillRepliesOnceAndPropagates) {
    Logger logger;
    logger.remove_stdout_sink();
    JsonRpc sender(logger), receiver(logger);
    ASSERT_TRUE(receiver.register_handler(
        "decode", [](Json const& argument) -> std::expected<Json, StarException> {
            if (argument.is_null())
                return std::unexpected(JsonException("bad request").with_related(
                    StarException("cleanup failed"), "RPC rollback"));
            return argument;
        }));
    unsigned failures = 0;
    sender.invoke_remote_task("decode", {}, {}).start([&](TaskResult<Json> result) {
        ++failures;
        ASSERT_FALSE(result);
        ASSERT_TRUE(std::holds_alternative<StarException>(result.error()));
        EXPECT_TRUE(std::get<StarException>(result.error()).is<JsonRpcException>());
    });
    auto received = transfer_rpc(sender, receiver);
    ASSERT_FALSE(received);
    EXPECT_TRUE(received.error().has_related_error());
    EXPECT_TRUE(received.error().is<JsonException>());
    ASSERT_TRUE(transfer_rpc(receiver, sender));
    EXPECT_EQ(failures, 1u);
    auto next = sender.invoke_remote("decode", Json(73));
    ASSERT_TRUE(next);
    ASSERT_TRUE(transfer_rpc(sender, receiver));
    ASSERT_TRUE(transfer_rpc(receiver, sender));
    EXPECT_EQ(next->result().value_or(std::nullopt), Json(73));
    EXPECT_EQ(failures, 1u);
}

TEST(JsonRpcTest, SuccessfulTransportPreservesStructuredResult) {
    Logger logger;
    JsonRpc sender(logger);
    JsonRpc receiver(logger);
    auto payload = [](std::string_view text) -> Json {
        return JsonObject{{"values", JsonArray{text, 1, false, Json()}}};
    };
    ASSERT_TRUE(
        receiver.register_handler("echo payload ownership",
                                  [](Json const& arguments) -> std::expected<Json, StarException> {
                                      return arguments;
                                  }));
    JsonRpcInterface& interface = sender;
    auto lvalueResponse = [&] {
        String method = "echo payload ownership";
        Json arguments = payload("lvalue");
        auto response = interface.invoke_remote(method, arguments);
        EXPECT_EQ(arguments, payload("lvalue"));
        return response;
    }();
    ASSERT_TRUE(lvalueResponse);
    auto temporaryResponse =
        interface.invoke_remote("echo payload ownership", payload("temporary"));
    ASSERT_TRUE(temporaryResponse);

    {
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy.write_container(List<Json>{
            JsonObject{{"command", "request"},
                       {"id", std::uint64_t{0}},
                       {"handler", "echo payload ownership"},
                       {"arguments", payload("lvalue")}},
            JsonObject{{"command", "request"},
                       {"id", std::uint64_t{1}},
                       {"handler", "echo payload ownership"},
                       {"arguments", payload("temporary")}},
        }));
        auto request = sender.send();
        ASSERT_TRUE(request);
        EXPECT_EQ(*request, legacy.data());
        ASSERT_TRUE(receiver.receive(request->span()));
    }
    EXPECT_EQ(lvalueResponse->finished(), false);
    EXPECT_EQ(temporaryResponse->finished(), false);
    {
        DataStreamBuffer legacy;
        ASSERT_TRUE(legacy.write_container(List<Json>{
            JsonObject{{"command", "response"},
                       {"id", std::uint64_t{0}},
                       {"result", payload("lvalue")}},
            JsonObject{{"command", "response"},
                       {"id", std::uint64_t{1}},
                       {"result", payload("temporary")}},
        }));
        auto reply = receiver.send();
        ASSERT_TRUE(reply);
        EXPECT_EQ(*reply, legacy.data());
        ASSERT_TRUE(sender.receive(reply->span()));
    }
    EXPECT_EQ(lvalueResponse->succeeded(), true);
    EXPECT_EQ(temporaryResponse->succeeded(), true);
    auto lvalueResult = lvalueResponse->result();
    ASSERT_TRUE(lvalueResult);
    EXPECT_EQ(*lvalueResult, std::optional<Json>{payload("lvalue")});
    auto temporaryResult = temporaryResponse->result();
    ASSERT_TRUE(temporaryResult);
    EXPECT_EQ(*temporaryResult, std::optional<Json>{payload("temporary")});
    auto error = lvalueResponse->error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, std::optional<String>{});
}

TEST(JsonRpcTest, StrictFieldsPreserveRequestValidationOrder) {
    class RecordingSink final : public LogSink {
    public:
        std::expected<void, StarException> log(std::string_view message, LogLevel) override {
            errors.emplace_back(message);
            return {};
        }
        std::vector<std::string> errors;
    };

    Logger logger;
    logger.remove_stdout_sink();
    auto sink = std::make_shared<RecordingSink>();
    logger.add_sink(sink);
    JsonRpc receiver(logger);
    int calls = 0;
    ASSERT_TRUE(receiver.register_handler("echo",
                                          [&calls](Json const& arguments)
                                              -> std::expected<Json, StarException> {
                                              ++calls;
                                              return arguments;
                                          }));

    std::pair<Json, std::string_view> const invalidEnvelopes[] = {
        {JsonArray{}, "must be Object type"},
        {JsonObject{}, "No such key in Json::get(\"command\")"},
        {JsonObject{{"command", Json()}}, "Cannot convert from null to string"},
        {JsonObject{{"command", "request"}, {"handler", Json()}},
         "No such key in Json::get(\"id\")"},
    };
    for (auto const& [request, diagnostic] : invalidEnvelopes) {
        SCOPED_TRACE(diagnostic);
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write_container(List<Json>{request}));
        auto received = receiver.receive(wire.span());
        ASSERT_FALSE(received);
        EXPECT_TRUE(received.error().is<JsonException>());
        EXPECT_NE(std::string_view(received.error().what()).find(diagnostic),
                  std::string_view::npos);
    }
    EXPECT_TRUE(sink->errors.empty());
    EXPECT_FALSE(receiver.has_pending());

    Json id = JsonObject{{"key", JsonArray{1, 2}}};
    DataStreamBuffer wire;
    ASSERT_TRUE(wire.write_container(List<Json>{
        JsonObject{{"command", "request"}, {"id", "missing handler"}},
        JsonObject{{"command", "request"}, {"id", "bad handler"}, {"handler", Json()}},
        JsonObject{{"command", "request"}, {"id", "unknown handler"}, {"handler", "nope"}},
        JsonObject{{"command", "request"}, {"id", "missing arguments"}, {"handler", "echo"}},
        JsonObject{{"command", "ignored"}},
        JsonObject{{"command", "request"}, {"id", id}, {"handler", "echo"}, {"arguments", Json()}},
    }));
    ASSERT_TRUE(receiver.receive(wire.span()));
    EXPECT_EQ(calls, 1);
    ASSERT_EQ(sink->errors.size(), 4u);
    EXPECT_NE(sink->errors[0].find("No such key in Json::get(\"handler\")"), std::string::npos);
    EXPECT_NE(sink->errors[1].find("Cannot convert from null to string"), std::string::npos);
    EXPECT_NE(sink->errors[2].find("Unknown handler 'nope'"), std::string::npos);
    EXPECT_NE(sink->errors[3].find("No such key in Json::get(\"arguments\")"), std::string::npos);

    auto reply = receiver.send();
    ASSERT_TRUE(reply);
    DataStreamBuffer outgoing(std::move(*reply));
    List<Json> replies;
    ASSERT_TRUE(outgoing.read_container(replies));
    EXPECT_EQ(replies, (List<Json>{
                           JsonObject{{"command", "fail"}, {"id", "missing handler"}},
                           JsonObject{{"command", "fail"}, {"id", "bad handler"}},
                           JsonObject{{"command", "fail"}, {"id", "unknown handler"}},
                           JsonObject{{"command", "fail"}, {"id", "missing arguments"}},
                           JsonObject{{"command", "response"}, {"id", id}, {"result", Json()}},
                       }));
}

TEST(JsonRpcTest, TruncatedContainerDoesNotDispatchItsCompleteFirstRequest) {
    Logger logger;
    JsonRpc sender(logger);
    JsonRpc receiver(logger);
    int calls = 0;
    ASSERT_TRUE(receiver.register_handler("echo",
                                          [&calls](Json const& arguments)
                                              -> std::expected<Json, StarException> {
                                              ++calls;
                                              return arguments;
                                          }));
    Json firstArguments = JsonObject{{"message", "first"}, {"values", JsonArray{1, false, Json()}}};
    Json secondArguments = JsonObject{{"message", "second"}};
    auto firstResponse = sender.invoke_remote("echo", firstArguments);
    ASSERT_TRUE(firstResponse);
    auto secondResponse = sender.invoke_remote("echo", secondArguments);
    ASSERT_TRUE(secondResponse);
    auto request = sender.send();
    ASSERT_TRUE(request);
    ASSERT_FALSE(request->empty());
    auto truncated = *request;
    truncated.resize(truncated.size() - 1);

    EXPECT_FALSE(receiver.receive(truncated.span()));
    EXPECT_EQ(calls, 0);
    EXPECT_FALSE(receiver.has_pending());
    EXPECT_EQ(firstResponse->finished(), false);
    EXPECT_EQ(secondResponse->finished(), false);

    ASSERT_TRUE(receiver.receive(request->span()));
    EXPECT_EQ(calls, 2);
    auto reply = receiver.send();
    ASSERT_TRUE(reply);
    ASSERT_TRUE(sender.receive(reply->span()));
    auto firstResult = firstResponse->result();
    ASSERT_TRUE(firstResult);
    EXPECT_EQ(*firstResult, std::optional<Json>{firstArguments});
    auto secondResult = secondResponse->result();
    ASSERT_TRUE(secondResult);
    EXPECT_EQ(*secondResult, std::optional<Json>{secondArguments});
}

TEST(JsonRpcTest, HandlerRegistrationPreservesActiveCallableState) {
    Logger logger;
    JsonRpc sender(logger);
    JsonRpc receiver(logger);
    ASSERT_TRUE(
        receiver
            .register_handler("grow",
                              [&receiver, visits = 0](
                                  Json const&) mutable -> std::expected<Json, StarException> {
                                  if (++visits == 1) {
                                      for (int i = 0; i < 256; ++i) {
                                          auto added =
                                              receiver
                                                  .register_handler(Star::format("generated-{}", i),
                                                                    [i](Json const&)
                                                                        -> std::expected<
                                                                            Json, StarException> {
                                                                        return Json(i);
                                                                    });
                                          if (!added)
                                              return std::unexpected(std::move(added.error()));
                                      }
                                  }
                                  return Json(++visits);
                              }));

    for (int expected : {2, 4}) {
        auto response = sender.invoke_remote("grow", Json());
        ASSERT_TRUE(response);
        auto request = sender.send();
        ASSERT_TRUE(request);
        ASSERT_TRUE(receiver.receive(request->span()));
        auto reply = receiver.send();
        ASSERT_TRUE(reply);
        ASSERT_TRUE(sender.receive(reply->span()));
        auto result = response->result();
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, std::optional<Json>{Json(expected)});
    }

    auto response = sender.invoke_remote("generated-255", Json());
    ASSERT_TRUE(response);
    auto request = sender.send();
    ASSERT_TRUE(request);
    ASSERT_TRUE(receiver.receive(request->span()));
    auto reply = receiver.send();
    ASSERT_TRUE(reply);
    ASSERT_TRUE(sender.receive(reply->span()));
    auto result = response->result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, std::optional<Json>{Json(255)});
}

TEST(JsonRpcTest, MalformedResponseLeavesKeeperForValidReply) {
    Logger logger;
    JsonRpc sender(logger);
    auto response = sender.invoke_remote("remote", Json{});
    ASSERT_TRUE(response);
    auto wire = sender.send();
    ASSERT_TRUE(wire);
    DataStreamBuffer outgoing(std::move(*wire));
    List<Json> requests;
    ASSERT_TRUE(outgoing.read_container(requests));
    ASSERT_EQ(requests.size(), 1u);
    auto id = requests[0].get("id");
    ASSERT_TRUE(id);

    DataStreamBuffer malformed;
    ASSERT_TRUE(
        malformed.write_container(List<Json>{JsonObject{{"command", "response"}, {"id", *id}}}));
    ASSERT_TRUE(sender.receive(malformed.span()));
    EXPECT_EQ(response->finished(), false);

    DataStreamBuffer valid;
    ASSERT_TRUE(valid.write_container(
        List<Json>{JsonObject{{"command", "response"}, {"id", *id}, {"result", 42}}}));
    ASSERT_TRUE(sender.receive(valid.span()));
    auto result = response->result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, std::optional<Json>{Json(42)});
}

TEST(JsonRpcTest, ErasingAnActiveHandlerKeepsItsClosureAliveUntilReturn) {
    for (bool clearAll : {false, true}) {
        SCOPED_TRACE(clearAll ? "clear" : "remove");
        Logger logger;
        JsonRpc sender(logger);
        JsonRpc receiver(logger);
        auto token = std::make_shared<int>(0);
        std::weak_ptr<int> lifetime = token;
        ASSERT_TRUE(
            receiver.register_handler("erase",
                                      [token = std::move(token), &receiver, clearAll](
                                          Json const&) -> std::expected<Json, StarException> {
                                          std::weak_ptr<int> witness = token;
                                          if (clearAll)
                                              receiver.clear_handlers();
                                          else if (auto removed = receiver.remove_handler("erase");
                                                   !removed)
                                              return std::unexpected(std::move(removed.error()));
                                          return Json(!witness.expired());
                                      }));

        auto response = sender.invoke_remote("erase", Json{});
        ASSERT_TRUE(response);
        auto request = sender.send();
        ASSERT_TRUE(request);
        ASSERT_TRUE(receiver.receive(request->span()));
        EXPECT_TRUE(lifetime.expired());
        EXPECT_FALSE(receiver.remove_handler("erase"));
        auto reply = receiver.send();
        ASSERT_TRUE(reply);
        ASSERT_TRUE(sender.receive(reply->span()));
        auto result = response->result();
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, std::optional<Json>{Json(true)});
    }
}

TEST(JsonRpcTest, EndpointCopiesKeepIndependentCallableState) {
    Logger logger;
    JsonRpc sender(logger);
    JsonRpc receiver(logger);
    std::vector<int> visits;
    ASSERT_TRUE(receiver.register_handler("count",
                                          [&visits, count = 0](Json const&) mutable
                                              -> std::expected<Json, StarException> {
                                              visits.push_back(++count);
                                              return Json(count);
                                          }));
    ASSERT_TRUE(sender.invoke_remote("count", Json{}));
    auto request = sender.send();
    ASSERT_TRUE(request);
    ASSERT_TRUE(receiver.receive(request->span()));
    JsonRpc copy = receiver;
    ASSERT_TRUE(copy.receive(request->span()));
    ASSERT_TRUE(receiver.receive(request->span()));
    EXPECT_EQ(visits, (std::vector<int>{1, 2, 2}));
}

static void expect_observation(RpcPromise<int> const& promise, std::optional<int> value) {
    auto result = promise.result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, value);
}

TEST(RpcPromiseTest, NestedObservationSeesPendingUntilTheTransformPublishes) {
    RpcPromise<int> view;
    auto wrapped = RpcPromise<int>::make_fulfilled(7).wrap(
        [&](int value) -> std::expected<int, StarException> {
            EXPECT_EQ(view.status(), RpcPromiseStatus::Pending);
            expect_observation(view, std::nullopt);
            return value + 1;
        });
    ASSERT_TRUE(wrapped);
    view = *wrapped;
    expect_observation(view, 8);
}

TEST(RpcPromiseTest, ReciprocalTransformsDoNotWaitForEachOther) {
    RpcPromise<int> first, second;
    std::barrier sync(2);
    auto transform = [&](RpcPromise<int>& peer) {
        return [&](int value) -> std::expected<int, StarException> {
            sync.arrive_and_wait();
            EXPECT_EQ(peer.status(), RpcPromiseStatus::Pending);
            sync.arrive_and_wait();
            return value;
        };
    };
    auto left = RpcPromise<int>::make_fulfilled(1).wrap(transform(second));
    auto right = RpcPromise<int>::make_fulfilled(2).wrap(transform(first));
    ASSERT_TRUE(left && right);
    first = *left;
    second = *right;
    std::thread observer([&] { expect_observation(first, 1); });
    expect_observation(second, 2);
    observer.join();
}

TEST(RpcPromiseTest, ScopedProgressHasOnlyOneDriverAcrossReentryAndConcurrentPolls) {
    struct Progress {
        RpcPromise<int>& view;
        std::atomic<int>& calls;
        std::latch& entered;
        std::latch& resume;

        std::expected<void, StarException> poll() {
            if (++calls == 1) {
                EXPECT_EQ(view.status(), RpcPromiseStatus::Pending);
                entered.count_down();
                resume.wait();
            }
            return {};
        }
        std::expected<void, StarException> cancel() { return {}; }
    };
    auto [source, keeper] = RpcPromise<int>::make_pair();
    std::atomic<int> calls = 0;
    std::latch entered(1), resume(1);
    RpcPromise<int> view;
    auto scoped = source.with_cancellation(std::stop_token{}, "closed",
                                           Progress{view, calls, entered, resume});
    ASSERT_TRUE(scoped);
    view = *scoped;
    std::thread driver([&] { expect_observation(view, 42); });
    entered.wait();
    EXPECT_EQ(view.status(), RpcPromiseStatus::Pending);
    EXPECT_TRUE(keeper.fulfill(42));
    resume.count_down();
    driver.join();
    EXPECT_EQ(calls.load(), 1);
}

TEST(RpcPromiseTest, ConcurrentObserversShareOneLazyEvaluation) {
    std::atomic<int> calls = 0;
    auto wrapped = RpcPromise<int>::make_fulfilled(7).wrap(
        [&calls](int value) -> std::expected<int, StarException> {
            ++calls;
            return value * 3;
        });
    ASSERT_TRUE(wrapped);
    std::barrier start(5);
    std::atomic<int> observed = 0;
    std::vector<std::thread> observers;
    for (int i = 0; i != 4; ++i) {
        observers.emplace_back([observer = *wrapped, &start, &observed] {
            start.arrive_and_wait();
            auto result = observer.result();
            ASSERT_TRUE(result);
            ASSERT_TRUE(*result);
            EXPECT_EQ(**result, 21);
            if (**result == 21)
                ++observed;
        });
    }
    start.arrive_and_wait();
    for (auto& observer : observers)
        observer.join();
    EXPECT_EQ(observed.load(), 4);
    EXPECT_EQ(calls.load(), 1);
}

TEST(RpcPromiseTest, WrapperCachesOwnedValue) {
    int value = 13;
    auto wrapped = RpcPromise<int>::make_fulfilled(1).wrap(
        [&value](int) -> std::expected<int, StarException> { return value; });
    ASSERT_TRUE(wrapped);
    auto initialResult = wrapped->result();
    ASSERT_TRUE(initialResult);
    EXPECT_EQ(*initialResult, std::optional<int>{13});
    value = 24;
    auto cachedResult = wrapped->result();
    ASSERT_TRUE(cachedResult);
    EXPECT_EQ(*cachedResult, std::optional<int>{13});
}

TEST(RpcPromiseTest, CancellationIsTerminalAndDiscardsLateProducerDecisions) {
    auto [promise, keeper] = RpcPromise<int, int>::make_pair();
    EXPECT_EQ(promise.status(), RpcPromiseStatus::Pending);
    EXPECT_EQ(keeper.cancel(17), true);
    EXPECT_EQ(promise.status(), RpcPromiseStatus::Cancelled);
    EXPECT_EQ(promise.finished(), true);
    EXPECT_EQ(promise.succeeded(), false);
    EXPECT_EQ(promise.failed(), true);
    EXPECT_EQ(promise.cancelled(), true);
    auto error = promise.error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, (std::optional<int>{17}));
    auto result = promise.result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (std::optional<int>{}));
    EXPECT_EQ(promise.cancel(19), false);
    EXPECT_EQ(keeper.cancel(20), false);
    ASSERT_TRUE(keeper.fulfill(1));
    ASSERT_TRUE(keeper.fail(2));
    ASSERT_TRUE(keeper.chain(RpcPromise<int, int>{}));
    error = promise.error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, (std::optional<int>{17}));

    EXPECT_EQ((RpcPromise<int, int>::make_fulfilled(3).cancel(9)), false);
    EXPECT_EQ((RpcPromise<int, int>::make_failed(4).cancel(9)), false);
    auto [delegated, delegatedKeeper] = RpcPromise<int, int>::make_pair();
    auto [target, targetKeeper] = RpcPromise<int, int>::make_pair();
    ASSERT_TRUE(delegatedKeeper.chain(target));
    EXPECT_EQ(delegated.cancel(8), false);
    EXPECT_EQ(targetKeeper.cancel(7), true);
    EXPECT_EQ(delegated.status(), RpcPromiseStatus::Cancelled);

    RpcPromise<int> empty;
    RpcPromiseKeeper<int> emptyKeeper;
    EXPECT_FALSE(empty.status());
    EXPECT_FALSE(empty.cancel("closed"));
    EXPECT_FALSE(emptyKeeper.cancel("closed"));
    EXPECT_FALSE(empty.with_cancellation(std::stop_token{}, "closed"));
    auto [automaticPromise, automaticKeeper] = RpcPromise<int>::make_pair();
    {
        AutoFailRpcPromiseKeeper<int> automatic(automaticKeeper);
        EXPECT_EQ(automatic.cancel("closed"), true);
    }
    EXPECT_EQ(automaticPromise.status(), RpcPromiseStatus::Cancelled);
    auto automaticError = automaticPromise.error();
    ASSERT_TRUE(automaticError);
    EXPECT_EQ(*automaticError, (std::optional<String>{"closed"}));
}

TEST(RpcPromiseTest, CancellationBeforeCompletionKeepsNativeDecision) {
    auto [promise, keeper] = RpcPromise<int, int>::make_pair();
    EXPECT_EQ(promise.cancel(9), true);
    EXPECT_TRUE(keeper.fulfill(42));
    EXPECT_EQ(promise.status(), RpcPromiseStatus::Cancelled);
}

TEST(RpcPromiseTest, CompletionBeforeCancellationKeepsNativeDecision) {
    auto [promise, keeper] = RpcPromise<int, int>::make_pair();
    EXPECT_TRUE(keeper.fulfill(42));
    EXPECT_EQ(promise.cancel(9), false);
    EXPECT_EQ(promise.status(), RpcPromiseStatus::Succeeded);
}

TEST(RpcPromiseTest, ScopedChainedViewCancelsWithoutChangingSourceObservers) {
    auto [source, sourceKeeper] = RpcPromise<int>::make_pair();
    auto [chained, chainedKeeper] = RpcPromise<int>::make_pair();
    ASSERT_TRUE(chainedKeeper.chain(source));
    std::stop_source lifetime;
    auto scoped = chained.with_cancellation(lifetime.get_token(), "closed");
    ASSERT_TRUE(scoped);
    auto reused = scoped->with_cancellation(lifetime.get_token(), "different reason");
    ASSERT_TRUE(reused);
    auto independent = chained.with_cancellation(lifetime.get_token(), "independent");
    ASSERT_TRUE(independent);
    EXPECT_EQ(scoped->cancel("manual"), true);
    auto error = reused->error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, (std::optional<String>{"manual"}));
    EXPECT_EQ(independent->status(), RpcPromiseStatus::Pending);
    EXPECT_EQ(chained.status(), RpcPromiseStatus::Pending);
    lifetime.request_stop();
    EXPECT_EQ(independent->status(), RpcPromiseStatus::Cancelled);
    EXPECT_EQ(source.status(), RpcPromiseStatus::Pending);
    ASSERT_TRUE(sourceKeeper.fulfill(51));
    auto result = source.result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (std::optional<int>{51}));
    auto chainedResult = chained.result();
    ASSERT_TRUE(chainedResult);
    EXPECT_EQ(*chainedResult, (std::optional<int>{51}));
    EXPECT_EQ(scoped->status(), RpcPromiseStatus::Cancelled);
    EXPECT_EQ(independent->status(), RpcPromiseStatus::Cancelled);
}

TEST(RpcPromiseTest, ScopedCancellationWinsBeforePublicationButNotAfter) {
    struct Progress {
        std::latch& entered;
        std::latch& resume;
        std::atomic<int>& cancelled;
        std::expected<void, StarException> poll() {
            entered.count_down();
            resume.wait();
            return {};
        }
        std::expected<void, StarException> cancel() {
            ++cancelled;
            return {};
        }
    };
    auto [source, keeper] = RpcPromise<int>::make_pair();
    std::stop_source lifetime;
    std::latch entered(1), resume(1);
    std::atomic<int> cancelled = 0;
    auto view = source.with_cancellation(lifetime.get_token(), "closed",
                                         Progress{entered, resume, cancelled});
    ASSERT_TRUE(view);
    ASSERT_TRUE(keeper.fulfill(22));
    std::thread observer([&] { EXPECT_EQ(view->status(), RpcPromiseStatus::Cancelled); });
    entered.wait();
    lifetime.request_stop();
    EXPECT_EQ(cancelled.load(), 1);
    EXPECT_EQ(view->cancel("again"), false);
    resume.count_down();
    observer.join();
    auto result = source.result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (std::optional<int>{22}));

    auto [completedSource, completedKeeper] = RpcPromise<int>::make_pair();
    std::stop_source completedLifetime;
    auto completedView = completedSource.with_cancellation(completedLifetime.get_token(), "closed");
    ASSERT_TRUE(completedView);
    ASSERT_TRUE(completedKeeper.fulfill(23));
    EXPECT_EQ(completedView->status(), RpcPromiseStatus::Succeeded);
    completedLifetime.request_stop();
    auto completedResult = completedView->result();
    ASSERT_TRUE(completedResult);
    EXPECT_EQ(*completedResult, (std::optional<int>{23}));
}

TEST(RpcPromiseTest, ScopedProgressMayReenterCancellationAndQueries) {
    struct Progress {
        RpcPromise<int>& view;
        int& cancellations;
        std::expected<void, StarException> poll() {
            auto cancelled = view.cancel("poll cancelled");
            if (!cancelled)
                return std::unexpected(std::move(cancelled.error()));
            return {};
        }
        std::expected<void, StarException> cancel() {
            ++cancellations;
            EXPECT_EQ(view.status(), RpcPromiseStatus::Cancelled);
            EXPECT_EQ(view.cancel("reentrant"), false);
            return {};
        }
    };
    int conversions = 0;
    auto source = RpcPromise<int>::make_fulfilled(5).wrap(
        [&](int value) -> std::expected<int, StarException> {
            ++conversions;
            return value;
        });
    ASSERT_TRUE(source);
    RpcPromise<int> view;
    int cancellations = 0;
    auto scoped =
        source->with_cancellation(std::stop_token{}, "closed", Progress{view, cancellations});
    ASSERT_TRUE(scoped);
    view = *scoped;
    EXPECT_EQ(view.status(), RpcPromiseStatus::Cancelled);
    EXPECT_EQ(cancellations, 1);
    EXPECT_EQ(conversions, 0);
    EXPECT_EQ(source->status(), RpcPromiseStatus::Succeeded);
    EXPECT_EQ(conversions, 1);
}

TEST(RpcPromiseTest, StopCallbackPinsStateWhileHookDropsLastObservation) {
    struct Progress {
        RpcPromise<int>& observation;
        std::weak_ptr<int>& capture;
        std::shared_ptr<int> owned;
        int& cancellations;
        std::expected<void, StarException> poll() {
            return {};
        }
        std::expected<void, StarException> cancel() {
            observation = {};
            EXPECT_FALSE(capture.expired());
            EXPECT_EQ(*owned, 7);
            ++cancellations;
            return {};
        }
    };
    auto [source, keeper] = RpcPromise<int>::make_pair();
    std::stop_source lifetime;
    RpcPromise<int> observation;
    std::weak_ptr<int> capture;
    int cancellations = 0;
    {
        auto owned = std::make_shared<int>(7);
        capture = owned;
        auto scoped = source.with_cancellation(lifetime.get_token(), "closed",
                                               Progress{observation, capture, std::move(owned),
                                                        cancellations});
        ASSERT_TRUE(scoped);
        observation = std::move(*scoped);
    }
    EXPECT_FALSE(capture.expired());
    lifetime.request_stop();
    EXPECT_EQ(cancellations, 1);
    EXPECT_TRUE(capture.expired());
    EXPECT_EQ(source.status(), RpcPromiseStatus::Pending);
    ASSERT_TRUE(keeper.fulfill(6));
}

TEST(RpcPromiseTest, DroppingScopedObservationUnregistersWithoutCancellingOperation) {
    struct Progress {
        int& cancellations;
        std::expected<void, StarException> poll() {
            return {};
        }
        std::expected<void, StarException> cancel() {
            ++cancellations;
            return {};
        }
    };
    auto [source, keeper] = RpcPromise<int>::make_pair();
    std::stop_source lifetime;
    int cancellations = 0;
    {
        auto view =
            source.with_cancellation(lifetime.get_token(), "closed", Progress{cancellations});
        ASSERT_TRUE(view);
    }
    lifetime.request_stop();
    EXPECT_EQ(cancellations, 0);
    EXPECT_EQ(source.status(), RpcPromiseStatus::Pending);
    ASSERT_TRUE(keeper.fulfill(3));
}

TEST(RpcPromiseTest, ScopedNullAndNonDefaultPayloadsRemainCachedWithoutStatusCopies) {
    std::stop_source stopped;
    stopped.request_stop();
    auto terminal =
        RpcPromise<Json>::make_fulfilled(Json()).with_cancellation(stopped.get_token(), "closed");
    ASSERT_TRUE(terminal);
    EXPECT_EQ(terminal->status(), RpcPromiseStatus::Succeeded);
    auto null = terminal->result();
    ASSERT_TRUE(null);
    ASSERT_TRUE(*null);
    EXPECT_TRUE((*null)->is_null());

    auto [source, keeper] = RpcPromise<Json>::make_pair();
    std::stop_source lifetime;
    auto view = source.with_cancellation(lifetime.get_token(), "closed");
    ASSERT_TRUE(view);
    ASSERT_TRUE(keeper.fulfill(Json()));
    auto result = view->result();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_TRUE((*result)->is_null());
    lifetime.request_stop();
    EXPECT_EQ(view->status(), RpcPromiseStatus::Succeeded);

    auto [nonDefault, nonDefaultKeeper] = RpcPromise<NonDefaultValue, NonDefaultValue>::make_pair();
    std::stop_source nonDefaultLifetime;
    auto nonDefaultView =
        nonDefault.with_cancellation(nonDefaultLifetime.get_token(), NonDefaultValue(12));
    ASSERT_TRUE(nonDefaultView);
    nonDefaultLifetime.request_stop();
    EXPECT_EQ(nonDefaultView->status(), RpcPromiseStatus::Cancelled);
    auto reason = nonDefaultView->error();
    ASSERT_TRUE(reason);
    ASSERT_TRUE(*reason);
    EXPECT_EQ((**reason).value, 12);
    ASSERT_TRUE(nonDefaultKeeper.fulfill(NonDefaultValue(13)));
    EXPECT_EQ(nonDefault.status(), RpcPromiseStatus::Succeeded);
    auto completedNonDefault =
        nonDefault.with_cancellation(stopped.get_token(), NonDefaultValue(20));
    ASSERT_TRUE(completedNonDefault);
    EXPECT_EQ(completedNonDefault->status(), RpcPromiseStatus::Succeeded);
    auto cachedNonDefault = completedNonDefault->result();
    ASSERT_TRUE(cachedNonDefault);
    ASSERT_TRUE(*cachedNonDefault);
    EXPECT_EQ((**cachedNonDefault).value, 13);

    auto [moveOnly, moveOnlyKeeper] =
        RpcPromise<std::unique_ptr<int>, std::unique_ptr<int>>::make_pair();
    std::stop_source moveOnlyLifetime;
    auto moveOnlyView =
        moveOnly.with_cancellation(moveOnlyLifetime.get_token(), std::make_unique<int>(9));
    ASSERT_TRUE(moveOnlyView);
    ASSERT_TRUE(moveOnlyKeeper.fulfill(std::make_unique<int>(2)));
    EXPECT_EQ(moveOnlyView->status(), RpcPromiseStatus::Succeeded);
    moveOnlyLifetime.request_stop();
    EXPECT_EQ(moveOnlyView->status(), RpcPromiseStatus::Succeeded);
}

TEST(RpcPromiseTest, WrapperSupportsReentrantCancellationAndPropagatesCancelledSources) {
    RpcPromise<int> observation;
    int calls = 0;
    auto wrapper =
        RpcPromise<int>::make_fulfilled(1).wrap([&](int) -> std::expected<int, StarException> {
            ++calls;
            EXPECT_EQ(observation.cancel("inside transform"), true);
            return std::unexpected(StarException("discarded diagnostic"));
        });
    ASSERT_TRUE(wrapper);
    observation = *wrapper;
    EXPECT_EQ(observation.status(), RpcPromiseStatus::Cancelled);
    auto error = observation.error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, (std::optional<String>{"inside transform"}));
    EXPECT_EQ(calls, 1);

    auto [source, keeper] = RpcPromise<int, int>::make_pair();
    auto propagated =
        source.wrap([](int value) -> std::expected<int, StarException> { return value; });
    ASSERT_TRUE(propagated);
    EXPECT_EQ(keeper.cancel(4), true);
    EXPECT_EQ(propagated->status(), RpcPromiseStatus::Cancelled);
    auto propagatedError = propagated->error();
    ASSERT_TRUE(propagatedError);
    EXPECT_EQ(*propagatedError, (std::optional<int>{4}));
}

TEST(RpcPromiseTest, SingleFlightCancellationWakesObserversAndDiscardsLateTransform) {
    std::latch entered(1), resume(1), observerStarted(1), observerFinished(1);
    std::atomic<int> calls = 0;
    auto wrapped = RpcPromise<int>::make_fulfilled(7).wrap(
        [&](int value) -> std::expected<int, StarException> {
            ++calls;
            entered.count_down();
            resume.wait();
            return value * 2;
        });
    ASSERT_TRUE(wrapped);
    std::thread evaluator([&] { EXPECT_EQ(wrapped->status(), RpcPromiseStatus::Cancelled); });
    entered.wait();
    std::thread observer([&] {
        observerStarted.count_down();
        EXPECT_EQ(wrapped->status(), RpcPromiseStatus::Cancelled);
        observerFinished.count_down();
    });
    observerStarted.wait();
    EXPECT_EQ(wrapped->cancel("closed"), true);
    observerFinished.wait();
    EXPECT_EQ(calls.load(), 1);
    resume.count_down();
    evaluator.join();
    observer.join();
    auto result = wrapped->result();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (std::optional<int>{}));
    auto error = wrapped->error();
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, (std::optional<String>{"closed"}));
}

TEST(RpcPromiseTest, AlreadyStoppedLifetimeEagerlyCancelsOnlyPendingViews) {
    struct Progress {
        int& polls;
        int& cancellations;
        std::expected<void, StarException> poll() {
            ++polls;
            return {};
        }
        std::expected<void, StarException> cancel() {
            ++cancellations;
            return {};
        }
    };
    std::stop_source lifetime;
    lifetime.request_stop();
    int polls = 0, cancellations = 0;
    auto [source, keeper] = RpcPromise<int>::make_pair();
    auto view =
        source.with_cancellation(lifetime.get_token(), "closed", Progress{polls, cancellations});
    ASSERT_TRUE(view);
    EXPECT_EQ(cancellations, 1);
    EXPECT_EQ(polls, 0);
    EXPECT_EQ(view->status(), RpcPromiseStatus::Cancelled);
    EXPECT_EQ(source.status(), RpcPromiseStatus::Pending);
    ASSERT_TRUE(keeper.fulfill(8));
    auto terminal =
        source.with_cancellation(lifetime.get_token(), "closed", Progress{polls, cancellations});
    ASSERT_TRUE(terminal);
    EXPECT_EQ(terminal->status(), RpcPromiseStatus::Succeeded);
    EXPECT_EQ(cancellations, 1);
    EXPECT_EQ(polls, 0);
}

namespace {
template <class Promise, class Function>
concept can_wrap =
    requires(Promise promise, Function function) { promise.wrap(std::move(function)); };

template <class Progress>
concept can_observe_with = requires(RpcPromise<int> promise, Progress progress) {
    promise.with_cancellation(std::stop_token{}, "closed", std::move(progress));
};

template <class Promise>
concept can_read_result = requires(Promise const& promise) { promise.result(); };

template <class Promise>
concept can_read_error = requires(Promise const& promise) { promise.error(); };

struct MutableTransform {
    std::expected<int, StarException> operator()(int);
};
using IntTransform = decltype([](int value) -> std::expected<int, StarException> { return value; });
using MoveOnlyValue = std::unique_ptr<int>;
static_assert(can_wrap<RpcPromise<int>, IntTransform>);
static_assert(!can_wrap<RpcPromise<int>, decltype([](int) { return std::optional<int>{}; })>);
static_assert(
    !can_wrap<RpcPromise<int>, decltype([](int) -> std::expected<int, int> { return 1; })>);
static_assert(!can_wrap<RpcPromise<int>,
                        decltype([](int) -> std::expected<void, StarException> { return {}; })>);
static_assert(!can_wrap<RpcPromise<int>, MutableTransform>);
static_assert(!can_wrap<RpcPromise<int, MoveOnlyValue>, IntTransform>);
static_assert(can_read_result<RpcPromise<int, MoveOnlyValue>> &&
              !can_read_error<RpcPromise<int, MoveOnlyValue>>);
static_assert(!can_read_result<RpcPromise<MoveOnlyValue, int>> &&
              can_read_error<RpcPromise<MoveOnlyValue, int>>);

struct PollOnly {
    std::expected<void, StarException> poll();
};
struct WrongProgressResult {
    std::expected<int, StarException> poll();
    std::expected<void, StarException> cancel();
};
static_assert(can_observe_with<std::monostate>);
static_assert(!can_observe_with<PollOnly> && !can_observe_with<WrongProgressResult>);
static_assert(std::copyable<RpcPromiseKeeper<int>>);
using AutoKeeper = AutoFailRpcPromiseKeeper<int>;
static_assert(!std::is_copy_constructible_v<AutoKeeper> && !std::is_copy_assignable_v<AutoKeeper>);
static_assert(!std::is_move_constructible_v<AutoKeeper> && !std::is_move_assignable_v<AutoKeeper>);
static_assert(!std::constructible_from<AutoFailRpcPromiseKeeper<int, NonDefaultValue>,
                                       RpcPromiseKeeper<int, NonDefaultValue>>);

struct AbandonmentProbe {
    static inline thread_local std::function<void()> gOnConstruction;
    explicit AbandonmentProbe(std::string_view) {
        if (auto hook = std::exchange(gOnConstruction, {}))
            hook();
    }
};
}  // namespace

TEST(RpcPromiseTest, AbandonmentHonorsIndependentDecisionDuringReasonConstruction) {
    auto [promise, keeper] = RpcPromise<int, AbandonmentProbe>::make_pair();
    {
        AutoFailRpcPromiseKeeper<int, AbandonmentProbe> automatic(keeper);
        EXPECT_FALSE(
            automatic.chain({}));  // A rejected decision leaves the destructor responsible.
        AbandonmentProbe::gOnConstruction = [&] { EXPECT_TRUE(keeper.fulfill(31)); };
    }
    AbandonmentProbe::gOnConstruction = {};
    EXPECT_EQ(promise.result().value_or(std::nullopt), 31);
}

TEST(RpcPromiseTest, SharedAutoKeeperForwardsEveryExplicitDecision) {
    auto [promise, keeper] = RpcPromise<int>::make_pair();
    auto shared = std::make_shared<AutoKeeper>(std::move(keeper));
    std::barrier start(2);
    std::expected<void, StarException> fulfilled, failed;
    std::thread producer([alias = shared, &start, &fulfilled] {
        start.arrive_and_wait();
        fulfilled = alias->fulfill(22);
    });
    start.arrive_and_wait();
    failed = shared->fail("failed");
    producer.join();
    ASSERT_NE(fulfilled.has_value(), failed.has_value());
    EXPECT_TRUE((fulfilled ? failed : fulfilled).error().is<RpcPromiseException>());
    EXPECT_EQ(shared->cancel("late"), false);
    shared.reset();
    if (fulfilled)
        EXPECT_EQ(promise.result().value_or(std::nullopt), 22);
    else
        EXPECT_EQ(promise.error().value_or(std::nullopt), std::optional<String>{"failed"});

    // Even after cancellation multiple explicit requests succeed as discards.
    auto [cancelled, cancelledKeeper] = RpcPromise<int>::make_pair();
    shared = std::make_shared<AutoKeeper>(std::move(cancelledKeeper));
    ASSERT_EQ(shared->cancel("first"), true);
    std::thread late([alias = shared, &start] {
        start.arrive_and_wait();
        EXPECT_TRUE(alias->chain({}));
    });
    start.arrive_and_wait();
    EXPECT_TRUE(shared->fail("late failure"));
    late.join();
    shared.reset();
    EXPECT_EQ(cancelled.error().value_or(std::nullopt), std::optional<String>{"first"});
}

TEST(RpcPromiseTest, SelfAndIndirectCycleRejectionLeaveKeeperPending) {
    auto [first, firstKeeper] = RpcPromise<int>::make_pair();
    auto [second, secondKeeper] = RpcPromise<int>::make_pair();
    auto [third, thirdKeeper] = RpcPromise<int>::make_pair();
    auto self = firstKeeper.chain(first);
    ASSERT_FALSE(self);
    EXPECT_TRUE(self.error().is<RpcPromiseException>());
    ASSERT_TRUE(firstKeeper.chain(second));
    ASSERT_TRUE(secondKeeper.chain(third));
    auto indirect = thirdKeeper.chain(first);
    ASSERT_FALSE(indirect);
    EXPECT_TRUE(indirect.error().is<RpcPromiseException>());
    EXPECT_EQ(third.status(), RpcPromiseStatus::Pending);
    ASSERT_TRUE(thirdKeeper.fail("recovered"));
    EXPECT_EQ(first.error().value_or(std::nullopt), std::optional<String>{"recovered"});
}

TEST(RpcPromiseTest, ConcurrentOppositeDelegationsCommitExactlyOneEdge) {
    auto [left, leftKeeper] = RpcPromise<int>::make_pair();
    auto [right, rightKeeper] = RpcPromise<int>::make_pair();
    std::barrier start(2);
    std::expected<void, StarException> forward;
    std::thread producer([&] {
        start.arrive_and_wait();
        forward = leftKeeper.chain(right);
    });
    start.arrive_and_wait();
    auto reverse = rightKeeper.chain(left);
    producer.join();
    ASSERT_NE(forward.has_value(), reverse.has_value());
    EXPECT_TRUE((forward ? reverse : forward).error().is<RpcPromiseException>());
    ASSERT_TRUE((forward ? rightKeeper : leftKeeper).fulfill(17));
    EXPECT_EQ(left.result().value_or(std::nullopt), 17);
    EXPECT_EQ(right.result().value_or(std::nullopt), 17);
}

TEST(RpcPromiseTest, DependencyCyclesThroughScopedAndMixedTypeViewsDoNotPollOrRetain) {
    std::weak_ptr<int> witness;
    {
        auto [source, keeper] = RpcPromise<int>::make_pair();
        std::stop_source lifetime;
        auto scoped = source.with_cancellation(lifetime.get_token(), "closed");
        ASSERT_TRUE(scoped);
        auto scopedCycle = keeper.chain(*scoped);
        ASSERT_FALSE(scopedCycle);
        EXPECT_TRUE(scopedCycle.error().is<RpcPromiseException>());
        auto counter = std::make_shared<int>(0);
        witness = counter;
        auto wide = scoped->wrap([counter](int value) -> std::expected<long, StarException> {
            ++*counter;
            return value;
        });
        ASSERT_TRUE(wide);
        auto narrow = wide->wrap([](long value) -> std::expected<int, StarException> {
            return static_cast<int>(value);
        });
        ASSERT_TRUE(narrow);
        auto mixedCycle = keeper.chain(*narrow);
        ASSERT_FALSE(mixedCycle);
        EXPECT_TRUE(mixedCycle.error().is<RpcPromiseException>());
        EXPECT_EQ(*counter, 0);
        ASSERT_TRUE(keeper.fulfill(12));
        EXPECT_EQ(narrow->result().value_or(std::nullopt), 12);
        EXPECT_EQ(*counter, 1);
    }
    EXPECT_TRUE(witness.expired());
}

TEST(RpcPromiseTest, DeepDelegationObservesOnlyRequestedPayload) {
    struct Payload {
        int& copies;
        explicit Payload(int& copies) : copies(copies) {}
        Payload(Payload const& other) : copies(other.copies) {
            ++copies;
        }
        Payload(Payload&&) = default;
    };
    using Promise = RpcPromise<Payload, Payload>;
    for (auto terminal :
         {RpcPromiseStatus::Succeeded, RpcPromiseStatus::Failed, RpcPromiseStatus::Cancelled}) {
        int copies = 0;
        auto [head, tail] = Promise::make_pair();
        std::vector<Promise> nodes;
        nodes.reserve(16384);
        nodes.emplace_back(std::move(head));
        while (nodes.size() < 16384) {
            auto [next, nextKeeper] = Promise::make_pair();
            ASSERT_TRUE(tail.chain(next));
            nodes.emplace_back(std::move(next));
            tail = std::move(nextKeeper);
        }
        auto const& root = nodes.front();
        EXPECT_EQ(root.status(), RpcPromiseStatus::Pending);
        if (terminal == RpcPromiseStatus::Succeeded)
            ASSERT_TRUE(tail.fulfill(Payload(copies)));
        else if (terminal == RpcPromiseStatus::Failed)
            ASSERT_TRUE(tail.fail(Payload(copies)));
        else
            ASSERT_EQ(tail.cancel(Payload(copies)), true);
        EXPECT_EQ(root.status(), terminal);
        EXPECT_EQ(copies, 0);
        auto result = root.result();
        ASSERT_TRUE(result);
        EXPECT_EQ(result->has_value(), terminal == RpcPromiseStatus::Succeeded);
        EXPECT_EQ(copies, terminal == RpcPromiseStatus::Succeeded ? 1 : 0);
        auto error = root.error();
        ASSERT_TRUE(error);
        EXPECT_EQ(error->has_value(), terminal != RpcPromiseStatus::Succeeded);
        EXPECT_EQ(copies, 1);
        // Test traversal depth independently of recursive shared_ptr teardown.
        for (auto& node : nodes)
            node = {};
    }
}

TEST(RpcPromiseTest, DelegatedQueryPinsLazyTargetDuringLastHandleRelease) {
    RpcPromise<int> root;
    int attempts = 0;
    auto [head, keeper] = RpcPromise<int>::make_pair();
    auto capture = std::make_shared<int>(9);
    std::weak_ptr<int> witness = capture;
    auto target = RpcPromise<int>::make_fulfilled(6).wrap(
        [&root, &attempts,
         capture = std::move(capture)](int value) -> std::expected<int, StarException> {
            if (++attempts == 1)
                return std::unexpected(StarException("retry"));
            root = {};
            return value + *capture;
        });
    ASSERT_TRUE(target);
    ASSERT_TRUE(keeper.chain(std::move(*target)));
    root = std::move(head);
    keeper = {};
    EXPECT_FALSE(root.status());
    EXPECT_EQ(root.result().value_or(std::nullopt), 15);
    EXPECT_EQ(attempts, 2);
    EXPECT_TRUE(witness.expired());
}
