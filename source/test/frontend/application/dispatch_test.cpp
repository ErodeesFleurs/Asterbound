import std;
import star.chat_bubble_separation;
import star.chat_types;
import star.client_command_processor;
import star.main_interface_types;
import star.rpc_promise;
import star.test_universe;
import star.universe_client;
import star.warping;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.set;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface;
import star.assets;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.player;
import star.logging;
import star.main_thread_dispatcher;
import star.owner_scheduler;
import star.task;
import star.fixed_scheduler;
import star.voice;
import star.unicode;
import star.renderer;
import star.audio;
import star.buffer;
import star.byte_array;
import star.main_mixer;
import star.mixer;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

TEST(PendingClientCommands, DeliversPrefixBeforeDiagnosticAndDefersReentrantSubmissions) {
    PendingClientCommands pending;
    StringList replies;
    auto [waiting, keeper] = RpcPromise<Json>::make_pair();
    pending.push(std::move(waiting));
    pending.push(RpcPromise<Json>::make_fulfilled(Json("first")));
    int attempts = 0;
    auto retry = RpcPromise<Json>::make_fulfilled(Json("retried"))
                     .wrap([&](Json value) -> std::expected<Json, StarException> {
                         if (++attempts == 1) {
                             for (unsigned i = 0; i != 32; ++i)
                                 pending.push(RpcPromise<Json>::make_fulfilled(Json()));
                             pending.push(RpcPromise<Json>::make_fulfilled(Json("new")));
                             StringList nested;
                             EXPECT_TRUE(pending.poll(nested));
                             EXPECT_TRUE(nested.empty());
                             return std::unexpected(StarException("query diagnostic"));
                         }
                         pending.push(RpcPromise<Json>::make_fulfilled(Json("next tick")));
                         return value;
                     });
    ASSERT_TRUE(retry);
    pending.push(std::move(*retry));
    pending.push(RpcPromise<Json>::make_fulfilled(Json()));
    auto object = Json(JsonObject{{"z", 1}, {"a", 2}});
    auto printed = object.repr(1, true);
    ASSERT_TRUE(printed);
    pending.push(RpcPromise<Json>::make_fulfilled(std::move(object)));
    pending.push(RpcPromise<Json>::make_failed("remote failure"));
    auto [cancelled, canceller] = RpcPromise<Json>::make_pair();
    ASSERT_TRUE(canceller.cancel("stopped").value_or(false));
    pending.push(std::move(cancelled));

    auto first = pending.poll(replies);
    ASSERT_FALSE(first);
    EXPECT_NE(std::string_view(first.error().what()).find("query diagnostic"),
              std::string_view::npos);
    EXPECT_EQ(replies, (StringList{"first"}));
    replies.clear();
    ASSERT_TRUE(pending.poll(replies));
    EXPECT_EQ(replies, (StringList{"retried", *printed, "Error: remote failure",
                                   "Cancelled: stopped", "new"}));
    ASSERT_EQ(attempts, 2);
    ASSERT_TRUE(keeper.fulfill(Json("last")));
    replies.clear();
    ASSERT_TRUE(pending.poll(replies));
    ASSERT_TRUE(pending.poll(replies));
    EXPECT_EQ(replies, (StringList{"last", "next tick"}));
}

TEST(RendererShaderGuard, AcceptsWindowsAndMixedLineEndings) {
    constexpr std::string_view LF = "#version 140\nvoid main() {\n  gl_Position = vec4(0.0);\n}\n";
    constexpr std::string_view CRLF =
        "#version 140\r\nvoid main() {\r\n  gl_Position = vec4(0.0);\r\n}\r\n";
    constexpr std::string_view MIXED =
        "#version 140\r\nvoid main() {\n  gl_Position = vec4(0.0);\r\n}\n";
    EXPECT_EQ(legacy_shader_source_fingerprint(LF), legacy_shader_source_fingerprint(CRLF));
    EXPECT_EQ(legacy_shader_source_fingerprint(LF), legacy_shader_source_fingerprint(MIXED));
    // Existing LF guards retain the standard FNV-1a-64 encoding.
    EXPECT_EQ(legacy_shader_source_fingerprint("hello"), 0xa430d84680aabd0bull);
}

TEST(RendererShaderGuard, StillDetectsSourceChanges) {
    constexpr std::string_view ORIGINAL = "void main() { gl_Position = vec4(0.0); }\n";
    EXPECT_NE(legacy_shader_source_fingerprint(ORIGINAL),
              legacy_shader_source_fingerprint("void main() { gl_Position = vec4(1.0); }\r\n"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\nb"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\rb"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint("a\r"), legacy_shader_source_fingerprint("a"));
    EXPECT_NE(legacy_shader_source_fingerprint("a b"), legacy_shader_source_fingerprint("ab"));
    EXPECT_NE(legacy_shader_source_fingerprint(std::string_view("a\0b", 3)),
              legacy_shader_source_fingerprint("a"));
}

TEST(RenderOutputSettings, InclusiveLimitsAndAdjacentFloats) {
    EXPECT_TRUE(validate_render_output_settings({RenderOutputMode::Hdr10, -10, 80, 80}));
    EXPECT_TRUE(validate_render_output_settings({RenderOutputMode::Hdr10, 10, 500, 10000}));
    EXPECT_TRUE(validate_render_output_settings(
        {RenderOutputMode::Sdr, std::numeric_limits<float>::denorm_min(), 203, 203}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, std::nextafter(-10.0f, -11.0f), 203, 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, std::nextafter(10.0f, 11.0f), 203, 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(80.0f, 0.0f), 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(500.0f, 501.0f), 1000}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(203.0f, 0.0f)}));
    EXPECT_FALSE(validate_render_output_settings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(10000.0f, 10001.0f)}));
}

TEST(RenderOutputSettings, RejectsNonfiniteComponents) {
    for (auto member : {&RenderOutputSettings::exposure, &RenderOutputSettings::paperWhiteNits,
                        &RenderOutputSettings::peakNits}) {
        for (auto bits : {0x7fc00001u, 0x7f800000u, 0xff800000u}) {
            RenderOutputSettings settings;
            settings.*member = std::bit_cast<float>(bits);
            EXPECT_FALSE(validate_render_output_settings(settings));
        }
    }
}

TEST(RenderOutputSettings, ConfigurationChecksBeforeFloatNarrowing) {
    auto parse = [](double exposure, double paperWhite, double peak) {
        return render_output_settings_from_json(JsonObject{{"renderOutput", "hdr10"},
                                                           {"renderExposure", exposure},
                                                           {"hdrPaperWhite", paperWhite},
                                                           {"hdrPeakLuminance", peak}});
    };
    EXPECT_TRUE(parse(-10, 80, 80));
    EXPECT_TRUE(parse(10, 500, 10000));
    EXPECT_FALSE(parse(std::nextafter(-10.0, -11.0), 203, 1000));
    EXPECT_FALSE(parse(std::nextafter(10.0, 11.0), 203, 1000));
    EXPECT_FALSE(parse(0, std::nextafter(80.0, 0.0), 1000));
    EXPECT_FALSE(parse(0, std::nextafter(500.0, 501.0), 1000));
    EXPECT_FALSE(parse(0, 203, std::nextafter(203.0, 0.0)));
    EXPECT_FALSE(parse(0, 203, std::nextafter(10000.0, 10001.0)));
}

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

TEST(FixedScheduler, InFlightFrameWaitUsesOnlyLogicDeadline) {
    FixedScheduler scheduler(60.0, 0.0);
    auto at = [](double seconds) {
        return std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>(
            std::chrono::duration<double>(seconds));
    };
    scheduler.reset(at(0.0));
    EXPECT_DOUBLE_EQ(scheduler.sleep_time(at(0.0)).count(), 0.0);
    EXPECT_NEAR(scheduler.update_sleep_time(at(0.0)).count(), 1.0 / 60.0, 1e-12);
    EXPECT_EQ(scheduler.updates_due(at(0.02), 5), 1u);
    EXPECT_NEAR(scheduler.update_sleep_time(at(0.02)).count(), 1.0 / 30.0 - 0.02, 1e-12);
    EXPECT_EQ(scheduler.updates_due(at(0.4), 5), 1u);
    EXPECT_GT(scheduler.update_sleep_time(at(0.4)).count(), 0.0);
}

std::optional<RectF> separate_against(List<RectF> const& obstacles, RectF box) {
    BubbleSeparator<int> separator(1.0f);
    int id = 0;
    for (auto const& obstacle : obstacles)
        separator.add_bubble(obstacle.center(), obstacle, id++);
    auto prepared = separator.update_destinations(
        [](BubbleState<int>&, int&) -> std::expected<void, StarException> { return {}; });
    EXPECT_TRUE(prepared);
    separator.add_bubble(box.center(), box, -1);
    auto matches = separator.filtered([](BubbleState<int> const&, int id) { return id == -1; });
    EXPECT_EQ(matches.size(), 1u);
    std::optional<RectF> result;
    for (auto const& match : matches)
        result = match.separatedBox;
    return result;
}

TEST(ChatBubbleSeparation, ContainingProjectionsNeedBothEdgeQueries) {
    RectF box{0, 2, 10, 8};
    RectF containing{-100, 0, 100, 10};
    // A nonoverlapping neighbor hides the containing rectangle in one ordering.
    EXPECT_EQ(separate_against({containing, {-20, 20, -10, 30}}, box), (RectF{0, 10, 10, 16}));
    EXPECT_EQ(separate_against({containing, {20, 20, 30, 30}}, box), (RectF{0, 10, 10, 16}));
}

TEST(ChatBubbleSeparation, EqualSizesRespectVerticalPriorityAndTouchingEdges) {
    RectF box{0, 0, 10, 10};
    EXPECT_EQ(separate_against({{0, 5, 10, 15}}, box), box);
    EXPECT_EQ(separate_against({{0, -5, 10, 5}}, box), (RectF{0, 10, 10, 20}));
    EXPECT_EQ(separate_against({box}, box), (RectF{0, 10, 10, 20}));
    EXPECT_EQ(separate_against({{10, 0, 20, 10}, {0, 10, 10, 20}}, box), box);
}

TEST(ChatBubbleSeparation, MixedSizesChainWithoutChangingDimensions) {
    RectF box{0, 0, 10, 10};
    auto result =
        separate_against({{-5, 0, 15, 10}, {-2, 12, 13, 22}, {0, 24, 10, 44}}, RectF{0, 4, 10, 14});
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, (RectF{0, 44, 10, 54}));
    EXPECT_EQ(result->size(), box.size());
    EXPECT_EQ(separate_against({{1, -5, 9, 50}}, box), box);
}

const GameTestRegistration VOICE_SETTINGS(
    "VoiceSettings", "NamesPreserveSettingsRoundTripAndRejectBeforeMutation",
    [](GameTest& fixture) {
        // Keep capture disabled: exercise real SDL streams, Opus encoders and the
        // voice worker without opening a recording device.
        auto created = Voice::create(fixture.root(), {});
        ASSERT_TRUE(created) << created.error().what();
        auto& voice = **created;
        auto initialized = voice.init();
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto expectState = [&](String const& input, String const& channel, int channels) {
            auto saved = voice.save_json();
            auto inputName = saved.get<String>("inputMode");
            auto channelName = saved.get<String>("channelMode");
            ASSERT_TRUE(inputName);
            ASSERT_TRUE(channelName);
            EXPECT_EQ(*inputName, input);
            EXPECT_EQ(*channelName, channel);
            EXPECT_EQ(voice.encoder_channels(), channels);
        };
        expectState("PushToTalk", "Mono", 1);
        auto defaults = voice.save_json();
        ASSERT_TRUE(voice.load_json(JsonObject{}, true));
        EXPECT_EQ(voice.save_json(), defaults);
        ASSERT_TRUE(
            voice.load_json(JsonObject{{"inputMode", Json()}, {"channelMode", Json()}}, true));
        EXPECT_EQ(voice.save_json(), defaults);

        ASSERT_TRUE(
            voice.load_json(JsonObject{{"inputMode", "vOiCeAcTiViTy"}, {"channelMode", "sTeReO"}},
                            true));
        expectState("VoiceActivity", "Stereo", 2);
        auto stereo = voice.save_json();
        ASSERT_TRUE(voice.load_json(JsonObject{}, true));
        EXPECT_EQ(voice.save_json(), stereo);
        ASSERT_TRUE(
            voice.load_json(JsonObject{{"inputMode", Json()}, {"channelMode", Json()}}, true));
        EXPECT_EQ(voice.save_json(), stereo);
        ASSERT_TRUE(
            voice.load_json(JsonObject{{"inputMode", "pUsHtOtAlK"}, {"channelMode", "mOnO"}},
                            true));
        expectState("PushToTalk", "Mono", 1);
        ASSERT_TRUE(voice.load_json(stereo, true));
        expectState("VoiceActivity", "Stereo", 2);
        EXPECT_EQ(voice.save_json(), stereo);

        for (String const& field : {String("inputMode"), String("channelMode")}) {
            for (std::string_view name : {"", "unknown", "日本語", "Mono "}) {
                auto result =
                    voice.load_json(JsonObject{{"enabled", false}, {field, String(name)}}, true);
                ASSERT_FALSE(result);
                EXPECT_TRUE(result.error().is<MapException>());
                EXPECT_EQ(voice.save_json(), stereo);
                EXPECT_EQ(voice.encoder_channels(), 2);
            }
            auto embeddedNull =
                voice.load_json(JsonObject{{"enabled", false},
                                           {field, String(std::string_view("Mono\0", 5))}},
                                true);
            ASSERT_FALSE(embeddedNull);
            EXPECT_TRUE(embeddedNull.error().is<MapException>());
            EXPECT_EQ(voice.save_json(), stereo);
            for (std::string_view bytes :
                 {std::string_view("\xff", 1), std::string_view("Mono\xff", 5),
                  std::string_view("zzzz\xc3", 5), std::string_view("\xc3\xa9\xff", 3)}) {
                auto result =
                    voice.load_json(JsonObject{{"enabled", false}, {field, String(bytes)}}, true);
                ASSERT_FALSE(result);
                EXPECT_TRUE(result.error().is<UnicodeException>());
                EXPECT_EQ(voice.save_json(), stereo);
                EXPECT_EQ(voice.encoder_channels(), 2);
            }
        }
    });

const GameTestRegistration KEYBINDING_SPECIFICITY(
    "KeyBindings", "MostSpecificModifiersAndEventTypes", [](GameTest& fixture) {
        auto config = Json::parse_json(R"JSON({
    "PlayerLeft": [{"type":"key","value":"A","mods":[]}],
    "PlayerRight": [{"type":"key","value":"A","mods":["LShift"]}],
    "PlayerUp": [{"type":"key","value":"A","mods":["LCtrl"]}],
    "PlayerDown": [{"type":"key","value":"A","mods":["LShift","LCtrl"]}],
    "PlayerJump": [{"type":"key","value":"A","mods":["LShift","LCtrl"]}]
  })JSON");
        ASSERT_TRUE(config) << config.error().what();
        auto bindings = KeyBindings::create(fixture.root(), *config);
        ASSERT_TRUE(bindings) << bindings.error().what();
        EXPECT_EQ(bindings->actions(Key::A), (InterfaceActions{InterfaceAction::PlayerLeft}));
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, KeyMod::LShift}),
                  (InterfaceActions{InterfaceAction::PlayerRight}));
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, KeyMod::LCtrl}),
                  (InterfaceActions{InterfaceAction::PlayerUp}));
        auto both = KeyMod::LShift | KeyMod::LCtrl;
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, both}),
                  (InterfaceActions{InterfaceAction::PlayerDown, InterfaceAction::PlayerJump}));
        EXPECT_EQ(bindings->actions(InputEvent{KeyDownEvent{Key::A, both | KeyMod::LAlt}}),
                  (InterfaceActions{InterfaceAction::PlayerDown, InterfaceAction::PlayerJump}));
        EXPECT_TRUE(bindings->actions(InputEvent{KeyUpEvent{Key::A}}).empty());
        EXPECT_TRUE(bindings->actions(Key::B).empty());
        EXPECT_TRUE(bindings->actions_for_key(Key::B).empty());
        EXPECT_EQ(bindings->actions_for_key(Key::A),
                  (InterfaceActions{InterfaceAction::PlayerLeft, InterfaceAction::PlayerRight,
                                    InterfaceAction::PlayerUp, InterfaceAction::PlayerDown,
                                    InterfaceAction::PlayerJump}));

        auto tiedConfig = Json::parse_json(R"JSON({
    "PlayerRight": [{"type":"key","value":"A","mods":["LShift"]}],
    "PlayerUp": [{"type":"key","value":"A","mods":["LCtrl"]}]
  })JSON");
        ASSERT_TRUE(tiedConfig) << tiedConfig.error().what();
        auto tied = KeyBindings::create(fixture.root(), *tiedConfig);
        ASSERT_TRUE(tied) << tied.error().what();
        EXPECT_EQ(tied->actions(KeyChord{Key::A, both}),
                  (InterfaceActions{InterfaceAction::PlayerRight, InterfaceAction::PlayerUp}));
    });

const GameTestRegistration
    KEYBINDING_REFRESH("KeyBindings", "AtomicRefreshAndIndependentSources", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto& gui = **context;
        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto make = [](Json key) {
            return JsonObject{
                {"PlayerUp",
                 JsonArray{JsonObject{{"type", "key"}, {"value", key}, {"mods", JsonArray{}}}}}};
        };
        auto original = (*config)->get("bindings");
        ASSERT_TRUE(original);
        auto restore = make_scope_exit([&] { EXPECT_TRUE((*config)->set("bindings", *original)); });
        auto old = make(static_cast<int>(Key::W));
        ASSERT_TRUE(gui.set_game_bindings(old));
        for (Json invalid : {Json(-1), Json(65536), Json(65537), Json(65535), Json(12.9)}) {
            EXPECT_FALSE(gui.set_game_bindings(make(invalid)));
            auto saved = (*config)->get("bindings");
            ASSERT_TRUE(saved);
            EXPECT_EQ(*saved, Json(old));
            EXPECT_TRUE(gui.has_action(KeyDownEvent{Key::W, {}}, InterfaceAction::PlayerUp));
            auto tolerant = KeyBindings::create(fixture.root(), make(invalid));
            ASSERT_TRUE(tolerant);
            EXPECT_TRUE(tolerant->actions(Key::Backspace).empty());
        }
        auto updated = Json::parse_json(R"({
            "InterfaceCrafting":[{"type":"key","value":"A","mods":["LMeta"]}],
            "PlayerLeft":[{"type":"key","value":"A","mods":["LMeta","LMeta"]},
                          {"type":"key","value":"A","mods":["LMeta"]}],
            "PlayerUp":[{"type":"key","value":"W","mods":[]}]
        })");
        ASSERT_TRUE(updated);
        gui.set_shift_source(Key::LShift, true);
        gui.set_shift_source(Key::RShift, true);
        ASSERT_TRUE(gui.set_game_bindings(*updated));
        gui.set_shift_source(Key::LShift, false);
        EXPECT_TRUE(gui.shift_held());
        gui.set_shift_source(Key::RShift, false);
        EXPECT_FALSE(gui.shift_held());
        std::array held{KeyDownEvent{Key::W, {}}, KeyDownEvent{Key::A, KeyMod::LGui}};
        EXPECT_EQ(gui.actions(std::span<KeyDownEvent const>(held)).names(),
                  (JsonArray{"PlayerUp", "PlayerLeft", "InterfaceCrafting"}));
        held[1].mods &= ~physical_modifier(Key::LGui);
        EXPECT_EQ(gui.actions(std::span<KeyDownEvent const>(held)),
                  InterfaceActions{InterfaceAction::PlayerUp});
        EXPECT_EQ(physical_modifier(Key::RGui), KeyMod::RGui);
        EXPECT_TRUE(gui.actions(KeyDownEvent{static_cast<Key>(65535), {}}).empty());
    });

const GameTestRegistration KEYBINDING_SINGLE_ACTION(
    "KeyBindings", "SingleActionPriorityLockStatesAndRelease", [](GameTest& fixture) {
        auto config = Json::parse_json(R"JSON({
    "GuiClose": [{"type":"key","value":"A","mods":[]}],
    "ChatBegin": [{"type":"key","value":"A","mods":["LShift"]}],
    "ChatSendLine": [{"type":"key","value":"A","mods":["LCtrl","Caps"]}],
    "GuiShifting": [{"type":"key","value":"A","mods":["LShift","LCtrl","AltGr"]}]
  })JSON");
        ASSERT_TRUE(config) << config.error().what();
        auto bindings = KeyBindings::create(fixture.root(), *config);
        ASSERT_TRUE(bindings) << bindings.error().what();

        auto const both{KeyMod::LShift | KeyMod::LCtrl};
        InputEvent const plain{KeyDownEvent{Key::A, KeyMod::NoMod}};
        EXPECT_TRUE(bindings->has_action(plain, InterfaceAction::GuiClose));
        EXPECT_FALSE(bindings->has_action(plain, InterfaceAction::GuiShifting));
        EXPECT_FALSE(
            bindings->has_action(KeyDownEvent{Key::A, both}, InterfaceAction::ChatSendLine));

        InputEvent const tied{KeyDownEvent{Key::A, both | KeyMod::Caps | KeyMod::LAlt}};
        EXPECT_TRUE(bindings->has_action(tied, InterfaceAction::ChatBegin));
        EXPECT_TRUE(bindings->has_action(tied, InterfaceAction::ChatSendLine));
        EXPECT_FALSE(bindings->has_action(tied, InterfaceAction::GuiClose));

        InputEvent const specific{KeyDownEvent{Key::A, both | KeyMod::Caps | KeyMod::AltGr}};
        EXPECT_TRUE(bindings->has_action(specific, InterfaceAction::GuiShifting));
        EXPECT_FALSE(bindings->has_action(specific, InterfaceAction::ChatSendLine));
        EXPECT_FALSE(bindings->has_action(specific, InterfaceAction::ChatBegin));
        EXPECT_FALSE(bindings->has_action(KeyUpEvent{Key::A}, InterfaceAction::GuiClose));
        EXPECT_FALSE(bindings->has_action(KeyDownEvent{Key::B, both}, InterfaceAction::GuiClose));
        EXPECT_TRUE(bindings->has_action_for_key(Key::A, InterfaceAction::GuiShifting));
        EXPECT_FALSE(bindings->has_action_for_key(Key::A, InterfaceAction::TitleBack));
        EXPECT_FALSE(bindings->has_action_for_key(Key::B, InterfaceAction::GuiShifting));
    });

const GameTestRegistration CLIENT_COMMAND_ROUTING(
    "ClientCommandProcessor", "MacroPathAndLocalBeforeServerDispatch", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"op":"add","path":"/genericScriptContexts/commandProbe","value":"/commandProbe.lua"}])"),
            File::relative_to(overlay, "player.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      for _, name in ipairs({"/DeBuG", "/Probe", "/probe"}) do
        message.setHandler(name, function(_, isLocal, args)
          assert(isLocal)
          return "local:" .. args
        end)
      end
    end
  )LUA"),
                                     File::relative_to(overlay, "commandProbe.lua")));
        auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                 "commands.config");
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto universe = TestUniverse::create(root, {800, 600});
        ASSERT_TRUE(universe) << universe.error().what();
        auto const& client = (*universe)->client();
        auto uuid = client->main_player()->uuid();
        ASSERT_TRUE(uuid);
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        MainInterfacePaneManager panes(**context);
        ClientCommandProcessor
            commands(**context, client, {}, panes,
                     {{"DeBuG", {"shadowed builtin"}},
                      {"Probe", {"macro"}},
                      {"Cycle", {"before", "/Branch", "/swap", "/Branch", "after"}},
                      {"Branch", {"/Cycle", "/Probe", "/DeBuG", "/probe argument  with  spaces"}},
                      {"Self", {"/Self"}}});
        commands.detach_interface();  // /swap now produces a regular child command error.
        auto expanded = commands.handle_command("/Cycle");
        ASSERT_TRUE(expanded) << expanded.error().what();
        EXPECT_EQ(*expanded,
                  (StringList{"before", "Recursive client command macro: Cycle", "macro",
                              "Debug display enabled", "local:argument  with  spaces",
                              "Exception caught handling client command /swap",
                              "Recursive client command macro: Cycle", "macro",
                              "Debug display disabled", "local:argument  with  spaces", "after"}));
        auto self = commands.handle_command("/Self");
        ASSERT_TRUE(self);
        EXPECT_EQ(*self, (StringList{"Recursive client command macro: Self"}));

        auto forwarded = commands.handle_command("/serverwhoami");
        ASSERT_TRUE(forwarded);
        EXPECT_TRUE(forwarded->empty());
        StringList networkReplies;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (networkReplies.empty() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            for (auto& received : client->pull_chat_messages())
                if (received.context.mode == MessageContext::CommandResult)
                    networkReplies.push_back(std::move(received.text));
        }
        ASSERT_EQ(networkReplies.size(), 1u);
        EXPECT_TRUE(networkReplies.front().utf8().starts_with("Server: You are "));
        ASSERT_TRUE((*universe)->close());
    });

const GameTestRegistration MAIN_MIXER_VOLUME(
    "MainMixerTest", "InitiallyMutedVolumeRestoresAndTracksLiveConfiguration",
    [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        std::array<String, 3> keys{"sfxVol", "musicVol", "instrumentVol"};
        std::array<Json, 3> previousValues;
        for (std::size_t i = 0; i != keys.size(); ++i) {
            auto value = (*configuration)->get(keys[i]);
            ASSERT_TRUE(value);
            previousValues[i] = std::move(*value);
        }
        auto restore = make_scope_exit([&] {
            for (std::size_t i = 0; i != keys.size(); ++i)
                EXPECT_TRUE((*configuration)->set(keys[i], previousValues[i]));
        });
        for (auto const& key : keys)
            ASSERT_TRUE((*configuration)->set(key, Json(100)));

        std::array<unsigned char, 48> encoded{'R', 'I', 'F', 'F', 40,   0,    0,    0,   'W', 'A',
                                              'V', 'E', 'f', 'm', 't',  ' ',  16,   0,   0,   0,
                                              1,   0,   1,   0,   8,    0,    0,    0,   16,  0,
                                              0,   0,   2,   0,   16,   0,    'd',  'a', 't', 'a',
                                              4,   0,   0,   0,   0xe0, 0x2e, 0xe0, 0x2e};
        auto wavBytes = std::bit_cast<std::array<char, 48>>(encoded);
        auto audio = Audio::create(std::make_unique<Buffer>(ByteArray(std::span(wavBytes))),
                                   "main-mixer-volume.wav");
        ASSERT_TRUE(audio);
        auto instance = AudioInstance::create(*audio);
        ASSERT_TRUE(instance);
        (*instance)->set_loops(-1);
        MainMixer mainMixer(fixture.root(), 8, 1);
        ASSERT_TRUE(mainMixer.update(0, true));
        ASSERT_TRUE(mainMixer.mixer()->play(*instance));
        std::array<std::int16_t, 8> output{};
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        ASSERT_TRUE(mainMixer.update(0));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        EXPECT_EQ(output.front(), 0);
        // Perceptual conversion precedes int16 quantization under optimized float math.
        EXPECT_LE(std::abs(static_cast<int>(output.back()) - 10500), 1);
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        EXPECT_TRUE(std::ranges::all_of(output, [](std::int16_t sample) {
            return std::abs(static_cast<int>(sample) - 12000) <= 1;
        }));

        ASSERT_TRUE((*configuration)->set("sfxVol", Json(0)));
        ASSERT_TRUE(mainMixer.update(0));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
        ASSERT_TRUE((*configuration)->set("sfxVol", Json(100)));
        ASSERT_TRUE(mainMixer.update(0));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        EXPECT_TRUE(std::ranges::all_of(output, [](std::int16_t sample) {
            return std::abs(static_cast<int>(sample) - 12000) <= 1;
        }));

        ASSERT_TRUE(mainMixer.update(0, true));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        ASSERT_TRUE((*configuration)->set("sfxVol", Json(0)));
        ASSERT_TRUE(mainMixer.update(0, true));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        ASSERT_TRUE(mainMixer.update(0));
        ASSERT_TRUE(mainMixer.read(output, output.size()));
        EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
        EXPECT_FALSE((*instance)->finished());

        // Muted groups do not decode their settings; unmuting must see the live value.
        ASSERT_TRUE((*configuration)->set("musicVol", Json("invalid")));
        ASSERT_TRUE((*configuration)->set("instrumentVol", Json("invalid")));
        EXPECT_TRUE(mainMixer.update(0, true, true));
        EXPECT_FALSE(mainMixer.update(0, true, false));
        ASSERT_TRUE((*configuration)->set("musicVol", Json(100)));
        EXPECT_FALSE(mainMixer.update(0));
        ASSERT_TRUE((*configuration)->set("instrumentVol", Json(100)));
        EXPECT_TRUE(mainMixer.update(0));
    });

}  // namespace
