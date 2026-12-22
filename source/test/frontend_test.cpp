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
import star.image_metadata_database;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.stack_widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.base_script_pane;
import star.lua;
import star.lua_root;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.title_screen;
import star.main_interface;
import star.assets;
import star.asset_path;
import star.player_universe_map;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.songbook;
import star.songbook_lua_bindings;
import star.root_lua_bindings;
import star.player;
import star.player_factory;
import star.player_codexes;
import star.codex;
import star.player_lua_bindings;
import star.quests;
import star.quest_manager;
import star.quest_descriptor;
import star.versioning_database;
import star.image_widget;
import star.image_stretch_widget;
import star.progress_widget;
import star.math_common;
import star.item;
import star.item_database;
import star.item_slot_widget;
import star.color;
import star.line;
import star.drawable;
import star.cinematic;
import star.interface_cursor;
import star.world_server;
import star.casting;
import star.vertical_layout;
import star.flow_layout;
import star.logging;
import star.game_timers;
import star.world_template;
import star.world_lua_bindings;
import star.celestial_parameters;
import star.celestial_coordinate;
import star.canvas_widget;
import star.camera_lua_bindings;
import star.widget_lua_bindings;
import star.world_camera;
import star.entity_rendering_types;
import star.nameplate_painter;
import star.poly;
import star.json_extra;
import star.main_thread_dispatcher;
import star.owner_scheduler;
import star.task;
import star.fixed_scheduler;
import star.voice;
import star.unicode;
import star.directives;
import star.image;
import star.image_processing;
import star.text;
import star.font;
import star.font_texture_group;
import star.string_view;
import star.anchor_types;
import star.text_painter;
import star.renderer;
import star.resource_budget;

import star.audio;
import star.buffer;
import star.byte_array;
import star.main_mixer;
import star.mixer;
import star.widget_parsing;
#if defined(__linux__)
#include <SDL3/SDL.h>
#include "StarTestDisplay.hpp"
import star.ai_database;
import star.ai_interface;
import star.container_interface;
import star.container_object;
import star.fuel_widget;
import star.crafting_interface;
import star.merchant_interface;
import star.world_client;
import star.interaction_types;
import star.teleport_dialog;
import star.world_painter;
import star.item_bag;
import star.item_drop;
import star.item_grid_widget;
import star.object;
import star.object_database;
import star.item_descriptor;
import star.player_blueprints;
import star.player_inventory;
import star.inventory_types;
import star.player_log;
import star.ai_types;
import star.application;
import star.application_controller;
import star.input;
import star.options_menu;
import star.graphics_menu;
import star.label_widget;
import star.gui_reader;
import star.scroll_area;
import star.tab_set;
import star.slider_bar;
import star.large_char_plate_widget;
import star.ordered_set;
import star.main_application;
import star.player_storage;
import star.player_types;
import star.char_selection;
import star.gui_types;
import star.player_companions;
import star.player_tech;
import star.tech_database;
import star.asset_texture_group;
import star.char_creation;
import star.humanoid;
import star.portrait_entity;
import star.portrait_widget;
import star.armors;
import star.item_tooltip;
import star.net_packets;
import star.wire_entity;
import star.wire_interface;
import star.wiring;
import star.world_geometry;
#endif
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;

#if defined(__linux__)
// Fatal platform errors are already logged. Never wait for someone to click a
// modal dialog on a private test display.
extern "C" bool SDLCALL __wrap_SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags, char const* title,
                                                        char const* message, SDL_Window*) {
    ADD_FAILURE() << title << ": " << message;
    return false;
}
#endif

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

auto create_private_overlay_root(Root::Settings settings, String const& directory,
                                 String const& overlay, String runtimeConfig) {
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = std::move(runtimeConfig);
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(settings);
}

TEST(TextReveal, CountsLiteralPrefixesAndRejectsInvalidText) {
    EXPECT_EQ(text::reveal_length(String("^^red;界\x1breset;\r\n\v ^")), 4u);
    EXPECT_EQ(text::reveal_length(String("^red;\x1breset;\r\n\v")), 0u);
    EXPECT_FALSE(text::reveal_length(String(std::string("\xc3^red;\xa9"))));
}

#if defined(__linux__)
void exercise_sail(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    String const formatted("^red;A\r\nB\x1breset;界\v.");
    auto writeMission = [&](String id, String text) -> std::expected<void, StarException> {
        Json speech = JsonObject{{"animation", "idle"}, {"text", std::move(text)}};
        Json language = JsonObject{{"buttonText", id},
                                   {"repeatButtonText", "Repeat"},
                                   {"selectSpeech", std::move(speech)}};
        Json value = JsonObject{{"missionName", id},
                                {"missionWorld", id},
                                {"icon", "/assetmissing.png"},
                                {"speciesText", JsonObject{{"default", std::move(language)}}}};
        auto encoded = value.print_json();
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        return File::write_file(*encoded, File::relative_to(overlay, id + ".aimission"));
    };
    ASSERT_TRUE(writeMission("sail-reveal", formatted));
    ASSERT_TRUE(writeMission("sail-empty", ""));
    ASSERT_TRUE(File::write_file(
        String(
            R"([{"op":"add","path":"/companionsConfig","value":{"scripts":["/sailCrew.lua"]}}])"),
        File::relative_to(overlay, "player.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      message.setHandler("sailCrewPublish", function(_, isLocal, entries)
        assert(isLocal)
        playerCompanions.setCompanions("crew", entries)
        return playerCompanions.getCompanions("crew")
      end)
      message.setHandler("sailCrewDismissal", function()
        return storage.sailDismissal or { called = false }
      end)
    end

    function dismissCompanion(category, uuid)
      local kept = jarray()
      local removed = 0
      for _, recruit in ipairs(playerCompanions.getCompanions(category)) do
        if recruit.podUuid == uuid then
          removed = removed + 1
        else
          kept[#kept + 1] = recruit
        end
      end
      assert(removed == 1)
      playerCompanions.setCompanions(category, kept)
      storage.sailDismissal = { category = category, uuid = uuid }
    end
  )LUA"),
                                 File::relative_to(overlay, "sailCrew.lua")));
    auto createdRoot =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "sail.config");
    ASSERT_TRUE(createdRoot) << createdRoot.error().what();
    auto& root = **createdRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration) << configuration.error().what();
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    auto uuid = player->uuid();
    ASSERT_TRUE(uuid) << uuid.error().what();
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
    ASSERT_TRUE(client->player_on_own_ship());
    auto& state = player->ai_state();
    state.availableMissions.clear();
    state.completedMissions.clear();
    state.availableMissions.add("sail-reveal");
    state.completedMissions.add("sail-empty");

    auto pane = AiInterface::create(**context, client);
    ASSERT_TRUE(pane) << pane.error().what();
    auto press = [&](String const& name) -> std::expected<void, StarException> {
        auto button = (*pane)->find_child<ButtonWidget>(name);
        if (!button)
            return std::unexpected(std::move(button.error()));
        auto pressed = (*button)->set_pressed(true);
        if (!pressed)
            return std::unexpected(std::move(pressed.error()));
        return (*button)->set_pressed(false);
    };
    auto missions = (*pane)->find_child<ListWidget>("missionItemList");
    auto text = (*pane)->find_child<LabelWidget>("missionText");
    auto status = (*pane)->find_child<LabelWidget>("shipStatusText");
    ASSERT_TRUE(missions && text && status);
    ASSERT_TRUE((*pane)->displayed());
    EXPECT_EQ((*status)->get_text_char_limit(), 0u);
    ASSERT_TRUE(press("showMissions"));  // No update between initial display and navigation.
    ASSERT_EQ((*missions)->list_size(), 2u);
    auto row = (*missions)->item_at(0);
    auto repeat = (*missions)->item_at(1)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(repeat);
    EXPECT_EQ((*repeat)->text(), "Repeat");
    ASSERT_TRUE((*missions)->set_selected(0));
    EXPECT_EQ((*text)->text(), formatted);
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    auto database = root.content().get<AiDatabase>();
    ASSERT_TRUE(database) << database.error().what();
    float rate = (*database)->characters_per_second();
    ASSERT_GT(rate, 0.0f);
    // Both label setters replace the measured size. A custom size surviving a
    // tick proves neither setter ran when the integer reveal count stayed put.
    Vec2I const customSize{123, 45};
    (*text)->set_size(customSize);
    ASSERT_TRUE((*pane)->update(0.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    EXPECT_EQ((*text)->size(), customSize);
    ASSERT_TRUE((*pane)->update(1.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 1u);
    EXPECT_NE((*text)->size(), customSize);
    ASSERT_TRUE((*pane)->update(4.0f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    (*text)->set_size(customSize);
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    EXPECT_EQ((*text)->size(), customSize);
    ASSERT_TRUE(press("backButton"));
    EXPECT_EQ((*missions)->item_at(0), row);  // Navigation must not rebuild unchanged rows.
    ASSERT_TRUE((*missions)->set_selected(1));
    EXPECT_TRUE((*text)->text().empty());
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    ASSERT_TRUE((*pane)->update(1.0f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);

    ASSERT_TRUE(press("backButton"));
    ASSERT_TRUE(press("backButton"));
    state.availableMissions.add("missing-sail-regression-mission");
    ASSERT_TRUE(press("showCrew"));  // An unrelated missing mission must not block the crew page.
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*missions)->item_at(0), row);
    auto crew = (*pane)->find_child<ListWidget>("crewItemList");
    auto crewStack = (*pane)->find_child<StackWidget>("crewStack");
    auto recruitName = (*pane)->find_child<LabelWidget>("recruitName");
    auto recruitText = (*pane)->find_child<LabelWidget>("recruitText");
    ASSERT_TRUE(crew && crewStack && recruitName && recruitText);
    auto emptyCrewPage = (*crewStack)->get_child_num(0);
    auto crewListPage = (*crewStack)->get_child_num(1);
    auto recruitPage = (*crewStack)->get_child_num(2);
    ASSERT_TRUE(emptyCrewPage && crewListPage && recruitPage);
    EXPECT_TRUE((*emptyCrewPage)->visibility());

    auto crewMessage = [&](String const& name, JsonArray const& args = {}) {
        return client->world_client()
            ->send_entity_message(player->entity_id(), name, args)
            .and_then([](RpcPromise<Json> const& promise) { return promise.result(); });
    };
    auto publishCrew = [&](JsonArray const& recruits) {
        Json expected(recruits);
        auto published = crewMessage("sailCrewPublish", {expected});
        if (!published)
            ADD_FAILURE() << published.error().what();
        return published && *published && **published == expected;
    };
    String const podUuid("1234567890abcdef1234567890abcdef");
    Json const first = JsonObject{{"name", "First"},
                                  {"description", "The first recruit"},
                                  {"podUuid", podUuid},
                                  {"unknownField", "preserved"}};
    Json const second =
        JsonObject{{"name", "Second"}, {"podUuid", "fedcba0987654321fedcba0987654321"}};
    ASSERT_TRUE(publishCrew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_EQ((*crew)->list_size(), 2u);
    auto firstRow = (*crew)->item_at(0);
    ASSERT_TRUE(publishCrew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->item_at(0), firstRow);

    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruitPage)->visibility());
    EXPECT_EQ((*recruitName)->text(), "First");
    EXPECT_EQ((*recruitText)->text(), "The first recruit");
    ASSERT_TRUE((*pane)->update(2.0f / rate));
    auto revealLimit = (*recruitText)->get_text_char_limit();
    ASSERT_GT(revealLimit, 0u);
    for (int publication = 0; publication < 2; ++publication) {
        ASSERT_TRUE(publishCrew({first, second}));
        ASSERT_TRUE((*pane)->update(0.0f));
        EXPECT_TRUE((*recruitPage)->visibility());
        EXPECT_EQ((*recruitText)->get_text_char_limit(), revealLimit);
    }
    ASSERT_TRUE(publishCrew({second, first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*recruitPage)->visibility());
    EXPECT_EQ((*recruitName)->text(), "First");
    ASSERT_TRUE(press("backButton"));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruitName)->text(), "First");

    Json const renamed =
        JsonObject{{"name", "Renamed"}, {"description", "The first recruit"}, {"podUuid", podUuid}};
    ASSERT_TRUE(publishCrew({second, renamed}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*recruitPage)->visibility());
    auto renamedLabel = (*crew)->item_at(1)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(renamedLabel);
    EXPECT_EQ((*renamedLabel)->text(), "Renamed");
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruitName)->text(), "Renamed");
    ASSERT_TRUE(publishCrew({second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*recruitPage)->visibility());
    EXPECT_EQ((*crew)->list_size(), 1u);

    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE(
        (*crew)->set_selected(0));  // The displayed row is stale; do not open the wrong recruit.
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_EQ((*crew)->list_size(), 1u);
    auto refreshedLabel = (*crew)->item_at(0)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(refreshedLabel);
    EXPECT_EQ((*refreshedLabel)->text(), "First");

    ASSERT_TRUE(publishCrew({second, JsonObject{{"name", false}}}));
    EXPECT_FALSE((*pane)->update(0.0f));
    EXPECT_FALSE((*pane)->update(0.0f));
    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->list_size(), 1u);
    ASSERT_TRUE(publishCrew({JsonObject{{"name", "Bad description"}, {"description", false}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_FALSE((*crew)->set_selected(0));
    EXPECT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*pane)->update(0.0f));

    ASSERT_TRUE(publishCrew({JsonObject{{"name", "First"}, {"podUuid", "not-a-uuid"}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew)->set_selected(0));
    EXPECT_TRUE((*recruitPage)->visibility());
    EXPECT_FALSE(press("dismissRecruit"));  // A malformed UUID is not needed until dismissal.
    EXPECT_TRUE((*recruitPage)->visibility());
    auto beforeDismissal = crewMessage("sailCrewDismissal");
    ASSERT_TRUE(beforeDismissal && *beforeDismissal);
    EXPECT_EQ(**beforeDismissal, (JsonObject{{"called", false}}));

    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruitPage)->visibility());
    ASSERT_TRUE(press("dismissRecruit"));
    auto dismissed = crewMessage("sailCrewDismissal");
    ASSERT_TRUE(dismissed && *dismissed);
    EXPECT_EQ(**dismissed, (JsonObject{{"category", "crew"}, {"uuid", podUuid}}));
    EXPECT_TRUE((*emptyCrewPage)->visibility());
    EXPECT_EQ((*crew)->list_size(), 0u);

    ASSERT_TRUE(press("backButton"));
    EXPECT_FALSE(press("showMissions"));  // The same mission error belongs on its own page.
    state.availableMissions.clear();
    state.completedMissions.clear();
    ASSERT_TRUE(press("showMissions"));
    EXPECT_EQ((*missions)->list_size(), 0u);
    auto empty = (*pane)->find_child<LabelWidget>("noMissionsText");
    ASSERT_TRUE(empty);
    EXPECT_EQ((*empty)->get_text_char_limit(), 0u);
    ASSERT_TRUE((*pane)->dismissed());
    ASSERT_TRUE((*universe)->close());
}

using SurfaceScenario = void(GameTest&, Application const&);

class SurfaceTestApplication final : public Application {
public:
    SurfaceTestApplication(GameTest& fixture, SurfaceScenario& scenario, bool& presented)
        : fixture_(fixture),
          scenario_(scenario),
          presented_(presented) {}
    Logger& logger() const override {
        return fixture_.root().logger();
    }
    std::expected<void, StarException> render() override {
        if (!ran_) {
            scenario_(fixture_, *this);
            ran_ = true;
        }
        return {};
    }
    std::expected<void, StarException> frame_presented() override {
        presented_ = true;
        app_controller()->quit();
        return {};
    }
private:
    GameTest& fixture_;
    std::reference_wrapper<SurfaceScenario> scenario_;
    bool& presented_;
    bool ran_ = false;
};

template <typename Create>
void run_surface_application(Create create, char const* audioDriver) {
    auto lease = std::getenv("ASTERBOUND_RENDER_TEST_DISPLAY");
    if (!lease)
        GTEST_SKIP() << "Requires scripts/ci/linux/with-test-display.py";
    ASSERT_TRUE(matches_test_display(lease)) << "Stale or invalid isolated test display: " << lease;
    // The native application owns process-wide signal registration for its
    // lifetime. Re-exec this selected case rather than starting SDL twice.
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            bool presented = false;
            EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE));
            EXPECT_TRUE(
                SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, audioDriver, SDL_HINT_OVERRIDE));
            if (std::string_view(audioDriver) == "disk") {
                EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, "/dev/null",
                                                    SDL_HINT_OVERRIDE));
                EXPECT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE,
                                                    "/dev/null/microphone", SDL_HINT_OVERRIDE));
            }
            if (!testing::Test::HasFailure()) {
                EXPECT_EQ(run_main_application(create(presented), {"frontend_tests"}), 0);
                EXPECT_TRUE(presented)
                    << "Application exited before presenting the surface scenario";
            }
            auto const& result = *testing::UnitTest::GetInstance()->current_test_info()->result();
            for (int i = 0; i < result.total_part_count(); ++i) {
                auto const& part = result.GetTestPartResult(i);
                if (part.failed())
                    std::fprintf(stderr, "%s:%d: %s\n", part.file_name(), part.line_number(),
                                 part.message());
            }
            std::_Exit(testing::Test::HasFailure() ? 1 : 0);
        },
        testing::ExitedWithCode(0), "");
}

void run_surface_scenario(GameTest& fixture, SurfaceScenario& scenario,
                          char const* audioDriver = "dummy") {
    run_surface_application(
        [&](bool& presented) {
            return std::make_unique<SurfaceTestApplication>(fixture, scenario, presented);
        },
        audioDriver);
}

class PacedInputApplication final : public Application {
public:
    PacedInputApplication(Logger& logger, bool& completed)
        : logger_(logger),
          completed_(completed) {}
    Logger& logger() const override {
        return logger_;
    }

    std::expected<void, StarException> application_init_() override {
        app_controller()->set_target_render_rate(15);
        return {};
    }

    std::expected<void, StarException> update() override {
        ++updates_;
        return {};
    }

    std::expected<void, StarException> render() override {
        EXPECT_EQ(rendered_, presented_);
        ++rendered_;
        updatesAtSeal_ = std::exchange(updates_, 0u);
        if (rendered_ == 1)
            push_key_(true);
        return {};
    }

    std::expected<void, StarException> process_input(InputEvent const& event) override {
        if (std::holds_alternative<KeyDownEvent>(event) &&
            std::get<KeyDownEvent>(event).key == Key::A) {
            EXPECT_EQ(presented_, 0u);
            ++presses_;
        } else if (std::holds_alternative<KeyUpEvent>(event) &&
                   std::get<KeyUpEvent>(event).key == Key::A) {
            EXPECT_EQ(presented_, 1u);
            ++releases_;
        }
        return {};
    }

    std::expected<void, StarException> frame_presented() override {
        EXPECT_EQ(frame_timings().updateCount, updatesAtSeal_);
        EXPECT_EQ(presses_, 1u);
        if (++presented_ == 1) {
            EXPECT_EQ(releases_, 0u);
            push_key_(false);
        } else {
            EXPECT_EQ(releases_, 1u);
            completed_ = true;
            app_controller()->quit();
        }
        return {};
    }
private:
    void push_key_(bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = SDLK_A;
        event.key.scancode = SDL_SCANCODE_A;
        event.key.down = down;
        EXPECT_TRUE(SDL_PushEvent(&event));
        // A native barrier guarantees a pump between this push and consumption
        // of the next frame, even when the producer and consumer run concurrently.
        app_controller()->set_application_title(down ? String("pressed") : String("released"));
    }

    Logger& logger_;
    bool& completed_;
    unsigned rendered_ = 0;
    unsigned presented_ = 0;
    unsigned presses_ = 0;
    unsigned releases_ = 0;
    unsigned updates_ = 0;
    unsigned updatesAtSeal_ = 0;
};

const GameTestRegistration
    PACED_INPUT("ApplicationPacing", "InputUsesDisplayedFrameAndAccountsForAllInterveningTicks",
                [](GameTest& fixture) {
                    run_surface_application(
                        [&](bool& completed) {
                            return std::make_unique<PacedInputApplication>(fixture.root().logger(),
                                                                           completed);
                        },
                        "dummy");
                });

class RestoreWindowApplication final : public Application {
public:
    RestoreWindowApplication(Logger& logger, bool& completed)
        : logger_(logger),
          completed_(completed) {}
    Logger& logger() const override {
        return logger_;
    }

    std::expected<void, StarException> frame_presented() override {
        if (!initialSize_) {
            initialSize_ = renderer()->screen_size();
            if (auto changed = app_controller()->set_fullscreen_window(*initialSize_); !changed)
                return changed;
            if (auto restored = app_controller()->set_normal_window(*initialSize_); !restored)
                return restored;
            // The owner has not processed queued resize events between requests.
            // The next draw must already use the windowed viewport.
            EXPECT_EQ(renderer()->screen_size(), *initialSize_);
        } else {
            EXPECT_EQ(renderer()->screen_size(), *initialSize_);
            completed_ = true;
            app_controller()->quit();
        }
        return {};
    }
private:
    Logger& logger_;
    bool& completed_;
    std::optional<Vec2U> initialSize_;
};

const GameTestRegistration RESTORE_VIEWPORT(
    "ApplicationPacing", "FullscreenRoundTripRestoresViewportWithoutAResize",
    [](GameTest& fixture) {
        run_surface_application(
            [&](bool& completed) {
                return std::make_unique<RestoreWindowApplication>(fixture.root().logger(),
                                                                  completed);
            },
            "dummy");
    });

class FailingBindingApplication final : public Application {
public:
    enum class Event { Controller, Renderer, Update, Shutdown, Destroy };

    FailingBindingApplication(std::vector<Event>& events, bool failController)
        : events_(events),
          failController_(failController) {}
    ~FailingBindingApplication() override {
        events_.push_back(Event::Destroy);
    }
    Logger& logger() const override {
        return logger_;
    }
private:
    std::expected<void, StarException> application_init_() override {
        events_.push_back(Event::Controller);
        EXPECT_TRUE(app_controller());
        EXPECT_FALSE(renderer());
        if (failController_)
            return std::unexpected(StarException("expected controller initialization failure"));
        return {};
    }
    std::expected<void, StarException> render_init_() override {
        events_.push_back(Event::Renderer);
        EXPECT_TRUE(app_controller());
        EXPECT_TRUE(renderer());
        boundRenderer_ = renderer().get();
        return std::unexpected(StarException("expected renderer initialization failure"));
    }
    std::expected<void, StarException> update() override {
        events_.push_back(Event::Update);
        app_controller()->quit();
        return {};
    }
    std::expected<void, StarException> shutdown() override {
        events_.push_back(Event::Shutdown);
        EXPECT_TRUE(app_controller());
        EXPECT_EQ(renderer().get(), boundRenderer_);
        return std::unexpected(StarException("secondary shutdown failure"));
    }

    mutable Logger logger_;
    std::vector<Event>& events_;
    bool failController_;
    Renderer const* boundRenderer_ = nullptr;
};

void run_binding_failure(bool failController) {
    auto lease = std::getenv("ASTERBOUND_RENDER_TEST_DISPLAY");
    if (!lease)
        GTEST_SKIP() << "Requires scripts/ci/linux/with-test-display.py";
    ASSERT_TRUE(matches_test_display(lease)) << "Stale or invalid isolated test display: " << lease;
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE));
            ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
            using Event = FailingBindingApplication::Event;
            std::vector<Event> events;
            int exitCode;
            EXPECT_NONFATAL_FAILURE(exitCode = run_main_application(
                                        std::make_unique<FailingBindingApplication>(events,
                                                                                    failController),
                                        {"frontend_tests"}),
                                    failController ? "expected controller initialization failure"
                                                   : "expected renderer initialization failure");
            EXPECT_EQ(exitCode, 1);
            std::vector<Event> expected{Event::Controller};
            if (!failController)
                expected.push_back(Event::Renderer);
            expected.push_back(Event::Shutdown);
            expected.push_back(Event::Destroy);
            EXPECT_EQ(events, expected);
            std::_Exit(testing::Test::HasFailure() ? 1 : 0);
        },
        testing::ExitedWithCode(0), "");
}

TEST(ApplicationBinding, ControllerFailureSkipsRendererAndShutsDown) {
    run_binding_failure(true);
}

TEST(ApplicationBinding, RendererFailureShutsDownWithBinding) {
    run_binding_failure(false);
}

std::expected<std::shared_ptr<GuiContext>, StarException>
make_creation_context(Root& root, Application const& application, Input& input) {
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!context)
        return std::unexpected(std::move(context.error()));
    (*context)->bind_input(input);
    if (auto initialized = (*context)->render_init(application.renderer()); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return context;
}

void exercise_world_nameplates(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(String(R"([{"op":"replace","path":"/nametag/showMasterNames",
                                             "value":true}])"),
                                 File::relative_to(overlay, "interface.config.patch")));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "nameplates.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config);
    ASSERT_TRUE((*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto tags = NameplatePainter::create(**context);
    ASSERT_TRUE(tags) << tags.error().what();
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto player = (*universe)->client()->main_player();
    player->log().set_intro_complete(true);
    auto uuid = player->uuid();
    ASSERT_TRUE(uuid);
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
    for (int i = 0; i < 300 && player->is_teleporting(); ++i)
        ASSERT_TRUE((*universe)->update());
    ASSERT_FALSE(player->is_teleporting());
    auto world = (*universe)->world_client();
    auto& renderer = *application.renderer();
    WorldCamera camera;
    camera.set_screen_size(renderer.screen_size());
    camera.set_world_geometry(world->geometry());
    camera.set_center_world_position(player->position(), true);
    auto glyphs = [&](String name, std::size_t& count) {
        ASSERT_TRUE(player->set_nametag(std::move(name)));
        ASSERT_TRUE((*tags)->update(1.f / 60, world, camera, true));
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*tags)->render(*world, camera, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        count = renderer.immediate_primitives().size();
    };
    std::size_t none{}, one{}, two{};
    glyphs("", none);
    glyphs("A", one);
    glyphs("AA", two);
    ASSERT_GT(one, none);
    EXPECT_EQ(two - one, one - none);
}

const GameTestRegistration WORLD_NAMEPLATES("NameplatePainter", "DisplaysTheLivePlayerNameInTheHud",
                                            [](GameTest& fixture) {
                                                run_surface_scenario(fixture,
                                                                     exercise_world_nameplates);
                                            });

std::expected<void, StarException> release_creation_button(CharCreationPane& pane,
                                                           String const& name) {
    auto button = pane.require_child<ButtonWidget>(name);
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (auto pressed = (*button)->set_pressed(true); !pressed)
        return std::unexpected(std::move(pressed.error()));
    return (*button)->set_pressed(false);
}

void exercise_stock_creation_preview(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    std::shared_ptr<Player> saved;
    auto pane = CharCreationPane::create(**context,
                                         [&](std::shared_ptr<Player> player)
                                             -> std::expected<void, StarException> {
                                             saved = std::move(player);
                                             return {};
                                         });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->displayed());
    ASSERT_TRUE(release_creation_button(**pane, "species.0"));
    ASSERT_TRUE(release_creation_button(**pane, "gender.0"));

    auto portrait = (*pane)->require_child<PortraitWidget>("charPreview");
    ASSERT_TRUE(portrait) << portrait.error().what();
    auto& renderer = *application.renderer();
    auto capturePortrait = [&](std::vector<TexturePtr>& textures) {
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*portrait)->render((*portrait)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        for (auto const& primitive : renderer.immediate_primitives()) {
            auto quad = std::get_if<RenderQuad>(&primitive);
            ASSERT_TRUE(quad && quad->texture);
            textures.push_back(quad->texture);
        }
        ASSERT_FALSE(textures.empty());
    };
    std::vector<TexturePtr> before;
    ASSERT_NO_FATAL_FAILURE(capturePortrait(before));
    auto changed = release_creation_button(**pane, "mainSkinColor.up");
    ASSERT_TRUE(changed) << changed.error().what();
    std::vector<TexturePtr> after;
    ASSERT_NO_FATAL_FAILURE(capturePortrait(after));
    EXPECT_NE(before, after);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "human");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration STOCK_CREATION_PREVIEW(
    "CharCreationPreview", "StockButtonsRefreshPortrait",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stock_creation_preview); });

void exercise_ordered_creation_species(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    auto layoutDirectory = File::relative_to(overlay, "interface/windowconfig");
    auto speciesDirectory = File::relative_to(overlay, "species");
    ASSERT_TRUE(File::create_directories(layoutDirectory));
    ASSERT_TRUE(File::create_directories(speciesDirectory));
    ASSERT_TRUE(File::write_file(
        String(
            R"({"speciesOrdering":["human","avian","human","Human","glitch","novakid","floran"]})"),
        File::relative_to(layoutDirectory, "charcreation.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"move","from":"/genders/0","path":"/genders/1"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(speciesDirectory, "human.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"remove","path":"/genders/0"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(speciesDirectory, "avian.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"({"male":["Aldren"],"female":["Elinora"]})"),
                                 File::relative_to(speciesDirectory, "previewnames.config")));
    auto privateRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                   "creation-preview.config");
    ASSERT_TRUE(privateRoot) << privateRoot.error().what();
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    std::shared_ptr<Player> saved;
    auto pane = CharCreationPane::create(**context,
                                         [&](std::shared_ptr<Player> player)
                                             -> std::expected<void, StarException> {
                                             saved = std::move(player);
                                             return {};
                                         });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->displayed());
    auto name = (*pane)->require_child<TextBoxWidget>("name");
    auto firstGender = (*pane)->require_child<ButtonWidget>("gender.0");
    auto secondGender = (*pane)->require_child<ButtonWidget>("gender.1");
    ASSERT_TRUE(name && firstGender && secondGender);
    auto& renderer = *application.renderer();
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto expectOverlay = [&](String const& buttonName, String const& image) {
        SCOPED_TRACE(buttonName.utf8());
        auto button = (*pane)->require_child<ButtonWidget>(buttonName);
        ASSERT_TRUE(button) << button.error().what();
        auto bounds = (*button)->screen_bound_rect();
        // Texture creation submits pending primitives. Warm both widget parts
        // before inspecting the complete draw list.
        ASSERT_TRUE((*button)->render(bounds));
        TexturePtr expectedTexture;
        if (!image.empty()) {
            auto loaded = textures->get().load_texture(image);
            ASSERT_TRUE(loaded) << loaded.error().what();
            expectedTexture = std::move(*loaded);
        }
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*button)->render(bounds);
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediate_primitives();
        ASSERT_EQ(primitives.size(), image.empty() ? 1u : 2u);
        if (!image.empty()) {
            auto quad = std::get_if<RenderQuad>(&primitives.back());
            ASSERT_TRUE(quad);
            EXPECT_EQ(quad->texture, expectedTexture);
        }
    };

    ASSERT_TRUE(release_creation_button(**pane, "species.0"));
    ASSERT_TRUE(release_creation_button(**pane, "gender.0"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expectOverlay("species.0", "/interface/title/humanfemale.png");
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    expectOverlay("species.0", "/interface/title/humanmale.png");
    expectOverlay("species.1", "/interface/title/avianfemale.png");
    expectOverlay("species.2", "");
    expectOverlay("species.3", "");

    auto singleOption = release_creation_button(**pane, "species.1");
    ASSERT_TRUE(singleOption) << singleOption.error().what();
    EXPECT_TRUE((*firstGender)->is_checked());
    EXPECT_FALSE((*secondGender)->is_checked());
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expectOverlay("species.0", "/interface/title/humanmale.png");
    ASSERT_TRUE(release_creation_button(**pane, "species.3"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    ASSERT_TRUE(release_creation_button(**pane, "species.1"));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "avian");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration ORDERED_CREATION_SPECIES(
    "CharCreationPreview", "OrderedSpeciesWrapOptions",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_ordered_creation_species); });

void exercise_head_rotation_options(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });

    auto settings = fixture.root_settings();
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile = "options.config";
    settings.logDirectory.reset();
    settings.logFile.reset();
    settings.includeUGC = false;
    settings.defaultConfiguration =
        json_merge(settings.defaultConfiguration,
                   JsonObject{{"bindings", JsonObject{}},
                              {"instrumentVol", 100},
                              {"sfxVol", 100},
                              {"musicVol", 100},
                              {"tutorialMessages", true},
                              {"allowAssetsMismatch", false},
                              // Options constructs its Graphics pane even when it is never opened.
                              {"fullscreenResolution", JsonArray{800, 600}},
                              {"fullscreen", false},
                              {"borderless", false},
                              {"speechBubbles", true}});
    auto created = Root::create(std::move(settings));
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto config = root.configuration();
    ASSERT_TRUE(config) << config.error().what();
    String const setting = "humanoidHeadRotation";
    ASSERT_TRUE((*config)->set(setting, {}));

    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto voice = Voice::create(root, application.app_controller());
    ASSERT_TRUE(voice) << voice.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto panes = PaneManager::create(**context);
    ASSERT_TRUE(panes) << panes.error().what();
    auto menu = OptionsMenu::create(**context, **panes, {});
    ASSERT_TRUE(menu) << menu.error().what();
    auto checkbox = (*menu)->require_child<ButtonWidget>("headRotationCheckbox");
    ASSERT_TRUE(checkbox) << checkbox.error().what();
    ASSERT_TRUE((*menu)->show());
    EXPECT_TRUE((*checkbox)->is_checked());

    ASSERT_TRUE((*checkbox)->set_pressed(true));
    ASSERT_TRUE((*checkbox)->set_pressed(false));
    EXPECT_FALSE((*checkbox)->is_checked());
    EXPECT_EQ((*config)->get(setting), Json(false));
    EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);

    ASSERT_TRUE(root.reload());
    auto reloaded = root.configuration();
    ASSERT_TRUE(reloaded) << reloaded.error().what();
    ASSERT_NE(*reloaded, *config);
    ASSERT_TRUE((*menu)->show());
    EXPECT_FALSE((*checkbox)->is_checked());
    EXPECT_EQ((*reloaded)->get(setting), Json(false));

    ASSERT_TRUE((*reloaded)->set_path(setting, "not a boolean"));
    EXPECT_FALSE((*menu)->show());
    ASSERT_TRUE((*reloaded)->set_path(setting, {}));
    ASSERT_TRUE((*menu)->show());
    EXPECT_TRUE((*checkbox)->is_checked());
    EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);
}

const GameTestRegistration HEAD_ROTATION_OPTIONS(
    "OptionsMenuTest", "HeadRotationTracksConfigAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_head_rotation_options); });

void exercise_surface_optics_options(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto settings = fixture.root_settings();
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile = "surface-options.config";
    settings.logDirectory.reset();
    settings.logFile.reset();
    settings.includeUGC = false;
    settings.defaultConfiguration =
        json_merge(settings.defaultConfiguration,
                   JsonObject{{"bindings", JsonObject{}},
                              {"fullscreenResolution", JsonArray{800, 600}},
                              {"windowedResolution", JsonArray{800, 600}},
                              {"fullscreen", false},
                              {"borderless", false},
                              {"maximized", false},
                              {"speechBubbles", true}});
    auto created = Root::create(std::move(settings));
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto manager = PaneManager::create(**context);
    ASSERT_TRUE(manager) << manager.error().what();
    auto menu = GraphicsMenu::create(**context, **manager, {});
    ASSERT_TRUE(menu) << menu.error().what();
    auto displayed = (*manager)->display_pane(PaneLayer::Window, *menu, {});
    ASSERT_TRUE(displayed) << displayed.error().what();
    auto material = (*menu)->require_child<ButtonWidget>("enhancedLightingCheckbox");
    auto water = (*menu)->require_child<ButtonWidget>("waterEffectsCheckbox");
    auto shadows = (*menu)->require_child<ButtonWidget>("terrainShadowsCheckbox");
    auto bounce = (*menu)->require_child<ButtonWidget>("terrainBounceCheckbox");
    auto reflection = (*menu)->require_child<ButtonWidget>("materialReflectionCheckbox");
    ASSERT_TRUE(material && water && shadows && bounce && reflection);
    auto quality = (*menu)->require_child<LabelWidget>("terrainShadowQualityLabel");
    ASSERT_TRUE(quality);
    auto const panel = (*menu)->screen_bound_rect();
    ASSERT_TRUE((*menu)->render(panel));
    // Measure the actual text and hit boxes, including their nearest output controls.
    constexpr std::array names{"hdrPeakSlider.grid",         "renderOutputStatusLabel",
                               "enhancedLightingCheckbox",   "enhancedLightingLabel",
                               "waterEffectsCheckbox",       "waterEffectsLabel",
                               "terrainShadowsCheckbox",     "terrainShadowsLabel",
                               "terrainBounceCheckbox",      "terrainBounceLabel",
                               "materialReflectionCheckbox", "materialReflectionLabel",
                               "terrainShadowQuality.down",  "terrainShadowQualityLabel",
                               "terrainShadowQuality.up"};
    std::array<RectI, names.size()> bounds;
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto child = (*menu)->require_child(String(std::string_view(names[i])));
        ASSERT_TRUE(child) << names[i];
        bounds[i] = (*child)->screen_bound_rect();
        // Slider containers have no size. The thumb can extend beyond the track.
        if (i == 0) {
            auto thumb = (*menu)->require_child("hdrPeakSlider.jog");
            ASSERT_TRUE(thumb);
            bounds[i].combine((*thumb)->screen_bound_rect());
        }
        EXPECT_FALSE(bounds[i].is_empty()) << names[i];
        EXPECT_TRUE(panel.contains(bounds[i]))
            << names[i] << " at " << (bounds[i].min() - panel.min()).x() << ","
            << (bounds[i].min() - panel.min()).y() << " size " << bounds[i].size().x() << "x"
            << bounds[i].size().y() << " in " << panel.size().x() << "x" << panel.size().y();
        for (std::size_t j = 0; j < i; ++j)
            EXPECT_FALSE(bounds[i].intersects(bounds[j], false)) << names[i] << " / " << names[j];
    }

    EXPECT_EQ(bounds[10].min().x(), bounds[6].min().x());
    EXPECT_EQ(bounds[11].min().x(), bounds[7].min().x());
    EXPECT_LT(bounds[12].max().x(), bounds[13].min().x());
    EXPECT_LT(bounds[13].max().x(), bounds[14].min().x());

    auto press = [&](std::string_view name) {
        auto button = (*menu)->require_child<ButtonWidget>(String(name));
        ASSERT_TRUE(button) << name;
        auto pixel = Vec2F((*button)->screen_bound_rect().center()) * (*context)->interface_scale();
        ASSERT_TRUE((*menu)->send_event(MouseButtonDownEvent{MouseButton::Left, pixel})) << name;
        ASSERT_TRUE((*menu)->send_event(MouseButtonUpEvent{MouseButton::Left, pixel})) << name;
    };
    auto backAndReopen = [&] {
        press("cancel");
        ASSERT_TRUE((*manager)->update(0));
        ASSERT_FALSE((*manager)->is_displayed(*menu));
        ASSERT_TRUE((*manager)->display_pane(PaneLayer::Window, *menu, {}));
        ASSERT_TRUE((*menu)->render((*menu)->screen_bound_rect()));
    };

    // An old config has no individual preferences. Off gates input, not stored choices.
    EXPECT_FALSE((*material)->is_checked());
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("terrainShadowsCheckbox");
    EXPECT_TRUE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_TRUE((*reflection)->is_checked());
    press("enhancedLightingCheckbox");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality", 1), Json(1));
    press("waterEffectsCheckbox");
    press("terrainShadowsCheckbox");
    press("terrainShadowQuality.down");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainShadowQuality.up");
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    press("terrainBounceCheckbox");
    press("materialReflectionCheckbox");
    EXPECT_TRUE((*material)->is_checked());
    EXPECT_TRUE((*water)->is_checked());
    EXPECT_FALSE((*shadows)->is_checked());
    EXPECT_FALSE((*bounce)->is_checked());
    EXPECT_FALSE((*reflection)->is_checked());
    EXPECT_EQ((*configuration)->get("enhancedLighting", false), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects", false), Json(false));
    backAndReopen();
    EXPECT_FALSE((*material)->is_checked());
    EXPECT_FALSE((*water)->is_checked());
    EXPECT_TRUE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_TRUE((*reflection)->is_checked());

    EXPECT_EQ((*quality)->text(), "SHADOW: MED");
    press("enhancedLightingCheckbox");
    press("terrainShadowQuality.up");
    press("terrainShadowsCheckbox");
    press("materialReflectionCheckbox");
    press("accept");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(2));
    EXPECT_EQ((*configuration)->get("enhancedLighting"), Json(true));
    EXPECT_EQ((*configuration)->get("terrainShadows"), Json(false));
    EXPECT_EQ((*configuration)->get("terrainBounce"), Json(true));
    EXPECT_EQ((*configuration)->get("materialReflection"), Json(false));

    // Water remains independently selectable while the master is off.
    press("enhancedLightingCheckbox");
    press("waterEffectsCheckbox");
    press("accept");
    ASSERT_TRUE(root.reload());
    configuration = root.configuration();
    ASSERT_TRUE(configuration);
    EXPECT_EQ((*configuration)->get("enhancedLighting"), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects"), Json(true));
    backAndReopen();
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(2));
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
    EXPECT_FALSE((*material)->is_checked());
    EXPECT_TRUE((*water)->is_checked());
    press("enhancedLightingCheckbox");
    EXPECT_FALSE((*shadows)->is_checked());
    EXPECT_TRUE((*bounce)->is_checked());
    EXPECT_FALSE((*reflection)->is_checked());
    press("terrainShadowsCheckbox");
    press("terrainShadowQuality.up");
    press("terrainBounceCheckbox");
    press("waterEffectsCheckbox");
    press("accept");
    EXPECT_EQ((*configuration)->get("terrainShadowQuality"), Json(0));
    EXPECT_EQ((*configuration)->get("terrainShadows"), Json(true));
    EXPECT_EQ((*configuration)->get("terrainBounce"), Json(false));
    EXPECT_EQ((*configuration)->get("materialReflection"), Json(false));
    EXPECT_EQ((*configuration)->get("waterEffects"), Json(false));
    ASSERT_TRUE((*configuration)->set("terrainShadowQuality", -1));
    backAndReopen();
    EXPECT_EQ((*quality)->text(), "SHADOW: LOW");
    ASSERT_TRUE((*configuration)->set("terrainShadowQuality", 3));
    backAndReopen();
    EXPECT_EQ((*quality)->text(), "SHADOW: HIGH");
}

const GameTestRegistration SURFACE_OPTICS_OPTIONS(
    "GraphicsMenuTest", "SurfaceOpticsApplyAndCancel",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_surface_optics_options); });

void exercise_gui_texture_reload(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto writeIcon = [&](Vec2U size) {
        Buffer png;
        return Image::filled(size, {255, 255, 255, 255}).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, "gui-reload.png"));
    };
    auto patchTimeout = [&](String patch) {
        return File::write_file(patch, File::relative_to(overlay, "rendering.config.patch"));
    };
    ASSERT_TRUE(writeIcon({4, 5}));
    ASSERT_TRUE(patchTimeout(R"({"textureTimeout":600000})"));
    auto settings = fixture.root_settings();
    settings.assetsSettings.budget.textureBytes = 4 * 5 * 4;
    settings.assetsSettings.budget.glyphBytes = 0;
    auto owned =
        create_private_overlay_root(std::move(settings), *directory, overlay, "gui-reload.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));

    auto const& draws = application.renderer()->immediate_primitives();
    String const icon = "/gui-reload.png";
    RectF const screen(10, 20, 24, 26);
    ASSERT_TRUE(gui.draw_quad(icon, screen));
    ASSERT_FALSE(draws.empty());
    ASSERT_TRUE(std::holds_alternative<RenderQuad>(draws.back()));
    auto original = std::get<RenderQuad>(draws.back()).texture;
    ASSERT_TRUE(original);
    EXPECT_EQ(original->size(), Vec2U(4, 5));
    ASSERT_TRUE(gui.cleanup());
    ASSERT_TRUE(gui.draw_quad(icon, screen));
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).texture, original);
    GuiReader reader(gui);
    auto stretch =
        reader.make_single("bar", JsonObject{{"type", "imageStretch"},
                                             {"size", JsonArray{14, 6}},
                                             {"stretchSet", JsonObject{{"inner", icon}}}});
    ASSERT_TRUE(stretch) << stretch.error().what();
    auto checkStretch = [&](TexturePtr const& expected) {
        ASSERT_TRUE(application.renderer()->flush());
        ASSERT_TRUE((*stretch)->render((*stretch)->screen_bound_rect()));
        ASSERT_EQ(draws.size(), 1u);
        auto const& quad = std::get<RenderQuad>(draws.front());
        EXPECT_EQ(quad.texture, expected);
        EXPECT_EQ(quad.c.textureCoordinate, Vec2F(expected->size()));
        EXPECT_EQ(quad.c.screenCoordinate, Vec2F(14, 6) * gui.interface_scale());
    };
    checkStretch(original);
    auto canvas = CanvasWidget::create(gui);
    ASSERT_TRUE(canvas);
    (*canvas)->set_size({32, 32});
    (*canvas)->draw_rect({0, 0, 2, 2});
    (*canvas)->draw_image(icon, {3, 4});
    (*canvas)->draw_rect({8, 8, 10, 10});
    auto checkCanvas = [&](TexturePtr const& expected) {
        ASSERT_TRUE(application.renderer()->flush());
        ASSERT_TRUE((*canvas)->render((*canvas)->screen_bound_rect()));
        ASSERT_EQ(draws.size(), 3u);
        auto const& image = std::get<RenderQuad>(draws[1]);
        EXPECT_EQ(image.texture, expected);
        EXPECT_EQ(image.c.screenCoordinate,
                  (Vec2F(3, 4) + Vec2F(expected->size())) * gui.interface_scale());
        EXPECT_EQ(std::get<RenderQuad>(draws[2]).a.screenCoordinate,
                  Vec2F(8, 8) * gui.interface_scale());
    };
    checkCanvas(original);
    checkCanvas(original);
    ImageStretchSet fill{{}, AssetPath(icon), {}};
    auto natural = ProgressWidget::create(gui, icon, {}, fill, GuiDirection::Horizontal);
    auto fixed = ProgressWidget::create(gui, {}, icon, fill, GuiDirection::Horizontal);
    ASSERT_TRUE(natural && fixed);
    EXPECT_EQ((*natural)->size(), Vec2I(4, 5));
    (*fixed)->set_size({21, 8});
    auto regular = ImageWidget::create(gui, icon);
    ASSERT_TRUE(regular);
    ASSERT_TRUE((*regular)->set_scale(2));
    (*regular)->set_size({1, 1});
    ASSERT_TRUE((*regular)->set_scale(2));
    EXPECT_EQ((*regular)->size(), Vec2I(8, 10));
    // The direct draw is outside the preceding widget's scissor.
    ASSERT_TRUE(gui.reset_interface_scissor_rect());
    ImageStretchSet repeat{{}, AssetPath(icon), {}, ImageStretchSet::ImageStretchType::Repeat};
    ASSERT_TRUE(gui.draw_image_stretch_set(repeat, screen));
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).a.textureCoordinate, Vec2F(0, 0));
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).c.textureCoordinate, Vec2F(2, 5));

    ASSERT_TRUE(writeIcon({7, 3}));
    ASSERT_TRUE(patchTimeout(R"({"textureTimeout":"bad"})"));
    {
        auto binding = root.content().pin();
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(gui.draw_quad(icon, screen));
        EXPECT_EQ(std::get<RenderQuad>(draws.back()).texture, original);
        ASSERT_TRUE(gui.cleanup());
    }
    // The first draw precedes cleanup; its texture and scaled bounds must both be fresh.
    ASSERT_TRUE(gui.draw_quad(icon, screen.min(), 2.0f));
    auto const& scaled = std::get<RenderQuad>(draws.back());
    ASSERT_TRUE(scaled.texture);
    EXPECT_EQ(scaled.texture->size(), Vec2U(7, 3));
    EXPECT_EQ(scaled.c.screenCoordinate, screen.max());
    EXPECT_EQ(original->size(), Vec2U(4, 5));
    auto first = draws.size();
    ASSERT_TRUE(gui.draw_image_stretch_set(repeat, screen));
    ASSERT_EQ(draws.size(), first + 2);
    EXPECT_EQ(std::get<RenderQuad>(draws[first]).texture,
              std::get<RenderQuad>(draws[first - 1]).texture);
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).c.textureCoordinate, Vec2F(7, 3));
    auto refreshed = std::get<RenderQuad>(draws.back()).texture;
    checkCanvas(refreshed);
    checkStretch(refreshed);
    ASSERT_TRUE((*natural)->render({5, 0, 7, 3}));
    ASSERT_TRUE((*fixed)->render({0, 0, 21, 8}));
    EXPECT_EQ((*natural)->size(), Vec2I(7, 3));
    EXPECT_EQ((*fixed)->size(), Vec2I(21, 8));
    ASSERT_TRUE((*regular)->set_scale(2));
    EXPECT_EQ((*regular)->size(), Vec2I(14, 6));
    EXPECT_FALSE(gui.cleanup());
    EXPECT_FALSE(gui.cleanup());

    ASSERT_TRUE(patchTimeout(R"({"textureTimeout":0})"));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(gui.cleanup());
    RectF const crop(1, 1, 5, 3);
    ASSERT_TRUE(gui.draw_quad(icon, crop, screen));
    auto const& cropped = std::get<RenderQuad>(draws.back());
    EXPECT_EQ(cropped.a.textureCoordinate, crop.min());
    EXPECT_EQ(cropped.c.textureCoordinate, crop.max());
    auto retained = cropped.texture;
    ASSERT_TRUE(retained);
    ASSERT_TRUE(gui.cleanup());
    ASSERT_TRUE(gui.draw_quad(icon, screen));
    EXPECT_NE(std::get<RenderQuad>(draws.back()).texture, retained);
    EXPECT_EQ(retained->size(), Vec2U(7, 3));

    // A larger replacement no longer fits, even with a long timeout and
    // the first reload notification still pending. The queued quad survives.
    ASSERT_TRUE(patchTimeout(R"({"textureTimeout":600000})"));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(gui.draw_quad(icon, screen));
    auto oversized = std::get<RenderQuad>(draws.back()).texture;
    EXPECT_EQ(root.resource_ledger()->usage().textureBytes, 7u * 3 * 4);
    ASSERT_TRUE(gui.cleanup());
    EXPECT_EQ(root.resource_ledger()->usage().textureBytes, 0u);
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).texture, oversized);
    ASSERT_TRUE(gui.draw_quad(icon, screen));
    EXPECT_NE(std::get<RenderQuad>(draws.back()).texture, oversized);
    EXPECT_EQ(oversized->size(), Vec2U(7, 3));

    auto text = gui.text_painter();
    ASSERT_TRUE(text);
    text->get().set_font_size(20);
    ASSERT_TRUE(text->get().render_line("A", TextPositioning({8, 8})));
    EXPECT_GT(root.resource_ledger()->usage().glyphBytes, 0u);
    ASSERT_TRUE(gui.cleanup());
    EXPECT_EQ(root.resource_ledger()->usage().glyphBytes, 0u);
}

const GameTestRegistration GUI_TEXTURE_RELOAD(
    "GuiContext", "HotReloadRefreshesDrawAndRetriesInvalidTimeout",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_gui_texture_reload); });

void exercise_portrait_layout(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto image = [&](String const& name, Vec2U size) {
        Buffer png;
        return Image::filled(size, {255, 255, 255, 255}).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, name));
    };
    ASSERT_TRUE(image("full.png", {13, 17}));
    ASSERT_TRUE(image("part.png", {5, 7}));
    ASSERT_TRUE(image("frame.png", {11, 9}));
    auto patch = File::relative_to(overlay, "interface.config.patch");
    ASSERT_TRUE(File::write_file(String(R"({
        "portraitNullPlayerImageFull":"/full.png", "portraitNullPlayerImagePart":"/part.png",
        "portraitIconImage":"/frame.png", "portraitIconOffset":[3,-2]
    })"),
                                 patch));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "portrait.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    auto& renderer = *application.renderer();
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    auto const& draws = renderer.immediate_primitives();
    auto draw = [&](Widget& widget) {
        return renderer.flush() && widget.render(RectI(0, 0, 120, 100));
    };
    auto check = [&](std::size_t index, Vec2U pixels, Vec2F origin, float scale) {
        ASSERT_LT(index, draws.size());
        auto quad = std::get_if<RenderQuad>(&draws[index]);
        ASSERT_TRUE(quad && quad->texture);
        EXPECT_EQ(quad->texture->size(), pixels);
        EXPECT_EQ(quad->a.screenCoordinate, origin * gui.interface_scale());
        EXPECT_EQ(quad->c.screenCoordinate,
                  (origin + Vec2F(pixels) * scale) * gui.interface_scale());
    };

    auto created = PortraitWidget::create(gui, {}, {.scale = 0.5f});
    ASSERT_TRUE(created) << created.error().what();
    auto& portrait = **created;
    portrait.set_position({40, 30});
    EXPECT_EQ(portrait.size(), Vec2I(7, 9));
    ASSERT_TRUE(draw(portrait));
    check(0, {13, 17}, {37, 26}, 0.5f);
    ASSERT_TRUE(portrait.set_mode(PortraitMode::Head));
    EXPECT_EQ(portrait.size(), Vec2I(3, 4));
    ASSERT_TRUE(draw(portrait));
    check(0, {5, 7}, {39, 29}, 0.5f);

    // The small head fits at this scale, but neither the full placeholder nor a player does.
    ASSERT_TRUE(portrait.set_scale(200000000.0f));
    auto previous = portrait.size();
    EXPECT_FALSE(portrait.set_mode(PortraitMode::Full));
    EXPECT_EQ(portrait.size(), previous);
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto player = (*factory)->create();
    ASSERT_TRUE(player);
    EXPECT_FALSE(portrait.set_entity(*player));
    EXPECT_EQ(portrait.size(), previous);
    ASSERT_TRUE(portrait.set_scale(0));
    EXPECT_EQ(portrait.size(), Vec2I());
    ASSERT_TRUE(portrait.set_scale(-1.5f));
    EXPECT_EQ(portrait.size(), Vec2I(8, 11));
    ASSERT_TRUE(portrait.set_scale(1.5f));
    volatile std::uint32_t infinityBits{0x7f800000u};
    for (float invalid :
         {std::bit_cast<float>(std::uint32_t{infinityBits}),
          std::bit_cast<float>(infinityBits | 0x400000u), std::numeric_limits<float>::max()}) {
        EXPECT_FALSE(portrait.set_scale(invalid));
        EXPECT_EQ(portrait.size(), Vec2I(8, 11));
        ASSERT_TRUE(draw(portrait));
        ASSERT_EQ(draws.size(), 1u);
        check(0, {5, 7}, {37, 25}, 1.5f);
    }

    auto icon =
        PortraitWidget::create(gui, {}, {.mode = PortraitMode::Bust, .scale = 1.5f, .icon = true});
    ASSERT_TRUE(icon) << icon.error().what();
    (*icon)->set_position({40, 30});
    EXPECT_EQ((*icon)->size(), Vec2I(17, 14));
    ASSERT_TRUE(draw(**icon));
    ASSERT_EQ(draws.size(), 2u);
    check(0, {11, 9}, {40, 30}, 1.5f);
    check(1, {5, 7}, {48, 29}, 1.5f);
    EXPECT_TRUE((*icon)->in_member({56, 43}));
    EXPECT_FALSE((*icon)->in_member({58, 43}));

    // An authored size equal to the original natural size must still survive reload.
    GuiReader reader(gui);
    auto fixed = reader.make_single("fixed", JsonObject{{"type", "portrait"},
                                                        {"portraitMode", "bust"},
                                                        {"scale", 1.5},
                                                        {"position", JsonArray{40, 30}},
                                                        {"size", JsonArray{8, 11}}});
    ASSERT_TRUE(fixed) << fixed.error().what();
    ASSERT_TRUE(image("part.png", {9, 11}));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(draw(portrait));
    EXPECT_EQ(portrait.size(), Vec2I(14, 17));
    check(0, {9, 11}, {34, 22}, 1.5f);
    ASSERT_TRUE(draw(**fixed));
    EXPECT_EQ((*fixed)->size(), Vec2I(8, 11));
    check(0, {9, 11}, {34, 22}, 1.5f);
    ASSERT_TRUE(File::write_file(String(R"({"portraitNullPlayerImagePart":false})"), patch));
    ASSERT_TRUE(root.hot_reload());
    EXPECT_FALSE(portrait.render(RectI(0, 0, 120, 100)));
    EXPECT_EQ(portrait.size(), Vec2I(14, 17));
    ASSERT_TRUE(File::write_file(String(R"({"portraitNullPlayerImagePart":"/full.png"})"), patch));
    ASSERT_TRUE(root.reload());
    ASSERT_TRUE(draw(portrait));
    EXPECT_EQ(portrait.size(), Vec2I(20, 26));
    check(0, {13, 17}, {31, 18}, 1.5f);
}

const GameTestRegistration PORTRAIT_LAYOUT(
    "PortraitWidget", "FractionalPlaceholdersIconRollbackAndReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_portrait_layout); });

void exercise_portrait_player(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    auto& renderer = *application.renderer();
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto player = (*factory)->create();
    ASSERT_TRUE(player) << player.error().what();
    auto owner = std::make_shared<Widget>(gui);
    owner->set_position({10, 15});
    auto portrait = PortraitWidget::create(gui, {}, {.scale = 0.5f});
    ASSERT_TRUE(portrait);
    (*portrait)->set_position({60, 45});
    ASSERT_TRUE(owner->add_child("face", *portrait));
    auto emptySize = (*portrait)->size();
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua);
    auto callbacks = lua_bindings::make_widget_callbacks(gui, *owner);
    ASSERT_TRUE(callbacks && lua->set_callbacks("widget", *callbacks));
    auto handle = (*engine)->create_userdata(std::shared_ptr<PortraitEntity>(*player));
    ASSERT_TRUE(handle && lua->set("actor", *handle));
    ASSERT_TRUE(lua->load("widget.setPortraitEntity('face', actor)"));

    // Compare each layer with direct GUI projection. Portraits are already pixels;
    // only the live humanoid pose needs the world-to-pixel conversion.
    auto check = [&](PortraitWidget& widget, bool live) {
        // Atlas uploads can flush earlier layers. Warm this pose before capturing the batch.
        ASSERT_TRUE(widget.render(RectI(0, 0, 140, 120)));
        ASSERT_TRUE(renderer.flush());
        ASSERT_TRUE(widget.render(RectI(0, 0, 140, 120)));
        auto const& draws = renderer.immediate_primitives();
        auto count = draws.size();
        ASSERT_GT(count, 0u);
        auto reference = live ? (*player)->humanoid()->render(false, false)
                              : (*player)->portrait(PortraitMode::Full);
        ASSERT_TRUE(reference) << reference.error().what();
        for (auto& layer : *reference) {
            layer.scale(live ? 0.5f * TILE_PIXELS : 0.5f);
            ASSERT_TRUE(gui.draw_interface_drawable(layer, {70, 60}));
        }
        ASSERT_EQ(draws.size(), 2 * count);
        auto bounds = RectF::null();
        for (std::size_t i = 0; i != count; ++i) {
            auto actual = std::get_if<RenderQuad>(&draws[i]);
            auto expected = std::get_if<RenderQuad>(&draws[count + i]);
            ASSERT_TRUE(actual && expected && actual->texture);
            EXPECT_EQ(actual->texture, expected->texture);
            for (auto corner : {&RenderQuad::a, &RenderQuad::b, &RenderQuad::c, &RenderQuad::d}) {
                auto const& a = actual->*corner;
                auto const& b = expected->*corner;
                EXPECT_EQ(a.screenCoordinate, b.screenCoordinate);
                EXPECT_EQ(a.textureCoordinate, b.textureCoordinate);
                EXPECT_EQ(a.color, b.color);
                EXPECT_EQ(a.param1, b.param1);
                bounds.combine(a.screenCoordinate);
            }
        }
        if (!live)
            EXPECT_EQ(widget.size(), Vec2I((bounds.size() / gui.interface_scale()).ceil()));
    };
    ASSERT_NO_FATAL_FAILURE(check(**portrait, false));
    auto live = PortraitWidget::create(gui, *player, {.scale = 0.5f, .renderHumanoid = true});
    ASSERT_TRUE(live) << live.error().what();
    (*live)->set_position({70, 60});
    EXPECT_EQ((*live)->size(), (*portrait)->size());
    gui.set_interface_scale(2.5f);
    ASSERT_NO_FATAL_FAILURE(check(**live, true));
    ASSERT_TRUE((*player)->set_body_directives("?multiply=ff0000"));
    ASSERT_NO_FATAL_FAILURE(check(**live, true));
    ASSERT_NO_FATAL_FAILURE(check(**portrait, false));

    ASSERT_TRUE(lua->load("widget.setPortraitEntity('face', nil)"));
    EXPECT_EQ((*portrait)->size(), emptySize);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*portrait)->render(RectI(0, 0, 140, 120)));
    auto const& draws = renderer.immediate_primitives();
    ASSERT_EQ(draws.size(), 1u);
    auto quad = std::get_if<RenderQuad>(&draws.front());
    ASSERT_TRUE(quad && quad->texture);
    EXPECT_EQ(emptySize, Vec2I((Vec2F(quad->texture->size()) * 0.5f).ceil()));
}

const GameTestRegistration PORTRAIT_PLAYER(
    "PortraitWidget", "LuaPlayerPixelsAndLiveHumanoidProjection",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_portrait_player); });

void exercise_reader_stretch_bars(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    GuiReader reader(gui);
    String const image = "/objects/outpost/techlab/techlabscientistportrait.png?crop=0;0;4;5";
    auto& renderer = *application.renderer();
    auto const& draws = renderer.immediate_primitives();
    auto repeat =
        reader.make_single("frame", JsonObject{{"type", "imageStretch"},
                                               {"direction", Json{}},
                                               {"size", JsonArray{10, 7}},
                                               {"stretchSet",
                                                JsonObject{{"inner", image}, {"type", "repeat"}}}});
    ASSERT_TRUE(repeat) << repeat.error().what();
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*repeat)->render((*repeat)->screen_bound_rect()));
    ASSERT_EQ(draws.size(), 3u);
    auto const& tail = std::get<RenderQuad>(draws.back());
    EXPECT_EQ(tail.a.screenCoordinate, Vec2F(16, 0));
    EXPECT_EQ(tail.c.screenCoordinate, Vec2F(20, 10));
    EXPECT_EQ(tail.c.textureCoordinate, Vec2F(2, 5));

    auto checkProgress = [&](JsonObject spec, Vec2F end, Vec2F emptyEnd) {
        auto widget = reader.make_single("bar", spec);
        ASSERT_TRUE(widget) << widget.error().what();
        auto progress = as<ProgressWidget>(*widget);
        ASSERT_TRUE(progress);
        auto checkFill = [&](Vec2F expected) {
            ASSERT_TRUE(renderer.flush());
            ASSERT_TRUE(progress->render(progress->screen_bound_rect()));
            ASSERT_EQ(draws.size(), 1u);
            auto const& quad = std::get<RenderQuad>(draws.front());
            EXPECT_EQ(quad.a.screenCoordinate, Vec2F(6, 8));
            EXPECT_EQ(quad.c.screenCoordinate, expected);
            EXPECT_EQ(quad.c.textureCoordinate, Vec2F(4, 5));
        };
        checkFill(end);
        progress->set_current_progress_level(0);
        checkFill(emptyEnd);
    };
    JsonObject bar{{"type", "progress"},
                   {"progressSet", JsonObject{{"inner", image}}},
                   {"position", JsonArray{3, 4}},
                   {"size", JsonArray{14, 10}},
                   {"initial", 1.5},
                   {"max", 4}};
    // 3/8 of the selected dimension is truncated in interface units before scaling.
    checkProgress(bar, {16, 28}, {6, 28});
    bar["direction"] = "VeRtIcAl";
    checkProgress(bar, {34, 14}, {34, 8});

    auto repeated = bar;
    repeated["progressSet"] = JsonObject{{"inner", image}, {"type", "repeat"}};
    auto result = reader.make_single("repeated", repeated);
    ASSERT_TRUE(result);
    auto progress = as<ProgressWidget>(*result);
    ASSERT_TRUE(progress);
    auto drawBar = [&] { return progress->render(progress->screen_bound_rect()); };
    // Materialize IEEE inputs as storage, not fast-math floating-point results.
    auto const invalid =
        std::bit_cast<std::array<float, 2>>(std::array<std::uint32_t, 2>{0x7f800000u, 0x7fc00000u});
    for (auto const& value : invalid) {
        progress->set_current_progress_level(value);
        EXPECT_FALSE(drawBar());
    }
    progress->set_current_progress_level(1000000);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(drawBar());
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).c.textureCoordinate, Vec2F(4, 5));
    progress->set_max_progress_level(0);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(drawBar());
    EXPECT_EQ(draws.size(), 2u);
    progress->set_max_progress_level(std::numeric_limits<float>::min());
    EXPECT_FALSE(drawBar());
    progress->set_max_progress_level(1);
    progress->set_current_progress_level(-1);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(drawBar());
    EXPECT_TRUE(draws.empty());

    auto const tint = Color::rgba(32, 51, 129, 143).mix(Color::PALETTE_WHITE, 0.33f);
    progress->set_color(tint);
    progress->set_current_progress_level(0.5f);
    progress->set_overlay(image);
    ASSERT_TRUE(drawBar());
    ASSERT_EQ(draws.size(), 2u);
    EXPECT_EQ(std::get<RenderQuad>(draws.front()).a.color, tint.to_rgba());
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).a.color, Vec4B::filled(255));
    progress->set_overlay({});
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(drawBar());
    EXPECT_EQ(draws.size(), 1u);

    for (auto const& field : {"begin", "inner", "end", "type"}) {
        JsonObject set{{"inner", image}};
        set[String(std::string_view(field))] = Json{};
        auto invalid = reader.make_single("frame", JsonObject{{"type", "imageStretch"},
                                                              {"stretchSet", std::move(set)}});
        ASSERT_FALSE(invalid) << field;
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    }
    for (auto const& field : {"background", "overlay"}) {
        auto invalidBar = bar;
        invalidBar[String(std::string_view(field))] = Json{};
        auto invalid = reader.make_single("bar", invalidBar);
        ASSERT_FALSE(invalid) << field;
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    }
    bar["direction"] = "diagonal";
    EXPECT_FALSE(reader.make_single("bar", bar));
    auto badType =
        reader.make_single("frame", JsonObject{{"type", "imageStretch"},
                                               {"stretchSet",
                                                JsonObject{{"inner", image}, {"type", "tile"}}}});
    ASSERT_FALSE(badType);
    EXPECT_TRUE(badType.error().is<WidgetParserException>()) << badType.error().what();
}

const GameTestRegistration GUI_READER_STRETCH_BARS(
    "GuiReader", "StretchDirectionsProgressAndInvalidFields",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_reader_stretch_bars); });

void exercise_stretch_replacement(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    auto& renderer = *application.renderer();
    auto const& draws = renderer.immediate_primitives();

    String const cap = "/interface/cooldown.png:3?crop=0;0;2;3";
    String const tile = "/interface/cooldown.png:3?crop=0;0;4;5";
    String const next = "/interface/cooldown.png:4?crop=0;0;2;3";
    auto textures = gui.asset_texture_group();
    ASSERT_TRUE(textures);
    auto capTexture = textures->get().load_texture(cap);
    auto tileTexture = textures->get().load_texture(tile);
    auto nextTexture = textures->get().load_texture(next);
    ASSERT_TRUE(capTexture && tileTexture && nextTexture);
    ASSERT_NE(*capTexture, *nextTexture);

    GuiReader reader(gui);
    auto frame =
        reader.make_single("frame", JsonObject{{"type", "imageStretch"},
                                               {"size", JsonArray{9, 7}},
                                               {"stretchSet",
                                                JsonObject{{"inner", next}, {"type", "repeat"}}}});
    ASSERT_TRUE(frame) << frame.error().what();
    auto owner = std::make_shared<Widget>(gui);
    ASSERT_TRUE(owner->add_child("frame", *frame));
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine) << engine.error().what();
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua) << lua.error().what();
    auto callbacks = lua_bindings::make_widget_callbacks(gui, *owner);
    ASSERT_TRUE(callbacks) << callbacks.error().what();
    ASSERT_TRUE(lua->set_callbacks("widget", *callbacks));
    ASSERT_TRUE(lua->set("cap", cap));
    ASSERT_TRUE(lua->set("tile", tile));
    ASSERT_TRUE(lua->set("nextFrame", next));

    auto render = [&] {
        return renderer.flush() && (*frame)->render((*frame)->screen_bound_rect());
    };
    auto check = [&](std::size_t index, TexturePtr const& texture, RectF screen, Vec2F uv) {
        auto quad = std::get_if<RenderQuad>(&draws[index]);
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->texture, texture);
        EXPECT_EQ(quad->a.screenCoordinate, screen.min() * gui.interface_scale());
        EXPECT_EQ(quad->c.screenCoordinate, screen.max() * gui.interface_scale());
        EXPECT_EQ(quad->c.textureCoordinate, uv);
    };
    auto checkCapped = [&] {
        ASSERT_TRUE(render());
        ASSERT_EQ(draws.size(), 4u);
        check(0, *capTexture, {0, 0, 2, 7}, {2, 3});
        check(1, *tileTexture, {2, 0, 6, 5}, {4, 5});
        check(2, *tileTexture, {6, 0, 7, 5}, {1, 5});
        check(3, *capTexture, {7, 0, 9, 7}, {2, 3});
    };
    for (int i = 0; i < 2; ++i) {
        auto updated = lua->load(R"LUA(
            widget.setImageStretchSet("frame", {begin=cap, inner=tile, ["end"]=cap, type="stretch"})
        )LUA");
        ASSERT_TRUE(updated) << updated.error().what();
        checkCapped();
    }
    EXPECT_FALSE(lua->load(R"LUA(
        widget.setImageStretchSet("frame", {begin=tile, inner=nextFrame, ["end"]=false})
    )LUA"));
    checkCapped();

    // Omit begin and explicitly send JSON null for end. Only the inner directives change.
    auto cleared = lua->load(R"LUA(
        local images = jobject()
        images.inner = cap
        images["end"] = nil
        widget.setImageStretchSet("frame", images)
    )LUA");
    ASSERT_TRUE(cleared) << cleared.error().what();
    ASSERT_TRUE(render());
    ASSERT_EQ(draws.size(), 5u);
    check(0, *capTexture, {0, 0, 2, 3}, {2, 3});
    check(4, *capTexture, {8, 0, 9, 3}, {1, 3});

    ASSERT_TRUE(lua->load("widget.setImageStretchSet('frame', {inner=nextFrame})"));
    ASSERT_TRUE(render());
    ASSERT_EQ(draws.size(), 5u);
    check(0, *nextTexture, {0, 0, 2, 3}, {2, 3});
    ASSERT_TRUE(lua->load("widget.setPosition('frame', {3, 4}); widget.setSize('frame', {5, 8})"));
    ASSERT_TRUE(render());
    ASSERT_EQ(draws.size(), 3u);
    check(0, *nextTexture, {3, 4, 5, 7}, {2, 3});
    check(2, *nextTexture, {7, 4, 8, 7}, {1, 3});

    // A nonempty path without a base must go through the same asset policy in any slot.
    RectF const bounds(0, 0, 32, 7);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(gui.draw_image_stretch_set({{}, AssetPath(tile), {}}, bounds));
    ASSERT_EQ(draws.size(), 1u);
    for (AssetPath const& path : {AssetPath(":frame"), AssetPath("?flipx")}) {
        SCOPED_TRACE(AssetPath::join(path).utf8());
        ASSERT_TRUE(renderer.flush());
        std::expected<void, StarException> inner;
        EXPECT_NONFATAL_FAILURE(inner = gui.draw_image_stretch_set({{}, path, {}}, bounds),
                                "Path '' must be absolute");
        TexturePtr fallback;
        if (inner) {
            ASSERT_EQ(draws.size(), 1u);
            fallback = std::get<RenderQuad>(draws.front()).texture;
            ASSERT_TRUE(fallback);
        }
        auto checkCap = [&](ImageStretchSet const& set, std::size_t index) {
            ASSERT_TRUE(renderer.flush());
            auto result = gui.draw_image_stretch_set(set, bounds);
            ASSERT_EQ(result.has_value(), inner.has_value());
            if (inner) {
                ASSERT_EQ(draws.size(), 2u);
                EXPECT_EQ(std::get<RenderQuad>(draws[index]).texture, fallback);
            } else {
                EXPECT_EQ(result.error().what(), inner.error().what());
                EXPECT_TRUE(draws.empty());
            }
        };
        checkCap({path, AssetPath(tile), {}}, 0);
        checkCap({{}, AssetPath(tile), path}, 1);
    }
}

const GameTestRegistration GUI_STRETCH_REPLACEMENT(
    "GuiReader", "LuaStretchReplacementAndMalformedCaps",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stretch_replacement); });

void exercise_gui_stretch_set(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2.5f);
    String const image = "/objects/outpost/techlab/techlabscientistportrait.png";
    ImageStretchSet set{AssetPath(image + "?crop=0;0;2;3"), AssetPath(image + "?crop=0;0;4;5"),
                        AssetPath(image + "?crop=0;0;3;2"),
                        ImageStretchSet::ImageStretchType::Repeat};
    Vec4B const tint(31, 127, 191, 211);
    auto const& draws = application.renderer()->immediate_primitives();
    auto check = [&](std::size_t index, RectF screen, RectF uv, Vec2U size) {
        ASSERT_TRUE(std::holds_alternative<RenderQuad>(draws[index]));
        auto const& quad = std::get<RenderQuad>(draws[index]);
        ASSERT_TRUE(quad.texture);
        EXPECT_EQ(quad.texture->size(), size);
        screen.scale(gui.interface_scale());
        EXPECT_EQ(quad.a.screenCoordinate, screen.min());
        EXPECT_EQ(quad.c.screenCoordinate, screen.max());
        EXPECT_EQ(quad.a.textureCoordinate, uv.min());
        EXPECT_EQ(quad.b.textureCoordinate, Vec2F(uv.x_max(), uv.y_min()));
        EXPECT_EQ(quad.c.textureCoordinate, uv.max());
        EXPECT_EQ(quad.d.textureCoordinate, Vec2F(uv.x_min(), uv.y_max()));
        EXPECT_EQ(quad.a.color, tint);
    };

    ASSERT_TRUE(application.renderer()->flush());
    ASSERT_TRUE(gui.draw_image_stretch_set(set, {3, 7, 18.5f, 16}, GuiDirection::Horizontal, tint));
    ASSERT_EQ(draws.size(), 5u);
    check(0, {3, 7, 5, 16}, {0, 0, 2, 3}, {2, 3});
    check(1, {5, 7, 9, 12}, {0, 0, 4, 5}, {4, 5});
    check(2, {9, 7, 13, 12}, {0, 0, 4, 5}, {4, 5});
    check(3, {13, 7, 15, 12}, {0, 0, 2, 5}, {4, 5});
    check(4, {15, 7, 18, 16}, {0, 0, 3, 2}, {3, 2});

    ASSERT_TRUE(gui.draw_image_stretch_set(set, {3, 7, 12, 24.5f}, GuiDirection::Vertical, tint));
    ASSERT_EQ(draws.size(), 10u);
    check(5, {3, 7, 12, 10}, {0, 0, 2, 3}, {2, 3});
    check(6, {3, 10, 7, 15}, {0, 0, 4, 5}, {4, 5});
    check(7, {3, 15, 7, 20}, {0, 0, 4, 5}, {4, 5});
    check(8, {3, 20, 7, 22}, {0, 3, 4, 5}, {4, 5});
    check(9, {3, 22, 12, 24}, {0, 0, 3, 2}, {3, 2});

    // The caps consume all available space. Only Stretch still emits the empty fill.
    RectF const shortBar(3, 7, 6, 16);
    ASSERT_TRUE(gui.draw_image_stretch_set(set, shortBar, GuiDirection::Horizontal, tint));
    ASSERT_EQ(draws.size(), 12u);
    check(11, {5, 7, 8, 16}, {0, 0, 3, 2}, {3, 2});
    set.type = ImageStretchSet::ImageStretchType::Stretch;
    ASSERT_TRUE(gui.draw_image_stretch_set(set, shortBar, GuiDirection::Horizontal, tint));
    ASSERT_EQ(draws.size(), 15u);
    check(13, {5, 7, 5, 16}, {0, 0, 4, 5}, {4, 5});
    check(14, {5, 7, 8, 16}, {0, 0, 3, 2}, {3, 2});
}

const GameTestRegistration GUI_STRETCH_SET(
    "GuiContext", "StretchAndRepeatKeepCapOrderAndDirectionalUvs",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_gui_stretch_set); });

void exercise_drawable_projection(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    Vec4B const tint(85, 255, 170, 85);
    Vec4B const start(255, 51, 255, 153);
    Vec4B const end(210, 40, 60, 100);
    Vec4B const tinted(85, 51, 170, 51);
    auto line = Drawable::make_line({{1, 2}, {9, 2}}, 4, Color::rgba(start), {3, 4});
    line.line_part().endColor = Color::rgba(end);
    ASSERT_FALSE(gui.draw_drawable(line, {8, 10}, 2.5f, tint));
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2.5f);
    auto const& draws = application.renderer()->immediate_primitives();
    auto checkLine = [&](Vec2F a, Vec2F c, Vec4B color) {
        ASSERT_FALSE(draws.empty());
        ASSERT_TRUE(std::holds_alternative<RenderQuad>(draws.back()));
        auto const& quad = std::get<RenderQuad>(draws.back());
        EXPECT_EQ(quad.a.screenCoordinate, a);
        EXPECT_EQ(quad.c.screenCoordinate, c);
        EXPECT_EQ(quad.a.color, color);
        EXPECT_EQ(quad.b.color, color);
        EXPECT_EQ(quad.c.color, end);
        EXPECT_EQ(quad.d.color, end);
    };
    ASSERT_TRUE(gui.draw_drawable(line, {8, 10}, 2.5f, tint));
    checkLine({18, 30}, {38, 20}, tinted);
    auto poly = Drawable::make_poly({{1, 1}, {5, 1}, {5, 5}}, Color::rgba(start), {3, 4});
    ASSERT_TRUE(gui.draw_interface_drawable(poly, {8, 10}, tint));
    ASSERT_TRUE(std::holds_alternative<RenderPoly>(draws.back()));
    auto const& vertices = std::get<RenderPoly>(draws.back()).vertexes;
    ASSERT_EQ(vertices.size(), 3u);
    EXPECT_EQ(vertices.front().screenCoordinate, Vec2F(30, 37.5f));
    EXPECT_EQ(vertices.back().screenCoordinate, Vec2F(40, 47.5f));
    EXPECT_EQ(vertices.back().color, tinted);

    auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
    ASSERT_TRUE(metadata);
    String const icon = "/objects/outpost/techlab/techlabscientistportrait.png";
    auto image = Drawable::make_image(**metadata, icon, 0.5f, true, {3, 4}, Color::rgba(start));
    ASSERT_TRUE(image) << image.error().what();
    ASSERT_TRUE(gui.draw_interface_drawable(*image, {8, 10}, tint));
    ASSERT_TRUE(std::holds_alternative<RenderQuad>(draws.back()));
    auto const& sprite = std::get<RenderQuad>(draws.back());
    ASSERT_TRUE(sprite.texture);
    auto halfSize = Vec2F(sprite.texture->size()) * 0.625f;
    EXPECT_EQ(sprite.a.screenCoordinate, Vec2F(27.5f, 35) - halfSize);
    EXPECT_EQ(sprite.c.screenCoordinate, Vec2F(27.5f, 35) + halfSize);
    EXPECT_EQ(sprite.a.color, tinted);

    auto canvas = CanvasWidget::create(gui);
    ASSERT_TRUE(canvas);
    (*canvas)->set_position({5, 7});
    (*canvas)->set_size({100, 100});
    (*canvas)->draw_drawable(std::move(line), {8, 10}, 2, {1, -1}, 1.5f);
    // Replay the same recorded gradient across scale changes without accumulating transforms.
    for (bool ignore : {false, true, false}) {
        (*canvas)->set_ignore_interface_scale(ignore);
        ASSERT_TRUE((*canvas)->render((*canvas)->screen_bound_rect()));
        if (ignore)
            checkLine({28, 34}, {52, 30}, start);
        else
            checkLine({70, 82}, {130, 78}, start);
    }

    auto& surface = **canvas;
    surface.clear();
    gui.set_interface_scale(2);
    String const tile = icon + "?crop=0;0;4;4";
    ASSERT_TRUE(gui.texture_size(tile));
    ASSERT_TRUE(gui.set_interface_scissor_rect(surface.screen_bound_rect()));
    surface.draw_image(tile, {11, 13}, 0.5f, tint);
    surface.draw_image_centered(tile, {11, 13}, 1.5f, start);
    surface.draw_image_rect(tile, {1, 0, 3, 4}, {11, 13, 18, 22}, end);
    surface.draw_tiled_image(tile, 1.5f, {-1.5, 3}, {11, 13, 23, 25}, tint);
    auto checkImage = [&](std::size_t index, RectF screen, RectF uv, Vec4B color) {
        auto const& quad = std::get<RenderQuad>(draws[index]);
        ASSERT_TRUE(quad.texture);
        EXPECT_EQ(quad.a.screenCoordinate, screen.min());
        EXPECT_EQ(quad.c.screenCoordinate, screen.max());
        EXPECT_EQ(quad.a.textureCoordinate, uv.min());
        EXPECT_EQ(quad.c.textureCoordinate, uv.max());
        EXPECT_EQ(quad.a.color, color);
    };
    for (bool physical : {false, true}) {
        surface.set_ignore_interface_scale(physical);
        float scale = physical ? 1.0f : 2.0f;
        auto first = draws.size();
        ASSERT_TRUE(surface.render(surface.screen_bound_rect()));
        ASSERT_EQ(draws.size(), first + 12);
        checkImage(first, RectF(16, 20, 18, 22).scaled(scale), {0, 0, 4, 4}, tint);
        checkImage(first + 1, RectF(13, 17, 19, 23).scaled(scale), {0, 0, 4, 4}, start);
        checkImage(first + 2, RectF(16, 20, 23, 29).scaled(scale), {1, 0, 3, 4}, end);
        checkImage(first + 3, RectF(16, 20, 20.5f, 23).scaled(scale), {1, 2, 4, 4}, tint);
        checkImage(first + 11, RectF(26.5f, 29, 28, 32).scaled(scale), {0, 0, 1, 2}, tint);
    }

    // Only four tiles intersect the ancestor clip. Its edges crop, not re-anchor, the texture.
    surface.clear();
    surface.set_ignore_interface_scale(false);
    RectI const clip(17, 21, 23, 27);
    ASSERT_TRUE(gui.set_interface_scissor_rect(clip));
    auto first = draws.size();
    surface.draw_tiled_image(tile, 1, {-1, 1}, {-1e9f, -1e9f, 1e9f, 1e9f}, tint);
    ASSERT_TRUE(surface.render(clip));
    ASSERT_EQ(draws.size(), first + 4);
    checkImage(first, {34, 42, 40, 48}, {1, 1, 4, 4}, tint);
    checkImage(first + 3, {40, 48, 46, 54}, {0, 0, 3, 3}, tint);

    auto rejectTiling = [&](float scale, Vec2D offset, RectF area) {
        surface.clear();
        surface.draw_tiled_image(tile, scale, offset, area, tint);
        EXPECT_FALSE(surface.render(clip));
        EXPECT_EQ(draws.size(), first + 4);
    };
    RectF const area(0, 0, 40, 40);
    // Feed the nonfinite bit patterns at runtime, not through fast-math constant folding.
    volatile std::uint32_t infinityBits{0x7f800000u};
    volatile std::uint64_t doubleInfinityBits{0x7ff0000000000000ull};
    auto const infinity = std::bit_cast<float>(std::uint32_t{infinityBits});
    auto const invalidOffset = std::bit_cast<double>(std::uint64_t{doubleInfinityBits});
    for (float scale : {0.0f, -1.0f, std::bit_cast<float>(infinityBits | 0x400000u), infinity,
                        std::numeric_limits<float>::max(), 1e-20f, 0.0001f})
        rejectTiling(scale, {}, area);
    rejectTiling(1, {0, invalidOffset}, area);
    rejectTiling(1, {}, {0, 0, infinity, 40});
    surface.clear();
    surface.draw_tiled_image(tile, 1, {}, {0, 0, 0, 10}, tint);
    surface.draw_tiled_image(tile, 1, {}, {0, 0, 5, 5}, tint);
    ASSERT_TRUE(surface.render(clip));
    EXPECT_EQ(draws.size(), first + 4);
}

void exercise_fuel_gauge(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
    auto images = File::relative_to(overlay, "interface/fuel");
    ASSERT_TRUE(File::create_directory(images));
    auto writeImage = [&](String const& name, Vec2U size, Vec4B color) {
        Buffer png;
        return Image::filled(size, color).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(images, name));
    };
    // Any reversed red underlay would show through the translucent current fill.
    ASSERT_TRUE(writeImage("fuelgauge.png", {160, 18}, {0, 0, 255, 128}));
    ASSERT_TRUE(writeImage("fuelgaugebackground.png", {180, 24}, {0, 0, 0, 255}));
    ASSERT_TRUE(writeImage("fuelgaugegreen.png", {180, 24}, {0, 255, 0, 255}));
    ASSERT_TRUE(writeImage("fuelgaugered.png", {180, 24}, {255, 0, 0, 255}));
    ASSERT_TRUE(writeImage("fuelgaugemarkings.png", {180, 24}, {0, 0, 0, 0}));
    auto patch = [&](String const& content) {
        return File::write_file(content, File::relative_to(overlay, "interface.config.patch"));
    };
    ASSERT_TRUE(patch(R"([
        {"op":"replace","path":"/font/buttonSize","value":7},
        {"op":"replace","path":"/textStyle","value":{"fontSize":12,"font":"hobo","color":"blue"}}
    ])"));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "gauge.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    auto& renderer = *application.renderer();
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto textures = gui.asset_texture_group();
    ASSERT_TRUE(textures);
    auto created = FuelWidget::create(gui);
    ASSERT_TRUE(created) << created.error().what();
    auto& widget = **created;
    widget.set_position({6, 8});
    RectI const clip(10, 10, 80, 24);
    auto check = [&](String const& caption, Color const& tint, Vec2U size, float current,
                     float preview, float scale) {
        SCOPED_TRACE(caption.utf8());
        gui.set_interface_scale(scale);
        auto background = textures->get().load_texture("/interface/fuel/fuelgaugebackground.png");
        auto green = textures->get().load_texture("/interface/fuel/fuelgaugegreen.png");
        auto marks = textures->get().load_texture("/interface/fuel/fuelgaugemarkings.png");
        ASSERT_TRUE(background && green && marks);
        TextStyle reference;
        reference.font = "hobo";
        reference.fontSize = 12;
        reference.color = tint.to_rgba();
        TextPositioning const center{(Vec2F(6, 8) + Vec2F(size) / 2) * scale,
                                     HorizontalAnchor::HMidAnchor, VerticalAnchor::VMidAnchor};
        // Warm glyphs: cold texture creation can capture previously queued primitives.
        ASSERT_TRUE(renderer.flush());
        auto active = gui.set_text_style(reference);
        ASSERT_TRUE(active);
        ASSERT_TRUE(gui.render_text(caption, center));
        auto const& draws = renderer.immediate_primitives();
        auto const glyphs = draws.size();
        ASSERT_GT(glyphs, 0u);
        ASSERT_TRUE(gui.clear_text_style());
        ASSERT_TRUE(renderer.flush());
        auto rendered = widget.render(clip);
        ASSERT_TRUE(rendered) << rendered.error().what();
        EXPECT_EQ(renderer.scissor_rect(), RectI(RectF(clip).scaled(scale)));
        EXPECT_EQ(active->get().fontSize, DEFAULT_FONT_SIZE);
        EXPECT_TRUE(active->get().font.empty());
        EXPECT_EQ(active->get().color, Vec4B::filled(255));

        auto gauge = textures->get().load_texture("/interface/fuel/fuelgauge.png");
        ASSERT_TRUE(gauge);
        EXPECT_EQ((*gauge)->size(), size);
        auto const layers = 2u + (current > 0) + (preview > current);
        ASSERT_EQ(draws.size(), layers + glyphs);
        std::size_t index{};
        auto layer = [&](TexturePtr const& texture, float left, float right) {
            auto const& quad = std::get<RenderQuad>(draws[index++]);
            EXPECT_EQ(quad.texture, texture);
            EXPECT_EQ(quad.a.screenCoordinate, Vec2F(6 + left, 8) * scale);
            EXPECT_EQ(quad.c.screenCoordinate, Vec2F(6 + right, 8 + size.y()) * scale);
            EXPECT_EQ(quad.a.textureCoordinate, Vec2F(left, 0));
            EXPECT_EQ(quad.c.textureCoordinate, Vec2F(right, size.y()));
            EXPECT_EQ(quad.a.color, Vec4B::filled(255));
        };
        layer(*background, 0, size.x());
        if (preview > current)
            layer(*green, current, preview);
        if (current > 0)
            layer(*gauge, 0, current);
        layer(*marks, 0, size.x());

        // Match every digit, including quantities beyond float and signed int precision.
        ASSERT_TRUE(gui.set_text_style(reference));
        ASSERT_TRUE(gui.render_text(caption, center));
        ASSERT_EQ(draws.size(), layers + 2 * glyphs);
        for (std::size_t i = 0; i < glyphs; ++i) {
            auto const& actual = std::get<RenderQuad>(draws[layers + i]);
            auto const& expected = std::get<RenderQuad>(draws[layers + glyphs + i]);
            EXPECT_EQ(actual.texture, expected.texture);
            EXPECT_EQ(actual.a.screenCoordinate, expected.a.screenCoordinate);
            EXPECT_EQ(actual.a.color, reference.color);
        }
        ASSERT_TRUE(gui.clear_text_style());
    };
    check("Fuel 0/0", Color::PALETTE_RED, {160, 18}, 160, 160, 1.5f);
    widget.set_fuel(0, 100, 0);
    check("Fuel 0/100", Color::PALETTE_RED, {160, 18}, 0, 0, 1.5f);
    widget.set_fuel(0, 100, 75);
    check("Fuel 75/100", Color::PALETTE_WHITE, {160, 18}, 0, 120, 1.5f);
    widget.set_fuel(25, 100, 75);
    check("Fuel 75/100", Color::PALETTE_WHITE, {160, 18}, 40, 120, 1.5f);
    ASSERT_TRUE(writeImage("fuelgauge.png", {96, 20}, {0, 0, 255, 128}));
    ASSERT_TRUE(root.hot_reload());
    check("Fuel 75/100", Color::PALETTE_WHITE, {96, 20}, 24, 72, 2);
    auto constexpr MAX = std::numeric_limits<std::uint64_t>::max();
    widget.set_fuel(MAX - 1, MAX, MAX - 1);
    check("Fuel 18446744073709551614/18446744073709551615", Color::PALETTE_WHITE, {96, 20}, 96, 96,
          2);
    widget.set_fuel(MAX, 0, 0);
    check("Fuel 0/0", Color::PALETTE_WHITE, {96, 20}, 96, 96, 2);

    auto row = std::make_shared<FlowLayout>(gui);
    row->set_size({10, 10});
    auto child = std::make_shared<Widget>(gui);
    child->set_size({4, 3});
    ASSERT_TRUE(row->add_child("icon", child));
    ASSERT_TRUE(widget.add_child("row", row));
    ASSERT_TRUE(widget.update(0));
    EXPECT_EQ(child->relative_position(), Vec2I(0, 7));

    ASSERT_TRUE(patch(R"({"font":{"buttonSize":4294967296},"textStyle":{"fontSize":12}})"));
    ASSERT_TRUE(root.hot_reload());
    EXPECT_FALSE(FuelWidget::create(gui));
    ASSERT_TRUE(patch(R"({"textStyle":{"lineSpacing":-1,"fontSize":12,"font":"hobo"}})"));
    ASSERT_TRUE(root.hot_reload());
    auto invalid = FuelWidget::create(gui);
    ASSERT_TRUE(invalid) << invalid.error().what();
    auto painter = gui.text_painter();
    ASSERT_TRUE(painter);
    EXPECT_FALSE((*invalid)->render(clip));
    EXPECT_EQ(painter->get().font_size(), DEFAULT_FONT_SIZE);
    EXPECT_EQ(renderer.scissor_rect(), RectI(RectF(clip).scaled(2)));
}

const GameTestRegistration FUEL_GAUGE("FuelWidget", "LayersClippingReloadAndTextState",
                                      [](GameTest& fixture) {
                                          run_surface_scenario(fixture, exercise_fuel_gauge);
                                      });

void exercise_canvas_geometry(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context);
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2.5f);
    auto created = CanvasWidget::create(gui);
    ASSERT_TRUE(created);
    auto& canvas = **created;
    canvas.set_position({6, 8});
    canvas.set_size({80, 40});
    auto const color = Vec4B(155, 10, 85, 220);
    canvas.draw_poly({{2, 4}, {10, 4}, {10, 12}}, color, 2);
    canvas.draw_triangles({{Vec2F(2, 4), Vec2F(10, 4), Vec2F(10, 12)}}, color);
    canvas.draw_line({2, 4}, {10, 4}, color, 2);
    auto const& draws = application.renderer()->immediate_primitives();
    for (bool physical : {false, true, false}) {
        canvas.set_ignore_interface_scale(physical);
        auto const scale = physical ? 1.0f : 2.5f;
        auto const first = draws.size();
        ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
        ASSERT_EQ(draws.size(), first + 5);
        auto const& edge = std::get<RenderQuad>(draws[first]);
        EXPECT_EQ(edge.a.screenCoordinate, Vec2F(8, 13) * scale);
        EXPECT_EQ(edge.c.screenCoordinate, Vec2F(16, 11) * scale);
        auto const& triangle = std::get<RenderTriangle>(draws[first + 3]);
        EXPECT_EQ(triangle.a.screenCoordinate, Vec2F(8, 12) * scale);
        EXPECT_EQ(triangle.b.screenCoordinate, Vec2F(16, 12) * scale);
        EXPECT_EQ(triangle.c.screenCoordinate, Vec2F(16, 20) * scale);
        EXPECT_EQ(triangle.c.color, color);
        auto const& line = std::get<RenderQuad>(draws.back());
        EXPECT_EQ(line.a.screenCoordinate, Vec2F(8 * scale, 12 * scale + 1));
    }
    // An append extends the retained geometry without changing the original line/triangle order.
    ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
    canvas.draw_rect({1, 2, 3, 4}, color);
    for (int pass = 0; pass < 3; ++pass) {
        auto const first = draws.size();
        ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
        ASSERT_EQ(draws.size(), first + 6);
        EXPECT_EQ(std::get<RenderTriangle>(draws[first + 3]).a.screenCoordinate, Vec2F(20, 30));
        EXPECT_EQ(std::get<RenderQuad>(draws.back()).a.screenCoordinate, Vec2F(17.5f, 25));
    }
    canvas.set_position({8, 10});
    ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).a.screenCoordinate, Vec2F(22.5f, 30));
    canvas.clear();
    canvas.draw_rect({2, 2, 3, 4}, color);
    auto const first = draws.size();
    ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
    ASSERT_EQ(draws.size(), first + 1);
    EXPECT_EQ(std::get<RenderQuad>(draws.back()).a.screenCoordinate, Vec2F(25, 30));
    canvas.clear();
    auto const prior = application.renderer()->scissor_rect();
    canvas.push_clip_rect({0, 0, 20, 20});
    canvas.push_clip_rect({10, 10, 30, 30});
    ASSERT_TRUE(canvas.pop_clip_rect());
    ASSERT_TRUE(canvas.render(canvas.screen_bound_rect()));
    EXPECT_EQ(application.renderer()->scissor_rect(), prior);
    canvas.clear();
    EXPECT_FALSE(canvas.pop_clip_rect());
    canvas.push_clip_rect({1, 2, 5, 8});
    canvas.draw_tiled_image("/objects/outpost/techlab/techlabscientistportrait.png", 0, {},
                            {0, 0, 30, 30});
    EXPECT_FALSE(canvas.render(canvas.screen_bound_rect()));
    EXPECT_EQ(application.renderer()->scissor_rect(), prior);
}

const GameTestRegistration
    CANVAS_GEOMETRY("GuiContext", "CanvasGeometryAndClipRecovery", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_canvas_geometry);
    });

const GameTestRegistration GUI_DRAWABLE_PROJECTION(
    "GuiContext", "DrawableTintAndCanvasStrokeWidth",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_drawable_projection); });

void exercise_fractional_wrap_width(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    ASSERT_TRUE(gui.set_font("hobo"));
    // Keep the pixel font size fixed so only the conversion of wrapWidth changes.
    ASSERT_TRUE(gui.set_font_size(16, 1.0f));
    String const firstLine = "Here to make your day so";
    String const text = "Here to make your day so much";
    auto firstLineWidth = gui.string_width(firstLine);
    ASSERT_TRUE(firstLineWidth) << firstLineWidth.error().what();
    ASSERT_GT(*firstLineWidth, 0);

    TextPositioning position({12, 48});
    for (float scale : {1.25f, 1.5f, 2.0f}) {
        SCOPED_TRACE(scale);
        gui.set_interface_scale(scale);
        ASSERT_EQ(gui.interface_scale(), scale);
        for (float invalid : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::quiet_NaN()}) {
            gui.set_interface_scale(invalid);
            EXPECT_EQ(gui.interface_scale(), scale);
            EXPECT_FALSE(gui.mouse_position(MouseMoveEvent{{}, {10, 20}}, invalid));
        }
        // Use the smallest logical width that can hold the entire first line.
        auto wrapped = position;
        wrapped.wrapWidth = static_cast<unsigned>(std::ceil(*firstLineWidth / scale));
        auto lines = gui.wrap_interface_text(text, wrapped.wrapWidth);
        ASSERT_TRUE(lines) << lines.error().what();
        EXPECT_EQ(*lines, (StringList{firstLine, "much"}));

        auto measured = gui.determine_interface_text_size(text, wrapped);
        ASSERT_TRUE(measured) << measured.error().what();
        auto explicitLines = gui.determine_interface_text_size(lines->join("\n"), position);
        ASSERT_TRUE(explicitLines) << explicitLines.error().what();
        EXPECT_EQ(*measured, *explicitLines);
    }
}

const GameTestRegistration INTERFACE_TEXT_WRAP(
    "GuiContext", "FractionalWrapWidthMatchesExplicitLines",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_fractional_wrap_width); });

void exercise_unavailable_audio(GameTest& fixture, Application const& application) {
    ASSERT_FALSE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.app_controller();
    controller->enable_audio();
    controller->disable_audio();
    auto created = Voice::create(fixture.root(), controller);
    ASSERT_TRUE(created) << created.error().what();
    auto& voice = **created;
    ASSERT_TRUE(voice.available_devices().empty());
    Json settings =
        JsonObject{{"enabled", true}, {"inputEnabled", true}, {"deviceName", "absent microphone"}};
    ASSERT_TRUE(voice.load_json(settings, true));
    ASSERT_TRUE(voice.init());
    ASSERT_TRUE(voice.update(0));
    auto saved = voice.save_json();
    EXPECT_TRUE(saved.get<bool>("enabled").value_or(false));
    EXPECT_TRUE(saved.get<bool>("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get<String>("deviceName").value_or(String()), "absent microphone");
    EXPECT_FALSE(controller->close_audio_input_device());
}

const GameTestRegistration UNAVAILABLE_AUDIO(
    "OptionalDevices", "NoAudioDriverKeepsClientAndVoiceSettings", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_unavailable_audio, "asterbound-nonexistent-driver");
    });

void exercise_unavailable_microphone(GameTest& fixture, Application const& application) {
    ASSERT_TRUE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.app_controller();
    auto created = Voice::create(fixture.root(), controller);
    ASSERT_TRUE(created) << created.error().what();
    auto& voice = **created;
    auto devices = voice.available_devices();
    ASSERT_FALSE(devices.empty());
    Json prefs = JsonObject{{"inputEnabled", true}, {"deviceName", devices.front()}};
    ASSERT_TRUE(voice.load_json(prefs, true));
    ASSERT_TRUE(voice.init());
    EXPECT_FALSE(controller->close_audio_input_device());
    auto saved = voice.save_json();
    EXPECT_TRUE(saved.get<bool>("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get<String>("deviceName").value_or(String()), devices.front());

    ASSERT_TRUE(
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE, "/dev/zero", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(voice.load_json(saved, true));
    ASSERT_TRUE(voice.update(0));
    EXPECT_FALSE(controller->close_audio_input_device());
    ASSERT_TRUE(voice.set_device_name(std::nullopt));
    EXPECT_TRUE(controller->close_audio_input_device());
}

const GameTestRegistration UNAVAILABLE_MICROPHONE(
    "OptionalDevices", "MissingMicrophoneRetriesOnlyOnPreferenceChange", [](GameTest& fixture) {
        for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i) {
            if (std::string_view(SDL_GetAudioDriver(i)) == "disk") {
                run_surface_scenario(fixture, exercise_unavailable_microphone, "disk");
                return;
            }
        }
        GTEST_SKIP() << "SDL disk audio driver is not compiled in";
    });

void exercise_optional_ui_content(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(
        File::write_file(String(
                             R"({"buttonClickSound":["bad/path"],"buttonReleaseSound":["bad/path"],
      "buttonHoverSound":["bad/path"],"buttonHoverOffSound":["bad/hover-off"]})"),
                         File::relative_to(overlay, "interface.config.patch")));
    auto created = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                               "optional-ui.config");
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context);
    (*context)->bind_input(**input);

    class CursorWarnings : public LogSink {
    public:
        std::expected<void, StarException> log(std::string_view message, LogLevel) override {
            if (message.contains("Ignoring invalid cursor override"))
                ++count;
            if (message.contains("bad/hover-off") && failHoverOff)
                return std::unexpected(StarException("hover-off warning failed"));
            return {};
        }
        std::atomic<unsigned> count{};
        std::atomic<bool> failHoverOff{};
    };
    auto warnings = std::make_shared<CursorWarnings>();
    warnings->set_level(LogLevel::Warn);
    root.logger().add_sink(warnings);
    auto cursor = InterfaceCursor::create(**context);
    ASSERT_TRUE(cursor);
    auto size = (*cursor)->size();
    ASSERT_TRUE((*cursor)->set_cursor("invalid/path"));
    ASSERT_TRUE((*cursor)->set_cursor("invalid/path"));
    EXPECT_EQ(warnings->count.load(), 1u);
    EXPECT_EQ((*cursor)->size(), size);
    ASSERT_TRUE((*cursor)->drawable());

    auto overlayPlayer = Cinematic::create(**context);
    ASSERT_TRUE(overlayPlayer);
    auto& cinema = **overlayPlayer;
    Json panel = JsonObject{{"drawables", JsonArray{JsonObject{{"image", 17}}}},
                            {"startTime", 5},
                            {"keyframes", JsonArray{JsonObject{{"timecode", 0}, {"alpha", 1}},
                                                    JsonObject{{"timecode", 100}}}}};
    Json definition = JsonObject{{"panels", JsonArray{panel}},
                                 {"audio", JsonArray{}},
                                 {"letterbox", false},
                                 {"muteSfx", true},
                                 {"muteMusic", true}};
    ASSERT_TRUE(cinema.load(definition));
    cinema.set_time(0);
    EXPECT_FALSE(cinema.render());  // Missing renderer is not a content failure.
    ASSERT_FALSE(cinema.completed());
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    ASSERT_TRUE(cinema.render());
    ASSERT_TRUE(cinema.suppress_input());
    std::optional<RectI> clip = RectI(5, 5, 25, 25);
    ASSERT_TRUE(application.renderer()->set_scissor_rect(clip));
    cinema.set_time(6);
    ASSERT_TRUE(cinema.render());
    EXPECT_EQ(application.renderer()->scissor_rect(), clip);
    EXPECT_TRUE(cinema.completed());
    EXPECT_FALSE(cinema.suppress_input());
    EXPECT_FALSE(cinema.mute_music());
    EXPECT_FALSE(cinema.mute_sfx());
    ASSERT_TRUE(application.renderer()->set_scissor_rect({}));
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    auto item =
        (*database)->from_json(JsonObject{{"name", "perfectlygenericitem"},
                                          {"count", 2},
                                          {"parameters", JsonObject{{"rarityBorder", 17}}}});
    ASSERT_TRUE(item && *item);
    struct SlotItem : Item {
        explicit SlotItem(Item const& source) : Item(source) {}
        using Item::set_instance_value;
        using Item::set_rarity;
        std::expected<std::shared_ptr<Item>, StarException> clone() const override {
            return std::make_shared<SlotItem>(*this);
        }
    };
    auto current = std::make_shared<SlotItem>(**item);
    auto slot = ItemSlotWidget::create(**context, current, {});
    ASSERT_TRUE(slot) << slot.error().what();
    // Visibility is updated after the border and icon are submitted. A
    // successful but prematurely skipped render would leave this bar visible.
    auto durability = (*slot)->require_child<ProgressWidget>("durabilityBar");
    ASSERT_TRUE(durability);
    ASSERT_TRUE((*durability)->show());
    (*slot)->show_durability(true);
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto expectBorder = [&](Rarity rarity, AssetPath const& path) {
        SCOPED_TRACE(AssetPath::join(path).utf8());
        current->set_rarity(rarity);
        auto expected = textures->get().load_texture(path);
        ASSERT_TRUE(expected) << expected.error().what();
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
        auto const& draws = renderer.immediate_primitives();
        ASSERT_FALSE(draws.empty());
        auto border = std::get_if<RenderQuad>(&draws.front());
        ASSERT_TRUE(border);
        EXPECT_EQ(border->texture, *expected) << "submitted primitives: " << draws.size();
    };
    // Initial icon and glyph uploads may flush earlier quads. Check the first
    // render's state transition, then inspect the warmed primitive list.
    ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
    EXPECT_FALSE((*durability)->active());
    expectBorder(Rarity::Common, "/interface/inventory/itembordercommon.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", ""));
    expectBorder(Rarity::Uncommon, "/interface/inventory/itemborderuncommon.png");
    expectBorder(Rarity::Rare, "/interface/inventory/itemborderrare.png");
    expectBorder(Rarity::Legendary, "/interface/inventory/itemborderlegendary.png");
    expectBorder(Rarity::Essential, "/interface/inventory/itemborderessential.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", "RaRe"));
    expectBorder(Rarity::Common, "/interface/inventory/itemborderrare.png");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", "/INTERFACE/COOLDOWN.PNG:3?FLIPX"));
    expectBorder(Rarity::Common, "/interface/cooldown.png:3?flipx");
    ASSERT_TRUE(current->set_instance_value("rarityBorder", false));
    expectBorder(Rarity::Common, "/interface/inventory/itembordercommon.png");
    (*slot)->show_durability(false);
    ASSERT_TRUE((*durability)->show());
    ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
    EXPECT_FALSE((*durability)->active());
    (*slot)->show_count(false);
    auto checkFrame = [&](float progress, int frame) {
        auto expected = textures->get().load_texture(
            AssetPath(String(Star::format("/interface/cooldown.png:{}", frame))));
        ASSERT_TRUE(expected);
        (*slot)->set_progress(progress);
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
        auto const& draws = renderer.immediate_primitives();
        ASSERT_FALSE(draws.empty());
        auto quad = std::get_if<RenderQuad>(&draws.back());
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->texture, *expected);
    };
    checkFrame(-1, 0);
    checkFrame(0.5f, 9);
    // Supply runtime bit patterns so fast-math cannot fold nonfinite arguments.
    volatile std::uint32_t infinityBits{0x7f800000u};
    auto const infinity = std::bit_cast<float>(std::uint32_t{infinityBits});
    checkFrame(std::bit_cast<float>(infinityBits | 0x400000u), 9);
    checkFrame(infinity, 9);
    checkFrame(2, 18);
    auto invalidClick = MouseButtonDownEvent{MouseButton::Left, {infinity, 0}};
    EXPECT_EQ((*slot)->send_event(invalidClick), false);
    ASSERT_TRUE(cinema.load(definition));
    ASSERT_TRUE(cinema.load_optional(std::unexpected(StarException("invalid cinematic asset"))));
    EXPECT_TRUE(cinema.completed());
    EXPECT_FALSE(cinema.suppress_input());

    auto button = ButtonWidget::create(**context);
    ASSERT_TRUE(button);
    ASSERT_TRUE((*button)->set_images("/interface/title/joinserverUp.png"));
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    int releases = 0;
    (*button)->set_callback([&](Widget&) -> std::expected<void, StarException> {
        if (++releases == 2)
            return std::unexpected(StarException("callback failed"));
        return {};
    });
    ASSERT_TRUE((*button)->mouse_over());
    ASSERT_TRUE((*button)->mouse_out());
    auto cancelled = (*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
    ASSERT_TRUE(cancelled && *cancelled);
    ASSERT_TRUE((*button)->cancel_pointer_input());
    EXPECT_FALSE((*button)->is_pressed());
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 0);

    for (int n = 1; n <= 2; ++n) {
        auto down = (*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
        ASSERT_TRUE(down && *down);
        ASSERT_TRUE((*button)->is_pressed());
        ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Right, {1, 1}}));
        EXPECT_TRUE((*button)->is_pressed());
        EXPECT_EQ(releases, n - 1);
        auto up = (*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}});
        EXPECT_EQ(up.has_value(), n == 1);
        EXPECT_EQ(releases, n);
        EXPECT_FALSE((*button)->is_pressed());
    }

    auto pane = Pane::create(**context);
    ASSERT_TRUE(pane);
    ASSERT_TRUE((*pane)->show());
    (*pane)->set_size((*button)->size());
    (*pane)->lock_position();
    ASSERT_TRUE((*pane)->add_child("button", *button));
    (*button)->set_pressed_offset({});
    (*button)->set_sustain_callback_on_down_hold(true);
    (*button)->disable();
    // Pane sends mouse_return_still_down before the first raw down on a new target.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}}));
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    (*button)->enable();
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 2);

    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->is_hovered());
    ASSERT_TRUE((*button)->is_pressed());
    (*button)->set_enabled(false);
    (*button)->set_enabled(true);
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->toggle_visibility());
    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->show());
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());

    ASSERT_TRUE((*button)->mouse_return_still_down());
    warnings->failHoverOff = true;
    EXPECT_FALSE((*button)->mouse_out());
    warnings->failHoverOff = false;
    EXPECT_FALSE((*button)->is_pressed());
    EXPECT_FALSE((*button)->is_hovered());
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 2);

    ASSERT_TRUE((*button)->mouse_return_still_down());
    ASSERT_TRUE((*button)->render(RectI(500, 500, 510, 510)));
    EXPECT_EQ(releases, 2);
    ASSERT_TRUE((*button)->render((*button)->screen_bound_rect()));
    EXPECT_EQ(releases, 3);
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 4);

    (*button)->set_callback([&](Widget&) -> std::expected<void, StarException> {
        ++releases;
        EXPECT_TRUE((*button)->is_pressed());
        return (*button)->set_pressed(true);
    });
    ASSERT_TRUE((*button)->mouse_return_still_down());
    auto const press = (*button)->press_id();
    ASSERT_TRUE((*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ((*button)->press_id(), press);
    ASSERT_TRUE((*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(releases, 5);
    EXPECT_NE((*button)->press_id(), press);
    EXPECT_TRUE((*button)->is_pressed());
    ASSERT_TRUE((*button)->cancel_pointer_input());

    Widget tree(**context);
    tree.set_size({32, 32});
    auto makeHeld = [&](WidgetCallbackFunc callback) -> std::shared_ptr<ButtonWidget> {
        auto held = ButtonWidget::create(**context);
        if (!held || !(*held)->set_pressed(true))
            return {};
        (*held)->set_invisible(true);
        (*held)->set_size(tree.size());
        (*held)->set_sustain_callback_on_down_hold(true);
        (*held)->set_callback(std::move(callback));
        return *held;
    };
    std::string order;
    auto record = [&](Widget& child) -> std::expected<void, StarException> {
        order += child.name().utf8();
        return {};
    };
    auto survivor = makeHeld(record);
    auto skipped = makeHeld(record);
    auto added = makeHeld(record);
    auto removed = makeHeld([&](Widget& self) -> std::expected<void, StarException> {
        order += "A";
        EXPECT_TRUE(tree.remove_child(self));
        EXPECT_TRUE(tree.remove_child("B"));
        return tree.add_child_at("D", added, 0);
    });
    ASSERT_TRUE(survivor && skipped && added && removed);
    std::weak_ptr<Widget> lifetime = removed;
    auto nested = makeHeld(record);
    ASSERT_TRUE(nested);
    ASSERT_TRUE(removed->add_child("nested", nested));
    ASSERT_TRUE(tree.add_child("A", std::move(removed)));
    ASSERT_TRUE(tree.add_child("B", skipped));
    ASSERT_TRUE(tree.add_child("C", survivor));
    ASSERT_TRUE(tree.render(tree.screen_bound_rect()));
    EXPECT_EQ(order, "AC");
    EXPECT_TRUE(lifetime.expired());

    // A release propagates in reverse order even if the releasing button removes itself.
    order.clear();
    survivor->set_callback([&](Widget& self) -> std::expected<void, StarException> {
        order += "C";
        EXPECT_TRUE(tree.remove_child_at(1));
        EXPECT_FALSE(self.parent());
        return tree.add_child_at("B", skipped, 0);
    });
    survivor.reset();
    ASSERT_TRUE(tree.send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}}));
    EXPECT_EQ(order, "CD");
    EXPECT_TRUE(skipped->is_pressed());

    // Hiding an ancestor stops the current branch, including unvisited siblings.
    order.clear();
    skipped->set_callback([&](Widget&) -> std::expected<void, StarException> {
        order += "B";
        return tree.hide();
    });
    ASSERT_TRUE(skipped->add_child("nested", nested));
    ASSERT_TRUE(added->set_pressed(true));
    ASSERT_TRUE(tree.render(tree.screen_bound_rect()));
    EXPECT_EQ(order, "B");
}

const GameTestRegistration OPTIONAL_UI_CONTENT(
    "OptionalUiContent", "BadMediaDoesNotInterruptInputOrEscapeOverlay",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_optional_ui_content); });

const GameTestRegistration
    CURSOR_UI_SCALE("InterfaceCursor", "SwitchingToAReticlePreservesLogicalSizeAndHotspot",
                    [](GameTest& fixture) {
                        auto configuration = fixture.root().configuration();
                        ASSERT_TRUE(configuration);
                        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                        auto context = GuiContext::create(fixture.root(), {}, {});
                        ASSERT_TRUE(context) << context.error().what();
                        auto cursor = InterfaceCursor::create(**context);
                        ASSERT_TRUE(cursor) << cursor.error().what();
                        for (float ui : {1.0f, 2.5f, 3.0f}) {
                            ASSERT_TRUE((*cursor)->reset_cursor());
                            auto scale = (*cursor)->scale(ui);
                            EXPECT_EQ(Vec2F((*cursor)->size()) * scale, Vec2F(16, 16) * ui);
                            EXPECT_EQ(Vec2F((*cursor)->offset()) * scale, Vec2F(2, 0) * ui);
                            ASSERT_TRUE((*cursor)->set_cursor("/cursors/reticle0.cursor"));
                            scale = (*cursor)->scale(ui);
                            EXPECT_EQ(Vec2F((*cursor)->size()) * scale, Vec2F(30, 30) * ui);
                            EXPECT_EQ(Vec2F((*cursor)->offset()) * scale, Vec2F(15, 15) * ui);
                        }
                    });

const GameTestRegistration SAIL_NAVIGATION("AiInterface", "PageSnapshotsAndSpeechReveal",
                                           [](GameTest& fixture) {
                                               run_surface_scenario(fixture, exercise_sail);
                                           });

void exercise_teleport_replacement(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    // frontend_tests does not use ClientApplication's window defaults. The
    // real MainInterface constructs its graphics menu before any interaction.
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto allowed = client->can_teleport();
    ASSERT_TRUE(allowed) << allowed.error().what();
    ASSERT_TRUE(*allowed);
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(cinema) << cinema.error().what();
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto open = [&](Json data) {
        return InteractAction(InteractActionType::OpenTeleportDialog, player->entity_id(),
                              std::move(data));
    };
    Json destination = JsonObject{{"warpAction", "OwnShip"}, {"name", "Ship"}};
    Json valid = JsonObject{{"destinations", JsonArray{destination}}};
    auto displayed = (*interface)->handle_interact_action(open(valid));
    ASSERT_TRUE(displayed) << displayed.error().what();
    auto& manager = (*interface)->pane_manager();
    auto previous = as<TeleportDialog>(manager.top_pane({PaneLayer::ModalWindow}));
    ASSERT_TRUE(previous);
    auto expectDestinations = [](TeleportDialog& dialog, std::initializer_list<String> names) {
        auto list = dialog.require_child<ListWidget>("bookmarkList.bookmarkItemList");
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_EQ((*list)->list_size(), names.size());
        std::size_t index{};
        for (auto const& name : names) {
            auto label = (*list)->item_at(index++)->require_child<LabelWidget>("name");
            ASSERT_TRUE(label) << label.error().what();
            EXPECT_EQ((*label)->text(), name);
        }
    };
    expectDestinations(*previous, {"Ship"});
    auto saved = player->universe_map()->to_json();
    ASSERT_TRUE(saved);
    auto world = client->player_world();
    // Validate even a filtered-out row, before a bookmark editor or replacement
    // pane can take ownership. Deliver a valid request from the same player batch.
    Json bad = JsonObject{{"canBookmark", true},
                          {"destinations",
                           JsonArray{destination, JsonObject{{"prerequisiteQuest", "uncompleted"},
                                                             {"warpAction", "OwnShip"},
                                                             {"name", JsonArray{}}}}}};
    ASSERT_TRUE(player->interact(open(std::move(bad))));
    Json replacement = JsonObject{
        {"destinations",
         JsonArray{JsonObject{{"warpAction", "Return"}, {"name", "Return trip"}},
                   JsonObject{{"warpAction", "InstanceWorld:outpost=123"}, {"name", "Outpost"}}}}};
    ASSERT_TRUE(player->interact(open(std::move(replacement))));
    auto actions = player->pull_interact_actions();
    ASSERT_TRUE(actions);
    ASSERT_EQ(actions->size(), 2u);
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[0])));
    EXPECT_EQ(manager.top_pane({PaneLayer::ModalWindow}), previous);
    EXPECT_FALSE(previous->is_dismissed());
    expectDestinations(*previous, {"Ship"});
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[1])));
    auto next = as<TeleportDialog>(manager.top_pane({PaneLayer::ModalWindow}));
    ASSERT_TRUE(next);
    EXPECT_NE(previous, next);
    EXPECT_TRUE(previous->is_dismissed());
    EXPECT_FALSE(next->is_dismissed());
    expectDestinations(*next, {"Return trip", "Outpost"});
    auto after = player->universe_map()->to_json();
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, *saved);
    EXPECT_EQ(client->player_world(), world);
    EXPECT_FALSE(player->is_teleporting());
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration TELEPORT_REPLACEMENT(
    "TeleportDialog", "RejectedRequestKeepsOldPaneAndNextActionOpens",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_teleport_replacement); });

constexpr WireNode WIRE_IN{WireDirection::Input, 0};
constexpr WireNode WIRE_OUT{WireDirection::Output, 0};

struct WireStripe {
    Vec2F begin;
    Vec2F end;
    Vec4B color;
};

class WireSurface {
public:
    explicit WireSurface(Renderer& renderer) : renderer(renderer) {}

    ~WireSurface() {
        pane.reset();
        if (world)
            EXPECT_TRUE(world->close());
        world.reset();
        universe_.reset();
        painter_.reset();
        context_.reset();
        input_.reset();
        root_.reset();
        if (!directory_.empty())
            EXPECT_TRUE(File::remove_all(directory_));
    }

    static std::expected<std::unique_ptr<WireSurface>, StarException>
    create(GameTest& fixture, Application const& application) {
        auto surface = std::make_unique<WireSurface>(*application.renderer());
        auto directory = File::temporary_directory(fixture.root().random());
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        surface->directory_ = std::move(*directory);
        auto overlay = File::relative_to(surface->directory_, "assets");
        if (auto created = File::create_directory(overlay); !created)
            return std::unexpected(std::move(created.error()));
        if (auto written = File::write_file(String(R"({
                "objectName":"wire-surface-object", "hasObjectItem":false,
                "clientEntityMode":"ClientMasterAllowed",
                "orientations":[{"imageLayers":[], "spaces":[[0,0]], "anchors":[]}]
            })"),
                                            File::relative_to(overlay, "wire-surface.object"));
            !written)
            return std::unexpected(std::move(written.error()));
        auto root = create_private_overlay_root(fixture.root_settings(), surface->directory_,
                                                overlay, "wire-surface.config");
        if (!root)
            return std::unexpected(std::move(root.error()));
        surface->root_ = std::move(*root);
        auto& game = *surface->root_;
        auto config = game.configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (auto configured = (*config)->set("bindings", JsonObject{}); !configured)
            return std::unexpected(std::move(configured.error()));
        auto input = Input::create(game);
        if (!input)
            return std::unexpected(std::move(input.error()));
        surface->input_ = std::move(*input);
        auto context = make_creation_context(game, application, *surface->input_);
        if (!context)
            return std::unexpected(std::move(context.error()));
        surface->context_ = std::move(*context);
        auto universe =
            UniverseClient::create(game, {}, {}, File::relative_to(surface->directory_, "client"));
        if (!universe)
            return std::unexpected(std::move(universe.error()));
        surface->universe_ = std::move(*universe);

        // The blank server supplies the real WorldStart. Do not tick it: the
        // surface intentionally displays stale wire records before reconciliation.
        auto storage = File::ephemeral_file(game.random());
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        auto server = WorldServer::create(game, {512, 512}, std::move(*storage));
        if (!server)
            return std::unexpected(std::move(server.error()));
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(game, MAIN_CLIENT_WORLD_ID, *surface->universe_);
        if (!client)
            return std::unexpected(std::move(client.error()));
        surface->world = std::move(*client);
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(surface->origin)), true);
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (!*accepted)
            return std::unexpected(StarException("Wire surface client did not join the world"));
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        if (!start)
            return std::unexpected(std::move(start.error()));
        if (auto started = surface->world->handle_incoming_packets(*start); !started)
            return std::unexpected(std::move(started.error()));
        if (auto acknowledged =
                (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                   surface->world->get_outgoing_packets());
            !acknowledged)
            return std::unexpected(std::move(acknowledged.error()));

        auto players = game.content().get<PlayerFactory>();
        if (!players)
            return std::unexpected(std::move(players.error()));
        auto player = (*players)->create();
        if (!player)
            return std::unexpected(std::move(player.error()));
        auto painter = WorldPainter::create(game);
        if (!painter)
            return std::unexpected(std::move(painter.error()));
        surface->painter_ = std::move(*painter);
        surface->painter_->camera().set_world_geometry(surface->world->geometry());
        surface->painter_->camera().set_screen_size(surface->renderer.screen_size());
        auto pane =
            WirePane::create(*surface->context_, surface->world, *player, surface->painter_);
        if (!pane)
            return std::unexpected(std::move(pane.error()));
        surface->pane = std::move(*pane);
        if (auto displayed = surface->pane->displayed(); !displayed)
            return std::unexpected(std::move(displayed.error()));
        surface->show({-20, -12, 20, 12});
        return surface;
    }

    std::expected<std::shared_ptr<Object>, StarException>
    add_object(Vec2I offset, std::optional<Vec2I> input = Vec2I{0, 1},
               std::optional<Vec2I> output = Vec2I{0, 0}) {
        auto objects = root_->content().get<ObjectDatabase>();
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        // Load the same orientation even on an occupied tile, just as stored
        // objects can overlap. Keep the actual Object node/state implementation.
        auto object = (*objects)->disk_load_object(
            JsonObject{{"name", "wire-surface-object"},
                       {"tilePosition", json_from_vec2i(origin + offset)},
                       {"orientationIndex", 0},
                       {"direction", "left"},
                       {"parameters",
                        JsonObject{{"inputNodes",
                                    input ? JsonArray{json_from_vec2i(*input)} : JsonArray{}},
                                   {"outputNodes",
                                    output ? JsonArray{json_from_vec2i(*output)} : JsonArray{}},
                                   {"inputNodesConfig",
                                    JsonArray{JsonObject{{"color", JsonArray{0, 0, 255}}}}},
                                   {"outputNodesConfig",
                                    JsonArray{JsonObject{{"color", JsonArray{0, 255, 0}}}}}}},
                       {"inputWireNodes", JsonArray{}},
                       {"outputWireNodes",
                        JsonArray{JsonObject{{"connections", JsonArray{}}, {"state", true}}}}});
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (auto added = world->add_entity(*object); !added)
            return std::unexpected(std::move(added.error()));
        return object;
    }

    void show(RectI offsets) {
        auto& camera = painter_->camera();
        camera.set_pixel_ratio(static_cast<float>(renderer.screen_size()[0]) /
                               (TILE_PIXELS * offsets.width()));
        camera.set_center_world_position(Vec2F(origin) + RectF(offsets).center(), true);
        world->set_client_window(offsets.translated(origin));
    }

    Vec2F screen(Vec2I offset) const {
        return painter_->camera().world_to_screen(center_of_tile(origin + offset));
    }

    std::expected<WireConnector::SwingResult, StarException> swing_at(Vec2F worldPosition,
                                                                      FireMode mode) {
        auto const button = mode == FireMode::Primary ? MouseButton::Left : MouseButton::Right;
        auto event = pane->send_event(
            MouseButtonDownEvent{button, painter_->camera().world_to_screen(worldPosition)});
        if (!event)
            return std::unexpected(std::move(event.error()));
        return pane->swing(world->geometry(), worldPosition, mode);
    }

    std::expected<std::vector<WireStripe>, StarException> capture_wires() {
        if (auto flushed = renderer.flush(); !flushed)
            return std::unexpected(std::move(flushed.error()));
        auto size = context_->window_interface_size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (auto rendered = pane->render(RectI(Vec2I{}, Vec2I(*size))); !rendered)
            return std::unexpected(std::move(rendered.error()));
        std::vector<WireStripe> stripes;
        for (auto const& primitive : renderer.immediate_primitives()) {
            // Node icons are textured. Each beam stripe is a flat screen quad;
            // the midpoints of its short sides recover the wire's endpoints.
            if (auto quad = std::get_if<RenderQuad>(&primitive); quad && !quad->texture)
                stripes.push_back({(quad->a.screenCoordinate + quad->b.screenCoordinate) / 2,
                                   (quad->c.screenCoordinate + quad->d.screenCoordinate) / 2,
                                   quad->a.color});
        }
        if (auto flushed = renderer.flush(); !flushed)
            return std::unexpected(std::move(flushed.error()));
        return stripes;
    }

    Renderer& renderer;
    Vec2I const origin{256, 256};
    std::shared_ptr<WorldClient> world;
    std::shared_ptr<WirePane> pane;
private:
    String directory_;
    std::unique_ptr<Root> root_;
    std::shared_ptr<Input> input_;
    std::shared_ptr<GuiContext> context_;
    std::shared_ptr<UniverseClient> universe_;
    std::shared_ptr<WorldPainter> painter_;
};

std::expected<void, StarException> connect_wire_objects(Object& output, Object& input) {
    if (auto connected = output.add_node_connection(WIRE_OUT, {input.tile_position(), 0});
        !connected)
        return connected;
    return input.add_node_connection(WIRE_IN, {output.tile_position(), 0});
}

bool matches_wire(WireStripe const& stripe, Vec2F first, Vec2F second) {
    auto samePoint = [](Vec2F a, Vec2F b) { return (a - b).magnitude_squared() < 0.0001f; };
    return (samePoint(stripe.begin, first) && samePoint(stripe.end, second)) ||
           (samePoint(stripe.begin, second) && samePoint(stripe.end, first));
}

void exercise_wire_direction(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    ASSERT_TRUE(surface.add_object({-8, 0}));
    ASSERT_TRUE(surface.add_object({8, 0}));
    // Use the world's actual traversal order, not an assumption about the
    // spatial index. Reverse only the edge to exercise both visit orders.
    auto visible = surface.world->query<WireEntity>(RectF(surface.world->client_window()));
    ASSERT_TRUE(visible) << visible.error().what();
    ASSERT_EQ(visible->size(), 2u);
    auto first = as<Object>((*visible)[0]);
    auto second = as<Object>((*visible)[1]);
    ASSERT_TRUE(first && second);
    auto countStripes = [&](std::vector<WireStripe> const& stripes, Object const& output,
                            Object const& input) {
        auto begin = surface.screen(output.tile_position() - surface.origin);
        auto end = surface.screen(input.tile_position() - surface.origin + Vec2I{0, 1});
        return std::ranges::count_if(stripes, [&](auto const& stripe) {
            return matches_wire(stripe, begin, end);
        });
    };
    ASSERT_TRUE(connect_wire_objects(*first, *second));
    auto outputFirst = surface.capture_wires();
    ASSERT_TRUE(outputFirst) << outputFirst.error().what();
    EXPECT_EQ(outputFirst->size(), 3u);
    EXPECT_EQ(countStripes(*outputFirst, *first, *second), 3);

    ASSERT_TRUE(first->remove_node_connection(WIRE_OUT, {second->tile_position(), 0}));
    ASSERT_TRUE(second->remove_node_connection(WIRE_IN, {first->tile_position(), 0}));
    ASSERT_TRUE(connect_wire_objects(*second, *first));
    auto inputFirst = surface.capture_wires();
    ASSERT_TRUE(inputFirst) << inputFirst.error().what();
    EXPECT_EQ(inputFirst->size(), 3u);
    EXPECT_EQ(countStripes(*inputFirst, *second, *first), 3);

    // Same pair of anchors and node indices, opposite directed edge.
    ASSERT_TRUE(connect_wire_objects(*first, *second));
    auto reciprocal = surface.capture_wires();
    ASSERT_TRUE(reciprocal) << reciprocal.error().what();
    EXPECT_EQ(reciprocal->size(), 6u);
    EXPECT_EQ(countStripes(*reciprocal, *first, *second), 3);
    EXPECT_EQ(countStripes(*reciprocal, *second, *first), 3);
}

void exercise_wire_offscreen(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    auto output = surface.add_object({0, 0});
    auto bad = surface.add_object({24, -3});
    auto good = surface.add_object({24, 4}, Vec2I{0, 2});
    ASSERT_TRUE(output && bad && good);
    auto visible = surface.world->query<WireEntity>(RectF(surface.world->client_window()));
    ASSERT_TRUE(visible) << visible.error().what();
    ASSERT_EQ(visible->size(), 1u);
    ASSERT_EQ(visible->front()->entity_id(), (*output)->entity_id());
    ASSERT_GT(surface.screen({24, 6})[0], surface.renderer.screen_size()[0]);

    // The first record targets a real object with a bad node index. The very
    // next record on the same output must use its own valid source color.
    ASSERT_TRUE((*output)->add_node_connection(WIRE_OUT, {(*bad)->tile_position(), 9}));
    ASSERT_TRUE(connect_wire_objects(**output, **good));
    auto stripes = surface.capture_wires();
    ASSERT_TRUE(stripes) << stripes.error().what();
    ASSERT_EQ(stripes->size(), 6u);
    for (std::size_t i = 0; i != 3; ++i) {
        EXPECT_TRUE(matches_wire((*stripes)[i], surface.screen({0, 0}), surface.screen({24, -3})));
        EXPECT_TRUE(
            matches_wire((*stripes)[3 + i], surface.screen({0, 0}), surface.screen({24, 6})));
    }
    EXPECT_GT((*stripes)[0].color[0], 0);
    EXPECT_EQ((*stripes)[0].color[1], 0);
    EXPECT_EQ((*stripes)[0].color[2], 0);
    EXPECT_EQ((*stripes)[3].color[0], 0);
    EXPECT_EQ((*stripes)[3].color[1], 255);
    EXPECT_EQ((*stripes)[3].color[2], 0);
}

void exercise_wire_overlap(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    Vec2I inputOffset{0, 2};
    Vec2I outputOffset{2, 0};
    auto input = surface.add_object({}, inputOffset, std::nullopt);
    auto output = surface.add_object({}, std::nullopt, outputOffset);
    ASSERT_TRUE(input && output);
    auto overlapping = surface.world->at_tile<WireEntity>(surface.origin);
    ASSERT_TRUE(overlapping) << overlapping.error().what();
    ASSERT_EQ(overlapping->size(), 2u);
    // Whichever entity the tile lookup returns second supplies the selected
    // node, so update and render must both skip the same first candidate.
    auto inputSecond = overlapping->back()->entity_id() == (*input)->entity_id();
    auto direction = inputSecond ? WireDirection::Input : WireDirection::Output;
    auto offset = inputSecond ? inputOffset : outputOffset;
    ASSERT_EQ(overlapping->front()->node_count(direction), 0u);
    ASSERT_EQ(overlapping->back()->node_count(direction), 1u);

    ASSERT_EQ(surface.swing_at(center_of_tile(surface.origin + offset), FireMode::Primary),
              WireConnector::Connect);
    auto scale = surface.pane->context().interface_scale();
    Vec2F cursor = Vec2F{120, 80} * scale;
    ASSERT_TRUE(surface.pane->send_event(MouseMoveEvent{{}, cursor}));
    ASSERT_TRUE(surface.pane->update(0));
    ASSERT_TRUE(surface.pane->connecting());
    auto preview = surface.capture_wires();
    ASSERT_TRUE(preview) << preview.error().what();
    ASSERT_EQ(preview->size(), 3u);
    for (auto const& stripe : *preview)
        EXPECT_TRUE(matches_wire(stripe, surface.screen(offset), cursor));

    ASSERT_TRUE(surface.world->remove_entity(overlapping->back()->entity_id(), false));
    ASSERT_TRUE(surface.pane->update(0));
    EXPECT_FALSE(surface.pane->connecting());
    auto canceled = surface.capture_wires();
    ASSERT_TRUE(canceled) << canceled.error().what();
    EXPECT_TRUE(canceled->empty());
}

void exercise_wire_chaining(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    auto output = surface.add_object({0, 0});
    auto left = surface.add_object({-6, 0});
    auto right = surface.add_object({6, 0});
    ASSERT_TRUE(output && left && right);
    surface.world->get_outgoing_packets();  // Drain local object creation, not swing results.
    auto swing = [&](Vec2I offset, FireMode mode = FireMode::Primary) {
        return surface.swing_at(center_of_tile(surface.origin + offset), mode);
    };
    ASSERT_EQ(swing({0, 0}), WireConnector::Connect);
    EXPECT_EQ(swing({0, 1}), WireConnector::Mismatch);   // Same entity, opposite direction.
    EXPECT_EQ(swing({-6, 0}), WireConnector::Mismatch);  // Different entity, same direction.
    EXPECT_TRUE(surface.pane->connecting());
    ASSERT_EQ(swing({-6, 1}), WireConnector::Connect);
    ASSERT_TRUE(surface.pane->update(0));
    ASSERT_TRUE(surface.pane->connecting());
    ASSERT_EQ(swing({6, 1}), WireConnector::Connect);
    ASSERT_TRUE(surface.pane->connecting());
    auto packets = surface.world->get_outgoing_packets();
    ASSERT_EQ(packets.size(), 2u);
    std::array<Vec2I, 2> destinations{(*left)->tile_position(), (*right)->tile_position()};
    for (std::size_t i = 0; i != destinations.size(); ++i) {
        auto packet = as<ConnectWirePacket>(packets[i]);
        ASSERT_TRUE(packet);
        EXPECT_EQ(packet->outputConnection, (WireConnection{(*output)->tile_position(), 0}));
        EXPECT_EQ(packet->inputConnection, (WireConnection{destinations[i], 0}));
    }

    ASSERT_TRUE(connect_wire_objects(**output, **left));
    ASSERT_TRUE(connect_wire_objects(**output, **right));
    // A right-click in the overlap of the two hit boxes is nearer the
    // unconnected input, but must disconnect the connected output.
    auto alternative = surface.swing_at(Vec2F(surface.origin) + Vec2F{0.5f, 1.25f}, FireMode::Alt);
    ASSERT_EQ(alternative, WireConnector::Connect);
    EXPECT_FALSE(surface.pane->connecting());
    packets = surface.world->get_outgoing_packets();
    ASSERT_EQ(packets.size(), 1u);
    auto disconnect = as<DisconnectAllWiresPacket>(packets.front());
    ASSERT_TRUE(disconnect);
    EXPECT_EQ(disconnect->entityPosition, (*output)->tile_position());
    EXPECT_EQ(disconnect->wireNode.direction, WireDirection::Output);
    EXPECT_EQ(disconnect->wireNode.nodeIndex, 0u);

    ASSERT_EQ(swing({0, 0}), WireConnector::Connect);
    ASSERT_EQ(swing({0, 6}, FireMode::Alt), WireConnector::Nothing);
    EXPECT_FALSE(surface.pane->connecting());
    EXPECT_TRUE(surface.world->get_outgoing_packets().empty());
    auto stripes = surface.capture_wires();
    ASSERT_TRUE(stripes) << stripes.error().what();
    EXPECT_EQ(stripes->size(), 6u);  // Existing wires only; no lingering preview.
}

const GameTestRegistration
    WIRE_DIRECTION("WirePane", "DrawsBothVisitOrdersAndReciprocalWires", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_wire_direction);
    });
const GameTestRegistration
    WIRE_OFFSCREEN("WirePane", "DrawsOutputOnlyWithIndependentEdgeColors", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_wire_offscreen);
    });
const GameTestRegistration
    WIRE_OVERLAP("WirePane", "ResolvesTheSameOverlappingPendingSourceForUpdateAndRender",
                 [](GameTest& fixture) { run_surface_scenario(fixture, exercise_wire_overlap); });
const GameTestRegistration WIRE_CHAINING("WirePane", "KeepsTheOriginalSourceUntilRightClick",
                                         [](GameTest& fixture) {
                                             run_surface_scenario(fixture, exercise_wire_chaining);
                                         });

void exercise_character_focus_handoff(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto client = (*universe)->client();
    auto primary = client->main_player();
    primary->log().set_intro_complete(true);
    auto primaryId = primary->uuid();
    ASSERT_TRUE(primaryId) << primaryId.error().what();
    auto warped = (*universe)->warp_player(ClientShipWorldId(*primaryId));
    ASSERT_TRUE(warped) << warped.error().what();
    auto world = client->world_client();
    ASSERT_TRUE(world && world->in_world());

    auto items = root.content().get<ItemDatabase>();
    auto objects = root.content().get<ObjectDatabase>();
    auto factory = root.content().get<PlayerFactory>();
    auto assets = root.assets();
    ASSERT_TRUE(items && objects && factory && assets);
    auto secondarySave = (*factory)->create();
    ASSERT_TRUE(secondarySave) << secondarySave.error().what();
    ASSERT_TRUE((*secondarySave)->set_name("Second UI pilot"));
    ASSERT_TRUE((*secondarySave)->finalize_creation());
    (*secondarySave)->log().set_intro_complete(true);
    auto secondaryId = (*secondarySave)->uuid();
    ASSERT_TRUE(secondaryId) << secondaryId.error().what();
    auto drag = ItemDescriptor::create("bandage", 3, JsonObject{{"handoffProbe", "old"}});
    auto stock = ItemDescriptor::create("bandage", 7, JsonObject{{"handoffProbe", "new"}});
    ASSERT_TRUE(drag && stock);
    String const bagName = "mainBag";
    auto bagSlot = BagSlot{bagName, 0};
    auto secondaryItem = (*items)->item(*stock);
    ASSERT_TRUE(secondaryItem) << secondaryItem.error().what();
    ASSERT_EQ((*secondarySave)->inventory()->set_item(bagSlot, *secondaryItem), true);
    ASSERT_TRUE(client->player_storage()->save_player(**secondarySave));
    using Operation = UniverseClient::CharacterOperation;
    auto add = client->request_character(Operation::Add, *secondaryId);
    ASSERT_TRUE((*universe)->update());
    ASSERT_EQ(add.status(), RpcPromiseStatus::Succeeded);
    ASSERT_EQ(client->secondary_players().size(), 1u);
    auto secondary = client->secondary_players().front();
    ASSERT_NE(primary, secondary);
    ASSERT_TRUE(secondary->in_world());
    ASSERT_TRUE(secondary->inventory()->select_action_bar_location(std::monostate{}));
    auto oldSelection = primary->inventory()->selected_action_bar_location();

    auto painter = WorldPainter::create(root);
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(painter && cinema);
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto& ui = **interface;
    auto& panes = ui.pane_manager();
    // Use the real UniverseClient request and MainInterface reset hooks. The
    // SDL fixture owns the surface, not ClientApplication's input/camera caches.
    auto uiPlayer = primary;
    client->player_reload_pre_callback() = [&](bool reset) {
        return reset ? ui.prepare_player_reload() : std::expected<void, StarException>{};
    };
    client->player_reload_callback() = [&](bool reset) {
        auto player = client->main_player();
        bool replaced = player != uiPlayer;
        uiPlayer = std::move(player);
        return ui.finish_player_reload(reset, replaced);
    };
    auto clearCallbacks = make_scope_exit([&] {
        client->player_reload_pre_callback() = {};
        client->player_reload_callback() = {};
    });

    ASSERT_TRUE(ui.handle_interact_action(
        {InteractActionType::ShowPopup, primary->entity_id(),
         JsonObject{{"message", "Only the first pilot should see this"}, {"sound", ""}}}));
    ASSERT_TRUE(ui.update(1.0f / 60));
    auto popup = ui.find_registered_pane("popup");
    auto actionBar = ui.find_registered_pane("ActionBar");
    ASSERT_TRUE(popup && *popup && panes.is_displayed(*popup));
    ASSERT_TRUE(actionBar && *actionBar && panes.is_displayed(*actionBar));

    auto mainGridName =
        (*assets)
            ->json("/interface/windowconfig/playerinventory.config:bagConfig.mainBag.itemGrid")
            .and_then(&Json::as<String>);
    auto hitBox =
        (*assets)->json("/interface.config:itemDraggableArea").and_then(json_decode<RectI>);
    ASSERT_TRUE(mainGridName && hitBox);
    auto clickFirstSlot = [&](ItemGridWidget& grid,
                              MouseButton button) -> std::expected<bool, StarException> {
        auto slot = grid.item_widget_at(std::size_t{0});
        if (!slot)
            return std::unexpected(StarException("Expected a visible first item slot"));
        auto point = (Vec2F(slot->screen_position() + hitBox->center()) + Vec2F(0.25f, 0.25f)) *
                     (*context)->interface_scale();
        return grid.send_event(MouseButtonDownEvent{button, point});
    };
    auto oldInventory = panes.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(oldInventory && *oldInventory);
    auto draggedItem = (*items)->item(*drag);
    ASSERT_TRUE(draggedItem) << draggedItem.error().what();
    ASSERT_EQ(primary->inventory()->set_item(bagSlot, *draggedItem), true);
    ASSERT_EQ(panes.display_registered_pane(MainInterfacePanes::Inventory), true);
    auto oldGrid = (*oldInventory)->require_child<ItemGridWidget>(*mainGridName);
    ASSERT_TRUE(oldGrid) << oldGrid.error().what();
    ASSERT_EQ(clickFirstSlot(**oldGrid, MouseButton::Left), true);
    ASSERT_EQ(primary->inventory()->swap_slot_item(), *draggedItem);

    auto object = (*objects)->create_object("woodenchest",
                                            JsonObject{{"clientEntityMode", "ClientMasterAllowed"},
                                                       {"scripts", JsonArray{}},
                                                       {"initialItems", Json()},
                                                       {"treasurePools", Json()}});
    ASSERT_TRUE(object) << object.error().what();
    auto chest = as<ContainerObject>(*object);
    ASSERT_TRUE(chest);
    ASSERT_TRUE(chest->set_tile_position(Vec2I::floor(primary->position()) + Vec2I(1, 0)));
    ASSERT_TRUE(world->add_entity(chest));
    ASSERT_TRUE(chest->is_master());
    auto chestStock = (*items)->item(drag->with_count(2));
    ASSERT_TRUE(chestStock) << chestStock.error().what();
    auto stocked = chest->put_items(0, *chestStock);
    ASSERT_TRUE(stocked) << stocked.error().what();
    ASSERT_TRUE(
        ui.handle_interact_action({InteractActionType::OpenContainer, chest->entity_id(), Json()}));
    auto chestPane = as<ContainerPane>(panes.top_pane({PaneLayer::Window}));
    ASSERT_TRUE(chestPane);
    auto chestGrid = chestPane->require_child<ItemGridWidget>("itemGrid");
    ASSERT_TRUE(chestGrid) << chestGrid.error().what();
    {
        auto gauge = FuelWidget::create(**context);
        ASSERT_TRUE(gauge);
        ASSERT_TRUE(chestPane->add_child("fuelGauge", *gauge));
        auto fuel = ItemDescriptor::create("bandage", 3, JsonObject{{"fuelAmount", 5}});
        ASSERT_TRUE(fuel);
        auto stack = (*items)->item(*fuel);
        ASSERT_TRUE(stack);
        ASSERT_TRUE(chest->put_items(1, *stack));
        Widget& pane = *chestPane;
        ASSERT_TRUE(pane.update(0));
        auto displayed = (*chestGrid)->item_at(std::size_t{1});
        ASSERT_TRUE(displayed && *displayed);
        EXPECT_EQ((*displayed)->count(), 3u);
        ASSERT_TRUE(chest->take_items(1, 1));
        ASSERT_TRUE(pane.update(0));
        EXPECT_EQ((*displayed)->count(), 2u);
        ASSERT_TRUE(chest->take_items(1, 2));
        ASSERT_TRUE(pane.update(0));
        auto emptied = (*chestGrid)->item_at(std::size_t{1});
        ASSERT_TRUE(emptied);
        EXPECT_FALSE(*emptied);
        ASSERT_TRUE(chestPane->remove_child("fuelGauge"));
    }
    ASSERT_EQ(clickFirstSlot(**chestGrid, MouseButton::Right), true);

    auto finishControl =
        [&](RpcPromise<Json> const& request) -> std::expected<void, StarException> {
        // Pump the network fence without delivering MainInterface's container reply.
        for (unsigned tick = 0; tick != 120; ++tick) {
            if (auto updated = (*universe)->update(); !updated)
                return updated;
            auto finished = request.finished();
            if (!finished)
                return std::unexpected(std::move(finished.error()));
            if (*finished)
                return {};
        }
        return std::unexpected(StarException("Timed out waiting for character control"));
    };

    // The real local chest already fulfilled the take; its result still belongs
    // to the original player's UI and has not been delivered by MainInterface.
    auto early = client->request_character(Operation::Control, *secondaryId);
    auto earlyFinished = finishControl(early);
    ASSERT_TRUE(earlyFinished) << earlyFinished.error().what();
    ASSERT_EQ(early.status(), RpcPromiseStatus::Failed);
    auto reason = early.error();
    ASSERT_TRUE(reason && *reason);
    EXPECT_NE((**reason).utf8().find("container transaction is pending"), std::string_view::npos);
    EXPECT_EQ(client->main_player(), primary);
    EXPECT_TRUE(panes.is_displayed(chestPane));
    EXPECT_TRUE(panes.is_displayed(*popup));

    auto drained = ui.update(1.0f / 60);
    ASSERT_TRUE(drained) << drained.error().what();
    ASSERT_TRUE(primary->inventory()->swap_slot_item());
    EXPECT_EQ(primary->inventory()->swap_slot_item()->count(), 4u);

    auto primaryInventory = primary->inventory();
    auto blockerDescriptor =
        ItemDescriptor::create("bandage", 1, JsonObject{{"handoffProbe", "blocker"}});
    ASSERT_TRUE(blockerDescriptor) << blockerDescriptor.error().what();
    auto blocker = (*items)->item(*blockerDescriptor);
    ASSERT_TRUE(blocker) << blocker.error().what();
    auto bagDefinitions =
        (*assets)->json("/player.config:inventory.itemBags").and_then(&Json::as<JsonObject>);
    ASSERT_TRUE(bagDefinitions) << bagDefinitions.error().what();
    for (auto const& [name, definition] : *bagDefinitions) {
        auto allowed = primaryInventory->item_allowed_in_bag(*draggedItem, name);
        ASSERT_TRUE(allowed) << allowed.error().what();
        if (!*allowed)
            continue;
        auto bag = primaryInventory->bag_contents(name);
        ASSERT_TRUE(bag);
        for (std::size_t i = 0; i != bag->size(); ++i) {
            auto existing = bag->at(i);
            ASSERT_TRUE(existing) << existing.error().what();
            if (*existing)
                continue;
            auto stack = (*blocker)->clone();
            ASSERT_TRUE(stack) << stack.error().what();
            ASSERT_EQ(primaryInventory->set_item(BagSlot{name, static_cast<std::uint8_t>(i)},
                                                 *stack),
                      true);
        }
    }
    auto full = client->request_character(Operation::Control, *secondaryId);
    auto fullFinished = finishControl(full);
    ASSERT_TRUE(fullFinished) << fullFinished.error().what();
    ASSERT_EQ(full.status(), RpcPromiseStatus::Failed);
    auto fullReason = full.error();
    ASSERT_TRUE(fullReason && *fullReason);
    EXPECT_NE((**fullReason).utf8().find("item held by the cursor"), std::string_view::npos);
    EXPECT_EQ(client->main_player(), primary);
    ASSERT_TRUE(primaryInventory->swap_slot_item());
    EXPECT_EQ(primaryInventory->swap_slot_item()->count(), 4u);
    EXPECT_TRUE(panes.is_displayed(*oldInventory));
    EXPECT_TRUE(panes.is_displayed(chestPane));
    auto drops =
        world->query<ItemDrop>(RectF::with_center(primary->position(), Vec2F::filled(16.0f)));
    ASSERT_TRUE(drops) << drops.error().what();
    EXPECT_FALSE(std::ranges::any_of(*drops, [&](auto const& drop) {
        return drop->item()->matches(*drag, true);
    }));
    ASSERT_EQ(primaryInventory->set_item(bagSlot, {}), true);

    auto control = client->request_character(Operation::Control, *secondaryId);
    auto controlFinished = finishControl(control);
    ASSERT_TRUE(controlFinished) << controlFinished.error().what();
    ASSERT_EQ(control.status(), RpcPromiseStatus::Succeeded);
    EXPECT_EQ(client->main_player(), secondary);
    EXPECT_TRUE(primary->in_world());
    EXPECT_FALSE(primary->inventory()->swap_slot_item());
    EXPECT_EQ(primary->inventory()->has_count_of_item(*drag, true), 4u);
    EXPECT_FALSE(secondary->inventory()->swap_slot_item());
    EXPECT_EQ(secondary->inventory()->has_count_of_item(*drag, true), 0u);
    EXPECT_FALSE(panes.is_displayed(chestPane));
    EXPECT_FALSE(panes.is_displayed(*oldInventory));
    EXPECT_FALSE(panes.is_displayed(*popup));
    auto retired = ui.find_registered_pane("popup");
    ASSERT_TRUE(retired) << retired.error().what();
    EXPECT_FALSE(*retired);

    auto retained = ui.find_registered_pane("ActionBar");
    ASSERT_TRUE(retained && *retained);
    EXPECT_EQ(*retained, *actionBar);
    EXPECT_TRUE(panes.is_displayed(*retained));
    auto selected = ui.call_pane("ActionBar", "essentialClick", {"essentialBar1"});
    ASSERT_TRUE(selected) << selected.error().what();
    EXPECT_EQ(secondary->inventory()->selected_action_bar_location(),
              SelectedActionBarLocation(EssentialItem::BeamAxe));
    EXPECT_EQ(primary->inventory()->selected_action_bar_location(), oldSelection);

    auto rebound = panes.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(rebound && *rebound);
    EXPECT_NE(*rebound, *oldInventory);
    auto secondaryGrid = (*rebound)->require_child<ItemGridWidget>(*mainGridName);
    ASSERT_TRUE(secondaryGrid) << secondaryGrid.error().what();
    EXPECT_EQ((*secondaryGrid)->bag(), secondary->inventory()->bag_contents(bagName));
    auto visibleStock = (*secondaryGrid)->item_at(std::size_t{0});
    ASSERT_TRUE(visibleStock && *visibleStock);
    EXPECT_EQ((*visibleStock)->descriptor(), *stock);
}

const GameTestRegistration CHARACTER_FOCUS_HANDOFF(
    "CharacterControl", "FocusHandoffRetiresOldUiAndReturnsContainerReply",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_character_focus_handoff); });

void exercise_inventory_pet_panel(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    auto configs = File::relative_to(overlay, "interface/windowconfig");
    ASSERT_TRUE(File::create_directories(configs));
    String const fallback = "Missing pet (fixture)";
    Json patch = JsonArray{
        JsonObject{{"op", "replace"}, {"path", "/defaultPetNameLabel"}, {"value", fallback}}};
    auto encoded = patch.print_json();
    ASSERT_TRUE(encoded);
    ASSERT_TRUE(
        File::write_file(*encoded, File::relative_to(configs, "playerinventory.config.patch")));
    auto settings = fixture.root_settings();
    settings.assetsSettings.missingImage.reset();
    auto privateRoot = create_private_overlay_root(std::move(settings), *directory, overlay,
                                                   "inventory-pets.config");
    ASSERT_TRUE(privateRoot) << privateRoot.error().what();
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto playerId = player->uuid();
    ASSERT_TRUE(playerId);
    auto warped = (*universe)->warp_player(ClientShipWorldId(*playerId));
    ASSERT_TRUE(warped) << warped.error().what();
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(cinema) << cinema.error().what();
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto& manager = (*interface)->pane_manager();
    auto opened = manager.display_registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(opened && *opened);
    auto inventory = manager.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(inventory) << inventory.error().what();
    auto& pane = **inventory;
    ASSERT_TRUE(pane.visibility());

    auto portrait = pane.require_child<ImageWidget>("companionSlot");
    auto name = pane.require_child<LabelWidget>("companionName");
    auto attack = pane.require_child<LabelWidget>("companionAttackStat");
    auto defense = pane.require_child<LabelWidget>("companionDefenseStat");
    ASSERT_TRUE(portrait && name && attack && defense);

    String const firstImage = "/interface/title/joinserverUp.png";
    String const secondImage = "/assetmissing.png";
    // Use a real progress widget with a single fill quad, independent of
    // whether the assets supply the optional bar or how its skin is composed.
    pane.remove_child("companionHealthBar");
    ImageStretchSet fill{{}, AssetPath(firstImage), {}};
    auto health = ProgressWidget::create(**context, {}, {}, fill, GuiDirection::Horizontal);
    ASSERT_TRUE(health) << health.error().what();
    (*health)->set_size({40, 5});
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    auto expectLabels = [&](String const& expectedName, String const& expectedAttack,
                            String const& expectedDefense) {
        EXPECT_TRUE((*name)->visibility());
        EXPECT_TRUE((*attack)->visibility());
        EXPECT_TRUE((*defense)->visibility());
        EXPECT_EQ((*name)->text(), expectedName);
        EXPECT_EQ((*attack)->text(), expectedAttack);
        EXPECT_EQ((*defense)->text(), expectedDefense);
    };
    auto expectPortrait = [&](bool visible, String const& expectedImage) {
        EXPECT_EQ((*portrait)->visibility(), visible);
        auto image = (*portrait)->image();
        ASSERT_TRUE(image) << image.error().what();
        EXPECT_EQ(*image, expectedImage);
    };
    auto expectHealth = [&](float fraction) {
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*health)->render((*health)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediate_primitives();
        ASSERT_EQ(primitives.size(), 1u);
        ASSERT_TRUE(std::holds_alternative<RenderQuad>(primitives.back()));
        auto const& quad = std::get<RenderQuad>(primitives.back());
        EXPECT_FLOAT_EQ(quad.b.screenCoordinate[0] - quad.a.screenCoordinate[0],
                        fraction * (*health)->size()[0] * (*context)->interface_scale());
    };
    auto companions = player->companions();
    auto publish = [&](JsonArray pets) {
        return companions->disk_load(
            JsonObject{{"companions", JsonObject{{"pets", std::move(pets)}}}});
    };
    ASSERT_TRUE(companions->disk_load(JsonObject{}));
    ASSERT_TRUE(pane.update(0));
    EXPECT_FALSE((*portrait)->visibility());
    expectLabels(fallback, "", "");
    expectHealth(0);

    String const podId = "9234567890abcdef1234567890abcdef";
    Json first =
        JsonObject{{"name", "Flame"},
                   {"podUuid", podId},
                   {"portrait", JsonArray{JsonObject{{"image", firstImage}}}},
                   {"status", JsonObject{{"stats", JsonObject{{"attack", 12.5}, {"defense", 0}}},
                                         {"resources", JsonObject{{"health", 5}}},
                                         {"resourceMax", JsonObject{{"health", 20}}}}}};
    Json other = JsonObject{{"name", "Not the first pet"},
                            {"portrait", JsonArray{JsonObject{{"image", secondImage}}}}};
    ASSERT_TRUE(publish(JsonArray{first, other}));
    auto updated = pane.update(0);
    ASSERT_TRUE(updated) << updated.error().what();
    expectPortrait(true, firstImage);
    expectLabels("FLAME", "12.5", "0.0");
    expectHealth(0.25f);
    // setDrawables recomputes widget size. A stable companion must not undo a
    // layout change; a rebuilt widget must receive the unchanged portrait.
    Vec2I const resized{3, 7};
    (*portrait)->set_size(resized);
    ASSERT_TRUE(pane.update(0));
    EXPECT_EQ((*portrait)->size(), resized);
    auto rebuilt = ImageWidget::create(**context);
    ASSERT_TRUE(rebuilt) << rebuilt.error().what();
    (*rebuilt)->set_position((*portrait)->relative_position());
    ASSERT_TRUE(pane.remove_child("companionSlot"));
    ASSERT_TRUE(pane.add_child("companionSlot", *rebuilt));
    portrait = std::move(rebuilt);
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, firstImage);

    // Same pod identifier, newly published immutable companion, no name or
    // stats, and only half the health input: no stale text or fill survives.
    Json replacement = JsonObject{{"podUuid", podId},
                                  {"portrait", JsonArray{JsonObject{{"image", secondImage}}}},
                                  {"status", JsonObject{{"resources", JsonObject{{"health", 5}}}}}};
    ASSERT_TRUE(publish(JsonArray{replacement}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, secondImage);
    expectLabels(fallback, "", "");
    expectHealth(0);

    Json badHealth =
        JsonObject{{"name", ""},
                   {"portrait", JsonArray{JsonObject{{"image", secondImage}}}},
                   {"status", JsonObject{{"resources", JsonObject{{"health", "bad"}}}}}};
    ASSERT_TRUE(publish(JsonArray{badHealth}));
    EXPECT_FALSE(pane.update(0));
    ASSERT_TRUE(pane.remove_child("companionHealthBar"));
    ASSERT_TRUE(pane.update(0));
    expectLabels("", "", "");  // An explicit empty name is not the default.
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    Json badPortrait = JsonObject{
        {"portrait", JsonArray{JsonObject{{"image", "relative.png"}, {"centered", false}}}}};
    ASSERT_TRUE(publish(JsonArray{badPortrait}));
    EXPECT_FALSE(pane.update(0));
    EXPECT_FALSE((*portrait)->visibility());
    EXPECT_FALSE(pane.update(0));  // A failed upload cannot be a cache hit.
    ASSERT_TRUE(publish(JsonArray{first}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, firstImage);
    expectHealth(0.25f);

    ASSERT_TRUE(publish({}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(false, "");
    expectLabels(fallback, "", "");
    expectHealth(0);
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration
    INVENTORY_PET_PANEL("InventoryPane", "PetPanelRefreshesVisibleControls", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_inventory_pet_panel);
    });

void exercise_inventory_tech_icons(GameTest& fixture, Application const& application) {
    auto succeeded = []<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    {
        if (result)
            return true;
        return GameTest::check(false, std::string(operation) + ": " + result.error().what());
    };
    auto directory = File::temporary_directory(fixture.root().random());
    if (!succeeded(directory, "create the temporary inventory directory"))
        return;
    auto cleanup = make_scope_exit([&] {
        succeeded(File::remove_all(*directory), "remove the temporary inventory directory");
    });
    auto overlay = File::relative_to(*directory, "assets");
    auto assetDir = File::relative_to(overlay, "tech-icon-fixture");
    if (!succeeded(File::create_directories(assetDir), "create the private asset source"))
        return;

    auto techFile = [&](String const& name) { return File::relative_to(assetDir, name + ".tech"); };
    auto writeTech = [&](String const& name, String const& type, String const& icon,
                         String const& description) {
        auto bytes = Json(JsonObject{{"name", name},
                                     {"type", type},
                                     {"icon", icon},
                                     {"description", description},
                                     {"shortDescription", name},
                                     {"rarity", "common"},
                                     {"scripts", JsonArray{}}})
                         .print_json();
        return succeeded(bytes, "encode a fixture tech") &&
               succeeded(File::write_file(*bytes, techFile(name)), "write a fixture tech");
    };
    auto writeIcon = [&](String const& filename, Vec2U size) {
        Buffer png;
        return succeeded(Image::filled(size, {255, 255, 255, 255})
                             .write_png(fixture.root().logger(), png),
                         "encode a fixture icon") &&
               succeeded(File::write_file(png.data(), File::relative_to(assetDir, filename)),
                         "write a fixture icon");
    };
    String const firstIcon = "/tech-icon-fixture/one.png";
    String const secondIcon = "/tech-icon-fixture/two.png";
    String const missingIcon = "/tech-icon-fixture/missing.png";
    String const firstHead = "inventory-icon-fixture-head-one";
    String const secondHead = "inventory-icon-fixture-head-two";
    String const sharedHead = "inventory-icon-fixture-head-shared";
    String const missingHead = "inventory-icon-fixture-head-missing";
    String const bodyName = "inventory-icon-fixture-body";
    String const legsName = "inventory-icon-fixture-legs";
    if (!writeIcon("one.png", {8, 8}) || !writeIcon("two.png", {10, 8}) ||
        !writeTech(firstHead, "Head", firstIcon, "First head tech") ||
        !writeTech(secondHead, "Head", secondIcon, "Second head tech") ||
        !writeTech(sharedHead, "Head", secondIcon, "Same icon, different tech") ||
        !writeTech(missingHead, "Head", missingIcon, "Missing image") ||
        !writeTech(bodyName, "Body", firstIcon, "Body tech") ||
        !writeTech(legsName, "Legs", secondIcon, "Legs tech"))
        return;

    auto settings = fixture.root_settings();
    settings.assetsSettings.missingImage.reset();
    auto privateRoot = create_private_overlay_root(std::move(settings), *directory, overlay,
                                                   "inventory-tech-icons.config");
    if (!succeeded(privateRoot, "create the private inventory root"))
        return;
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "open the private configuration"))
        return;
    for (auto const& [name, value] : JsonObject{{"bindings", JsonObject{}},
                                                {"fullscreenResolution", JsonArray{800, 600}},
                                                {"fullscreen", false},
                                                {"borderless", false},
                                                {"speechBubbles", true},
                                                {"interactiveHighlight", true},
                                                {"monochromeLighting", false}}) {
        if (!succeeded((*configuration)->set(name, value),
                       "initialize the native interface configuration"))
            return;
    }

    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(input, "create input") || !succeeded(voice, "create voice") ||
        !succeeded(context, "create the GUI context"))
        return;
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize the native renderer"))
        return;
    auto painter = WorldPainter::create(root);
    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start the test universe"))
        return;
    auto close =
        make_scope_exit([&] { succeeded((*universe)->close(), "close the test universe"); });
    if (!succeeded(painter, "create the world painter"))
        return;
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto playerId = player->uuid();
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    auto cinema = Cinematic::create(**context);
    if (!succeeded(playerId, "read the character ID") ||
        !succeeded((*universe)->warp_player(ClientShipWorldId(*playerId)),
                   "enter the character's ship") ||
        !succeeded(camera, "create camera callbacks") ||
        !succeeded(client->set_lua_callbacks("camera", *camera), "install camera callbacks") ||
        !succeeded(cinema, "create cinematics"))
        return;
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    if (!succeeded(interface, "create the native main interface"))
        return;
    auto& manager = (*interface)->pane_manager();
    auto opened = manager.display_registered_pane(MainInterfacePanes::Inventory);
    auto inventory = manager.registered_pane(MainInterfacePanes::Inventory);
    if (!succeeded(opened, "display inventory") || !fixture.check(*opened, "inventory opens") ||
        !succeeded(inventory, "get the registered inventory pane"))
        return;
    auto& pane = **inventory;
    auto tabs = pane.require_child<ButtonGroupWidget>("gridModeSelector");
    if (!succeeded(tabs, "find inventory tabs"))
        return;
    auto initialTab = (*tabs)->checked_id();
    for (auto button : (*tabs)->buttons()) {
        if (button.get().is_checked())
            continue;
        auto id = button.get().button_group_id();
        if (!succeeded(button.get().check(), "switch inventory via button callback") ||
            !fixture.check((*tabs)->checked_id() == id, "inventory retains the clicked tab") ||
            !succeeded((*tabs)->select(initialTab), "restore inventory tab") ||
            !fixture.check((*tabs)->checked_id() == initialTab, "inventory restores original tab"))
            return;
        break;
    }
    auto head = pane.require_child<ImageWidget>("techHead");
    auto body = pane.require_child<ImageWidget>("techBody");
    auto legs = pane.require_child<ImageWidget>("techLegs");
    if (!succeeded(head, "get the head widget") || !succeeded(body, "get the body widget") ||
        !succeeded(legs, "get the legs widget"))
        return;

    auto refresh = [&] { return succeeded(pane.update(0), "refresh the visible inventory"); };
    auto expectIcon = [&](ImageWidget const& widget, String const& path) {
        auto image = widget.image();
        return succeeded(image, "read the displayed image") &&
               fixture.check(*image == path, "the displayed icon has the expected path");
    };
    auto expectTooltip = [&](Vec2I position, std::optional<String> expected) {
        auto tooltip = pane.create_tooltip(position);
        if (!succeeded(tooltip, "create the actual inventory tooltip"))
            return false;
        if (!expected)
            return fixture.check(!*tooltip, "no tooltip for a missing widget or unknown tech");
        if (!fixture.check(bool(*tooltip), "the equipped tech has a tooltip"))
            return false;
        auto label = (*tooltip)->require_child<LabelWidget>("contentLabel");
        return succeeded(label, "find the tooltip content") &&
               fixture.check((*label)->text() == *expected,
                             "the tooltip reads the current tech description");
    };
    auto equip = [&](String const& name) {
        auto& techs = player->techs();
        techs.make_available(name);
        return succeeded(techs.enable(name), "enable the fixture tech") &&
               succeeded(techs.equip(root, name), "equip the fixture tech");
    };

    // Assigning an image (even the empty image) recomputes widget size.
    // Keeping this layout adjustment therefore observes the refresh fast path.
    Vec2I const marker{3, 4};
    (*head)->set_size(marker);
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (!refresh() || !expectIcon(**head, "") || !expectIcon(**body, "") ||
        !expectIcon(**legs, "") ||
        !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "the cold empty slots retain their layout"))
        return;
    if (!equip(firstHead) || !equip(bodyName) || !equip(legsName) || !refresh() ||
        !expectIcon(**head, firstIcon) || !expectIcon(**body, firstIcon) ||
        !expectIcon(**legs, secondIcon) ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("First head tech")))
        return;
    (*head)->set_size(marker);
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (!refresh() || !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                                         (*legs)->size() == marker,
                                     "stable equipped icons do not touch any widget"))
        return;
    if (!equip(secondHead) || !refresh() || !expectIcon(**head, secondIcon) ||
        !fixture.check((*head)->size() != marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "changing one icon does not redraw the other two") ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("Second head tech")))
        return;
    (*head)->set_size(marker);
    auto headPosition = (*head)->screen_bound_rect().center();
    if (!equip(sharedHead) || !expectTooltip(headPosition, String("Same icon, different tech")) ||
        !refresh() ||
        !fixture.check((*head)->size() == marker,
                       "switching techs with a shared icon does not redraw it"))
        return;

    auto replacement = ImageWidget::create(**context);
    if (!succeeded(replacement, "create the replacement image widget") ||
        !fixture.check(pane.remove_child("techHead"), "remove the optional head widget") ||
        !expectTooltip(headPosition, {}) || !refresh())
        return;
    (*replacement)->set_position((*head)->relative_position());
    if (!succeeded(pane.add_child("techHead", *replacement), "replace the optional head widget") ||
        !refresh() || !expectIcon(**replacement, secondIcon) ||
        !fixture.check((*head)->size() == marker, "the detached widget is not touched"))
        return;
    head = std::move(replacement);

    auto retainedIcon = [&] {
        return expectIcon(**head, secondIcon) &&
               fixture.check((*head)->size() == Vec2I{10, 8}, "failed update retains icon bounds");
    };
    if (!equip(missingHead) || !fixture.check(!pane.update(0), "a missing image is diagnosed") ||
        !retainedIcon() ||
        !fixture.check(!pane.update(0), "an unsuccessful image assignment is not a cache hit") ||
        !retainedIcon() || !equip(sharedHead) || !refresh() || !retainedIcon())
        return;

    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!succeeded(metadata, "get private icon metadata"))
        return;
    auto layer = Drawable::make_image(**metadata, firstIcon, 1, false, {});
    if (!succeeded(layer, "prepare a replacement layer"))
        return;
    auto missing = *layer;
    missing.image_part().image = missingIcon;
    auto const originalBounds = (*head)->screen_bound_rect();
    auto const& draws = application.renderer()->immediate_primitives();
    if (!succeeded(application.renderer()->flush(), "flush before testing the retained image"))
        return;
    auto first = draws.size();
    if (!fixture.check(!(*head)->set_drawables({*layer, missing}, {.scale = 2, .centered = true}),
                       "a missing second layer rejects the whole replacement") ||
        !retainedIcon() ||
        !fixture.check((*head)->screen_bound_rect() == originalBounds, "old alignment survives") ||
        !succeeded((*head)->render((*head)->screen_bound_rect()), "render the retained icon") ||
        !fixture.check(draws.size() == first + 1 &&
                           std::holds_alternative<RenderQuad>(draws.back()) &&
                           std::get<RenderQuad>(draws.back()).c.textureCoordinate == Vec2F{10, 8},
                       "only the old icon is submitted") ||
        !succeeded((*head)->set_rotation(0), "rebuild from the retained base layer") ||
        !retainedIcon() || !succeeded((*head)->set_image(firstIcon), "retry with a valid icon") ||
        !expectIcon(**head, firstIcon) ||
        !fixture.check((*head)->size() == Vec2I{8, 8}, "failed scale was not committed") ||
        !succeeded((*head)->set_image(secondIcon), "restore the equipped tech icon"))
        return;

    auto previousCatalog = root.content().get<TechDatabase>();
    auto bodyPosition = (*body)->screen_bound_rect().center();
    if (!succeeded(previousCatalog, "retain the old catalog through the reload") ||
        !writeIcon("two.png", {12, 9}) ||
        !writeTech(sharedHead, "Head", secondIcon, "Reloaded description") ||
        !succeeded(File::remove(techFile(bodyName)), "retire the equipped body tech") ||
        !succeeded(root.reload(), "reload the private asset root") ||
        !fixture.check(bool((*previousCatalog)->find_tech(bodyName)),
                       "the old catalog still contains the body tech") ||
        !fixture.check(bool(player->techs().equipped_tech(TechType::Body)),
                       "the player still references the retired tech") ||
        !expectTooltip(bodyPosition, {}) ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("Reloaded description")) ||
        !refresh() || !expectIcon(**head, secondIcon) || !expectIcon(**body, "") ||
        !fixture.check((*head)->size() == Vec2I{12, 9},
                       "same-path reload rebuilds the icon from the new PNG"))
        return;

    player->techs().unequip(legsName);
    if (!refresh() || !expectIcon(**legs, ""))
        return;
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (refresh())
        fixture.check((*body)->size() == marker && (*legs)->size() == marker,
                      "unknown and unequipped slots clear only once");
}

const GameTestRegistration INVENTORY_TECH_ICONS(
    "InventoryPane", "TechIconsRebindAndTooltipsFollowEquipment",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_inventory_tech_icons); });

void exercise_tooltip_effect_sources(GameTest& fixture, Application const& application) {
    String const iconPath = "/interface/inventory/portrait.png";
    Json const armorConfig = JsonObject{{"itemName", "fixture-tooltip-effects"},
                                        {"rarity", "common"},
                                        {"shortdescription", "Tooltip effects"},
                                        {"inventoryIcon", iconPath},
                                        {"maleFrames", iconPath},
                                        {"femaleFrames", iconPath},
                                        {"mask", ""},
                                        {"tooltipKind", "/fixture-effects.tooltip"}};
    Json const base = JsonObject{{"stat", "fixturePower"}, {"baseMultiplier", 1.25}};
    Json const amount = JsonObject{{"stat", "fixturePower"}, {"amount", -3.5}};
    Json const effective = JsonObject{{"stat", "fixturePower"}, {"effectiveMultiplier", 0.5}};

    for (bool poisonCatalog : {true, false}) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create tooltip fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove tooltip fixture"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(
                               File::relative_to(overlay, "interface/stats"))),
                           "create tooltip asset paths"))
            return;
        auto writeAsset = [&](String const& path, std::string_view data) {
            return File::write_file(String(data), File::relative_to(overlay, path));
        };
        if (!fixture.check(
                writeAsset("_metadata", R"({"priority":1000})") &&
                    writeAsset("preload.config", "[]") && writeAsset("fixture-effects.tooltip", R"({
      "statusList":{"type":"list","schema":{
        "spacing":[0,0],"memberSize":[80,12],"listTemplate":{
          "statusImage":{"type":"image"},"statusLabel":{"type":"label","position":[12,0]}
        }
      }}
    })") && writeAsset("fixture-named.statuseffect", poisonCatalog ? "{}" : R"({
      "name":"fixture-tooltip-named","label":"Named effect","icon":"/interface/inventory/portrait.png"
    })") && writeAsset("fixture-iconless.statuseffect", R"({"name":"fixture-tooltip-iconless"})") &&
                    writeAsset(
                        "interface/stats/stats.config",
                        poisonCatalog
                            ? R"({"fixturePower":{"icon":"/interface/inventory/portrait.png"},"fixtureBroken":{}})"
                            : "{"),
                "write tooltip fixture assets"))
            return;

        auto privateRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "tooltip-effects.config");
        if (!fixture.check(bool(privateRoot), "initialize isolated tooltip root"))
            return;
        auto& root = **privateRoot;
        auto configuration = root.configuration();
        if (!fixture.check(configuration && (*configuration)->set("bindings", JsonObject{}),
                           "initialize tooltip bindings"))
            return;
        auto context = GuiContext::create(root, {}, application.app_controller());
        if (!fixture.check(context && (*context)->render_init(application.renderer()),
                           "initialize tooltip renderer"))
            return;

        auto buildTooltip =
            [&](JsonArray effects) -> std::expected<std::shared_ptr<Pane>, StarException> {
            auto armor = HeadArmor::create(root, armorConfig, "/",
                                           JsonObject{{"statusEffects", std::move(effects)}});
            if (!armor)
                return std::unexpected(std::move(armor.error()));
            return item_tooltip_builder::build_item_tooltip(**context, *armor);
        };
        auto expectRows = [&](JsonArray effects, std::initializer_list<std::string_view> labels) {
            auto tooltip = buildTooltip(std::move(effects));
            if (!fixture.check(tooltip && *tooltip, "build effect tooltip"))
                return;
            auto rows = (*tooltip)->require_child<ListWidget>("statusList");
            if (!fixture.check(rows && (*rows)->list_size() == labels.size(),
                               "match number of visible effect rows"))
                return;
            std::size_t index = 0;
            for (auto expectedLabel : labels) {
                auto row = (*rows)->item_at(index++);
                if (!fixture.check(bool(row), "locate effect row"))
                    return;
                auto label = row->require_child<LabelWidget>("statusLabel");
                auto image = row->require_child<ImageWidget>("statusImage");
                if (!fixture.check(label && image, "locate effect label and image"))
                    return;
                auto path = (*image)->image();
                if (!fixture.check(path && *path == iconPath &&
                                       (*label)->text() == String(expectedLabel),
                                   "match effect icon and label in display order"))
                    return;
            }
        };

        expectRows({}, {});
        if (poisonCatalog) {
            expectRows({base, JsonObject{{"stat", "fixtureUnmapped"}, {"amount", 1}}, amount,
                        effective},
                       {"25.0%", "--3.50", "-50.0%"});
            auto missingIcon = buildTooltip({JsonObject{{"stat", "fixtureBroken"}, {"amount", 1}}});
            fixture.check(!missingIcon &&
                              std::string_view(missingIcon.error().what()).contains("icon"),
                          "missing stat icon fails at the row");
            fixture.check(!buildTooltip({"fixture-tooltip-named"}),
                          "named item reports the malformed catalog");
        } else {
            expectRows({"fixture-tooltip-iconless", "fixture-tooltip-named",
                        "fixture-tooltip-named"},
                       {"Named effect", "Named effect"});
            auto unknownFirst = buildTooltip({"fixture-tooltip-unknown", base});
            fixture.check(!unknownFirst &&
                              std::string_view(unknownFirst.error().what())
                                  .contains("No such unique stat effect 'fixture-tooltip-unknown'"),
                          "unknown first name fails before reading numeric config");
            auto numericFirst = buildTooltip({base, "fixture-tooltip-unknown"});
            auto assets = root.assets();
            if (!fixture.check(bool(assets), "load tooltip fixture assets"))
                return;
            auto stats = (*assets)->json("/interface/stats/stats.config");
            fixture
                .check(!numericFirst && !stats &&
                           std::string_view(numericFirst.error().what()) == stats.error().what(),
                       "first numeric effect reports the stats asset error before an unknown name");
        }
    }
}

const GameTestRegistration TOOLTIP_EFFECT_SOURCES(
    "ItemTooltip", "LazilyLoadsEffectSourcesInRowOrder",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_tooltip_effect_sources); });

void exercise_crafting(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    // This test player has no starter outfit for the tutorial to reclaim on exit.
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto item = ItemDescriptor::create("perfectlygenericitem", 1);
    ASSERT_TRUE(item);
    auto produced = [&] { return player->inventory()->has_count_of_item(*item); };

    constexpr float SHORT_DURATION = 1.0f / 128;
    for (auto [duration, disableTimer] : {std::pair{SHORT_DURATION, false}, std::pair{0.0f, false},
                                          std::pair{SHORT_DURATION, true}}) {
        SCOPED_TRACE(Star::format("duration={}, disableTimer={}", duration, disableTimer));
        Json recipe = JsonObject{{"duration", duration},
                                 {"input", JsonArray{}},
                                 {"output", JsonObject{{"item", item->name()}, {"count", 3}}}};
        Json settings = JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                                   {"craftCount", 2},
                                   {"disableTimer", disableTimer},
                                   {"requiresBlueprint", false}};
        auto created = CraftingPane::create(**context, client->world_client(), player, settings);
        ASSERT_TRUE(created) << created.error().what();
        Pane& pane = **created;
        ASSERT_TRUE(pane.displayed());
        auto list = pane.require_child<ListWidget>("scrollArea.itemList");
        auto count = pane.require_child<TextBoxWidget>("tbSpinCount");
        auto button = pane.require_child<ButtonWidget>("btnCraft");
        ASSERT_TRUE(list && count && button);
        ASSERT_EQ((*list)->list_size(), 1u);
        ASSERT_TRUE((*list)->set_selected(0));
        ASSERT_TRUE(pane.update(0));
        ASSERT_TRUE((*count)->set_text("5"));
        ASSERT_EQ((*count)->get_text(), "x5");
        auto before = produced();
        ASSERT_TRUE((*button)->set_pressed(true));
        auto released = (*button)->set_pressed(false);
        ASSERT_TRUE(released) << released.error().what();
        if (duration > 0 && !disableTimer) {
            EXPECT_EQ(produced(), before);
            ASSERT_TRUE(pane.update(duration / 2));
            EXPECT_EQ(produced(), before);
            ASSERT_TRUE(pane.update(duration / 2));
            EXPECT_EQ(produced(), before + 6);
            EXPECT_EQ((*count)->get_text(), "x3");
            ASSERT_TRUE(pane.update(duration * 8));  // Discard overshoot; only one batch.
            EXPECT_EQ(produced(), before + 12);
            EXPECT_EQ((*count)->get_text(), "x1");
            ASSERT_TRUE(pane.update(0));
            EXPECT_EQ(produced(), before + 12);
            ASSERT_TRUE(pane.update(duration));  // Last batch contains only one craft.
        }
        EXPECT_EQ(produced(), before + 15);
        EXPECT_EQ((*count)->get_text(), "x1");
        ASSERT_TRUE(pane.update(1));
        EXPECT_EQ(produced(), before + 15);
        ASSERT_TRUE(pane.dismissed());
    }
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration CRAFTING_BATCHES("CraftingPane", "TimedBatchesAndInstantQuantity",
                                            [](GameTest& fixture) {
                                                run_surface_scenario(fixture, exercise_crafting);
                                            });

void exercise_crafting_inventory_refresh(GameTest& fixture, Application const& application) {
    auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    { return fixture.check(bool(result), result ? operation : result.error().what()); };
    auto& root = fixture.root();
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load runtime configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "start with the materials filter off"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize native GUI renderer"))
        return;

    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start test universe"))
        return;
    auto close = make_scope_exit([&] { succeeded((*universe)->close(), "close test universe"); });
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    if (!succeeded((*universe)->warp_player(InstanceWorldId("outpost")), "enter test world"))
        return;
    player->set_admin(false);

    auto inventory = player->inventory();
    auto database = root.content().get<ItemDatabase>();
    auto wrongMaterial = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "wrong"}});
    auto material = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "right"}});
    auto output = ItemDescriptor::create("torch");
    if (!succeeded(database, "load item database") ||
        !succeeded(wrongMaterial, "create the mismatched material descriptor") ||
        !succeeded(material, "create the exact material descriptor") ||
        !succeeded(output, "create output descriptor") ||
        !fixture.check(inventory->consume_currency("money", inventory->currency("money")),
                       "clear initial money"))
        return;
    auto install = [&](ItemDescriptor const& descriptor) {
        auto item = (*database)->item(descriptor);
        if (!succeeded(item, "instantiate exact stock") ||
            !fixture.check(*item && (*item)->descriptor() == descriptor,
                           "stock preserves its requested descriptor"))
            return false;
        auto leftover = inventory->add_to_bags(std::move(*item));
        return succeeded(leftover, "install exact stock in bags") &&
               fixture.check(!*leftover && inventory->has_count_of_item(descriptor, true) ==
                                               descriptor.count(),
                             "all inserted stock is available under the exact descriptor");
    };

    Json recipe = JsonObject{{"duration", 0},
                             {"input", JsonArray{material->with_count(2).to_json()}},
                             {"currencyInputs", JsonObject{{"money", 7}}},
                             {"matchInputParameters", true},
                             {"output", output->with_count(3).to_json()}};
    // Exercise synchronous refresh requests from list selection callbacks too.
    Json itemList = JsonObject{{"callback", "filter"}};
    Json scrollArea = JsonObject{{"children", JsonObject{{"itemList", std::move(itemList)}}}};
    Json settings =
        JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                   {"requiresBlueprint", false},
                   {"paneLayoutOverride", JsonObject{{"scrollArea", std::move(scrollArea)}}}};
    auto created = CraftingPane::create(**context, client->world_client(), player, settings);
    if (!succeeded(created, "construct native crafting pane"))
        return;
    Pane& pane = **created;
    if (!succeeded(pane.displayed(), "display native crafting pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss crafting pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto count = pane.require_child<TextBoxWidget>("tbSpinCount");
    auto craftButton = pane.require_child<ButtonWidget>("btnCraft");
    auto materialsButton = pane.require_child<ButtonWidget>("btnFilterHaveMaterials");
    if (!succeeded(list, "find recipe list") || !succeeded(count, "find count") ||
        !succeeded(craftButton, "find craft button") ||
        !succeeded(materialsButton, "find materials filter") ||
        !fixture.check((*list)->list_size() == 1,
                       "the unfiltered pane includes its configured recipe"))
        return;
    auto row = (*list)->item_at(0);
    auto overlay = row->require_child<ImageWidget>("notcraftableoverlay");
    if (!succeeded(overlay, "find uncraftable overlay") ||
        !succeeded((*list)->set_selected(0), "select the recipe") ||
        !succeeded(pane.update(0), "refresh the selected recipe") ||
        !fixture.check((*overlay)->active(), "the empty inventory is visibly uncraftable"))
        return;

    auto refresh = [&]() {
        for (int i = 0; i < 30; ++i) {
            if (!succeeded(pane.update(0), "advance the pane to its periodic recipe refresh"))
                return false;
        }
        return true;
    };
    auto press = [&](ButtonWidget& button) {
        return succeeded(button.set_pressed(true), "press native button") &&
               succeeded(button.set_pressed(false), "release native button");
    };
    auto produced = [&] { return inventory->has_count_of_item(*output); };
    auto expectBlocked = [&](std::string_view reason) {
        auto before = produced();
        auto money = inventory->currency("money");
        auto exactStock = inventory->has_count_of_item(*material, true);
        return fixture.check((*overlay)->active(), reason) && press(**craftButton) &&
               fixture.check(produced() == before && inventory->currency("money") == money &&
                                 inventory->has_count_of_item(*material, true) == exactStock,
                             "even direct invocation of the blocked craft action cannot debit or "
                             "produce items");
    };

    if (!install(*wrongMaterial) ||
        !succeeded(inventory->add_currency("money", 14), "fund two crafts") || !refresh() ||
        !expectBlocked("a name-only match is visibly uncraftable"))
        return;
    if (!install(*material) ||
        !fixture.check(inventory->consume_currency("money", 8), "leave only six pixels") ||
        !refresh() || !expectBlocked("an insufficient balance is visibly uncraftable"))
        return;
    if (!succeeded(inventory->add_currency("money", 8), "restore balance") || !refresh() ||
        !fixture.check((*list)->selected_widget() == row, "refresh retains the selected row") ||
        !fixture.check(!(*overlay)->active(),
                       "exact stock and sufficient balance hide the overlay") ||
        !succeeded((*count)->set_text("5"), "enter an unaffordable craft count") ||
        !fixture.check((*count)->get_text() == "x2", "quantity is clamped to available batches") ||
        !press(**materialsButton) ||
        !fixture.check((*materialsButton)->is_checked(), "enable the materials filter") ||
        !fixture.check((*list)->selected_widget() == row,
                       "filter retains the selected affordable row"))
        return;

    auto before = produced();
    if (!press(**craftButton))
        return;
    fixture.check(produced() == before + 6, "craft two batches from the selected row");
    fixture.check(inventory->currency("money") == 0, "craft debits the exact money cost");
    fixture.check(inventory->has_count_of_item(*material, true) == 0,
                  "craft consumes only the exact material");
    fixture.check(inventory->has_count_of_item(*wrongMaterial, true) == 4,
                  "craft retains mismatched stock");
    fixture.check((*list)->list_size() == 0, "the refresh after debiting removes the filtered row");
    fixture.check((*count)->get_text() == "x1", "craft count resets after production");
}

const GameTestRegistration CRAFTING_INVENTORY_REFRESH(
    "CraftingPane", "MaterialAndCurrencyRefreshKeepsRowsAndButtonsInSync",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_crafting_inventory_refresh); });

void exercise_crafting_blueprint_reload(GameTest& fixture, Application const& application) {
    auto succeeded = []<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    { return GameTest::check(bool(result), result ? operation : result.error().what()); };
    auto& root = fixture.root();
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load runtime configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "turn the materials filter off"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize native GUI renderer"))
        return;

    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start test universe"))
        return;
    auto close = make_scope_exit([&] { succeeded((*universe)->close(), "close test universe"); });
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    if (!succeeded((*universe)->warp_player(InstanceWorldId("outpost")), "enter test world"))
        return;
    player->set_admin(false);

    // Use a plain stackable item whose instance parameters survive construction.
    // The same item name carries three exact blueprint identities.
    auto output = [](String variant) {
        return ItemDescriptor::create("plantfibre", 1,
                                      JsonObject{{"blueprintReloadProbe", std::move(variant)}});
    };
    auto shared = output("shared");
    auto retired = output("retired");
    auto incoming = output("incoming");
    if (!succeeded(shared, "create retained blueprint descriptor") ||
        !succeeded(retired, "create old-only blueprint descriptor") ||
        !succeeded(incoming, "create new-only blueprint descriptor"))
        return;
    auto oldBlueprints = player->blueprints();
    oldBlueprints->add(*shared);
    oldBlueprints->add(*retired);
    auto recipe = [](ItemDescriptor const& descriptor) -> Json {
        return JsonObject{{"duration", 0},
                          {"input", JsonArray{}},
                          {"output", descriptor.with_count(3).to_json()}};
    };
    Json settings =
        JsonObject{{"recipes", JsonArray{recipe(*shared), recipe(*retired), recipe(*incoming)}},
                   {"requiresBlueprint", true}};
    auto created = CraftingPane::create(**context, client->world_client(), player, settings);
    if (!succeeded(created, "construct native crafting pane"))
        return;
    Pane& pane = **created;
    if (!succeeded(pane.displayed(), "display native crafting pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss crafting pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto craft = pane.require_child<ButtonWidget>("btnCraft");
    if (!succeeded(list, "find recipe list") || !succeeded(craft, "find craft button"))
        return;

    auto rowFor = [&](ItemDescriptor const& descriptor) -> std::shared_ptr<Widget> {
        for (std::size_t i = 0; i < (*list)->list_size(); ++i) {
            auto row = (*list)->item_at(i);
            auto icon = row->require_child<ItemSlotWidget>("itemIcon");
            if (!succeeded(icon, "find row item icon"))
                return {};
            auto item = (*icon)->item();
            if (item && item->descriptor() == descriptor)
                return row;
        }
        return {};
    };
    auto sharedRow = rowFor(*shared);
    if (!fixture.check((*list)->list_size() == 2,
                       "the pane initially lists exactly two blueprints") ||
        !fixture.check(sharedRow && rowFor(*retired) && !rowFor(*incoming),
                       "the open pane lists only the old library's exact blueprints"))
        return;
    auto sharedUnread = sharedRow->require_child<ImageWidget>("newIcon");
    if (!succeeded(sharedUnread, "find retained recipe's unread indicator") ||
        !fixture.check((*sharedUnread)->active(), "the retained recipe begins unread") ||
        !succeeded((*list)->set_selected_widget(sharedRow), "select the retained recipe") ||
        !succeeded(pane.update(0), "update the selected recipe"))
        return;

    auto save = player->disk_store();
    if (!succeeded(save, "save the current player"))
        return;
    auto replacement =
        save->set("blueprints",
                  JsonObject{{"knownBlueprints", JsonArray{shared->to_json(), incoming->to_json()}},
                             {"newBlueprints", JsonArray{shared->to_json(), incoming->to_json()}}});
    if (!succeeded(replacement, "replace the saved blueprint library") ||
        !succeeded(player->disk_load(*replacement), "load the replacement into the same player"))
        return;
    auto currentBlueprints = player->blueprints();
    if (!fixture.check(currentBlueprints != oldBlueprints,
                       "the player publishes a distinct blueprint library"))
        return;
    for (int i = 0; i < 30; ++i) {
        if (!succeeded(pane.update(0), "advance the open pane to its periodic refresh"))
            return;
    }
    auto incomingRow = rowFor(*incoming);
    if (!fixture.check(!pane.is_dismissed() && (*list)->list_size() == 2 && !rowFor(*retired) &&
                           incomingRow,
                       "the same open pane filters using the replacement library") ||
        !fixture.check((*list)->selected_widget() == sharedRow,
                       "the common recipe remains selected"))
        return;
    auto incomingUnread = incomingRow->require_child<ImageWidget>("newIcon");
    if (!succeeded(incomingUnread, "find new recipe's unread indicator") ||
        !fixture.check((*incomingUnread)->active() && (*sharedUnread)->active(),
                       "row indicators query the current library"))
        return;

    auto produced = [&] { return player->inventory()->has_count_of_item(*shared, true); };
    auto before = produced();
    if (!succeeded((*craft)->set_pressed(true), "press the native craft button") ||
        !succeeded((*craft)->set_pressed(false), "release the native craft button"))
        return;
    fixture.check(produced() == before + 3,
                  "the open pane actually crafts the retained multi-output recipe");
    fixture.check(currentBlueprints->is_known(*shared) && !currentBlueprints->is_new(*shared) &&
                      !(*sharedUnread)->active(),
                  "crafting marks the current library's recipe read and hides its indicator");
    fixture.check(currentBlueprints->is_new(*incoming) && (*incomingUnread)->active(),
                  "other current blueprints stay unread");
    fixture.check(oldBlueprints->is_new(*shared) && oldBlueprints->is_new(*retired) &&
                      !oldBlueprints->is_known(*incoming),
                  "the old library retained outside the player remains unchanged");
}

const GameTestRegistration CRAFTING_BLUEPRINT_RELOAD(
    "CraftingPane", "LivePaneUsesReloadedBlueprintLibrary",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_crafting_blueprint_reload); });

void exercise_printer_scan_refresh(GameTest& fixture, Application const& application) {
    auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation,
                                          std::source_location at = std::source_location::current())
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    {
        return fixture.check(bool(result),
                             result ? operation
                                    : Star::format("{}: {}", operation, result.error().what()),
                             at);
    };
    auto directory = File::temporary_directory(fixture.root().random());
    if (!succeeded(directory, "create temporary printer test directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { succeeded(File::remove_all(*directory), "remove printer test directory"); });
    auto overlay = File::relative_to(*directory, "assets");
    if (!succeeded(File::create_directory(overlay), "create printer asset overlay"))
        return;

    String const prefix = "printerrefreshprobe";
    String const first = prefix + "a", second = prefix + "b", replacement = prefix + "c";
    String const unprintable = prefix + "excluded", missing = prefix + "missing";
    for (auto const& name : {first, second, replacement, unprintable}) {
        JsonObject object{{"objectName", name},
                          {"shortdescription", name},
                          {"inventoryIcon", "/assetmissing.png"},
                          {"rarity", "common"},
                          {"price", 1},
                          {"printable", name != unprintable},
                          {"orientations",
                           JsonArray{JsonObject{{"image", "/assetmissing.png"},
                                                {"spaces", JsonArray{JsonArray{0, 0}}}}}}};
        if (name == first || name == second)
            object["builder"] = "/printerRefreshProbe.lua";
        auto encoded = Json(std::move(object)).print_json();
        if (!succeeded(encoded, "encode printer probe object") ||
            !succeeded(File::write_file(*encoded, File::relative_to(overlay, name + ".object")),
                       "write printer probe object"))
            return;
    }
    if (!succeeded(File::write_file(String(R"LUA(
    function build(directory, config, parameters)
      sb.logInfo("asterbound printer refresh builder")
      return config, parameters
    end
  )LUA"),
                                    File::relative_to(overlay, "printerRefreshProbe.lua")),
                   "write printer probe builder"))
        return;

    auto ownedRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                 "printer-test.config");
    if (!succeeded(ownedRoot, "open isolated printer test root"))
        return;
    auto& root = **ownedRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load printer test configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize input bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "disable the materials filter"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create printer GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize the native renderer"))
        return;

    auto factory = root.content().get<PlayerFactory>();
    if (!succeeded(factory, "load player factory"))
        return;
    auto player = (*factory)->create();
    if (!succeeded(player, "create native printer test player") ||
        !succeeded((*player)->finalize_creation(), "initialize player inventory"))
        return;
    (*player)->set_admin(false);
    auto& log = (*player)->log();
    if (!fixture.check(log.add_scanned_object(unprintable), "register an unprintable scan") ||
        !fixture.check(log.add_scanned_object(missing), "register a scan for a missing object"))
        return;

    // The printer has no source entity, so this pane needs no running world.
    Json settings = JsonObject{{"printer", true}, {"requiresBlueprint", false}};
    auto created = CraftingPane::create(**context, {}, *player, settings);
    if (!succeeded(created, "construct native printer pane"))
        return;
    auto& pane = **created;
    if (!succeeded(pane.displayed(), "display native printer pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss printer pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto filter = pane.require_child<TextBoxWidget>("filter");
    if (!succeeded(list, "find the printer recipe list") ||
        !succeeded(filter, "find the printer search box"))
        return;
    (*filter)->set_overfill_mode(true);
    if (!fixture.check((*list)->list_size() == 0, "unprintable and missing scans create no rows"))
        return;

    auto expectRows = [&](StringList const& names, std::string_view stage) {
        if (!fixture.check((*list)->list_size() == names.size(),
                           Star::format("{}: expected {} rows, got {}", stage, names.size(),
                                        (*list)->list_size())))
            return false;
        bool matched = true;
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto row = (*list)->item_at(i);
            auto icon = row->require_child<ItemSlotWidget>("itemIcon");
            auto label = row->require_child<LabelWidget>("itemName");
            if (!succeeded(icon, "find the printer row item icon") ||
                !succeeded(label, "find the printer row label"))
                return false;
            auto const& item = (*icon)->item();
            if (!fixture.check(bool(item), "the printer row icon has an item"))
                return false;
            matched &= fixture.check(item->descriptor().name() == names[i],
                                     Star::format("{}: expected row {} item {}, got {}", stage, i,
                                                  names[i], item->descriptor().name()));
            matched &= fixture.check((*label)->text() == names[i],
                                     Star::format("{}: expected row {} label {}, got {}", stage, i,
                                                  names[i], (*label)->text()));
        }
        return matched;
    };
    auto search = [&](String const& text) -> std::expected<void, StarException> {
        auto result = (*filter)->set_text(text);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (!*result)
            return std::unexpected(StarException("Printer search rejected the probe text"));
        return {};
    };
    auto refresh = [&](String const& text, std::string_view operation) {
        return succeeded(search(text), operation);
    };

    if (!fixture.check(log.add_scanned_object(first), "register the first printable scan") ||
        !fixture.check(log.add_scanned_object(second), "register the second printable scan"))
        return;
    auto namesBefore = log.scanned_object_names();
    auto spacedPrefix = prefix + " ";
    bool reentered = false;
    {
        // Both initial items use the same builder, so the first build mutates the
        // live log before enumeration can visit the second, regardless of order.
        class BuilderSink final : public LogSink {
        public:
            explicit BuilderSink(std::function<std::expected<void, StarException>()> callback)
                : callback_(std::move(callback)) {}

            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "asterbound printer refresh builder" &&
                    std::this_thread::get_id() == thread_)
                    return callback_();
                return {};
            }
        private:
            std::function<std::expected<void, StarException>()> callback_;
            std::thread::id const thread_ = std::this_thread::get_id();
        };
        auto sink = std::make_shared<BuilderSink>([&]() -> std::expected<void, StarException> {
            if (std::exchange(reentered, true))
                return {};
            log.clear_scanned_objects();
            if (!log.add_scanned_object(replacement))
                return std::unexpected(
                    StarException("Printer probe failed to replace the scan list"));
            return search(spacedPrefix);  // Ask for a second refresh from inside the first.
        });
        root.logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { root.logger().remove_sink(sink); });
        if (!refresh(prefix, "refresh while the item builder replaces the scans"))
            return;
    }
    if (!fixture.check(reentered, "item construction reentered the printer UI"))
        return;
    fixture.check(log.scanned_object_names() == StringList{replacement},
                  "the live log contains the replacement scan");
    fixture.check(StringSet::from(std::move(namesBefore)) ==
                      StringSet{first, second, unprintable, missing},
                  "the pre-refresh scan snapshot owns its names after replacement");
    if (!expectRows({first, second}, "in-flight refresh retains captured scans") ||
        !refresh(prefix, "refresh after scan replacement") ||
        !expectRows({replacement}, "next refresh replaces both stale rows"))
        return;
    log.clear_scanned_objects();
    if (!refresh(spacedPrefix, "refresh after clearing scans") ||
        !expectRows({}, "clearing scans removes the replacement row"))
        return;

    (*player)->set_admin(true);
    if (!refresh(prefix, "refresh in administrator mode") ||
        !expectRows({first, second, replacement},
                    "administrator lists all matching printable objects"))
        return;
    fixture.check(log.scanned_object_names().empty(),
                  "administrator enumeration leaves scans empty");
    (*player)->set_admin(false);
    if (refresh(spacedPrefix, "refresh after leaving administrator mode"))
        expectRows({}, "ordinary player sees no rows with an empty scan log");
}

const GameTestRegistration CRAFTING_PRINTER_SCAN_REFRESH(
    "CraftingPane", "PrinterRefreshUsesOwnedScanNames",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_printer_scan_refresh); });

void exercise_merchant_purchase(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(
        String(
            R"({"itemName":"merchantprobeitem","rarity":"common","shortdescription":"Merchant sample","inventoryIcon":"/assetmissing.png"})"),
        File::relative_to(overlay, "merchantprobe.item")));
    ASSERT_TRUE(File::write_file(
        String(
            R"([{"op":"add","path":"/genericScriptContexts/merchantProbe","value":"/merchantProbe.lua"}])"),
        File::relative_to(overlay, "player.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/money/playerMax","value":-1}])"),
                                 File::relative_to(overlay, "currencies.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      local calls, summary = 0, nil
      message.setHandler("onBuy", function(_, isLocal, purchase)
        assert(isLocal)
        calls, summary = calls + 1, purchase
        return true
      end)
      message.setHandler("merchantProbe", function()
        return {calls = calls, summary = summary}
      end)
    end
  )LUA"),
                                 File::relative_to(overlay, "merchantProbe.lua")));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "merchant-test.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto inventory = player->inventory();
    ASSERT_TRUE(inventory->add_currency("money", std::numeric_limits<std::uint64_t>::max()));
    auto before = inventory->currency("money");
    ASSERT_EQ(before, std::numeric_limits<std::uint64_t>::max());
    auto report = [&] {
        return client->world_client()
            ->send_entity_message(player->entity_id(), "merchantProbe")
            .and_then([](RpcPromise<Json> const& promise) { return promise.result(); });
    };
    auto initial = report();
    ASSERT_TRUE(initial && *initial);
    ASSERT_EQ(**initial, (JsonObject{{"calls", 0}}));

    constexpr std::uint64_t WIDE_PRICE = 1'500'000'000;
    constexpr std::uint64_t HUGE_BUNDLE = std::uint64_t{1} << 62;
    Json parameters = JsonObject{{"maxStack", 10}, {"merchantProbe", true}};
    auto item = ItemDescriptor::create("merchantprobeitem", 5, parameters);
    ASSERT_TRUE(item);
    JsonObject
        settings{{"buyFactor", 1.0},
                 {"items",
                  JsonArray{
                      JsonObject{{"item", item->to_json()}, {"price", WIDE_PRICE}},
                      JsonObject{{"item", item->to_json()}, {"price", 0}},
                      JsonObject{{"item", JsonArray{item->name(), 0, parameters}}, {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), 5, JsonObject{{"maxStack", 0}}}},
                                 {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), HUGE_BUNDLE,
                                                    JsonObject{{"maxStack", HUGE_BUNDLE}}}},
                                 {"price", 1}},
                      JsonObject{{"item", item->to_json()}, {"price", HUGE_BUNDLE}},
                  }}};
    auto created = MerchantPane::create(**context, client->world_client(), player, settings,
                                        player->entity_id());
    ASSERT_TRUE(created) << created.error().what();
    Pane& pane = **created;
    ASSERT_TRUE(pane.displayed());
    auto merchantTabs = pane.find_child<TabSetWidget>("buySellTabs");
    ASSERT_TRUE(merchantTabs && *merchantTabs);
    ASSERT_TRUE((*merchantTabs)->tab_select(1));
    EXPECT_EQ((*merchantTabs)->selected_tab(), 1u);
    ASSERT_TRUE((*merchantTabs)->tab_select(0));
    auto list = pane.find_child<ListWidget>("itemList");
    auto count = pane.find_child<TextBoxWidget>("tbCount");
    auto total = pane.find_child<LabelWidget>("lblBuyTotal");
    auto button = pane.find_child<ButtonWidget>("btnBuy");
    ASSERT_TRUE(list && *list && count && *count && total && *total && button && *button);
    ASSERT_EQ((*list)->list_size(), 6u);
    auto clickBuy = [&] {
        return (*button)->set_pressed(true).and_then([&] { return (*button)->set_pressed(false); });
    };

    ASSERT_TRUE((*list)->set_selected(0));
    ASSERT_TRUE(pane.update(0));
    ASSERT_TRUE((*count)->set_text("3"));
    ASSERT_EQ((*count)->get_text(), "x3");
    ASSERT_EQ((*total)->text(), "4500000000");
    auto bought = clickBuy();
    ASSERT_TRUE(bought) << bought.error().what();
    EXPECT_EQ(inventory->currency("money"), before - 3 * WIDE_PRICE);
    std::vector<std::uint64_t> received;
    ASSERT_TRUE(std::as_const(*inventory)
                    .for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const& slotItem)
                                       -> std::expected<void, StarException> {
                        if (slotItem->matches(*item, true))
                            received.push_back(slotItem->count());
                        return {};
                    }));
    std::ranges::sort(received);
    EXPECT_EQ(received, (std::vector<std::uint64_t>{5, 10}));
    auto status = report();
    ASSERT_TRUE(status && *status);
    auto summary = JsonObject{{"item", item->with_count(15).to_json()}, {"total", 3 * WIDE_PRICE}};
    EXPECT_EQ(**status, (JsonObject{{"calls", 1}, {"summary", std::move(summary)}}))
        << (**status).repr().value().utf8();

    // Exercise the callback itself even for the invalid rows that disable the button.
    for (std::size_t row = 1; row < (*list)->list_size(); ++row) {
        SCOPED_TRACE(row);
        ASSERT_TRUE((*list)->set_selected(row));
        ASSERT_TRUE(pane.update(0));
        bool priceOverflow = row == 5;
        ASSERT_TRUE((*count)->set_text(priceOverflow ? "3" : "4"));
        ASSERT_EQ((*count)->get_text(), priceOverflow ? "x3" : "x4");
        ASSERT_EQ((*total)->text(), row == 1 || priceOverflow ? "0" : "4");
        auto rejected = clickBuy();
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_EQ(inventory->currency("money"), before - 3 * WIDE_PRICE);
        EXPECT_EQ(inventory->has_count_of_item(*item), 15u);
        auto unchanged = report();
        ASSERT_TRUE(unchanged && *unchanged);
        EXPECT_EQ(**unchanged, **status);
    }

    ASSERT_TRUE(pane.dismissed());
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration MERCHANT_PURCHASE(
    "MerchantPane", "PurchasesFullBundlesAcrossStacksWithExactSummary",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_merchant_purchase); });
#endif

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

std::expected<std::shared_ptr<GuiContext>, StarException> text_editor_context(GameTest& fixture);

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

const GameTestRegistration ITEM_SLOT_INDICATOR(
    "ItemSlotWidget", "NewIndicatorRequiresTriggerAndRestarts", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
        // Exercise the real widget parser without requiring a GPU for its durability bar.
        ASSERT_TRUE(File::write_file(
            String(R"({"config":{"durabilityBar":{"type":"progress","progressSet":{}}}})"),
            File::relative_to(overlay, "interface/itemSlot.config")));
        ASSERT_TRUE(File::write_file(String(R"({"newItemAnimation":"/slot-indicator.animation"})"),
                                     File::relative_to(overlay, "interface.config.patch")));
        auto animationPath = File::relative_to(overlay, "slot-indicator.animation");
        ASSERT_TRUE(File::write_file(String(R"({"mode":"stop"})"), animationPath));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                "slot.config");
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(**root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto items = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto item = (*items)->from_json(
            JsonObject{{"name", "dirtmaterial"}, {"count", 1}, {"parameters", JsonObject{}}});
        ASSERT_TRUE(item && *item);
        auto slot = ItemSlotWidget::create(**context, *item, {});
        ASSERT_TRUE(slot) << slot.error().what();
        EXPECT_FALSE((*slot)->indicating_new());
        (*slot)->indicate_new();
        ASSERT_TRUE((*slot)->update(0.75f));
        EXPECT_TRUE((*slot)->indicating_new());
        (*slot)->indicate_new();
        (*slot)->set_item({});
        ASSERT_TRUE((*slot)->update(1.0f));
        EXPECT_FALSE((*slot)->indicating_new());
        (*slot)->set_item(*item);
        ASSERT_TRUE((*slot)->update(0.5f));
        EXPECT_TRUE((*slot)->indicating_new());
        ASSERT_TRUE((*slot)->update(0.5f));
        EXPECT_FALSE((*slot)->indicating_new());
        (*slot)->indicate_new();
        EXPECT_TRUE((*slot)->indicating_new());

        ASSERT_TRUE(File::write_file(String(R"({"mode":"loopForever"})"), animationPath));
        ASSERT_TRUE((*root)->reload());
        auto looping = ItemSlotWidget::create(**context, *item, {});
        ASSERT_TRUE(looping) << looping.error().what();
        ASSERT_TRUE((*looping)->update(2.0f));
        EXPECT_FALSE((*looping)->indicating_new());
        (*looping)->indicate_new();
        ASSERT_TRUE((*looping)->update(2.0f));
        EXPECT_TRUE((*looping)->indicating_new());
    });

JsonObject list_test_schema() {
    JsonObject background{{"type", "image"}, {"file", ""}};
    return {{"spacing", JsonArray{2, 1}},
            {"memberSize", JsonArray{8, 5}},
            {"listTemplate", JsonObject{{"background", background}}},
            {"selectedBG", "/asterbound/modicon.png?crop=0;0;3;2"},
            {"hoverBG", "/asterbound/modicon.png?crop=0;0;4;3"},
            {"disabledBG", "/asterbound/modicon.png"}};
}

const GameTestRegistration
    LIST_SELECTION("ListWidget", "SelectionAndDisabledStateFollowRows", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = ListWidget::create(**context, list_test_schema());
        ASSERT_TRUE(created) << created.error().what();
        auto& list = **created;
        auto selected = list.add_item();
        auto disabled = list.add_item();
        ASSERT_TRUE(selected && disabled);
        auto background = (*disabled)->require_child<ImageWidget>("background");
        ASSERT_TRUE(background);
        ASSERT_TRUE(list.set_enabled(1, false));
        ASSERT_TRUE(list.set_selected(0));
        auto inserted = list.add_item(std::size_t{0});
        ASSERT_TRUE(inserted);
        EXPECT_EQ(list.selected_item(), 1u);
        ASSERT_TRUE(list.set_selected(2));
        EXPECT_EQ(list.selected_widget(), *selected);
        ASSERT_TRUE(list.remove_item(*inserted));
        EXPECT_EQ(list.selected_item(), 0u);
        ASSERT_TRUE(list.set_selected(1));
        EXPECT_EQ(list.selected_widget(), *selected);

        // Removing the selection must not reset the next row's disabled image.
        ASSERT_TRUE(list.remove_item(*selected));
        EXPECT_FALSE(list.selected_widget());
        EXPECT_EQ((*background)->size(), Vec2I(16, 16));
        ASSERT_TRUE(list.set_selected(0));
        EXPECT_FALSE(list.selected_widget());
        ASSERT_TRUE(list.clear());
        auto replacement = list.add_item();
        ASSERT_TRUE(replacement);
        ASSERT_TRUE(list.set_selected(0));
        EXPECT_EQ(list.selected_widget(), *replacement);
    });

const GameTestRegistration LIST_LUA_CHILDREN(
    "ListWidget", "LuaGenericRemovalAndReparentingKeepSelectionValid", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto owner = std::make_shared<Widget>(**context);
        auto list = ListWidget::create(**context, list_test_schema());
        ASSERT_TRUE(list && owner->add_child("list", *list));
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto callbacks = lua_bindings::make_widget_callbacks(**context, *owner);
        ASSERT_TRUE(callbacks && lua->set_callbacks("widget", *callbacks));
        auto result = lua->eval<bool>(R"LUA(
            local first = widget.addListItem("list")
            widget.addChild("list", {type="widget", size={8,5}}, "second")
            widget.setListSelected("list", "second")
            widget.removeChild("list", first)
            assert(widget.getListSelected("list") == "second")
            assert(widget.getSize("list")[2] == 6)
            widget.removeChild("list", "second")
            assert(widget.getListSelected("list") == nil)
            local row = widget.addListItem("list")
            widget.setListSelected("list", row)
            widget.removeAllChildren("list")
            assert(widget.getListSelected("list") == nil and widget.getSize("list")[2] == 0)
            row = widget.addListItem("list")
            widget.setListSelected("list", row)
            return widget.getListSelected("list") == row
        )LUA");
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(*result);
        auto row = (*list)->selected_widget();
        ASSERT_TRUE(row && owner->add_child("moved", row));
        EXPECT_EQ((*list)->size(), Vec2I());
        EXPECT_EQ(lua->eval<bool>("return widget.getListSelected('list') == nil"), true);
    });

const GameTestRegistration
    LIST_REENTRY("ListWidget", "DisableCallbackCanClearAndReselectReplacement",
                 [](GameTest& fixture) {
                     auto context = text_editor_context(fixture);
                     ASSERT_TRUE(context) << context.error().what();
                     auto created = ListWidget::create(**context, list_test_schema());
                     ASSERT_TRUE(created) << created.error().what();
                     auto& list = **created;
                     auto original = list.add_item();
                     auto replacement = list.construct_widget();
                     ASSERT_TRUE(original && replacement);
                     ASSERT_TRUE(list.set_selected(0));
                     int calls{};
                     list.set_callback([&](Widget&) -> std::expected<void, StarException> {
                         ++calls;
                         if (calls == 1) {
                             EXPECT_FALSE(list.selected_widget());
                             if (auto cleared = list.clear(); !cleared)
                                 return cleared;
                             auto added = list.add_item(*replacement);
                             if (!added)
                                 return std::unexpected(std::move(added.error()));
                             return list.set_selected(0);
                         }
                         EXPECT_EQ(list.selected_widget(), *replacement);
                         return {};
                     });
                     ASSERT_TRUE(list.set_enabled(0, false));
                     EXPECT_EQ(calls, 2);
                     EXPECT_FALSE((*original)->parent());
                     EXPECT_EQ(list.selected_widget(), *replacement);
                     auto background = (*replacement)->require_child<ImageWidget>("background");
                     ASSERT_TRUE(background);
                     EXPECT_EQ((*background)->size(), Vec2I(3, 2));
                 });

const GameTestRegistration
    LIST_SCHEMA("ListWidget", "SchemaAndGeometryFailuresKeepRowsAndTemplate",
                [](GameTest& fixture) {
                    auto context = text_editor_context(fixture);
                    ASSERT_TRUE(context) << context.error().what();
                    auto created = ListWidget::create(**context, list_test_schema());
                    ASSERT_TRUE(created) << created.error().what();
                    auto& list = **created;
                    auto first = list.add_item();
                    ASSERT_TRUE(first && list.set_selected(0));
                    EXPECT_FALSE(list.set_schema(
                        JsonObject{{"spacing", JsonArray{9, 9}}, {"memberSize", JsonArray{4}}}));
                    EXPECT_FALSE(list.set_columns(0));
                    EXPECT_FALSE(list.set_columns(std::numeric_limits<std::uint64_t>::max()));
                    EXPECT_EQ(list.selected_widget(), *first);
                    auto second = list.add_item();
                    ASSERT_TRUE(second && (*second)->require_child<ImageWidget>("background"));
                    EXPECT_EQ(list.size(), Vec2I(10, 12));
                    EXPECT_EQ((*first)->relative_position(), Vec2I(0, 7));

                    // A single row fits, but the second would overflow the list's height.
                    constexpr int HEIGHT = std::numeric_limits<int>::max() / 2 + 1;
                    ASSERT_TRUE(list.set_schema(JsonObject{{"spacing", JsonArray{0, 0}},
                                                           {"memberSize", JsonArray{8, HEIGHT}}}));
                    std::array rows{*first, *second};
                    EXPECT_FALSE(list.add_items(rows));
                    EXPECT_FALSE((*first)->parent());
                    EXPECT_FALSE((*second)->parent());
                    EXPECT_EQ(list.size(), Vec2I());
                    ASSERT_TRUE(list.add_item(*first));
                    EXPECT_FALSE(list.add_item(*second));
                    EXPECT_EQ(list.size(), Vec2I(8, HEIGHT));
                    EXPECT_EQ((*first)->relative_position(), Vec2I());
                    EXPECT_FALSE((*second)->parent());
                });

const GameTestRegistration
    LIST_BATCH("ListWidget", "BatchLayoutRestoresMovedRowsAndWrapsBothWays", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        for (bool down : {false, true}) {
            SCOPED_TRACE(down);
            auto created = ListWidget::create(**context, list_test_schema());
            ASSERT_TRUE(created) << created.error().what();
            auto& list = **created;
            list.set_fill_down(down);
            ASSERT_TRUE(list.set_columns(2));
            std::array<std::shared_ptr<Widget>, 3> rows;
            for (auto& row : rows) {
                auto item = list.construct_widget();
                ASSERT_TRUE(item);
                row = std::move(*item);
            }
            ASSERT_TRUE(rows[1]->hide());
            ASSERT_TRUE(list.add_items(rows));
            EXPECT_EQ(list.local_bound_rect(), down ? RectI(0, -12, 20, 0) : RectI(0, 0, 20, 12));
            for (auto const& row : rows) {
                auto found = list.require_child(row->name());
                ASSERT_TRUE(found && *found == row);
            }
            EXPECT_EQ(rows[1]->relative_position(), Vec2I(10, down ? -6 : 7));
            EXPECT_EQ(rows[2]->relative_position(), Vec2I(0, down ? -12 : 1));
            rows[0]->set_position({71, 32});
            auto fourth = list.add_item();
            ASSERT_TRUE(fourth);
            EXPECT_EQ(rows[0]->relative_position(), Vec2I(0, down ? -6 : 7));
            EXPECT_EQ((*fourth)->relative_position(), Vec2I(10, down ? -12 : 1));
            auto fifth = list.add_item();
            ASSERT_TRUE(fifth);
            EXPECT_EQ(rows[0]->relative_position(), Vec2I(0, down ? -6 : 13));
            EXPECT_EQ((*fifth)->relative_position(), Vec2I(0, down ? -18 : 1));
            ASSERT_TRUE(list.remove_item(rows[1]));
            EXPECT_EQ(rows[2]->relative_position(), Vec2I(10, down ? -6 : 7));
            EXPECT_EQ((*fifth)->relative_position(), Vec2I(10, down ? -12 : 1));
        }
    });

#if defined(__linux__)
void exercise_list_pointer(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto created = ListWidget::create(**context, list_test_schema());
    ASSERT_TRUE(created) << created.error().what();
    auto& list = **created;
    auto lower = list.add_item();
    auto upper = list.add_item();
    ASSERT_TRUE(lower && upper);
    (*upper)->set_position((*lower)->relative_position());
    ASSERT_TRUE(list.render(list.screen_bound_rect()));
    auto center = (*lower)->screen_bound_rect().center();
    ASSERT_TRUE((*lower)->in_member(center) && (*upper)->in_member(center));
    auto pixel = (Vec2F(center) + Vec2F(0.25f, 0.25f)) * (*context)->interface_scale();
    volatile std::uint32_t infinityBits{0x7f800000u};
    for (float x :
         {std::bit_cast<float>(infinityBits | 0x400000u), std::numeric_limits<float>::max()}) {
        EXPECT_EQ(list.send_event(MouseMoveEvent{{}, {x, pixel[1]}}), false);
        EXPECT_EQ(list.send_event(MouseButtonDownEvent{MouseButton::Left, {x, pixel[1]}}), false);
        EXPECT_FALSE(list.selected_widget());
    }

    auto front = (*upper)->require_child<ImageWidget>("background");
    auto back = (*lower)->require_child<ImageWidget>("background");
    ASSERT_TRUE(front && back);
    // The empty image accepts this layout, but measuring the next image overflows.
    ImageWidget::Layout overflow{.scale = std::numeric_limits<float>::max(),
                                 .maxSize = Vec2I::filled(std::numeric_limits<int>::max())};
    auto move = [&] { return list.send_event(MouseMoveEvent{{}, pixel}); };
    ASSERT_TRUE((*front)->set_image("", overflow));
    EXPECT_FALSE(move());
    ASSERT_TRUE((*front)->set_scale(1));
    ASSERT_EQ(move(), false);
    EXPECT_EQ((*front)->size(), Vec2I(4, 3));
    EXPECT_EQ((*back)->size(), Vec2I(4, 3));
    ASSERT_TRUE((*front)->set_image("/asterbound/modicon.png"));
    ASSERT_EQ(move(), false);
    EXPECT_EQ((*front)->size(), Vec2I(4, 3));
    auto click = [&] { return list.send_event(MouseButtonDownEvent{MouseButton::Left, pixel}); };
    ASSERT_EQ(click(), true);
    EXPECT_EQ(list.selected_widget(), *upper);
    ASSERT_TRUE((*upper)->hide());
    ASSERT_EQ(click(), true);
    EXPECT_EQ(list.selected_widget(), *lower);
    ASSERT_TRUE((*front)->set_image("", overflow));
    EXPECT_FALSE(list.set_enabled(1, false));
    ASSERT_TRUE((*front)->set_scale(1));
    ASSERT_TRUE(list.set_enabled(1, false));
    EXPECT_EQ((*front)->size(), Vec2I(16, 16));
    ASSERT_TRUE(list.set_selected(1));
    EXPECT_EQ(list.selected_widget(), *lower);
}

const GameTestRegistration LIST_POINTER("ListWidget", "OverlappingHoverInvalidMouseAndImageRetry",
                                        [](GameTest& fixture) {
                                            run_surface_scenario(fixture, exercise_list_pointer);
                                        });

void exercise_radio_images(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto icon = [&](String const& name, Vec2U size, Vec4B color) {
        Buffer png;
        return Image::filled(size, color).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, name));
    };
    ASSERT_TRUE(icon("base.png", {6, 4}, {255, 255, 255, 255}));
    ASSERT_TRUE(icon("hover.png", {6, 4}, {255, 255, 0, 255}));
    ASSERT_TRUE(icon("disabled.png", {14, 8}, {255, 0, 0, 255}));
    ASSERT_TRUE(icon("group.png", {8, 10}, {0, 255, 0, 255}));
    ASSERT_TRUE(icon("child.png", {10, 12}, {0, 0, 255, 255}));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "radio.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    auto& renderer = *application.renderer();
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto textures = gui.asset_texture_group();
    ASSERT_TRUE(textures);
    GuiReader reader(gui);
    unsigned calls = 0;
    reader.register_callback("options", [&](Widget&) -> std::expected<void, StarException> {
        ++calls;
        return {};
    });
    auto spec = Json::parse(R"({
        "type":"radioGroup", "baseImage":"/base.png", "disabledImage":"/disabled.png",
        "baseImageChecked":"/base.png", "disabledImageChecked":"/group.png",
        "buttons":[
            {"id":2,"disabled":true,"selected":true,"hoverImageChecked":"/hover.png",
             "disabledImageChecked":"/child.png","pressedOffset":[1,3]},
            {"id":5,"disabled":true,"hoverImageChecked":"/hover.png","position":[20,0]}
        ]
    })");
    ASSERT_TRUE(spec);
    auto group = reader.make_single("options", *spec);
    ASSERT_TRUE(group) << group.error().what();
    EXPECT_EQ(calls, 0u);
    auto first = (*group)->require_child<ButtonWidget>("2");
    auto second = (*group)->require_child<ButtonWidget>("5");
    ASSERT_TRUE(first && second);
    EXPECT_EQ((*first)->pressed_offset(), Vec2I(1, 3));
    EXPECT_EQ((*first)->size(), Vec2I(14, 12));
    EXPECT_EQ((*second)->size(), Vec2I(14, 10));
    auto expectImage = [&](ButtonWidget& button, String const& path, Vec2I offset) {
        SCOPED_TRACE(path.utf8());
        auto expected = textures->get().load_texture(path);
        ASSERT_TRUE(expected) << expected.error().what();
        ASSERT_TRUE(renderer.flush());
        auto bounds = button.screen_bound_rect();
        ASSERT_TRUE(button.render(bounds));
        auto const& draws = renderer.immediate_primitives();
        ASSERT_EQ(draws.size(), 1u);
        auto quad = std::get_if<RenderQuad>(&draws.front());
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->texture, *expected);
        auto scale = gui.interface_scale();
        EXPECT_EQ(quad->a.screenCoordinate, Vec2F(bounds.min() + offset) * scale);
        EXPECT_EQ(quad->c.screenCoordinate, Vec2F(bounds.max() - offset) * scale);
        EXPECT_TRUE(button.in_member(bounds.max() - Vec2I(1, 1)));
        EXPECT_FALSE(button.in_member(bounds.max() + Vec2I(1, 1)));
    };
    expectImage(**first, "/child.png", {2, 0});
    expectImage(**second, "/disabled.png", {0, 1});
    ASSERT_TRUE((*second)->check());
    EXPECT_EQ(calls, 1u);
    expectImage(**first, "/disabled.png", {0, 2});
    expectImage(**second, "/group.png", {3, 0});

    auto transparent = ButtonWidget::create(gui);
    ASSERT_TRUE(transparent);
    auto& button = **transparent;
    button.set_size({17, 13});
    button.set_invisible(true);
    button.disable();
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(button.render(button.screen_bound_rect()));
    EXPECT_TRUE(renderer.immediate_primitives().empty());
    button.set_text("X");
    button.set_font_color_disabled(Color::rgb(73, 119, 199));
    ASSERT_TRUE(button.render(button.screen_bound_rect()));
    EXPECT_FALSE(renderer.immediate_primitives().empty());
    ASSERT_TRUE(renderer.flush());

    auto panel = std::make_shared<Widget>(gui);
    reader.register_callback("spin.down",
                             [](Widget&) -> std::expected<void, StarException> { return {}; });
    reader.register_callback("spin.up",
                             [](Widget&) -> std::expected<void, StarException> { return {}; });
    auto layout = Json::parse(R"({
        "spin":{"type":"spinner","leftBase":"/base.png","leftHover":"/hover.png",
                "rightBase":"/group.png","rightHover":"/group.png","upOffset":18},
        "options":{"type":"button","base":"/base.png","hover":null,"textAlign":null,
                   "disabledImage":"/disabled.png","baseImageChecked":"/group.png",
                   "disabledImageChecked":"/child.png","checkable":true,"checked":true,
                   "disabled":true,"sustainCallbackOnDownHold":true,"pressedOffset":[4,2]},
        "nested":{"type":"widget","children":{
            "action":{"type":"button","callback":"options","invisible":true,"base":false,
                      "caption":"Action","rect":[2,3,22,13],"text":"not a caption","selected":true}
        }}
    })");
    ASSERT_TRUE(layout);
    auto constructed = reader.construct(*layout, *panel);
    ASSERT_TRUE(constructed) << constructed.error().what();
    auto ordinary = panel->require_child<ButtonWidget>("options");
    ASSERT_TRUE(ordinary);
    EXPECT_TRUE((*ordinary)->is_checkable());
    EXPECT_TRUE((*ordinary)->is_checked());
    EXPECT_TRUE((*ordinary)->sustain_callback_on_down_hold());
    EXPECT_EQ((*ordinary)->pressed_offset(), Vec2I(4, 2));
    EXPECT_EQ((*ordinary)->size(), Vec2I(14, 12));
    expectImage(**ordinary, "/child.png", {2, 0});
    auto nested = panel->require_child<Widget>("nested");
    ASSERT_TRUE(nested);
    auto action = (*nested)->require_child<ButtonWidget>("action");
    ASSERT_TRUE(action);
    EXPECT_EQ((*action)->get_text(), "Action");
    EXPECT_FALSE((*action)->is_checked());
    EXPECT_EQ((*action)->size(), Vec2I(20, 10));
    EXPECT_EQ((*action)->position(), Vec2I(2, 3));
    auto spin = panel->require_child<Widget>("spin");
    ASSERT_TRUE(spin);
    auto down = (*spin)->require_child<ButtonWidget>("down");
    auto up = (*spin)->require_child<ButtonWidget>("up");
    ASSERT_TRUE(down && up);
    EXPECT_EQ((*up)->position() - (*down)->position(), Vec2I(18, 0));
    expectImage(**down, "/base.png", {});
    expectImage(**up, "/group.png", {});
    ASSERT_TRUE(renderer.flush());

    for (auto key :
         {"caption", "pressedOffset", "textOffset", "checkable", "sustainCallbackOnDownHold",
          "checked", "fontSize", "fontDirectives", "fontColor", "fontColorDisabled", "disabled"}) {
        SCOPED_TRACE(key);
        JsonObject bad{{"type", "button"}, {"invisible", true}};
        bad.set(String(std::string_view(key)), Json());
        auto invalid = reader.make_single("options", bad);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    }
    auto misaligned = reader.make_single("options", JsonObject{{"type", "button"},
                                                               {"invisible", true},
                                                               {"textAlign", "middle"}});
    ASSERT_FALSE(misaligned);
    EXPECT_TRUE(misaligned.error().is<WidgetParserException>());
    constexpr std::int64_t MAX_FONT_SIZE = std::numeric_limits<int>::max();
    for (auto size : {std::int64_t(-1), std::int64_t(0), MAX_FONT_SIZE, MAX_FONT_SIZE + 1}) {
        SCOPED_TRACE(size);
        auto single = reader.make_single("options", JsonObject{{"type", "button"},
                                                               {"invisible", true},
                                                               {"fontSize", size}});
        auto radio =
            reader.make_single("options",
                               JsonObject{{"type", "radioGroup"},
                                          {"buttons", JsonArray{JsonObject{{"fontSize", size}}}}});
        if (size == 0 || size == MAX_FONT_SIZE) {
            EXPECT_TRUE(single);
            EXPECT_TRUE(radio);
        } else {
            ASSERT_FALSE(single);
            ASSERT_FALSE(radio);
            EXPECT_TRUE(single.error().is<WidgetParserException>());
            EXPECT_TRUE(radio.error().is<WidgetParserException>());
        }
    }

    auto parseButton = [&](JsonObject button) {
        return reader.make_single("options", JsonObject{{"type", "radioGroup"},
                                                        {"buttons", JsonArray{std::move(button)}}});
    };
    for (auto id : {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
        auto valid = parseButton({{"id", id}});
        ASSERT_TRUE(valid) << valid.error().what();
        EXPECT_TRUE((*valid)->require_child<ButtonWidget>(Star::to_string(id)));
    }
    for (auto id : {std::int64_t(std::numeric_limits<int>::min()) - 1,
                    std::int64_t(std::numeric_limits<int>::max()) + 1}) {
        auto invalid = parseButton({{"id", id}});
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(std::string_view(invalid.error().what()).contains("out of range"));
    }
    JsonObject last{{"id", std::numeric_limits<int>::max()}, {"selected", true}};
    auto overflow = reader.make_single("options", JsonObject{{"type", "radioGroup"},
                                                             {"buttons", JsonArray{last, last}}});
    ASSERT_FALSE(overflow);
    EXPECT_TRUE(overflow.error().is<GuiException>()) << overflow.error().what();
    for (auto const& bad : {JsonObject{{"disabledImageChecked", false}},
                            JsonObject{{"fontSize", Json()}}, JsonObject{{"text", Json()}}}) {
        auto invalid = parseButton(bad);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    }
    EXPECT_EQ(calls, 1u);

    // Reload can expose an entirely new portion of a button. An explicit layout
    // remains fixed even when it happened to match the previous natural size.
    (*first)->set_checked(true);
    (*second)->set_size((*second)->size());
    ASSERT_TRUE(icon("child.png", {20, 18}, {0, 0, 255, 255}));
    ASSERT_TRUE(icon("group.png", {20, 18}, {0, 255, 0, 255}));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(renderer.flush());
    RectI const newlyVisible(16, 13, 20, 18);
    ASSERT_TRUE((*first)->render(newlyVisible));
    EXPECT_EQ((*first)->size(), Vec2I(20, 18));
    EXPECT_TRUE((*first)->in_member({19, 17}));
    auto const& draws = renderer.immediate_primitives();
    ASSERT_EQ(draws.size(), 1u);
    auto enlarged = std::get_if<RenderQuad>(&draws.front());
    ASSERT_TRUE(enlarged && enlarged->texture);
    EXPECT_EQ(enlarged->texture->size(), Vec2U(20, 18));
    EXPECT_EQ(enlarged->a.screenCoordinate, Vec2F(0, 0));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*second)->render((*second)->screen_bound_rect()));
    EXPECT_EQ((*second)->size(), Vec2I(14, 10));
    EXPECT_FALSE((*second)->in_member({39, 17}));
    ASSERT_EQ(draws.size(), 1u);
    auto fixed = std::get_if<RenderQuad>(&draws.front());
    ASSERT_TRUE(fixed);
    EXPECT_EQ(fixed->a.screenCoordinate, Vec2F(20, 0) * gui.interface_scale());

    button.set_text("");
    button.set_invisible(false);
    ASSERT_TRUE(button.set_images("/base.png", "", "", "/base.png"));
    button.set_size({32, 24});
    ASSERT_TRUE(button.set_images("/base.png", "", "", "/base.png"));
    EXPECT_EQ(button.size(), Vec2I(6, 4));
    ASSERT_TRUE(button.set_images("/base.png", "/child.png", "", "/base.png"));
    EXPECT_EQ(button.size(), Vec2I(20, 18));
    ASSERT_TRUE(button.set_checked_images("/group.png", "", "", "/group.png"));
    ASSERT_TRUE(button.set_images("/base.png", "", "", "/base.png"));
    EXPECT_EQ(button.size(), Vec2I(20, 18));
    ASSERT_TRUE(button.set_checked_images(""));
    EXPECT_EQ(button.size(), Vec2I(6, 4));

    button.set_invisible(true);
    button.set_size({32, 24});
    ASSERT_TRUE(button.set_images("", "/hover.png"));
    ASSERT_TRUE(renderer.flush());
    button.set_overlay_image("/base.png");
    ASSERT_TRUE(button.render(button.screen_bound_rect()));
    EXPECT_EQ(draws.size(), 1u);
    EXPECT_TRUE(button.in_member({31, 23}));
    button.set_overlay_image();
    button.set_invisible(false);

    // A literal disabled path and a generated one may initially be identical.
    // Only the latter should follow changes in the default suffix.
    auto patch = File::relative_to(overlay, "interface.config.patch");
    ASSERT_TRUE(File::write_file(String(R"({"disabledButton":""})"), patch));
    ASSERT_TRUE(root.reload());
    ASSERT_TRUE(button.set_images("/base.png", "", "", "/base.png"));
    ASSERT_TRUE(button.set_checked_images("/base.png"));
    ASSERT_TRUE(File::write_file(String(R"({"disabledButton":false})"), patch));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(renderer.flush());
    EXPECT_FALSE(button.set_images("/child.png"));
    EXPECT_FALSE(button.render(button.screen_bound_rect()));
    EXPECT_FALSE(button.render(button.screen_bound_rect()));
    EXPECT_EQ(button.size(), Vec2I(6, 4));
    EXPECT_TRUE(draws.empty());
    ASSERT_TRUE(File::write_file(String(R"({"disabledButton":"?border=2;ffffff"})"), patch));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE(button.render(RectI(0, 0, 10, 8)));
    EXPECT_EQ(button.size(), Vec2I(10, 8));
    expectImage(button, "/base.png", {2, 2});
    button.set_checked(true);
    expectImage(button, "/base.png?border=2;ffffff", {0, 0});

    // Replacement groups still have distinct identities within a publication.
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(icon("base.png", {8, 6}, {255, 255, 255, 255}));
    ASSERT_TRUE(root.hot_reload());
    auto const previousRevision = textures->get().revision();
    ASSERT_TRUE(gui.render_init(application.renderer()));
    textures = gui.asset_texture_group();
    ASSERT_TRUE(textures);
    EXPECT_NE(textures->get().revision(), previousRevision);
    ASSERT_TRUE(button.render(RectI(0, 0, 12, 10)));
    EXPECT_EQ(button.size(), Vec2I(12, 10));
    expectImage(button, "/base.png?border=2;ffffff", {0, 0});

    // Defaults belong to this construction only. Empty groups don't require them.
    ASSERT_TRUE(File::write_file(String(R"({"buttonPressedOffset":false})"),
                                 File::relative_to(overlay, "interface.config.patch")));
    ASSERT_TRUE(root.reload());
    EXPECT_TRUE(reader.make_single("options",
                                   JsonObject{{"type", "radioGroup"}, {"buttons", JsonArray{}}}));
    EXPECT_FALSE(parseButton({}));
}

const GameTestRegistration RADIO_IMAGES("ButtonGroup", "RadioImagesAndIds", [](GameTest& fixture) {
    run_surface_scenario(fixture, exercise_radio_images);
});

TEST(ScrollAreaRepeat, HoldDistanceDoesNotDependOnRenderRate) {
    using namespace std::chrono;
    auto const start = steady_clock::time_point{};
    Vec2I const down{0, -1};
    for (auto hz : {30, 60, 144, 240}) {
        SCOPED_TRACE(hz);
        ScrollArea::ButtonRepeat repeat;
        Vec2I offset = repeat.advance(down, 1, 7, start);
        EXPECT_EQ(offset, Vec2I(0, -7));
        for (int frame = 1; frame <= hz; ++frame)
            offset += repeat.advance(down, 1, 7, start + microseconds(1000000 * frame / hz));
        EXPECT_EQ(offset, Vec2I(0, -77));
        EXPECT_EQ(repeat.advance(down, 1, 7, start + seconds(4)), Vec2I(0, -7));
    }

    ScrollArea::ButtonRepeat repeat;
    EXPECT_EQ(repeat.advance(down, 1, 7, start), Vec2I(0, -7));
    EXPECT_EQ(repeat.advance(down, 1, 7, start + milliseconds(14)), Vec2I());
    EXPECT_EQ(repeat.advance(down, 2, 7, start + milliseconds(15)), Vec2I(0, -7));
    EXPECT_EQ(repeat.advance(down, 2, 7, start + milliseconds(16)), Vec2I());
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(16)), Vec2I(7, 0));
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(30)), Vec2I());
    EXPECT_EQ(repeat.advance({1, 0}, 2, 7, start + milliseconds(31)), Vec2I(1, 0));
}

void exercise_scroll_buttons(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(String(R"({"scrollArea":{"buttonAdvance":7}})"),
                                 File::relative_to(overlay, "interface.config.patch")));
    auto icon = [&](String const& name, Vec2U size) {
        Buffer png;
        return Image::filled(size, {255, 255, 255, 255}).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, name));
    };
    ASSERT_TRUE(icon("tab.png", {10, 6}));
    ASSERT_TRUE(icon("selected.png", {8, 12}));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "scroll.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context);
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    GuiReader reader(**context);
    auto scroll = reader.make_single("scroll", JsonObject{{"type", "scrollArea"},
                                                          {"size", JsonArray{100, 80}},
                                                          {"horizontalScroll", true}});
    ASSERT_TRUE(scroll) << scroll.error().what();
    auto area = as<ScrollArea>(*scroll);
    ASSERT_TRUE(area);
    auto content = std::make_shared<Widget>(**context);
    content->set_size({300, 300});
    ASSERT_TRUE(area->add_child("content", content));
    auto up = area->require_child<ButtonWidget>("vScrollBar.forward");
    auto down = area->require_child<ButtonWidget>("vScrollBar.backward");
    auto right = area->require_child<ButtonWidget>("hScrollBar.forward");
    ASSERT_TRUE(up && down && right);
    auto click = [](ButtonWidget& button) {
        return button.set_pressed(true).and_then([&] { return button.set_pressed(false); });
    };
    // A click may finish between renders. Consecutive clicks must not share a timer.
    ASSERT_TRUE(click(**up));
    ASSERT_TRUE(click(**up));
    ASSERT_TRUE(click(**right));
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 14));
    ASSERT_TRUE((*down)->set_pressed(true));
    ASSERT_TRUE(area->render(area->screen_bound_rect()));
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 7));
    ASSERT_TRUE(area->cancel_pointer_input());
    ASSERT_TRUE(area->render(area->screen_bound_rect()));
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 7));
    ASSERT_TRUE(click(**down));
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 0));
    ASSERT_TRUE((*up)->set_pressed(true));
    ASSERT_TRUE(area->render(area->screen_bound_rect()));
    ASSERT_TRUE((*up)->mouse_out());
    ASSERT_TRUE(click(**up));
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 14));

    // Replacing the native callback keeps the per-render and release contract.
    int calls = 0;
    (*right)->set_callback([&](Widget&) -> std::expected<void, StarException> {
        ++calls;
        return {};
    });
    ASSERT_TRUE((*right)->set_pressed(true));
    ASSERT_TRUE(area->render(area->screen_bound_rect()));
    ASSERT_TRUE(area->render(area->screen_bound_rect()));
    EXPECT_EQ(calls, 2);
    ASSERT_TRUE((*right)->set_pressed(false));
    EXPECT_EQ(calls, 3);
    EXPECT_EQ(area->scroll_offset(), Vec2I(7, 14));

    auto spec = Json::parse(R"({
        "type":"tabSet","size":[60,30],"tabButtonBaseImage":"/tab.png",
        "tabButtonSpacing":[2,3],
        "tabButtonHoverImage":"/tab.png","tabButtonBaseImageSelected":"/selected.png",
        "tabs":[{"tabName":"first","tabTitle":"","children":{}},
                {"tabName":"second","tabTitle":"","children":{}}]
    })");
    ASSERT_TRUE(spec);
    auto tabs = reader.make_single("pages", *spec);
    ASSERT_TRUE(tabs) << tabs.error().what();
    auto first = (*tabs)->require_child<ButtonWidget>("tabBar.0");
    auto second = (*tabs)->require_child<ButtonWidget>("tabBar.1");
    ASSERT_TRUE(first && second);
    EXPECT_EQ((*first)->size(), Vec2I(10, 12));
    EXPECT_TRUE((*first)->is_checked());
    ASSERT_TRUE(click(**second));
    EXPECT_FALSE((*first)->is_checked());
    EXPECT_TRUE((*second)->is_checked());
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto selected = textures->get().load_texture("/selected.png");
    ASSERT_TRUE(selected);
    auto& renderer = *application.renderer();
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*second)->render((*second)->screen_bound_rect()));
    auto const& draws = renderer.immediate_primitives();
    ASSERT_EQ(draws.size(), 1u);
    auto quad = std::get_if<RenderQuad>(&draws.front());
    ASSERT_TRUE(quad);
    EXPECT_EQ(quad->texture, *selected);

    auto bar = (*tabs)->require_child("tabBar");
    auto pages = (*tabs)->require_child("tabs");
    ASSERT_TRUE(bar && pages);
    (*tabs)->set_size({22, 5});
    EXPECT_EQ((*tabs)->size(), Vec2I(22, 12));
    EXPECT_EQ((*bar)->position(), Vec2I());
    EXPECT_EQ((*pages)->size(), Vec2I(22, 0));
    (*tabs)->set_size({21, 5});
    ASSERT_TRUE((*tabs)->update(0));
    EXPECT_EQ((*tabs)->size(), Vec2I(21, 27));
    EXPECT_EQ((*bar)->size(), Vec2I(21, 27));
    EXPECT_EQ((*first)->position(), Vec2I(0, 15));
    EXPECT_EQ((*second)->position(), Vec2I());
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*tabs)->render(RectI(0, 1, 21, 10)));
    ASSERT_EQ(draws.size(), 1u);
    quad = std::get_if<RenderQuad>(&draws.front());
    ASSERT_TRUE(quad);
    EXPECT_EQ(quad->texture, *selected);
    EXPECT_TRUE((*second)->in_member({3, 4}));

    (*tabs)->set_size({22, 20});
    ASSERT_TRUE((*tabs)->update(0));
    EXPECT_EQ((*tabs)->size(), Vec2I(22, 20));
    EXPECT_EQ((*second)->position(), Vec2I(12, 0));
    EXPECT_EQ((*bar)->position(), Vec2I(0, 8));
    EXPECT_EQ((*pages)->size(), Vec2I(22, 8));

    // No update between reload and draw. Only the newly exposed upper row
    // intersects the clip, which is entirely above the old parent bounds.
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(icon("selected.png", {12, 16}));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE((*tabs)->render(RectI(0, 21, 22, 35)));
    EXPECT_EQ(draws.size(), 1u);
    EXPECT_EQ((*tabs)->size(), Vec2I(22, 35));
    EXPECT_EQ((*bar)->size(), Vec2I(22, 35));
    EXPECT_EQ((*bar)->position(), Vec2I());
    EXPECT_EQ((*pages)->size(), Vec2I(22, 0));
    EXPECT_EQ((*first)->size(), Vec2I(12, 16));
    EXPECT_EQ((*second)->size(), Vec2I(12, 16));
    EXPECT_EQ((*first)->position(), Vec2I(0, 19));
    EXPECT_EQ((*second)->position(), Vec2I());
    EXPECT_TRUE((*first)->in_member({3, 25}));

    (*first)->set_size({7, 11});
    auto patch = File::relative_to(overlay, "interface.config.patch");
    ASSERT_TRUE(File::write_file(String(R"({"disabledButton":false})"), patch));
    ASSERT_TRUE(root.hot_reload());
    EXPECT_FALSE((*tabs)->update(0));
    EXPECT_FALSE((*tabs)->render((*tabs)->screen_bound_rect()));
    ASSERT_TRUE(File::write_file(String(R"({"disabledButton":""})"), patch));
    ASSERT_TRUE(icon("selected.png", {8, 7}));
    ASSERT_TRUE(root.hot_reload());
    ASSERT_TRUE((*tabs)->update(0));
    EXPECT_EQ((*first)->size(), Vec2I(7, 11));
    EXPECT_EQ((*second)->size(), Vec2I(10, 7));
    EXPECT_EQ((*second)->position(), Vec2I(9, 4));
    EXPECT_EQ((*tabs)->size(), Vec2I(22, 20));
    EXPECT_EQ((*bar)->size(), Vec2I(22, 11));
    EXPECT_EQ((*bar)->position(), Vec2I(0, 9));
    EXPECT_EQ((*pages)->size(), Vec2I(22, 9));

    auto control = as<TabSetWidget>(*tabs);
    ASSERT_TRUE(control);
    (*first)->set_size({15, 11});
    ASSERT_TRUE(control->render(RectI(0, 0, 60, 50)));
    EXPECT_EQ((*second)->position(), Vec2I());
    EXPECT_EQ((*first)->position(), Vec2I(0, 10));
    int notifications{};
    control->set_callback([&](Widget&) -> std::expected<void, StarException> {
        ++notifications;
        control->set_callback({});
        return control->tab_select(1);
    });
    ASSERT_TRUE(click(**second));
    EXPECT_TRUE((*second)->is_checked());
    EXPECT_EQ(notifications, 0);
    ASSERT_TRUE(click(**first));
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(control->selected_tab(), 1u);
    EXPECT_TRUE((*second)->is_checked());
    ASSERT_TRUE((*bar)->remove_child_at(0));
    ASSERT_TRUE((*bar)->add_child_at("0", std::make_shared<Widget>(**context), 0));
    EXPECT_FALSE(control->tab_select(0));
    EXPECT_FALSE(click(**first));
    EXPECT_EQ(control->selected_tab(), 1u);
    auto current = (*pages)->require_child("second");
    ASSERT_TRUE(current && (*current)->visibility());
}

const GameTestRegistration SCROLL_BUTTONS("ScrollArea", "IndependentClicksCancellationAndTabImages",
                                          [](GameTest& fixture) {
                                              run_surface_scenario(fixture,
                                                                   exercise_scroll_buttons);
                                          });

void exercise_scroll_geometry(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto parent = std::make_shared<Widget>(**context);
    parent->set_position({21, 23});
    parent->set_size({130, 110});
    GuiReader reader(**context);
    auto scroll = reader.make_single("scroll", JsonObject{{"type", "scrollArea"},
                                                          {"size", JsonArray{100, 80}},
                                                          {"horizontalScroll", true}});
    ASSERT_TRUE(scroll) << scroll.error().what();
    auto area = as<ScrollArea>(*scroll);
    ASSERT_TRUE(area);
    area->set_position({7, 11});
    ASSERT_TRUE(parent->add_child("scroll", area));
    auto draw = [&] { return parent->render(parent->screen_bound_rect()); };
    auto expectEmpty = [&] {
        ASSERT_TRUE(area->update(0));
        EXPECT_EQ(area->content_size(), Vec2I());
        EXPECT_EQ(area->max_scroll_position(), Vec2I());
        EXPECT_EQ(area->scroll_offset(), Vec2I());
        ASSERT_TRUE(draw());
    };
    expectEmpty();

    auto content = std::make_shared<Widget>(**context);
    content->set_position({17, -4});
    content->set_size({300, 299});
    ASSERT_TRUE(area->add_child("content", content));
    ASSERT_TRUE(area->update(0));
    EXPECT_EQ(area->content_size(), Vec2I(300, 300));
    EXPECT_EQ(area->area_size(), Vec2I(91, 71));

    // Lua measures overflow against the full widget, not the inset content viewport.
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine) << engine.error().what();
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua) << lua.error().what();
    auto callbacks = lua_bindings::make_widget_callbacks(**context, *parent);
    ASSERT_TRUE(callbacks) << callbacks.error().what();
    ASSERT_TRUE(lua->set_callbacks("widget", *callbacks));
    auto maximum = lua->eval<bool>(R"LUA(
        local p = widget.getMaxScrollPosition("scroll")
        return p[1] == 200 and p[2] == 220
    )LUA");
    ASSERT_TRUE(maximum) << maximum.error().what();
    EXPECT_TRUE(*maximum);

    auto place = [&](Vec2I offset) {
        area->set_scroll_offset(offset);
        return draw();
    };
    Vec2I const middle{73, 113};
    auto extremes = lua->eval<bool>(R"LUA(
        widget.setScrollOffset("scroll", {-2147483648, 2147483647})
        widget.setScrollOffset("scroll", {2147483647, -2147483648})
        local p = widget.getScrollOffset("scroll")
        return p[1] == 2147483647 and p[2] == -2147483648
    )LUA");
    ASSERT_TRUE(extremes) << extremes.error().what();
    EXPECT_TRUE(*extremes);
    area->scroll_area_by({1, -1});
    EXPECT_EQ(area->scroll_offset(),
              Vec2I(std::numeric_limits<int>::max(), std::numeric_limits<int>::min()));
    ASSERT_TRUE(area->update(0));
    EXPECT_EQ(area->scroll_offset(), Vec2I(200, 0));
    EXPECT_EQ(area->send_event(TextInputEvent{"text"}), false);
    ASSERT_TRUE(place(middle));
    auto origin = area->screen_position();
    EXPECT_TRUE(content->in_member(origin + Vec2I(90, 10)));
    EXPECT_FALSE(content->in_member(origin + Vec2I(90, 8)));
    EXPECT_FALSE(content->in_member(origin + Vec2I(92, 10)));
    // A tighter ancestor clip must neither reopen the bottom nor lose another bar at right.
    ASSERT_TRUE(parent->render(RectI::with_size(origin + Vec2I(8, 22), {69, 34})));
    EXPECT_TRUE(content->in_member(origin + Vec2I(75, 24)));
    EXPECT_FALSE(content->in_member(origin + Vec2I(40, 20)));
    EXPECT_FALSE(content->in_member(origin + Vec2I(79, 24)));
    ASSERT_TRUE(content->hide());
    expectEmpty();
    ASSERT_TRUE(content->show());

    auto pixel = [&](Vec2I point) {
        return (Vec2F(point) + Vec2F(0.25f, 0.25f)) * (*context)->interface_scale();
    };
    auto drag = [&](bool vertical, bool dual, bool tiny) {
        SCOPED_TRACE(testing::Message()
                     << "vertical=" << vertical << " dual=" << dual << " tiny=" << tiny);
        auto axis = vertical ? 1u : 0u;
        area->set_horizontal_scroll(dual || !vertical);
        area->set_vertical_scroll(dual || vertical);
        area->set_size(tiny ? Vec2I(18, 27) : Vec2I(100, 80));
        ASSERT_TRUE(area->update(0));
        auto thumb =
            area->require_child<ScrollThumb>(vertical ? "vScrollBar.thumb" : "hScrollBar.thumb");
        ASSERT_TRUE(thumb);
        auto center = [&] { return (*thumb)->screen_bound_rect().center(); };
        // Use the rendered endpoints, not a second copy of the track arithmetic.
        auto low = middle;
        low[axis] = 0;
        auto high = middle;
        high[axis] = area->max_scroll_position()[axis];
        ASSERT_TRUE(place(low));
        auto first = center();
        ASSERT_TRUE(place(high));
        auto last = center();
        ASSERT_TRUE(place(middle));
        auto grip = center();
        if (!tiny && dual) {
            EXPECT_EQ(area->get_child_at(grip), *thumb);
            auto const left = MouseButtonDownEvent{MouseButton::Left, pixel(grip)};
            ASSERT_EQ(area->send_event(MouseButtonDownEvent{MouseButton::Right, pixel(grip)}),
                      true);
            EXPECT_FALSE((*thumb)->is_pressed());
            ASSERT_EQ(area->send_event(left), true);
            ASSERT_EQ(area->send_event(MouseButtonUpEvent{MouseButton::Right, pixel(grip)}), true);
            EXPECT_TRUE((*thumb)->is_pressed());
            if (vertical)
                area->set_vertical_scroll(false);
            else
                area->set_horizontal_scroll(false);
            EXPECT_FALSE((*thumb)->is_pressed());
            EXPECT_EQ(area->has_focus(), false);
            area->set_horizontal_scroll(true);
            area->set_vertical_scroll(true);
            ASSERT_EQ(area->send_event(left), true);
            ASSERT_TRUE((*thumb)->mouse_over());
            ASSERT_TRUE(area->hide());
            ASSERT_TRUE(area->show());
            EXPECT_FALSE((*thumb)->is_hovered());
            EXPECT_FALSE((*thumb)->is_pressed());
            ASSERT_TRUE(draw());
        }
        auto move = [&](Vec2I point) { return area->send_event(MouseMoveEvent{{}, pixel(point)}); };
        ASSERT_EQ(area->send_event(MouseButtonDownEvent{MouseButton::Left, pixel(grip)}), true);
        ASSERT_TRUE((*thumb)->is_pressed());
        ASSERT_EQ(move(grip), true);
        EXPECT_EQ(area->scroll_offset(), middle);
        if (tiny) {
            EXPECT_EQ(first, last);
            ++last[axis];
            ASSERT_EQ(move(last), true);
            EXPECT_EQ(area->scroll_offset(), middle);
        } else {
            ASSERT_LT(first[axis], grip[axis]);
            ASSERT_LT(grip[axis], last[axis]);
            ASSERT_EQ(move(first), true);
            EXPECT_EQ(area->scroll_offset(), low);
            ASSERT_TRUE(draw());
            EXPECT_EQ(center(), first);
            auto nearEnd = last;
            --nearEnd[axis];
            ASSERT_EQ(move(nearEnd), true);
            EXPECT_GT(area->scroll_offset()[axis], 0);
            EXPECT_LT(area->scroll_offset()[axis], high[axis]);
            ASSERT_EQ(move(last), true);
            EXPECT_EQ(area->scroll_offset(), high);
            ASSERT_TRUE(draw());
            EXPECT_EQ(center(), last);
        }
        ASSERT_EQ(area->send_event(MouseButtonUpEvent{MouseButton::Left, pixel(last)}), true);
        EXPECT_FALSE((*thumb)->is_pressed());
    };
    for (bool vertical : {false, true}) {
        drag(vertical, false, false);
        drag(vertical, true, false);
        drag(vertical, true, true);
    }
    area->set_size({100, 80});
    PaneManager manager(**context);
    auto pane = Pane::create(**context);
    auto modal = Pane::create(**context);
    ASSERT_TRUE(pane && modal);
    (*pane)->set_anchor(PaneAnchor::BottomLeft);
    (*pane)->set_size({160, 160});
    ASSERT_TRUE((*pane)->add_child("scroll", area));
    ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *pane));
    ASSERT_TRUE((*pane)->render((*pane)->screen_bound_rect()));
    auto thumb = area->require_child<ScrollThumb>("vScrollBar.thumb");
    ASSERT_TRUE(thumb);
    auto const grip = pixel((*thumb)->screen_bound_rect().center());
    ASSERT_EQ(manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, grip}), true);
    ASSERT_TRUE((*thumb)->is_pressed());
    ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, *modal));
    EXPECT_FALSE((*thumb)->is_pressed());
    EXPECT_EQ(area->has_focus(), false);
    ASSERT_TRUE((*modal)->hide());
    ASSERT_EQ(manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, grip}), true);
    ASSERT_TRUE((*thumb)->is_pressed());
    ASSERT_TRUE(parent->add_child("scroll", area));
    EXPECT_FALSE((*thumb)->is_pressed());
    EXPECT_EQ(area->has_focus(), false);
    ASSERT_TRUE(manager.dismiss_all_panes());
    area->set_size({5, 7});
    EXPECT_EQ(area->area_size(), Vec2I());
    ASSERT_TRUE(draw());
}

const GameTestRegistration
    SCROLL_GEOMETRY("ScrollArea", "ContentClipLuaRangeAndThumbDragging", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_scroll_geometry);
    });

const GameTestRegistration
    GUI_READER_COMMANDS("GuiReader", "PaneCommandsValidateBeforeMutation", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane) << pane.error().what();
        GuiReader reader(**context);
        ASSERT_TRUE(reader.construct(JsonObject{{"caption", JsonObject{{"type", "title"},
                                                                       {"title", "Original"}}}},
                                     **pane));
        (*pane)->set_anchor(PaneAnchor::TopRight);
        (*pane)->set_anchor_offset({5, -7});
        JsonObject feature{{"type", "panefeature"}, {"offset", JsonArray{2, 3}}};
        auto invalid = feature;
        invalid.set("positionLocked", JsonArray{});
        EXPECT_FALSE(reader.make_single("badLock", invalid));
        invalid = feature;
        invalid.set("offset", JsonArray{2});
        EXPECT_FALSE(reader.make_single("badOffset", invalid));
        for (auto const& command : {feature, JsonObject{{"type", "title"}, {"title", "Nested"}},
                                    JsonObject{{"type", "background"}}}) {
            auto result =
                reader.make_single("caption", JsonObject{{"type", "title"}, {"icon", command}});
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().is<WidgetParserException>());
        }
        EXPECT_EQ((*pane)->anchor(), PaneAnchor::TopRight);
        EXPECT_EQ((*pane)->anchor_offset(), (Vec2I{5, -7}));
        EXPECT_EQ((*pane)->title(), String("Original"));
        ASSERT_TRUE(reader.make_single("feature", feature));
        EXPECT_EQ((*pane)->anchor(), PaneAnchor::None);
        EXPECT_EQ((*pane)->anchor_offset(), (Vec2I{2, 3}));

        WidgetParser parser(**context);
        auto unsupported = parser.make_single("feature", feature);
        ASSERT_FALSE(unsupported);
        EXPECT_TRUE(unsupported.error().is<WidgetParserException>());
    });

const GameTestRegistration VERTICAL_JSON(
    "VerticalLayout", "JsonStacksInReverseOrderWithNegativeSpacing", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        auto children = Json::parse(R"({
            "first":{"type":"widget","zlevel":0,"size":[5,4]},
            "hidden":{"type":"widget","zlevel":1,"size":[9,6],"visible":false},
            "last":{"type":"widget","zlevel":2,"size":[3,5]}
        })");
        ASSERT_TRUE(children);
        JsonObject spec{{"type", "layout"}, {"layoutType", "vertical"}, {"spacing", -1},
                        {"hAnchor", "mid"}, {"vAnchor", "mid"},         {"children", *children}};
        for (bool down : {false, true}) {
            SCOPED_TRACE(down);
            if (down)
                spec.set("fillDown", true);
            auto column = reader.make_single("column", spec);
            ASSERT_TRUE(column) << column.error().what();
            auto first = (*column)->require_child("first");
            auto hidden = (*column)->require_child("hidden");
            auto last = (*column)->require_child("last");
            ASSERT_TRUE(first && hidden && last);
            EXPECT_FALSE((*hidden)->visibility());
            EXPECT_EQ((*column)->relative_bound_rect(), RectI(-4, -6, 5, 7));
            EXPECT_EQ((*last)->relative_position(), Vec2I(-1, down ? 2 : -6));
            EXPECT_EQ((*hidden)->relative_position(), Vec2I(-4, down ? -3 : -2));
            EXPECT_EQ((*first)->relative_position(), Vec2I(-2, down ? -6 : 3));
        }
        constexpr std::int64_t MAX = std::numeric_limits<int>::max();
        for (auto spacing : {MAX + 1, -MAX - 2}) {
            spec.set("spacing", spacing);
            EXPECT_FALSE(reader.make_single("column", spec));
        }
    });

const GameTestRegistration
    VERTICAL_EXTENT("VerticalLayout", "ReversedOverlapAndSameSizeReplacement",
                    [](GameTest& fixture) {
                        auto context = text_editor_context(fixture);
                        ASSERT_TRUE(context);
                        VerticalLayoutConfig config;
                        config.verticalSpacing = -15;
                        VerticalLayout column(**context, config);
                        auto first = std::make_shared<Widget>(**context);
                        auto last = std::make_shared<Widget>(**context);
                        first->set_size({8, 10});
                        last->set_size({8, 10});
                        ASSERT_TRUE(column.add_child("first", first));
                        ASSERT_TRUE(column.add_child("last", last));
                        ASSERT_TRUE(column.update(0));
                        EXPECT_EQ(column.local_bound_rect(), RectI(0, -15, 8, 0));
                        EXPECT_EQ(first->relative_position(), Vec2I(0, -15));
                        EXPECT_EQ(last->relative_position(), Vec2I(0, -10));
                        column.set_fill_down(true);
                        ASSERT_TRUE(column.update(0));
                        EXPECT_EQ(first->relative_position(), Vec2I(0, -10));
                        EXPECT_EQ(last->relative_position(), Vec2I(0, -15));
                        ASSERT_TRUE(column.remove_child_at(1));
                        auto replacement = std::make_shared<Widget>(**context);
                        replacement->set_size(last->size());
                        ASSERT_TRUE(column.add_child("replacement", replacement));
                        ASSERT_TRUE(column.update(0));
                        EXPECT_EQ(replacement->relative_position(), Vec2I(0, -15));
                        first->set_position({4, 3});
                        ASSERT_TRUE(column.update(0));
                        EXPECT_EQ(first->relative_position(), Vec2I(0, -10));
                        column.remove_all_children();
                        ASSERT_TRUE(column.update(0));
                        EXPECT_EQ(column.size(), Vec2I());
                    });

const GameTestRegistration
    FLOW_NESTED_RESIZE("FlowLayout", "NestedResizeOnUpdateRewrapsAndEmptyColumnReleasesRow",
                       [](GameTest& fixture) {
                           auto context = text_editor_context(fixture);
                           ASSERT_TRUE(context);
                           struct GrowingChild final : Widget {
                               using Widget::Widget;
                               int ticks{};
                               std::expected<void, StarException> update(float) override {
                                   if (++ticks == 3)
                                       set_size({7, 6});
                                   return {};
                               }
                           };
                           FlowLayout row(**context);
                           row.set_size({10, 10});
                           row.set_fit_height(true);
                           auto column = std::make_shared<VerticalLayout>(**context);
                           auto child = std::make_shared<GrowingChild>(**context);
                           auto sibling = std::make_shared<Widget>(**context);
                           child->set_size({4, 3});
                           sibling->set_size({5, 2});
                           ASSERT_TRUE(column->add_child("child", child));
                           ASSERT_TRUE(row.add_child("column", column));
                           ASSERT_TRUE(row.add_child("sibling", sibling));
                           ASSERT_TRUE(row.update(0));
                           ASSERT_TRUE(row.update(0));
                           EXPECT_EQ(sibling->relative_position(), Vec2I(4, 1));
                           ASSERT_TRUE(row.update(0));
                           EXPECT_EQ(row.size(), Vec2I(10, 8));
                           EXPECT_EQ(sibling->relative_position(), Vec2I(0, 0));
                           column->remove_all_children();
                           ASSERT_TRUE(row.update(0));
                           EXPECT_EQ(row.size(), Vec2I(10, 2));
                           EXPECT_EQ(row.occupied_height(), 2);
                       });

const GameTestRegistration
    VERTICAL_NESTED("VerticalLayout", "NestedOverflowPreservesPlacementAndRetries",
                    [](GameTest& fixture) {
                        auto context = text_editor_context(fixture);
                        ASSERT_TRUE(context) << context.error().what();
                        GuiReader reader(**context);
                        auto spec = Json::parse(R"({
            "type":"layout","layoutType":"vertical","vAnchor":"bottom","spacing":1,
            "children":{
                "header":{"type":"widget","zlevel":0,"size":[3,2]},
                "inner":{"type":"layout","layoutType":"vertical","zlevel":1,
                         "hAnchor":"right","visible":false,"children":{
                    "cap":{"type":"widget","zlevel":0,"size":[2,3]},
                    "body":{"type":"widget","zlevel":1,"size":[5,4]}
                }}
            }
        })");
                        ASSERT_TRUE(spec);
                        auto outer = reader.make_single("outer", *spec);
                        ASSERT_TRUE(outer) << outer.error().what();
                        auto header = (*outer)->require_child("header");
                        auto inner = (*outer)->require_child("inner");
                        auto body = (*outer)->require_child("inner.body");
                        ASSERT_TRUE(header && inner && body);
                        auto checkOriginal = [&] {
                            EXPECT_EQ((*outer)->size(), Vec2I(5, 10));
                            EXPECT_EQ((*header)->relative_position(), Vec2I(0, 8));
                            EXPECT_EQ((*inner)->size(), Vec2I(5, 7));
                            EXPECT_EQ((*inner)->relative_position(), Vec2I(5, 7));
                            EXPECT_EQ((*body)->relative_position(), Vec2I(-5, -7));
                        };
                        checkOriginal();
                        (*header)->set_size({12, 2});
                        (*body)->set_size({11, std::numeric_limits<int>::max()});
                        auto failed = (*outer)->update(0);
                        ASSERT_FALSE(failed);
                        EXPECT_TRUE(failed.error().is<GuiException>()) << failed.error().what();
                        checkOriginal();

                        (*body)->set_size({7, 6});
                        ASSERT_TRUE((*outer)->update(0));
                        EXPECT_EQ((*outer)->size(), Vec2I(12, 12));
                        EXPECT_EQ((*header)->relative_position(), Vec2I(0, 10));
                        EXPECT_EQ((*inner)->relative_position(), Vec2I(7, 9));
                        EXPECT_EQ((*inner)->relative_bound_rect(), RectI(0, 0, 7, 9));
                        EXPECT_EQ((*body)->relative_position(), Vec2I(-7, -9));
                    });

void exercise_update_mutation(GameTest& fixture, Application const& application) {
    auto config = fixture.root().configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1);
    Widget tree(gui);
    tree.set_size({160, 100});
    auto skipped = std::make_shared<VerticalLayout>(gui);
    auto survivor = std::make_shared<VerticalLayout>(gui);
    auto added = std::make_shared<VerticalLayout>(gui);
    for (auto const& column : {skipped, survivor, added}) {
        auto leaf = std::make_shared<Widget>(gui);
        leaf->set_size({3, 7});
        ASSERT_TRUE(column->add_child("leaf", leaf));
    }

    GuiReader reader(gui);
    reader.register_callback("drag", [&](Widget& self) -> std::expected<void, StarException> {
        EXPECT_TRUE(tree.remove_child(self));
        EXPECT_TRUE(tree.remove_child("skipped"));
        return tree.add_child("added", added);
    });
    {
        auto result = reader.make_single("range", JsonObject{{"type", "slider"},
                                                             {"gridImage", "/assetmissing.png"}});
        ASSERT_TRUE(result) << result.error().what();
        auto bar = as<SliderBarWidget>(*result);
        ASSERT_TRUE(bar);
        auto grid = bar->require_child("grid");
        auto handle = bar->require_child("jog");
        ASSERT_TRUE(grid && handle);
        auto up = bar->require_child("spinner.up");
        ASSERT_TRUE(up && bar->require_child("spinner.down"));
        (*grid)->set_size({100, 10});
        (*up)->set_position({140, 0});
        int calls{};
        bar->set_callback([&](Widget&) -> std::expected<void, StarException> {
            ++calls;
            bar->set_callback({});
            return {};
        });
        ASSERT_TRUE(bar->set_range(50, 150, 7));
        ASSERT_TRUE(bar->set_val(0));
        EXPECT_EQ(calls, 0);
        ASSERT_TRUE(bar->set_val(100));
        EXPECT_EQ(calls, 1);
        auto position = [&] {
            return (*handle)->relative_position()[0] + (*handle)->size()[0] / 2 -
                   (*grid)->relative_position()[0];
        };
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 50);
        ASSERT_TRUE(bar->set_range(50, 250, 7));
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 25);
        ASSERT_TRUE(bar->set_range(-100, 100, 7));
        ASSERT_TRUE(bar->set_val(0));
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 50);
        ASSERT_TRUE(bar->render(tree.screen_bound_rect()));
        Vec2F grip((*handle)->screen_bound_rect().center());
        ASSERT_EQ(bar->send_event(MouseButtonDownEvent{MouseButton::Left, grip}), true);
        ASSERT_TRUE(bar->send_event(MouseButtonUpEvent{MouseButton::Right, grip}));
        EXPECT_EQ(bar->has_focus(), true);
        auto end = grip + Vec2F(25, 0);
        ASSERT_EQ(bar->send_event(MouseMoveEvent{{}, end}), true);
        ASSERT_EQ(bar->send_event(MouseButtonUpEvent{MouseButton::Left, end}), true);
        EXPECT_EQ(bar->val(), 0);
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(bar->val(), 50);
        ASSERT_TRUE(bar->render(tree.screen_bound_rect()));
        grip = Vec2F((*handle)->screen_bound_rect().center());
        ASSERT_EQ(bar->send_event(MouseButtonDownEvent{MouseButton::Left, grip}), true);
        ASSERT_EQ(bar->send_event(MouseMoveEvent{{}, grip - Vec2F(90, 0)}), true);
        bar->set_enabled(false);
        bar->set_enabled(true);
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(bar->val(), 50);
        constexpr int MAX = std::numeric_limits<int>::max();
        ASSERT_TRUE(bar->set_range(std::numeric_limits<int>::min(), MAX, MAX));
        ASSERT_TRUE(bar->set_val(MAX));
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 100);
        ASSERT_TRUE(bar->set_range(MAX, MAX, 0));
        ASSERT_TRUE(bar->set_val(0));
        EXPECT_EQ(bar->val(), MAX);
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 0);
        (*grid)->set_size({0, 10});
        ASSERT_TRUE(bar->update(0));
        EXPECT_EQ(position(), 0);
    }
    auto slider = reader.make_single("drag", JsonObject{{"type", "slider"},
                                                        {"gridImage", "/assetmissing.png"},
                                                        {"showSpinner", false},
                                                        {"position", JsonArray{32, 32}}});
    ASSERT_TRUE(slider) << slider.error().what();
    auto jog = (*slider)->require_child("jog");
    ASSERT_TRUE(jog);
    std::weak_ptr<Widget> lifetime = *slider;
    ASSERT_TRUE(tree.add_child("drag", std::move(*slider)));
    ASSERT_TRUE(tree.update(0));
    ASSERT_TRUE(tree.render(tree.screen_bound_rect()));
    Vec2F const grip((*jog)->screen_bound_rect().center());
    ASSERT_TRUE(tree.send_event(MouseButtonDownEvent{MouseButton::Left, grip}));
    ASSERT_TRUE(tree.send_event(MouseMoveEvent{{}, grip + Vec2F(100, 0)}));

    // The slider applies its drag during update, not when it receives the mouse move.
    ASSERT_TRUE(tree.add_child("skipped", skipped));
    ASSERT_TRUE(tree.add_child("survivor", survivor));
    ASSERT_TRUE(tree.update(0));
    EXPECT_TRUE(lifetime.expired());
    EXPECT_EQ(skipped->size(), Vec2I(0, 0));
    EXPECT_EQ(survivor->size(), Vec2I(3, 7));
    EXPECT_EQ(added->size(), Vec2I(0, 0));
    ASSERT_TRUE(tree.update(0));
    EXPECT_EQ(added->size(), Vec2I(3, 7));
}

const GameTestRegistration WIDGET_UPDATE_MUTATION(
    "Widget", "SliderUpdateSkipsRemovedAndDefersAddedChildren",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_update_mutation); });

const GameTestRegistration FLOW_JSON(
    "FlowLayout", "JsonWrapsByEachRowHeightAndKeepsHiddenChildren", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        JsonObject spec{{"type", "layout"}, {"layoutType", "flow"}, {"size", JsonArray{11, 25}}};
        EXPECT_FALSE(reader.make_single("row", spec));
        spec.set("spacing", JsonArray{2});
        EXPECT_FALSE(reader.make_single("row", spec));
        spec.set("spacing", JsonArray{2, 1});
        auto children = Json::parse(R"({
            "tall":{"type":"widget","zlevel":0,"size":[6,13],"visible":false},
            "fit":{"type":"widget","zlevel":1,"size":[3,4]},
            "middle":{"type":"widget","zlevel":2,"size":[9,4]},
            "last":{"type":"widget","zlevel":3,"size":[4,3]}
        })");
        ASSERT_TRUE(children);
        spec.set("children", *children);
        for (bool wrap : {true, false}) {
            SCOPED_TRACE(wrap);
            if (!wrap)
                spec.set("wrap", false);
            auto layout = reader.make_single("row", spec);
            ASSERT_TRUE(layout) << layout.error().what();
            auto tall = (*layout)->require_child("tall");
            auto fit = (*layout)->require_child("fit");
            auto middle = (*layout)->require_child("middle");
            auto last = (*layout)->require_child("last");
            ASSERT_TRUE(tall && fit && middle && last);
            EXPECT_FALSE((*tall)->visibility());
            EXPECT_EQ((*tall)->relative_position(), Vec2I(0, 12));
            EXPECT_EQ((*fit)->relative_position(), Vec2I(8, 21));
            EXPECT_EQ((*middle)->relative_position(), wrap ? Vec2I(0, 7) : Vec2I(13, 21));
            EXPECT_EQ((*last)->relative_position(), wrap ? Vec2I(0, 3) : Vec2I(24, 22));
        }
        spec.set("wrap", "false");
        auto invalid = reader.make_single("row", spec);
        ASSERT_FALSE(invalid);
        EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
    });

const GameTestRegistration
    FLOW_GEOMETRY("FlowLayout", "OccupiedRowsReorderingAndCoordinateLimits", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        FlowLayout layout(**context);
        layout.set_size({10, 10});
        layout.set_spacing({0, 0});
        auto wide = std::make_shared<Widget>(**context);
        auto narrow = std::make_shared<Widget>(**context);
        wide->set_size({11, 8});
        narrow->set_size({0, 4});
        ASSERT_TRUE(layout.add_child("wide", wide));
        ASSERT_TRUE(layout.add_child("narrow", narrow));
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, 2));
        EXPECT_EQ(narrow->relative_position(), Vec2I(0, -2));

        ASSERT_TRUE(layout.remove_child("wide"));
        ASSERT_TRUE(layout.add_child("wide", wide));
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(narrow->relative_position(), Vec2I(0, 6));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, -2));

        // Both a zero width and a cancelling gap leave an occupied row at x = 0.
        narrow->set_size({4, 4});
        layout.set_spacing({-4, -1});
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, -1));
        layout.set_size({11, 10});
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, 2));
        wide->set_position({7, 9});
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, 2));

        // A wide intermediate offset is harmless if wrapping discards it before placement.
        constexpr int MAX = std::numeric_limits<int>::max();
        layout.set_spacing({MAX, 0});
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(wide->relative_position(), Vec2I(0, -2));
        layout.set_wrapping(false);
        auto horizontal = layout.update(0);
        ASSERT_FALSE(horizontal);
        EXPECT_TRUE(horizontal.error().is<GuiException>()) << horizontal.error().what();
        layout.set_wrapping(true);
        layout.set_spacing({0, MAX});
        auto vertical = layout.update(0);
        ASSERT_FALSE(vertical);
        EXPECT_TRUE(vertical.error().is<GuiException>()) << vertical.error().what();
        layout.remove_all_children();
        ASSERT_TRUE(layout.update(0));
        EXPECT_EQ(layout.size(), Vec2I(11, 10));
    });

const GameTestRegistration
    FLOW_OVERFLOW("FlowLayout", "LateOverflowKeepsPositionsAndOccupiedHeight",
                  [](GameTest& fixture) {
                      auto context = text_editor_context(fixture);
                      ASSERT_TRUE(context) << context.error().what();
                      GuiReader reader(**context);
                      auto spec = Json::parse(R"({
            "type":"layout","layoutType":"flow","size":[20,10],"spacing":[1,1],"wrap":false,
            "children":{
                "first":{"type":"widget","zlevel":0,"size":[3,4]},
                "middle":{"type":"widget","zlevel":1,"size":[4,5]},
                "last":{"type":"widget","zlevel":2,"size":[2,6]}
            }
        })");
                      ASSERT_TRUE(spec);
                      auto row = reader.make_single("row", *spec);
                      ASSERT_TRUE(row) << row.error().what();
                      auto flow = as<FlowLayout>(*row);
                      ASSERT_TRUE(flow);
                      auto first = flow->require_child("first");
                      auto middle = flow->require_child("middle");
                      auto last = flow->require_child("last");
                      ASSERT_TRUE(first && middle && last);
                      (*first)->set_size({7, 8});
                      (*middle)->set_size({std::numeric_limits<int>::max() - 6, 2});
                      auto failed = flow->update(0);
                      ASSERT_FALSE(failed);
                      EXPECT_TRUE(failed.error().is<GuiException>()) << failed.error().what();
                      EXPECT_EQ((*first)->relative_position(), Vec2I(0, 6));
                      EXPECT_EQ((*middle)->relative_position(), Vec2I(4, 5));
                      EXPECT_EQ((*last)->relative_position(), Vec2I(9, 4));
                      EXPECT_EQ(flow->occupied_height(), 6);

                      (*middle)->set_size({1, 2});
                      ASSERT_TRUE(flow->update(0));
                      EXPECT_EQ((*first)->relative_position(), Vec2I(0, 2));
                      EXPECT_EQ((*middle)->relative_position(), Vec2I(8, 8));
                      EXPECT_EQ((*last)->relative_position(), Vec2I(10, 4));
                      EXPECT_EQ(flow->occupied_height(), 8);
                  });

const GameTestRegistration FLOW_LUA(
    "FlowLayout", "LuaBatchesImagesAndStopsBeforePlacementOnChildFailure", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto owner = std::make_shared<Widget>(**context);
        auto row = std::make_shared<FlowLayout>(**context);
        auto images = std::make_shared<FlowLayout>(**context);
        auto before = std::make_shared<VerticalLayout>(**context);
        auto after = std::make_shared<VerticalLayout>(**context);
        auto first = std::make_shared<Widget>(**context);
        auto last = std::make_shared<Widget>(**context);
        ASSERT_TRUE(before->add_child("first", first));
        ASSERT_TRUE(after->add_child("last", last));
        ASSERT_TRUE(before->hide());
        row->set_size({30, 20});
        row->set_spacing({1, 1});
        images->set_spacing({2, 1});
        ASSERT_TRUE(row->add_child("before", before));
        ASSERT_TRUE(row->add_child("images", images));
        ASSERT_TRUE(row->add_child("after", after));
        ASSERT_TRUE(owner->add_child("row", row));
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto callbacks = lua_bindings::make_widget_callbacks(**context, *owner);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(lua->set_callbacks("widget", *callbacks));
        auto batch = lua->eval<bool>(R"LUA(
            local path = "row.images"
            local function at(name, x, y)
                local p = widget.getPosition(path .. "." .. name)
                return p[1] == x and p[2] == y
            end
            widget.addFlowImage(path, "a", "/assetmissing.png")
            local size = widget.getSize(path .. ".a")
            local w, h = size[1], size[2]
            assert(w > 0 and h > 0)
            widget.setSize(path, {2*w + 2, 2*h + 1})
            widget.setPosition(path .. ".a", {3, 7})
            widget.addFlowImage(path, "b", "/assetmissing.png")
            widget.addFlowImage(path, "c", "/assetmissing.png")
            assert(at("a", 3, 7))
            widget.refreshLayout(path)
            return at("a", 0, h + 1) and at("b", w + 2, h + 1) and at("c", 0, 0)
        )LUA");
        ASSERT_TRUE(batch) << batch.error().what();
        EXPECT_TRUE(*batch);

        // Nested layouts measure their children during update, even on a zero-dt refresh.
        images->set_size({10, 5});
        images->set_wrapping(false);
        images->set_spacing({std::numeric_limits<int>::max(), 0});
        first->set_size({4, 6});
        last->set_size({3, 2});
        before->set_position({9, 8});
        auto refresh = [&] { return lua->eval<bool>("widget.refreshLayout('row'); return true"); };
        EXPECT_FALSE(refresh());
        EXPECT_EQ(before->size(), Vec2I(4, 6));
        EXPECT_EQ(before->relative_position(), Vec2I(9, 8));
        EXPECT_EQ(after->size(), Vec2I(0, 0));

        images->set_spacing({0, 0});
        first->set_size({7, 8});
        auto recovered = refresh();
        ASSERT_TRUE(recovered) << recovered.error().what();
        EXPECT_EQ(before->relative_position(), Vec2I(0, 12));
        EXPECT_EQ(images->relative_position(), Vec2I(8, 15));
        EXPECT_EQ(after->relative_position(), Vec2I(19, 18));
    });

void exercise_clipped_rows(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1);
    for (bool down : {false, true}) {
        auto created = ListWidget::create(gui, list_test_schema());
        ASSERT_TRUE(created);
        auto& list = **created;
        list.set_fill_down(down);
        ASSERT_TRUE(list.set_columns(2));
        list.set_position({10, down ? 112 : 10});
        for (int i = 0; i < 33; ++i)
            ASSERT_TRUE(list.add_item());
        auto first = list.item_at(0);
        auto last = list.item_at(32);
        auto top = first->screen_bound_rect();
        auto bottom = last->screen_bound_rect();
        ASSERT_TRUE(list.render(top));
        EXPECT_TRUE(first->in_member(top.center()));
        EXPECT_FALSE(last->in_member(bottom.center()));
        ASSERT_TRUE(list.render(bottom));
        EXPECT_FALSE(first->in_member(top.center()));
        EXPECT_TRUE(last->in_member(bottom.center()));
        ASSERT_TRUE(list.render(bottom));
        auto middle = list.item_at(16);
        middle->set_drawing_offset(bottom.min() - middle->screen_position());
        ASSERT_TRUE(list.render(bottom));
        EXPECT_TRUE(middle->in_member(bottom.center()));
        middle->set_drawing_offset({});
        ASSERT_TRUE(list.render(bottom));
        ASSERT_TRUE(list.render(top));
        EXPECT_TRUE(first->in_member(top.center()));
        EXPECT_FALSE(last->in_member(bottom.center()));
        middle->set_position(last->relative_position());
        ASSERT_TRUE(list.render(bottom));
        EXPECT_TRUE(middle->in_member(bottom.center()));
        ASSERT_TRUE(list.render(top));
        EXPECT_FALSE(middle->in_member(bottom.center()));
    }
}

const GameTestRegistration LIST_CLIPPING("ListWidget", "PageJumpsRetireHitClipsAndRespectOffsets",
                                         [](GameTest& fixture) {
                                             run_surface_scenario(fixture, exercise_clipped_rows);
                                         });

void exercise_offset_grid(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto area = (*assets)->json("/interface.config:itemDraggableArea").and_then(json_decode<RectI>);
    ASSERT_TRUE(area);
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    auto stack = (*database)->from_json(
        JsonObject{{"name", "dirtmaterial"}, {"count", 2}, {"parameters", JsonObject{}}});
    ASSERT_TRUE(stack && *stack);
    auto bag = std::make_shared<ItemBag>(root, 5);
    ASSERT_TRUE(bag->set_item(4, *stack));
    auto created = ItemGridWidget::create(**context, bag, {3, 1}, {40, 40}, {}, 3);
    ASSERT_TRUE(created) << created.error().what();
    auto& grid = **created;
    grid.set_position({7, 9});
    EXPECT_EQ(grid.effective_size(), 2u);
    auto slot = grid.item_widget_at(std::size_t{1});
    ASSERT_TRUE(slot);
    EXPECT_EQ(slot->item(), *stack);
    EXPECT_FALSE(grid.item_widget_at(std::size_t{2}));
    auto point = slot->screen_position() + area->center();
    EXPECT_EQ(grid.bag_location_at(point), 4u);
    EXPECT_EQ(grid.item_widget_at(point), slot);
    EXPECT_EQ(grid.item_at(point), *stack);
    auto click = [&](Vec2I position) {
        auto pixel = (Vec2F(position) + Vec2F(0.25f, 0.25f)) * (*context)->interface_scale();
        return grid.send_event(MouseButtonDownEvent{MouseButton::Left, pixel});
    };
    grid.set_callback([&](Widget&) -> std::expected<void, StarException> {
        EXPECT_EQ(grid.selected_index(), 4u);
        EXPECT_EQ(grid.selected_item(), *stack);
        return {};
    });
    EXPECT_EQ(click(point), true);
    EXPECT_EQ(click(point + Vec2I(40, 0)), false);
    volatile std::uint32_t infinityBits{0x7f800000u};
    EXPECT_EQ(grid.send_event(
                  MouseButtonDownEvent{MouseButton::Left,
                                       {std::bit_cast<float>(infinityBits | 0x400000u), 0}}),
              false);
    EXPECT_FALSE(grid.update_all_item_slots(std::bit_cast<float>(std::uint32_t{infinityBits})));
    ASSERT_TRUE((*stack)->consume(1));
    ASSERT_TRUE(grid.update_item_state());
    EXPECT_FALSE(grid.slots_changed());
    ASSERT_TRUE(slot->item());
    EXPECT_EQ(slot->item()->count(), 1u);

    // Unscissored slots must not emit their usual art for a distant viewport.
    // Moving back into view must draw the same live slot without rebinding.
    auto& renderer = *application.renderer();
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(grid.render(RectI(1, 1, 4, 4)));
    EXPECT_TRUE(renderer.immediate_primitives().empty());
    EXPECT_EQ(grid.item_widget_at(std::size_t{1}), slot);
    ASSERT_TRUE(grid.render(slot->screen_bound_rect()));
    EXPECT_FALSE(renderer.immediate_primitives().empty());

    // No further update: rendering must notice depletion and highlight changes independently.
    ASSERT_TRUE((*stack)->consume(1));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(grid.render(grid.screen_bound_rect()));
    EXPECT_FALSE(slot->item());
    EXPECT_TRUE(renderer.immediate_primitives().empty());
    grid.set_highlight_empty(true);
    ASSERT_TRUE(grid.render(grid.screen_bound_rect()));
    EXPECT_FALSE(renderer.immediate_primitives().empty());
    grid.set_highlight_empty(false);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(grid.render(grid.screen_bound_rect()));
    EXPECT_TRUE(renderer.immediate_primitives().empty());

    ASSERT_TRUE(grid.update_item_state());
    EXPECT_EQ((*stack)->set_count(1, false), 0u);
    ASSERT_TRUE(grid.update_item_state());
    ASSERT_TRUE(grid.slots_changed());
    grid.indicate_changed_slots();
    EXPECT_TRUE(slot->indicating_new());
    ASSERT_TRUE(grid.set_item_bag(std::make_shared<ItemBag>(root, 2)));
    EXPECT_EQ(grid.effective_size(), 0u);
    EXPECT_FALSE(grid.slots_changed());
    EXPECT_FALSE(grid.item_widget_at(std::size_t{0}));
    EXPECT_EQ(click(point), false);
    ASSERT_TRUE(grid.set_item_bag({}));
    EXPECT_EQ(click(point), false);

    auto backed =
        ItemGridWidget::create(**context, bag, {1, 1}, {40, 40}, "/asterbound/modicon.png", 0);
    ASSERT_TRUE(backed);
    (*backed)->set_position({100, 80});
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*backed)->render(RectI(1, 1, 4, 4)));
    EXPECT_TRUE(renderer.immediate_primitives().empty());
    ASSERT_TRUE((*backed)->render(RectI(100, 80, 104, 84)));
    EXPECT_FALSE(renderer.immediate_primitives().empty());
    ASSERT_TRUE(renderer.flush());

    auto owner = std::make_shared<Widget>(**context);
    ASSERT_TRUE(owner->add_child("grid", *created));
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua);
    auto callbacks = lua_bindings::make_widget_callbacks(**context, *owner);
    ASSERT_TRUE(callbacks && lua->set_callbacks("widget", *callbacks));
    auto empty = lua->eval<bool>("return #widget.itemGridItems('grid') == 0");
    ASSERT_TRUE(empty && *empty);
    ASSERT_TRUE(owner->add_child("23", std::make_shared<Widget>(**context)));
    ASSERT_TRUE(
        owner->add_child("较长的控件路径用于测试名称借用", std::make_shared<Widget>(**context)));
    auto capacities = lua->eval<bool>(R"LUA(
        widget.setPosition(23, {4, 7})
        assert(widget.getPosition("23")[1] == 4)
        local path = "较长的控件路径用于测试名称借用"
        widget.setPosition(path, {3, 9})
        assert(widget.getPosition(path)[2] == 9)
        widget.setItemGridItems("grid", {}, 5)
        for _, size in ipairs({-1, 65537, math.maxinteger}) do
            assert(not pcall(widget.setItemGridItems, "grid", {}, size))
        end
        return widget.active("missing") == nil and widget.getText("grid") == nil
    )LUA");
    ASSERT_TRUE(capacities && *capacities);
    EXPECT_EQ(grid.bag_size(), 5u);
    ASSERT_TRUE(grid.set_item_bag({}));
    auto standalone = ItemSlotWidget::create(**context, {}, {});
    ASSERT_TRUE(standalone);
    ASSERT_TRUE(owner->add_child("standalone", *standalone));
    ASSERT_FALSE(lua->eval<LuaValue>(
        "widget.setItemSlotDisplay('standalone', {highlight=true,countPosition='bad'})"));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE((*standalone)->render((*standalone)->screen_bound_rect()));
    EXPECT_TRUE(renderer.immediate_primitives().empty());
    ASSERT_TRUE(lua->eval<LuaValue>("widget.setItemSlotDisplay('standalone', {highlight=true})"));
    ASSERT_TRUE((*standalone)->render((*standalone)->screen_bound_rect()));
    EXPECT_FALSE(renderer.immediate_primitives().empty());
    auto small = std::make_shared<ItemBag>(root, 1);
    auto invalid =
        ItemGridWidget::create(**context, small, {2, 1}, {40, 40}, "relative-slot.png", 1);
    ASSERT_TRUE(invalid);
    std::expected<void, StarException> rebound;
    EXPECT_NONFATAL_FAILURE(rebound = (*invalid)->set_item_bag(bag),
                            "Path 'relative-slot.png' must be absolute");
    EXPECT_FALSE(rebound);
    EXPECT_EQ((*invalid)->bag(), small);
    EXPECT_EQ((*invalid)->effective_size(), 0u);
    ASSERT_FALSE(ItemGridWidget::create(**context, bag, {-1, 2}, {40, 40}, {}, 0));
    ASSERT_FALSE(ItemGridWidget::create(**context, bag, {3, 1},
                                        {std::numeric_limits<int>::max(), 40}, {}, 0));
    auto zero = ItemGridWidget::create(**context, bag, {0, 2}, {40, 40}, {}, 0);
    ASSERT_TRUE(zero);
    EXPECT_EQ((*zero)->effective_size(), 0u);
    auto skew = ItemGridWidget::create(**context, bag, {2, 2}, {40, 4}, {-3, 40}, {}, 1);
    ASSERT_TRUE(skew);
    auto last = (*skew)->item_widget_at(std::size_t{3});
    ASSERT_TRUE(last);
    EXPECT_EQ(last->position(), Vec2I(37, 0));
    auto first = (*skew)->item_widget_at(std::size_t{0});
    ASSERT_TRUE(first);
    first->set_position(last->position());
    EXPECT_EQ((*skew)->bag_location_at(last->screen_position() + area->center()), 1u);
    ASSERT_TRUE(bag->resize(2));
    ASSERT_TRUE((*skew)->update_all_item_slots(0.5f));
    EXPECT_FALSE((*skew)->item_widget_at(std::size_t{1}));
    ASSERT_TRUE(bag->resize(5));
    ASSERT_TRUE((*skew)->update_item_state());
    EXPECT_TRUE((*skew)->item_widget_at(std::size_t{3}));
}

const GameTestRegistration ITEM_GRID_OFFSET("ItemGridWidget", "OffsetSelectionAndLiveStackRefresh",
                                            [](GameTest& fixture) {
                                                run_surface_scenario(fixture, exercise_offset_grid);
                                            });

void exercise_label_layout(GameTest& fixture, Application const& application) {
    auto config = fixture.root().configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1);
    GuiReader reader(gui);
    JsonObject spec{{"type", "label"},
                    {"value", "i^reset;iWWW"},
                    {"hAnchor", "right"},
                    {"vAnchor", "top"},
                    {"rect", JsonArray{160, 80, 360, 120}},
                    {"size", JsonArray{10, 10}}};
    auto plain = reader.make_single("plain", spec);
    ASSERT_TRUE(plain) << plain.error().what();
    auto label = as<LabelWidget>(*plain);
    ASSERT_TRUE(label);
    auto const intrinsic = label->relative_bound_rect();
    EXPECT_EQ(label->position(), Vec2I(160, 80));
    EXPECT_EQ(label->size(), Vec2I(200, 40));
    EXPECT_NE(intrinsic.size(), label->size());
    ASSERT_TRUE(label->refresh_layout());
    EXPECT_EQ(label->size(), Vec2I(200, 40));
    ASSERT_TRUE(label->set_text(label->text()));
    EXPECT_EQ(label->size(), intrinsic.size());
    label->set_size({100, 20});
    EXPECT_EQ(label->relative_bound_rect(), intrinsic);
    ASSERT_TRUE(label->set_text("i^reset;iWWW"));
    EXPECT_EQ(label->size(), intrinsic.size());

    // Label-specific fields historically restore measured size after applying the rect.
    spec.set("font", "hobo");
    spec.set("fontSize", 13);
    spec.set("charLimit", 2);
    auto styled = reader.make_single("styled", spec);
    ASSERT_TRUE(styled) << styled.error().what();
    label = as<LabelWidget>(*styled);
    ASSERT_TRUE(label);
    TextStyle style;
    style.font = "hobo";
    style.fontSize = 13;
    style.shadow = Vec4B::filled(0);
    auto checkPrefix = [&] {
        ASSERT_TRUE(gui.set_text_style(style));
        auto measured =
            gui.determine_interface_text_size("ii", {Vec2F{}, HorizontalAnchor::RightAnchor,
                                                     VerticalAnchor::TopAnchor});
        ASSERT_TRUE(measured) << measured.error().what();
        auto const bounds = RectI(*measured).translated({160, 80});
        EXPECT_EQ(label->relative_bound_rect(), bounds);
        EXPECT_EQ(label->size(), bounds.size());
    };
    checkPrefix();
    auto const initial = label->size();
    gui.set_interface_scale(1.5f);
    auto refreshed = label->refresh_layout();
    ASSERT_TRUE(refreshed) << refreshed.error().what();
    EXPECT_NE(label->size(), initial);
    checkPrefix();

    // A paint-only style change must reach the renderer even with a reusable layout.
    ASSERT_TRUE(label->set_text_style(style));
    auto& renderer = *application.renderer();
    auto const clip = RectI::with_size({}, {320, 200});
    ASSERT_TRUE(label->render(clip));
    ASSERT_TRUE(renderer.flush());
    style.color = Vec4B(57, 123, 211, 255);
    ASSERT_TRUE(label->set_text_style(style));
    ASSERT_TRUE(label->render(clip));
    auto const& draws = renderer.immediate_primitives();
    ASSERT_EQ(draws.size(), 2u);
    for (auto const& draw : draws) {
        auto quad = std::get_if<RenderQuad>(&draw);
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->a.color, style.color);
    }
    checkPrefix();
    auto const bounds = label->relative_bound_rect();
    EXPECT_TRUE(label->in_member(bounds.center()));
    EXPECT_FALSE(label->in_member(bounds.min() - Vec2I(1, 0)));
    auto const prefixWidth = label->size()[0];
    ASSERT_TRUE(label->set_text_char_limit(0));
    EXPECT_EQ(label->size()[0], 0);
    ASSERT_TRUE(label->set_text_char_limit(std::nullopt));
    EXPECT_GT(label->size()[0], prefixWidth);
    ASSERT_TRUE(label->set_limited_text("i^reset;iWWW", 2));
    checkPrefix();

    // Compiled commands must read the current alpha, including when a
    // command-only line changes the saved color before a reveal boundary.
    auto painter = gui.text_painter();
    ASSERT_TRUE(painter);
    auto& text = painter->get();
    StringView rich("i\n^#ff0000,set;\nW^#00ff00;X^reset;Y^\xff;Z");
    TextPositioning pos({200, 100}, HorizontalAnchor::RightAnchor, VerticalAnchor::TopAnchor, {},
                        4);
    for (auto alpha : {255, 127}) {
        ASSERT_TRUE(renderer.flush());
        style.color[3] = alpha;
        ASSERT_TRUE(gui.set_text_style(style));
        auto measured = text.determine_text_size(rich, pos);
        ASSERT_TRUE(measured) << measured.error().what();
        auto painted = text.render_text(rich, pos);
        ASSERT_TRUE(painted) << painted.error().what();
        EXPECT_EQ(*painted, *measured);
        auto const& glyphs = renderer.immediate_primitives();
        ASSERT_EQ(glyphs.size(), 4u);
        EXPECT_EQ(std::get<RenderQuad>(glyphs[0]).a.color, style.color);
        EXPECT_EQ(std::get<RenderQuad>(glyphs[1]).a.color, Vec4B(255, 0, 0, alpha));
        EXPECT_EQ(std::get<RenderQuad>(glyphs[2]).a.color, Vec4B(0, 255, 0, alpha));
        EXPECT_EQ(std::get<RenderQuad>(glyphs[3]).a.color, Vec4B(255, 0, 0, alpha));
        ASSERT_TRUE(renderer.flush());
        auto longer = pos;
        longer.charLimit = 5;
        EXPECT_FALSE(text.render_text(rich, longer));
        EXPECT_TRUE(renderer.immediate_primitives().empty());
    }
}

const GameTestRegistration LABEL_LAYOUT("LabelWidget", "ExplicitSizeFractionalScaleAndStyledReveal",
                                        [](GameTest& fixture) {
                                            run_surface_scenario(fixture, exercise_label_layout);
                                        });

void exercise_label_recovery(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto patch = File::relative_to(overlay, "interface.config.patch");
    ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"hobo"}})"), patch));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "label.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1);
    auto created = LabelWidget::create(gui, "iii");
    ASSERT_TRUE(created) << created.error().what();
    auto& label = **created;
    TextStyle style;
    style.fontSize = 32;
    ASSERT_TRUE(label.set_text_style(style));
    ASSERT_TRUE(label.set_text_char_limit(2));
    auto const before = label.relative_bound_rect();
    style.font = "unifont";
    ASSERT_TRUE(gui.set_text_style(style));
    TextPositioning const origin{Vec2F{}, HorizontalAnchor::LeftAnchor,
                                 VerticalAnchor::BottomAnchor};
    auto expected = gui.determine_interface_text_size("ii", origin);
    auto replacement = gui.determine_interface_text_size("W", origin);
    ASSERT_TRUE(expected && replacement);
    ASSERT_NE(before.width(), RectI(*expected).width());

    ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"missing"}})"), patch));
    ASSERT_TRUE(root.hot_reload());
    EXPECT_FALSE(label.set_text("iii"));
    EXPECT_FALSE(label.set_text("WWW"));
    EXPECT_FALSE(label.set_limited_text("WW", 1));
    EXPECT_FALSE(label.set_anchor(HorizontalAnchor::RightAnchor, VerticalAnchor::TopAnchor));
    EXPECT_FALSE(label.set_font_size(16));
    EXPECT_FALSE(label.refresh_layout());
    EXPECT_EQ(label.text(), "iii");
    EXPECT_EQ(label.get_text_char_limit(), 2u);
    EXPECT_EQ(label.relative_bound_rect(), before);
    EXPECT_EQ(label.size(), before.size());

    // Retry the same text after repair. The original style, anchors and visible
    // prefix must all survive the rejected changes.
    ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"unifont"}})"), patch));
    ASSERT_TRUE(root.hot_reload());
    auto retry = label.set_text("iii");
    ASSERT_TRUE(retry) << retry.error().what();
    EXPECT_EQ(label.relative_bound_rect(), RectI(*expected));
    EXPECT_EQ(label.size(), RectI(*expected).size());
    ASSERT_TRUE(label.set_limited_text("WW", 1));
    EXPECT_EQ(label.text(), "WW");
    EXPECT_EQ(label.get_text_char_limit(), 1u);
    EXPECT_EQ(label.relative_bound_rect(), RectI(*replacement));
}

const GameTestRegistration
    LABEL_RECOVERY("LabelWidget", "RejectedChangesAndFontReloadRetry", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_label_recovery);
    });

void exercise_widget_anchors(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto background = [&](String const& name, Vec2U size) {
        Buffer png;
        return Image::filled(size, Vec4B::filled(255)).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, name));
    };
    ASSERT_TRUE(background("occupied.png", {120, 56}));
    ASSERT_TRUE(background("empty.png", {80, 40}));
    auto patch = File::relative_to(overlay, "interface.config.patch");
    ASSERT_TRUE(File::write_file(String(R"([
        {"op":"replace","path":"/largeCharPlate/backingImage","value":"/occupied.png"},
        {"op":"replace","path":"/largeCharPlate/playerHover","value":"/occupied.png"},
        {"op":"replace","path":"/largeCharPlate/noPlayer","value":"/empty.png"},
        {"op":"replace","path":"/largeCharPlate/noPlayerHover","value":"/empty.png"},
        {"op":"replace","path":"/largeCharPlate/noPlayerText","value":"Create"},
        {"op":"replace","path":"/modeTypeTextAndColor/1/0","value":"Easy"},
        {"op":"replace","path":"/modeTypeTextAndColor/2/0","value":"Survival mode"},
        {"op":"add","path":"/largeCharPlate/modeNameHAnchor","value":null},
        {"op":"add","path":"/largeCharPlate/modeNameVAnchor","value":null},
        {"op":"add","path":"/largeCharPlate/modeHAnchor","value":null},
        {"op":"add","path":"/largeCharPlate/modeVAnchor","value":null},
        {"op":"add","path":"/largeCharPlate/playerNameHAnchor","value":"RiGhT"},
        {"op":"add","path":"/largeCharPlate/playerNameVAnchor","value":"ToP"}
    ])"),
                                 patch));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "anchors.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto config = root.configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    GuiReader reader(**context);
    for (bool layout : {false, true}) {
        SCOPED_TRACE(layout);
        JsonObject spec{{"type", layout ? Json("layout") : Json("label")},
                        {"layoutType", "vertical"},
                        {"value", "Anchor"}};
        auto checkBounds = [&](bool mixed) {
            auto widget = reader.make_single("sample", spec);
            ASSERT_TRUE(widget) << widget.error().what();
            if (layout) {
                auto child = std::make_shared<Widget>(**context);
                child->set_size({30, 12});
                ASSERT_TRUE((*widget)->add_child("child", child));
                ASSERT_TRUE((*widget)->update(0));
            }
            auto size = (*widget)->size();
            ASSERT_GT(size[0], 0);
            ASSERT_GT(size[1], 0);
            Vec2I origin{mixed ? -size[0] : 0, layout != mixed ? -size[1] : 0};
            EXPECT_EQ((*widget)->relative_bound_rect().min(), origin);
        };
        checkBounds(false);
        spec.set("hAnchor", Json());
        spec.set("vAnchor", Json());
        checkBounds(false);
        spec.set("hAnchor", "RiGhT");
        spec.set("vAnchor", layout ? Json("BoTtOm") : Json("ToP"));
        checkBounds(true);

        // Both field types are checked before either name is looked up.
        spec.set("hAnchor", "bad-horizontal");
        spec.set("vAnchor", 42);
        auto wrongType = reader.make_single("sample", spec);
        ASSERT_FALSE(wrongType);
        EXPECT_TRUE(wrongType.error().is<JsonException>());
        spec.set("vAnchor", "bad-vertical");
        auto wrongName = reader.make_single("sample", spec);
        ASSERT_FALSE(wrongName);
        EXPECT_TRUE(wrongName.error().is<MapException>());
        EXPECT_TRUE(std::string_view(wrongName.error().what()).contains("bad-horizontal"));
    }

    auto plate = LargeCharPlateWidget::create(**context, {});
    ASSERT_TRUE(plate) << plate.error().what();
    auto nameLabel = (*plate)->require_child<LabelWidget>("player");
    ASSERT_TRUE(nameLabel);
    EXPECT_EQ((*plate)->size(), Vec2I(80, 40));
    EXPECT_EQ((*nameLabel)->text(), "Create");
    auto checkLabel = [&](String const& name, HorizontalAnchor h, VerticalAnchor v) {
        auto label = (*plate)->require_child<LabelWidget>(name);
        ASSERT_TRUE(label);
        ASSERT_TRUE((*label)->set_text("Anchor"));
        auto bounds = (*label)->relative_bound_rect();
        ASSERT_TRUE((*label)->set_anchor(h, v));
        EXPECT_EQ(bounds, (*label)->relative_bound_rect());
    };
    checkLabel("modeName", HorizontalAnchor::HMidAnchor, VerticalAnchor::BottomAnchor);
    checkLabel("mode", HorizontalAnchor::LeftAnchor, VerticalAnchor::BottomAnchor);
    checkLabel("player", HorizontalAnchor::RightAnchor, VerticalAnchor::TopAnchor);

    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto player = (*factory)->create();
    ASSERT_TRUE(player);
    ASSERT_TRUE((*player)->set_name("A"));
    ASSERT_TRUE((*player)->set_mode_type(PlayerMode::Casual));
    ASSERT_TRUE((*plate)->set_player(*player));
    EXPECT_EQ((*plate)->size(), Vec2I(120, 56));
    ASSERT_TRUE((*plate)->render((*plate)->screen_bound_rect()));
    EXPECT_TRUE((*plate)->in_member({119, 55}));
    EXPECT_FALSE((*plate)->in_member({121, 55}));
    auto modeLabel = (*plate)->require_child<LabelWidget>("mode");
    ASSERT_TRUE(modeLabel);
    EXPECT_EQ((*modeLabel)->text(), "Easy");
    auto const casualWidth = (*modeLabel)->size()[0];
    ASSERT_TRUE((*player)->set_mode_type(PlayerMode::Survival));
    ASSERT_TRUE((*plate)->render((*plate)->screen_bound_rect()));
    EXPECT_EQ((*modeLabel)->text(), "Survival mode");
    EXPECT_GT((*modeLabel)->size()[0], casualWidth);
    EXPECT_EQ((*nameLabel)->text(), "A");
    auto const narrow = (*nameLabel)->size();
    ASSERT_TRUE((*player)->set_name("Longer name"));
    ASSERT_TRUE((*plate)->render((*plate)->screen_bound_rect()));
    EXPECT_EQ((*nameLabel)->text(), "Longer name");
    EXPECT_GT((*nameLabel)->size()[0], narrow[0]);

    // The backing grows before clipping, but a failed name measurement leaves the
    // previously displayed name and bounds intact until the next render.
    auto const previousNameSize = (*nameLabel)->size();
    ASSERT_TRUE((*player)->set_name("A"));
    ASSERT_TRUE(background("occupied.png", {144, 56}));
    ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"missing"}})"), patch));
    ASSERT_TRUE(root.hot_reload());
    auto const edge = RectI::with_size({124, 0}, {8, 40});
    EXPECT_FALSE((*plate)->render(edge));
    EXPECT_EQ((*plate)->size(), Vec2I(144, 56));
    EXPECT_EQ((*nameLabel)->text(), "Longer name");
    EXPECT_EQ((*nameLabel)->size(), previousNameSize);
    ASSERT_TRUE(File::write_file(String("{}"), patch));
    ASSERT_TRUE(root.hot_reload());
    auto recovered = (*plate)->render(edge);
    ASSERT_TRUE(recovered) << recovered.error().what();
    EXPECT_EQ((*nameLabel)->text(), "A");
    EXPECT_EQ((*nameLabel)->size(), narrow);
    ASSERT_TRUE((*plate)->set_player());
    EXPECT_EQ((*plate)->size(), Vec2I(80, 40));
    EXPECT_EQ((*nameLabel)->text(), "Create");
    ASSERT_TRUE((*plate)->render((*plate)->screen_bound_rect()));
    EXPECT_FALSE((*plate)->in_member({100, 20}));

    // The character plate resolves the horizontal name before reading the vertical field.
    ASSERT_TRUE(File::write_file(String(R"([
        {"op":"add","path":"/largeCharPlate/modeNameHAnchor","value":"bad-horizontal"},
        {"op":"add","path":"/largeCharPlate/modeNameVAnchor","value":42}
    ])"),
                                 patch));
    ASSERT_TRUE(root.reload());
    auto invalid = LargeCharPlateWidget::create(**context, {});
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<MapException>()) << invalid.error().what();
}

const GameTestRegistration
    WIDGET_ANCHORS("AnchorUI", "WidgetDefaultsCaseAndErrorOrder", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_widget_anchors);
    });

void exercise_stale_character_selection(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto directory = File::temporary_directory(root.random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto config = root.configuration();
    ASSERT_TRUE(config);
    ASSERT_TRUE((*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    ASSERT_TRUE(storage) << storage.error().what();
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto removed = (*factory)->create();
    auto remaining = (*factory)->create();
    ASSERT_TRUE(removed && remaining);
    for (auto const& player : {*removed, *remaining}) {
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE((*storage)->save_player(*player));
    }
    auto removedId = (*removed)->uuid();
    auto remainingId = (*remaining)->uuid();
    ASSERT_TRUE(removedId && remainingId);
    ASSERT_TRUE((*storage)->move_to_front(*removedId));

    auto const displayed = (*storage)->player_snapshot(*removedId);
    ASSERT_TRUE(displayed);
    std::size_t deleteRequests = 0;
    std::shared_ptr<Player> selected;
    auto pane = CharSelectionPane::create(
        **context, *storage,
        []() -> std::expected<void, StarException> {
            ADD_FAILURE() << "Unexpected create";
            return {};
        },
        [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            selected = player;
            return {};
        },
        [&](Uuid uuid,
            PlayerStorage::StoredPlayerSnapshot snapshot) -> std::expected<void, StarException> {
            ++deleteRequests;
            EXPECT_EQ(uuid, *removedId);
            EXPECT_EQ(snapshot, *displayed);
            return {};
        });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->show());
    auto first = (*pane)->require_child<ButtonWidget>("charSelector1");
    ASSERT_TRUE(first);
    auto trash = (*first)->require_child<ButtonWidget>("trashButton");
    ASSERT_TRUE(trash);
    ASSERT_TRUE((*pane)->render((*pane)->screen_bound_rect()));
    auto point = (*trash)->screen_bound_rect().center();
    ASSERT_TRUE((*trash)->in_member(point));
    ASSERT_TRUE((*first)->in_member(point));
    ASSERT_EQ((*pane)->get_child_at(point), *first);
    auto const scale = (*context)->interface_scale();
    auto const target = Vec2F((*trash)->screen_bound_rect().center()) * scale;
    auto const row = Vec2F((*first)->screen_bound_rect().center()) * scale;

    // No preceding move: the pane establishes hover and press on the same event.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, target}));
    ASSERT_TRUE((*trash)->is_pressed());
    EXPECT_EQ(deleteRequests, 0u);
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, target}));
    EXPECT_EQ(deleteRequests, 1u);
    EXPECT_FALSE(selected);

    // Leave the trash button but stay on the same plate; neither action should fire.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, target}));
    ASSERT_TRUE((*trash)->is_pressed());
    ASSERT_TRUE((*pane)->send_event(MouseMoveEvent{row - target, row}));
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, row}));
    EXPECT_EQ(deleteRequests, 1u);
    EXPECT_FALSE(selected);

    ASSERT_TRUE((*storage)->delete_player(*removedId));
    ASSERT_TRUE((*first)->set_pressed(true));
    auto staleClick = (*first)->set_pressed(false);
    ASSERT_TRUE(staleClick) << staleClick.error().what();
    EXPECT_FALSE(selected);
    ASSERT_TRUE((*first)->set_pressed(true));
    ASSERT_TRUE((*first)->set_pressed(false));
    ASSERT_TRUE(selected);
    EXPECT_EQ(selected->uuid(), *remainingId);
}

const GameTestRegistration STALE_CHARACTER_SELECTION(
    "CharSelectionPane", "StaleClickRefreshesWithoutSelectingAnotherSave",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stale_character_selection); });

void exercise_character_preview_revisions(GameTest& fixture, Application const& application) {
    auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation,
                                          std::source_location at = std::source_location::current())
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    {
        return fixture.check(bool(result),
                             result ? operation
                                    : Star::format("{}: {}", operation, result.error().what()),
                             at);
    };
    auto directory = File::temporary_directory(fixture.root().random());
    if (!succeeded(directory, "create isolated preview directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { succeeded(File::remove_all(*directory), "remove isolated preview directory"); });
    auto overlay = File::relative_to(*directory, "assets");
    // Only hardcore presentation is broken; the Player itself is still loadable.
    if (!succeeded(File::create_directory(overlay), "create preview asset overlay") ||
        !succeeded(File::write_file(
                       String(
                           R"([{"op":"replace","path":"/modeTypeTextAndColor/3","value":null}])"),
                       File::relative_to(overlay, "interface.config.patch")),
                   "break one plate presentation mode"))
        return;
    auto ownedRoot =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "preview.config");
    if (!succeeded(ownedRoot, "create isolated preview root"))
        return;
    auto& root = **ownedRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load preview configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}),
                   "initialize preview input bindings"))
        return;
    auto input = Input::create(root);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(input, "create preview input") ||
        !succeeded(context, "create preview GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()), "initialize preview renderer"))
        return;
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    auto factory = root.content().get<PlayerFactory>();
    if (!succeeded(storage, "open player storage") || !succeeded(factory, "load player factory"))
        return;

    constexpr std::size_t PLAYER_COUNT = 5;
    std::array<String, PLAYER_COUNT> const names{"Broken", "Alpha Pilot", "Bravo Pilot",
                                                 "Charlie Pilot", "Delta Pilot"};
    std::array<std::shared_ptr<Player>, PLAYER_COUNT> players;
    std::array ids{Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil()};
    static_assert(ids.size() == PLAYER_COUNT);
    auto const& brokenName = names[0];
    auto const& alpha = names[1];
    auto const& bravo = names[2];
    for (std::size_t i = 0; i < players.size(); ++i) {
        auto player = (*factory)->create();
        if (!succeeded(player, "construct a saved character") ||
            !succeeded((*player)->set_name(names[i]), "name the saved character") ||
            !succeeded((*player)->set_mode_type(i == 0 ? PlayerMode::Hardcore : PlayerMode::Casual),
                       "choose presentation mode") ||
            !succeeded((*player)->finalize_creation(), "finalize the saved character") ||
            !succeeded((*storage)->save_player(**player), "publish a saved character"))
            return;
        auto uuid = (*player)->uuid();
        if (!succeeded(uuid, "read saved character UUID"))
            return;
        ids[i] = *uuid;
        players[i] = std::move(*player);
    }
    for (auto const& uuid : ids | std::views::reverse) {
        if (!succeeded((*storage)->move_to_front(uuid), "set deterministic character ordering"))
            return;
    }

    std::size_t created = 0;
    List<Uuid> deleted;
    std::shared_ptr<Player> selected;
    auto pane = CharSelectionPane::create(
        **context, *storage,
        [&]() -> std::expected<void, StarException> {
            ++created;
            return {};
        },
        [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            selected = player;
            return {};
        },
        [&](Uuid uuid,
            PlayerStorage::StoredPlayerSnapshot snapshot) -> std::expected<void, StarException> {
            fixture.check((*storage)->player_snapshot(uuid) == snapshot,
                          "delete targets the displayed save revision");
            deleted.push_back(uuid);
            return {};
        });
    if (!succeeded(pane, "create real selection pane") ||
        !succeeded((*pane)->displayed(), "display character selection"))
        return;
    auto first = (*pane)->require_child<ButtonWidget>("charSelector1");
    auto second = (*pane)->require_child<ButtonWidget>("charSelector2");
    auto fourth = (*pane)->require_child<ButtonWidget>("charSelector4");
    auto down = (*pane)->require_child<ButtonWidget>("playerDownButton");
    auto create = (*pane)->require_child<ButtonWidget>("createCharButton");
    auto search = (*pane)->require_child<TextBoxWidget>("searchCharacter");
    if (!succeeded(first, "find first plate") || !succeeded(second, "find second plate") ||
        !succeeded(fourth, "find last plate") || !succeeded(down, "find scroll control") ||
        !succeeded(create, "find create control") || !succeeded(search, "find pane search"))
        return;
    auto name = (*first)->require_child<LabelWidget>("player");
    auto secondName = (*second)->require_child<LabelWidget>("player");
    auto trash = (*first)->require_child<ButtonWidget>("trashButton");
    auto click = [&](ButtonWidget& button) {
        return succeeded(button.set_pressed(true), "press a pane control") &&
               succeeded(button.set_pressed(false), "release a pane control");
    };
    auto filter = [&](String const& text) {
        auto result = (*search)->set_text(text);
        return succeeded(result, "edit the real search textbox") &&
               fixture.check(*result, "the textbox accepted the filter");
    };
    if (!succeeded(name, "find first character label") ||
        !succeeded(secondName, "find second character label") ||
        !succeeded(trash, "find writable row delete control") ||
        !fixture.check((*name)->text() == alpha && (*secondName)->text() == bravo &&
                           (*down)->visibility(),
                       "broken presentation does not leave a hole in the visible names") ||
        !fixture.check(bool((*storage)->player_snapshot(ids[0])),
                       "failed presentation does not evict the saved character") ||
        !filter("pilot"))
        return;

    String const unchanged = "unchanged binding";
    if (!succeeded((*name)->set_text(unchanged), "mark the current row binding") ||
        !succeeded((*pane)->update_character_plates(), "refresh unchanged snapshots") ||
        !fixture.check((*name)->text() == unchanged, "unchanged snapshot is not rebound") ||
        !click(**first) || !fixture.check(bool(selected), "select the previewed character"))
        return;
    auto previouslySelected = std::exchange(selected, {});
    if (!succeeded(previouslySelected->set_name("Not published"),
                   "mutate the independently selected player") ||
        !click(**first) ||
        !fixture.check(selected && selected != previouslySelected,
                       "each selection constructs a fresh player"))
        return;
    auto selectedName = selected->name();
    if (!succeeded(selectedName, "read freshly selected name") ||
        !fixture.check(*selectedName == alpha && (*name)->text() == unchanged,
                       "selection cannot mutate the visible preview"))
        return;
    selected.reset();

    if (!succeeded((*first)->set_pressed(true), "press a row before scrolling") || !click(**down) ||
        !succeeded((*first)->set_pressed(false), "release the displaced row") ||
        !fixture.check(!selected && (*name)->text() == bravo,
                       "scroll moves a preview without delivering a stale press") ||
        !click(**trash) ||
        !fixture.check(deleted.empty(), "detached trash control cannot delete the new row"))
        return;
    auto bravoTrash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(bravoTrash, "find the rebound row's delete control") || !click(**bravoTrash) ||
        !fixture.check(deleted == List<Uuid>{ids[2]},
                       "new delete control targets the currently visible UUID") ||
        !filter("   BrAvO   "))
        return;

    String const updatedBravo = "Bravo Updated";
    if (!succeeded(players[2]->set_name(updatedBravo), "change persisted preview name") ||
        !succeeded((*storage)->save_player(*players[2]),
                   "publish a different revision under the same UUID") ||
        !click(**bravoTrash) ||
        !fixture.check(deleted.size() == 1, "a trash control cannot delete the unseen revision") ||
        !click(**first) ||
        !fixture.check(!selected && (*name)->text() == updatedBravo,
                       "a stale click refreshes but does not select the unseen revision"))
        return;
    auto updatedTrash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(updatedTrash, "find the replaced row's delete control") ||
        !succeeded((*pane)->set_read_only(true), "switch the live pane to read-only") ||
        !fixture.check((*name)->text() == updatedBravo && !(*second)->visibility() &&
                           !(*fourth)->visibility() && !(*create)->visibility(),
                       "read-only filter hides the spare rows and create control") ||
        !click(**updatedTrash) || !click(**second) ||
        !fixture.check(deleted.size() == 1 && created == 0,
                       "hidden controls cannot delete or create"))
        return;

    if (!succeeded(players[0]->set_mode_type(PlayerMode::Casual),
                   "repair the failed snapshot's presentation mode") ||
        !succeeded((*storage)->save_player(*players[0]),
                   "publish a replacement for the failed snapshot") ||
        !filter("broken") ||
        !fixture.check((*name)->text() == brokenName && (*first)->visibility(),
                       "a replacement for a failed preview can be displayed") ||
        !filter("bravo") ||
        !succeeded((*name)->set_text(unchanged), "mark the pre-reload binding") ||
        !succeeded(root.hot_reload(), "reload native assets") ||
        !succeeded((*pane)->update(0.0f), "update the selection pane after resource reload") ||
        !fixture.check((*name)->text() == updatedBravo,
                       "root reload invalidates an unchanged saved revision") ||
        !succeeded((*name)->set_text(unchanged), "mark the binding before switching tabs") ||
        !succeeded((*pane)->dismissed(), "leave the selection tab") ||
        !fixture.check(!(*first)->visibility(), "dismissing releases the visible layout") ||
        !succeeded((*pane)->displayed(), "re-enter with the same saved characters"))
        return;
    fixture.check((*search)->get_text().empty() && (*name)->text() == brokenName,
                  "re-entering the pane resets the search and binds the newest snapshots");
}

const GameTestRegistration CHARACTER_PREVIEW_REVISIONS(
    "CharSelectionPane", "PreviewRevisionsStayLocalToTheVisiblePane",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_character_preview_revisions); });
#endif

const GameTestRegistration
    STACK_TRANSITION("StackWidget", "FailedSelectionRestoresPageAndHiddenUpdatesAreOptIn",
                     [](GameTest& fixture) {
                         auto context = text_editor_context(fixture);
                         ASSERT_TRUE(context);
                         struct Page final : Widget {
                             using Widget::Widget;
                             int updates{};
                             bool fail{};
                             std::function<void()> onHide;
                             std::expected<void, StarException> update(float) override {
                                 ++updates;
                                 return {};
                             }
                             std::expected<void, StarException> show() override {
                                 auto shown = Widget::show();
                                 if (fail)
                                     return std::unexpected(GuiException("Page rejected"));
                                 return shown;
                             }
                             std::expected<void, StarException> hide() override {
                                 if (onHide)
                                     onHide();
                                 return Widget::hide();
                             }
                         };
                         StackWidget pages(**context);
                         auto first = std::make_shared<Page>(**context);
                         auto next = std::make_shared<Page>(**context);
                         ASSERT_TRUE(pages.add_child("first", first));
                         ASSERT_TRUE(pages.add_child("next", next));
                         ASSERT_TRUE(pages.update(0));
                         EXPECT_EQ(next->updates, 1);
                         pages.set_pause_hidden_pages(true);
                         ASSERT_TRUE(pages.update(0));
                         EXPECT_EQ(next->updates, 1);
                         EXPECT_EQ(first->updates, 2);
                         next->fail = true;
                         EXPECT_FALSE(pages.show_page("next"));
                         EXPECT_TRUE(first->visibility());
                         EXPECT_FALSE(next->visibility());
                         next->fail = false;
                         first->onHide = [&] {
                             EXPECT_FALSE(pages.show_page(0));
                             EXPECT_TRUE(pages.remove_child("next"));
                         };
                         EXPECT_FALSE(pages.show_page("next"));
                         EXPECT_TRUE(first->visibility());
                         EXPECT_FALSE(next->parent());
                         first->onHide = {};
                         ASSERT_TRUE(pages.add_child("next", next));
                         ASSERT_TRUE(pages.show_page(1));
                         EXPECT_TRUE(next->visibility());
                     });

const GameTestRegistration
    STACK_PAGE_VISIBILITY("StackWidget", "PageSelectionPreservesVisibleChild",
                          [](GameTest& fixture) {
                              auto configuration = fixture.root().configuration();
                              ASSERT_TRUE(configuration);
                              ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                              auto context = GuiContext::create(fixture.root(), {}, {});
                              ASSERT_TRUE(context) << context.error().what();
                              auto stack = std::make_shared<StackWidget>(**context);
                              auto first = std::make_shared<Widget>(**context);
                              auto second = std::make_shared<Widget>(**context);
                              ASSERT_TRUE(stack->add_child("one", first));
                              ASSERT_TRUE(stack->add_child("two", second));
                              EXPECT_TRUE(first->active());
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(stack->show_page("two"));
                              EXPECT_FALSE(stack->show_page("missing"));
                              EXPECT_FALSE(stack->show_page(3));
                              EXPECT_FALSE(first->active());
                              EXPECT_TRUE(second->active());
                              ASSERT_TRUE(stack->show_page(std::size_t{0}));
                              EXPECT_TRUE(first->active());
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(first->hide());
                              ASSERT_TRUE(stack->show_page("one"));
                              EXPECT_TRUE(first->active());
                              ASSERT_TRUE(stack->add_child_at("two", second, 0));
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(stack->add_child_at("one", first, 0));
                              EXPECT_TRUE(first->active());
                              auto other = std::make_shared<StackWidget>(**context);
                              ASSERT_TRUE(other->add_child("moved", first));
                              ASSERT_TRUE(stack->update(0));
                              EXPECT_TRUE(second->active());
                              EXPECT_TRUE(first->active());
                              std::weak_ptr<Widget> lifetime = first;
                              first.reset();
                              other->remove_all_children();
                              EXPECT_TRUE(lifetime.expired());
                              ASSERT_TRUE(stack->remove_child("two"));
                              ASSERT_TRUE(stack->add_child_at("again", second, 0));
                              EXPECT_TRUE(second->active());
                              ASSERT_TRUE(stack->remove_child_at(0));
                              EXPECT_FALSE(second->parent());
                          });

const GameTestRegistration
    WIDGET_TREE("WidgetBorrow", "PathsAndRejectedMovesPreserveOwnership", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto root = std::make_shared<Widget>(**context);
        auto left = std::make_shared<Widget>(**context);
        auto right = std::make_shared<Widget>(**context);
        auto leaf = std::make_shared<Widget>(**context);
        ASSERT_TRUE(root->add_child("左", left));
        ASSERT_TRUE(root->add_child("右", right));
        ASSERT_TRUE(left->add_child("叶", leaf));
        EXPECT_FALSE(root->add_child_at("右", leaf, 0));
        EXPECT_FALSE(leaf->add_child("root", root));
        EXPECT_FALSE(root->add_child("self", root));
        EXPECT_EQ(root->fetch_child("左.叶").value_or(nullptr), leaf);
        EXPECT_EQ(root->find_child("叶").value_or(nullptr), leaf);
        EXPECT_EQ(root->fetch_child("右").value_or(nullptr), right);
        EXPECT_EQ(leaf->full_name(), ".左.叶");
        EXPECT_EQ(root->child_ptr(*leaf), leaf);
        auto const invalid = static_cast<char>(0xff);
        EXPECT_FALSE(root->fetch_child(String(std::string("左.") + invalid)));
        EXPECT_EQ(root->contains_child(String(std::string("missing.") + invalid)), false);
        ASSERT_TRUE(root->add_child_at("右", right, 0));
        EXPECT_EQ(root->get_child_num(0).value_or(nullptr), right);
        ASSERT_TRUE(root->remove_child(*leaf));
        EXPECT_FALSE(leaf->parent());
        EXPECT_EQ(root->contains_child("左.叶"), false);
    });

const GameTestRegistration
    WIDGET_PARENT_LIFETIME("WidgetBorrow", "ReparentAndDestructionDetachEscapedChild",
                           [](GameTest& fixture) {
                               auto configuration = fixture.root().configuration();
                               ASSERT_TRUE(configuration);
                               ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                               auto context = GuiContext::create(fixture.root(), {}, {});
                               ASSERT_TRUE(context) << context.error().what();

                               auto first = std::make_shared<Widget>(**context);
                               auto second = std::make_shared<Widget>(**context);
                               auto child = std::make_shared<Widget>(**context);
                               ASSERT_TRUE(first->add_child("old", child));
                               ASSERT_TRUE(second->add_child("new", child));
                               auto oldName = first->contains_child("old");
                               ASSERT_TRUE(oldName);
                               EXPECT_FALSE(*oldName);
                               EXPECT_EQ(second->child_ptr(*child), child);
                               ASSERT_TRUE(child->parent());
                               EXPECT_EQ(child->parent()->get().child_ptr(*child), child);

                               first.reset();
                               EXPECT_TRUE(child->parent());
                               second.reset();
                               EXPECT_FALSE(child->parent());
                               EXPECT_FALSE(child->window());
                           });

const GameTestRegistration
    BUTTON_GROUP_LIFETIME("WidgetBorrow", "ButtonDestructionRemovesWeakGroupEntries",
                          [](GameTest& fixture) {
                              auto configuration = fixture.root().configuration();
                              ASSERT_TRUE(configuration);
                              ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                              auto context = GuiContext::create(fixture.root(), {}, {});
                              ASSERT_TRUE(context) << context.error().what();
                              auto first = ButtonWidget::create(**context);
                              auto second = ButtonWidget::create(**context);
                              ASSERT_TRUE(first) << first.error().what();
                              ASSERT_TRUE(second) << second.error().what();
                              auto group = std::make_shared<ButtonGroup>();
                              ASSERT_TRUE((*first)->set_button_group(group, 10));
                              ASSERT_TRUE((*second)->set_button_group(group, 20));
                              ASSERT_TRUE(group->select(10));
                              EXPECT_TRUE((*first)->is_checked());
                              EXPECT_FALSE((*second)->is_checked());

                              first->reset();
                              EXPECT_FALSE(group->button(10));
                              EXPECT_EQ(1u, group->button_count());
                              EXPECT_EQ(group->checked_id(), ButtonGroup::NO_BUTTON);
                              ASSERT_TRUE(group->select(20));
                              EXPECT_TRUE((*second)->is_checked());
                              second->reset();
                              EXPECT_TRUE(group->buttons().empty());
                              EXPECT_EQ(0u, group->button_count());
                              EXPECT_EQ(group->checked_id(), ButtonGroup::NO_BUTTON);
                          });

const GameTestRegistration BUTTON_GROUP_SELECTION(
    "WidgetBorrow", "GroupIdsSelectionAndCallbackRecovery", [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(fixture.root(), {}, {});
        ASSERT_TRUE(context);
        auto a = ButtonWidget::create(**context);
        auto b = ButtonWidget::create(**context);
        auto c = ButtonWidget::create(**context);
        ASSERT_TRUE(a && b && c);
        auto group = std::make_shared<ButtonGroup>();
        ASSERT_TRUE((*a)->set_button_group(group));
        ASSERT_TRUE((*a)->set_button_group(group, 12));
        ASSERT_TRUE((*b)->set_button_group(group));
        ASSERT_TRUE((*c)->set_button_group(group, 0));
        ASSERT_EQ(group->button_count(), 3u);
        ASSERT_TRUE(group->select(-1));
        EXPECT_TRUE((*a)->is_checked());
        EXPECT_EQ((*b)->button_group_id(), 0);
        EXPECT_EQ((*c)->button_group_id(), 1);
        (*b)->set_checked(true);
        ASSERT_TRUE(group->checked_button());
        EXPECT_EQ(&group->checked_button()->get(), a->get());
        ASSERT_TRUE(group->select(1));
        EXPECT_FALSE((*a)->is_checked());
        EXPECT_FALSE((*b)->is_checked());
        EXPECT_EQ(group->checked_id(), 1);
        auto full = std::make_shared<ButtonGroup>();
        constexpr int MAX_ID = std::numeric_limits<int>::max();
        ASSERT_TRUE((*a)->set_button_group(full, MAX_ID));
        EXPECT_FALSE((*c)->set_button_group(full));
        EXPECT_FALSE((*c)->set_button_group(full, MAX_ID));
        EXPECT_EQ(group->checked_id(), 1);
        EXPECT_EQ((*c)->button_group(), group);
        ASSERT_TRUE((*c)->set_button_group(full, std::numeric_limits<int>::min()));
        EXPECT_FALSE(group->checked_button());
        EXPECT_EQ(full->checked_id(), std::numeric_limits<int>::min());
        full.reset();
        EXPECT_FALSE((*c)->button_group());
        ASSERT_TRUE((*c)->set_button_group(group, 1));
        group->set_toggle(true);
        int calls = 0;
        group->set_callback([&](Widget&) -> std::expected<void, StarException> {
            ++calls;
            if (calls == 1)
                return std::unexpected(GuiException("selection failed"));
            if (calls == 2)
                return group->select(1);
            return {};
        });
        ASSERT_TRUE((*b)->set_pressed(true));
        EXPECT_FALSE((*b)->set_pressed(false));
        EXPECT_FALSE((*b)->is_pressed());
        EXPECT_EQ(group->checked_id(), 0);
        ASSERT_TRUE(group->select(0));
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE((*b)->check());
        EXPECT_EQ(calls, 3);
        EXPECT_EQ(group->checked_id(), 1);
        ASSERT_TRUE((*c)->check());
        EXPECT_FALSE(group->checked_button());
        EXPECT_EQ(calls, 4);
    });

std::expected<std::shared_ptr<GuiContext>, StarException> text_editor_context(GameTest& fixture) {
    auto configuration = fixture.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto configured = (*configuration)->set("bindings", JsonObject{});
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return GuiContext::create(fixture.root(), {}, {});
}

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

std::expected<std::shared_ptr<Font>, StarException> clone_test_font(Assets const& assets,
                                                                    String const& path) {
    auto source = assets.font(path);
    if (!source)
        return std::unexpected(std::move(source.error()));
    return (*source)->clone();
}

const GameTestRegistration REPLACE_NAMED_FONT(
    "FontTextureGroup", "NamedSelectionSurvivesReplacementAndRejectedCandidate",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto hobo = clone_test_font(**assets, "/hobo.ttf");
        auto mono = clone_test_font(**assets, "/font/unifont.woff2");
        ASSERT_TRUE(hobo) << hobo.error().what();
        ASSERT_TRUE(mono) << mono.error().what();
        auto narrow = (*hobo)->width(U'i', 32);
        auto wide = (*mono)->width(U'i', 32);
        ASSERT_TRUE(narrow);
        ASSERT_TRUE(wide);
        ASSERT_NE(*narrow, *wide);

        FontTextureGroup group(fixture.root(), {});
        FontTextureGroup::FontSet first;
        ASSERT_TRUE(first.insert_or_assign("base", *hobo));
        ASSERT_TRUE(first.insert_or_assign("chosen", *hobo));
        ASSERT_TRUE(group.replace_fonts(std::move(first), "base", "", ""));
        ASSERT_TRUE(group.select_font("cHoSeN"));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);

        FontTextureGroup::FontSet second;
        ASSERT_TRUE(second.insert_or_assign("base", *hobo));
        ASSERT_TRUE(second.insert_or_assign("CHOSEN", *hobo));
        ASSERT_TRUE(second.insert_or_assign("chosen", *mono));
        ASSERT_TRUE(group.replace_fonts(std::move(second), "BASE", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
        ASSERT_TRUE(group.select_font("cHoSeN"));  // Must not skip a required rebinding.
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);

        FontTextureGroup::FontSet rejected;
        ASSERT_TRUE(rejected.insert_or_assign("chosen", *hobo));
        EXPECT_FALSE(group.replace_fonts(std::move(rejected), "no-default", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
        ASSERT_TRUE(group.select_font(""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);
        ASSERT_TRUE(group.select_font("chosen"));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);

        FontTextureGroup::FontSet removed;
        ASSERT_TRUE(removed.insert_or_assign("base", *hobo));
        ASSERT_TRUE(group.replace_fonts(std::move(removed), "base", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);
        FontTextureGroup::FontSet restored;
        ASSERT_TRUE(restored.insert_or_assign("base", *hobo));
        ASSERT_TRUE(restored.insert_or_assign("chosen", *mono));
        ASSERT_TRUE(group.replace_fonts(std::move(restored), "base", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
    });

const GameTestRegistration REPLACE_FIXED_FONTS(
    "FontTextureGroup", "AbsentFixedRolesNeverUsePreviousFaces", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto base = clone_test_font(**assets, "/hobo.ttf");
        ASSERT_TRUE(base) << base.error().what();
        ASSERT_FALSE((*base)->exists(U'中'));
        FontTextureGroup group(fixture.root(), {});
        std::weak_ptr<Font> fallbackLifetime, emojiLifetime;
        {
            auto fallback = clone_test_font(**assets, "/font/unifont.woff2");
            auto emoji = clone_test_font(**assets, "/font/twemoji.woff2");
            ASSERT_TRUE(fallback) << fallback.error().what();
            ASSERT_TRUE(emoji) << emoji.error().what();
            ASSERT_TRUE((*fallback)->exists(U'中'));
            ASSERT_TRUE((*emoji)->exists(U'☀'));
            fallbackLifetime = *fallback;
            emojiLifetime = *emoji;
            FontTextureGroup::FontSet first;
            ASSERT_TRUE(first.insert_or_assign("base", *base));
            ASSERT_TRUE(first.insert_or_assign("fallback", *fallback));
            ASSERT_TRUE(first.insert_or_assign("emoji", *emoji));
            ASSERT_TRUE(group.replace_fonts(std::move(first), "base", "fallback", "emoji"));
            auto fallbackWidth = (*fallback)->width(U'中', 32);
            auto emojiWidth = (*emoji)->width(U'☀', 32);
            ASSERT_TRUE(fallbackWidth);
            ASSERT_TRUE(emojiWidth);
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallbackWidth);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emojiWidth);
            FontTextureGroup::FontSet invalid;
            ASSERT_TRUE(invalid.insert_or_assign("base", *base));
            EXPECT_FALSE(group.replace_fonts(std::move(invalid), "base", "fallback",
                                             String(std::string_view("\xff", 1))));
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallbackWidth);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emojiWidth);
        }
        ASSERT_FALSE(fallbackLifetime.expired());
        ASSERT_FALSE(emojiLifetime.expired());
        FontTextureGroup::FontSet second;
        ASSERT_TRUE(second.insert_or_assign("base", *base));
        ASSERT_TRUE(group.replace_fonts(std::move(second), "base", "fallback", "emoji"));
        EXPECT_TRUE(fallbackLifetime.expired());
        EXPECT_TRUE(emojiLifetime.expired());
        auto missing = (*base)->width(U'中', 32);
        ASSERT_TRUE(missing);
        EXPECT_EQ(group.glyph_width(U'中', 32).value_or(~0u), *missing);
        EXPECT_FALSE(group.glyph_width(U'☀', 32));  // Cold-start missing-emoji behavior.
    });

const GameTestRegistration TEXT_FONT_RELOAD_RETRY(
    "TextPainter", "RetriesFailedFontReloadAcrossPublications", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto patch = File::relative_to(overlay, "interface.config.patch");
        auto face = File::relative_to(overlay, "replacement.woff2");
        auto original = fixture.root().assets();
        ASSERT_TRUE(original);
        auto replacement = (*original)->bytes("/font/unifont.woff2");
        ASSERT_TRUE(replacement) << replacement.error().what();
        ASSERT_TRUE(File::write_file(**replacement, face));
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"hobo"}})"), patch));
        auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                 "font-reload.config");
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto painter = TextPainter::create(root, {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        (*painter)->set_font_size(32);
        auto before = (*painter)->glyph_width(U'i');
        auto after = (*painter)->string_width("^font=replacement;i");
        ASSERT_TRUE(before);
        ASSERT_TRUE(after);
        ASSERT_NE(*before, *after);

        auto old = root.content().capture();
        auto revision = (*painter)->font_revision();
        ASSERT_TRUE(revision);
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"missing"}})"), patch));
        {
            auto binding = old.bind();
            ASSERT_TRUE(root.hot_reload());
            EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *before);
            EXPECT_EQ((*painter)->font_revision().value_or(0), *revision);
        }
        EXPECT_FALSE((*painter)->glyph_width(U'i'));
        EXPECT_FALSE((*painter)->determine_text_size("i", {}));
        {
            auto binding = old.bind();
            EXPECT_EQ((*painter)->font_revision().value_or(0), *revision);
        }

        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":false}})"), patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->string_width("i"));
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"replacement"}})"), patch));
        ASSERT_TRUE(File::write_file(String("invalid font"), face));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->determine_line_size("i", {}));
        ASSERT_TRUE(File::write_file(**replacement, face));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"font":{"defaultFont":"replacement","replacement":{"alphaThreshold":256}}})"),
            patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->glyph_width(U'i'));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"font":{"defaultFont":"replacement","replacement":{"alphaThreshold":255}}})"),
            patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *after);
        {
            auto binding = old.bind();
            EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *before);
        }
        EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *after);
    });

const GameTestRegistration TEXT_VISIBLE_ALIGNMENT(
    "TextPainter", "VisibleLimitAlignsRichTextWithSavedAndSwitchedFonts", [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(32);
        ASSERT_TRUE(text.set_font("hobo"));
        ASSERT_TRUE(text.apply_commands("set"));
        auto narrow = text.glyph_width(U'i');
        ASSERT_TRUE(text.set_font("unifont"));
        auto wide = text.glyph_width(U'i');
        auto ideograph = text.glyph_width(U'界');
        ASSERT_TRUE(narrow);
        ASSERT_TRUE(wide);
        ASSERT_TRUE(ideograph);
        ASSERT_NE(*narrow, *wide);
        StringView rich("^red;i^reset;i\x1b"
                        "font=unifont,set;界^font=hobo,reset;iWWW");
        int width = *narrow + 2 * *wide + *ideograph;
        for (auto anchor : {HorizontalAnchor::HMidAnchor, HorizontalAnchor::RightAnchor}) {
            TextPositioning position({200, 40}, anchor, VerticalAnchor::BottomAnchor, {}, 4);
            auto line = text.determine_line_size(rich, position);
            ASSERT_TRUE(line) << line.error().what();
            int offset = anchor == HorizontalAnchor::RightAnchor ? width : width / 2;
            EXPECT_EQ(*line, RectF::with_size(Vec2F(200 - offset, 40), Vec2F(width, 32)));
            position.charLimit = 0;
            auto empty = text.determine_line_size(rich, position);
            ASSERT_TRUE(empty);
            EXPECT_EQ(*empty, RectF(position.pos, position.pos));
        }
    });

const GameTestRegistration TEXT_EXPLICIT_BREAKS(
    "TextPainter", "UnwrappedLayoutValidatesHiddenTextAndRespectsCommandBoundaries",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_line_spacing(1.0f);
        auto block = text.determine_text_size("A^ignored\ncommand;\v\nA\n", {});
        auto line = text.determine_line_size("A", {});
        ASSERT_TRUE(block) << block.error().what();
        ASSERT_TRUE(line);
        EXPECT_EQ(block->width(), line->width());
        EXPECT_EQ(block->height(), 3 * line->height());

        TextPositioning position;
        position.charLimit = 1;
        EXPECT_FALSE(text.determine_text_size("AB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\rB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\nB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\n^font=\xff;B", position));
        auto stopped = text.process_wrap_text("A\nB\xff", {}, [](StringView line, unsigned index) {
            EXPECT_EQ(line.utf8(), "A");
            EXPECT_EQ(index, 0u);
            return false;
        });
        ASSERT_TRUE(stopped) << stopped.error().what();
        EXPECT_FALSE(*stopped);
    });

const GameTestRegistration TEXT_OVERSIZED_GLYPHS(
    "TextPainter", "OversizedFirstGlyphKeepsCommandsWithoutAddingBlankLines",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(16);
        text.set_line_spacing(1);
        auto width = text.glyph_width(U'界');
        ASSERT_TRUE(width);
        ASSERT_GT(*width, 1);
        for (unsigned limit : {0u, static_cast<unsigned>(*width - 1)}) {
            auto lines = text.wrap_text_views("\n^red;界界", limit);
            ASSERT_TRUE(lines) << lines.error().what();
            ASSERT_EQ(lines->size(), 3u);
            EXPECT_TRUE((*lines)[0].empty());
            EXPECT_EQ((*lines)[1].utf8(), "^red;界");
            EXPECT_EQ((*lines)[2].utf8(), "界");
            TextPositioning pos({100, 80}, HorizontalAnchor::RightAnchor,
                                VerticalAnchor::VMidAnchor, limit);
            auto bounds = text.determine_text_size("^red;界界", pos);
            ASSERT_TRUE(bounds) << bounds.error().what();
            EXPECT_EQ(*bounds, RectF::with_size(Vec2F(100 - *width, 64), Vec2F(*width, 32)));
        }

        unsigned limit = 0;
        unsigned visits = 0;
        auto wrapped =
            text.process_wrap_text("界界界", std::ref(limit), [&](StringView line, unsigned index) {
                EXPECT_EQ(index, visits++);
                EXPECT_EQ(line.utf8(), index == 0 ? "界" : "界界");
                limit = 2 * *width;
                return true;
            });
        ASSERT_TRUE(wrapped);
        EXPECT_TRUE(*wrapped);
        EXPECT_EQ(visits, 2u);
    });

const GameTestRegistration
    TEXT_CRLF("TextPainter", "CarriageReturnsTakeNeitherWidthNorVisibleBudget",
              [](GameTest& fixture) {
                  auto painter = TextPainter::create(fixture.root(), {}, {});
                  ASSERT_TRUE(painter) << painter.error().what();
                  auto& text = **painter;
                  auto width = text.string_width("AB");
                  ASSERT_TRUE(width);
                  EXPECT_EQ(text.string_width("A\rB", 2).value_or(-1), *width);
                  TextPositioning pos({400, 300}, HorizontalAnchor::RightAnchor,
                                      VerticalAnchor::TopAnchor, *width);
                  auto expected = text.determine_text_size("AB\nAB", pos);
                  auto block = text.determine_text_size("A\rB\r\nAB", pos);
                  ASSERT_TRUE(expected);
                  ASSERT_TRUE(block) << block.error().what();
                  EXPECT_EQ(*block, *expected);
                  auto views = text.wrap_text_views("AB\r\n\r\n", *width);
                  auto owned = text.wrap_text("AB\r\n\r\n", *width);
                  ASSERT_TRUE(views);
                  ASSERT_TRUE(owned);
                  ASSERT_EQ(views->size(), 2u);
                  EXPECT_EQ((*views)[0].utf8(), "AB");
                  EXPECT_TRUE((*views)[1].empty());
                  ASSERT_EQ(owned->size(), 1u);
                  EXPECT_EQ((*owned)[0], "AB");

                  pos.charLimit = 2;
                  auto line = text.determine_line_size("AB", pos);
                  auto prefix = text.determine_text_size("A\rB\r\nAB", pos);
                  ASSERT_TRUE(line);
                  ASSERT_TRUE(prefix);
                  EXPECT_EQ(*prefix, *line);
              });

const GameTestRegistration TEXT_WRAPPED_WIDTHS(
    "TextPainter", "WrappedAlignmentExcludesSeparatorsAndUnrevealedSuffixes",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(32);
        text.set_line_spacing(0.5f);
        ASSERT_TRUE(text.set_font("hobo"));
        auto width = text.string_width("^font=unifont;iii");
        ASSERT_TRUE(width);
        for (auto anchor : {HorizontalAnchor::RightAnchor, HorizontalAnchor::HMidAnchor}) {
            TextPositioning pos({400, 300}, anchor, VerticalAnchor::BottomAnchor, *width);
            StringView rich("^font=unifont,set;iii ^font=hobo;i^reset;i");
            auto wrapped = text.determine_text_size(rich, pos);
            ASSERT_TRUE(wrapped) << wrapped.error().what();
            auto explicitBreak = pos;
            explicitBreak.wrapWidth.reset();
            auto expected = text.determine_text_size("^font=unifont,set;iii\n^font=hobo;i^reset;i",
                                                     explicitBreak);
            ASSERT_TRUE(expected);
            EXPECT_EQ(*wrapped, *expected);
            EXPECT_EQ(wrapped->height(), 48);
            pos.charLimit = 1;
            auto limited = text.determine_text_size(rich, pos);
            auto first = text.determine_line_size("^font=unifont;i", pos.translated({0, 16}));
            ASSERT_TRUE(limited);
            ASSERT_TRUE(first);
            EXPECT_EQ(*limited, *first);
        }
    });

const GameTestRegistration
    TEXT_LAYOUT_RANGE("TextPainter", "RejectsInvalidSpacingAndUnrepresentableHeight",
                      [](GameTest& fixture) {
                          auto painter = TextPainter::create(fixture.root(), {}, {});
                          ASSERT_TRUE(painter) << painter.error().what();
                          auto& text = **painter;
                          text.set_font_size(16);
                          for (float spacing : {-0.5f, std::numeric_limits<float>::quiet_NaN(),
                                                std::numeric_limits<float>::infinity(),
                                                std::numeric_limits<float>::max(), 1.0e9f}) {
                              text.set_line_spacing(spacing);
                              EXPECT_FALSE(text.determine_text_size("A\nB", {}));
                          }
                          text.set_line_spacing(0.0f);
                          auto overlap = text.determine_text_size("A\nB", {});
                          ASSERT_TRUE(overlap);
                          EXPECT_EQ(overlap->height(), 16);
                          text.set_font_size(std::numeric_limits<unsigned>::max());
                          EXPECT_FALSE(text.determine_text_size("A", {}));
                      });

const GameTestRegistration TRAILING_WRAP_SEPARATOR(
    "TextPainter", "TrailingWrapSeparatorDoesNotAddALine", [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto width = (*painter)->string_width("Tip");
        ASSERT_TRUE(width);
        TextPositioning position;
        position.wrapWidth = *width;
        auto singleLine = (*painter)->determine_line_size("Tip", position);
        ASSERT_TRUE(singleLine);
        for (StringView text : {StringView("Tip "), StringView("Tip\t")}) {
            auto block = (*painter)->determine_text_size(text, position);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(*block, *singleLine);
        }
        auto lines = (*painter)->wrap_text_views("Tip\n\nTip ", position.wrapWidth);
        ASSERT_TRUE(lines);
        ASSERT_EQ(lines->size(), 3u);
        EXPECT_TRUE((*lines)[1].empty());
        EXPECT_EQ(lines->back().utf8(), "Tip");
    });

const GameTestRegistration
    MEASUREMENT_FONTS("TextPainter", "MeasurementCommandsDoNotMutateTheActiveOrSavedStyle",
                      [](GameTest& fixture) {
                          // No renderer or texture group: even layered directives may only measure.
                          auto painter = TextPainter::create(fixture.root(), {}, {});
                          ASSERT_TRUE(painter) << painter.error().what();
                          TextStyle style;
                          style.font = "hobo";
                          style.fontSize = 32;
                          style.backDirectives = String("?border=1;ff0000");
                          auto active = (*painter)->set_text_style(style);
                          ASSERT_TRUE(active);
                          ASSERT_TRUE((*painter)->apply_commands("set"));
                          auto primary = (*painter)->glyph_width(U'i');
                          ASSERT_TRUE(primary);
                          auto other = (*painter)->string_width("^font=unifont;i");
                          ASSERT_TRUE(other);
                          ASSERT_NE(*primary, *other);
                          StringView text("^font=unifont,set;i^font=hobo;i^reset;i");
                          auto line = (*painter)->determine_line_size(text, TextPositioning{});
                          ASSERT_TRUE(line) << line.error().what();
                          EXPECT_EQ(line->width(), 2 * *other + *primary);
                          auto block = (*painter)->determine_text_size(text, TextPositioning{});
                          ASSERT_TRUE(block) << block.error().what();
                          EXPECT_EQ(block->width(), line->width());
                          EXPECT_EQ(active->get().font, "hobo");
                          ASSERT_TRUE((*painter)->set_font("unifont"));
                          ASSERT_TRUE((*painter)->reload_fonts());
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->set_font("unifont"));
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->apply_commands("reset"));
                          EXPECT_EQ(active->get().font, "hobo");
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *primary);
                      });

const GameTestRegistration TEXT_DIRECTIVE_ALIASES(
    "TextDirectives", "ApplyingStylesDoesNotMutateSharedBorderSyntax", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        // Style installation and measurement use real asset-backed fonts without a
        // renderer. Pixel/cache policy is exercised separately in the native GUI gate.
        auto painter = TextPainter::create((*context)->root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        TextStyle style;
        style.directives = String("?border=1;ff0000");
        style.backDirectives = String("?outline=2;00ff00");
        TextStyle alias = style;
        auto const& frontEntries = style.directives.entries();
        auto const& backEntries = style.backDirectives.entries();
        ASSERT_FALSE(frontEntries.empty());
        ASSERT_FALSE(backEntries.empty());
        auto const& front = style.directives.entry_operation(frontEntries.back());
        auto const& back = style.backDirectives.entry_operation(backEntries.back());
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(front));
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(back));
        EXPECT_FALSE(std::get<BorderImageOperation>(front).includeTransparent);
        EXPECT_FALSE(std::get<BorderImageOperation>(back).includeTransparent);
        Image before = Image::filled({2, 2}, {200, 100, 50, 128});
        ASSERT_TRUE(process_image_operation(front, before));

        auto applied = (*painter)->set_text_style(style);
        ASSERT_TRUE(applied) << applied.error().what();
        auto measured = (*painter)->determine_text_size("Aliased style", TextPositioning{});
        ASSERT_TRUE(measured) << measured.error().what();
        for (auto const& candidate :
             {std::cref(style), std::cref(alias), std::cref(applied->get())}) {
            for (auto const& directives : {std::cref(candidate.get().directives),
                                           std::cref(candidate.get().backDirectives)}) {
                for (auto const& entry : directives.get().entries()) {
                    auto const& operation = directives.get().entry_operation(entry);
                    if (std::holds_alternative<BorderImageOperation>(operation))
                        EXPECT_FALSE(std::get<BorderImageOperation>(operation).includeTransparent);
                }
            }
        }
        Image after = Image::filled({2, 2}, {200, 100, 50, 128});
        ASSERT_TRUE(
            process_image_operation(alias.directives.entry_operation(frontEntries.back()), after));
        EXPECT_EQ(before.size(), after.size());
        EXPECT_TRUE(std::ranges::equal(before.span(), after.span()));

        ASSERT_TRUE((*painter)->set_processing_directives("?border=3;0000ff"));
        ASSERT_TRUE((*painter)->set_processing_directives("?outline=4;ffffff", true));
        for (auto const& directives :
             {std::cref(applied->get().directives), std::cref(applied->get().backDirectives)}) {
            auto const& entry = directives.get().entries().back();
            auto const& operation = directives.get().entry_operation(entry);
            ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(operation));
            EXPECT_FALSE(std::get<BorderImageOperation>(operation).includeTransparent);
        }
        EXPECT_TRUE(style.directives.equals(alias.directives));
        EXPECT_FALSE(std::get<BorderImageOperation>(front).includeTransparent);
        EXPECT_FALSE(std::get<BorderImageOperation>(back).includeTransparent);
    });

TEST(PaneAnchorMath, OddDimensionsAndOversizedPanesKeepIntegerOrigins) {
    struct AnchorCase {
        PaneAnchor anchor;
        Vec2I normal;
        Vec2I oversized;
    };
    for (auto const& test : std::to_array<AnchorCase>({
             {PaneAnchor::None, {0, 0}, {0, 0}},
             {PaneAnchor::BottomLeft, {0, 0}, {0, 0}},
             {PaneAnchor::BottomRight, {699, 0}, {-3, 0}},
             {PaneAnchor::TopLeft, {0, 399}, {0, -5}},
             {PaneAnchor::TopRight, {699, 399}, {-3, -5}},
             {PaneAnchor::CenterBottom, {349, 0}, {-1, 0}},
             {PaneAnchor::CenterTop, {349, 399}, {-1, -5}},
             {PaneAnchor::CenterLeft, {0, 199}, {0, -2}},
             {PaneAnchor::CenterRight, {699, 199}, {-3, -2}},
             {PaneAnchor::Center, {349, 199}, {-1, -2}},
         })) {
        SCOPED_TRACE(std::to_underlying(test.anchor));
        EXPECT_EQ(pane_anchor_base(test.anchor, {801, 603}, {102, 204}), test.normal);
        EXPECT_EQ(pane_anchor_base(test.anchor, {801, 603}, {804, 608}), test.oversized);
    }
}

const GameTestRegistration PANE_POSITION_QUERY_FAILURE(
    "PaneAnchor", "LuaPositionQueriesFailBeforeChangingAnyAnchorPosition", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane) << pane.error().what();
        auto callbacks = (*pane)->make_pane_callbacks();
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        ASSERT_TRUE(lua->set_callbacks("pane", *callbacks));
        for (auto anchor : {PaneAnchor::None, PaneAnchor::BottomLeft, PaneAnchor::BottomRight,
                            PaneAnchor::TopLeft, PaneAnchor::TopRight, PaneAnchor::CenterBottom,
                            PaneAnchor::CenterTop, PaneAnchor::CenterLeft, PaneAnchor::CenterRight,
                            PaneAnchor::Center}) {
            SCOPED_TRACE(std::to_underlying(anchor));
            (*pane)->set_anchor(anchor);
            (*pane)->set_size({102, 204});
            (*pane)->set_anchor_offset({-23, -17});
            (*pane)->set_position({-7, 11});
            // Even the zero-base Lua anchors require a live window query.
            EXPECT_FALSE(lua->eval<Json>("return pane.getScreenPosition()"));
            EXPECT_FALSE(lua->eval<Json>("pane.setScreenPosition({-111, -53})"));
            EXPECT_EQ((*pane)->relative_position(), (Vec2I{-7, 11}));
            EXPECT_EQ((*pane)->anchor_offset(), (Vec2I{-23, -17}));
            EXPECT_EQ((*pane)->anchor(), anchor);
        }
    });

const GameTestRegistration GUI_HEADLESS_SERVICES(
    "GuiContext", "HeadlessInputAndUnavailableServices", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto& gui = **context;
        EXPECT_FLOAT_EQ(gui.get_display_scale(), 1.0f);
        EXPECT_EQ(gui.mouse_position(MouseMoveEvent{{}, {7.5f, -2.5f}}), (Vec2I{7, -2}));
        EXPECT_TRUE(gui.get_clipboard().empty());
        EXPECT_FALSE(gui.set_clipboard("test"));
        EXPECT_FALSE(gui.set_clipboard_image(Image::filled({1, 1}, Vec4B::filled(255)), {}));
        EXPECT_FALSE(gui.set_clipboard_file("/test.png"));

        auto cursor = InterfaceCursor::create(gui);
        ASSERT_TRUE(cursor) << cursor.error().what();
        auto drawable = (*cursor)->drawable();
        ASSERT_TRUE(drawable) << drawable.error().what();
        EXPECT_FALSE(gui.try_set_cursor(*drawable, (*cursor)->offset(), 1).value_or(true));

        String const sound = "/sfx/interface/voice_on.ogg";
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto audio = (*assets)->audio(sound);
        ASSERT_TRUE(audio) << audio.error().what();
        auto instance = AudioInstance::create(**audio);
        ASSERT_TRUE(instance) << instance.error().what();
        EXPECT_FALSE(gui.play_audio(*instance));
        EXPECT_FALSE(gui.play_audio(sound));
        EXPECT_TRUE(gui.play_optional_audio(sound));
    });

#if defined(__linux__)
void exercise_gui_cursor_reload(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto writeCursor = [&](Vec2U size) {
        Buffer png;
        return Image::filled(size, Vec4B::filled(255)).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, "gui-cursor.png"));
    };
    ASSERT_TRUE(writeCursor({8, 8}));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "gui-cursor.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    Drawable cursor;
    cursor.part.emplace<Drawable::ImagePart>().image = "/gui-cursor.png";
    auto hardware = [&](Vec2I hotspot, float scale, bool expected) {
        auto result = gui.try_set_cursor(cursor, hotspot, scale);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(*result, expected);
    };
    hardware({4, 2}, 1, true);
    cursor.image_part().image = "/gui-cursor.png?flipx";
    hardware({4, 2}, 1, true);
    hardware({8, 2}, 1, false);
    hardware({4, 2}, 0, false);
    hardware({4, 2}, 1, true);
    application.app_controller()->set_cursor_hardware(false);
    hardware({4, 2}, 1, false);
    application.app_controller()->set_cursor_hardware(true);
    hardware({4, 2}, 1, true);

    // The same ID, scale and hotspot no longer fit the reloaded image.
    ASSERT_TRUE(writeCursor({3, 8}));
    ASSERT_TRUE(root.hot_reload());
    hardware({4, 2}, 1, false);
    hardware({2, 2}, 1, true);
}

const GameTestRegistration GUI_CURSOR_RELOAD(
    "GuiContext", "CursorRechecksPlatformStateAndReloadedImage",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_gui_cursor_reload); });
#endif

const GameTestRegistration GUI_READER_COMMON(
    "GuiReader", "RectOverridesInvalidGeometryAndExplicitNullIsNotMissing", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        auto spec = Json::parse(R"({
            "type":"widget", "rect":[-3,5,8,12], "size":null, "position":"invalid",
            "children":{"inside":{"type":"widget","position":[4,1],"visible":false}}
        })");
        ASSERT_TRUE(spec);
        auto outer = reader.make_single("outer", *spec);
        ASSERT_TRUE(outer) << outer.error().what();
        EXPECT_EQ((*outer)->relative_position(), Vec2I(-3, 5));
        EXPECT_EQ((*outer)->size(), Vec2I(11, 7));
        auto inside = (*outer)->require_child("inside");
        ASSERT_TRUE(inside);
        EXPECT_EQ((*inside)->relative_position(), Vec2I(4, 1));
        EXPECT_FALSE((*inside)->visibility());

        for (auto key : {"rect", "size", "position", "visible"}) {
            SCOPED_TRACE(key);
            auto invalid =
                reader.make_single("outer", JsonObject{{"type", "widget"},
                                                       {String(std::string_view(key)), Json{}}});
            ASSERT_FALSE(invalid);
            EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
        }
    });

const GameTestRegistration GUI_MOUSE_POSITION(
    "GuiContext", "OnlyFourMouseEventsConvertFractionalPixels", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        for (InputEvent const& event :
             {InputEvent{MouseMoveEvent{{999, -999}, {-12.9f, 8.9f}}},
              InputEvent{MouseButtonDownEvent{MouseButton::Left, {-12.9f, 8.9f}}},
              InputEvent{MouseButtonUpEvent{MouseButton::Right, {-12.9f, 8.9f}}},
              InputEvent{MouseWheelEvent{MouseWheel::Down, {-12.9f, 8.9f}}}}) {
            EXPECT_EQ((*context)->mouse_position(event, 1.25f), (Vec2I{-10, 7}));
        }
        for (InputEvent const& event :
             {InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{KeyUpEvent{Key::A}},
              InputEvent{TextInputEvent{"中"}},
              InputEvent{ControllerAxisEvent{0, ControllerAxis::LeftX, 0.5f}},
              InputEvent{ControllerButtonDownEvent{0, ControllerButton::A}},
              InputEvent{ControllerButtonUpEvent{0, ControllerButton::A}}}) {
            EXPECT_FALSE((*context)->mouse_position(event, 1.25f));
        }
    });

std::expected<std::shared_ptr<TextBoxWidget>, StarException> text_editor(GuiContext& context,
                                                                         String const& text) {
    return TextBoxWidget::create(context, text, "",
                                 [](Widget&) -> std::expected<void, StarException> { return {}; });
}

#if defined(__linux__)
void exercise_editor_metrics(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1.5f);
    TextStyle style;
    style.fontSize = 16;
    style.font = "hobo";
    ASSERT_TRUE(gui.set_text_style(style));
    auto initial = gui.string_width("iii");
    ASSERT_TRUE(initial);
    TextStyle other = style;
    other.font = "unifont";
    for (float ratio :
         {0.f, -1.f, 0.01f, std::numeric_limits<float>::infinity(),
          std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::max()}) {
        EXPECT_FALSE(gui.set_font_size(16, ratio));
        EXPECT_FALSE(gui.set_text_style(other, ratio));
        EXPECT_EQ(gui.string_width("iii").value_or(-1), *initial);
    }
    String const prefix = "界^font=unifont;";
    auto start = prefix.length();
    ASSERT_TRUE(start);
    auto before = gui.string_width(prefix);
    auto full = gui.string_width("界^font=unifont;iii");
    ASSERT_TRUE(before);
    ASSERT_TRUE(full);
    auto created = text_editor(gui, "界^font=unifont;iii");
    ASSERT_TRUE(created);
    auto& editor = **created;
    editor.set_text_style(style);
    editor.set_text_align(HorizontalAnchor::HMidAnchor);
    ASSERT_TRUE(editor.set_selection(*start + 3, *start));
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-999), *before - *full / 2);
    RectI region(Vec2I{}, Vec2I(640, 480));
    // Warm glyphs before inspecting the selection: texture creation can flush quads.
    ASSERT_TRUE(editor.render(region));
    ASSERT_TRUE(editor.set_selection(*start, *start + 3));
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-999), *full - *full / 2);
    ASSERT_TRUE(editor.render(region));
    auto const& draws = application.renderer()->immediate_primitives();
    auto selected = std::ranges::find_if(draws, [](auto const& primitive) {
        return std::holds_alternative<RenderQuad>(primitive) &&
               std::get<RenderQuad>(primitive).a.color == Vec4B(70, 100, 180, 160);
    });
    ASSERT_NE(selected, draws.end());
    auto const& quad = std::get<RenderQuad>(*selected);
    EXPECT_FLOAT_EQ(quad.c.screenCoordinate[0] - quad.a.screenCoordinate[0],
                    std::floor((*full - *before) / 1.5f) * 1.5f);

    auto multiline = text_editor(gui, "界\né\v");
    ASSERT_TRUE(multiline);
    auto state = (*multiline)->editor_state();
    ASSERT_TRUE(state);
    EXPECT_EQ(state->get<String>("displayText").value_or(String()), "界↵é↵");
    (*multiline)->set_hidden(true);
    ASSERT_TRUE((*multiline)->set_cursor_position(3));
    (*multiline)->set_text_style(style);
    auto masked = (*multiline)->editor_state();
    ASSERT_TRUE(masked);
    EXPECT_EQ(masked->get<String>("displayText").value_or(String()), "****");
    ASSERT_TRUE(gui.set_text_style(style));
    auto stars = gui.string_width("***");
    ASSERT_TRUE(stars);
    EXPECT_FLOAT_EQ(masked->get<float>("cursorOffset").value_or(-1), *stars / 1.5f);

    ASSERT_TRUE(editor.focus());
    editor.set_max_width(4);
    editor.set_text_align(HorizontalAnchor::LeftAnchor);
    auto area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 6);
    editor.set_text_align(HorizontalAnchor::RightAnchor);
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 15);
    ASSERT_TRUE(editor.set_cursor_position(0));
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 9);
    editor.set_text_align(HorizontalAnchor::HMidAnchor);
    editor.set_overfill_mode(false);
    auto offset = editor.get_cursor_draw_offset();
    ASSERT_TRUE(offset);
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, std::round(7.5 + *offset));
    gui.set_interface_scale(1.f);
    ASSERT_TRUE(editor.set_cursor_position(999));
    editor.set_text_align(HorizontalAnchor::LeftAnchor);
    ASSERT_TRUE(gui.set_text_style(style));
    auto resized = gui.string_width(editor.get_text());
    ASSERT_TRUE(resized);
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-1), *resized);
}

const GameTestRegistration TEXT_EDITOR_METRICS(
    "TextEditor", "ScaledRichSelectionMaskAndInvalidFontRatios",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_editor_metrics); });
#endif

void send_editor_event(TextBoxWidget& editor, InputEvent const& event) {
    auto handled = editor.send_event(event);
    ASSERT_TRUE(handled) << handled.error().what();
    EXPECT_TRUE(*handled);
}

const GameTestRegistration
    TEXT_EDITOR_UNICODE("TextEditor", "CommittedUnicodeReplacesSelectionWithoutDrawing",
                        [](GameTest& fixture) {
                            auto context = text_editor_context(fixture);
                            ASSERT_TRUE(context) << context.error().what();
                            auto created = text_editor(**context, "A中🙂Z");
                            ASSERT_TRUE(created) << created.error().what();
                            auto& editor = **created;
                            editor.set_editor_rendering(false);
                            ASSERT_TRUE(editor.focus());
                            auto capture = editor.keyboard_capture_mode();
                            ASSERT_TRUE(capture) << capture.error().what();
                            EXPECT_EQ(*capture, KeyboardCaptureMode::TextInput);
                            EXPECT_EQ(editor.get_cursor_position(), 4);

                            // Reversed endpoints are codepoint positions, not UTF-8 byte offsets.
                            ASSERT_TRUE(editor.set_selection(3, 1));
                            send_editor_event(editor, TextInputEvent{"é界"});
                            EXPECT_EQ(editor.get_text(), String("Aé界Z"));
                            EXPECT_EQ(editor.get_cursor_position(), 3);
                            // A second commit inserts rather than replacing the former selection.
                            send_editor_event(editor, TextInputEvent{"🙂"});
                            EXPECT_EQ(editor.get_text(), String("Aé界🙂Z"));
                            EXPECT_EQ(editor.get_cursor_position(), 4);
                        });

const GameTestRegistration TEXT_EDITOR_WORD_NAVIGATION(
    "TextEditor", "ControlArrowsCrossBomWhitespaceByCodepoint", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "中a\ufeff🙂b");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        for (int expected : {3, 5, 5}) {
            send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
        // Backward navigation stops at the preceding word's end, before the separator.
        for (int expected : {2, 0, 0}) {
            send_editor_event(editor, KeyDownEvent{Key::Left, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
    });

const GameTestRegistration TEXT_EDITOR_SELECTION_DELETE(
    "TextEditor", "RealShiftNavigationAndBothDeletionKeys", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "A中🙂Z");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"界"});
        EXPECT_EQ(editor.get_text(), String("A界Z"));

        auto reset = editor.set_text("A中🙂Z");
        ASSERT_TRUE(reset) << reset.error().what();
        ASSERT_TRUE(*reset);
        ASSERT_TRUE(editor.set_selection(3, 1));
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"🙂"});
        EXPECT_EQ(editor.get_text(), String("A🙂Z"));
    });

const GameTestRegistration TEXT_EDITOR_REJECTED_EDIT(
    "TextEditor", "RejectedInputAndDeletionRetainSelection", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "A中🙂Z");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        editor.set_regex("[A-Z中🙂]*");
        ASSERT_TRUE(editor.set_selection(3, 1));
        send_editor_event(editor, TextInputEvent{"1"});
        EXPECT_EQ(editor.get_text(), String("A中🙂Z"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        // This succeeds only if the rejected commit retained both selection endpoints.
        send_editor_event(editor, TextInputEvent{"Q"});
        EXPECT_EQ(editor.get_text(), String("AQZ"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        editor.set_regex("[A-Z中🙂]{3}");
        ASSERT_TRUE(editor.set_selection(1, 2));
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AQZ"));
        EXPECT_EQ(editor.get_cursor_position(), 2);
        // A rejected deletion must not turn this replacement into an insertion.
        send_editor_event(editor, TextInputEvent{"中"});
        EXPECT_EQ(editor.get_text(), String("A中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        // A rejected whole-field removal must not create a phantom selection.
        // The renderer-free fixture has no platform clipboard controller.
        editor.set_regex("[A-Z中🙂]{3,4}");
        ASSERT_TRUE(editor.set_cursor_position(1));
        auto rejected = editor.set_text("");
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(*rejected);
        EXPECT_EQ(editor.get_text(), String("A中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"Q"});
        EXPECT_EQ(editor.get_text(), String("AQ中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        editor.set_regex("(?:abc)?");
        ASSERT_TRUE(editor.set_text("abc").value_or(false));
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::LCtrl});
        EXPECT_EQ(editor.get_text(), "abc");
        editor.set_regex("[a-z]*");
        ASSERT_TRUE(editor.set_selection(3, 0));
        send_editor_event(editor, TextInputEvent{"abc"});
        EXPECT_EQ(editor.get_cursor_position(), 3);
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::LCtrl});
        EXPECT_TRUE(editor.get_text().empty());
        editor.set_regex("[");
        EXPECT_FALSE(editor.set_text("abc").has_value());
        editor.set_regex("[\\s\\S]*");
        ASSERT_TRUE(editor.set_text("abc").value_or(false));
        ASSERT_TRUE(editor.set_cursor_position(0));
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::LCtrl});
        EXPECT_TRUE(editor.get_text().empty());
    });

const GameTestRegistration TEXT_EDITOR_LEGACY(
    "TextEditor", "UnselectedEditingFocusAndSubmitRemainUnchanged", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "ab");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        auto unfocused = editor.send_event(TextInputEvent{"ignored"});
        ASSERT_TRUE(unfocused) << unfocused.error().what();
        EXPECT_FALSE(*unfocused);
        EXPECT_EQ(editor.get_text(), String("ab"));
        ASSERT_TRUE(editor.focus());

        send_editor_event(editor, TextInputEvent{"中"});
        send_editor_event(editor, KeyDownEvent{Key::Left, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a中"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        send_editor_event(editor, TextInputEvent{"b"});
        EXPECT_EQ(editor.get_text(), String("ba"));
        send_editor_event(editor, KeyDownEvent{Key::End, KeyMod::NoMod});
        EXPECT_EQ(editor.get_cursor_position(), 2);

        int submitted = 0;
        editor.set_on_enter_key_callback([&](Widget&) -> std::expected<void, StarException> {
            ++submitted;
            return {};
        });
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::NoMod});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba"));
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::LShift});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba\n"));
        EXPECT_EQ(editor.get_cursor_position(), 3);

        editor.set_on_enter_key_callback([&](Widget&) -> std::expected<void, StarException> {
            editor.set_on_enter_key_callback({});
            return editor.set_cursor_position(0);
        });
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::NoMod});
        EXPECT_EQ(editor.get_cursor_position(), 0);
        EXPECT_EQ(editor.send_event(KeyDownEvent{Key::Return, KeyMod::NoMod}), false);

        TextBoxWidget::Batch batch;
        auto make = [&] { return TextBoxWidget::create(**context, "", "", {}, std::ref(batch)); };
        auto first = make();
        ASSERT_TRUE(first);
        auto size = (*first)->size();
        (*first)->set_max_width(3);
        (*first)->set_font_size(21);
        auto second = make();
        ASSERT_TRUE(second);
        EXPECT_EQ((*second)->size(), size);
    });

class ScriptTestPane : public BaseScriptPane {
public:
    using BaseScriptPane::build_script_tooltip;
    using BaseScriptPane::construct;
    using BaseScriptPane::reader;
    static std::expected<std::shared_ptr<ScriptTestPane>, StarException>
    create(GuiContext& context, bool interactive = true) {
        return create(context, JsonObject{{"gui", JsonObject{}}, {"interactive", interactive}});
    }
    static std::expected<std::shared_ptr<ScriptTestPane>, StarException> create(GuiContext& context,
                                                                                Json config) {
        auto pane = std::shared_ptr<ScriptTestPane>(new ScriptTestPane(context));
        auto configured = pane->init(std::move(config));
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        return pane;
    }
    std::expected<std::optional<Json>, StarException> evaluate(String const& code) {
        return script.eval<Json>(code);
    }
    bool scripts_initialized() const {
        return script.initialized();
    }
private:
    explicit ScriptTestPane(GuiContext& context) : BaseScriptPane(context) {}
};

#if defined(__linux__)
void exercise_chat_history(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
    ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface/chat")));
    ASSERT_TRUE(File::write_file(String(R"({"config":{"chatHistoryLimit":3}})"),
                                 File::relative_to(overlay, "interface/chat/chat.config.patch")));
    // Observe only commands that the real log Canvas accepted; measurement and
    // drawing use its actual methods and the application's render-initialized fonts.
    ASSERT_TRUE(File::write_file(String(R"LUA(
    local initialize = init
    function init()
      local bind = widget.bindCanvas
      widget.bindCanvas = function(name)
        local surface = bind(name)
        if name ~= "log" then return surface end
        return setmetatable({}, {__index = function(_, method)
          return function(_, ...)
            local result = surface[method](surface, ...)
            if method == "clear" then drawn = {}
            elseif method == "drawText" then
              local text, placement = ...
              drawn[#drawn + 1] = {text = text:match("(%d+)$"), y = placement.position[2]}
            end
            return result
          end
        end})
      end
      initialize()
      widget.bindCanvas = bind
    end
    function message(n) return {context = {mode = "Broadcast"}, text = tostring(n)} end
    function assert_log(expected)
      assert(#storage.messages == #expected)
      for i, value in ipairs(expected) do assert(storage.messages[i].text == tostring(value)) end
    end
    function assert_drawn(expected)
      render()
      assert(#drawn == #expected)
      for i, value in ipairs(expected) do
        assert(drawn[i].text == tostring(value))
        assert(i == 1 or drawn[i-1].y < drawn[i].y)
      end
    end
  )LUA"),
                                 File::relative_to(overlay, "observe-chat.lua")));
    auto owned =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "chat.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto config = (*assets)->json("/interface/asterbound/chat/chat.config");
    ASSERT_TRUE(config);
    auto scripts = config->get<JsonArray>("scripts");
    ASSERT_TRUE(scripts);
    scripts->push_back("/observe-chat.lua");
    auto augmented = config->set("scripts", std::move(*scripts));
    ASSERT_TRUE(augmented);
    auto pane = ScriptTestPane::create(**context, *augmented);
    ASSERT_TRUE(pane) << pane.error().what();
    auto luaRoot = LuaRoot::create(root);
    ASSERT_TRUE(luaRoot);
    ASSERT_TRUE((*pane)->set_lua_root(*luaRoot));
    auto rootBindings = lua_bindings::make_root_callbacks(root);
    ASSERT_TRUE(rootBindings);
    ASSERT_TRUE((*pane)->add_callbacks("root", std::move(*rootBindings)));
    auto metadata = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    ASSERT_TRUE(metadata) << metadata.error().what();
    ASSERT_TRUE((*metadata)->set_metadata("chatHistory", JsonArray{"previous", "earlier"}));
    LuaCallbacks client;
    ASSERT_TRUE(client.register_callback(
        "storage", [storage = *metadata](String key) -> std::expected<LuaCallbacks, StarException> {
            LuaCallbacks scope;
            if (auto get = scope.register_callback("get",
                                                   [storage, key](Json) {
                                                       return storage->get_metadata(key);
                                                   });
                !get)
                return std::unexpected(std::move(get.error()));
            if (auto set =
                    scope.register_callback("set",
                                            [storage, key](Json value) {
                                                return storage->set_metadata(key, std::move(value));
                                            });
                !set)
                return std::unexpected(std::move(set.error()));
            return scope;
        }));
    ASSERT_TRUE((*pane)->add_callbacks("client", std::move(client)));
    PaneManager panes(**context);
    ASSERT_TRUE(panes.display_pane(PaneLayer::Hud, *pane, {}));
    auto check = [&](String const& code) {
        auto result = (*pane)->evaluate(code);
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(*result);
        EXPECT_EQ(**result, Json(true));
    };
    check(R"LUA(
    setCurrentChat("draft", true)
    incrementIndex()
    assert(currentChat() == "previous")
    -- Persist the exact message order of the old unversioned pane before restart.
    storage.messageOrderVersion = nil
    storage.messages = {message(3), message(2), message(1)}
    return true
  )LUA");
    ASSERT_TRUE((*pane)->stop_scripts());
    ASSERT_TRUE((*pane)->resume_scripts());
    check(R"LUA(
    assert_log({1, 2, 3})
    assert_drawn({3, 2, 1})
    assert(currentChat() == "previous")
    decrementIndex()
    assert(currentChat() == "draft")
    update(10000)
    assert(visible() == 0)
    receiveMessages({messages = {message(4), message(5)}, showPane = false})
    assert_log({3, 4, 5})
    assert(visible() == 0)
    assert_drawn({})
    addMessages({message(6)})
    assert(visible() == 1)
    assert_log({4, 5, 6})
    assert_drawn({6, 5, 4})
    scrollUp()
    assert(storage.scroll > 0)
    clear(2)
    assert(storage.scroll == 0)
    assert_log({4})
    assert_drawn({4})
    addMessages({message(7), message(8), message(9), message(10), message(11)})
    assert_log({9, 10, 11})
    addHistory("sent")
    return true
  )LUA");
    ASSERT_TRUE((*pane)->stop_scripts());
    ASSERT_TRUE((*pane)->resume_scripts());
    check(R"LUA(
    assert_log({9, 10, 11})
    assert_drawn({11, 10, 9})
    clear(0)
    assert_log({9, 10, 11})
    clear()
    assert_log({})
    assert_drawn({})
    assert(currentChat() == "draft")
    return true
  )LUA");
    check(R"LUA(
    addMessages({message(12)})
    startChat()
    setCurrentChat("A中文", true)
    assert_drawn({12})
    update(0.6)
    assert_drawn({12})
    assert(widget.getTextEditorState("input").cursor == 3)
    assert(onPointer({type = "buttonDown", button = 0, position = {44, 14}}))
    assert(onPointer({type = "move", position = {280, 14}}))
    assert(onPointer({type = "buttonUp", button = 0, position = {280, 14}}))
    local selection = widget.getTextEditorState("input")
    assert(selection.anchor == 0 and selection.cursor == 3)
    stopChat()
    assert(currentChat() == "")
    return true
  )LUA");
    auto history = (*metadata)->get_metadata("chatHistory");
    EXPECT_EQ(history, (JsonArray{"sent", "previous", "earlier"}));
    ASSERT_TRUE(panes.dismiss_all_panes());
}

const GameTestRegistration CHAT_HISTORY_SURFACE(
    "LuaChat", "ChronologicalBatchesKeepNewestAtBottomAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_chat_history); });
#endif

struct ScriptPaneContext {
    std::shared_ptr<GuiContext> context;
    std::shared_ptr<LuaRoot> luaRoot;
    std::shared_ptr<ScriptTestPane> pane;
};

std::expected<ScriptPaneContext, StarException> script_pane_context(GameTest& fixture,
                                                                    bool interactive = true) {
    auto context = text_editor_context(fixture);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto luaRoot = LuaRoot::create(fixture.root());
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    auto pane = ScriptTestPane::create(**context, interactive);
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    auto bound = (*pane)->set_lua_root(*luaRoot);
    if (!bound)
        return std::unexpected(std::move(bound.error()));
    return ScriptPaneContext{std::move(*context), std::move(*luaRoot), std::move(*pane)};
}

std::expected<std::shared_ptr<TextBoxWidget>, StarException>
pane_input_editor(ScriptPaneContext& setup, bool editorRendering = true) {
    auto editor = text_editor(*setup.context, "A中");
    if (!editor)
        return std::unexpected(std::move(editor.error()));
    if (!editorRendering)
        (*editor)->set_editor_rendering(false);
    if (auto added = setup.pane->add_child("editor", *editor); !added)
        return std::unexpected(std::move(added.error()));
    if (auto focused = (*editor)->focus(); !focused)
        return std::unexpected(std::move(focused.error()));
    auto installed = setup.pane->evaluate(R"LUA(
    storage.inputs = 0
    function onInput(event)
      storage.inputs = storage.inputs + 1
      return true
    end
  )LUA");
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    return std::move(*editor);
}

void expect_pane_input_unchanged(ScriptTestPane& pane, TextBoxWidget const& editor) {
    auto inputs = pane.evaluate("return storage.inputs");
    ASSERT_TRUE(inputs) << inputs.error().what();
    ASSERT_TRUE(*inputs);
    EXPECT_EQ(**inputs, Json(0));
    EXPECT_EQ(editor.get_text(), String("A中"));
}
template <typename Function>
void expect_isolated_pane_error(Function&& operation) {
    testing::TestPartResultArray errors;
    {
        testing::ScopedFakeTestPartResultReporter
            capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                    &errors);
        std::forward<Function>(operation)();
    }
    ASSERT_EQ(errors.size(), 1);
    EXPECT_EQ(errors.GetTestPartResult(0).type(), testing::TestPartResult::kNonFatalFailure);
}

const GameTestRegistration PANE_ERROR_ISOLATION(
    "ScriptPane", "ManagerIsolatesScriptFailuresAndCompletesLifecycle", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        // This renderer-free script/config pair also serves as a native PaneManager probe fixture.
        ASSERT_TRUE(File::write_file(String(R"LUA(
      local function hook(name)
        probe.reached(name)
        if probe.fail(name) then error("intentional pane hook failure") end
      end
      function init()
        probe.capture(function() return pane.isDisplayed() end)
        hook("init")
      end
      function displayed() hook("displayed") end
      function update() hook("update") end
      function dismissed() hook("dismissed") end
      function uninit() hook("uninit") end
    )LUA"),
                                     File::relative_to(overlay, "pane-recovery.lua")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "pane-recovery.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        class ErrorSink final : public LogSink {
        public:
            ErrorSink() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                ADD_FAILURE() << message;
                return {};
            }
        };
        (*createdRoot)->logger().add_sink(std::make_shared<ErrorSink>());
        auto configuration = (*createdRoot)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(**createdRoot, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(**createdRoot);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        PaneManager manager(**context);
        auto healthy = ScriptTestPane::create(**context);
        ASSERT_TRUE(healthy) << healthy.error().what();
        ASSERT_TRUE((*healthy)->set_lua_root(*luaRoot));
        (*healthy)->set_anchor(PaneAnchor::BottomLeft);
        unsigned healthyUpdates = 0;
        LuaCallbacks healthyProbe;
        ASSERT_TRUE(healthyProbe.register_callback("updated", [&] { ++healthyUpdates; }));
        ASSERT_TRUE((*healthy)->add_callbacks("probe", std::move(healthyProbe)));
        auto created =
            ScriptTestPane::create(**context,
                                   JsonObject{{"gui", JsonObject{}},
                                              {"scripts", JsonArray{"/pane-recovery.lua"}}});
        ASSERT_TRUE(created) << created.error().what();
        auto pane = *created;
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        pane->set_anchor(PaneAnchor::BottomLeft);
        String failingHook;
        StringList reached;
        List<LuaFunction> retained;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("reached",
                                            [&](String const& hook) { reached.push_back(hook); }));
        ASSERT_TRUE(probe.register_callback("fail", [&](String const& hook) {
            return hook == failingHook;
        }));
        ASSERT_TRUE(probe.register_callback("capture", [&](LuaFunction callback) {
            retained.push_back(std::move(callback));
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        unsigned dismissals = 0;
        auto display = [&] {
            return manager.display_pane(PaneLayer::Window, pane,
                                        [&](std::shared_ptr<Pane> const&)
                                            -> std::expected<void, StarException> {
                                            ++dismissals;
                                            return {};
                                        });
        };

        // The broken pane ticks before the healthy pane in the same real manager.
        ASSERT_TRUE(display());
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *healthy, {}));
        ASSERT_TRUE((*healthy)->evaluate("function update() probe.updated() end"));
        failingHook = "update";
        expect_isolated_pane_error([&] { EXPECT_TRUE(manager.update(0.01f)); });
        EXPECT_EQ(healthyUpdates, 1u);
        EXPECT_FALSE(pane->scripts_initialized());
        ASSERT_EQ(retained.size(), 1u);
        EXPECT_FALSE(retained.back().invoke<bool>());
        ASSERT_TRUE(manager.update(0.01f));
        EXPECT_EQ(healthyUpdates, 2u);
        ASSERT_TRUE(manager.dismiss_pane(pane));
        EXPECT_EQ(dismissals, 1u);

        for (std::string_view hook : {"init", "displayed", "dismissed", "uninit"}) {
            SCOPED_TRACE(hook);
            failingHook = hook;
            reached.clear();
            auto before = dismissals;
            if (failingHook == "init" || failingHook == "displayed")
                expect_isolated_pane_error([&] { EXPECT_TRUE(display()); });
            else
                ASSERT_TRUE(display());
            EXPECT_TRUE(manager.is_displayed(pane));
            ASSERT_FALSE(retained.empty());
            auto callback = retained.back();
            pane->dismiss();
            if (failingHook == "dismissed" || failingHook == "uninit")
                expect_isolated_pane_error([&] { EXPECT_TRUE(manager.update(0.01f)); });
            else
                ASSERT_TRUE(manager.update(0.01f));
            EXPECT_FALSE(manager.is_displayed(pane));
            EXPECT_FALSE(pane->scripts_initialized());
            EXPECT_FALSE(callback.invoke<bool>());
            EXPECT_EQ(dismissals, before + 1);
            EXPECT_NE(std::ranges::find(reached, String(hook)), reached.end());
            failingHook = {};
            ASSERT_TRUE(display());
            EXPECT_TRUE(pane->scripts_initialized());
            ASSERT_TRUE(pane->call("missing", {}));
            ASSERT_TRUE(manager.dismiss_pane(pane));
            EXPECT_FALSE(retained.back().invoke<bool>());
        }
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration PANE_ERROR_DEFAULTS(
    "ScriptPane", "HostDefaultsRecoverButInfrastructureErrorsPropagate", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        auto prepare = [&](String const& method) {
            EXPECT_TRUE(pane.resume_scripts());
            EXPECT_TRUE(pane.evaluate("function " + method +
                                      "() error('intentional pane call failure') end"));
        };
        prepare("invokeFailure");
        expect_isolated_pane_error([&] {
            auto result = pane.call("invokeFailure", {});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scripts_initialized());
        prepare("cursorOverride");
        expect_isolated_pane_error([&] {
            auto result = pane.cursor_override({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("createTooltip");
        expect_isolated_pane_error([&] {
            auto result = pane.create_tooltip({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("onInput");
        expect_isolated_pane_error([&] {
            auto result = pane.send_event(TextInputEvent{"ignored"});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scripts_initialized());
        ASSERT_TRUE(pane.resume_scripts());
        auto duplicate = pane.add_callbacks("pane", LuaCallbacks{});
        EXPECT_FALSE(duplicate);
        auto malformed =
            ScriptTestPane::create(*setup->context,
                                   JsonObject{
                                       {"gui",
                                        JsonObject{{"broken",
                                                    JsonObject{{"type", "missingWidgetType"}}}}}});
        EXPECT_FALSE(malformed);
        // Measuring a textured widget needs renderInit, but not a native window or its display scale.
        ASSERT_TRUE(pane.evaluate(R"LUA(
      function createTooltip()
        local image = "/interface/fuel/fuelgauge.png"
        return {meter = {type = "progress", background = image, progressSet = {inner = image}}}
      end
    )LUA"));
        auto tooltip = pane.create_tooltip({});
        ASSERT_FALSE(tooltip);
        EXPECT_TRUE(tooltip.error().is<GuiContextException>()) << tooltip.error().what();
        ASSERT_TRUE(pane.dismissed());

        auto manager = PaneManager::create(*setup->context);
        ASSERT_TRUE(manager);
        pane.set_anchor(PaneAnchor::BottomLeft);
        pane.set_size({32, 32});
        ASSERT_TRUE((*manager)->display_pane(PaneLayer::Window, setup->pane, {}));
        ASSERT_TRUE(pane.evaluate(R"LUA(
      storage.hovers = 0
      storage.ticks = 0
      function createTooltip()
        storage.hovers = storage.hovers + 1
        return {broken = {type = 'missingWidgetType'}}
      end
      function update() storage.ticks = storage.ticks + 1 end
    )LUA"));
        ASSERT_TRUE((*manager)->update(10.0f));
        auto counts = pane.evaluate("return {storage.hovers, storage.ticks}");
        ASSERT_TRUE(counts && *counts);
        EXPECT_EQ(**counts, (JsonArray{1, 1}));
        EXPECT_FALSE((*manager)->top_pane({PaneLayer::Tooltip}));
        EXPECT_TRUE((*manager)->is_displayed(setup->pane));
        EXPECT_TRUE(pane.scripts_initialized());
        ASSERT_TRUE((*manager)->dismiss_all_panes());
    });

const GameTestRegistration SCRIPT_STORAGE(
    "ScriptPane", "StorageSurvivesLifecycleReloadAndEngineReplacement", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        ASSERT_TRUE(pane.evaluate(
            "storage.count = 17; storage.events = jarray(); table.insert(storage.events, false)"));
        ASSERT_TRUE(pane.dismissed());
        ASSERT_TRUE(pane.displayed());
        auto saved = pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(saved) << saved.error().what();
        ASSERT_TRUE(*saved);
        EXPECT_EQ(**saved, (Json(JsonArray{17, 1, false})));

        ASSERT_TRUE(fixture.root().reload());
        auto reloaded = pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        ASSERT_TRUE(*reloaded);
        EXPECT_EQ(**reloaded, **saved);
        auto previousGeneration = setup->luaRoot->generation();
        ASSERT_TRUE(setup->luaRoot->restart());
        EXPECT_GT(setup->luaRoot->generation(), previousGeneration);
        auto restarted =
            pane.evaluate("return {storage.count, #storage.events, storage.events[1]}");
        ASSERT_TRUE(restarted) << restarted.error().what();
        ASSERT_TRUE(*restarted);
        EXPECT_EQ(**restarted, **saved);
        ASSERT_TRUE(pane.dismissed());
        auto stopped = pane.call("missing", {});
        ASSERT_TRUE(stopped) << stopped.error().what();
        EXPECT_FALSE(*stopped);
    });

const GameTestRegistration CANVAS_KEY_BUFFER(
    "CanvasWidget", "CapturedKeysKeepFirstEventsAcrossLimitChanges", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto surface = CanvasWidget::create(**context);
        ASSERT_TRUE(surface) << surface.error().what();
        auto& canvas = **surface;
        canvas.set_capture_keyboard_events(true);
        canvas.maximumEventBuffer = 2;
        auto press = [&](Key key) { return canvas.send_event(KeyDownEvent{key, KeyMod::NoMod}); };
        EXPECT_EQ(press(Key::A), true);
        EXPECT_EQ(press(Key::B), true);
        EXPECT_EQ(press(Key::C), true);
        auto keys = canvas.pull_key_events();
        ASSERT_EQ(keys.size(), 2u);
        EXPECT_EQ(keys[0].key, Key::A);
        EXPECT_TRUE(keys[0].keyDown);
        EXPECT_EQ(keys[1].key, Key::B);
        EXPECT_TRUE(keys[1].keyDown);

        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::B}), true);
        EXPECT_EQ(press(Key::C), true);
        canvas.maximumEventBuffer = 1;
        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::C}), true);
        keys = canvas.pull_key_events();
        ASSERT_EQ(keys.size(), 1u);
        EXPECT_EQ(keys[0].key, Key::B);
        EXPECT_FALSE(keys[0].keyDown);

        EXPECT_EQ(press(Key::A), true);
        canvas.maximumEventBuffer = 0;
        EXPECT_EQ(press(Key::B), true);
        EXPECT_TRUE(canvas.pull_key_events().empty());
        EXPECT_EQ(canvas.send_event(KeyUpEvent{Key::B}), true);
        EXPECT_TRUE(canvas.pull_key_events().empty());
    });

#if defined(__linux__)
void exercise_canvas_pointer_input(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(2);
    Widget parent(gui);
    parent.set_position({7, 4});
    parent.set_size({8, 9});
    auto surface = CanvasWidget::create(gui);
    ASSERT_TRUE(surface) << surface.error().what();
    auto& canvas = **surface;
    canvas.set_position({3, 2});
    canvas.set_size({12, 10});
    canvas.set_capture_mouse_events(true);
    ASSERT_TRUE(parent.add_child("surface", *surface));
    ASSERT_TRUE(parent.render(parent.screen_bound_rect()));

    MouseButtonDownEvent down{MouseButton::Left, {25.9f, 17.8f}};
    MouseButtonUpEvent up{MouseButton::Left, {43.5f, 35.9f}};
    for (bool physical : {false, true}) {
        canvas.set_ignore_interface_scale(physical);
        // Raw pixels inside the bounds but interface coordinates outside; then parent-clipped.
        EXPECT_EQ(canvas.send_event(MouseButtonDownEvent{MouseButton::Right, {12, 8}}), false);
        EXPECT_EQ(canvas.send_event(MouseButtonDownEvent{MouseButton::Right, {36, 18}}), false);
        EXPECT_EQ(canvas.send_event(MouseMoveEvent{{}, down.mousePosition}), false);
        auto local = physical ? Vec2I(15, 11) : Vec2I(2, 2);
        EXPECT_EQ(canvas.mouse_position(), local);
        EXPECT_EQ(canvas.send_event(down), true);
        EXPECT_EQ(canvas.send_event(up), true);
        auto clicks = canvas.pull_click_events();
        ASSERT_EQ(clicks.size(), 2u);
        EXPECT_EQ(clicks[0].position, local);
        EXPECT_EQ(clicks[0].button, MouseButton::Left);
        EXPECT_TRUE(clicks[0].buttonDown);
        EXPECT_EQ(clicks[1].position, physical ? Vec2I(33, 29) : Vec2I(11, 11));
        EXPECT_FALSE(clicks[1].buttonDown);
    }

    canvas.maximumEventBuffer = 2;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    canvas.maximumEventBuffer = 1;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    auto clicks = canvas.pull_click_events();
    ASSERT_EQ(clicks.size(), 1u);
    EXPECT_TRUE(clicks[0].buttonDown);
    EXPECT_EQ(clicks[0].position, Vec2I(15, 11));
    canvas.maximumEventBuffer = 0;
    EXPECT_EQ(canvas.send_event(down), true);
    EXPECT_EQ(canvas.send_event(up), true);
    EXPECT_TRUE(canvas.pull_click_events().empty());
}

const GameTestRegistration CANVAS_POINTER_INPUT(
    "CanvasWidget", "InterfaceHitsAndCanvasLocalPointerEvents",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_canvas_pointer_input); });

using MainInterfaceScenario = void(MainInterface&, Application const&);

template <MainInterfaceScenario& scenario>
void exercise_main_interface(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    for (auto const& [name, value] : JsonObject{{"bindings", JsonObject{}},
                                                {"fullscreenResolution", JsonArray{800, 600}},
                                                {"fullscreen", false},
                                                {"borderless", false},
                                                {"speechBubbles", true},
                                                {"interactiveHighlight", true},
                                                {"monochromeLighting", false}})
        ASSERT_TRUE((*configuration)->set(name, value));

    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    auto& gui = **context;
    gui.bind_input(**input);
    gui.bind_voice(**voice);
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto client = (*universe)->client();
    client->main_player()->log().set_intro_complete(true);
    auto id = client->main_player()->uuid();
    ASSERT_TRUE(id);
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*id)));
    auto painter = WorldPainter::create(root);
    auto cinema = Cinematic::create(gui);
    ASSERT_TRUE(painter && cinema);
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera);
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto interface = MainInterface::create(gui, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();

    scenario(**interface, application);
}

void exercise_canvas_rebinding(MainInterface& interface, Application const& application) {
    auto& gui = interface.context();
    gui.set_interface_scale(2);
    auto surface = interface.fetch_canvas("scaleProbe");
    ASSERT_TRUE(surface) << surface.error().what();
    auto logical = gui.window_interface_size();
    ASSERT_TRUE(logical);
    EXPECT_EQ((*surface)->size(), Vec2I(*logical));
    // Both bindings must see the change before any update or render.
    auto physical = interface.fetch_canvas("scaleProbe", true);
    ASSERT_TRUE(physical) << physical.error().what();
    ASSERT_EQ(*surface, *physical);
    EXPECT_EQ((*surface)->size(), Vec2I(application.renderer()->screen_size()));
    ASSERT_TRUE(interface.fetch_canvas("scaleProbe", false));
    EXPECT_EQ((*physical)->size(), Vec2I(*logical));
    gui.set_interface_scale(2.5f);
    auto resized = gui.window_interface_size();
    ASSERT_TRUE(resized);
    ASSERT_TRUE(interface.fetch_canvas("scaleProbe", false));
    EXPECT_EQ((*surface)->size(), Vec2I(*resized));
}

const GameTestRegistration CANVAS_REBINDING(
    "CanvasWidget", "RebindingInterfaceCanvasUpdatesSizeImmediately", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_main_interface<exercise_canvas_rebinding>);
    });

void exercise_pane_instances(MainInterface& ui, Application const&) {
    auto& panes = ui.pane_manager();
    String const id = "instanceProbe";
    Json config = JsonObject{{"gui", JsonObject{}},
                             {"size", JsonArray{24, 16}},
                             {"paneLayer", "ModalWindow"}};
    ASSERT_TRUE(ui.create_pane(id, config, "ModalWindow"));
    auto original = ui.find_registered_pane(id);
    ASSERT_TRUE(original && *original);
    auto replace = [&ui, id,
                    config](std::shared_ptr<Pane> const&) -> std::expected<void, StarException> {
        if (auto removed = ui.destroy_pane(id); !removed)
            return removed;
        if (auto created = ui.create_pane(id, config, "ModalWindow"); !created)
            return created;
        return ui.display_registered_pane(id);
    };
    ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *original, std::move(replace)));
    ASSERT_TRUE(ui.destroy_pane(id));
    auto replacement = ui.find_registered_pane(id);
    ASSERT_TRUE(replacement && *replacement && *replacement != *original);
    EXPECT_EQ(panes.top_pane({PaneLayer::ModalWindow}), *replacement);
    auto targets = ui.pane_input_targets();
    ASSERT_TRUE(targets);
    EXPECT_EQ(*targets, JsonArray{id});

    // A retained native handle must not claim the new instance's Lua actions.
    ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *original));
    targets = ui.pane_input_targets();
    ASSERT_TRUE(targets);
    EXPECT_TRUE(targets->empty());
    ASSERT_TRUE(panes.dismiss_pane(*original));
    ASSERT_TRUE(ui.destroy_pane(id));

    ASSERT_TRUE(
        ui.handle_interact_action({InteractActionType::ScriptPane, NULL_ENTITY_ID, config}));
    auto hidden = panes.top_pane({PaneLayer::ModalWindow});
    ASSERT_TRUE(hidden);
    Vec2I const position{9, 13};
    hidden->set_position(position);
    ASSERT_TRUE(hidden->hide());
    ASSERT_TRUE(ui.prepare_player_reload());
    EXPECT_FALSE(panes.is_displayed(hidden));
    ASSERT_TRUE(ui.finish_player_reload(true, false));
    auto revived = panes.top_pane({PaneLayer::ModalWindow});
    ASSERT_TRUE(revived && revived != hidden);
    EXPECT_FALSE(revived->visibility());
    EXPECT_FALSE(revived->is_dismissed());
    EXPECT_EQ(revived->relative_position(), position);
}

const GameTestRegistration PANE_INSTANCES(
    "MainInterface", "ReentrantReplacementAndHiddenScriptReload", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_main_interface<exercise_pane_instances>);
    });
#endif

const GameTestRegistration CANVAS_SESSION_LIFETIME(
    "ScriptPane", "CanvasCapabilitiesRetireWithoutChangingSurfaceOwnership", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& context = setup->context;
        auto& luaRoot = setup->luaRoot;
        auto pane = std::move(setup->pane);
        auto surface = CanvasWidget::create(*context);
        ASSERT_TRUE(surface) << surface.error().what();
        (*surface)->set_size({31, 17});
        std::weak_ptr<CanvasWidget> ownedSurface = *surface;
        ASSERT_TRUE(pane->add_child("surface", *surface));
        List<LuaFunction> retained;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("capture", [&](LuaFunction function) {
            retained.push_back(std::move(function));
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE(pane->displayed());
        String capture = R"LUA(
    local canvas = widget.bindCanvas("surface")
    assert(canvas.setPosition == nil and canvas.dismiss == nil)
    probe.capture(function() canvas:clear(); return canvas:size() end)
  )LUA";
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 1u);
        auto initial = retained[0].invoke<Vec2I>();
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_EQ(*initial, (Vec2I{31, 17}));
        ASSERT_TRUE(pane->dismissed());
        EXPECT_FALSE(retained[0].invoke<Vec2I>());
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 2u);
        EXPECT_TRUE(retained[1].invoke<Vec2I>());
        EXPECT_FALSE(retained[0].invoke<Vec2I>());

        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 3u);
        EXPECT_FALSE(retained[1].invoke<Vec2I>());
        EXPECT_TRUE(retained[2].invoke<Vec2I>());
        auto removed = pane->remove_callbacks("widget");
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_TRUE(*removed);
        EXPECT_FALSE(retained[2].invoke<Vec2I>());
        auto callbacks = lua_bindings::make_widget_callbacks(*context, *pane);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(pane->add_callbacks("widget", std::move(*callbacks)));
        ASSERT_TRUE(pane->evaluate(capture));
        ASSERT_EQ(retained.size(), 4u);
        EXPECT_TRUE(retained[3].invoke<Vec2I>());

        // Lua still owns the surface after its native parent releases it.
        EXPECT_TRUE(pane->remove_child("surface"));
        surface->reset();
        EXPECT_FALSE(ownedSurface.expired());
        EXPECT_TRUE(retained[3].invoke<Vec2I>());
        pane.reset();
        EXPECT_FALSE(retained[3].invoke<Vec2I>());
        retained.clear();
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(ownedSurface.expired());
    });

const GameTestRegistration CANVAS_HOST_LIFETIME(
    "WidgetBorrow", "CanvasRejectsDestroyedOwnerAndRetiredInterfaceHost", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        auto owner = std::make_shared<Widget>(**context);
        auto surface = CanvasWidget::create(**context);
        ASSERT_TRUE(surface) << surface.error().what();
        ASSERT_TRUE(owner->add_child("surface", *surface));
        auto callbacks = lua_bindings::make_widget_callbacks(**context, *owner);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(lua->set_callbacks("widget", *callbacks));
        auto retained = lua->eval<LuaFunction>("local canvas = widget.bindCanvas('surface'); "
                                               "return function() return canvas:size() end");
        ASSERT_TRUE(retained) << retained.error().what();
        EXPECT_TRUE(retained->invoke<Vec2I>());
        owner.reset();
        EXPECT_FALSE(retained->invoke<Vec2I>());

        std::stop_source host;
        auto interfaceCanvas =
            (*engine)->create_userdata(LuaCanvas{*surface, {}, host.get_token(), {}});
        ASSERT_TRUE(interfaceCanvas) << interfaceCanvas.error().what();
        ASSERT_TRUE(lua->set("surface", *interfaceCanvas));
        auto beforeStop = lua->eval<Json>("return surface:size()");
        ASSERT_TRUE(beforeStop) << beforeStop.error().what();
        auto recording = lua->eval<bool>(R"LUA(
            local pos = {position = {0, 0}}
            for _, size in ipairs({-1, 4294967296, {fontSize = 4294967296}}) do
                assert(not pcall(function() surface:drawText("x", pos, size) end))
                assert(not pcall(function() surface:measureText("x", pos, size) end))
            end
            for _, scale in ipairs({0, -1, 1/0, 0/0}) do
                assert(not pcall(function()
                    surface:drawTiledImage("/tile.png", {0, 0}, {0, 0, 8, 8}, scale)
                end), tostring(scale))
            end
            assert(not pcall(function()
                surface:drawTriangles({{{0, 0}, {1, 0}, {1, 1}, {0, 1}}})
            end))
            assert(not pcall(function()
                surface:drawTriangles({{{0,0},{1,0},{0,1}}, {{0,0},{1,0}}})
            end))
            surface:drawTriangles({{{0,0},{1,0},{0,1}}})
            surface:drawText("x", pos, 12)
            surface:drawText("x", pos, {fontSize = 12})
            surface:pushClipRect({0, 0, 8, 8})
            return true
        )LUA");
        ASSERT_TRUE(recording) << recording.error().what();
        ASSERT_TRUE(host.request_stop());
        EXPECT_FALSE(lua->eval<Json>("return surface:size()"));
        EXPECT_FALSE(lua->eval<bool>("surface:clear(); return true"));
        ASSERT_TRUE((*surface)->pop_clip_rect());
        EXPECT_FALSE((*surface)->pop_clip_rect());
    });

const GameTestRegistration WIDGET_MEMBER_LIFETIME(
    "ScriptPane", "RetiringMemberCallbacksReleasesLuaRootsAndLeavesOldRowsInert",
    [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& context = setup->context;
        auto& luaRoot = setup->luaRoot;
        auto pane = std::move(setup->pane);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,0], "memberSize":[80,12],
    "listTemplate":{"edit":{"type":"textbox","position":[0,0],"maxWidth":-1}}
  })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(*context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_TRUE(pane->add_child("list", *list));
        int calls = 0;
        std::weak_ptr<int> sentinel;
        LuaCallbacks probe;
        ASSERT_TRUE(probe.register_callback("sentinel",
                                            [&](LuaEngine& engine)
                                                -> std::expected<LuaUserData, StarException> {
                                                auto value = std::make_shared<int>(0);
                                                sentinel = value;
                                                return engine.create_userdata(std::move(value));
                                            }));
        ASSERT_TRUE(probe.register_callback("called", [&]() { ++calls; }));
        ASSERT_TRUE(probe.register_callback("retire", [&]() -> std::expected<void, StarException> {
            auto removed = pane->remove_callbacks("widget");
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            return {};
        }));
        ASSERT_TRUE(pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE(pane->displayed());
        String registerMember = R"LUA(
    local sentinel = probe.sentinel()
    widget.registerMemberCallback("list", "edit", function()
      assert(sentinel ~= nil)
      probe.called()
    end)
  )LUA";
        ASSERT_TRUE(pane->evaluate(registerMember));
        auto row = (*list)->add_item();
        ASSERT_TRUE(row) << row.error().what();
        auto oldEditor = (*row)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(oldEditor) << oldEditor.error().what();
        ASSERT_TRUE(*oldEditor);
        ASSERT_TRUE((*oldEditor)->set_text("active"));
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(sentinel.expired());
        ASSERT_TRUE((*oldEditor)->set_text("retired"));
        EXPECT_EQ(calls, 1);

        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->evaluate(registerMember));
        auto freshRow = (*list)->add_item();
        ASSERT_TRUE(freshRow) << freshRow.error().what();
        auto freshEditor = (*freshRow)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(freshEditor) << freshEditor.error().what();
        ASSERT_TRUE(*freshEditor);
        ASSERT_TRUE((*freshEditor)->set_text("fresh"));
        EXPECT_EQ(calls, 2);
        ASSERT_TRUE((*oldEditor)->set_text("still retired"));
        EXPECT_EQ(calls, 2);
        ASSERT_TRUE(pane->evaluate(R"LUA(
    widget.registerMemberCallback("list", "edit", function()
      probe.called()
      probe.retire()
    end)
  )LUA"));
        auto retiringRow = (*list)->add_item();
        ASSERT_TRUE(retiringRow) << retiringRow.error().what();
        auto retiringEditor = (*retiringRow)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(retiringEditor) << retiringEditor.error().what();
        ASSERT_TRUE(*retiringEditor);
        ASSERT_TRUE((*retiringEditor)->set_text("retire inside callback"));
        EXPECT_EQ(calls, 3);
        ASSERT_TRUE((*retiringEditor)->set_text("retired inside callback"));
        EXPECT_EQ(calls, 3);
        ASSERT_TRUE(luaRoot->collect_garbage());
        EXPECT_TRUE(sentinel.expired());
        ASSERT_TRUE(pane->dismissed());
    });

const GameTestRegistration MEMBER_CALLBACK_ERROR_ISOLATION(
    "ScriptPane", "MemberCallbackFailureRetiresIssuerNotTargetPane", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto target = ScriptTestPane::create(*setup->context);
        ASSERT_TRUE(target) << target.error().what();
        ASSERT_TRUE((*target)->set_lua_root(setup->luaRoot));
        auto schema = Json::parse_json(R"JSON({
      "spacing":[0,0], "memberSize":[80,12],
      "listTemplate":{"edit":{"type":"textbox","position":[0,0],"maxWidth":-1}}
    })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(*setup->context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_TRUE((*target)->add_child("list", *list));
        LuaCallbacks probe;
        ASSERT_TRUE(
            probe.register_callback("target", [&] { return (*target)->make_pane_callbacks(); }));
        ASSERT_TRUE(setup->pane->add_callbacks("probe", std::move(probe)));
        ASSERT_TRUE((*target)->displayed());
        ASSERT_TRUE(setup->pane->displayed());
        ASSERT_TRUE(setup->pane->evaluate(R"LUA(
      local target = probe.target()
      target.toWidget().registerMemberCallback("list", "edit", function()
        error("intentional cross-pane member callback failure")
      end)
    )LUA"));
        auto row = (*list)->add_item();
        ASSERT_TRUE(row) << row.error().what();
        auto editor = (*row)->fetch_child<TextBoxWidget>("edit");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(*editor);
        expect_isolated_pane_error([&] { EXPECT_TRUE((*editor)->set_text("failure")); });
        EXPECT_FALSE(setup->pane->scripts_initialized());
        EXPECT_TRUE((*target)->scripts_initialized());
        ASSERT_TRUE((*editor)->set_text("retired"));
        setup->pane.reset();
        ASSERT_TRUE((*editor)->set_text("destroyed issuer"));
        ASSERT_TRUE((*target)->dismissed());
    });

const GameTestRegistration COMPONENT_CALLBACK_OWNERSHIP(
    "ScriptPane", "ComponentCallbacksReplaceInheritedTargetsWithoutRevivingRetiredOnes",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        std::stop_source previousLifetime;
        LuaCallbacks previous;
        ASSERT_TRUE(previous.register_callback("session",
                                               [lifetime = previousLifetime.get_token()]()
                                                   -> std::expected<String, StarException> {
                                                   if (lifetime.stop_requested())
                                                       return std::unexpected(StarException(
                                                           "Previous interface is detached"));
                                                   return String("previous");
                                               }));
        (*luaRoot)->add_callbacks("interface", previous);
        (*luaRoot)->add_callbacks("world", previous);
        (*luaRoot)->add_callbacks("inheritedOnly", previous);

        LuaBaseComponent first(fixture.root());
        ASSERT_TRUE(first.add_callbacks("interface", previous));
        ASSERT_TRUE(first.set_lua_root(*luaRoot));
        ASSERT_TRUE(first.init());
        auto firstSession = first.eval<String>("return interface.session()");
        ASSERT_TRUE(firstSession) << firstSession.error().what();
        ASSERT_TRUE(*firstSession);
        EXPECT_EQ(**firstSession, String("previous"));
        auto retainedSession = first.context()->get_path<LuaFunction>("interface.session");
        ASSERT_TRUE(retainedSession) << retainedSession.error().what();
        ASSERT_TRUE(first.uninit());
        ASSERT_TRUE(previousLifetime.request_stop());
        auto retired = retainedSession->invoke<String>();
        ASSERT_FALSE(retired);

        std::stop_source currentLifetime;
        LuaCallbacks current;
        ASSERT_TRUE(current.register_callback("session",
                                              [lifetime = currentLifetime.get_token()]()
                                                  -> std::expected<String, StarException> {
                                                  if (lifetime.stop_requested())
                                                      return std::unexpected(StarException(
                                                          "Current interface is detached"));
                                                  return String("current");
                                              }));
        LuaBaseComponent second(fixture.root());
        ASSERT_TRUE(second.add_callbacks("interface", current));
        ASSERT_TRUE(second.add_callbacks("world", LuaCallbacks{}));
        ASSERT_TRUE(second.set_lua_root(*luaRoot));
        ASSERT_TRUE(second.init());
        auto secondSession = second.eval<String>("return interface.session()");
        ASSERT_TRUE(secondSession) << secondSession.error().what();
        ASSERT_TRUE(*secondSession);
        EXPECT_EQ(**secondSession, String("current"));
        auto unavailableWorld =
            second.eval<bool>("return type(world) == 'table' and world.session == nil");
        ASSERT_TRUE(unavailableWorld) << unavailableWorld.error().what();
        EXPECT_TRUE(unavailableWorld->value_or(false));
        auto inherited = second.eval<bool>("return not pcall(inheritedOnly.session)");
        ASSERT_TRUE(inherited) << inherited.error().what();
        EXPECT_TRUE(inherited->value_or(false));
        ASSERT_TRUE(second.init());
        auto reinitialized = second.eval<String>("return interface.session()");
        ASSERT_TRUE(reinitialized) << reinitialized.error().what();
        ASSERT_TRUE(*reinitialized);
        EXPECT_EQ(**reinitialized, String("current"));
        ASSERT_TRUE(second.uninit());

        // Adding an explicit group to an already-running component has the same
        // precedence, without altering inherited tables in sibling contexts.
        LuaBaseComponent live(fixture.root());
        ASSERT_TRUE(live.set_lua_root(*luaRoot));
        ASSERT_TRUE(live.init());
        auto inheritedBeforeBinding = live.eval<bool>("return not pcall(interface.session)");
        ASSERT_TRUE(inheritedBeforeBinding) << inheritedBeforeBinding.error().what();
        EXPECT_TRUE(inheritedBeforeBinding->value_or(false));
        ASSERT_TRUE(live.add_callbacks("interface", current));
        auto liveSession = live.eval<String>("return interface.session()");
        ASSERT_TRUE(liveSession) << liveSession.error().what();
        ASSERT_TRUE(*liveSession);
        EXPECT_EQ(**liveSession, String("current"));
        ASSERT_TRUE(live.add_callbacks("world", LuaCallbacks{}));
        auto shadowedWorld =
            live.eval<bool>("return type(world) == 'table' and world.session == nil");
        ASSERT_TRUE(shadowedWorld) << shadowedWorld.error().what();
        EXPECT_TRUE(shadowedWorld->value_or(false));
        ASSERT_TRUE(live.uninit());

        auto rootContext = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(rootContext) << rootContext.error().what();
        auto stillRetired = rootContext->eval<bool>(
            "return not pcall(interface.session) and not pcall(world.session)");
        ASSERT_TRUE(stillRetired) << stillRetired.error().what();
        EXPECT_TRUE(*stillRetired);
        auto retainedStillRetired = retainedSession->invoke<String>();
        EXPECT_FALSE(retainedStillRetired);
    });

class ReentrantReloadScript : public LuaBaseComponent {
public:
    explicit ReentrantReloadScript(Root& root) : LuaBaseComponent(root) {}
protected:
    std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        auto defined = context()->eval<LuaValue>(R"LUA(
      function probe() return true end
      function init() host.reenter("init") end
      function uninit() host.reenter("uninit") end
      function dismissed() host.reenter("dismissed") end
    )LUA");
        if (!defined)
            return std::unexpected(std::move(defined.error()));
        return {};
    }
};

const GameTestRegistration SCRIPT_RELOAD_REENTRY(
    "ScriptPane", "ExplicitInitAndAutomaticReloadAllowHookReentry", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        ReentrantReloadScript script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        script.set_auto_reinit(true);
        int initialized = 0;
        int uninitialized = 0;
        int dismissed = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("reenter",
                                        [&](String const& hook)
                                            -> std::expected<void, StarException> {
                                            if (hook == "init")
                                                ++initialized;
                                            else if (hook == "uninit")
                                                ++uninitialized;
                                            else
                                                ++dismissed;
                                            auto result = script.invoke<bool>("probe");
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            if (!result->value_or(false))
                                                return std::unexpected(StarException(
                                                    "Reentrant hook lost its script context"));
                                            return {};
                                        }));
        ASSERT_TRUE(script.add_callbacks("host", std::move(callbacks)));
        ASSERT_TRUE(script.init());
        EXPECT_EQ(initialized, 1);
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(script.init());
        EXPECT_EQ(initialized, 2);
        EXPECT_EQ(uninitialized, 1);
        ASSERT_TRUE(fixture.root().reload());
        auto reloaded = script.invoke<bool>("probe");
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_TRUE(reloaded->value_or(false));
        EXPECT_EQ(initialized, 3);
        EXPECT_EQ(uninitialized, 2);
        ASSERT_TRUE((*luaRoot)->restart());
        auto restarted = script.invoke<bool>("probe");
        ASSERT_TRUE(restarted) << restarted.error().what();
        EXPECT_TRUE(restarted->value_or(false));
        EXPECT_EQ(initialized, 4);
        EXPECT_EQ(uninitialized, 3);
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE((*luaRoot)->restart());
        ASSERT_TRUE(script.uninit("dismissed"));
        EXPECT_EQ(initialized, 4);
        EXPECT_EQ(dismissed, 1);
        EXPECT_EQ(uninitialized, 4);
    });

class ShutdownFailureScript : public LuaBaseComponent {
public:
    explicit ShutdownFailureScript(Root& root) : LuaBaseComponent(root) {}
    unsigned shutdowns = 0;
protected:
    std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        auto defined = context()->eval<LuaValue>(R"LUA(
      function fail() error("shutdown reentry failure") end
      function dismissed() host.reenterFailure() end
      function uninit() host.uninitReached() end
    )LUA");
        if (!defined)
            return std::unexpected(std::move(defined.error()));
        return {};
    }
    std::expected<void, StarException> context_shutdown() override {
        ++shutdowns;
        return LuaBaseComponent::context_shutdown();
    }
};

const GameTestRegistration SCRIPT_SHUTDOWN_FAILURE(
    "ScriptPane", "ReentrantOwnerHookFailureShutsContextDownOnce", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        ShutdownFailureScript script(fixture.root());
        ASSERT_TRUE(script.set_lua_root(*luaRoot));
        unsigned uninitReached = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("reenterFailure",
                                                [&]() -> std::expected<void, StarException> {
                                                    auto result = script.invoke("fail");
                                                    if (!result)
                                                        return std::unexpected(
                                                            std::move(result.error()));
                                                    return {};
                                                }));
        ASSERT_TRUE(callbacks.register_callback("uninitReached", [&]() { ++uninitReached; }));
        ASSERT_TRUE(script.add_callbacks("host", std::move(callbacks)));
        ASSERT_TRUE(script.init());
        std::expected<void, StarException> stopped;
        testing::TestPartResultArray expectedErrors;
        {
            // The shared execution boundary logs the original reentrant failure once.
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &expectedErrors);
            stopped = script.uninit("dismissed");
        }
        ASSERT_EQ(expectedErrors.size(), 1);
        for (int i = 0; i < expectedErrors.size(); ++i) {
            auto const& result = expectedErrors.GetTestPartResult(i);
            EXPECT_EQ(result.type(), testing::TestPartResult::kNonFatalFailure);
            auto message = std::string_view(result.message());
            EXPECT_NE(message.find("shutdown reentry failure"), std::string_view::npos);
        }
        ASSERT_FALSE(stopped);
        EXPECT_TRUE(stopped.error().is<LuaException>());
        EXPECT_FALSE(script.initialized());
        EXPECT_EQ(script.shutdowns, 1u);
        EXPECT_EQ(uninitReached, 0u);
    });

const GameTestRegistration SCRIPT_HIDDEN_INPUT(
    "ScriptPane", "HiddenDisplayedPaneRejectsInputBeforeScriptHook", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        auto editor = pane_input_editor(*setup, false);
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(pane.hide());
        EXPECT_TRUE(pane.is_displayed());
        for (InputEvent const& event :
             {InputEvent{MouseButtonDownEvent{MouseButton::Left, {1, 1}}},
              InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{TextInputEvent{"🙂"}}}) {
            auto consumed = pane.send_event(event);
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_FALSE(*consumed);
        }
        ASSERT_NO_FATAL_FAILURE(expect_pane_input_unchanged(pane, **editor));
        ASSERT_TRUE(pane.dismissed());
    });

const GameTestRegistration SCRIPT_TRANSPARENT_INPUT(
    "ScriptPane", "NoninteractivePaneRejectsInputAndHitTests", [](GameTest& fixture) {
        auto setup = script_pane_context(fixture, false);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        pane.set_anchor(PaneAnchor::BottomLeft);
        pane.set_size({100, 100});
        PaneManager manager(*setup->context);
        ASSERT_TRUE(manager.display_pane(PaneLayer::Background, setup->pane));
        EXPECT_TRUE(pane.is_displayed());
        EXPECT_FALSE(manager.get_pane_at({1, 1}));
        EXPECT_FALSE(manager.get_pane_at({PaneLayer::Background}, {1, 1}));
        auto editor = pane_input_editor(*setup);
        ASSERT_TRUE(editor) << editor.error().what();
        auto captured = manager.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_FALSE(*captured);
        auto capturedWidget = manager.keyboard_captured_widget();
        ASSERT_TRUE(capturedWidget) << capturedWidget.error().what();
        EXPECT_FALSE(*capturedWidget);
        auto targets = manager.input_target_panes();
        ASSERT_TRUE(targets) << targets.error().what();
        EXPECT_TRUE(targets->empty());
        pane.set_drag_active(true, {1, 1});
        for (InputEvent const& event :
             {InputEvent{MouseButtonDownEvent{MouseButton::Left, {1, 1}}},
              InputEvent{MouseButtonUpEvent{MouseButton::Left, {1, 1}}},
              InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{TextInputEvent{"🙂"}}}) {
            auto directlyConsumed = pane.send_event(event);
            ASSERT_TRUE(directlyConsumed) << directlyConsumed.error().what();
            EXPECT_FALSE(*directlyConsumed);
            auto consumed = manager.send_input_event(event);
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_FALSE(*consumed);
        }
        ASSERT_NO_FATAL_FAILURE(expect_pane_input_unchanged(pane, **editor));

        // A normal pane still participates in hit testing and real keyboard capture.
        auto back = Pane::create(*setup->context);
        ASSERT_TRUE(back) << back.error().what();
        (*back)->set_anchor(PaneAnchor::BottomLeft);
        (*back)->set_size({100, 100});
        auto backEditor = text_editor(*setup->context, "B");
        ASSERT_TRUE(backEditor) << backEditor.error().what();
        ASSERT_TRUE((*back)->add_child("editor", *backEditor));
        ASSERT_TRUE(manager.display_pane(PaneLayer::Hud, *back));
        ASSERT_TRUE((*backEditor)->focus());
        EXPECT_EQ(manager.get_pane_at({1, 1}), *back);
        captured = manager.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, *back);
        auto committed = manager.send_input_event(TextInputEvent{"界"});
        ASSERT_TRUE(committed) << committed.error().what();
        EXPECT_TRUE(*committed);
        EXPECT_EQ((*backEditor)->get_text(), String("B界"));
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration SCRIPT_INPUT_EDITOR(
    "ScriptPane", "ConsumingInputPrecedesFocusedNativeEditor", [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        auto bindings = Json::parse_json(R"JSON({
    "ChatStop":[{"type":"key","value":"Backspace","mods":[]}],
    "GuiClose":[{"type":"key","value":"Esc","mods":[]}]
  })JSON");
        ASSERT_TRUE(bindings) << bindings.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", *bindings));
        auto context = GuiContext::create(fixture.root(), {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto& pane = **created;
        ASSERT_TRUE(pane.set_lua_root(*luaRoot));
        ASSERT_TRUE(pane.displayed());
        ASSERT_TRUE(pane.evaluate(R"LUA(
    function onInput(event)
      storage.event = event
      return event.actions[1] == "ChatStop"
    end
    function read() return storage.event end
  )LUA"));
        auto editor = text_editor(**context, "A中");
        ASSERT_TRUE(editor) << editor.error().what();
        (*editor)->set_editor_rendering(false);
        ASSERT_TRUE(pane.add_child("editor", *editor));
        ASSERT_TRUE((*editor)->focus());
        auto consumed = pane.send_event(KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        ASSERT_TRUE(consumed) << consumed.error().what();
        EXPECT_TRUE(*consumed);
        EXPECT_EQ((*editor)->get_text(), String("A中"));
        auto action = pane.call("read", {});
        ASSERT_TRUE(action) << action.error().what();
        ASSERT_TRUE(*action);
        auto actions = (**action).get<JsonArray>("actions");
        ASSERT_TRUE(actions) << actions.error().what();
        EXPECT_EQ(*actions, (JsonArray{"ChatStop"}));
        auto release = pane.input_json(KeyUpEvent{Key::Backspace});
        ASSERT_TRUE(release) << release.error().what();
        auto releaseActions = release->get<JsonArray>("actions");
        ASSERT_TRUE(releaseActions) << releaseActions.error().what();
        EXPECT_TRUE(releaseActions->empty());
        auto committed = pane.send_event(TextInputEvent{"🙂"});
        ASSERT_TRUE(committed) << committed.error().what();
        EXPECT_TRUE(*committed);
        EXPECT_EQ((*editor)->get_text(), String("A中🙂"));
        auto forwarded = pane.forward_event(KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        ASSERT_TRUE(forwarded) << forwarded.error().what();
        EXPECT_TRUE(*forwarded);
        EXPECT_EQ((*editor)->get_text(), String("A中"));
        ASSERT_TRUE(pane.evaluate("onInput = nil"));
        EXPECT_FALSE(pane.is_dismissed());
        auto closed = pane.send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(closed) << closed.error().what();
        EXPECT_TRUE(*closed);
        EXPECT_TRUE(pane.is_dismissed());
        ASSERT_TRUE(pane.dismissed());
    });

const GameTestRegistration GUI_READER_INCLUDES(
    "GuiReader", "RecursiveIncludesRejectOnlyActivePathsAndRecover", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto direct = File::relative_to(overlay, "direct.config");
        ASSERT_TRUE(
            File::write_file(String(R"({"self":{"type":"include","file":"/direct.config"}})"),
                             direct));
        ASSERT_TRUE(File::write_file(String(R"({"nested":{"type":"widget","children":{
                "next":{"type":"include","file":"/second.config"}}}})"),
                                     File::relative_to(overlay, "first.config")));
        ASSERT_TRUE(
            File::write_file(String(R"([{"name":"back","type":"include","file":"/first.config"}])"),
                             File::relative_to(overlay, "second.config")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                "reader.config");
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(**root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        auto parent = std::make_shared<Widget>(**context);
        for (auto path : {"/direct.config", "/first.config"}) {
            SCOPED_TRACE(path);
            auto cycle =
                reader.construct(JsonObject{{"entry",
                                             JsonObject{{"type", "include"},
                                                        {"file", String(std::string_view(path))}}}},
                                 *parent);
            ASSERT_FALSE(cycle);
            EXPECT_TRUE(cycle.error().is<WidgetParserException>()) << cycle.error().what();
            EXPECT_TRUE(std::string_view(cycle.error().what())
                            .contains(std::string("Circular GUI include: ") + path))
                << cycle.error().what();
        }

        // Reuse the failed path and reader; the second sibling is not a cycle.
        ASSERT_TRUE(File::write_file(String(R"({"leaf":{"type":"widget"}})"), direct));
        ASSERT_TRUE((*root)->reload());
        auto siblings = Json::parse(R"({
            "left":{"type":"widget","children":{"a":{"type":"include","file":"/direct.config"}}},
            "right":{"type":"widget","children":{"b":{"type":"include","file":"/direct.config"}}}
        })");
        ASSERT_TRUE(siblings);
        auto built = reader.construct(*siblings, *parent);
        ASSERT_TRUE(built) << built.error().what();
        auto left = parent->require_child<Widget>("left.leaf");
        auto right = parent->require_child<Widget>("right.leaf");
        ASSERT_TRUE(left && right);
        EXPECT_NE(*left, *right);
    });

const GameTestRegistration GUI_READER_DEPTH(
    "GuiReader", "LayoutDepthCountsRootAndRecoversAfterOverflow", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        auto parent = std::make_shared<Widget>(**context);
        auto wrap = [](Json children) {
            return JsonObject{
                {"branch", JsonObject{{"type", "widget"}, {"children", std::move(children)}}}};
        };
        Json layout = JsonObject{{"leaf", JsonObject{{"type", "widget"}}}};
        String leafPath;
        for (int depth = 1; depth < 128; ++depth) {
            layout = wrap(std::move(layout));
            leafPath += "branch.";
        }
        auto overflow = reader.construct(wrap(layout), *parent);
        ASSERT_FALSE(overflow);
        EXPECT_TRUE(overflow.error().is<WidgetParserException>()) << overflow.error().what();
        auto recovered = reader.construct(layout, *parent);
        ASSERT_TRUE(recovered) << recovered.error().what();
        EXPECT_TRUE(parent->require_child<Widget>(leafPath + "leaf"));
    });

const GameTestRegistration
    GUI_READER_NESTED("GuiReader", "NestedFocusAndInvalidSiblings", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane);
        GuiReader reader(**context);
        auto layout = Json::parse(R"({"body":{"type":"widget","children":{
            "field":{"type":"widget","focus":true}}}})");
        ASSERT_TRUE(layout);
        ASSERT_TRUE(reader.construct(*layout, **pane));
        auto field = (*pane)->require_child("body.field");
        ASSERT_TRUE(field);
        EXPECT_TRUE((*pane)->has_focused_child());
        for (auto name : {"fresh", "body"}) {
            auto first = JsonObject{{"name", "fresh"}, {"type", "widget"}, {"zlevel", -1}};
            auto second = JsonObject{{"name", String(std::string_view(name))}, {"type", "widget"}};
            EXPECT_FALSE(reader.construct(JsonArray{first, second}, **pane));
            EXPECT_EQ((*pane)->num_children(), 1u);
            EXPECT_EQ((*field)->has_focus(), true);
        }
        constexpr int LOW = std::numeric_limits<int>::min();
        for (auto spec : {JsonObject{{"type", "widget"}, {"zlevel", 1e100}},
                          JsonObject{{"type", "widget"}, {"position", JsonArray{0, 4294967296.0}}},
                          JsonObject{{"type", "widget"}, {"rect", JsonArray{LOW, 0, 1, 1}}},
                          JsonObject{{"type", "widget"},
                                     {"rect", JsonArray{JsonArray{LOW, 0}, JsonArray{0, 1}}}}})
            EXPECT_FALSE(reader.make_single("bad", spec));
    });

const GameTestRegistration GUI_READER_MEMBERS(
    "GuiReader", "MemberNamesMalformedLayoutsAndFocusTransfer", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane) << pane.error().what();
        GuiReader reader(**context);
        auto construct = [&](Json const& layout) { return reader.construct(layout, **pane); };
        EXPECT_FALSE(construct(JsonArray{JsonObject{{"type", "widget"}}}));
        EXPECT_FALSE(construct(JsonObject{{"bad", false}}));
        EXPECT_FALSE(construct(JsonObject{{"bad", JsonObject{}}}));
        for (auto const& layout : {Json(false), Json(JsonArray{false}),
                                   Json(JsonObject{{"bad", JsonObject{{"type", "unknown"}}}})}) {
            auto malformed = construct(layout);
            ASSERT_FALSE(malformed);
            EXPECT_TRUE(malformed.error().is<WidgetParserException>()) << malformed.error().what();
        }

        auto keyed = construct(JsonObject{
            {"key", JsonObject{{"type", "widget"}, {"name", "ignored"}, {"focus", true}}}});
        ASSERT_TRUE(keyed) << keyed.error().what();
        auto first = (*pane)->require_child<Widget>("key");
        ASSERT_TRUE(first);
        EXPECT_FALSE((*pane)->require_child<Widget>("ignored"));
        EXPECT_TRUE((*first)->has_focus().value_or(false));
        auto named = construct(
            JsonArray{JsonObject{{"type", "widget"}, {"name", "second"}, {"focus", true}}});
        ASSERT_TRUE(named) << named.error().what();
        auto second = (*pane)->require_child<Widget>("second");
        ASSERT_TRUE(second);
        EXPECT_FALSE((*first)->has_focus().value_or(true));
        EXPECT_TRUE((*second)->has_focus().value_or(false));
    });

const GameTestRegistration SCRIPT_PANE_TOOLTIP_OWNER(
    "ScriptPane", "TooltipRestoresDynamicTitleTargetOnSuccessAndFailure", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto& pane = **created;
        auto setTitle = [&](String const& title) {
            return pane.reader()->make_single("heading",
                                              JsonObject{{"type", "title"}, {"title", title}});
        };
        ASSERT_TRUE(setTitle("original"));
        auto tooltip = pane.build_script_tooltip(
            JsonObject{{"heading", JsonObject{{"type", "title"}, {"title", "tooltip"}}}});
        ASSERT_TRUE(tooltip) << tooltip.error().what();
        ASSERT_TRUE(*tooltip);
        EXPECT_EQ(pane.title(), String("original"));
        ASSERT_TRUE(setTitle("while open"));
        EXPECT_EQ(pane.title(), String("while open"));
        EXPECT_EQ((*tooltip)->title(), String("tooltip"));
        tooltip->reset();
        ASSERT_TRUE(setTitle("after close"));
        EXPECT_EQ(pane.title(), String("after close"));

        auto rejected = pane.build_script_tooltip(
            JsonArray{JsonObject{{"name", "heading"}, {"type", "title"}, {"title", "rejected"}},
                      JsonObject{{"name", "bad"}, {"type", "unknown"}}});
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(*rejected);
        EXPECT_EQ(pane.title(), String("after close"));
        ASSERT_TRUE(setTitle("after failure"));
        EXPECT_EQ(pane.title(), String("after failure"));
    });

const GameTestRegistration SCRIPT_PANE_BOUNDS(
    "ScriptPane", "WidgetOnlyPaneHasAutomaticOrExplicitRootBounds", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        JsonObject config{{"gui", JsonObject{{"canvas", JsonObject{{"type", "canvas"},
                                                                   {"position", JsonArray{7, 9}},
                                                                   {"size", JsonArray{23, 11}}}}}}};
        auto automatic = BaseScriptPane::create(**context, config, true);
        ASSERT_TRUE(automatic) << automatic.error().what();
        EXPECT_EQ((*automatic)->size(), (Vec2I{30, 20}));
        config.set("size", JsonArray{100, 40});
        auto explicitSize = BaseScriptPane::create(**context, config, true);
        ASSERT_TRUE(explicitSize) << explicitSize.error().what();
        EXPECT_EQ((*explicitSize)->size(), (Vec2I{100, 40}));
    });

const GameTestRegistration SCRIPT_PANE_ESTABLISHED_BOUNDS(
    "ScriptPane", "EstablishedRootBoundsIgnoreOffscreenControls", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto pane = ScriptTestPane::create(**context);
        ASSERT_TRUE(pane) << pane.error().what();
        // Background construction establishes root bounds before child layout is
        // considered. Exercise that state without requiring a graphics context.
        (*pane)->set_size({128, 90});
        auto constructed = (*pane)->construct(
            JsonObject{{"canvas", JsonObject{{"type", "canvas"},
                                             {"position", JsonArray{7, 9}},
                                             {"size", JsonArray{23, 11}}}},
                       {"parked", JsonObject{{"type", "canvas"},
                                             {"position", JsonArray{99999999, 0}},
                                             {"size", JsonArray{128, 90}}}}});
        ASSERT_TRUE(constructed) << constructed.error().what();
        EXPECT_EQ((*pane)->size(), (Vec2I{128, 90}));
    });

const GameTestRegistration
    PANE_FOCUS_TRANSFER("Pane", "DetachedSubtreeCannotReceiveInputFromFormerPane",
                        [](GameTest& fixture) {
                            auto context = text_editor_context(fixture);
                            ASSERT_TRUE(context);
                            auto first = Pane::create(**context);
                            auto second = Pane::create(**context);
                            auto group = std::make_shared<Widget>(**context);
                            auto editor = text_editor(**context, "");
                            ASSERT_TRUE(first && second && editor);
                            (*editor)->set_editor_rendering(false);
                            ASSERT_TRUE((*first)->displayed() && (*second)->displayed());
                            ASSERT_TRUE((*first)->add_child("group", group));
                            ASSERT_TRUE(group->add_child("editor", *editor));
                            ASSERT_TRUE((*editor)->focus());
                            ASSERT_EQ((*first)->send_event(TextInputEvent{"A"}), true);

                            ASSERT_TRUE((*second)->add_child("moved", group));
                            ASSERT_TRUE((*editor)->focus());
                            EXPECT_EQ((*first)->send_event(TextInputEvent{"B"}), false);
                            EXPECT_EQ((*second)->send_event(TextInputEvent{"C"}), true);
                            EXPECT_EQ((*editor)->get_text(), "AC");

                            group->remove_all_children();
                            EXPECT_EQ((*second)->send_event(TextInputEvent{"D"}), false);
                            EXPECT_EQ((*editor)->get_text(), "AC");
                            std::weak_ptr<Widget> lifetime = *editor;
                            editor->reset();
                            EXPECT_TRUE(lifetime.expired());
                        });

const GameTestRegistration
    PANE_REENTRANT_FOCUS("Pane", "BlurCallbackCanRedirectFocus", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto pane = Pane::create(**context);
        auto old = text_editor(**context, "");
        auto requested = text_editor(**context, "");
        auto redirected = text_editor(**context, "");
        ASSERT_TRUE(pane && old && requested && redirected);
        ASSERT_TRUE((*pane)->displayed());
        ASSERT_TRUE((*pane)->add_child("old", *old));
        ASSERT_TRUE((*pane)->add_child("requested", *requested));
        ASSERT_TRUE((*pane)->add_child("redirected", *redirected));
        (*redirected)->set_editor_rendering(false);
        unsigned blurs{};
        (*old)->set_on_blur_callback([&](Widget&) {
            ++blurs;
            return (*redirected)->focus();
        });
        ASSERT_TRUE((*old)->focus());
        ASSERT_TRUE((*requested)->focus());
        EXPECT_EQ(blurs, 1u);
        EXPECT_EQ((*old)->has_focus(), false);
        EXPECT_EQ((*requested)->has_focus(), false);
        EXPECT_EQ((*redirected)->has_focus(), true);
        EXPECT_EQ((*pane)->send_event(TextInputEvent{"界"}), true);
        EXPECT_EQ((*redirected)->get_text(), "界");
    });

const GameTestRegistration PANE_UPDATE_MUTATION(
    "Pane", "UpdateSkipsRemovedChildrenAndDefersInsertions", [](GameTest& fixture) {
        struct UpdatingChild final : Widget {
            UpdatingChild(GuiContext& context, WidgetCallbackFunc callback)
                : Widget(context),
                  callback_(std::move(callback)) {}
            std::expected<void, StarException> update(float) override {
                return callback_(*this);
            }
        private:
            WidgetCallbackFunc callback_;
        };
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane && (*pane)->displayed());
        std::string order;
        auto record = [&](Widget& child) -> std::expected<void, StarException> {
            order += child.name().utf8();
            return {};
        };
        auto mutate = [&](Widget& self) -> std::expected<void, StarException> {
            EXPECT_TRUE((*pane)->remove_child(self));
            EXPECT_TRUE((*pane)->remove_child("B"));
            order += self.name().utf8();
            return (*pane)->add_child_at("D", std::make_shared<UpdatingChild>(**context, record),
                                         0);
        };
        ASSERT_TRUE((*pane)->add_child("A", std::make_shared<UpdatingChild>(**context, mutate)));
        ASSERT_TRUE((*pane)->add_child("B", std::make_shared<UpdatingChild>(**context, record)));
        ASSERT_TRUE((*pane)->add_child("C", std::make_shared<UpdatingChild>(**context, record)));
        ASSERT_TRUE((*pane)->update(0));
        EXPECT_EQ(order, "AC");
        order.clear();
        ASSERT_TRUE((*pane)->update(0));
        EXPECT_EQ(order, "DC");
    });

#if defined(__linux__)
const GameTestRegistration TITLE_REGISTERED_TRANSITION(
    "RegisteredPaneManager", "TitleNavigationDoesNotReopenMainMenu", [](GameTest& fixture) {
        auto scenario = [](GameTest& game, Application const& application) {
            auto& root = game.root();
            auto config = root.configuration();
            ASSERT_TRUE(config);
            for (auto const& [name, value] :
                 JsonObject{{"bindings", JsonObject{}},
                            {"instrumentVol", 100},
                            {"sfxVol", 100},
                            {"musicVol", 100},
                            {"tutorialMessages", true},
                            {"allowAssetsMismatch", false},
                            {"fullscreenResolution", JsonArray{800, 600}},
                            {"fullscreen", false},
                            {"borderless", false},
                            {"speechBubbles", true},
                            {"interactiveHighlight", true},
                            {"monochromeLighting", false}})
                ASSERT_TRUE((*config)->set(name, value));
            auto input = Input::create(root);
            auto voice = Voice::create(root, application.app_controller());
            auto mixer = std::make_shared<Mixer>(root.logger(), 44100, 2);
            auto context = GuiContext::create(root, mixer, application.app_controller());
            ASSERT_TRUE(input && voice && context);
            (*context)->bind_input(**input);
            (*context)->bind_voice(**voice);
            ASSERT_TRUE((*context)->render_init(application.renderer()));
            auto universe = TestUniverse::create(root, {800, 600});
            ASSERT_TRUE(universe) << universe.error().what();
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
            auto client = (*universe)->client();
            auto screen = TitleScreen::create(**context, client->player_storage(), mixer, client);
            ASSERT_TRUE(screen) << screen.error().what();
            auto& panes = (*screen)->pane_manager();
            auto main = panes.registered_pane("mainMenu");
            ASSERT_TRUE(main);
            for (auto const& key : {String("options"), String("mods")}) {
                auto button = (*main)->require_child<ButtonWidget>(key);
                ASSERT_TRUE(button);
                ASSERT_TRUE((*button)->set_pressed(true));
                auto opened = (*button)->set_pressed(false);
                ASSERT_TRUE(opened) << key.utf8() << ": " << opened.error().what();
                EXPECT_FALSE(panes.is_displayed(*main));
                ASSERT_TRUE((*screen)->go_to_multi_player_select_character(true));
                EXPECT_FALSE(panes.is_displayed(*main));
                EXPECT_EQ(panes.registered_pane_is_displayed("charSelectionMenu"), true);
                ASSERT_TRUE((*screen)->reset_state());
                EXPECT_TRUE(panes.is_displayed(*main));
            }
            ASSERT_TRUE((*screen)->close());
        };
        run_surface_scenario(fixture, *scenario);
    });
#endif

const GameTestRegistration REGISTERED_REPLACE(
    "RegisteredPaneManager", "ReplaceRetriesAndProtectsReentrantRegistration",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        RegisteredPaneManager<unsigned> manager(**context);
        auto old = Pane::create(**context);
        auto next = Pane::create(**context);
        ASSERT_TRUE(old && next);
        (*old)->set_anchor(PaneAnchor::BottomLeft);
        (*next)->set_anchor(PaneAnchor::BottomLeft);
        EXPECT_FALSE(manager.register_pane(1, PaneLayer::Hud, {}));
        EXPECT_FALSE(manager.registered_pane(1));
        ASSERT_TRUE(manager.register_pane(1, PaneLayer::Hud, *old,
                                          [](auto const&) -> std::expected<void, StarException> {
                                              return std::unexpected(
                                                  GuiException("Dismiss failed"));
                                          }));
        ASSERT_EQ(manager.display_registered_pane(1), true);
        EXPECT_FALSE(manager.replace_pane(1, PaneLayer::Window, *next));
        EXPECT_EQ(manager.registered_pane(1), *old);
        ASSERT_TRUE(manager.replace_pane(1, PaneLayer::Window, *next, [&](auto const& pane) {
            return manager.replace_pane(1, PaneLayer::Hud, pane);
        }));
        ASSERT_EQ(manager.display_registered_pane(1), true);
        EXPECT_FALSE(manager.replace_pane(1, PaneLayer::Window, *old));
        EXPECT_EQ(manager.registered_pane(1), *next);
        ASSERT_EQ(manager.display_registered_pane(1), true);
        EXPECT_EQ(manager.top_pane({PaneLayer::Hud}), *next);
    });

const GameTestRegistration REGISTERED_PANE_TOGGLE(
    "RegisteredPaneManager", "DuplicateKeyPreservesNameAndOriginalCallback", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        RegisteredPaneManager<std::string> manager(**context);
        auto pane = Pane::create(**context);
        auto duplicate = Pane::create(**context);
        ASSERT_TRUE(pane && duplicate);
        (*pane)->set_anchor(PaneAnchor::BottomLeft);
        std::string const key{"registered-pane-with-a-long-string-key"};
        unsigned dismissed{};
        auto notify =
            [&](std::shared_ptr<Pane> const& closed) -> std::expected<void, StarException> {
            EXPECT_EQ(closed, *pane);
            ++dismissed;
            return {};
        };
        ASSERT_TRUE(manager.register_pane(key, PaneLayer::Window, *pane, notify));
        auto rejected = manager.register_pane(key, PaneLayer::Hud, *duplicate);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(std::string_view(rejected.error().what()).contains(key));
        ASSERT_EQ(manager.toggle_registered_pane(key), true);
        EXPECT_EQ(manager.top_pane({PaneLayer::Window}), *pane);
        EXPECT_EQ(manager.display_registered_pane(key), false);
        ASSERT_TRUE((*pane)->hide());
        EXPECT_EQ(manager.toggle_registered_pane(key), false);
        EXPECT_FALSE(manager.is_displayed(*pane));
        EXPECT_EQ(manager.dismiss_registered_pane(key), false);
        EXPECT_EQ(dismissed, 1u);
        ASSERT_EQ(manager.display_registered_pane(key), true);
        EXPECT_EQ(manager.dismiss_registered_pane(key), true);
        EXPECT_EQ(dismissed, 2u);
    });

const GameTestRegistration REGISTERED_PANE_BATCH(
    "RegisteredPaneManager", "BatchSkipsRemovedAndReregisteredPeers", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        enum class Change { Remove, Replace, Reuse };
        for (auto change : {Change::Remove, Change::Replace, Change::Reuse}) {
            RegisteredPaneManager<unsigned> manager(**context);
            unsigned dismissed{};
            unsigned peer{};
            std::shared_ptr<Pane> replacement;
            // Whichever key is visited first, its callback removes the other.
            auto close =
                [&](std::shared_ptr<Pane> const& pane) -> std::expected<void, StarException> {
                if (++dismissed != 1)
                    return {};
                auto removed = manager.deregister_pane(peer);
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
                if (change == Change::Remove)
                    return {};
                replacement = change == Change::Reuse ? *removed : pane;
                auto added = manager.register_pane(peer, PaneLayer::Hud, replacement);
                if (!added)
                    return added;
                auto shown = manager.display_registered_pane(peer);
                if (!shown)
                    return std::unexpected(std::move(shown.error()));
                EXPECT_TRUE(*shown);
                return {};
            };
            for (unsigned id : {0u, 1u}) {
                auto pane = Pane::create(**context);
                ASSERT_TRUE(pane);
                (*pane)->set_anchor(PaneAnchor::BottomLeft);
                ASSERT_TRUE(manager.register_pane(id, PaneLayer::Window, *pane,
                                                  [&, id](std::shared_ptr<Pane> const& closed) {
                                                      if (!dismissed)
                                                          peer = 1 - id;
                                                      return close(closed);
                                                  }));
                ASSERT_EQ(manager.display_registered_pane(id), true);
            }
            auto result = manager.deregister_all_panes();
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(dismissed, 2u);
            EXPECT_EQ(manager.maybe_registered_pane(peer), replacement);
            EXPECT_EQ(manager.top_pane(), replacement);
            ASSERT_TRUE(manager.deregister_all_panes());
            EXPECT_FALSE(manager.top_pane());
        }
    });

const GameTestRegistration REGISTERED_PANE_BATCH_ERROR(
    "RegisteredPaneManager", "FailedDismissStopsBatchAndAllowsRetry", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        RegisteredPaneManager<unsigned> manager(**context);
        unsigned dismissed{};
        auto close = [&](std::shared_ptr<Pane> const&) -> std::expected<void, StarException> {
            if (++dismissed == 1)
                return std::unexpected(StarException("registration dismissal failed"));
            return {};
        };
        for (unsigned id : {0u, 1u}) {
            auto pane = Pane::create(**context);
            ASSERT_TRUE(pane);
            (*pane)->set_anchor(PaneAnchor::BottomLeft);
            ASSERT_TRUE(manager.register_pane(id, PaneLayer::Window, *pane, close));
            ASSERT_EQ(manager.display_registered_pane(id), true);
        }
        auto failed = manager.deregister_all_panes();
        ASSERT_FALSE(failed);
        EXPECT_TRUE(
            std::string_view(failed.error().what()).contains("registration dismissal failed"));
        EXPECT_EQ(dismissed, 1u);
        EXPECT_TRUE(manager.top_pane());
        ASSERT_TRUE(manager.deregister_all_panes());
        EXPECT_EQ(dismissed, 2u);
        EXPECT_FALSE(manager.top_pane());
    });

const GameTestRegistration PANE_MODAL_CAPTURE(
    "PaneManager", "ModalBlocksFocusedEditorAndOnlyVisibleCanvasInterceptsClose",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        ASSERT_TRUE((*context)->refresh_keybindings());
        PaneManager manager(**context);
        auto window = Pane::create(**context);
        auto modal = Pane::create(**context);
        auto editor = text_editor(**context, "A");
        auto canvas = CanvasWidget::create(**context);
        ASSERT_TRUE(window && modal && editor && canvas);
        (*window)->set_anchor(PaneAnchor::BottomLeft);
        (*modal)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE((*window)->add_child("editor", *editor));
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *window));
        ASSERT_TRUE((*editor)->focus());
        ASSERT_EQ(manager.keyboard_captured_for_text_input(), true);

        ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, *modal));
        auto capture = manager.keyboard_capture();
        ASSERT_TRUE(capture);
        EXPECT_FALSE(capture->pane);
        EXPECT_FALSE(capture->widget);
        EXPECT_EQ(capture->mode, KeyboardCaptureMode::None);
        EXPECT_EQ(manager.keyboard_captured_for_text_input(), false);
        auto targets = manager.input_target_panes();
        ASSERT_TRUE(targets);
        EXPECT_EQ(*targets, (List<std::shared_ptr<Pane>>{*modal}));
        EXPECT_EQ(manager.send_input_event(TextInputEvent{"B"}), false);
        EXPECT_EQ((*editor)->get_text(), String("A"));

        auto group = std::make_shared<Widget>(**context);
        ASSERT_TRUE((*modal)->add_child("group", group));
        ASSERT_TRUE(group->add_child("canvas", *canvas));
        (*canvas)->set_capture_keyboard_events(true);
        ASSERT_TRUE((*canvas)->focus());
        ASSERT_TRUE(group->hide());
        EXPECT_EQ(manager.keyboard_captured_widget(), std::shared_ptr<Widget>{});
        ASSERT_TRUE(group->show());
        capture = manager.keyboard_capture();
        ASSERT_TRUE(capture);
        EXPECT_EQ(capture->pane, *modal);
        EXPECT_EQ(capture->widget, *canvas);
        EXPECT_EQ(capture->mode, KeyboardCaptureMode::KeyEvents);
        KeyDownEvent const close{Key::Escape, KeyMod::NoMod};
        ASSERT_EQ(manager.send_input_event(close), true);
        ASSERT_TRUE(manager.is_displayed(*modal));
        ASSERT_EQ(manager.send_input_event(KeyUpEvent{Key::Escape}), true);
        auto keys = (*canvas)->pull_key_events();
        ASSERT_EQ(keys.size(), 2u);
        EXPECT_EQ(keys[0].key, Key::Escape);
        EXPECT_TRUE(keys[0].keyDown);
        EXPECT_EQ(keys[1].key, Key::Escape);
        EXPECT_FALSE(keys[1].keyDown);

        ASSERT_TRUE((*canvas)->hide());
        EXPECT_EQ((*canvas)->keyboard_capture_mode(), KeyboardCaptureMode::None);
        EXPECT_EQ(manager.keyboard_captured_widget(), std::shared_ptr<Widget>{});
        ASSERT_TRUE((*canvas)->show());
        EXPECT_EQ(manager.keyboard_captured_widget(), *canvas);
        ASSERT_TRUE((*canvas)->hide());
        ASSERT_EQ(manager.send_input_event(close), true);
        EXPECT_FALSE(manager.is_displayed(*modal));
        EXPECT_EQ(manager.keyboard_captured_widget(), *editor);
        EXPECT_EQ(manager.keyboard_captured_for_text_input(), true);
        EXPECT_EQ(manager.send_input_event(TextInputEvent{"C"}), true);
        EXPECT_EQ((*editor)->get_text(), String("AC"));
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration PANE_MODAL_DRAG(
    "PaneManager", "FirstVisibleModalBlocksHitsAndCancelsUnderlyingDrags", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        PaneManager manager(**context);
        auto window = Pane::create(**context);
        auto modal = Pane::create(**context);
        auto front = Pane::create(**context);
        ASSERT_TRUE(window && modal && front);
        for (auto const& pane : {*window, *modal, *front}) {
            pane->set_anchor(PaneAnchor::BottomLeft);
            pane->set_size({40, 40});
        }
        (*modal)->set_position({20, 20});
        (*front)->set_position({60, 60});
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *window));
        MouseButtonDownEvent const press{MouseButton::Left, {4, 4}};
        ASSERT_EQ(manager.send_input_event(press), true);
        ASSERT_TRUE((*window)->drag_active());
        ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, *modal));
        EXPECT_FALSE((*window)->drag_active());
        EXPECT_FALSE(manager.get_pane_at({4, 4}));
        EXPECT_FALSE(manager.get_pane_at({PaneLayer::Window}, {24, 24}));
        EXPECT_EQ(manager.get_pane_at({24, 24}), *modal);
        EXPECT_EQ(manager.send_input_event(MouseMoveEvent{{}, {8, 10}}), false);
        EXPECT_EQ((*window)->relative_position(), Vec2I());

        ASSERT_EQ(manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, {24, 24}}),
                  true);
        ASSERT_TRUE((*modal)->drag_active());
        ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, *front));
        EXPECT_FALSE((*modal)->drag_active());
        EXPECT_FALSE(manager.get_pane_at({PaneLayer::ModalWindow}, {24, 24}));
        ASSERT_TRUE((*front)->hide());
        EXPECT_EQ(manager.get_pane_at({24, 24}), *modal);
        EXPECT_FALSE(manager.get_pane_at({4, 4}));
        ASSERT_TRUE((*modal)->hide());
        EXPECT_EQ(manager.get_pane_at({PaneLayer::Window}, {4, 4}), *window);
        EXPECT_FALSE(manager.get_pane_at({}, {4, 4}));
        EXPECT_EQ(manager.send_input_event(MouseMoveEvent{{}, {8, 10}}), false);
        EXPECT_EQ((*window)->relative_position(), Vec2I());

        // Showing an attached modal bypasses display_pane; never resume the old drag.
        ASSERT_EQ(manager.send_input_event(press), true);
        ASSERT_TRUE((*window)->drag_active());
        ASSERT_TRUE((*modal)->show());
        EXPECT_EQ(manager.send_input_event(MouseButtonUpEvent{MouseButton::Left, {8, 10}}), false);
        EXPECT_FALSE((*window)->drag_active());
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration PANE_DRAG_VISIBILITY(
    "Pane", "HiddenPaneReleasesDragAndInvalidMotionDoesNotMoveIt", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane);
        (*pane)->set_anchor(PaneAnchor::BottomLeft);
        (*pane)->set_size({40, 40});
        PaneManager manager(**context);
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *pane));
        ASSERT_EQ(manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, {4, 4}}), true);
        ASSERT_TRUE((*pane)->drag_active());
        volatile std::uint32_t infinityBits{0x7f800000u};
        auto invalid = std::bit_cast<float>(std::uint32_t{infinityBits});
        EXPECT_EQ(manager.send_input_event(MouseMoveEvent{{}, {invalid, 8}}), false);
        EXPECT_EQ((*pane)->relative_position(), Vec2I());
        ASSERT_EQ(manager.send_input_event(MouseMoveEvent{{}, {8, 10}}), true);
        EXPECT_EQ((*pane)->relative_position(), Vec2I(4, 6));
        ASSERT_TRUE((*pane)->hide());
        EXPECT_FALSE((*pane)->drag_active());
        EXPECT_EQ(manager.send_input_event(MouseMoveEvent{{}, {12, 12}}), false);
        ASSERT_TRUE((*pane)->show());
        EXPECT_EQ(manager.send_input_event(MouseMoveEvent{{}, {16, 16}}), false);
        EXPECT_EQ((*pane)->relative_position(), Vec2I(4, 6));
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration PANE_DISPLAY_ROLLBACK(
    "PaneManager", "FailedDisplayDoesNotRetainPaneOrDismissCallback", [](GameTest& fixture) {
        struct FailingPane final : Pane {
            explicit FailingPane(GuiContext& context) : Pane(context) {}
            std::expected<void, StarException> displayed() override {
                auto shown = Pane::displayed();
                if (shown && std::exchange(fail, false))
                    return std::unexpected(StarException("display interrupted"));
                return shown;
            }
            bool fail{true};
        };
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        PaneManager manager(**context);
        auto pane = std::make_shared<FailingPane>(**context);
        unsigned dismissed{};
        auto notify = [&](std::shared_ptr<Pane> const&) -> std::expected<void, StarException> {
            ++dismissed;
            return {};
        };
        // Without a window, centering fails before displayed() is called.
        EXPECT_FALSE(manager.display_pane(PaneLayer::Window, pane, notify));
        EXPECT_FALSE(manager.is_displayed(pane));
        pane->set_anchor(PaneAnchor::BottomLeft);
        auto interrupted = manager.display_pane(PaneLayer::Window, pane, notify);
        ASSERT_FALSE(interrupted);
        EXPECT_NE(std::string_view(interrupted.error().what()).find("display interrupted"),
                  std::string_view::npos);
        EXPECT_FALSE(manager.is_displayed(pane));
        EXPECT_FALSE(pane->visibility());
        EXPECT_TRUE(pane->is_dismissed());
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, pane));
        ASSERT_TRUE(manager.dismiss_pane(pane));
        EXPECT_EQ(dismissed, 0u);
    });

const GameTestRegistration PANE_REENTRANT_CLOSE(
    "PaneManager", "GuiCloseCanDismissAnotherPaneAndReopenOnAnotherLayer", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        ASSERT_TRUE((*context)->refresh_keybindings());
        PaneManager manager(**context);
        auto window = Pane::create(**context);
        auto other = Pane::create(**context);
        ASSERT_TRUE(window && other);
        (*window)->set_anchor(PaneAnchor::BottomLeft);
        (*other)->set_anchor(PaneAnchor::BottomLeft);
        unsigned closed{};
        auto reopen = [&](std::shared_ptr<Pane> const& pane) -> std::expected<void, StarException> {
            ++closed;
            EXPECT_EQ(pane, *window);
            EXPECT_FALSE(manager.is_displayed(pane));
            if (auto removed = manager.dismiss_pane(*other); !removed)
                return removed;
            return manager.display_pane(PaneLayer::Hud, pane);
        };
        ASSERT_TRUE(manager.display_pane(PaneLayer::World, *other));
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *window, reopen));
        ASSERT_EQ(manager.send_input_event(KeyDownEvent{Key::Escape, KeyMod::NoMod}), true);
        EXPECT_FALSE(manager.is_displayed(*other));
        EXPECT_TRUE((*other)->is_dismissed());
        EXPECT_EQ(manager.top_pane({PaneLayer::Hud}), *window);
        EXPECT_TRUE((*window)->visibility());
        ASSERT_TRUE(manager.dismiss_all_panes());
        EXPECT_EQ(closed, 1u);
    });

const GameTestRegistration
    PANE_LUA_SOUNDS("Pane", "StopAllSoundsReportsOnlyMatchingPlayback", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
        auto context =
            GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2), {});
        ASSERT_TRUE(context);
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane && (*pane)->displayed());
        auto callbacks = (*pane)->make_pane_callbacks();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(callbacks && engine);
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua && lua->set_callbacks("pane", *callbacks));
        auto result = lua->eval<bool>(R"LUA(
            local sound = "/sfx/interface/voice_on.ogg"
            assert(pane.stopAllSounds() == false)
            pane.playSound(sound)
            assert(pane.stopAllSounds("different") == false)
            assert(pane.stopAllSounds(sound) == true)
            assert(pane.stopAllSounds(sound) == false)
            pane.playSound(sound, -1)
            return pane.stopAllSounds() == true and pane.stopAllSounds() == false
        )LUA");
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_TRUE(*result);
        ASSERT_TRUE((*pane)->dismissed());
    });

#if defined(__linux__)
void exercise_pane_manager_layout(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(fixture.root());
    ASSERT_TRUE(input);
    auto context = make_creation_context(fixture.root(), application, **input);
    ASSERT_TRUE(context);
    auto& gui = **context;
    PaneManager manager(gui);
    gui.set_interface_scale(2);
    auto bounds = gui.window_interface_size();
    ASSERT_TRUE(bounds);
    auto centered = Pane::create(gui);
    auto existing = Pane::create(gui);
    auto hidden = Pane::create(gui);
    ASSERT_TRUE(centered && existing && hidden);
    (*centered)->set_size({35, 23});
    ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *centered));
    for (auto const& pane : {*existing, *hidden}) {
        pane->set_anchor(PaneAnchor::BottomLeft);
        pane->set_size({20, 10});
        pane->set_position({14, 18});
        ASSERT_TRUE(manager.display_pane(PaneLayer::Hud, pane));
    }
    ASSERT_TRUE(manager.render());
    EXPECT_EQ((*centered)->relative_position(), (Vec2I(*bounds) - (*centered)->size()) / 2);
    EXPECT_EQ((*existing)->relative_position(), Vec2I(14, 18));
    ASSERT_TRUE((*hidden)->hide());

    gui.set_interface_scale(3);
    auto added = Pane::create(gui);
    ASSERT_TRUE(added);
    (*added)->set_anchor(PaneAnchor::BottomLeft);
    (*added)->set_size({8, 8});
    (*added)->set_position({9, 11});
    ASSERT_TRUE(manager.display_pane(PaneLayer::World, *added));
    ASSERT_TRUE(manager.render_layers(PaneLayer::Background, PaneLayer::Background));
    EXPECT_EQ((*existing)->relative_position(), Vec2I(21, 27));
    ASSERT_TRUE((*hidden)->show());
    ASSERT_TRUE(manager.render_layers(PaneLayer::Tooltip, PaneLayer::World));
    EXPECT_EQ((*existing)->relative_position(), Vec2I(21, 27));
    EXPECT_EQ((*hidden)->relative_position(), Vec2I(21, 27));
    EXPECT_EQ((*added)->relative_position(), Vec2I(9, 11));

    // The manager sees the same scale twice, but this display began in between.
    ASSERT_TRUE(manager.dismiss_pane(*added));
    gui.set_interface_scale(2);
    (*added)->set_position({6, 8});
    ASSERT_TRUE(manager.display_pane(PaneLayer::World, *added));
    gui.set_interface_scale(3);
    ASSERT_TRUE(manager.render());
    EXPECT_EQ((*added)->relative_position(), Vec2I(9, 12));
    EXPECT_EQ((*existing)->relative_position(), Vec2I(21, 27));

    // A failed scale migration after the HUD must not rescale its prefix on retry.
    (*added)->set_position({std::numeric_limits<int>::max() / 2, 0});
    gui.set_interface_scale(9);
    EXPECT_FALSE(manager.render());
    (*added)->set_position({1, 1});
    ASSERT_TRUE(manager.render());
    EXPECT_EQ((*existing)->relative_position(), Vec2I(63, 81));
    EXPECT_EQ((*added)->relative_position(), Vec2I(3, 3));

    gui.set_interface_scale(1);
    (*existing)->set_anchor_offset({4, 2});
    (*added)->set_anchor(PaneAnchor::TopRight);
    (*added)->set_anchor_offset({-3, -1});
    ASSERT_TRUE(manager.bring_pane_adjacent(*existing, *added, -2.5f));
    // Anchor origin (11, 11), 20x10 with a two-unit overlap, target 8x8.
    EXPECT_EQ((*added)->position(), Vec2I(29, 12));
    ASSERT_TRUE(manager.render());
    EXPECT_EQ((*added)->position(), Vec2I(29, 12));
    EXPECT_FALSE(manager.bring_pane_adjacent(*existing, *added, std::numeric_limits<float>::max()));
    EXPECT_EQ((*added)->position(), Vec2I(29, 12));
    bounds = gui.window_interface_size();
    ASSERT_TRUE(bounds);
    (*added)->set_size(Vec2I(*bounds) + Vec2I(4, 6));
    ASSERT_TRUE(manager.bring_pane_adjacent(*existing, *added, 3));
    EXPECT_EQ((*added)->position(), Vec2I());

    // A real canvas error occurs after the widget installs its scissor.
    auto canvas = CanvasWidget::create(gui);
    ASSERT_TRUE(canvas);
    (*canvas)->set_size({10, 10});
    (*canvas)->draw_tiled_image("/interface/title/joinserverUp.png", 0, {}, {0, 0, 8, 8},
                                Vec4B::filled(255));
    ASSERT_TRUE((*existing)->add_child("invalid", *canvas));
    ASSERT_TRUE(manager.render_layers(PaneLayer::Background, PaneLayer::Background));
    EXPECT_FALSE(manager.render_layers(PaneLayer::Hud, PaneLayer::Hud));
    EXPECT_FALSE(application.renderer()->scissor_rect());
    ASSERT_TRUE((*existing)->remove_child("invalid"));
    manager.set_background_widget(*canvas);
    EXPECT_FALSE(manager.render());
    EXPECT_FALSE(application.renderer()->scissor_rect());
}

const GameTestRegistration PANE_MANAGER_LAYOUT(
    "PaneManager", "SplitScaleAdjacentPlacementAndFailureClip",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_pane_manager_layout); });

void exercise_pane_input_and_clip(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context);
    (*context)->set_interface_scale(1.5f);
    auto pane = Pane::create(**context);
    ASSERT_TRUE(pane && (*pane)->displayed());
    ASSERT_TRUE((*pane)->set_bg("/interface/title/joinserverUp.png"));
    (*pane)->set_size({180, 100});
    auto icon = std::make_shared<Widget>(**context);
    icon->set_size({12, 12});
    ASSERT_TRUE((*pane)->set_title(icon, "Title", "Subtitle"));
    RectI const clip{0, 0, 160, 90};
    ASSERT_TRUE((*pane)->render(clip));
    EXPECT_EQ(application.renderer()->scissor_rect(), RectI(RectF(clip).scaled(1.5f)));

    auto back = ButtonWidget::create(**context);
    auto front = ButtonWidget::create(**context);
    ASSERT_TRUE(back && front);
    std::string clicks;
    for (auto const& button : {*back, *front}) {
        button->set_invisible(true);
        button->set_position({10, 10});
        button->set_size({40, 20});
        button->set_callback([&](Widget& self) -> std::expected<void, StarException> {
            clicks += self.name().utf8();
            return {};
        });
    }
    ASSERT_TRUE((*pane)->add_child("back", *back));
    ASSERT_TRUE((*pane)->add_child("front", *front));
    ASSERT_TRUE((*pane)->render(clip));
    auto center = (*front)->screen_bound_rect().center();
    ASSERT_TRUE((*front)->in_member(center) && (*back)->in_member(center));
    auto pixel = Vec2F(center) * (*context)->interface_scale();
    volatile std::uint32_t infinityBits{0x7f800000u};
    for (float x :
         {std::bit_cast<float>(infinityBits | 0x400000u), std::numeric_limits<float>::max()}) {
        EXPECT_EQ((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, {x, pixel[1]}}),
                  false);
        EXPECT_FALSE((*pane)->drag_active());
    }
    ASSERT_EQ((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, pixel}), true);
    EXPECT_TRUE((*front)->is_pressed());
    EXPECT_FALSE((*back)->is_pressed());
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, pixel}));
    EXPECT_EQ(clicks, "front");
    ASSERT_TRUE((*front)->hide());
    ASSERT_EQ((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, pixel}), true);
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, pixel}));
    EXPECT_EQ(clicks, "frontback");
}

const GameTestRegistration PANE_INPUT_CLIP(
    "Pane", "TitleRestoresClipAndTopButtonOwnsClickAtFractionalScale",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_pane_input_and_clip); });

void exercise_manager_tooltip(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto patch = File::relative_to(overlay, "panes.config.patch");
    ASSERT_TRUE(File::write_file(String(R"({
        "tooltipMouseoverRadius":1.4142135623730951,
        "tooltipMouseoverOffset":[4,-3],
        "tooltipMouseoverTime":1
    })"),
                                 patch));
    auto root =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "hover.config");
    ASSERT_TRUE(root) << root.error().what();
    auto config = (*root)->configuration();
    ASSERT_TRUE(config && (*config)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(**root, {}, application.app_controller());
    ASSERT_TRUE(context);
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto const pixels = application.renderer()->screen_size();
    gui.set_interface_scale(1);
    gui.set_interface_scale(pixels[0] / (128.5f * gui.interface_scale()));
    Vec2I const bounds{Vec2F(pixels) / gui.interface_scale()};
    ASSERT_EQ(bounds[0], 128);
    ASSERT_GT(bounds[1], 20);

    struct HoverPane final : Pane {
        explicit HoverPane(GuiContext& gui) : Pane(gui) {
            set_anchor(PaneAnchor::BottomLeft);
        }
        std::expected<std::shared_ptr<Pane>, StarException> create_tooltip(Vec2I const&) override {
            ++requests;
            if (onCreate)
                onCreate();
            return tip;
        }
        std::expected<void, StarException> displayed() override {
            auto shown = Pane::displayed();
            if (shown && onDisplay)
                onDisplay();
            return shown;
        }
        std::expected<void, StarException> dismissed() override {
            auto closed = Pane::dismissed();
            if (closed && onDismiss)
                onDismiss();
            return closed;
        }
        unsigned requests{};
        std::shared_ptr<Pane> tip;
        std::function<void()> onCreate, onDisplay, onDismiss;
    };
    auto created = PaneManager::create(gui);
    ASSERT_TRUE(created) << created.error().what();
    auto& manager = **created;
    auto parent = std::make_shared<HoverPane>(gui);
    auto tip = std::make_shared<HoverPane>(gui);
    parent->tip = tip;
    parent->set_size(bounds);
    tip->set_size({10, 6});
    ASSERT_TRUE(manager.display_pane(PaneLayer::Window, parent));
    auto move = [&](Vec2I point) {
        auto pixel = (Vec2F(point) + Vec2F(0.5f, 0.5f)) * gui.interface_scale();
        return manager.send_input_event(MouseMoveEvent{{}, pixel});
    };
    ASSERT_TRUE(move({114, 10}));
    ASSERT_TRUE(manager.update(0.5f));
    EXPECT_FALSE(manager.is_displayed(tip));
    ASSERT_TRUE(manager.update(0.5f));
    ASSERT_TRUE(manager.is_displayed(tip));
    EXPECT_EQ(tip->position(), Vec2I(118, 1));
    // A one-pixel diagonal is on the rounded radius. The preferred right edge
    // would be 129, which fits ceil(window / scale) but not the physical surface.
    ASSERT_TRUE(move({115, 11}));
    ASSERT_TRUE(manager.update(0));
    EXPECT_EQ(parent->requests, 1u);
    EXPECT_EQ(tip->position(), Vec2I(101, 2));
    ASSERT_TRUE(move({116, 10}));
    ASSERT_TRUE(manager.update(0));
    EXPECT_EQ(parent->requests, 2u);
    tip->set_size({20, 8});
    ASSERT_TRUE(manager.update(0));
    EXPECT_EQ(tip->position(), Vec2I(92, 13));
    ASSERT_TRUE(manager.update(1));
    EXPECT_EQ(parent->requests, 3u);

    tip->set_size(bounds - Vec2I(1, 1));
    ASSERT_TRUE(move({1, bounds[1] - 1}));
    ASSERT_TRUE(manager.update(0));
    EXPECT_EQ(tip->position(), Vec2I(0, 1));
    tip->set_size(bounds + Vec2I(1, 1));
    ASSERT_TRUE(manager.update(0));
    EXPECT_EQ(tip->position(), Vec2I(0, 0));

    // Dismissal can invalidate a still-attached source before the next request.
    auto const before = parent->requests;
    tip->onDismiss = [&] { EXPECT_TRUE(parent->hide()); };
    ASSERT_TRUE(manager.update(1));
    EXPECT_EQ(parent->requests, before);
    EXPECT_FALSE(manager.is_displayed(tip));
    tip->onDismiss = {};
    ASSERT_TRUE(parent->show());

    // A modal blocks the original source even outside its own bounds.
    auto modal = std::make_shared<HoverPane>(gui);
    modal->set_size({1, 1});
    for (auto& hook : {std::ref(parent->onCreate), std::ref(tip->onDisplay)}) {
        hook.get() = [&] { EXPECT_TRUE(manager.display_pane(PaneLayer::ModalWindow, modal)); };
        ASSERT_TRUE(manager.update(1));
        EXPECT_TRUE(manager.is_displayed(modal));
        EXPECT_FALSE(manager.is_displayed(tip));
        hook.get() = {};
        ASSERT_TRUE(manager.dismiss_pane(modal));
    }
    ASSERT_TRUE(manager.dismiss_all_panes());

    ASSERT_TRUE(
        File::write_file(String(R"({"tooltipMouseoverRadius":-1,"tooltipMouseoverTime":1})"),
                         patch));
    ASSERT_TRUE((*root)->hot_reload());
    auto immediate = PaneManager::create(gui);
    ASSERT_TRUE(immediate);
    ASSERT_TRUE((*immediate)->display_pane(PaneLayer::Window, parent));
    ASSERT_TRUE((*immediate)->update(1));
    ASSERT_TRUE((*immediate)->is_displayed(tip));
    auto replacement = std::make_shared<HoverPane>(gui);
    parent->tip = replacement;
    ASSERT_TRUE((*immediate)->update(0));
    EXPECT_FALSE((*immediate)->is_displayed(tip));
    EXPECT_TRUE((*immediate)->is_displayed(replacement));
    ASSERT_TRUE((*immediate)->dismiss_all_panes());
}

const GameTestRegistration PANE_MANAGER_TOOLTIP(
    "PaneManager", "TooltipMovementFractionalBoundsAndCallbackOwnership",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_manager_tooltip); });
#endif

class InputOrderPane : public Pane {
public:
    static std::expected<std::shared_ptr<InputOrderPane>, StarException> create(GuiContext& context,
                                                                                bool consumes) {
        auto pane = std::shared_ptr<InputOrderPane>(new InputOrderPane(context, consumes));
        if (auto result = pane->initialize_pane(); !result)
            return std::unexpected(std::move(result.error()));
        pane->set_anchor(PaneAnchor::BottomLeft);
        pane->set_size({10, 10});
        return pane;
    }
    std::expected<bool, StarException> send_event(InputEvent const& event) override {
        return consumes_ && std::holds_alternative<MouseButtonDownEvent>(event);
    }
private:
    InputOrderPane(GuiContext& context, bool consumes) : Pane(context), consumes_(consumes) {}
    bool consumes_;
};

const GameTestRegistration STABLE_HUD_ORDER(
    "ScriptedHud", "PointerConsumptionRaisesWindowsButNotFixedLayers", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        for (auto layer : {PaneLayer::Hud, PaneLayer::World, PaneLayer::Window}) {
            PaneManager manager(**context);
            auto back = InputOrderPane::create(**context, true);
            auto front = InputOrderPane::create(**context, false);
            ASSERT_TRUE(back) << back.error().what();
            ASSERT_TRUE(front) << front.error().what();
            ASSERT_TRUE(manager.display_pane(layer, *back, {}));
            ASSERT_TRUE(manager.display_pane(layer, *front, {}));
            EXPECT_EQ(manager.top_pane({layer}), *front);
            auto consumed =
                manager.send_input_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
            ASSERT_TRUE(consumed) << consumed.error().what();
            EXPECT_TRUE(*consumed);
            EXPECT_EQ(manager.top_pane({layer}), layer == PaneLayer::Window ? *back : *front);
            ASSERT_TRUE(manager.dismiss_all_panes());
        }
    });

const GameTestRegistration UI_WORLD_SCOPE(
    "LuaUiManager", "WorldAndPlayerTransitionsDropScopedEventsBeforeReleasingNativePane",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto worldPane = std::move(*created);
        ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
        worldPane->set_anchor(PaneAnchor::BottomLeft);
        auto displayed = panes.display_pane(PaneLayer::Window, worldPane, {});
        ASSERT_TRUE(displayed) << displayed.error().what();
        std::weak_ptr<Pane> released = worldPane;
        auto retained = worldPane->make_pane_callbacks();
        ASSERT_TRUE(retained) << retained.error().what();
        ASSERT_TRUE(script->set_callbacks("retained", *retained));
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        unsigned destroyed = 0;
        ASSERT_TRUE(
            callbacks
                .register_callback("destroyPane",
                                   [&](String const& id) -> std::expected<void, StarException> {
                                       if ((id == "worldOpen" || id == "playerOpen") && worldPane) {
                                           if (auto dismissed = panes.dismiss_pane(worldPane);
                                               !dismissed)
                                               return std::unexpected(std::move(dismissed.error()));
                                           worldPane.reset();
                                           ++destroyed;
                                       }
                                       return {};
                                   }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!worldPane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = worldPane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!worldPane)
                                                return std::unexpected(
                                                    GuiException("Missing scoped pane"));
                                            return worldPane->show();
                                        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        // Suspension releases a real displayed Pane before any queued dispatch.
        // No callPane echo exists: dispatch before teardown fails.
        auto suspended = script->eval<Json>(R"LUA(
    local state = {
      session = {inWorld = true, worldGeneration = 1, playerGeneration = 1},
      open = {worldOpen = true, worldClosed = false, sessionPane = true}
    }
    local definitions = {
      worldOpen = {config = {}, scope = "world"},
      worldClosed = {config = {}, scope = "world"},
      sessionPane = {config = {}, scope = "session"}
    }
    manager = UiManager.new(state, definitions, state.session)
    manager:enqueue("worldOpen", "message", {old = true})
    manager:enqueue("worldClosed", "message", {old = true})
    manager:enqueue("$ui", "open", {id = "worldOpen"})
    manager:enqueue("$ui", "close", {id = "worldClosed"})
    manager:enqueue("sessionPane", "message", {keep = true})
    manager:enqueue("$ui", "open", {id = "sessionPane"})
    manager:enqueue("$ui", "register", {id = "worldOpen", definition = definitions.worldOpen})
    manager:suspend({inWorld = true, worldGeneration = 1, playerGeneration = 2})
    local alive = pcall(retained.isDisplayed)
    return {#state.queue, state.queue[1].id, state.queue[2].payload.id,
      state.queue[3].event, state.open.worldOpen == nil,
      state.open.worldClosed == nil, state.open.sessionPane, alive}
  )LUA");
        ASSERT_TRUE(suspended) << suspended.error().what();
        EXPECT_EQ(*suspended, (Json(JsonArray{3, "sessionPane", "sessionPane", "register", true,
                                              true, true, false})));
        EXPECT_EQ(destroyed, 1u);
        EXPECT_TRUE(released.expired());
        EXPECT_FALSE(panes.top_pane());

        created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        worldPane = std::move(*created);
        ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
        worldPane->set_anchor(PaneAnchor::BottomLeft);
        displayed = panes.display_pane(PaneLayer::Window, worldPane, {});
        ASSERT_TRUE(displayed) << displayed.error().what();
        released = worldPane;
        // Engine replacement can bypass suspend. Restoring the real Lua checkpoint
        // must apply the same old-world event filtering before adopting instances.
        auto restored = script->eval<Json>(R"LUA(
    local state = {
      session = {inWorld = true, worldGeneration = 1},
      open = {worldOpen = true},
      queue = jarray()
    }
    manager = UiManager.new(state, {worldOpen = {config = {}, scope = "world"}},
      {inWorld = true, worldGeneration = 2})
    manager:enqueue("worldOpen", "message", {old = true})
    manager:restore()
    return {#state.queue, state.open.worldOpen == nil}
  )LUA");
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(*restored, (Json(JsonArray{0, true})));
        EXPECT_EQ(destroyed, 2u);
        EXPECT_TRUE(released.expired());
        EXPECT_FALSE(panes.top_pane());

        // Player scope survives a warp (including controller restore) but must drop
        // both direct events and control requests before another player can see them.
        for (bool restoreTransition : {false, true}) {
            created = ScriptTestPane::create(**context);
            ASSERT_TRUE(created) << created.error().what();
            worldPane = std::move(*created);
            ASSERT_TRUE(worldPane->set_lua_root(*luaRoot));
            worldPane->set_anchor(PaneAnchor::BottomLeft);
            ASSERT_TRUE(panes.display_pane(PaneLayer::Window, worldPane, {}));
            released = worldPane;
            auto survived = script->eval<Json>(R"LUA(
      checkpoint = {
        session = {hasPlayer = true, inWorld = true, worldGeneration = 1, playerGeneration = 1},
        open = {playerOpen = true},
        queue = jarray()
      }
      definitions = {playerOpen = {config = {}, scope = "player", open = false}}
      manager = UiManager.new(checkpoint, definitions, checkpoint.session)
      manager:enqueue("playerOpen", "show", {message = "old player"})
      manager:enqueue("$ui", "open", {id = "playerOpen"})
      manager:suspend({hasPlayer = true, inWorld = false, worldGeneration = 2, playerGeneration = 1})
      manager = UiManager.new(checkpoint, definitions,
        {hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 1})
      manager:restore()
      return {checkpoint.open.playerOpen, #checkpoint.queue}
    )LUA");
            ASSERT_TRUE(survived) << survived.error().what();
            EXPECT_EQ(*survived, (Json(JsonArray{true, 2})));
            EXPECT_FALSE(released.expired());
            EXPECT_EQ(panes.top_pane(), worldPane);
            auto dropped = script->eval<Json>(String(std::string_view(restoreTransition ? R"LUA(
      manager = UiManager.new(checkpoint, definitions,
        {hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 2})
      manager:restore()
      return {checkpoint.open.playerOpen == nil, #checkpoint.queue}
    )LUA"
                                                                                        : R"LUA(
      manager:suspend({hasPlayer = true, inWorld = true, worldGeneration = 3, playerGeneration = 2})
      return {checkpoint.open.playerOpen == nil, #checkpoint.queue}
    )LUA")));
            ASSERT_TRUE(dropped) << dropped.error().what();
            EXPECT_EQ(*dropped, (Json(JsonArray{true, 0})));
            EXPECT_TRUE(released.expired());
            EXPECT_FALSE(panes.top_pane());
        }
        auto unavailable = script->eval<bool>(R"LUA(
    manager = UiManager.new({}, definitions, {hasPlayer = false, inWorld = false, playerGeneration = 2})
    return manager:open("playerOpen")
  )LUA");
        ASSERT_TRUE(unavailable) << unavailable.error().what();
        EXPECT_FALSE(*unavailable);
    });

const GameTestRegistration UI_INPUT_AND_QUEUE(
    "LuaUiManager", "NativePriorityReloadPairingAndDeferredHandlerEvents", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        PaneManager panes(**context);
        Map<String, std::shared_ptr<ScriptTestPane>> instances;
        LuaUpdateScript controller(fixture.root());
        ASSERT_TRUE(controller.set_script("/interface/asterbound/ui/manager.lua"));
        ASSERT_TRUE(controller.set_lua_root(*luaRoot));
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const& id) {
            auto instance = instances.find_ref(id);
            return instance && instance->get()->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const& id)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            auto instance = instances.find_ref(id);
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->get()->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("callPane",
                                        [&](String const& id, String const& method,
                                            JsonArray const& args)
                                            -> std::expected<std::optional<Json>, StarException> {
                                            auto instance = instances.find_ref(id);
                                            if (!instance)
                                                return std::unexpected(
                                                    GuiException("Missing test pane"));
                                            return instance->get()->call(method, args);
                                        }));
        ASSERT_TRUE(callbacks.register_callback("displayRegisteredPane",
                                                [&](String const& id)
                                                    -> std::expected<void, StarException> {
                                                    auto instance = instances.find_ref(id);
                                                    if (!instance)
                                                        return std::unexpected(
                                                            GuiException("Missing test pane"));
                                                    if (panes.is_displayed(instance->get()))
                                                        return instance->get()->show();
                                                    return panes.display_pane(PaneLayer::Window,
                                                                              instance->get(), {});
                                                }));
        ASSERT_TRUE(
            callbacks
                .register_callback("destroyPane",
                                   [&](String const& id) -> std::expected<void, StarException> {
                                       auto instance = instances.find_ref(id);
                                       if (!instance)
                                           return {};
                                       if (panes.is_displayed(instance->get())) {
                                           if (auto dismissed = panes.dismiss_pane(instance->get());
                                               !dismissed)
                                               return std::unexpected(std::move(dismissed.error()));
                                       }
                                       instances.remove(id);
                                       return {};
                                   }));
        ASSERT_TRUE(callbacks.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(callbacks.register_callback("paneInputTargets",
                                                [&]() -> std::expected<JsonArray, StarException> {
                                                    auto targets = panes.input_target_panes();
                                                    if (!targets)
                                                        return std::unexpected(
                                                            std::move(targets.error()));
                                                    JsonArray ids;
                                                    for (auto const& pane : *targets)
                                                        for (auto const& entry : instances)
                                                            if (entry.second == pane)
                                                                ids.push_back(entry.first);
                                                    return ids;
                                                }));
        ASSERT_TRUE(controller.add_callbacks("interface", callbacks));
        ASSERT_TRUE(controller.init());
        unsigned cancellations = 0;
        for (auto const& id : {String("a"), String("b")}) {
            auto created = ScriptTestPane::create(**context);
            ASSERT_TRUE(created) << created.error().what();
            auto pane = std::move(*created);
            pane->set_anchor(PaneAnchor::BottomLeft);
            ASSERT_TRUE(pane->set_lua_root(*luaRoot));
            LuaCallbacks host;
            ASSERT_TRUE(
                host.register_callback("send",
                                       [&, id](String const& event,
                                               Json payload) -> std::expected<void, StarException> {
                                           auto queued =
                                               controller.invoke<Json>("enqueue", id, event,
                                                                       std::move(payload));
                                           if (!queued)
                                               return std::unexpected(std::move(queued.error()));
                                           return {};
                                       }));
            ASSERT_TRUE(host.register_callback("cancelled", [&]() { ++cancellations; }));
            ASSERT_TRUE(pane->add_callbacks("host", std::move(host)));
            auto displayed = panes.display_pane(PaneLayer::Window, pane, {});
            ASSERT_TRUE(displayed) << displayed.error().what();
            ASSERT_TRUE(pane->evaluate(R"LUA(
      function onAction(action, pressed, event)
        storage.held = pressed
        if event and event.cancelled then host.cancelled() end
        return true
      end
      function onEvent(name, payload)
        storage.events = (storage.events or 0) + 1
        host.send(name, payload)
      end
    )LUA"));
            instances.set(id, std::move(pane));
        }
        String setup = R"LUA(
    local definitions = {
      a = {config = {}, scope = "session", order = 100, actions = {Probe = "hold"}},
      b = {config = {}, scope = "session", order = 0, actions = {Probe = "hold"}}
    }
    storage.open = storage.open or {a = true, b = true}
    manager = UiManager.new(storage, definitions, {inWorld = true, worldGeneration = 1})
    manager:restore()
    function enqueue(id, event, payload) manager:enqueue(id, event, payload) end
    return true
  )LUA";
        ASSERT_TRUE(controller.eval<Json>(setup));
        auto initial = controller.eval<Json>(R"LUA(
    local order = UiManager.new({}, {b = {config = {}, order = 1}}, {})
    assert(order:ordered()[1] == "b")
    order:register("a", {config = {}, order = 1})
    assert(table.concat(order:ordered()) == "ab")
    order:register("a", {config = {}, order = 2})
    assert(table.concat(order:ordered()) == "ba")
    local configured = pcall(UiManager.new, {}, {Inventory = {config = {}}}, {})
    local registered = pcall(function() manager:register("Inventory", {config = {}, open = true}) end)
    local handled = manager:input({type = "keyDown", key = 1, actions = {"Probe"}})
    return {configured, registered, manager.definitions.Inventory == nil,
      storage.registered.Inventory == nil, handled, storage.pressed["1"].id}
  )LUA");
        ASSERT_TRUE(initial) << initial.error().what();
        ASSERT_TRUE(*initial);
        EXPECT_EQ(**initial, (Json(JsonArray{false, false, true, true, true, "b"})));

        auto a = instances.value("a");
        auto b = instances.value("b");
        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        ASSERT_TRUE(panes.dismiss_pane(a));
        auto redisplayed = panes.display_pane(PaneLayer::Window, a, {});
        ASSERT_TRUE(redisplayed) << redisplayed.error().what();
        // Native redisplay raises A above B despite the fixed declaration order.
        ASSERT_TRUE(
            a->evaluate("function onAction(action, pressed, event) storage.held = pressed; if "
                        "event and event.cancelled then host.cancelled() end; return true end"));
        auto raised = controller.eval<Json>("manager:input({type='keyDown', key=2, "
                                            "actions={'Probe'}}); return storage.pressed['2'].id");
        ASSERT_TRUE(raised) << raised.error().what();
        ASSERT_TRUE(*raised);
        EXPECT_EQ(**raised, Json("a"));
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto blocked = controller.eval<Json>(
            "return manager:input({type='keyDown', key=3, actions={'Probe'}})");
        ASSERT_TRUE(blocked) << blocked.error().what();
        ASSERT_TRUE(*blocked);
        EXPECT_EQ(**blocked, Json(false));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        auto editor = text_editor(**context, "");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(b->add_child("editor", *editor));
        ASSERT_TRUE((*editor)->focus());
        auto captured = panes.input_target_panes();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, (List<std::shared_ptr<Pane>>{b}));
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal));
        auto covered = controller.eval<Json>(R"LUA(
    return #interface.paneInputTargets() == 0 and
      not manager:input({type = "keyDown", key = 3, actions = {"Probe"}})
  )LUA");
        ASSERT_TRUE(covered && *covered);
        EXPECT_EQ(**covered, Json(true));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        ASSERT_TRUE((*editor)->blur());

        ASSERT_TRUE(controller.uninit());
        ASSERT_TRUE(controller.init());
        ASSERT_TRUE(controller.eval<Json>(setup));
        auto released = controller.eval<Json>(R"LUA(
    local paired = manager:input({type = "keyUp", key = 1, actions = {}})
    manager:close("a")
    return {paired, storage.pressed["1"] == nil, storage.pressed["2"] == nil}
  )LUA");
        ASSERT_TRUE(released) << released.error().what();
        ASSERT_TRUE(*released);
        EXPECT_EQ(**released, (Json(JsonArray{true, true, true})));
        EXPECT_EQ(cancellations, 1u);
        auto held = b->evaluate("return storage.held");
        ASSERT_TRUE(held) << held.error().what();
        ASSERT_TRUE(*held);
        EXPECT_EQ(**held, Json(false));

        auto first = controller.eval<Json>(
            "manager:enqueue('b','pulse',{}); manager:update(); return #storage.queue");
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(*first);
        EXPECT_EQ(**first, Json(1));
        auto events = b->evaluate("return storage.events");
        ASSERT_TRUE(events) << events.error().what();
        ASSERT_TRUE(*events);
        EXPECT_EQ(**events, Json(1));
        auto second = controller.eval<Json>("manager:update(); return #storage.queue");
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(*second);
        EXPECT_EQ(**second, Json(1));
        events = b->evaluate("return storage.events");
        ASSERT_TRUE(events) << events.error().what();
        ASSERT_TRUE(*events);
        EXPECT_EQ(**events, Json(2));
        // The first event echoes into the next batch. On failure the untouched
        // tail must precede that echo; the failing operation must not replay.
        auto recovery = controller.eval<Json>(R"LUA(
    manager:enqueue("$ui", "missing", {})
    manager:enqueue("b", "tail1", {})
    manager:enqueue("b", "tail2", {})
    local ok, err = pcall(manager.flush, manager)
    assert(not ok and tostring(err):find("Unknown UI operation: missing", 1, true))
    manager:flush()
    return {storage.queue[1].event, storage.queue[2].event, storage.queue[3].event, #storage.queue}
  )LUA");
        ASSERT_TRUE(recovery && *recovery);
        EXPECT_EQ(**recovery, (Json(JsonArray{"tail1", "tail2", "pulse", 3})));
        ASSERT_TRUE(controller.eval<Json>("manager:shutdown()"));
        ASSERT_TRUE(controller.uninit());
        EXPECT_TRUE(instances.empty());
        EXPECT_FALSE(panes.top_pane());
    });

const GameTestRegistration STATUS_PRESENTATION(
    "LuaStatusPresentation", "LayoutMasksAndOverlappingTooltips", [](GameTest& fixture) {
        auto root = LuaRoot::create(fixture.root());
        ASSERT_TRUE(root) << root.error().what();
        auto script = (*root)->create_context("/interface/asterbound/status/status.lua");
        ASSERT_TRUE(script) << script.error().what();
        // Exercise the production presentation algorithm independently of a display.
        // The GUI smoke separately checks these commands against real effect pixels.
        auto result = script->eval<Json>(R"LUA(
    local effects = {{"hidden", 1}, {"wide", 1}, {"timed", 0.45}}
    local definitions = {
      hidden = {},
      wide = {icon = "/wide.png", label = ""},
      timed = {icon = "/timed.png", label = "Timed"}
    }
    local dimensions = {["/wide.png"] = {16, 10}, ["/timed.png"] = {8, 6}}
    local frame, bounds, anchor
    local surface = {
      clear = function() frame = {} end,
      drawImage = function(_, image, position)
        frame[#frame + 1] = {image, {position[1], position[2]}}
      end
    }
    widget = {bindCanvas = function() return surface end, setSize = function() end}
    pane = {
      setSize = function(size) bounds = size end,
      setAnchorOffset = function(position) anchor = position end,
      getScreenPosition = function() return {100, 200} end
    }
    root = {
      assetJson = function(path)
        if path == "/interface.config:statusIconPos" then return {5, 20} end
        if path == "/interface.config:statusIconShift" then return {8, -2} end
        if path == "/interface.config:statusIconDarkenImage" then return "/dark.png" end
        error("Unexpected asset: " .. path)
      end,
      effectConfig = function(name) return definitions[name] end,
      imageSize = function(path) return dimensions[path] end
    }
    status = {activeUniqueStatusEffectSummary = function() return effects end}
    init()
    render()
    local initial = {bounds, anchor, frame,
      createTooltip({110, 203}), createTooltip({117, 203}) == nil}
    effects = {}
    update(0)
    render()
    local empty = {bounds, createTooltip({110, 203}) == nil}
    effects = {{"timed", 0}}
    update(0)
    render()
    local zero = frame[1][1]
    effects = {{"timed"}}
    update(0)
    render()
    local absent = {frame[1][1], createTooltip({108, 206})}
    -- This is the exact double representation of native float(0.7).
    -- float32 multiplication rounds to 7; double multiplication truncates to 6.
    effects = {{"wide", 0.699999988079071}}
    update(0)
    render()
    return {initial, empty, zero, absent[1], absent[2], frame[1][1]}
  )LUA");
        ASSERT_TRUE(result) << result.error().what();
        auto expected = Json::parse_json(R"JSON([
    [[16,12],[5,-10],[
      ["/wide.png?blendmult=/dark.png;0;-10",[0,2]],
      ["/timed.png?blendmult=/dark.png;0;-2",[8,0]]
    ],"Timed",true],
    [[0,0],true],
    "/timed.png?blendmult=/dark.png;0;0",
    "/timed.png",
    "Timed",
    "/wide.png?blendmult=/dark.png;0;-7"
  ])JSON");
        ASSERT_TRUE(expected) << expected.error().what();
        EXPECT_EQ(*result, *expected);
    });

const GameTestRegistration BREATH_PRESENTATION(
    "LuaBreathPresentation", "FloatBlockEdgesPhysicalGeometryAndWarningClock",
    [](GameTest& fixture) {
        auto root = LuaRoot::create(fixture.root());
        ASSERT_TRUE(root) << root.error().what();
        auto script = (*root)->create_context("/interface/asterbound/breath/breath.lua");
        ASSERT_TRUE(script) << script.error().what();

        // Compare the production numeric policy against the former float renderer at
        // both sides of every half-block boundary, including float-rounding ties.
        for (float maximum : {1.0f, 100.0f, 137.3f}) {
            for (int block = 0; block < 10; ++block) {
                float edge = maximum * ((block + 0.5f) / 10.0f);
                for (float value :
                     {std::nextafter(edge, 0.0f), edge, std::nextafter(edge, maximum)}) {
                    auto blocks =
                        script->invoke_path<int>("breathPresentation.blocks", value, maximum);
                    ASSERT_TRUE(blocks) << blocks.error().what();
                    EXPECT_EQ(*blocks, static_cast<int>(std::round((10 * value) / maximum)))
                        << "value=" << value << ", maximum=" << maximum;
                }
            }
            auto full = script->invoke_path<int>("breathPresentation.blocks", maximum, maximum);
            ASSERT_TRUE(full) << full.error().what();
            EXPECT_EQ(*full, 10);
        }

        Vec2I position{3, 20};
        Vec2I barPosition{-17, -2};
        for (auto size : {Vec2U{801, 601}, Vec2U{800, 600}}) {
            for (float scale : {1.0f, 1.25f, 1.3f, 1.75f, 2.5f}) {
                auto layout =
                    script->invoke_path<Json>("breathPresentation.layout",
                                              JsonArray{size[0], size[1]}, scale,
                                              JsonArray{position[0], position[1]},
                                              JsonArray{barPosition[0], barPosition[1]}, 3);
                ASSERT_TRUE(layout) << layout.error().what();
                Vec2F center{size[0] * 0.5f + position[0] * scale, size[1] - position[1] * scale};
                Vec2F bar = center + Vec2F(barPosition * scale);
                Vec2I iconSize = Vec2I{3, 5} * scale;
                EXPECT_EQ(*layout, (JsonObject{{"center", JsonArray{center[0], center[1]}},
                                               {"bar", JsonArray{bar[0], bar[1]}},
                                               {"step", iconSize[0]}}));
            }
        }

        for (auto milliseconds : {0, 250, 251, 499, 500, 750, 751}) {
            auto warning = script->invoke_path<bool>("breathPresentation.warning", milliseconds);
            ASSERT_TRUE(warning) << warning.error().what();
            EXPECT_EQ(*warning, milliseconds % 500 > 250);
        }
    });

const GameTestRegistration BOOKMARK_EDITOR(
    "LuaBookmarkEditor", "NativeTextEditingIdentityPersistenceAndSessionGuards",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/bookmarks/bookmarkeditor.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        auto textboxLayout =
            (*assets)->json("/interface/windowconfig/editbookmark.config:paneLayout.name");
        ASSERT_TRUE(textboxLayout) << textboxLayout.error().what();
        // Keep the real configured TextBox and production script/domain model. The
        // display-only image/label widgets need a renderer and are covered by GUI smoke.
        paneConfig->set("gui", JsonObject{{"name", *textboxLayout}});
        auto factory = fixture.root().content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), factory ? "load player factory" : factory.error().what()))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), player ? "create player" : player.error().what()))
            return;
        auto model = (*player)->universe_map();
        model->set_server_uuid(Uuid::nil());
        auto playerCallbacks = lua_bindings::make_player_callbacks(fixture.root(), **player);
        if (!fixture.check(bool(playerCallbacks), playerCallbacks
                                                      ? "create production player callbacks"
                                                      : playerCallbacks.error().what()))
            return;
        Json session = JsonObject{{"hasPlayer", true},
                                  {"inWorld", true},
                                  {"playerGeneration", 1},
                                  {"worldGeneration", 1}};
        bool sourceExists = true;
        LuaCallbacks interface;
        ASSERT_TRUE(interface.register_callback("session", [&]() { return session; }));
        LuaCallbacks world;
        ASSERT_TRUE(
            world.register_callback("entityExists", [&](EntityId) { return sourceExists; }));
        ASSERT_TRUE(world.register_callback("entityUniqueId",
                                            [](EntityId) { return String("local-source"); }));
        PaneManager panes(**context);
        std::shared_ptr<BaseScriptPane> editor;
        auto open = [&](Json bookmark) -> std::expected<void, StarException> {
            if (editor) {
                if (auto dismissed = panes.dismiss_pane(editor); !dismissed)
                    return std::unexpected(std::move(dismissed.error()));
            }
            auto created = BaseScriptPane::create(**context, *paneConfig);
            if (!created)
                return std::unexpected(std::move(created.error()));
            editor = std::move(*created);
            editor->set_anchor(PaneAnchor::BottomLeft);
            if (auto added = editor->set_lua_root(*luaRoot); !added)
                return std::unexpected(std::move(added.error()));
            auto textbox = editor->fetch_child<TextBoxWidget>("name");
            if (!textbox)
                return std::unexpected(std::move(textbox.error()));
            // No glyph measurement is available in this renderer-free input fixture.
            (*textbox)->set_max_width(-1);
            if (auto added = editor->add_callbacks("player", *playerCallbacks); !added)
                return std::unexpected(std::move(added.error()));
            if (auto added = editor->add_callbacks("interface", interface); !added)
                return std::unexpected(std::move(added.error()));
            if (auto added = editor->add_callbacks("world", world); !added)
                return std::unexpected(std::move(added.error()));
            if (auto displayed = panes.display_pane(PaneLayer::ModalWindow, editor, {}); !displayed)
                return std::unexpected(std::move(displayed.error()));
            auto edited =
                editor->call("editBookmark", {JsonObject{{"bookmark", std::move(bookmark)},
                                                         {"sourceEntityId", 42},
                                                         {"sourceUniqueId", "local-source"}}});
            if (!edited)
                return std::unexpected(std::move(edited.error()));
            return {};
        };
        auto makeBookmark = [](String target, String name) {
            return Json(JsonObject{{"target", JsonArray{"InstanceWorld:bookmarktest:-:-", target}},
                                   {"targetName", "Remote Planet"},
                                   {"bookmarkName", name},
                                   {"icon", "default"}});
        };
        auto first = makeBookmark("first", "Duplicate");
        auto second = makeBookmark("second", "Duplicate");
        ASSERT_TRUE(open(first));
        auto textbox = editor->fetch_child<TextBoxWidget>("name");
        ASSERT_TRUE(textbox) << textbox.error().what();
        EXPECT_TRUE((*textbox)->has_focus().value_or(false));
        ASSERT_TRUE((*textbox)->set_selection(0, 9));
        send_editor_event(**textbox, TextInputEvent{"Saved"});
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(editor->call("name", {}));
        EXPECT_EQ((*textbox)->get_text(), String("Saved"));
        send_editor_event(**textbox, KeyDownEvent{Key::Return, KeyMod::NoMod});
        auto saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved) << saved.error().what();
        ASSERT_EQ(saved->size(), 1u);
        EXPECT_EQ((*saved)[0].bookmarkName, String("Saved"));
        ASSERT_TRUE(open(second));
        ASSERT_TRUE(editor->call("ok", {}));
        ASSERT_TRUE(open(first));  // The stored name wins over the caller's stale name.
        textbox = editor->fetch_child<TextBoxWidget>("name");
        ASSERT_TRUE(textbox);
        EXPECT_EQ((*textbox)->get_text(), String("Saved"));
        ASSERT_TRUE((*textbox)->set_text(""));
        send_editor_event(**textbox, KeyDownEvent{Key::Return, KeyMod::NoMod});
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        ASSERT_EQ(saved->size(), 2u);
        auto firstTarget = TeleportBookmark::from_json(first);
        auto secondTarget = TeleportBookmark::from_json(second);
        ASSERT_TRUE(firstTarget);
        ASSERT_TRUE(secondTarget);
        for (auto const& bookmark : *saved) {
            EXPECT_EQ(bookmark.bookmarkName,
                      bookmark == *firstTarget ? String("Remote Planet") : String("Duplicate"));
        }
        ASSERT_TRUE(open(first));
        textbox = editor->fetch_child<TextBoxWidget>("name");
        ASSERT_TRUE(textbox);
        ASSERT_TRUE((*textbox)->set_text("Cancelled"));
        send_editor_event(**textbox, KeyDownEvent{Key::Escape, KeyMod::NoMod});
        auto stored = model->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        auto restored = PlayerUniverseMap::create(*stored);
        ASSERT_TRUE(restored) << restored.error().what();
        restored->set_server_uuid(Uuid::nil());
        auto persisted = restored->teleport_bookmarks();
        ASSERT_TRUE(persisted);
        ASSERT_EQ(persisted->size(), 2u);
        for (auto const& bookmark : *persisted)
            EXPECT_NE(bookmark.bookmarkName, String("Cancelled"));
        ASSERT_TRUE(open(first));
        session = JsonObject{{"hasPlayer", true},
                             {"inWorld", true},
                             {"playerGeneration", 2},
                             {"worldGeneration", 1}};
        ASSERT_TRUE(editor->call("remove", {}));
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->size(), 2u);
        ASSERT_TRUE(open(first));
        session = JsonObject{{"hasPlayer", true},
                             {"inWorld", true},
                             {"playerGeneration", 2},
                             {"worldGeneration", 2}};
        ASSERT_TRUE(editor->call("ok", {}));
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->size(), 2u);
        ASSERT_TRUE(open(first));
        sourceExists = false;
        ASSERT_TRUE(editor->call("ok", {}));
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        EXPECT_EQ(saved->size(), 2u);
        sourceExists = true;
        ASSERT_TRUE(open(second));
        ASSERT_TRUE(editor->call("remove", {}));
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        ASSERT_EQ(saved->size(), 1u);
        EXPECT_EQ((*saved)[0], *firstTarget);
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

// Observe only the final speaker boundary; production Lua still chooses the
// sound, updates real native text/title state, and owns its reload checkpoint.
class PopupSoundTestPane : public BaseScriptPane {
public:
    static std::expected<std::shared_ptr<PopupSoundTestPane>, StarException>
    create(GuiContext& context, Json config, StringList& sounds) {
        auto pane = std::shared_ptr<PopupSoundTestPane>(new PopupSoundTestPane(context, sounds));
        if (auto initialized = pane->init(std::move(config)); !initialized)
            return std::unexpected(std::move(initialized.error()));
        return pane;
    }

    std::expected<LuaCallbacks, StarException> make_pane_callbacks() override {
        auto callbacks = BaseScriptPane::make_pane_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        callbacks->remove_callback("playSound");
        if (auto added = callbacks->register_callback("playSound",
                                                      [this](String const& sound) {
                                                          sounds_.push_back(sound);
                                                      });
            !added)
            return std::unexpected(std::move(added.error()));
        return callbacks;
    }
private:
    PopupSoundTestPane(GuiContext& context, StringList& sounds)
        : BaseScriptPane(context),
          sounds_(sounds) {}
    StringList& sounds_;
};

const GameTestRegistration POPUP_PRESENTATION(
    "LuaPopup", "NativeTitleLatestTextSoundPrecedenceAndReloadLifecycle", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        ASSERT_TRUE((*context)->refresh_keybindings());
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/popup/popup.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        // Glyph layout/images require the GUI fixture. Use a real native TextBox as
        // the text sink here; pane.setTitle remains the actual native Pane binding.
        paneConfig->set("gui", JsonObject{});
        StringList sounds;
        auto created = PopupSoundTestPane::create(**context, *paneConfig, sounds);
        ASSERT_TRUE(created) << created.error().what();
        auto popup = std::move(*created);
        ASSERT_TRUE(popup->set_lua_root(*luaRoot));
        popup->set_anchor(PaneAnchor::BottomLeft);
        auto message = text_editor(**context, "");
        ASSERT_TRUE(message) << message.error().what();
        (*message)->set_max_width(-1);
        ASSERT_TRUE(popup->add_child("message", *message));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, popup, {}));
        ASSERT_TRUE(popup->call("showPopup",
                                {JsonObject{{"message", "^red;First café Ω^reset;\nSecond line"},
                                            {"title", "Native title"},
                                            {"subtitle", "Native subtitle"},
                                            {"sound", ""}}}));
        EXPECT_EQ(popup->title(), String("Native title"));
        EXPECT_EQ(popup->sub_title(), String("Native subtitle"));
        EXPECT_EQ((*message)->get_text(), String("^red;First café Ω^reset;\nSecond line"));
        EXPECT_TRUE(sounds.empty());

        auto back = ScriptTestPane::create(**context);
        ASSERT_TRUE(back) << back.error().what();
        (*back)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE((*back)->set_lua_root(*luaRoot));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, *back, {}));
        ASSERT_TRUE(popup->hide());
        ASSERT_TRUE(popup->call("showPopup",
                                {JsonObject{{"message", "Latest"}, {"sound", "/override.ogg"}}}));
        EXPECT_EQ((*message)->get_text(), String("Latest"));
        EXPECT_EQ(popup->title(), String(""));
        EXPECT_EQ(popup->sub_title(), String(""));
        EXPECT_TRUE(popup->visibility());
        EXPECT_EQ(panes.top_pane(), *back);  // Replacing a displayed popup does not raise it.
        EXPECT_EQ(sounds, (StringList{"/override.ogg"}));
        ASSERT_TRUE(popup->call("showPopup", {JsonObject{{"message", "Random default"}}}));
        auto defaults = (*assets)->json("/interface/windowconfig/popup.config:onShowSound");
        ASSERT_TRUE(defaults) << defaults.error().what();
        auto defaultSounds = defaults->as<JsonArray>();
        ASSERT_TRUE(defaultSounds) << defaultSounds.error().what();
        if (defaultSounds->empty()) {
            EXPECT_EQ(sounds.size(), 1u);
        } else {
            ASSERT_EQ(sounds.size(), 2u);
            auto chosen = sounds.last();
            ASSERT_TRUE(chosen) << chosen.error().what();
            EXPECT_TRUE(defaultSounds->contains(Json(chosen->get())));
        }
        auto count = sounds.size();
        ASSERT_TRUE(popup->call("showPopup", {JsonObject{{"message", "Retained latest"},
                                                         {"title", "Reload title"},
                                                         {"subtitle", "Reload subtitle"},
                                                         {"sound", ""}}}));
        popup->set_title_string("Displaced title", "Displaced subtitle");
        ASSERT_TRUE((*message)->set_text("Displaced text"));
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(popup->tick(0));
        EXPECT_EQ((*message)->get_text(), String("Retained latest"));
        EXPECT_EQ(popup->title(), String("Reload title"));
        EXPECT_EQ(popup->sub_title(), String("Reload subtitle"));
        EXPECT_EQ(sounds.size(), count);
        popup->set_title_string("Displaced again", "");
        ASSERT_TRUE((*message)->set_text("Displaced again"));
        ASSERT_TRUE((*luaRoot)->restart());
        ASSERT_TRUE(popup->tick(0));
        EXPECT_EQ((*message)->get_text(), String("Retained latest"));
        EXPECT_EQ(popup->title(), String("Reload title"));
        EXPECT_EQ(sounds.size(), count);

        auto escaped = popup->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(escaped) << escaped.error().what();
        EXPECT_TRUE(*escaped);
        EXPECT_TRUE(popup->is_dismissed());
        ASSERT_TRUE(panes.dismiss_pane(popup));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, popup, {}));
        EXPECT_EQ(panes.top_pane(), popup);  // A genuine reopen returns to the front.
        ASSERT_TRUE(popup->call("ok", {}));
        EXPECT_TRUE(popup->is_dismissed());
        ASSERT_TRUE(panes.dismiss_pane(popup));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, popup, {}));
        ASSERT_TRUE(
            popup->call("showPopup", {JsonObject{{"message", "Close button"}, {"sound", ""}}}));
        ASSERT_TRUE(popup->call("close", {}));
        EXPECT_TRUE(popup->is_dismissed());
        EXPECT_EQ(sounds.size(), count);
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration SONGBOOK_PRESENTATION(
    "LuaSongbook", "NativeListLiteralFilteringResourceBytesBandAndReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "songs")));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "songs/Nested")));
        String resource = "/songs/zzsongbook[A].Café[A].abc";
        std::string bytes = "X:1\nT:Songbook bytes\nK:C\nCDEF|\n";
        bytes.append("\0tail", 5);
        String abc{std::string_view(bytes)};
        ASSERT_TRUE(
            File::write_file(abc, File::relative_to(overlay, "songs/zzsongbook[A].Café[A].abc")));
        ASSERT_TRUE(File::write_file(String("X:2\nK:C\nC|\n"),
                                     File::relative_to(overlay, "songs/Nested/zzsongbookB.abc")));
        ASSERT_TRUE(File::write_file(String("X:3\nK:C\nD|\n"),
                                     File::relative_to(overlay, "songs/zzsongbookZ.abc")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "songbook.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/songbook/songbook.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        // Use production Lua, real asset services, ListWidget and TextBox bindings.
        // Renderer-only imagery/labels stay in the GUI smoke; row text uses TextBox.
        paneConfig->set("gui", JsonObject{});
        auto created = BaseScriptPane::create(**context, *paneConfig);
        ASSERT_TRUE(created) << created.error().what();
        auto pane = std::move(*created);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        for (auto const& name : {String("group"), String("search")}) {
            auto textbox = text_editor(**context, "");
            ASSERT_TRUE(textbox) << textbox.error().what();
            (*textbox)->set_max_width(-1);
            ASSERT_TRUE(pane->add_child(name, *textbox));
        }
        auto songs = std::make_shared<Widget>(**context);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,0], "memberSize":[200,12],
    "listTemplate":{"songName":{"type":"textbox","position":[0,0],"maxWidth":-1}}
  })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(**context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        (*list)->register_member_callback("songName",
                                          [](Widget&) -> std::expected<void, StarException> {
                                              return {};
                                          });
        ASSERT_TRUE(songs->add_child("list", *list));
        ASSERT_TRUE(pane->add_child("songs", songs));
        auto domain = Songbook::create(root, "human");
        ASSERT_TRUE(domain) << domain.error().what();
        auto callbacks = lua_bindings::make_songbook_callbacks(**domain);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(pane->add_callbacks("songbook", *callbacks));
        PaneManager panes(**context);
        auto displayed = panes.display_pane(PaneLayer::Window, pane, {});
        ASSERT_TRUE(displayed) << displayed.error().what();
        ASSERT_TRUE(pane->call("btnPlay", {}));
        EXPECT_FALSE(pane->is_dismissed());
        EXPECT_FALSE((*domain)->active());
        auto search = pane->fetch_child<TextBoxWidget>("search");
        auto group = pane->fetch_child<TextBoxWidget>("group");
        ASSERT_TRUE(search) << search.error().what();
        ASSERT_TRUE(group) << group.error().what();
        ASSERT_TRUE((*search)->set_text("zzsongbook"));
        ASSERT_TRUE(pane->call("search", {}));
        StringList visibleResources;
        for (std::size_t index = 0; index < (*list)->list_size(); ++index) {
            auto path = (*list)->item_at(index)->data().as<String>();
            ASSERT_TRUE(path) << path.error().what();
            visibleResources.push_back(std::move(*path));
        }
        ASSERT_EQ(visibleResources, (StringList{"/songs/Nested/zzsongbookB.abc", resource,
                                                "/songs/zzsongbookZ.abc"}));
        ASSERT_TRUE((*search)->set_text("CAFÉ"));
        ASSERT_TRUE(pane->call("search", {}));
        EXPECT_EQ((*list)->list_size(), 0u);  // Native case folding is not Unicode folding.
        ASSERT_TRUE((*search)->set_text("CAFé"));
        ASSERT_TRUE(pane->call("search", {}));
        EXPECT_EQ((*list)->list_size(), 1u);
        ASSERT_TRUE((*search)->set_text("[a]"));
        ASSERT_TRUE(pane->call("search", {}));
        ASSERT_EQ((*list)->list_size(), 1u);
        auto row = (*list)->item_at(0);
        EXPECT_EQ(row->data(), Json(resource));
        auto label = row->fetch_child<TextBoxWidget>("songName");
        ASSERT_TRUE(label) << label.error().what();
        EXPECT_EQ((*label)->get_text(),
                  String("^#bbb;zzsongbook^#7f7;[A]^#bbb;.Café^#7f7;[A]^#bbb;"));
        ASSERT_TRUE((*list)->set_selected(0));
        ASSERT_TRUE((*group)->set_text("Band Ω"));
        ASSERT_TRUE(pane->call("btnPlay", {}));
        EXPECT_TRUE(pane->is_dismissed());
        EXPECT_TRUE((*domain)->active());
        EXPECT_EQ((*domain)->song(), (Json(JsonObject{{"resource", resource}, {"abc", abc}})));
        EXPECT_EQ((*domain)->time_source(), std::optional<String>("Band Ω"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        EXPECT_EQ((*search)->get_text(), String("[a]"));
        EXPECT_EQ((*group)->get_text(), String("Band Ω"));
        EXPECT_EQ((*list)->selected_widget(), row);
        auto closed = pane->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(closed) << closed.error().what();
        EXPECT_TRUE(*closed);
        EXPECT_TRUE(pane->is_dismissed());
        EXPECT_TRUE((*domain)->active());
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        ASSERT_TRUE((*search)->set_text("zzsongbook"));
        ASSERT_TRUE(pane->call("search", {}));
        ASSERT_TRUE((*list)->set_selected(0));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->call("update", {}));
        EXPECT_FALSE((*list)->selected_widget());
        EXPECT_EQ((*group)->get_text(), String("Band Ω"));
        ASSERT_TRUE(File::write_file(String("X:5\nK:C\nF|\n"),
                                     File::relative_to(overlay, "songs/zzsongbookNew.abc")));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->call("update", {}));
        visibleResources.clear();
        for (std::size_t index = 0; index < (*list)->list_size(); ++index) {
            auto path = (*list)->item_at(index)->data().as<String>();
            ASSERT_TRUE(path) << path.error().what();
            visibleResources.push_back(std::move(*path));
        }
        EXPECT_EQ(visibleResources,
                  (StringList{"/songs/Nested/zzsongbookB.abc", resource, "/songs/zzsongbookNew.abc",
                              "/songs/zzsongbookZ.abc"}));
        EXPECT_FALSE((*list)->selected_widget());
        EXPECT_EQ((*domain)->song(), (Json(JsonObject{{"resource", resource}, {"abc", abc}})));
        EXPECT_EQ((*domain)->time_source(), std::optional<String>("Band Ω"));
        ASSERT_TRUE((*list)->set_selected(0));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(File::write_file(String("X:6\nK:C\nG|\n"),
                                     File::relative_to(overlay, "songs/zzsongbookClosed.abc")));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        visibleResources.clear();
        for (std::size_t index = 0; index < (*list)->list_size(); ++index) {
            auto path = (*list)->item_at(index)->data().as<String>();
            ASSERT_TRUE(path);
            visibleResources.push_back(std::move(*path));
        }
        EXPECT_EQ(visibleResources,
                  (StringList{"/songs/Nested/zzsongbookB.abc", resource,
                              "/songs/zzsongbookClosed.abc", "/songs/zzsongbookNew.abc",
                              "/songs/zzsongbookZ.abc"}));
        EXPECT_FALSE((*list)->selected_widget());
        EXPECT_EQ((*search)->get_text(), String("zzsongbook"));
        EXPECT_EQ((*group)->get_text(), String("Band Ω"));
        EXPECT_EQ((*domain)->song(), (Json(JsonObject{{"resource", resource}, {"abc", abc}})));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration UI_RETAINED_WINDOW(
    "LuaUiManager", "RetainedDismissalReopensNativeStateButPlayerExpiryAndShutdownDestroy",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        auto rootCallbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(rootCallbacks) << rootCallbacks.error().what();
        ASSERT_TRUE(script->set_callbacks("root", *rootCallbacks));
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> instance;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const&) {
            return instance && instance->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!instance)
                                                return std::unexpected(
                                                    GuiException("Missing retained pane"));
                                            return panes.display_pane(PaneLayer::Window, instance,
                                                                      {});
                                        }));
        ASSERT_TRUE(
            callbacks.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (!instance)
                                                return {};
                                            if (panes.is_displayed(instance)) {
                                                if (auto dismissed = panes.dismiss_pane(instance);
                                                    !dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            instance.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        instance = std::move(*created);
        instance->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(instance->set_lua_root(*luaRoot));
        auto textbox = text_editor(**context, "Retained band Ω");
        ASSERT_TRUE(textbox) << textbox.error().what();
        ASSERT_TRUE(instance->add_child("band", *textbox));
        std::weak_ptr<Pane> released = instance;
        auto opened = script->eval<bool>(R"LUA(
    local definition = root.assetJson("/interface.config:panes.songbook")
    checkpoint = {}
    definitions = {songbook = definition}
    session = {hasPlayer = true, inWorld = true, playerGeneration = 1, worldGeneration = 1}
    manager = UiManager.new(checkpoint, definitions, session)
    return manager:open("songbook")
  )LUA");
        ASSERT_TRUE(opened) << opened.error().what();
        EXPECT_TRUE(*opened);
        ASSERT_TRUE(panes.dismiss_pane(instance));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update()"));
        EXPECT_FALSE(released.expired());
        EXPECT_FALSE(panes.top_pane());
        auto reopened = script->eval<bool>(R"LUA(
    manager = UiManager.new(checkpoint, definitions,
      {hasPlayer = true, inWorld = true, playerGeneration = 1, worldGeneration = 2})
    manager:restore()
    assert(not checkpoint.open.songbook)
    return manager:open("songbook")
  )LUA");
        ASSERT_TRUE(reopened) << reopened.error().what();
        EXPECT_TRUE(*reopened);
        EXPECT_EQ((*textbox)->get_text(), String("Retained band Ω"));
        EXPECT_EQ(panes.top_pane(), instance);
        ASSERT_TRUE(panes.dismiss_pane(instance));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update()"));
        auto expired = script->eval<bool>(R"LUA(
    manager:enqueue("$ui", "open", {id = "songbook"})
    manager:suspend({hasPlayer = true, inWorld = true, playerGeneration = 2, worldGeneration = 2})
    return checkpoint.open.songbook == nil and #checkpoint.queue == 0
  )LUA");
        ASSERT_TRUE(expired) << expired.error().what();
        EXPECT_TRUE(*expired);
        EXPECT_TRUE(released.expired());
        for (auto const& operation :
             {String("manager:close('songbook')"), String("manager:shutdown()"),
              String("manager:register('songbook', definitions.songbook)")}) {
            auto replacement = ScriptTestPane::create(**context);
            ASSERT_TRUE(replacement) << replacement.error().what();
            instance = std::move(*replacement);
            ASSERT_TRUE(instance->set_lua_root(*luaRoot));
            released = instance;
            // This is an allocated but normally dismissed retained instance.
            ASSERT_TRUE(script->eval<LuaValue>("checkpoint.open.songbook = false"));
            ASSERT_TRUE(script->eval<LuaValue>(operation));
            EXPECT_TRUE(released.expired());
        }
    });

const GameTestRegistration SONGBOOK_CALLBACK_SCOPE(
    "LuaSongbook", "EscapedNativeDomainAndLiveCallbacksRetireWithoutRevivingOnRebind",
    [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto first = Songbook::create(fixture.root(), "human");
        auto second = Songbook::create(fixture.root(), "human");
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(second) << second.error().what();
        auto firstCallbacks = lua_bindings::make_songbook_callbacks(**first);
        auto secondCallbacks = lua_bindings::make_songbook_callbacks(**second);
        ASSERT_TRUE(firstCallbacks) << firstCallbacks.error().what();
        ASSERT_TRUE(secondCallbacks) << secondCallbacks.error().what();
        (*luaRoot)->add_callbacks("inheritedSongbook", *firstCallbacks);
        Json song = JsonObject{{"resource", "/songs/scope.abc"}, {"abc", "X:1\nK:C\nC|\n"}};
        LuaBaseComponent component(fixture.root());
        ASSERT_TRUE(component.set_lua_root(*luaRoot));
        ASSERT_TRUE(component.add_callbacks("songbook", *firstCallbacks));
        ASSERT_TRUE(component.init());
        auto oldPlay = component.context()->get_path<LuaFunction>("songbook.play");
        auto inheritedPlay = component.context()->get_path<LuaFunction>("inheritedSongbook.play");
        ASSERT_TRUE(oldPlay) << oldPlay.error().what();
        ASSERT_TRUE(inheritedPlay) << inheritedPlay.error().what();
        ASSERT_TRUE(component.add_callbacks("liveSongbook", *firstCallbacks));
        auto livePlay = component.context()->get_path<LuaFunction>("liveSongbook.play");
        ASSERT_TRUE(livePlay) << livePlay.error().what();
        ASSERT_TRUE(component.eval<LuaValue>(R"LUA(
    function uninit()
      songbook.play({resource = "/songs/uninit.abc", abc = "X:2\nK:C\nD|\n"}, "uninit band")
    end
  )LUA"));
        ASSERT_TRUE(component.uninit());
        EXPECT_EQ((*first)->time_source(), std::optional<String>("uninit band"));
        EXPECT_TRUE((*first)->active());  // Shutdown hooks run before scope retirement.
        EXPECT_FALSE(oldPlay->invoke<LuaValue>(song, "retired"));
        EXPECT_FALSE(livePlay->invoke<LuaValue>(song, "retired live"));
        EXPECT_EQ((*first)->time_source(), std::optional<String>("uninit band"));
        EXPECT_FALSE(inheritedPlay->invoke<LuaValue>(song, "inherited"));
        EXPECT_EQ((*first)->time_source(), std::optional<String>("uninit band"));
        ASSERT_TRUE(component.remove_callbacks("songbook"));
        ASSERT_TRUE(component.remove_callbacks("liveSongbook"));
        ASSERT_TRUE(component.add_callbacks("songbook", *secondCallbacks));
        ASSERT_TRUE(component.init());
        auto newPlay = component.context()->get_path<LuaFunction>("songbook.play");
        ASSERT_TRUE(newPlay) << newPlay.error().what();
        ASSERT_TRUE(newPlay->invoke<LuaValue>(song, "current"));
        EXPECT_EQ((*second)->song(), song);
        EXPECT_EQ((*second)->time_source(), std::optional<String>("current"));
        EXPECT_FALSE(oldPlay->invoke<LuaValue>(song, "revived"));
        EXPECT_EQ((*first)->time_source(), std::optional<String>("uninit band"));
        ASSERT_TRUE(component.eval<LuaValue>("function failScope() error('scope regression') end"));
        testing::TestPartResultArray errors;
        {
            testing::ScopedFakeTestPartResultReporter
                capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
            auto failed = component.invoke<LuaValue>("failScope");
            ASSERT_FALSE(failed);
            EXPECT_TRUE(failed.error().is<LuaException>());
        }
        EXPECT_EQ(errors.size(), 1);
        EXPECT_FALSE(newPlay->invoke<LuaValue>(song, "error revived"));
        EXPECT_EQ((*second)->time_source(), std::optional<String>("current"));
        ASSERT_TRUE(component.init());
        auto reinitializedPlay = component.context()->get_path<LuaFunction>("songbook.play");
        ASSERT_TRUE(reinitializedPlay) << reinitializedPlay.error().what();
        ASSERT_TRUE(component.init());  // Explicit reinit also retires escaped values.
        EXPECT_FALSE(reinitializedPlay->invoke<LuaValue>(song, "reinit revived"));
        ASSERT_TRUE(component.uninit());
        std::optional<LuaFunction> destroyedPlay;
        {
            LuaBaseComponent temporary(fixture.root());
            ASSERT_TRUE(temporary.set_lua_root(*luaRoot));
            ASSERT_TRUE(temporary.add_callbacks("songbook", *secondCallbacks));
            ASSERT_TRUE(temporary.init());
            auto escaped = temporary.context()->get_path<LuaFunction>("songbook.play");
            ASSERT_TRUE(escaped) << escaped.error().what();
            destroyedPlay = std::move(*escaped);
        }
        EXPECT_FALSE(destroyedPlay->invoke<LuaValue>(song, "destroyed revived"));
        EXPECT_EQ((*second)->time_source(), std::optional<String>("current"));
        LuaUpdateScript updating(fixture.root());
        ASSERT_TRUE(updating.set_lua_root(*luaRoot));
        ASSERT_TRUE(updating.init());
        auto oldScript = updating.context()->get_path<LuaFunction>("script.setUpdateDelta");
        ASSERT_TRUE(oldScript) << oldScript.error().what();
        ASSERT_TRUE(updating.uninit());
        EXPECT_FALSE(oldScript->invoke<LuaValue>(99));
        ASSERT_TRUE(updating.init());
        auto currentScript = updating.context()->get_path<LuaFunction>("script.setUpdateDelta");
        ASSERT_TRUE(currentScript) << currentScript.error().what();
        ASSERT_TRUE(currentScript->invoke<LuaValue>(7));
        EXPECT_EQ(updating.update_delta(), 7u);
        EXPECT_FALSE(oldScript->invoke<LuaValue>(99));
        EXPECT_EQ(updating.update_delta(), 7u);
        ASSERT_TRUE(updating.uninit());
    });

const GameTestRegistration SCRIPT_RELOAD_DURING_EDITOR_CALLBACK(
    "ScriptPane", "ReloadDuringNativeTextChangeDefersRetirementUntilOuterScriptReturns",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto created = ScriptTestPane::create(**context);
        ASSERT_TRUE(created) << created.error().what();
        auto pane = std::move(*created);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        std::optional<LuaFunction> escapedGetText;
        LuaCallbacks host;
        ASSERT_TRUE(host.register_callback("reload", [&]() { return fixture.root().reload(); }));
        ASSERT_TRUE(host.register_callback("retain", [&](LuaFunction function) {
            escapedGetText = std::move(function);
        }));
        ASSERT_TRUE(pane->add_callbacks("host", std::move(host)));
        auto editor =
            TextBoxWidget::create(**context, "before", "",
                                  [&pane](Widget&) -> std::expected<void, StarException> {
                                      // The same synchronous native callback boundary used by GuiReader's
                                      // scriptWidgetCallbacks: setText reenters the active pane's Lua component.
                                      auto changed = pane->call("inputChanged", {});
                                      if (!changed)
                                          return std::unexpected(std::move(changed.error()));
                                      return {};
                                  });
        ASSERT_TRUE(editor) << editor.error().what();
        (*editor)->set_max_width(-1);
        ASSERT_TRUE(pane->add_child("input", *editor));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        ASSERT_TRUE(pane->evaluate(R"LUA(
    storage.changes = 0
    function inputChanged()
      storage.changes = storage.changes + 1
      storage.nestedRead = widget.getText("input")
    end
    function submit()
      host.retain(widget.getText)
      host.reload()
      widget.setText("input", "after reload")
      storage.completed = widget.getText("input")
      return storage.completed
    end
  )LUA"));
        // Chat command submission reloads assets, then clears its real editor, whose
        // callback reenters Lua. The outer frame must finish using its valid lease.
        auto submitted = pane->call("submit", {});
        ASSERT_TRUE(submitted) << submitted.error().what();
        ASSERT_TRUE(*submitted);
        EXPECT_EQ(**submitted, Json("after reload"));
        ASSERT_TRUE(escapedGetText);
        EXPECT_EQ(escapedGetText->invoke<String>("input"), String("after reload"));
        // The next top-level entry consumes the pending reload. Checkpoint extraction
        // must see the completed outer operation, not an intermediate callback state.
        auto restored =
            pane->evaluate("return {storage.changes, storage.nestedRead, storage.completed}");
        ASSERT_TRUE(restored) << restored.error().what();
        ASSERT_TRUE(*restored);
        EXPECT_EQ(**restored, (Json(JsonArray{1, "after reload", "after reload"})));
        EXPECT_FALSE(escapedGetText->invoke<String>("input"));
        EXPECT_EQ((*editor)->get_text(), String("after reload"));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration UI_GLOBAL_ACTIONS(
    "LuaUiManager", "LazyGlobalToggleRespectsNativeModalFocusRepeatAndReload",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> instance;
        bool modalMenu = false;
        unsigned created = 0;
        LuaCallbacks callbacks;
        ASSERT_TRUE(
            callbacks.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(callbacks.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(callbacks.register_callback("paneInputTargets", [&] {
            if (!instance || panes.top_pane() != instance)
                return JsonArray{};
            return modalMenu ? JsonArray{"EscapeDialog"} : JsonArray{"probe"};
        }));
        ASSERT_TRUE(
            callbacks.register_callback("createPane",
                                        [&](String const&, Json const&,
                                            String const&) -> std::expected<void, StarException> {
                                            auto result = ScriptTestPane::create(**context);
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            instance = std::move(*result);
                                            instance->set_anchor(PaneAnchor::BottomLeft);
                                            ++created;
                                            return instance->set_lua_root(*luaRoot);
                                        }));
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const&) {
            return instance && instance->is_displayed();
        }));
        ASSERT_TRUE(
            callbacks.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!instance)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = instance->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            callbacks
                .register_callback("displayRegisteredPane",
                                   [&](String const&) -> std::expected<void, StarException> {
                                       if (panes.is_displayed(instance))
                                           return instance->show();
                                       auto displayed =
                                           panes.display_pane(modalMenu ? PaneLayer::ModalWindow
                                                                        : PaneLayer::Window,
                                                              instance, {});
                                       if (!displayed)
                                           return std::unexpected(std::move(displayed.error()));
                                       if (modalMenu) {
                                           // Exercise the production action handler without initializing renderer-backed labels.
                                           auto loaded = instance->evaluate(
                                               "require "
                                               "'/interface/asterbound/escapemenu/escapemenu.lua'");
                                           if (!loaded)
                                               return std::unexpected(std::move(loaded.error()));
                                       }
                                       return {};
                                   }));
        ASSERT_TRUE(
            callbacks.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (instance && panes.is_displayed(instance)) {
                                                if (auto dismissed = panes.dismiss_pane(instance);
                                                    !dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            instance.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(callbacks.register_callback("callPane", [&](String const&, String const& method,
                                                                JsonArray const& arguments) {
            return instance->call(method, arguments);
        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        ASSERT_TRUE(script->eval<LuaValue>(R"LUA(
    state = {}
    definitions = {probe = {config = {}, scope = "player", retain = true, globalActions = {Probe = "toggle"}}}
    session = {hasPlayer = true, playerGeneration = 1, worldGeneration = 1}
    engineAction = "Probe"
    manager = UiManager.new(state, definitions, session)
    function press(captured)
      return manager:input({type = "keyDown", key = 7, keyboardCaptured = captured, actions = {engineAction}})
    end
    function release()
      return manager:input({type = "keyUp", key = 7, actions = {}})
    end
  )LUA"));
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto blocked = script->eval<bool>("return press(false)");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_FALSE(*blocked);
        EXPECT_EQ(created, 0u);
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        auto focused = InputOrderPane::create(**context, false);
        ASSERT_TRUE(focused) << focused.error().what();
        auto editor = text_editor(**context, "");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE((*focused)->add_child("editor", *editor));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, *focused, {}));
        ASSERT_TRUE((*editor)->focus());
        auto captured = panes.keyboard_captured_pane();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, *focused);
        blocked = script->eval<bool>("return press(true)");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_FALSE(*blocked);
        EXPECT_EQ(created, 0u);
        ASSERT_TRUE((*editor)->blur());
        auto opened = script->eval<bool>("return press(false)");
        ASSERT_TRUE(opened) << opened.error().what();
        EXPECT_TRUE(*opened);
        EXPECT_EQ(created, 1u);
        EXPECT_EQ(panes.top_pane(), instance);
        // Reconstruct the production manager checkpoint while a key remains held.
        auto repeated = script->eval<bool>("manager = UiManager.new(state, definitions, session); "
                                           "manager:restore(); return press(false)");
        ASSERT_TRUE(repeated) << repeated.error().what();
        EXPECT_TRUE(*repeated);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_TRUE(instance->is_dismissed());
        ASSERT_TRUE(panes.update(0));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update(); release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_EQ(created, 1u);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<LuaValue>(
            "release(); manager:suspend({hasPlayer=true, playerGeneration=2})"));
        EXPECT_FALSE(instance);
        EXPECT_EQ(panes.top_pane(), *focused);
        ASSERT_TRUE(panes.dismiss_all_panes());

        // A remapped opener need not also be GuiClose. Its local action must close
        // its own modal while unrelated modal barriers still block global opening.
        modalMenu = true;
        auto rootCallbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(script->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(script->eval<LuaValue>(R"LUA(
    state = {}
    definitions = {EscapeDialog = root.assetJson("/interface.config:panes.EscapeDialog")}
    engineAction = "InterfaceEscapeMenu"
    manager = UiManager.new(state, definitions, session)
  )LUA"));
        auto menuOpened = script->eval<bool>("return press(false)");
        ASSERT_TRUE(menuOpened);
        EXPECT_TRUE(*menuOpened);
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_FALSE(instance->is_dismissed());
        ASSERT_TRUE(script->eval<bool>("return release()"));
        auto menuClosed = script->eval<bool>("return press(false)");
        ASSERT_TRUE(menuClosed);
        EXPECT_TRUE(*menuClosed);
        EXPECT_TRUE(instance->is_dismissed());
        ASSERT_TRUE(panes.update(0));
        ASSERT_TRUE(script->eval<LuaValue>("manager:update(); release()"));
        ASSERT_TRUE(script->eval<bool>("return press(false)"));
        EXPECT_FALSE(instance->is_dismissed());
        EXPECT_EQ(created, 2u);
        ASSERT_TRUE(script->eval<LuaValue>("release(); manager:shutdown()"));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration UI_PAUSE_POLICY(
    "LuaUiManager", "OnlyDisplayedPauseMenusPauseRegardlessOfOtherModals", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto script = (*luaRoot)->create_context("/interface/asterbound/ui/controller.lua");
        ASSERT_TRUE(script) << script.error().what();
        PaneManager panes(**context);
        std::shared_ptr<Pane> escape, options;
        LuaCallbacks callbacks;
        ASSERT_TRUE(callbacks.register_callback("paneDisplayed", [&](String const& id) {
            auto pane = id == "EscapeDialog" ? escape : id == "Options" ? options : nullptr;
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(script->set_callbacks("interface", callbacks));
        auto checkPause = [&](bool expected) {
            auto paused = script->eval<bool>("return pauseRequested()");
            ASSERT_TRUE(paused) << paused.error().what();
            EXPECT_EQ(*paused, expected);
        };
        checkPause(false);

        auto createPane = [&]() -> std::expected<std::shared_ptr<Pane>, StarException> {
            auto pane = Pane::create(**context);
            if (!pane)
                return std::unexpected(std::move(pane.error()));
            (*pane)->set_anchor(PaneAnchor::BottomLeft);
            return *pane;
        };
        auto escapePane = createPane();
        auto optionsPane = createPane();
        auto otherModal = createPane();
        ASSERT_TRUE(escapePane);
        ASSERT_TRUE(optionsPane);
        ASSERT_TRUE(otherModal);
        escape = *escapePane;
        options = *optionsPane;
        checkPause(false);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *otherModal, {}));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, escape, {}));
        checkPause(true);
        ASSERT_TRUE(escape->hide());
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(escape));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, options, {}));
        checkPause(true);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, escape, {}));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(options));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(escape));
        checkPause(false);

        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, options, {}));
        checkPause(true);
        ASSERT_TRUE(panes.dismiss_pane(options));
        checkPause(false);
        ASSERT_TRUE(panes.dismiss_pane(*otherModal));
    });

const GameTestRegistration CODEX_PRESENTATION(
    "LuaCodex", "DomainIdentityReadReorderPageBoundsModalDeferralAndReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
        String firstPath = File::relative_to(overlay, "interface/zzcodex-one.codex");
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-one","title":"Duplicate","species":"apex","icon":"codex/iconBook.png",
    "contentPages":["First α","Second β"]
  })JSON"),
                                     firstPath));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-two","title":"Duplicate","species":"apex","contentPages":["Other book"]
  })JSON"),
                                     File::relative_to(overlay, "interface/zzcodex-two.codex")));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-empty","title":"Empty","contentPages":[]
  })JSON"),
                                     File::relative_to(overlay, "interface/zzcodex-empty.codex")));
        // Count calls through the production player bindings, without replacing
        // either the returned books or the pane's native list and its callbacks.
        ASSERT_TRUE(File::write_file(String(R"LUA(
      local initialize = init
      local lists, legacy, details = 0, 0, {}
      function init()
        local summaries, list, detail = player.getCodexSummaries, player.getCodexList, player.getCodex
        player.getCodexSummaries = function() lists = lists + 1; return summaries() end
        player.getCodexList = function() legacy = legacy + 1; return list() end
        player.getCodex = function(id) details[#details + 1] = id; return detail(id) end
        initialize()
      end
      function codexQueries() return {lists, legacy, details} end
    )LUA"),
                                     File::relative_to(overlay, "observe-codex.lua")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "codex.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller) << controller.error().what();
        ASSERT_TRUE(controller->set_callbacks("player", *playerCallbacks));
        auto emptyLists = controller->eval<Json>(R"LUA(
      local legacy, summaries = player.getCodexList(), player.getCodexSummaries()
      assert(#legacy == 0 and #summaries == 0)
      assert(getmetatable(legacy).__typehint == getmetatable(jarray()).__typehint)
      assert(getmetatable(summaries) == nil)
      return {legacy, summaries}
    )LUA");
        ASSERT_TRUE(emptyLists) << emptyLists.error().what();
        EXPECT_EQ(*emptyLists, (Json(JsonArray{JsonArray{}, JsonObject{}})));
        auto domain = (*player)->codexes();
        auto first = domain->learn("zzcodex-one");
        auto second = domain->learn("zzcodex-two");
        auto empty = domain->learn("zzcodex-empty", true);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(empty) << empty.error().what();
        ASSERT_EQ(*first, CodexLearnResult::Learned);
        ASSERT_EQ(*second, CodexLearnResult::Learned);
        ASSERT_EQ(*empty, CodexLearnResult::Learned);
        auto firstBook = domain->find("zzcodex-one");
        ASSERT_TRUE(firstBook);
        EXPECT_EQ(firstBook->icon(), String("/interface/codex/iconBook.png"));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/codex/codex.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", JsonObject{});
        paneConfig->set("scripts",
                        JsonArray{"/interface/asterbound/codex/codex.lua", "/observe-codex.lua"});
        auto createdPane = BaseScriptPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        // Actual native controls and domain callbacks; only renderer-dependent label
        // drawing is replaced by the same widget.setText-capable native TextBox.
        for (auto const& name : {String("pageText"), String("titleLabel"), String("pageLabel"),
                                 String("pageNum"), String("selectLabel")}) {
            auto text = text_editor(**context, "");
            ASSERT_TRUE(text) << text.error().what();
            (*text)->set_max_width(-1);
            ASSERT_TRUE(pane->add_child(name, *text));
        }
        for (auto const& name : {String("prevButton"), String("nextButton")}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button) << button.error().what();
            ASSERT_TRUE(pane->add_child(name, *button));
        }
        auto group = std::make_shared<ButtonGroupWidget>(**context);
        for (auto const& entry : {std::pair{-1, String("apex")}, std::pair{5, String("other")}}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button) << button.error().what();
            (*button)->set_data(JsonObject{{"species", entry.second}});
            ASSERT_TRUE((*button)->set_button_group(group, entry.first));
            ASSERT_TRUE(group->add_child(entry.second, *button));
        }
        ASSERT_TRUE(group->select(-1));
        ASSERT_TRUE(pane->add_child("speciesTabs", group));
        group->set_callback([&](Widget&) -> std::expected<void, StarException> {
            auto result = pane->call("updateSpecies", {});
            if (!result)
                return std::unexpected(std::move(result.error()));
            return {};
        });
        auto scroll = std::make_shared<Widget>(**context);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,0],"memberSize":[160,12],
    "listTemplate":{
      "bookName":{"type":"textbox","position":[0,0],"maxWidth":-1},
      "bookIcon":{"type":"image","position":[0,0],"file":""}
    }
  })JSON");
        ASSERT_TRUE(schema) << schema.error().what();
        auto list = ListWidget::create(**context, *schema);
        ASSERT_TRUE(list) << list.error().what();
        (*list)->register_member_callback("bookName",
                                          [](Widget&) -> std::expected<void, StarException> {
                                              return {};
                                          });
        (*list)->set_callback([&](Widget&) -> std::expected<void, StarException> {
            auto result = pane->call("selectCodex", {});
            if (!result)
                return std::unexpected(std::move(result.error()));
            return {};
        });
        ASSERT_TRUE(scroll->add_child("bookList", *list));
        ASSERT_TRUE(pane->add_child("scrollArea", scroll));
        PaneManager panes(**context);
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks) << rootCallbacks.error().what();
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        auto listContracts = controller->eval<Json>(R"LUA(
      local function check_fields(row, fields)
        local count = 0
        for key, value in pairs(row) do
          assert(type(value) == fields[key], "unexpected field: " .. key)
          count = count + 1
        end
        return count
      end
      local summaries, legacy = player.getCodexSummaries(), player.getCodexList()
      local array_hint, object_hint = getmetatable(jarray()).__typehint, getmetatable(jobject()).__typehint
      assert(#summaries == 3 and #legacy == 3)
      assert(getmetatable(summaries) == nil and getmetatable(legacy).__typehint == array_hint)
      for i, row in ipairs(summaries) do
        local old = legacy[i]
        assert(getmetatable(row) == nil and getmetatable(old).__typehint == object_hint)
        assert(check_fields(row, {id="string", read="boolean", title="string", icon="string", species="string"}) == 5)
        assert(check_fields(old, {id="string", read="boolean"}) == 2)
        assert(old.id == row.id and old.read == row.read)
      end
      assert(not summaries[1].read and not summaries[2].read)
      assert(summaries[1].title == "Duplicate" and summaries[2].title == "Duplicate")
      assert(summaries[3].id == "zzcodex-empty" and summaries[3].read)

      codex_saved_summaries, codex_saved_legacy = coroutine.wrap(function()
        return player.getCodexSummaries(), player.getCodexList()
      end)()
      local changed_summary, changed_row = summaries[1], legacy[1]
      assert(summaries ~= codex_saved_summaries and legacy ~= codex_saved_legacy)
      assert(changed_summary ~= codex_saved_summaries[1] and changed_row ~= codex_saved_legacy[1])
      changed_summary.title = "changed"
      changed_row.id = "changed"
      changed_row.read = true
      changed_row.nullField = nil
      assert(jsize(changed_row) == 3 and jsize(legacy[2]) == 2 and jsize(codex_saved_legacy[1]) == 2)
      assert(codex_saved_summaries[1].title == "Duplicate" and codex_saved_legacy[1].id ~= "changed")
      assert(player.getCodexSummaries()[1].title == "Duplicate" and player.getCodexList()[1].id ~= "changed")

      assert(player.markCodexRead("zzcodex-one"))
      local reordered, legacy_reordered = player.getCodexSummaries(), player.getCodexList()
      assert(reordered[1].id == "zzcodex-two" and not reordered[1].read)
      assert(reordered[2].id == "zzcodex-one" and reordered[2].read)
      assert(reordered[3].id == "zzcodex-empty" and reordered[3].read)
      for i, row in ipairs(reordered) do
        assert(row.id == legacy_reordered[i].id and row.read == legacy_reordered[i].read)
      end
      assert(not codex_saved_summaries[1].read and not codex_saved_summaries[2].read)
      assert(not codex_saved_legacy[1].read and not codex_saved_legacy[2].read)
      assert(player.markCodexUnread("zzcodex-one"))

      for i = #legacy, 1, -1 do legacy[i] = nil end
      legacy[1] = nil
      assert(#legacy == 0 and jsize(legacy) == 1 and #codex_saved_legacy == 3)
      return {legacy, changed_row}
    )LUA");
        ASSERT_TRUE(listContracts) << listContracts.error().what();
        EXPECT_EQ(*listContracts,
                  (Json(JsonArray{JsonArray{Json()}, JsonObject{{"id", "changed"},
                                                                {"read", true},
                                                                {"nullField", Json()}}})));
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            auto result = pane->make_pane_callbacks();
                                            if (!result)
                                                return std::unexpected(std::move(result.error()));
                                            return std::optional<LuaCallbacks>(std::move(*result));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane))
                                                return pane->show();
                                            return panes.display_pane(PaneLayer::Window, pane, {});
                                        }));
        ASSERT_TRUE(interface.register_callback("callPane", [&](String const&, String const& method,
                                                                JsonArray const& args) {
            return pane->call(method, args);
        }));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        auto initialized = controller->eval<LuaValue>(R"LUA(
    require "/interface/asterbound/codex/unread.lua"
    definitions = {codex = root.assetJson("/interface.config:panes.codex")}
    session = {hasPlayer=true, playerGeneration=1, worldGeneration=1}
    checkpoint = {session = session}
    manager = UiManager.new(checkpoint, definitions, session)
    manager:restore()
  )LUA");
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto modal = InputOrderPane::create(**context, false);
        ASSERT_TRUE(modal) << modal.error().what();
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *modal, {}));
        auto pendingId = domain->first_unread()->id();
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_FALSE(panes.is_displayed(pane));
        EXPECT_FALSE(domain->is_read(pendingId));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_TRUE(domain->is_read(pendingId));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(pendingId));
        auto queries = pane->call("codexQueries");
        ASSERT_TRUE(queries && *queries);
        // Initial rows and the first read-state change each need one snapshot;
        // no detail query for the other visible title or the hidden species.
        EXPECT_EQ(**queries, (Json(JsonArray{2, 0, JsonArray{pendingId}})));
        auto selectedRow = (*list)->selected_widget();
        for (unsigned frame = 0; frame != 8; ++frame)
            ASSERT_TRUE(pane->call("update"));
        auto idleQueries = pane->call("codexQueries");
        ASSERT_TRUE(idleQueries && *idleQueries);
        EXPECT_EQ(**idleQueries, **queries);
        EXPECT_EQ((*list)->selected_widget(), selectedRow);
        // Selecting either identical title must retain ID, even when marking it read
        // changes unread-first domain order and synchronously rebuilds the real list.
        auto remainingId = domain->first_unread()->id();
        ASSERT_EQ((*list)->list_size(), 2u);
        EXPECT_EQ((*list)->item_at(0)->data(), Json(remainingId));
        ASSERT_TRUE((*list)->set_selected(0));
        EXPECT_TRUE(domain->is_read(remainingId));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(remainingId));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        EXPECT_TRUE(domain->is_read("zzcodex-one"));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-two"}));
        EXPECT_TRUE(domain->is_read("zzcodex-two"));
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-two"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        auto text = pane->fetch_child<TextBoxWidget>("pageText");
        ASSERT_TRUE(text);
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));
        // Scope survival on warp/controller reload cannot re-consume any read entry.
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    manager = UiManager.new(checkpoint, definitions, {hasPlayer=true, playerGeneration=1, worldGeneration=2})
    manager:restore()
    CodexUnread.update(manager)
  )LUA"));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:update(); CodexUnread.update(manager)"));
        EXPECT_FALSE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('codex')"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-empty"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(pane->call("prevButton", {}));
        EXPECT_EQ((*text)->get_text(), String(""));
        auto pageNumber = pane->fetch_child<TextBoxWidget>("pageNum");
        ASSERT_TRUE(pageNumber) << pageNumber.error().what();
        EXPECT_EQ((*pageNumber)->get_text(), String("0 of 0"));
        ASSERT_TRUE(group->select(-1));
        EXPECT_FALSE((*list)->selected_widget());
        EXPECT_EQ((*text)->get_text(), String(""));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton", {}));
        ASSERT_TRUE(File::write_file(String(R"JSON({
    "id":"zzcodex-one","title":"Duplicate","species":"apex","icon":"codex/iconBook.png",
    "contentPages":["Reloaded only page"]
  })JSON"),
                                     firstPath));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->call("update", {}));
        // Known content is held by the native player domain, just like the old
        // reader, rather than replaced by a newer database generation on reload.
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        EXPECT_TRUE(domain->is_read("zzcodex-one"));
        // Compatibility API still returns title; the additive API returns identity.
        EXPECT_TRUE(domain->set_read("zzcodex-two", false));
        auto stable =
            controller->eval<Json>("return {player.getNewCodex(), player.getNewCodexId(), "
                                   "player.getCodex('missing') == nil}");
        ASSERT_TRUE(stable) << stable.error().what();
        EXPECT_EQ(*stable, (Json(JsonArray{"Duplicate", "zzcodex-two", true})));
        ASSERT_TRUE(File::remove(File::relative_to(overlay, "interface/zzcodex-two.codex")));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_TRUE(domain->is_read("zzcodex-two"));
        EXPECT_EQ((*text)->get_text(), String("Other book"));
        ASSERT_TRUE(pane->call("showCodex", {"zzcodex-one"}));
        ASSERT_TRUE(pane->call("nextButton"));
        EXPECT_EQ((*text)->get_text(), String("Second β"));
        auto save = (*player)->disk_store();
        ASSERT_TRUE(save) << save.error().what();
        auto flags = save->get("codexes");
        ASSERT_TRUE(flags);
        auto withoutEmpty = flags->erase("zzcodex-empty");
        ASSERT_TRUE(withoutEmpty);
        auto firstSave = save->set("codexes", std::move(*withoutEmpty));
        ASSERT_TRUE(firstSave);
        auto loaded = (*player)->disk_load(*firstSave);
        ASSERT_TRUE(loaded) << loaded.error().what();
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String("Reloaded only page"));
        EXPECT_EQ((*pageNumber)->get_text(), String("1 of 1"));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));

        // Same UUID, same initial revision, but the selected ID no longer exists.
        auto replacement = (*player)->codexes();
        auto withoutBook = flags->erase("zzcodex-one");
        ASSERT_TRUE(withoutBook);
        auto otherSave = save->set("codexes", std::move(*withoutBook));
        ASSERT_TRUE(otherSave);
        loaded = (*player)->disk_load(*otherSave);
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_NE(replacement->domain_id(), (*player)->codexes()->domain_id());
        EXPECT_EQ(replacement->revision(), (*player)->codexes()->revision());
        auto replacementLists = controller->eval<bool>(R"LUA(
      local function has(rows, id)
        for _, row in ipairs(rows) do
          if row.id == id then return true end
        end
        return false
      end
      local summaries, legacy = player.getCodexSummaries(), player.getCodexList()
      assert(has(codex_saved_summaries, "zzcodex-one") and has(codex_saved_legacy, "zzcodex-one"))
      assert(not has(summaries, "zzcodex-one") and not has(legacy, "zzcodex-one"))
      assert(has(summaries, "zzcodex-empty") and has(legacy, "zzcodex-empty"))
      return true
    )LUA");
        ASSERT_TRUE(replacementLists) << replacementLists.error().what();
        EXPECT_TRUE(*replacementLists);
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String(""));
        EXPECT_FALSE((*list)->selected_widget());
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration QUEST_TRACKER_PRESENTATION(
    "LuaQuestTracker", "EffectiveDomainOptionalValuesNativeBoundsSpringAndReload",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface/questtracker")));
        ASSERT_TRUE(
            File::
                write_file(String(R"JSON({
    "incompleteObjectiveTemplate":"P[<objective>] <objective>\n",
    "completeObjectiveTemplate":"C(<objective>)\n"
  })JSON"),
                           File::relative_to(overlay,
                                             "interface/questtracker/questtracker.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"JSON({"id":"zztracker","showInLog":true})JSON"),
                                     File::relative_to(overlay, "visible.questtemplate")));
        ASSERT_TRUE(
            File::write_file(String(R"JSON({"id":"zztracker-hidden","showInLog":false})JSON"),
                             File::relative_to(overlay, "hidden.questtemplate")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "tracker.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions) << versions.error().what();
        JsonObject quests;
        for (auto const& templateId : {String("zztracker"), String("zztracker-hidden")}) {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", templateId},
                                                                  {"templateId", templateId},
                                                                  {"parameters", JsonObject{}}}}}});
            ASSERT_TRUE(arc) << arc.error().what();
            auto storedArc = arc->disk_store(root);
            ASSERT_TRUE(storedArc) << storedArc.error().what();
            auto storedQuest =
                (*versions)->make_current_versioned_json("Quest",
                                                         JsonObject{{"state", "Active"},
                                                                    {"arc", *storedArc},
                                                                    {"arcPos", 0},
                                                                    {"parameters", JsonObject{}},
                                                                    {"money", 0},
                                                                    {"rewards", JsonArray{}},
                                                                    {"lastUpdatedOn", 0}});
            ASSERT_TRUE(storedQuest) << storedQuest.error().what();
            quests.set(templateId, storedQuest->to_json());
        }
        auto manager = (*player)->quest_manager();
        ASSERT_TRUE(
            manager->disk_load(JsonObject{{"quests", quests}, {"currentQuest", "zztracker"}}));
        auto quest = manager->get_quest("zztracker");
        ASSERT_TRUE(quest) << quest.error().what();
        JsonArray objectives{JsonArray{"Done <literal>", true}, JsonArray{"First pending", false},
                             JsonArray{"Later pending", false}};
        (*quest)->set_objective_list(objectives);
        (*quest)->set_progress(0.0f);
        (*quest)->set_compass_direction(0.0f);
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *playerCallbacks));
        auto compact = probe->eval<Json>("return player.currentQuestView()");
        ASSERT_TRUE(compact) << compact.error().what();
        EXPECT_EQ(*compact, (Json(JsonObject{{"id", "zztracker"},
                                             {"objectives", objectives},
                                             {"progress", 0.0},
                                             {"compassDirection", 0.0}})));
        // A tracked active quest may deliberately be excluded from the effective UI
        // selection. Do not substitute the manual ID for the effective quest.
        manager->set_as_tracked("zztracker-hidden");
        auto hidden =
            probe->eval<Json>("return {player.currentQuestId(), player.currentQuestView() == nil}");
        ASSERT_TRUE(hidden) << hidden.error().what();
        EXPECT_EQ(*hidden, (Json(JsonArray{"zztracker-hidden", true})));
        manager->set_as_tracked("zztracker");

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto style = (*assets)->json("/interface/questtracker/questtracker.config");
        ASSERT_TRUE(style) << style.error().what();
        auto layoutJson = style->get<JsonObject>("paneLayout");
        ASSERT_TRUE(layoutJson) << layoutJson.error().what();
        auto progressLayout = style->query("paneLayout.questProgress");
        ASSERT_TRUE(progressLayout) << progressLayout.error().what();
        auto headlessProgress = progressLayout->set("background", "");
        ASSERT_TRUE(headlessProgress) << headlessProgress.error().what();
        layoutJson->set("questProgress", *headlessProgress);
        layoutJson->erase("panefeature");
        layoutJson->erase("lblQuestObjectiveList");
        auto config = (*assets)->json("/interface/asterbound/questtracker/questtracker.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", *layoutJson);
        auto createdPane = ScriptTestPane::create(**context, Json(*paneConfig));
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        LuaCallbacks interface;
        bool hasPlayer = true;
        ASSERT_TRUE(interface.register_callback("session", [&] {
            return JsonObject{{"hasPlayer", hasPlayer}};
        }));
        ASSERT_TRUE(pane->add_callbacks("interface", interface));
        // Headless GuiContext has no font painter. Keep actual image/stretch/progress
        // widgets and a native text-capable TextBox; supply its measured bounds here.
        // Real label wrapping and pixels are covered by the renderer-backed GUI run.
        auto label = text_editor(**context, "");
        ASSERT_TRUE(label) << label.error().what();
        (*label)->set_max_width(-1);
        (*label)->set_position({-125, -3});
        (*label)->set_size({110, 45});
        ASSERT_TRUE(pane->add_child("lblQuestObjectiveList", *label));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Hud, pane, {}));
        auto publicCallbacks = pane->make_pane_callbacks();
        ASSERT_TRUE(publicCallbacks) << publicCallbacks.error().what();
        ASSERT_TRUE(probe->set_callbacks("tracker", *publicCallbacks));
        ASSERT_TRUE(probe->eval<LuaValue>("cachedWidgets = tracker.toWidget()"));
        auto frame = pane->fetch_child<ImageWidget>("imgFrame");
        auto expanded = pane->fetch_child<ImageStretchWidget>("imgFrameExpanded");
        auto progress = pane->fetch_child<ProgressWidget>("questProgress");
        auto progressFrame = pane->fetch_child<ImageWidget>("imgProgressFrame");
        auto compassFrame = pane->fetch_child<ImageWidget>("imgCompassFrame");
        ASSERT_TRUE(frame && *frame);
        ASSERT_TRUE(expanded && *expanded);
        ASSERT_TRUE(progress && *progress);
        ASSERT_TRUE(progressFrame && *progressFrame);
        ASSERT_TRUE(compassFrame && *compassFrame);
        EXPECT_EQ((*label)->get_text(), String("P[First pending] First pending\n"));
        EXPECT_TRUE((*progress)->visibility());
        EXPECT_TRUE((*compassFrame)->visibility());
        EXPECT_EQ((*progress)->drawing_offset(), (Vec2I{0, -(*frame)->size()[1]}));
        auto frameImage = (*compassFrame)->image();
        ASSERT_TRUE(frameImage) << frameImage.error().what();
        EXPECT_EQ(*frameImage, *style->get<String>("expandedCompassFrameImage"));

        // Widget hit testing uses the drawing area established by rendering. Exercise
        // real pointer boundaries in the GL smoke, not an undrawn headless widget.
        ASSERT_TRUE(pane->evaluate("storage.expanded = true"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String("C(Done <literal>)\nP[First pending] First "
                                               "pending\nP[Later pending] Later pending\n"));
        EXPECT_FALSE((*frame)->visibility());
        EXPECT_TRUE((*expanded)->visibility());
        EXPECT_EQ((*expanded)->size()[1], 55);
        EXPECT_EQ((*expanded)->relative_position(), (Vec2I{-131, -55}));
        EXPECT_EQ((*progress)->drawing_offset(), (Vec2I{0, -55}));
        (*label)->set_size({110, 75});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*expanded)->size()[1], 85);
        EXPECT_EQ((*expanded)->relative_position()[1], -85);
        EXPECT_EQ((*progressFrame)->drawing_offset(), (Vec2I{0, -85}));
        (*quest)->set_objective_list(JsonArray{});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE((*label)->visibility());
        EXPECT_EQ((*expanded)->size()[1], 85);  // Empty is not absent.
        (*quest)->set_objective_list({});
        (*quest)->set_progress({});
        (*quest)->set_compass_direction({});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String(""));
        EXPECT_FALSE((*progress)->visibility());
        EXPECT_FALSE((*compassFrame)->visibility());
        auto absent = probe->eval<Json>("return player.currentQuestView()");
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_EQ(*absent, (Json(JsonObject{{"id", "zztracker"}})));
        (*quest)->set_objective_list(
            JsonArray{JsonArray{"First complete", true}, JsonArray{"Second complete", true}});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        ASSERT_TRUE(pane->evaluate("storage.expanded = false"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String("C(First complete)\n"));
        auto close = pane->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(close) << close.error().what();
        EXPECT_FALSE(*close);
        EXPECT_FALSE(pane->is_dismissed());
        (*quest)->set_compass_direction(0.0f);
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto compactCompass = (*compassFrame)->image();
        ASSERT_TRUE(compactCompass) << compactCompass.error().what();
        EXPECT_EQ(*compactCompass, *style->get<String>("compassFrameImage"));

        auto acceleration = style->get<float>("compassAcceleration");
        auto friction = style->get<float>("compassFriction");
        ASSERT_TRUE(acceleration && friction);
        float direction = 0, speed = 0;
        for (float target : {6.2f, 0.01f, 3.2f, -3.2f, 0.0f}) {
            (*quest)->set_compass_direction(target);
            for (int step = 0; step < 13; ++step) {
                float diff =
                    positive_mod(target - direction, static_cast<float>(std::numbers::pi) * 2);
                if (std::abs(diff) < *acceleration && std::abs(speed) < *acceleration) {
                    speed = 0;
                    direction = target;
                } else {
                    if (std::abs(diff) > std::numbers::pi)
                        diff -= std::copysign(2 * std::numbers::pi, diff);
                    float ratio = std::abs(diff) / std::numbers::pi;
                    float change = *acceleration * ratio;
                    speed += std::copysign(change, diff);
                    speed -= speed * *friction;
                    direction += speed;
                }
                // One in-motion reload covers continuity; the other directions exercise
                // the same spring without repeating asset/engine reconstruction.
                if (target == 3.2f && step == 6) {
                    auto beforeReload =
                        pane->evaluate("assert(storage.compassSpeed ~= 0); return "
                                       "{storage.compassDirection, storage.compassSpeed}");
                    ASSERT_TRUE(beforeReload && *beforeReload);
                    ASSERT_TRUE(root.reload());
                    auto afterReload =
                        pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
                    ASSERT_TRUE(afterReload && *afterReload);
                    EXPECT_EQ(**afterReload, **beforeReload);
                }
                ASSERT_TRUE(pane->tick(step % 2 ? 0.001f : 0.1f));
                auto state =
                    pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
                ASSERT_TRUE(state && *state);
                EXPECT_EQ(**state, (Json(JsonArray{direction, speed})));
            }
        }
        (*quest)->set_compass_direction({});
        ASSERT_TRUE(pane->evaluate("storage.expanded = true"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto spring = pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
        ASSERT_TRUE(spring && *spring);
        hasPlayer = false;
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        EXPECT_FALSE((*frame)->active());
        EXPECT_FALSE((*expanded)->active());
        EXPECT_FALSE((*progressFrame)->active());
        EXPECT_FALSE((*compassFrame)->active());
        // The same native object/children and escaped callbacks survive a domain
        // rebind, no-quest interval and script reload, as session overlays require.
        auto replacement = (*factory)->create();
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto replacementCallbacks = lua_bindings::make_player_callbacks(root, **replacement);
        ASSERT_TRUE(replacementCallbacks) << replacementCallbacks.error().what();
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *replacementCallbacks));
        hasPlayer = true;
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        auto restoredSpring =
            pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
        ASSERT_TRUE(restoredSpring && *restoredSpring);
        EXPECT_EQ(**restoredSpring, **spring);
        auto retainedPublicHandle =
            probe->eval<Json>("return {tracker.isDisplayed(), cachedWidgets.active('imgFrame'), "
                              "cachedWidgets.active('imgFrameExpanded')}");
        ASSERT_TRUE(retainedPublicHandle) << retainedPublicHandle.error().what();
        EXPECT_EQ(*retainedPublicHandle, (Json(JsonArray{true, false, false})));
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_TRUE(pane->visibility());
        EXPECT_EQ(pane->fetch_child<ImageWidget>("imgFrame")->get(), frame->get());
        EXPECT_EQ((*label)->get_text(), String("C(First complete)\nC(Second complete)\n"));
        auto retainedExpanded = probe->eval<bool>("return cachedWidgets.active('imgFrameExpanded') "
                                                  "and not cachedWidgets.active('imgFrame')");
        ASSERT_TRUE(retainedExpanded) << retainedExpanded.error().what();
        EXPECT_TRUE(*retainedExpanded);
        ASSERT_TRUE((*quest)->fail());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        auto finished =
            probe->eval<Json>("return {player.currentQuestId(), player.currentQuestView() == nil}");
        ASSERT_TRUE(finished) << finished.error().what();
        EXPECT_EQ(*finished, (Json(JsonArray{"zztracker", true})));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration DRAWABLE_GEOMETRY(
    "LuaDrawable", "SerializedImagesPreserveGeometryWithoutDoubleCentering", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto context = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        auto native =
            Drawable::create(**metadata,
                             JsonObject{{"image",
                                         "/objects/outpost/techlab/techlabscientistportrait.png"},
                                        {"position", JsonArray{7, 11}},
                                        {"mirrored", true},
                                        {"scale", 2}});
        ASSERT_TRUE(native) << native.error().what();
        auto imagePoint = [](Drawable const& drawable, Vec2F point) {
            return std::get<Drawable::ImagePart>(drawable.part)
                       .transformation.transform_point(point) +
                   drawable.position;
        };
        auto expectGeometry = [&](Drawable const& actual) {
            ASSERT_TRUE(std::holds_alternative<Drawable::ImagePart>(actual.part));
            for (auto point : {Vec2F{0, 0}, Vec2F{36, 0}, Vec2F{0, 36}})
                EXPECT_EQ(imagePoint(actual, point), imagePoint(*native, point));
        };

        // QuestStarted portraits cross the native Drawable -> Lua -> Drawable boundary.
        ASSERT_TRUE(context->set("portrait", *native));
        auto portrait = context->eval<Drawable>("return portrait");
        ASSERT_TRUE(portrait) << portrait.error().what();
        expectGeometry(*portrait);

        // Quest detail JSON carries the same absolute image transformation.
        auto json = native->to_json();
        ASSERT_TRUE(json) << json.error().what();
        ASSERT_TRUE(context->set("portraitJson", *json));
        auto portraitJson = context->eval<Drawable>("return portraitJson");
        ASSERT_TRUE(portraitJson) << portraitJson.error().what();
        expectGeometry(*portraitJson);

        // Authored Lua without an explicit matrix must retain default centering.
        auto authored = context->eval<Drawable>(R"LUA(
    return {image="/objects/outpost/techlab/techlabscientistportrait.png",
      position={7,11}, mirrored=true, scale=2}
  )LUA");
        ASSERT_TRUE(authored) << authored.error().what();
        expectGeometry(*authored);
    });

const GameTestRegistration
    IMAGE_WIDGET_LAYOUT("ImageWidget", "CenteredTrimAndCeilUseBaseGeometry", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto widget = ImageWidget::create(**context);
        ASSERT_TRUE(widget) << widget.error().what();
        ASSERT_TRUE((*widget)->set_centered(true));
        EXPECT_EQ((*widget)->size(), (Vec2I{0, 0}));

        // This bundled 16x16 icon has a 14x15 nontransparent rectangle.
        ASSERT_TRUE((*widget)->set_image("/asterbound/modicon.png"));
        EXPECT_EQ((*widget)->size(), (Vec2I{16, 16}));
        ASSERT_TRUE((*widget)->set_trim(true));
        EXPECT_EQ((*widget)->size(), (Vec2I{14, 15}));
        ASSERT_TRUE((*widget)->set_scale(0.5f));
        EXPECT_EQ((*widget)->size(), (Vec2I{7, 8}));
        ASSERT_TRUE((*widget)->set_trim(false));
        EXPECT_EQ((*widget)->size(), (Vec2I{8, 8}));
        ASSERT_TRUE((*widget)->set_image("/asterbound/modicon.png?crop=0;0;1;1"));
        EXPECT_EQ((*widget)->size(), (Vec2I{1, 1}));
        ASSERT_TRUE((*widget)->set_trim(true));
        EXPECT_EQ((*widget)->size(), (Vec2I{0, 0}));
        ASSERT_TRUE((*widget)->set_drawables({}));
        EXPECT_EQ((*widget)->size(), (Vec2I{0, 0}));
    });

const GameTestRegistration IMAGE_WIDGET_LIMITS(
    "ImageWidget", "UniformLimitsPreserveRequestedScaleAcrossReplacements", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto widget = ImageWidget::create(**context);
        ASSERT_TRUE(widget);
        auto& image = **widget;
        String const icon = "/asterbound/modicon.png";
        String const strip = icon + "?crop=0;0;6;2";
        ASSERT_TRUE(image.set_image(icon, {.scale = 2, .maxSize = {32, 8}}));
        EXPECT_EQ(image.size(), (Vec2I{8, 8}));
        ASSERT_TRUE(image.set_image(strip));
        EXPECT_EQ(image.size(), (Vec2I{12, 4}));
        ASSERT_TRUE(image.set_rotation(std::numbers::pi_v<float> / 4));
        EXPECT_EQ(image.size(), (Vec2I{8, 8}));
        ASSERT_TRUE(image.set_rotation(0));
        EXPECT_EQ(image.size(), (Vec2I{12, 4}));

        ASSERT_TRUE(image.set_min_size({0, 6}));
        EXPECT_EQ(image.size(), (Vec2I{18, 6}));
        ASSERT_TRUE(image.set_max_size({9, 8}));
        EXPECT_EQ(image.size(), (Vec2I{9, 3}));
        ASSERT_TRUE(image.set_min_size({0, 0}));
        EXPECT_EQ(image.size(), (Vec2I{9, 3}));
        ASSERT_TRUE(image.set_max_size({32, 8}));
        EXPECT_EQ(image.size(), (Vec2I{12, 4}));

        volatile std::uint32_t infinityBits{0x7f800000u};
        for (float invalid : {std::bit_cast<float>(std::uint32_t{infinityBits}),
                              std::bit_cast<float>(infinityBits | 0x400000u)}) {
            EXPECT_FALSE(image.set_scale(invalid));
            EXPECT_FALSE(image.set_rotation(invalid));
        }
        EXPECT_FALSE(image.set_min_size({-1, 0}));
        EXPECT_FALSE(image.set_max_size({32, -1}));
        EXPECT_FALSE(
            image.set_image(icon, {.scale = std::numeric_limits<float>::max(),
                                   .maxSize = Vec2I::filled(std::numeric_limits<int>::max())}));
        EXPECT_EQ(image.size(), (Vec2I{12, 4}));
        image.set_size({1, 1});
        ASSERT_TRUE(image.set_image(strip));
        EXPECT_EQ(image.size(), (Vec2I{12, 4}));
        ASSERT_TRUE(image.set_image(""));
        image.set_size({1, 1});
        ASSERT_TRUE(image.set_image(""));
        EXPECT_EQ(image.size(), (Vec2I{0, 0}));
    });

#if defined(__linux__)
void exercise_image_widget_projection(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context && (*context)->render_init(application.renderer()));
    (*context)->set_interface_scale(2);
    auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
    ASSERT_TRUE(metadata);
    String const icon = "/asterbound/modicon.png?crop=0;0;4;4";
    auto layer = Drawable::make_image(**metadata, icon, 1, false, {});
    ASSERT_TRUE(layer);
    auto mirrored = *layer;
    mirrored.scale(Vec2F{-1, 1});
    mirrored.translate({12, 4});
    auto widget = ImageWidget::create(**context);
    ASSERT_TRUE(widget);
    auto& image = **widget;
    image.set_position({10, 20});
    image.set_offset({3, -5});
    ASSERT_TRUE(image.set_drawables({*layer, mirrored}, {.scale = -2,
                                                         .rotation = std::numbers::pi_v<float> / 2,
                                                         .centered = true,
                                                         .maxSize = {4, 100}}));

    // The union is centered at (6,4). After rotation and signed clamping, each
    // relative point (x,y) maps to (y,-x) at the physical origin (23,35).
    auto const& draws = application.renderer()->immediate_primitives();
    auto first = draws.size();
    ASSERT_TRUE(image.render(image.screen_bound_rect()));
    ASSERT_EQ(draws.size(), first + 2);
    auto checkLayer = [&](std::size_t index, Vec2F a, Vec2F c) {
        auto quad = std::get_if<RenderQuad>(&draws[first + index]);
        ASSERT_TRUE(quad);
        EXPECT_EQ(quad->a.textureCoordinate, Vec2F());
        EXPECT_EQ(quad->c.textureCoordinate, Vec2F(4, 4));
        for (std::size_t axis = 0; axis < 2; ++axis) {
            EXPECT_NEAR(quad->a.screenCoordinate[axis], a[axis], 0.0001f);
            EXPECT_NEAR(quad->c.screenCoordinate[axis], c[axis], 0.0001f);
        }
    };
    checkLayer(0, {19, 41}, {23, 37});
    checkLayer(1, {23, 29}, {27, 33});
}

const GameTestRegistration IMAGE_WIDGET_PROJECTION(
    "ImageWidget", "MirroredLayersRotateAroundSharedCenterWithPhysicalOffset",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_image_widget_projection); });
#endif

const GameTestRegistration QUEST_LOG_PRESENTATION(
    "LuaQuestLog", "StableSelectionReadOrderPresentationDeltasReplacementReloadAndPlayerScope",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function mutate()
      quest.setTitle("Changed title")
      quest.setText("Changed body")
      quest.setPortrait("Objective", {{line={{1,2},{5,9}},width=2}})
      quest.setPortrait("QuestStarted", {{line={{3,4},{6,8}},width=1}})
      quest.setPortraitTitle("Objective", "Changed portrait")
      quest.addReward({name="dirtmaterial",count=1})
    end
    function unchanged()
      quest.setTitle("Changed title")
      quest.setText("Changed body")
      quest.setPortrait("Objective", {{line={{1,2},{5,9}},width=2}})
      quest.setPortrait("QuestStarted", {{line={{3,4},{6,8}},width=1}})
      quest.setPortraitTitle("Objective", "Changed portrait")
    end
    function textOnly() quest.setText("Text-only change") end
    function clearPortrait() quest.setPortrait("Objective", nil) end
    function enableAbandonError() storage.failAbandon = true end
    function questFail(abandoned)
      if abandoned and storage.failAbandon then error("questlog abandon regression") end
    end
  )LUA"),
                                     File::relative_to(overlay, "zzlog.lua")));
        for (auto const& id : {String("zzlog-a"), String("zzlog-b"), String("zzlog-side"),
                               String("zzlog-complete"), String("zzlog-hidden")}) {
            Json config = JsonObject{{"id", id},
                                     {"title", "Duplicate"},
                                     {"text", id},
                                     {"mainQuest", id == "zzlog-a" || id == "zzlog-b"},
                                     {"script", "/zzlog.lua"},
                                     {"canBeAbandoned", id != "zzlog-a"},
                                     {"showInLog", id != "zzlog-hidden"}};
            auto printed = config.print_json();
            ASSERT_TRUE(printed) << printed.error().what();
            ASSERT_TRUE(
                File::write_file(*printed, File::relative_to(overlay, id + ".questtemplate")));
        }
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "questlog.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        class Errors : public LogSink {
        public:
            Errors() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                messages.emplace_back(message);
                return {};
            }
            std::vector<std::string> messages;
        };
        auto errors = std::make_shared<Errors>();
        root.logger().add_sink(errors);
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions) << versions.error().what();
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto reward = (*items)->from_json(
            JsonObject{{"name", "dirtmaterial"}, {"count", 2003}, {"parameters", JsonObject{}}});
        ASSERT_TRUE(reward && *reward);
        auto rewardStore = (*items)->disk_store(*reward);
        ASSERT_TRUE(rewardStore) << rewardStore.error().what();
        Json portrait =
            JsonObject{{"line", JsonArray{JsonArray{2, 3}, JsonArray{7, 11}}}, {"width", 1}};
        JsonObject storedQuests;
        int updated = 0;
        for (auto const& id : {String("zzlog-a"), String("zzlog-side"), String("zzlog-b"),
                               String("zzlog-complete"), String("zzlog-hidden")}) {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{{"quests",
                                                          JsonArray{JsonObject{{"questId", id},
                                                                               {"templateId", id},
                                                                               {"parameters",
                                                                                JsonObject{}}}}}});
            ASSERT_TRUE(arc) << arc.error().what();
            auto storedArc = arc->disk_store(root);
            ASSERT_TRUE(storedArc) << storedArc.error().what();
            auto stored =
                (*versions)
                    ->make_current_versioned_json("Quest",
                                                  JsonObject{{"state", id == "zzlog-complete"
                                                                           ? Json("Complete")
                                                                           : Json("Active")},
                                                             {"arc", *storedArc},
                                                             {"arcPos", 0},
                                                             {"parameters", JsonObject{}},
                                                             {"money", 0},
                                                             {"lastUpdatedOn", ++updated},
                                                             {"rewards", JsonArray{*rewardStore,
                                                                                   *rewardStore}},
                                                             {"portraits",
                                                              JsonObject{{"Objective",
                                                                          JsonArray{portrait}},
                                                                         {"QuestStarted",
                                                                          JsonArray{portrait}}}},
                                                             {"portraitTitles",
                                                              JsonObject{{"Objective", id}}}});
            ASSERT_TRUE(stored) << stored.error().what();
            storedQuests.set(id, stored->to_json());
        }
        auto domain = (*player)->quest_manager();
        ASSERT_TRUE(
            domain->disk_load(JsonObject{{"quests", storedQuests}, {"currentQuest", "zzlog-b"}}));
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *playerCallbacks));
        auto entries = probe->eval<Json>(
            "local s = player.questLogEntries(false); return "
            "{s.entries[1].id,s.entries[2].id,s.entries[3].id,#s.entries,s.current}");
        ASSERT_TRUE(entries) << entries.error().what();
        EXPECT_EQ(*entries, (Json(JsonArray{"zzlog-a", "zzlog-side", "zzlog-b", 3, "zzlog-b"})));
        auto blocked = probe->eval<Json>("return "
                                         "{player.abandonQuest('zzlog-a'),player.abandonQuest('"
                                         "missing'),player.abandonQuest('zzlog-complete')}");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_EQ(*blocked, (Json(JsonArray{false, false, false})));

        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/interface/asterbound/questlog/questlog.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig);
        paneConfig->set("gui", JsonObject{});
        auto createdPane = ScriptTestPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        for (auto const& name :
             {String("lblQuestTitle"), String("lblQuestBody"), String("lblPortraitTitle")}) {
            auto text = text_editor(**context, "");
            ASSERT_TRUE(text);
            (*text)->set_max_width(-1);
            ASSERT_TRUE(pane->add_child(name, *text));
        }
        for (auto const& name : {String("btnToggleTracking"), String("btnAbandon")}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button);
            ASSERT_TRUE(pane->add_child(name, *button));
        }
        for (auto const& name : {String("imgPortrait"), String("imgPolaroid"),
                                 String("imgPolaroidBack"), String("lblRewards")}) {
            auto image = ImageWidget::create(**context, "");
            ASSERT_TRUE(image);
            ASSERT_TRUE(pane->add_child(name, *image));
        }
        // Native ItemGrid construction requires renderInit even with empty slot art.
        // Real grid stacking, capacity and tooltips are exercised by the GL smoke.
        auto group = std::make_shared<ButtonGroupWidget>(**context);
        for (auto const& entry :
             {std::pair{0, String("inProgress")}, std::pair{1, String("completed")}}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button);
            (*button)->set_data(entry.second);
            ASSERT_TRUE((*button)->set_button_group(group, entry.first));
            ASSERT_TRUE(group->add_child(entry.second, *button));
        }
        ASSERT_TRUE(group->select(0));
        ASSERT_TRUE(pane->add_child("filter", group));
        auto scroll = std::make_shared<Widget>(**context);
        auto layout = std::make_shared<VerticalLayout>(**context);
        layout->set_fill_down(true);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,1],"memberSize":[150,19],
    "listTemplate":{
      "lblQuestEntry":{"type":"textbox","maxWidth":-1},
      "imgPortrait":{"type":"image","file":""},
      "imgNew":{"type":"image","file":""},
      "imgTracked":{"type":"image","file":""},
      "imgCurrent":{"type":"image","file":""}
    }
  })JSON");
        ASSERT_TRUE(schema);
        for (auto const& name : {String("mainQuestList"), String("sideQuestList")}) {
            auto list = ListWidget::create(**context, *schema);
            ASSERT_TRUE(list);
            (*list)->set_position({0, name == "mainQuestList" ? 3 : 1});
            (*list)->register_member_callback("lblQuestEntry",
                                              [](Widget&) -> std::expected<void, StarException> {
                                                  return {};
                                              });
            (*list)->set_callback([&, name](Widget&) -> std::expected<void, StarException> {
                auto called = pane->call(name, {});
                if (!called)
                    return std::unexpected(std::move(called.error()));
                return {};
            });
            ASSERT_TRUE(layout->add_child(name, *list));
        }
        auto mainHeader = std::make_shared<Widget>(**context);
        auto sideHeader = std::make_shared<Widget>(**context);
        mainHeader->set_position({0, 4});
        sideHeader->set_position({0, 2});
        mainHeader->set_size({100, 15});
        sideHeader->set_size({100, 15});
        ASSERT_TRUE(layout->add_child("mainQuestHeader", mainHeader));
        ASSERT_TRUE(layout->add_child("sideQuestHeader", sideHeader));
        ASSERT_TRUE(scroll->add_child("verticalLayout", layout));
        ASSERT_TRUE(pane->add_child("scrollArea", scroll));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        auto main = pane->fetch_child<ListWidget>("scrollArea.verticalLayout.mainQuestList");
        auto side = pane->fetch_child<ListWidget>("scrollArea.verticalLayout.sideQuestList");
        auto body = pane->fetch_child<TextBoxWidget>("lblQuestBody");
        auto portraitTitle = pane->fetch_child<TextBoxWidget>("lblPortraitTitle");
        ASSERT_TRUE(main && *main && side && *side && body && *body && portraitTitle &&
                    *portraitTitle);
        ASSERT_EQ((*main)->list_size(), 2u);
        ASSERT_EQ((*side)->list_size(), 1u);
        EXPECT_EQ((*main)->item_at(0)->data(), Json("zzlog-a"));
        EXPECT_EQ((*main)->item_at(1)->data(), Json("zzlog-b"));
        ASSERT_TRUE((*main)->selected_widget());
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));
        EXPECT_EQ((*body)->get_text(), String("zzlog-b"));
        auto selectedQuest = domain->get_quest("zzlog-b");
        auto lockedQuest = domain->get_quest("zzlog-a");
        ASSERT_TRUE(selectedQuest && lockedQuest);
        EXPECT_FALSE((*selectedQuest)->unread());
        EXPECT_TRUE((*lockedQuest)->unread());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto compact = probe->eval<Json>(
            "local q = player.questLogDetails('zzlog-b'); local s = "
            "player.questLogDetails('zzlog-b',q.revision,q.portraitRevision,q.rewardsRevision)"
            "; return {s.title == nil,s.rewards == nil,s.portrait == nil,s.active,s.tracked}");
        ASSERT_TRUE(compact) << compact.error().what();
        EXPECT_EQ(*compact, (Json(JsonArray{true, true, true, true, true})));
        ASSERT_TRUE((*main)->clear_selected());
        EXPECT_EQ((*body)->get_text(), String(""));
        ASSERT_TRUE((*side)->set_selected(0));
        EXPECT_FALSE((*main)->selected_widget());
        EXPECT_EQ((*body)->get_text(), String("zzlog-side"));
        ASSERT_TRUE(pane->call("btnToggleTracking", {}));
        EXPECT_EQ(domain->tracked_quest_id(), std::optional<String>("zzlog-side"));
        ASSERT_TRUE(pane->call("btnToggleTracking", {}));
        EXPECT_FALSE(domain->tracked_quest_id());
        ASSERT_TRUE((*main)->set_selected(0));
        EXPECT_FALSE((*side)->selected_widget());
        EXPECT_FALSE((*lockedQuest)->unread());
        ASSERT_TRUE(pane->call("btnAbandon", {}));
        EXPECT_TRUE(domain->is_active("zzlog-a"));
        {
            auto storage = File::ephemeral_file(root.random());
            ASSERT_TRUE(storage) << storage.error().what();
            auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
            ASSERT_TRUE(world) << world.error().what();
            auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
            ASSERT_TRUE((*lockedQuest)->init(**player, **world, {}));
            auto uninitQuest = make_scope_exit([&] { EXPECT_TRUE((*lockedQuest)->uninit()); });
            auto failingQuest = domain->get_quest("zzlog-side");
            ASSERT_TRUE(failingQuest);
            ASSERT_TRUE((*failingQuest)->init(**player, **world, {}));
            auto uninitFailingQuest =
                make_scope_exit([&] { EXPECT_TRUE((*failingQuest)->uninit()); });
            ASSERT_TRUE((*failingQuest)->call_script("enableAbandonError", {}));
            ASSERT_TRUE(probe->eval<LuaValue>("player.abandonQuest('zzlog-side')"));
            EXPECT_EQ((*failingQuest)->state(), QuestState::Failed);
            ASSERT_EQ(errors->messages.size(), 1u);
            EXPECT_NE(errors->messages.front().find("questlog abandon regression"),
                      std::string::npos);
            auto before = (*lockedQuest)->presentation_revision();
            ASSERT_TRUE((*lockedQuest)->call_script("mutate", {}));
            EXPECT_NE((*lockedQuest)->presentation_revision(), before);
            ASSERT_TRUE(pane->tick(1.0f / 60));
            EXPECT_EQ((*body)->get_text(), String("Changed body"));
            EXPECT_EQ((*portraitTitle)->get_text(), String("Changed portrait"));
            auto after = (*lockedQuest)->presentation_revision();
            ASSERT_TRUE((*lockedQuest)->call_script("unchanged", {}));
            EXPECT_EQ((*lockedQuest)->presentation_revision(), after);
            ASSERT_TRUE(pane->tick(1.0f / 60));
            ASSERT_TRUE(probe->eval<LuaValue>("prior = player.questLogDetails('zzlog-a')"));
            ASSERT_TRUE((*lockedQuest)->call_script("textOnly", {}));
            ASSERT_TRUE(pane->tick(1.0f / 60));
            EXPECT_EQ((*body)->get_text(), String("Text-only change"));
            auto delta = probe->eval<Json>("local "
                                           "q=player.questLogDetails('zzlog-a',prior.revision,"
                                           "prior.portraitRevision,prior.rewardsRevision); return "
                                           "{q.text,q.rewards==nil,q.portrait==nil}");
            ASSERT_TRUE(delta) << delta.error().what();
            EXPECT_EQ(*delta, (Json(JsonArray{"Text-only change", true, true})));
            ASSERT_TRUE(pane->call("filter", {}));
            auto row = (*main)->selected_widget()->fetch_child<TextBoxWidget>("lblQuestEntry");
            ASSERT_TRUE(row && *row);
            EXPECT_EQ((*row)->get_text(), String("Changed title"));
            auto parsed = probe->eval<Json>("local q=player.questLogDetails('zzlog-a'); return "
                                            "{q.portrait[1].line,q.portraitTitle}");
            ASSERT_TRUE(parsed) << parsed.error().what();
            EXPECT_EQ(*parsed, (Json(JsonArray{JsonArray{JsonArray{1, 2}, JsonArray{5, 9}},
                                               "Changed portrait"})));
            ASSERT_TRUE(probe->eval<LuaValue>("prior = player.questLogDetails('zzlog-a')"));
            ASSERT_TRUE((*lockedQuest)->call_script("clearPortrait", {}));
            ASSERT_TRUE(pane->tick(1.0f / 60));
            auto polaroid = pane->fetch_child("imgPolaroid");
            ASSERT_TRUE(polaroid && *polaroid);
            EXPECT_FALSE((*polaroid)->visibility());
            EXPECT_EQ((*portraitTitle)->get_text(), String(""));
            auto portraitDelta = probe->eval<Json>(
                "local "
                "q=player.questLogDetails('zzlog-a',prior.revision,prior.portraitRevision,prior."
                "rewardsRevision); "
                "return {q.title==nil,q.text==nil,q.portraitTitle,q.portrait==nil,q.rewards==nil}");
            ASSERT_TRUE(portraitDelta) << portraitDelta.error().what();
            EXPECT_EQ(*portraitDelta, (Json(JsonArray{true, true, "", true, true})));
        }

        // Stable identity, not title, survives reordered native rows. Replacing a
        // Quest allocation with the same ID must also invalidate revision caches.
        auto storedA = VersionedJson::from_json(storedQuests["zzlog-a"]);
        ASSERT_TRUE(storedA) << storedA.error().what();
        auto aData = storedA->content.as<JsonObject>();
        ASSERT_TRUE(aData);
        aData->set("text", "Replacement body");
        aData->set("portraitTitles", JsonObject{{"Objective", "Replacement portrait"}});
        aData->set("lastUpdatedOn", 100);
        aData->set("rewards", JsonArray{});
        auto replacementA = (*versions)->make_current_versioned_json("Quest", *aData);
        ASSERT_TRUE(replacementA);
        storedQuests.set("zzlog-a", replacementA->to_json());
        domain->set_as_tracked("zzlog-b");
        auto oldRevision = (*lockedQuest)->presentation_revision();
        ASSERT_TRUE(
            domain->disk_load(JsonObject{{"quests", storedQuests}, {"currentQuest", "zzlog-b"}}));
        auto newA = domain->get_quest("zzlog-a");
        ASSERT_TRUE(newA);
        EXPECT_NE((*newA)->presentation_revision(), oldRevision);
        ASSERT_TRUE(pane->call("filter", {}));
        ASSERT_TRUE((*main)->selected_widget());
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-a"));
        EXPECT_EQ((*main)->item_at(0)->data(), Json("zzlog-b"));
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        EXPECT_EQ((*portraitTitle)->get_text(), String("Replacement portrait"));
        auto clearedRewards = probe->eval<bool>(
            "local q=player.questLogDetails('zzlog-a'); return q.rewards~=nil and #q.rewards==0");
        ASSERT_TRUE(clearedRewards) << clearedRewards.error().what();
        EXPECT_TRUE(*clearedRewards);
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->displayed());
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        ASSERT_TRUE(group->select(1));
        ASSERT_TRUE(pane->call("filter", {}));
        EXPECT_EQ((*body)->get_text(), String(""));
        ASSERT_EQ((*side)->list_size(), 1u);
        EXPECT_EQ((*side)->item_at(0)->data(), Json("zzlog-complete"));
        ASSERT_TRUE((*side)->set_selected(0));
        EXPECT_EQ((*body)->get_text(), String("zzlog-complete"));
        auto inactive =
            probe->eval<Json>("local q = player.questLogDetails('zzlog-complete'); return "
                              "{q.active,q.canAbandon,player.questLogDetails('missing') == nil}");
        ASSERT_TRUE(inactive);
        EXPECT_EQ(*inactive, (Json(JsonArray{false, false, true})));
        ASSERT_TRUE(group->select(0));
        ASSERT_TRUE(pane->call("filter", {}));
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));
        ASSERT_TRUE((*side)->set_selected(0));
        ASSERT_TRUE(pane->call("btnAbandon", {}));
        EXPECT_FALSE(domain->is_active("zzlog-side"));
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));

        // Production registration and manager retention/scope policy, using the
        // actual consumer pane and native pane stack rather than an echoed service.
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller);
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!pane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = pane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("createPane",
                                        [](String const&, Json const&,
                                           String const&) -> std::expected<void, StarException> {
                                            return std::unexpected(StarException(
                                                "Unexpected recreation of retained QuestLog"));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (pane && panes.is_displayed(pane)) {
                                                auto dismissed = panes.dismiss_pane(pane);
                                                if (!dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            pane.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane))
                                                return pane->show();
                                            return panes.display_pane(PaneLayer::Window, pane, {});
                                        }));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    definitions = {QuestLog = root.assetJson('/interface.config:panes.QuestLog')}
    session = {hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=1}
    checkpoint = {session=session}
    manager = UiManager.new(checkpoint, definitions, session)
    manager:open('QuestLog')
  )LUA"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:update()"));
        ASSERT_TRUE(pane);
        EXPECT_FALSE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('QuestLog')"));
        EXPECT_TRUE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=2})"));
        ASSERT_TRUE(pane);
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=2,worldGeneration=2})"));
        EXPECT_FALSE(pane);
        EXPECT_EQ(errors->messages.size(), 1u);
    });

const GameTestRegistration QUEST_DIALOGS(
    "QuestDialogs", "LuaModalDecisionsReloadIdentityTemplatesAndCinema", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "quests")));
        auto writeJson = [&](String const& path,
                             Json const& json) -> std::expected<void, StarException> {
            auto text = json.print_json();
            if (!text)
                return std::unexpected(std::move(text.error()));
            return File::write_file(*text, File::relative_to(overlay, path));
        };
        // Real widgets and production Lua, with only renderer-dependent ItemGrid
        // omitted. Its native bag/capacity/tooltips are exercised in the GL client.
        JsonObject layout{
            {"panefeature", JsonObject{{"type", "panefeature"}, {"anchor", "bottomLeft"}}}};
        for (auto const& name :
             {String("marker"), String("lblQuestTitle"), String("lblQuestBody"),
              String("portraitTitle"), String("objectivePortraitTitle"), String("lblMoneyAmount")})
            layout.set(name,
                       JsonObject{{"type", "textbox"}, {"callback", "null"}, {"maxWidth", -1}});
        for (auto const& name : {String("portraitImage"), String("objectivePortraitImage"),
                                 String("imgPolaroid"), String("imgPolaroidBack")})
            layout.set(name, JsonObject{{"type", "image"}, {"file", ""}});
        for (auto const& name : {String("short"), String("portrait"), String("complete"),
                                 String("failed"), String("custom")}) {
            auto gui = layout;
            gui.set("marker", JsonObject{{"type", "textbox"},
                                         {"callback", "null"},
                                         {"maxWidth", -1},
                                         {"value", name}});
            if (name == "short") {
                gui.set("background", JsonObject{{"type", "background"}});
                gui.set("unusedMoney", JsonObject{{"type", "image"},
                                                  {"file", ""},
                                                  {"position", JsonArray{60, 700}}});
            }
            ASSERT_TRUE(writeJson("zzdialog-" + name + ".config",
                                  JsonObject{{"onShowSound", JsonArray{}}, {"paneLayout", gui}}));
        }
        ASSERT_TRUE(writeJson("quests/quests.config.patch",
                              JsonArray{JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/newQuest"},
                                                   {"value", "/zzdialog-short.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/newQuestPortrait"},
                                                   {"value", "/zzdialog-portrait.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/questComplete"},
                                                   {"value", "/zzdialog-complete.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/questFailed"},
                                                   {"value", "/zzdialog-failed.config"}}}));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function questStart() player.setProperty("zzdialogDecision", "accept") end
    function questDecline() player.setProperty("zzdialogDecision", "decline") end
    function questCancel()
      player.setProperty("zzdialogDecision", "cancel")
      if player.getProperty("zzdialogThrow", false) then error("quest decision regression") end
    end
  )LUA"),
                                     File::relative_to(overlay, "zzdialog.lua")));
        for (auto const& id :
             {String("zzdialog-failed"), String("zzdialog-complete"), String("zzdialog-offer"),
              String("zzdialog-locked"), String("zzdialog-custom"), String("zzdialog-missing"),
              String("zzdialog-malformed")}) {
            JsonObject config{{"id", id},
                              {"title", id},
                              {"text", "Offer body"},
                              {"completionText", "Completion body"},
                              {"failureText", "Failure body"},
                              {"script", "/zzdialog.lua"},
                              {"canBeAbandoned", id != "zzdialog-locked"}};
            if (id == "zzdialog-complete") {
                config.set("completionCinema", "/zzdialog-<species>-<gender>.cinematic");
                config.set("ephemeral", true);
            }
            if (id == "zzdialog-custom")
                config.set("guiConfigs", JsonObject{{"newQuest", "/zzdialog-custom.config"},
                                                    {"questComplete", "/zzdialog-custom.config"},
                                                    {"questFailed", "/zzdialog-custom.config"}});
            if (id == "zzdialog-missing")
                config.set("completionCinema", "/zzdialog-nonexistent.cinematic");
            if (id == "zzdialog-malformed")
                config.set("completionCinema", "/zzdialog-malformed.cinematic");
            ASSERT_TRUE(writeJson(id + ".questtemplate", config));
        }
        ASSERT_TRUE(writeJson("zzdialog-malformed.cinematic", JsonObject{{"panels", 7}}));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "questdialogs.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions);
        auto storedQuest = [&](String const& id, String const& templateId, String const& state,
                               bool portrait) -> std::expected<Json, StarException> {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", id},
                                                                  {"templateId", templateId},
                                                                  {"parameters", JsonObject{}}}}}});
            if (!arc)
                return std::unexpected(std::move(arc.error()));
            auto storedArc = arc->disk_store(root);
            if (!storedArc)
                return std::unexpected(std::move(storedArc.error()));
            JsonObject value{{"state", state},     {"arc", *storedArc},
                             {"arcPos", 0},        {"parameters", JsonObject{}},
                             {"money", 12345},     {"rewards", JsonArray{}},
                             {"lastUpdatedOn", 0}, {"showDialog", true}};
            if (portrait)
                value.set("portraits",
                          JsonObject{{"Objective",
                                      JsonArray{JsonObject{{"line", JsonArray{JsonArray{2, 3},
                                                                              JsonArray{7, 11}}},
                                                           {"width", 1}}}}});
            auto stored = (*versions)->make_current_versioned_json("Quest", value);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            return stored->to_json();
        };
        JsonObject initial;
        for (auto const& entry : {std::pair{String("zzdialog-failed"), String("Failed")},
                                  std::pair{String("zzdialog-complete"), String("Complete")},
                                  std::pair{String("zzdialog-offer"), String("Offer")}}) {
            auto stored =
                storedQuest(entry.first, entry.first, entry.second, entry.second == "Offer");
            ASSERT_TRUE(stored);
            initial.set(entry.first, *stored);
        }
        auto domain = (*player)->quest_manager();
        ASSERT_TRUE(domain->disk_load(JsonObject{{"quests", initial}}));
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE(domain->init(**player, **world));
        auto uninitDomain = make_scope_exit([&] { EXPECT_TRUE(domain->uninit()); });
        auto failed = domain->get_quest("zzdialog-failed");
        auto complete = domain->get_quest("zzdialog-complete");
        auto offered = domain->get_quest("zzdialog-offer");
        ASSERT_TRUE(failed && complete && offered);
        auto cinemaFile =
            "zzdialog-" + (*player)->species() + "-" +
            ((*player)->gender() == Gender::Male ? String("male") : String("female")) +
            ".cinematic";
        ASSERT_TRUE(writeJson(cinemaFile,
                              JsonObject{{"panels", JsonArray{JsonObject{
                                                        {"keyframes",
                                                         JsonArray{JsonObject{{"timecode", 0}},
                                                                   JsonObject{{"timecode", 1}}}}}}},
                                         {"audio", JsonArray{}},
                                         {"suppressInput", true}}));
        // Discover the player's resolved species/gender asset before exercising
        // native fetchJson and real Cinematic::load.
        ASSERT_TRUE(root.reload());
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot);
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks);
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks);
        auto cinematic = Cinematic::create(**context);
        ASSERT_TRUE(cinematic);
        int cinemaLoads = 0;
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> pane;
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!pane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = pane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(interface.register_callback("playCinematic",
                                                [&](Json const& json)
                                                    -> std::expected<void, StarException> {
                                                    auto loaded = (*cinematic)->load(json);
                                                    if (!loaded)
                                                        return std::unexpected(
                                                            std::move(loaded.error()));
                                                    ++cinemaLoads;
                                                    return {};
                                                }));
        ASSERT_TRUE(
            interface.register_callback("createPane",
                                        [&](String const&, Json config,
                                            String const&) -> std::expected<void, StarException> {
                                            auto created =
                                                ScriptTestPane::create(**context,
                                                                       std::move(config));
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            pane = std::move(*created);
                                            auto button = ButtonWidget::create(**context);
                                            if (!button)
                                                return std::unexpected(std::move(button.error()));
                                            if (auto added = pane->add_child("btnDecline", *button);
                                                !added)
                                                return std::unexpected(std::move(added.error()));
                                            if (auto bound = pane->set_lua_root(*luaRoot); !bound)
                                                return std::unexpected(std::move(bound.error()));
                                            if (auto bound =
                                                    pane->add_callbacks("player", *playerCallbacks);
                                                !bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return pane->add_callbacks("interface", interface);
                                        }));
        ASSERT_TRUE(
            interface.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (pane && panes.is_displayed(pane)) {
                                                auto dismissed = panes.dismiss_pane(pane);
                                                if (!dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            pane.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane)) {
                                                if (auto shown = pane->show(); !shown)
                                                    return std::unexpected(
                                                        std::move(shown.error()));
                                                return pane->resume_scripts();
                                            }
                                            return panes.display_pane(PaneLayer::ModalWindow, pane,
                                                                      {});
                                        }));
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller);
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(controller->set_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    require "/interface/asterbound/questdialogs/pending.lua"
    session = {hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=1}
    checkpoint = {session=session}
    manager = UiManager.new(checkpoint, {}, session)
  )LUA"));
        auto update = [&] {
            return controller->eval<LuaValue>("manager:update(); QuestDialogs.update(manager)");
        };
        auto text = [&](String const& name) {
            auto child = pane->fetch_child<TextBoxWidget>(name);
            EXPECT_TRUE(child && *child);
            return child && *child ? (*child)->get_text() : String{};
        };
        auto token = [&]() {
            return pane->config().query("questDialog.token").and_then(&Json::as<std::uint64_t>);
        };
        auto blocker = Pane::create(**context);
        ASSERT_TRUE(blocker);
        (*blocker)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *blocker, {}));
        ASSERT_TRUE(update());
        EXPECT_FALSE(pane);
        EXPECT_TRUE((*failed)->show_dialog());
        EXPECT_TRUE((*complete)->show_dialog());
        ASSERT_TRUE(panes.dismiss_pane(*blocker));
        auto checkResult = []<typename T>(std::expected<T, StarException> const& result,
                                          std::string_view operation,
                                          std::source_location at =
                                              std::source_location::current()) {
            return result ||
                   GameTest::check(false, std::string(operation) + ": " + result.error().what(),
                                   at);
        };
        if (!checkResult(domain->preview_dialog(*offered, "complete"),
                         "queue the completion preview") ||
            !checkResult(domain->preview_dialog(*offered, "failed"), "queue the failure preview"))
            return;
        auto priorityResult = controller->eval<bool>(R"LUA(
      local priority = {}
      priority[4], priority[3], priority[2], priority[1] = "preview", "failed", "offer", "offer"
      local offer = player.nextQuestDialog(priority)
      assert(offer and offer.kind == "offer" and not offer.preview, "offer wins in numerical Lua priority order")
      assert(offer.token == player.pendingQuestDialog("offer").token, "legacy offer polling reuses the token")
      local completion = player.nextQuestDialog({"complete", "failed", "offer"})
      assert(completion and completion.kind == "complete" and not completion.preview, "completion wins in a different order")
      assert(completion.token == player.pendingQuestDialog("complete").token, "legacy completion polling reuses the token")

      local preview = player.nextQuestDialog({"preview", "offer"})
      assert(preview and preview.kind == "complete" and preview.preview, "first queued preview wins")
      assert(preview.token == player.pendingQuestDialog("preview").token, "legacy preview polling reuses the token")
      assert(player.acknowledgeQuestDialog(preview.token), "acknowledge the first preview")
      assert(player.questDialogValid(preview.token), "acknowledged preview remains valid")
      local nextPreview = player.nextQuestDialog({"preview"})
      assert(nextPreview and nextPreview.kind == "failed" and nextPreview.preview, "acknowledged preview no longer wins")
      assert(player.finishQuestDialog(preview.token, "close"), "close the first preview")
      assert(player.finishQuestDialog(nextPreview.token, "close"), "close the second preview")
      assert(player.nextQuestDialog({"preview"}) == nil, "preview-only poll does not fall back to offers")
      assert(player.nextQuestDialog({}) == nil, "an empty priority has no result")
      assert(not pcall(player.nextQuestDialog, {"offer", "invalid"}), "unknown kinds fail even after a viable one")
      return true
    )LUA");
        if (!checkResult(priorityResult, "poll dialogs with explicit Lua priorities") ||
            !fixture.check((*offered)->state() == QuestState::Offer,
                           "polling and previews leave the offer pending") ||
            !fixture.check((*failed)->show_dialog(), "polling leaves the failure dialog pending") ||
            !fixture.check((*complete)->show_dialog(),
                           "polling leaves the completion dialog pending"))
            return;
        ASSERT_TRUE(update());
        ASSERT_TRUE(pane);
        EXPECT_EQ(text("marker"), String("failed"));
        EXPECT_EQ(text("lblQuestBody"), String("Failure body"));
        EXPECT_FALSE((*failed)->show_dialog());
        EXPECT_TRUE((*complete)->show_dialog());
        auto failurePane = pane;
        ASSERT_TRUE(update());
        EXPECT_EQ(pane, failurePane);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("complete"));
        EXPECT_EQ(text("lblMoneyAmount"), String("12345"));
        EXPECT_FALSE((*complete)->show_dialog());
        // Acknowledgment can remove an ephemeral quest without invalidating its
        // captured completion transaction.
        auto completionToken = token();
        ASSERT_TRUE(completionToken);
        ASSERT_TRUE(domain->update(0));
        EXPECT_FALSE(domain->has_quest("zzdialog-complete"));
        if (!checkResult(controller->eval<bool>(R"LUA(
      local pending = player.nextQuestDialog({"complete", "offer"})
      assert(pending and pending.kind == "offer", "an acknowledged ephemeral lease is not polled again")
      return true
    )LUA"),
                         "poll after the ephemeral quest retires"))
            return;
        EXPECT_TRUE(domain->dialog_valid(*completionToken));
        auto resolved = domain->dialog_cinema(*completionToken);
        ASSERT_TRUE(resolved) << resolved.error().what();
        EXPECT_EQ(resolved->get<bool>("suppressInput"), true);
        ASSERT_TRUE(pane->call("close"));
        EXPECT_TRUE((*cinematic)->suppress_input());
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(pane->call("btnAccept"));
        EXPECT_EQ(cinemaLoads, 1);
        (*cinematic)->set_time(2);
        EXPECT_FALSE((*cinematic)->suppress_input());
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("portrait"));
        auto offerToken = token();
        ASSERT_TRUE(offerToken);
        auto repeatView = domain->pending_dialog("offer");
        ASSERT_TRUE(repeatView);
        EXPECT_EQ(repeatView->get<std::uint64_t>("token"), *offerToken);
        auto objective = pane->fetch_child<ImageWidget>("objectivePortraitImage");
        ASSERT_TRUE(objective && *objective);
        EXPECT_NE((*objective)->size(), Vec2I{});
        // This is the generic centralized capability-retirement primitive, not a
        // dialog-specific reload path. Native display membership survives it.
        ASSERT_TRUE(pane->stop_scripts());
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('QuestDialog')"));
        ASSERT_TRUE(pane->tick(0));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(0));
        EXPECT_TRUE(domain->dialog_valid(*offerToken));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        auto shown = pane->evaluate("return storage.shown and not storage.finished");
        ASSERT_TRUE(shown && *shown);
        EXPECT_EQ(**shown, Json(true));
        ASSERT_TRUE(pane->call("btnAccept"));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*offered)->state(), QuestState::Active);
        auto duplicate = domain->finish_dialog(*offerToken, "cancel");
        ASSERT_TRUE(duplicate);
        EXPECT_FALSE(*duplicate);
        auto decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("accept"));

        auto replace = [&](String const& templateId, String const& state,
                           bool portrait = false) -> std::expected<void, StarException> {
            auto stored = storedQuest("zzdialog-reused", templateId, state, portrait);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            auto loaded =
                domain->disk_load(JsonObject{{"quests", JsonObject{{"zzdialog-reused", *stored}}}});
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            return domain->init(**player, **world);
        };
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("short"));
        // Native QuestPane centers the background bounds, ignoring parked controls.
        // Empty background art keeps this regression genuinely renderer-independent.
        EXPECT_EQ(pane->size(), Vec2I{});
        auto unusedMoney = pane->fetch_child<ImageWidget>("unusedMoney");
        ASSERT_TRUE(unusedMoney && *unusedMoney);
        EXPECT_EQ((*unusedMoney)->relative_position(), (Vec2I{60, 700}));
        auto stale = token();
        ASSERT_TRUE(stale);
        auto oldQuest = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(oldQuest);
        auto lockedStore = storedQuest("zzdialog-reused", "zzdialog-locked", "Offer", false);
        ASSERT_TRUE(lockedStore);
        auto locked = Quest::disk_load(root, *lockedStore);
        ASSERT_TRUE(locked);
        ASSERT_TRUE(domain->offer(*locked));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        auto replacement = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(replacement);
        EXPECT_EQ((*replacement)->state(), QuestState::Offer);
        EXPECT_EQ((*oldQuest)->state(), QuestState::Offer);
        EXPECT_FALSE(domain->dialog_valid(*stale));
        ASSERT_TRUE(update());
        auto declineButton = pane->fetch_child<ButtonWidget>("btnDecline");
        ASSERT_TRUE(declineButton && *declineButton);
        EXPECT_EQ(pane->config().query("questDialog.canDecline"), Json(false));
        ASSERT_TRUE(pane->call("btnDecline"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*replacement)->state(), QuestState::New);
        decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("cancel"));
        ASSERT_TRUE(replace("zzdialog-custom", "Offer"));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("custom"));
        ASSERT_TRUE(pane->call("btnDecline"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("decline"));
        // The same allocation returning to Offer is a new decision, not a revival
        // of an old response merely because its ID and current state match.
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        auto priorOffer = token();
        ASSERT_TRUE(priorOffer);
        auto reoffered = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(reoffered);
        ASSERT_TRUE((*reoffered)->cancel_offer());
        ASSERT_TRUE((*reoffered)->offer());
        EXPECT_EQ((*reoffered)->state(), QuestState::Offer);
        EXPECT_FALSE(domain->dialog_valid(*priorOffer));
        ASSERT_TRUE(pane->call("btnAccept"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*reoffered)->state(), QuestState::Offer);
        ASSERT_TRUE(update());
        auto renewedOffer = token();
        ASSERT_TRUE(renewedOffer);
        EXPECT_NE(*renewedOffer, *priorOffer);
        ASSERT_TRUE(pane->call("btnAccept"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*reoffered)->state(), QuestState::Active);
        for (auto const& state : {String("Complete"), String("Failed")}) {
            ASSERT_TRUE(replace("zzdialog-custom", state));
            ASSERT_TRUE(update());
            EXPECT_EQ(text("marker"), String("custom"));
            EXPECT_EQ(text("lblQuestBody"),
                      state == "Complete" ? String("Completion body") : String("Failure body"));
            ASSERT_TRUE(panes.dismiss_pane(pane));
        }
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        auto expired = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(expired);
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=2})"));
        EXPECT_FALSE(pane);
        EXPECT_EQ((*expired)->state(), QuestState::New);
        ASSERT_TRUE(replace("zzdialog-complete", "Complete"));
        ASSERT_TRUE(update());
        auto escapedToken = token();
        ASSERT_TRUE(escapedToken);
        auto escaped = pane->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(escaped && *escaped);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_FALSE(domain->dialog_valid(*escapedToken));
        EXPECT_EQ(cinemaLoads, 1);
        // Admin previews use the same real Lua layouts but cannot mutate a quest,
        // acknowledge a player's quest, or run its completion cinema.
        for (auto const& kind : {String("offer"), String("complete"), String("failed")}) {
            auto previewStore = storedQuest("zzdialog-preview", "zzdialog-custom", "Offer", false);
            ASSERT_TRUE(previewStore);
            auto preview = Quest::disk_load(root, *previewStore);
            ASSERT_TRUE(preview);
            ASSERT_TRUE(domain->preview_dialog(*preview, kind));
            ASSERT_TRUE(update());
            EXPECT_EQ(text("marker"), String("custom"));
            ASSERT_TRUE(pane->call("btnAccept"));
            ASSERT_TRUE(panes.dismiss_pane(pane));
            EXPECT_EQ((*preview)->state(), QuestState::Offer);
            EXPECT_EQ(cinemaLoads, 1);
        }
        EXPECT_FALSE(domain->pending_dialog("invalid"));
        EXPECT_FALSE(domain->finish_dialog(0, "invalid"));

        // Generic dismissal never executes cinema; explicit close propagates both
        // asset-fetch and native Cinematic::load failures without dismissing.
        ASSERT_TRUE(replace("zzdialog-missing", "Complete"));
        ASSERT_TRUE(update());
        auto missingToken = token();
        ASSERT_TRUE(missingToken);
        EXPECT_FALSE(domain->dialog_cinema(*missingToken));
        auto closeError = pane->evaluate("local ok = pcall(close); return ok");
        ASSERT_TRUE(closeError && *closeError);
        EXPECT_EQ(**closeError, Json(false));
        EXPECT_TRUE(pane->is_displayed());
        EXPECT_TRUE(domain->dialog_valid(*missingToken));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(replace("zzdialog-malformed", "Complete"));
        ASSERT_TRUE(update());
        closeError = pane->evaluate("local ok = pcall(btnAccept); return ok");
        ASSERT_TRUE(closeError && *closeError);
        EXPECT_EQ(**closeError, Json(false));
        EXPECT_TRUE(pane->is_displayed());
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        auto errorView = domain->pending_dialog("offer");
        ASSERT_TRUE(errorView);
        auto errorToken = errorView->get<std::uint64_t>("token");
        ASSERT_TRUE(errorToken);
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', true)"));
        // A failed quest hook is isolated; the dialog decision and cleanup complete.
        ASSERT_TRUE(controller->eval<LuaValue>(
            Star::format("player.finishQuestDialog({},'cancel')", *errorToken)));
        EXPECT_FALSE(domain->dialog_valid(*errorToken));
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', false)"));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:shutdown()"));
    });

const GameTestRegistration PLANET_TEXT_PRESENTATION(
    "LuaPlanetText", "NativeTimerDomainAndPersistentSessionPresentation", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto patchPath = File::relative_to(overlay, "interface.config.patch");
        auto writeStyle = [&](float duration, float fade) -> std::expected<void, StarException> {
            auto json = Json(JsonObject{{"planetNameTime", duration},
                                        {"planetNameFadeTime", fade},
                                        {"planetNameFormatString", "[<worldName>] <worldName>"},
                                        {"planetTextOffset", JsonArray{-7, 121}},
                                        {"planetTextStyle",
                                         JsonObject{{"fontSize", 24},
                                                    {"shadow", "red"},
                                                    {"backDirectives", "border=1;000;000"},
                                                    {"color", "blue"}}}})
                            .repr();
            if (!json)
                return std::unexpected(std::move(json.error()));
            return File::write_file(*json, patchPath);
        };
        ASSERT_TRUE(writeStyle(0.7f, 0.3f));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "planettext.config");
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context);
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto available = MainInterface::pane_id_available("PlanetText");
        ASSERT_TRUE(available);
        EXPECT_TRUE(*available);
        auto config = (*assets)->json("/interface/asterbound/planettext/planettext.config");
        ASSERT_TRUE(config);
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig);
        // Real LabelWidget construction requires renderInit, even for an empty
        // string. Use a real native TextBox for text/visibility policy, not a mock
        // renderer or callback echo. Label metrics/style pixels are a GUI gate.
        paneConfig->set("gui", JsonObject{});
        auto createdPane = ScriptTestPane::create(**context, Json(*paneConfig));
        ASSERT_TRUE(createdPane);
        auto pane = *createdPane;
        pane->set_anchor(PaneAnchor::Center);
        auto text = text_editor(**context, "");
        ASSERT_TRUE(text);
        (*text)->set_max_width(-1);
        ASSERT_TRUE(pane->add_child("planetText", *text));
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks);
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(pane->add_callbacks("root", *rootCallbacks));
        auto cinematic = Cinematic::create(**context);
        ASSERT_TRUE(cinematic);
        // Cinematic uses a real clock. Keep it active through expensive Root reloads;
        // each transition below stops it explicitly instead of racing a one-second end.
        auto startCinema = [&] {
            return (*cinematic)
                ->load(
                    JsonObject{{"panels",
                                JsonArray{JsonObject{
                                    {"keyframes",
                                     JsonArray{JsonObject{{"timecode", 0}},
                                               JsonObject{{"timecode",
                                                           std::numeric_limits<float>::max()}}}}}}},
                               {"audio", JsonArray{}}});
        };
        bool hasPlayer = true, worldAvailable = true;
        float scale = 1.25f;
        LuaCallbacks interface;
        ASSERT_TRUE(interface.register_callback("session", [&] {
            return JsonObject{{"hasPlayer", hasPlayer}, {"inWorld", worldAvailable}};
        }));
        ASSERT_TRUE(interface.register_callback("cinematicActive",
                                                [&] { return !(*cinematic)->completed(); }));
        ASSERT_TRUE(interface.register_callback("scale", [&] { return scale; }));
        ASSERT_TRUE(pane->add_callbacks("interface", interface));

        // Stored native templates let the name query read the exact domain name,
        // including tag-like characters, without generating/serializing a planet.
        auto blankTemplate = WorldTemplate::create(root, Vec2U{2048, 2048});
        ASSERT_TRUE(blankTemplate);
        auto storedTemplate = (*blankTemplate)->store();
        ASSERT_TRUE(storedTemplate);
        auto namedTemplate = [&](String const& name)
            -> std::expected<std::shared_ptr<WorldTemplate>, StarException> {
            auto celestial =
                CelestialParameters::create(root, CelestialCoordinate{}, 1, name, JsonObject{});
            if (!celestial)
                return std::unexpected(std::move(celestial.error()));
            auto storedCelestial = celestial->disk_store();
            if (!storedCelestial)
                return std::unexpected(std::move(storedCelestial.error()));
            auto stored = storedTemplate->set("celestialParameters", *storedCelestial);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            return WorldTemplate::create(root, *stored);
        };
        auto templateA = namedTemplate("A <worldName> 中");
        auto templateB = namedTemplate("B");
        ASSERT_TRUE(templateA && templateB);
        auto makeWorld = [&](std::shared_ptr<WorldTemplate> worldTemplate)
            -> std::expected<std::shared_ptr<WorldServer>, StarException> {
            auto storage = File::ephemeral_file(root.random());
            if (!storage)
                return std::unexpected(std::move(storage.error()));
            return WorldServer::create(root, std::move(worldTemplate), std::move(*storage));
        };
        auto worldA = makeWorld(*templateA);
        auto worldB = makeWorld(*templateB);
        auto emptyWorld = makeWorld(*blankTemplate);
        ASSERT_TRUE(worldA && worldB && emptyWorld);
        auto closeWorlds = make_scope_exit([&] {
            if ((*player)->in_world())
                EXPECT_TRUE((*player)->uninit());
            EXPECT_TRUE((*worldA)->close());
            EXPECT_TRUE((*worldB)->close());
            EXPECT_TRUE((*emptyWorld)->close());
        });
        auto bindWorld = [&](WorldServer& world) -> std::expected<void, StarException> {
            auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), world);
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            auto removed = pane->remove_callbacks("world");
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            return pane->add_callbacks("world", *callbacks);
        };
        ASSERT_TRUE(bindWorld(**worldA));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Hud, pane, {}));
        EXPECT_EQ(pane->size(), (Vec2I{0, 0}));
        EXPECT_FALSE(pane->interactive());
        EXPECT_FALSE(pane->visibility());
        auto publicCallbacks = pane->make_pane_callbacks();
        ASSERT_TRUE(publicCallbacks);
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe);
        ASSERT_TRUE(probe->set_callbacks("planet", *publicCallbacks));
        ASSERT_TRUE(probe->eval<LuaValue>("cached = planet.toWidget()"));

        GameTimer expected(0.7f);
        float fade = 0.3f;
        auto activePlayer = *player;
        auto checkStep = [&](ScriptTestPane& subject, GameTimer& expected, float fade,
                             float dt) -> testing::AssertionResult {
            bool ready = false;
            if ((*cinematic)->completed())
                ready = expected.tick(dt);
            else if (!hasPlayer || !activePlayer->in_world())
                expected.reset();
            auto ticked = subject.tick(dt);
            if (!ticked)
                return testing::AssertionFailure() << ticked.error().what();
            auto timer = subject.evaluate("return storage.timer");
            if (!timer)
                return testing::AssertionFailure() << timer.error().what();
            if (!*timer)
                return testing::AssertionFailure() << "Missing planet countdown";
            auto timerValue = (**timer).as<float>();
            if (!timerValue)
                return testing::AssertionFailure() << timerValue.error().what();
            if (*timerValue != expected.remaining)
                return testing::AssertionFailure()
                       << "Countdown: " << *timerValue << " != " << expected.remaining;
            if ((*cinematic)->completed() && !ready) {
                float alpha = expected.remaining < fade ? expected.remaining / fade : 1.0f;
                auto actual = subject.evaluate("return storage.alpha");
                if (!actual)
                    return testing::AssertionFailure() << actual.error().what();
                if (!*actual)
                    return testing::AssertionFailure() << "Missing planet alpha";
                auto actualAlpha = (**actual).as<float>();
                if (!actualAlpha)
                    return testing::AssertionFailure() << actualAlpha.error().what();
                if (*actualAlpha != alpha)
                    return testing::AssertionFailure()
                           << "Alpha: " << *actualAlpha << " != " << alpha;
            }
            return testing::AssertionSuccess();
        };
        auto step = [&](float dt) { return checkStep(*pane, expected, fade, dt); };
        ASSERT_TRUE(startCinema());
        ASSERT_TRUE(step(0.4f));  // Off-world cinematic resets, without advancing.
        EXPECT_FALSE(pane->visibility());
        ASSERT_TRUE((*player)->init(**worldA, 1, EntityMode::Slave));
        ASSERT_TRUE(step(0.2f));  // In-world cinematic pauses; no show or color change.
        EXPECT_FALSE(pane->visibility());
        (*cinematic)->stop();
        ASSERT_TRUE(step(0.1f));
        EXPECT_TRUE(pane->visibility());
        EXPECT_EQ((*text)->get_text(), String("[A <worldName> 中] A <worldName> 中"));
        EXPECT_EQ(pane->relative_position(), (Vec2I{-7, 121} * (2.f / scale)));
        ASSERT_TRUE(startCinema());
        ASSERT_TRUE(step(2.0f));  // An in-world cinematic does not expire an already visible name.
        EXPECT_TRUE(pane->visibility());
        (*cinematic)->stop();
        ASSERT_TRUE(bindWorld(**worldB));  // Animation-free world change does not reset.
        scale = 3.0f;
        ASSERT_TRUE(step(0.1f));
        EXPECT_EQ((*text)->get_text(), String("[B] B"));
        EXPECT_EQ(pane->relative_position(), (Vec2I{-7, 121} * (2.f / scale)));
        ASSERT_TRUE(bindWorld(**emptyWorld));
        ASSERT_TRUE(step(0.1f));  // Empty name retains old displayed text.
        EXPECT_TRUE(pane->visibility());
        EXPECT_EQ((*text)->get_text(), String("[B] B"));
        worldAvailable = false;  // No world capability/template, actor still present.
        ASSERT_TRUE(pane->remove_callbacks("world"));
        ASSERT_TRUE(pane->add_callbacks("world", LuaCallbacks{}));
        ASSERT_TRUE(step(0.1f));
        EXPECT_TRUE(pane->visibility());
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(step(0.01f));  // Reload preserves timer/text/handle, no init-time tick.
        EXPECT_EQ((*text)->get_text(), String("[B] B"));
        ASSERT_TRUE(pane->stop_scripts());
        auto replacement = (*factory)->create();
        ASSERT_TRUE(replacement);
        auto replacementCallbacks = lua_bindings::make_player_callbacks(root, **replacement);
        ASSERT_TRUE(replacementCallbacks);
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *replacementCallbacks));
        activePlayer = *replacement;
        ASSERT_TRUE(pane->resume_scripts());
        ASSERT_TRUE(step(0.01f));  // Off-world without a cinematic continues, never resets.
        EXPECT_TRUE(pane->visibility());
        ASSERT_TRUE(step(1.0f));
        EXPECT_FALSE(pane->visibility());
        ASSERT_TRUE(startCinema());
        ASSERT_TRUE(step(0.1f));  // Replacement actor is off-world: reset and hide.
        ASSERT_TRUE(pane->stop_scripts());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        activePlayer = *player;
        ASSERT_TRUE(pane->resume_scripts());
        worldAvailable = true;
        ASSERT_TRUE(bindWorld(**worldA));
        (*cinematic)->stop();
        ASSERT_TRUE(step(0.1f));
        EXPECT_TRUE(pane->visibility());
        auto retained =
            probe->eval<Json>("return {planet.isDisplayed(), cached.getText('planetText')}");
        ASSERT_TRUE(retained);
        EXPECT_EQ(*retained, (Json(JsonArray{true, "[A <worldName> 中] A <worldName> 中"})));
        EXPECT_EQ(pane->fetch_child<TextBoxWidget>("planetText")->get(), text->get());

        // Cover all signed duration/dt and fade boundaries in fresh consumers of the
        // real asset script. Only duration/fade configuration inputs are injected;
        // countdown/alpha are computed by Lua and applied to native pane/widgets.
        ASSERT_TRUE((*player)->uninit());
        for (auto [duration, fadeTime] :
             {std::pair{0.0f, 0.0f}, std::pair{-0.5f, 0.3f}, std::pair{0.7f, 0.0f},
              std::pair{0.7f, -0.2f}, std::pair{0.7f, 1.3f}}) {
            SCOPED_TRACE(Star::format("duration={}, fade={}", duration, fadeTime));
            auto boundaryPane = ScriptTestPane::create(**context, Json(*paneConfig));
            ASSERT_TRUE(boundaryPane) << boundaryPane.error().what();
            auto boundaryText = text_editor(**context, "");
            ASSERT_TRUE(boundaryText) << boundaryText.error().what();
            ASSERT_TRUE((*boundaryPane)->add_child("planetText", *boundaryText));
            ASSERT_TRUE((*boundaryPane)->set_lua_root(*luaRoot));
            LuaCallbacks styleInputs;
            ASSERT_TRUE(
                styleInputs.register_callback("assetJson",
                                              [&](String const& path)
                                                  -> std::expected<Json, StarException> {
                                                  if (path == "/interface.config:planetNameTime")
                                                      return Json(duration);
                                                  if (path ==
                                                      "/interface.config:planetNameFadeTime")
                                                      return Json(fadeTime);
                                                  return (*assets)->json(path);
                                              }));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("root", std::move(styleInputs)));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("player", *playerCallbacks));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("interface", interface));
            ASSERT_TRUE((*boundaryPane)->displayed());
            GameTimer boundaryTimer(duration);
            ASSERT_TRUE(startCinema());
            ASSERT_TRUE(checkStep(**boundaryPane, boundaryTimer, fadeTime, 0.0f));
            (*cinematic)->stop();
            for (float dt : {0.0f, -0.1f, 0.1f, 0.2f, 1.0f}) {
                SCOPED_TRACE(dt);
                ASSERT_TRUE(checkStep(**boundaryPane, boundaryTimer, fadeTime, dt));
            }
            ASSERT_TRUE((*boundaryPane)->dismissed());
        }

        // One representative still exercises changed assets through Root reload and
        // the original retained pane; the earlier in-motion reload remains separate.
        ASSERT_TRUE(writeStyle(0.7f, 0.0f));
        ASSERT_TRUE(root.reload());
        expected = GameTimer(0.7f);
        fade = 0.0f;
        ASSERT_TRUE(startCinema());
        ASSERT_TRUE(step(0.0f));
        (*cinematic)->stop();
        for (float dt : {0.0f, -0.1f, 0.1f, 0.2f, 1.0f})
            ASSERT_TRUE(step(dt));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration NOTIFICATION_PRESENTATION(
    "LuaNotifications", "OverflowEvictsOldestAndPickupIdentitySurvivesReload",
    [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/interface/asterbound/notifications/notifications.config");
        ASSERT_TRUE(config);
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        auto created = ScriptTestPane::create(**context, *config);
        ASSERT_TRUE(created);
        auto pane = *created;
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        auto rootCallbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(pane->add_callbacks("root", *rootCallbacks));
        WorldCamera camera;
        camera.set_screen_size({800, 600});
        auto cameraCallbacks = lua_bindings::make_camera_callbacks(fixture.root(), camera);
        ASSERT_TRUE(cameraCallbacks);
        ASSERT_TRUE(pane->add_callbacks("camera", *cameraCallbacks));
        // Queue/storage behavior only: real Canvas commands, no renderer or drawing claims.
        LuaCallbacks interface;
        ASSERT_TRUE(interface.register_callback("scale", [] { return 1.25f; }));
        ASSERT_TRUE(pane->add_callbacks("interface", interface));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Background, pane, {}));

        ASSERT_TRUE(pane->call("push", {JsonObject{{"text", "expires"}, {"cooldown", 0.5}}}));
        ASSERT_TRUE(pane->tick(0.5f));
        auto zero = pane->evaluate("return {#storage.messages, storage.messages[1].cooldown}");
        ASSERT_TRUE(zero && *zero);
        EXPECT_EQ(**zero, (JsonArray{1, 0}));
        ASSERT_TRUE(pane->tick(0.125f));
        auto expired = pane->evaluate("return #storage.messages");
        ASSERT_TRUE(expired && *expired);
        EXPECT_EQ(**expired, Json(0));

        auto maximum = (*assets)->json("/interface.config:maxMessageCount");
        ASSERT_TRUE(maximum);
        auto capacity = maximum->as<std::uint64_t>();
        ASSERT_TRUE(capacity);
        ASSERT_TRUE(pane->evaluate(
            Star::format("for index=1,{} do push({{text=tostring(index),cooldown=100}}) end",
                         *capacity + 3)));
        for (unsigned i = 0; i < 3; ++i)
            ASSERT_TRUE(pane->tick(0.125f));
        auto overflow = pane->evaluate(R"LUA(
    local remaining = jarray()
    for _, message in ipairs(storage.messages) do
      if not message.overflow then remaining[#remaining + 1] = message.text end
    end
    return {#storage.messages, storage.overflowCount, remaining}
  )LUA");
        ASSERT_TRUE(overflow && *overflow);
        JsonArray remaining;
        for (unsigned i = 4; i <= *capacity + 3; ++i)
            remaining.push_back(Star::format("{}", i));
        EXPECT_EQ(**overflow, (JsonArray{*capacity + 1, 3, remaining}));
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(pane->tick(0));
        auto restored = pane->evaluate(
            "return {#storage.messages, storage.overflowCount, storage.messages[1].overflow}");
        ASSERT_TRUE(restored && *restored);
        EXPECT_EQ(**restored, (JsonArray{*capacity + 1, 3, true}));
        ASSERT_TRUE(pane->tick(1000));
        ASSERT_TRUE(pane->tick(0));

        auto pickup = [&](int variant, int count) {
            return pane->call("pickup",
                              {JsonObject{{"name", "石块"},
                                          {"count", count},
                                          {"descriptor",
                                           JsonObject{{"name", "cobblestonematerial"},
                                                      {"count", 1},
                                                      {"parameters",
                                                       JsonObject{{"variant", variant}}}}}}});
        };
        ASSERT_TRUE(pickup(1, 2));
        ASSERT_TRUE(pickup(1, 3));
        ASSERT_TRUE(pickup(2, 7));
        auto merged = pane->evaluate(
            "return {#storage.messages,storage.messages[1].count,storage.messages[2].count}");
        ASSERT_TRUE(merged && *merged);
        EXPECT_EQ(**merged, (JsonArray{2, 5, 7}));
        ASSERT_TRUE(pane->tick(1000));
        ASSERT_TRUE(pickup(1, 2));
        auto renewed = pane->evaluate("return {#storage.messages,storage.messages[1].count}");
        ASSERT_TRUE(renewed && *renewed);
        EXPECT_EQ(**renewed, (JsonArray{1, 2}));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration MAINBAR_GEOMETRY(
    "LuaMainBar", "PhysicalPolygonTransformsPreserveNativeBoundaryRules", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/interface.config:mainBar");
        ASSERT_TRUE(config);
        auto sizeJson = config->get("size");
        ASSERT_TRUE(sizeJson);
        auto barSize = sizeJson->as<Vec2I>();
        ASSERT_TRUE(barSize);
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot);
        auto script = (*luaRoot)->create_context("/interface/asterbound/mainbar/geometry.lua");
        ASSERT_TRUE(script);
        auto callbacks = lua_bindings::make_root_callbacks(fixture.root());
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(script->set_callbacks("root", *callbacks));
        for (Vec2U screen : {Vec2U{800, 600}, Vec2U{801, 601}}) {
            for (float scale : {1.0f, 1.25f, 3.0f}) {
                auto layout = script->eval<Json>(
                    Star::format("layout=mainbarPresentation.layout(root.assetJson('/"
                                 "interface.config:mainBar'), {{{},{}}}, {}); return layout",
                                 screen[0], screen[1], scale));
                ASSERT_TRUE(layout) << layout.error().what();
                Vec2F origin = Vec2F(screen) - Vec2F(*barSize) * scale;
                for (String const& name :
                     StringList{"inventory", "craft", "codex", "deploy", "beam", "questLog",
                                "mmUpgrade", "collections"}) {
                    SCOPED_TRACE(
                        Star::format("{} {}x{} scale{}", name, screen[0], screen[1], scale));
                    auto button = config->get(name);
                    ASSERT_TRUE(button);
                    auto polygonJson = button->get("poly");
                    ASSERT_TRUE(polygonJson);
                    auto original = polygonJson->as<PolyI>();
                    ASSERT_TRUE(original);
                    PolyF polygon(*original);
                    polygon.translate(origin);
                    polygon.scale(scale, origin);
                    auto bounds = polygon.bounding_box();
                    for (Vec2F point : {bounds.center(), bounds.min(), bounds.max(),
                                        Vec2F{bounds.x_min(), bounds.center().y()},
                                        Vec2F{bounds.x_max(), bounds.center().y()},
                                        Vec2F{bounds.center().x(), bounds.y_min()},
                                        Vec2F{bounds.center().x(), bounds.y_max()},
                                        Vec2F{bounds.x_min() - 0.25f, bounds.center().y()},
                                        Vec2F{bounds.x_max() + 0.25f, bounds.center().y()}}) {
                        auto hit = script->eval<bool>(
                            Star::format("return mainbarPresentation.contains(layout.polygons.{}, "
                                         "{{{},{}}})",
                                         name, point[0], point[1]));
                        ASSERT_TRUE(hit) << hit.error().what();
                        EXPECT_EQ(*hit, polygon.contains(point));
                    }
                }
            }
        }
    });

const GameTestRegistration PANE_LAYER_DISMISS(
    "PaneManager", "LayerDismissKeepsReplacementAndHiddenMembers", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        PaneManager manager(**context);
        auto first = Pane::create(**context);
        auto second = Pane::create(**context);
        ASSERT_TRUE(first && second);
        (*first)->set_anchor(PaneAnchor::BottomLeft);
        (*second)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *first));
        ASSERT_TRUE((*first)->hide());
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *second, [&](auto const&) {
            return manager.dismiss_pane(*first).and_then(
                [&] { return manager.display_pane(PaneLayer::Window, *first); });
        }));
        ASSERT_TRUE(manager.dismiss_all_panes({}));
        EXPECT_EQ(manager.get_all_panes().size(), 2u);
        ASSERT_TRUE(manager.dismiss_all_panes({PaneLayer::Window}));
        EXPECT_TRUE(manager.has_pane({PaneLayer::ModalWindow, PaneLayer::Window}));
        EXPECT_EQ(manager.top_pane(), *first);
        EXPECT_EQ(manager.dismiss_if_displayed(*second), false);
        EXPECT_EQ(manager.dismiss_if_displayed(*first), true);
        EXPECT_FALSE(manager.has_pane({PaneLayer::Window}));
    });

const GameTestRegistration PANE_LOOP_LIFETIME(
    "PaneAudio", "DismissStopsInfiniteLoopsButLeavesOneShots", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto config = root.configuration();
        ASSERT_TRUE(config) << config.error().what();
        auto bindingsBefore = (*config)->get("bindings");
        ASSERT_TRUE(bindingsBefore) << bindingsBefore.error().what();
        ASSERT_TRUE((*config)->set("bindings", JsonObject{}));
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("bindings", *bindingsBefore)); });
        auto mixer = std::make_shared<Mixer>(root.logger(), 44100, 2);
        auto gui = GuiContext::create(root, mixer, {});
        ASSERT_TRUE(gui) << gui.error().what();
        auto pane = Pane::create(**gui);
        ASSERT_TRUE(pane);
        auto bindings = (*pane)->make_pane_callbacks();
        ASSERT_TRUE(bindings);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua);
        ASSERT_TRUE(lua->set_callbacks("pane", *bindings));
        ASSERT_TRUE((*pane)->displayed());
        auto played = lua->eval<bool>(R"LUA(
            local path = "/sfx/interface/voice_on.ogg"
            local sound = pane.toWidget().playSound(path)
            sound:setPosition({3, 7})
            assert(sound:position()[2] == 7)
            pane.playSound(path, -1)
            pane.playSound(path, -1)
            assert(not pane.stopAllSounds("/different"))
            assert(pane.stopAllSounds(path))
            assert(not pane.stopAllSounds(path))
            pane.playSound(path, -1)
            pane.playSound(path)
            return true
        )LUA");
        ASSERT_TRUE(played) << played.error().what();
        ASSERT_TRUE((*pane)->dismissed());
        auto remaining =
            lua->eval<bool>("return pane.stopAllSounds() and not pane.stopAllSounds()");
        ASSERT_TRUE(remaining) << remaining.error().what();
        EXPECT_TRUE(*remaining);
        ASSERT_TRUE((*pane)->displayed());
        ASSERT_TRUE(
            lua->eval<bool>("pane.playSound('/sfx/interface/voice_on.ogg', -1); return true"));
        ASSERT_TRUE((*pane)->dismissed());
        auto stopped = lua->eval<bool>("return pane.stopAllSounds()");
        ASSERT_TRUE(stopped) << stopped.error().what();
        EXPECT_FALSE(*stopped);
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
