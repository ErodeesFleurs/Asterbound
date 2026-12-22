import std;
import star.format;
import star.main_thread_dispatcher;
import star.owner_scheduler;
import star.task;

#include "gtest/gtest.h"

using namespace Star;

TEST(MainThreadDispatcher, MainAndRenderResumeOnlyAtNativeBoundary) {
    MainThreadDispatcher dispatcher;
    auto owner = std::this_thread::get_id();
    std::vector<OwnerDomain> order;
    std::thread producer([&] {
        for (auto scheduler : {dispatcher.render_scheduler(), dispatcher.main_scheduler()}) {
            scheduler.resume().start([&, scheduler](TaskResult<void> outcome) {
                EXPECT_TRUE(outcome);
                EXPECT_EQ(owner, std::this_thread::get_id());
                order.push_back(scheduler.domain());
            });
        }
    });
    producer.join();
    EXPECT_TRUE(order.empty());
    dispatcher.drain();
    EXPECT_EQ(order, (std::vector{OwnerDomain::Main, OwnerDomain::Render}));
    auto render = dispatcher.render_scheduler();
    dispatcher.close_schedulers();
    bool stopped = false;
    render.resume().start([&](TaskResult<void> result) {
        stopped = !result && std::holds_alternative<TaskStopped>(result.error());
    });
    EXPECT_TRUE(stopped);
}

TEST(MainThreadDispatcher, ConsumerOwnsExecutionAndMoveOnlyResults) {
    MainThreadDispatcher dispatcher;
    auto mainThread = std::this_thread::get_id();
    std::vector<int> consumed;
    std::atomic<bool> done = false;
    std::atomic<unsigned> destroyed = 0;
    struct Payload {
        std::atomic<unsigned>& destroyed;
        std::array<int, 4> values{3, 5, 8, 13};
        ~Payload() {
            ++destroyed;
        }
    };
    std::thread producer([&] {
        auto payload = std::make_unique<Payload>(destroyed);
        auto result =
            dispatcher.invoke([owned = std::move(payload), &consumed, mainThread]() mutable {
                EXPECT_EQ(std::this_thread::get_id(), mainThread);
                consumed.insert(consumed.end(), owned->values.begin(), owned->values.end());
                return std::move(owned);
            });
        EXPECT_EQ(consumed, (std::vector<int>{3, 5, 8, 13}));
        EXPECT_EQ(result->values[2], 8);
        EXPECT_EQ(destroyed.load(), 0u);
        result.reset();
        EXPECT_EQ(destroyed.load(), 1u);
        auto failure = dispatcher.invoke([]() -> std::expected<void, StarException> {
            return std::unexpected(StarException("native consumer failure"));
        });
        EXPECT_FALSE(failure);
        if (!failure)
            EXPECT_NE(std::string_view(failure.error().what()).find("native consumer failure"),
                      std::string_view::npos);
        done.store(true, std::memory_order_release);
        dispatcher.wake();
    });
    while (!done.load(std::memory_order_acquire)) {
        auto observed = dispatcher.generation();
        dispatcher.drain();
        dispatcher.wait(observed, std::chrono::milliseconds(20));
    }
    producer.join();
    EXPECT_EQ(destroyed.load(), 1u);
}

#if GTEST_HAS_DEATH_TEST
TEST(MainThreadDispatcher, ProducerCanReadGenerationWhileMovingResult) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(([] {
                    // A recursive lock in the producer must fail only this child.
                    std::thread([] {
                        std::this_thread::sleep_for(std::chrono::seconds(5));
                        std::_Exit(124);
                    }).detach();

                    struct Result {
                        MainThreadDispatcher& dispatcher;
                        std::thread::id producerThread;
                        std::unique_ptr<int> payload;
                        std::optional<std::uint64_t> observed;

                        Result(MainThreadDispatcher& dispatcher, std::thread::id producerThread,
                               std::unique_ptr<int> payload)
                            : dispatcher(dispatcher),
                              producerThread(producerThread),
                              payload(std::move(payload)) {}

                        Result(Result&& other)
                            : dispatcher(other.dispatcher),
                              producerThread(other.producerThread),
                              payload(std::move(other.payload)) {
                            // Moving into result storage on the consumer must not reenter.
                            if (std::this_thread::get_id() == producerThread)
                                observed = dispatcher.generation();
                        }
                    };

                    MainThreadDispatcher dispatcher;
                    auto before = dispatcher.generation();
                    std::thread producer([&] {
                        auto producerThread = std::this_thread::get_id();
                        auto payload = std::make_unique<int>(42);
                        auto* original = payload.get();
                        auto result = dispatcher.invoke(
                            [&] { return Result(dispatcher, producerThread, std::move(payload)); });
                        EXPECT_EQ(result.observed, dispatcher.generation());
                        EXPECT_FALSE(payload);
                        EXPECT_EQ(result.payload.get(), original);
                        if (result.payload)
                            EXPECT_EQ(*result.payload, 42);
                    });
                    dispatcher.wait(before, std::chrono::seconds(5));
                    dispatcher.drain();
                    producer.join();
                    std::_Exit(testing::Test::HasFailure() ? 1 : 0);
                }()),
                testing::ExitedWithCode(0), "");
}
#endif

TEST(MainThreadDispatcher, OrderedCallsCanNestOnConsumerAndReturnReferences) {
    MainThreadDispatcher dispatcher;
    std::array<int, 128> slots{};
    std::atomic<bool> done = false;
    unsigned next = 0;
    std::thread producer([&] {
        for (unsigned index = 0; index != slots.size(); ++index) {
            int& value = dispatcher.invoke([&, index]() -> int& {
                EXPECT_EQ(next++, index);
                dispatcher.invoke([&] { slots[index] = static_cast<int>(index * 7); });
                return slots[index];
            });
            EXPECT_EQ(&value, &slots[index]);
            EXPECT_EQ(value, static_cast<int>(index * 7));
        }
        done.store(true, std::memory_order_release);
        dispatcher.wake();
    });
    while (!done.load(std::memory_order_acquire)) {
        auto observed = dispatcher.generation();
        dispatcher.drain();
        dispatcher.wait(observed, std::chrono::milliseconds(20));
    }
    producer.join();
    EXPECT_EQ(next, slots.size());
}

TEST(MainThreadDispatcher, SimultaneousProducersRetainTheirStackTasks) {
    MainThreadDispatcher dispatcher;
    constexpr unsigned PRODUCERS = 4;
    constexpr unsigned CALLS = 64;
    std::array<std::array<unsigned, CALLS>, PRODUCERS> consumed{};
    std::array<unsigned, PRODUCERS> next{};
    std::atomic<unsigned> done = 0;
    std::barrier start(static_cast<std::ptrdiff_t>(PRODUCERS + 1));
    std::array<std::thread, PRODUCERS> producers;
    for (unsigned producer = 0; producer != PRODUCERS; ++producer) {
        producers[producer] = std::thread([&, producer] {
            start.arrive_and_wait();
            for (unsigned index = 0; index != CALLS; ++index) {
                std::array<unsigned, 3> stackPayload{producer, index, producer * CALLS + index + 1};
                dispatcher.invoke([&] {
                    EXPECT_EQ(next[stackPayload[0]]++, stackPayload[1]);
                    consumed[stackPayload[0]][stackPayload[1]] = stackPayload[2];
                });
                EXPECT_EQ(consumed[producer][index], stackPayload[2]);
            }
            done.fetch_add(1, std::memory_order_release);
            dispatcher.wake();
        });
    }
    start.arrive_and_wait();
    while (done.load(std::memory_order_acquire) != PRODUCERS) {
        auto observed = dispatcher.generation();
        dispatcher.drain();
        dispatcher.wait(observed, std::chrono::milliseconds(20));
    }
    for (auto& producer : producers)
        producer.join();
    for (unsigned producer = 0; producer != PRODUCERS; ++producer)
        for (unsigned index = 0; index != CALLS; ++index)
            EXPECT_EQ(consumed[producer][index], producer * CALLS + index + 1);
}

TEST(MainThreadDispatcher, AppendsWhileExecutingAndReusesDrainedQueue) {
    MainThreadDispatcher dispatcher;
    std::vector<unsigned> consumed;
    dispatcher.drain();
    for (unsigned round = 0; round != 2; ++round) {
        std::binary_semaphore enqueueSecond(0);
        std::binary_semaphore enqueueThird(0);
        auto observed = dispatcher.generation();
        std::thread first([&] {
            dispatcher.invoke([&] {
                consumed.push_back(round * 3);
                // The sole queued task has been popped. Enqueue into the now-empty
                // queue, then append to its tail before this execution completes.
                auto queued = dispatcher.generation();
                enqueueSecond.release();
                dispatcher.wait(queued, std::chrono::hours(24));
                queued = dispatcher.generation();
                enqueueThird.release();
                dispatcher.wait(queued, std::chrono::hours(24));
            });
        });
        std::thread second([&] {
            enqueueSecond.acquire();
            dispatcher.invoke([&] { consumed.push_back(round * 3 + 1); });
        });
        std::thread third([&] {
            enqueueThird.acquire();
            dispatcher.invoke([&] { consumed.push_back(round * 3 + 2); });
        });
        dispatcher.wait(observed, std::chrono::hours(24));
        dispatcher.drain();
        first.join();
        second.join();
        third.join();
    }
    dispatcher.drain();
    EXPECT_EQ(consumed, (std::vector<unsigned>{0, 1, 2, 3, 4, 5}));
}

TEST(MainThreadDispatcher, WakeBeforeWaitRemainsObservable) {
    MainThreadDispatcher dispatcher;
    auto observed = dispatcher.generation();
    std::thread notifier([&] { dispatcher.wake(); });
    notifier.join();
    // The notify has already happened. The token predicate, rather than a
    // notification edge, makes this arbitrarily long wait return immediately.
    dispatcher.wait(observed, std::chrono::hours(24));
    EXPECT_NE(dispatcher.generation(), observed);
}
