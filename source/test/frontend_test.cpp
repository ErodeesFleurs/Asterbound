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
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.set;
import star.string;
import star.root;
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
import star.main_interface;
import star.assets;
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
import star.drawable;
import star.cinematic;
import star.interface_cursor;
import star.world_server;
import star.casting;
import star.vertical_layout;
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
import star.poly;
import star.json_extra;
import star.main_thread_dispatcher;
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
import star.text_painter;
import star.renderer;

import star.audio;
import star.buffer;
import star.byte_array;
import star.main_mixer;
import star.mixer;
#if defined(__linux__)
#include <SDL3/SDL.h>
#include "StarTestDisplay.hpp"
import star.ai_database;
import star.ai_interface;
import star.container_interface;
import star.container_object;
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
import star.label_widget;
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
import star.portrait_widget;
import star.armors;
import star.item_tooltip;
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
    constexpr std::string_view lf = "#version 140\nvoid main() {\n  gl_Position = vec4(0.0);\n}\n";
    constexpr std::string_view crlf =
        "#version 140\r\nvoid main() {\r\n  gl_Position = vec4(0.0);\r\n}\r\n";
    constexpr std::string_view mixed =
        "#version 140\r\nvoid main() {\n  gl_Position = vec4(0.0);\r\n}\n";
    EXPECT_EQ(legacyShaderSourceFingerprint(lf), legacyShaderSourceFingerprint(crlf));
    EXPECT_EQ(legacyShaderSourceFingerprint(lf), legacyShaderSourceFingerprint(mixed));
    // Existing LF guards retain the standard FNV-1a-64 encoding.
    EXPECT_EQ(legacyShaderSourceFingerprint("hello"), 0xa430d84680aabd0bull);
}

TEST(RendererShaderGuard, StillDetectsSourceChanges) {
    constexpr std::string_view original = "void main() { gl_Position = vec4(0.0); }\n";
    EXPECT_NE(legacyShaderSourceFingerprint(original),
              legacyShaderSourceFingerprint("void main() { gl_Position = vec4(1.0); }\r\n"));
    EXPECT_NE(legacyShaderSourceFingerprint("a\nb"), legacyShaderSourceFingerprint("ab"));
    EXPECT_NE(legacyShaderSourceFingerprint("a\rb"), legacyShaderSourceFingerprint("ab"));
    EXPECT_NE(legacyShaderSourceFingerprint("a\r"), legacyShaderSourceFingerprint("a"));
    EXPECT_NE(legacyShaderSourceFingerprint("a b"), legacyShaderSourceFingerprint("ab"));
    EXPECT_NE(legacyShaderSourceFingerprint(std::string_view("a\0b", 3)),
              legacyShaderSourceFingerprint("a"));
}

TEST(RenderOutputSettings, InclusiveLimitsAndAdjacentFloats) {
    EXPECT_TRUE(validateRenderOutputSettings({RenderOutputMode::Hdr10, -10, 80, 80}));
    EXPECT_TRUE(validateRenderOutputSettings({RenderOutputMode::Hdr10, 10, 500, 10000}));
    EXPECT_TRUE(validateRenderOutputSettings(
        {RenderOutputMode::Sdr, std::numeric_limits<float>::denorm_min(), 203, 203}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, std::nextafter(-10.0f, -11.0f), 203, 1000}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, std::nextafter(10.0f, 11.0f), 203, 1000}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(80.0f, 0.0f), 1000}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, 0, std::nextafter(500.0f, 501.0f), 1000}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(203.0f, 0.0f)}));
    EXPECT_FALSE(validateRenderOutputSettings(
        {RenderOutputMode::Hdr10, 0, 203, std::nextafter(10000.0f, 10001.0f)}));
}

TEST(RenderOutputSettings, RejectsNonfiniteComponents) {
    for (auto member : {&RenderOutputSettings::exposure, &RenderOutputSettings::paperWhiteNits,
                        &RenderOutputSettings::peakNits}) {
        for (auto bits : {0x7fc00001u, 0x7f800000u, 0xff800000u}) {
            RenderOutputSettings settings;
            settings.*member = std::bit_cast<float>(bits);
            EXPECT_FALSE(validateRenderOutputSettings(settings));
        }
    }
}

TEST(RenderOutputSettings, ConfigurationChecksBeforeFloatNarrowing) {
    auto parse = [](double exposure, double paperWhite, double peak) {
        return renderOutputSettingsFromJson(JsonObject{{"renderOutput", "hdr10"},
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
    constexpr unsigned Producers = 4;
    constexpr unsigned Calls = 64;
    std::array<std::array<unsigned, Calls>, Producers> consumed{};
    std::array<unsigned, Producers> next{};
    std::atomic<unsigned> done = 0;
    std::barrier start(static_cast<std::ptrdiff_t>(Producers + 1));
    std::array<std::thread, Producers> producers;
    for (unsigned producer = 0; producer != Producers; ++producer) {
        producers[producer] = std::thread([&, producer] {
            start.arrive_and_wait();
            for (unsigned index = 0; index != Calls; ++index) {
                std::array<unsigned, 3> stackPayload{producer, index, producer * Calls + index + 1};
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
    while (done.load(std::memory_order_acquire) != Producers) {
        auto observed = dispatcher.generation();
        dispatcher.drain();
        dispatcher.wait(observed, std::chrono::milliseconds(20));
    }
    for (auto& producer : producers)
        producer.join();
    for (unsigned producer = 0; producer != Producers; ++producer)
        for (unsigned index = 0; index != Calls; ++index)
            EXPECT_EQ(consumed[producer][index], producer * Calls + index + 1);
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
    EXPECT_DOUBLE_EQ(scheduler.sleepTime(at(0.0)).count(), 0.0);
    EXPECT_NEAR(scheduler.updateSleepTime(at(0.0)).count(), 1.0 / 60.0, 1e-12);
    EXPECT_EQ(scheduler.updatesDue(at(0.02), 5), 1u);
    EXPECT_NEAR(scheduler.updateSleepTime(at(0.02)).count(), 1.0 / 30.0 - 0.02, 1e-12);
    EXPECT_EQ(scheduler.updatesDue(at(0.4), 5), 1u);
    EXPECT_GT(scheduler.updateSleepTime(at(0.4)).count(), 0.0);
}

auto createPrivateOverlayRoot(Root::Settings settings, String const& directory,
                              String const& overlay, String runtimeConfig) {
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = std::move(runtimeConfig);
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(settings);
}

#if defined(__linux__)
void exercise_sail(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    String const formatted("^red;AB^reset;界.");
    auto write_mission = [&](String id, String text) -> std::expected<void, StarException> {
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
    ASSERT_TRUE(write_mission("sail-reveal", formatted));
    ASSERT_TRUE(write_mission("sail-empty", ""));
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
    auto created_root =
        createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "sail.config");
    ASSERT_TRUE(created_root) << created_root.error().what();
    auto& root = **created_root;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration) << configuration.error().what();
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    auto uuid = player->uuid();
    ASSERT_TRUE(uuid) << uuid.error().what();
    ASSERT_TRUE((*universe)->warpPlayer(ClientShipWorldId(*uuid)));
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
    auto database = root.ai_database();
    ASSERT_TRUE(database) << database.error().what();
    float rate = (*database)->characters_per_second();
    ASSERT_GT(rate, 0.0f);
    // Both label setters replace the measured size. A custom size surviving a
    // tick proves neither setter ran when the integer reveal count stayed put.
    Vec2I const custom_size{123, 45};
    (*text)->set_size(custom_size);
    ASSERT_TRUE((*pane)->update(0.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    EXPECT_EQ((*text)->size(), custom_size);
    ASSERT_TRUE((*pane)->update(1.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 1u);
    EXPECT_NE((*text)->size(), custom_size);
    ASSERT_TRUE((*pane)->update(4.0f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    (*text)->set_size(custom_size);
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    EXPECT_EQ((*text)->size(), custom_size);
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
    auto crew_stack = (*pane)->find_child<StackWidget>("crewStack");
    auto recruit_name = (*pane)->find_child<LabelWidget>("recruitName");
    auto recruit_text = (*pane)->find_child<LabelWidget>("recruitText");
    ASSERT_TRUE(crew && crew_stack && recruit_name && recruit_text);
    auto empty_crew_page = (*crew_stack)->get_child_num(0);
    auto crew_list_page = (*crew_stack)->get_child_num(1);
    auto recruit_page = (*crew_stack)->get_child_num(2);
    ASSERT_TRUE(empty_crew_page && crew_list_page && recruit_page);
    EXPECT_TRUE((*empty_crew_page)->visibility());

    auto crew_message = [&](String const& name, JsonArray const& args = {}) {
        return client->world_client()
            ->send_entity_message(player->entity_id(), name, args)
            .and_then([](RpcPromise<Json> const& promise) { return promise.result(); });
    };
    auto publish_crew = [&](JsonArray const& recruits) {
        Json expected(recruits);
        auto published = crew_message("sailCrewPublish", {expected});
        if (!published)
            ADD_FAILURE() << published.error().what();
        return published && *published && **published == expected;
    };
    String const pod_uuid("1234567890abcdef1234567890abcdef");
    Json const first = JsonObject{{"name", "First"},
                                  {"description", "The first recruit"},
                                  {"podUuid", pod_uuid},
                                  {"unknownField", "preserved"}};
    Json const second =
        JsonObject{{"name", "Second"}, {"podUuid", "fedcba0987654321fedcba0987654321"}};
    ASSERT_TRUE(publish_crew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew_list_page)->visibility());
    ASSERT_EQ((*crew)->list_size(), 2u);
    auto first_row = (*crew)->item_at(0);
    ASSERT_TRUE(publish_crew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->item_at(0), first_row);

    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruit_page)->visibility());
    EXPECT_EQ((*recruit_name)->text(), "First");
    EXPECT_EQ((*recruit_text)->text(), "The first recruit");
    ASSERT_TRUE((*pane)->update(2.0f / rate));
    auto reveal_limit = (*recruit_text)->get_text_char_limit();
    ASSERT_GT(reveal_limit, 0u);
    for (int publication = 0; publication < 2; ++publication) {
        ASSERT_TRUE(publish_crew({first, second}));
        ASSERT_TRUE((*pane)->update(0.0f));
        EXPECT_TRUE((*recruit_page)->visibility());
        EXPECT_EQ((*recruit_text)->get_text_char_limit(), reveal_limit);
    }
    ASSERT_TRUE(publish_crew({second, first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*recruit_page)->visibility());
    EXPECT_EQ((*recruit_name)->text(), "First");
    ASSERT_TRUE(press("backButton"));
    ASSERT_TRUE((*crew_list_page)->visibility());
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruit_name)->text(), "First");

    Json const renamed = JsonObject{{"name", "Renamed"},
                                    {"description", "The first recruit"},
                                    {"podUuid", pod_uuid}};
    ASSERT_TRUE(publish_crew({second, renamed}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew_list_page)->visibility());
    EXPECT_FALSE((*recruit_page)->visibility());
    auto renamed_label = (*crew)->item_at(1)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(renamed_label);
    EXPECT_EQ((*renamed_label)->text(), "Renamed");
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruit_name)->text(), "Renamed");
    ASSERT_TRUE(publish_crew({second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*crew_list_page)->visibility());
    EXPECT_FALSE((*recruit_page)->visibility());
    EXPECT_EQ((*crew)->list_size(), 1u);

    ASSERT_TRUE(publish_crew({first}));
    ASSERT_TRUE(
        (*crew)->set_selected(0));  // The displayed row is stale; do not open the wrong recruit.
    ASSERT_TRUE((*crew_list_page)->visibility());
    ASSERT_EQ((*crew)->list_size(), 1u);
    auto refreshed_label = (*crew)->item_at(0)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(refreshed_label);
    EXPECT_EQ((*refreshed_label)->text(), "First");

    ASSERT_TRUE(publish_crew({second, JsonObject{{"name", false}}}));
    EXPECT_FALSE((*pane)->update(0.0f));
    EXPECT_FALSE((*pane)->update(0.0f));
    ASSERT_TRUE(publish_crew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->list_size(), 1u);
    ASSERT_TRUE(publish_crew({JsonObject{{"name", "Bad description"}, {"description", false}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_FALSE((*crew)->set_selected(0));
    EXPECT_TRUE((*crew_list_page)->visibility());
    EXPECT_FALSE((*pane)->update(0.0f));

    ASSERT_TRUE(publish_crew({JsonObject{{"name", "First"}, {"podUuid", "not-a-uuid"}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew)->set_selected(0));
    EXPECT_TRUE((*recruit_page)->visibility());
    EXPECT_FALSE(press("dismissRecruit"));  // A malformed UUID is not needed until dismissal.
    EXPECT_TRUE((*recruit_page)->visibility());
    auto before_dismissal = crew_message("sailCrewDismissal");
    ASSERT_TRUE(before_dismissal && *before_dismissal);
    EXPECT_EQ(**before_dismissal, (JsonObject{{"called", false}}));

    ASSERT_TRUE(publish_crew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew_list_page)->visibility());
    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruit_page)->visibility());
    ASSERT_TRUE(press("dismissRecruit"));
    auto dismissed = crew_message("sailCrewDismissal");
    ASSERT_TRUE(dismissed && *dismissed);
    EXPECT_EQ(**dismissed, (JsonObject{{"category", "crew"}, {"uuid", pod_uuid}}));
    EXPECT_TRUE((*empty_crew_page)->visibility());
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
        : m_fixture(fixture),
          m_scenario(scenario),
          m_presented(presented) {}
    Logger& logger() const override {
        return m_fixture.root().logger();
    }
    std::expected<void, StarException> render() override {
        if (!m_ran) {
            m_scenario(m_fixture, *this);
            m_ran = true;
        }
        return {};
    }
    std::expected<void, StarException> framePresented() override {
        m_presented = true;
        appController()->quit();
        return {};
    }
private:
    GameTest& m_fixture;
    std::reference_wrapper<SurfaceScenario> m_scenario;
    bool& m_presented;
    bool m_ran = false;
};

void run_surface_scenario(GameTest& fixture, SurfaceScenario& scenario,
                          char const* audioDriver = "dummy") {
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
                EXPECT_EQ(runMainApplication(std::make_unique<SurfaceTestApplication>(fixture,
                                                                                      scenario,
                                                                                      presented),
                                             {"frontend_tests"}),
                          0);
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

std::expected<std::shared_ptr<GuiContext>, StarException>
make_creation_context(Root& root, Application const& application, Input& input) {
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    if (!context)
        return std::unexpected(std::move(context.error()));
    (*context)->bind_input(input);
    if (auto initialized = (*context)->render_init(application.renderer()); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return context;
}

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
    auto capture_portrait = [&](std::vector<TexturePtr>& textures) {
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*portrait)->render((*portrait)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        for (auto const& primitive : renderer.immediatePrimitives()) {
            auto quad = std::get_if<RenderQuad>(&primitive);
            ASSERT_TRUE(quad && quad->texture);
            textures.push_back(quad->texture);
        }
        ASSERT_FALSE(textures.empty());
    };
    std::vector<TexturePtr> before;
    ASSERT_NO_FATAL_FAILURE(capture_portrait(before));
    auto changed = release_creation_button(**pane, "mainSkinColor.up");
    ASSERT_TRUE(changed) << changed.error().what();
    std::vector<TexturePtr> after;
    ASSERT_NO_FATAL_FAILURE(capture_portrait(after));
    EXPECT_NE(before, after);
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "human");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration stock_creation_preview(
    "CharCreationPreview", "StockButtonsRefreshPortrait",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stock_creation_preview); });

void exercise_ordered_creation_species(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    auto layout_directory = File::relative_to(overlay, "interface/windowconfig");
    auto species_directory = File::relative_to(overlay, "species");
    ASSERT_TRUE(File::create_directories(layout_directory));
    ASSERT_TRUE(File::create_directories(species_directory));
    ASSERT_TRUE(File::write_file(
        String(
            R"({"speciesOrdering":["human","avian","human","Human","glitch","novakid","floran"]})"),
        File::relative_to(layout_directory, "charcreation.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"move","from":"/genders/0","path":"/genders/1"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(species_directory, "human.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"([
      {"op":"remove","path":"/genders/0"},
      {"op":"replace","path":"/nameGen","value":["/species/previewnames.config:male","/species/previewnames.config:female"]}
    ])"),
                                 File::relative_to(species_directory, "avian.species.patch")));
    ASSERT_TRUE(File::write_file(String(R"({"male":["Aldren"],"female":["Elinora"]})"),
                                 File::relative_to(species_directory, "previewnames.config")));
    auto private_root = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
                                                 "creation-preview.config");
    ASSERT_TRUE(private_root) << private_root.error().what();
    auto& root = **private_root;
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
    auto first_gender = (*pane)->require_child<ButtonWidget>("gender.0");
    auto second_gender = (*pane)->require_child<ButtonWidget>("gender.1");
    ASSERT_TRUE(name && first_gender && second_gender);
    auto& renderer = *application.renderer();
    auto textures = (*context)->asset_texture_group();
    ASSERT_TRUE(textures);
    auto expect_overlay = [&](String const& button_name, String const& image) {
        SCOPED_TRACE(button_name.utf8());
        auto button = (*pane)->require_child<ButtonWidget>(button_name);
        ASSERT_TRUE(button) << button.error().what();
        auto bounds = (*button)->screen_bound_rect();
        // Texture creation submits pending primitives. Warm both widget parts
        // before inspecting the complete draw list.
        ASSERT_TRUE((*button)->render(bounds));
        TexturePtr expected_texture;
        if (!image.empty()) {
            auto loaded = textures->get().loadTexture(image);
            ASSERT_TRUE(loaded) << loaded.error().what();
            expected_texture = std::move(*loaded);
        }
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*button)->render(bounds);
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediatePrimitives();
        ASSERT_EQ(primitives.size(), image.empty() ? 1u : 2u);
        if (!image.empty()) {
            auto quad = std::get_if<RenderQuad>(&primitives.back());
            ASSERT_TRUE(quad);
            EXPECT_EQ(quad->texture, expected_texture);
        }
    };

    ASSERT_TRUE(release_creation_button(**pane, "species.0"));
    ASSERT_TRUE(release_creation_button(**pane, "gender.0"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expect_overlay("species.0", "/interface/title/humanfemale.png");
    ASSERT_TRUE(release_creation_button(**pane, "gender.1"));
    ASSERT_TRUE(release_creation_button(**pane, "randomName"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    expect_overlay("species.0", "/interface/title/humanmale.png");
    expect_overlay("species.1", "/interface/title/avianfemale.png");
    expect_overlay("species.2", "");
    expect_overlay("species.3", "");

    auto single_option = release_creation_button(**pane, "species.1");
    ASSERT_TRUE(single_option) << single_option.error().what();
    EXPECT_TRUE((*first_gender)->is_checked());
    EXPECT_FALSE((*second_gender)->is_checked());
    EXPECT_EQ((*name)->get_text(), "Elinora");
    expect_overlay("species.0", "/interface/title/humanmale.png");
    ASSERT_TRUE(release_creation_button(**pane, "species.3"));
    EXPECT_EQ((*name)->get_text(), "Aldren");
    ASSERT_TRUE(release_creation_button(**pane, "species.1"));
    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(release_creation_button(**pane, "saveChar"));
    ASSERT_TRUE(saved);
    EXPECT_EQ(saved->identity().species, "avian");
    EXPECT_EQ(saved->identity().gender, Gender::Female);
}

const GameTestRegistration ordered_creation_species(
    "CharCreationPreview", "OrderedSpeciesWrapOptions",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_ordered_creation_species); });

void exercise_head_rotation_options(GameTest& fixture, Application const& application) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });

    auto settings = fixture.rootSettings();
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
    auto voice = Voice::create(root, application.appController());
    ASSERT_TRUE(voice) << voice.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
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

const GameTestRegistration head_rotation_options(
    "OptionsMenuTest", "HeadRotationTracksConfigAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_head_rotation_options); });

void exercise_fractional_wrap_width(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.appController());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    ASSERT_TRUE(gui.set_font("hobo"));
    // Keep the pixel font size fixed so only the conversion of wrapWidth changes.
    ASSERT_TRUE(gui.set_font_size(16, 1.0f));
    String const first_line = "Here to make your day so";
    String const text = "Here to make your day so much";
    auto first_line_width = gui.string_width(first_line);
    ASSERT_TRUE(first_line_width) << first_line_width.error().what();
    ASSERT_GT(*first_line_width, 0);

    TextPositioning position({12, 48});
    for (float scale : {1.25f, 1.5f, 2.0f}) {
        SCOPED_TRACE(scale);
        gui.set_interface_scale(scale);
        ASSERT_EQ(gui.interface_scale(), scale);
        // Use the smallest logical width that can hold the entire first line.
        auto wrapped = position;
        wrapped.wrapWidth = static_cast<unsigned>(std::ceil(*first_line_width / scale));
        auto lines = gui.wrap_interface_text(text, wrapped.wrapWidth);
        ASSERT_TRUE(lines) << lines.error().what();
        EXPECT_EQ(*lines, (StringList{first_line, "much"}));

        auto measured = gui.determine_interface_text_size(text, wrapped);
        ASSERT_TRUE(measured) << measured.error().what();
        auto explicit_lines = gui.determine_interface_text_size(lines->join("\n"), position);
        ASSERT_TRUE(explicit_lines) << explicit_lines.error().what();
        EXPECT_EQ(*measured, *explicit_lines);
    }
}

const GameTestRegistration interface_text_wrap(
    "GuiContext", "FractionalWrapWidthMatchesExplicitLines",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_fractional_wrap_width); });

void exercise_unavailable_audio(GameTest& fixture, Application const& application) {
    ASSERT_FALSE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.appController();
    controller->enableAudio();
    controller->disableAudio();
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
    EXPECT_TRUE(saved.get_bool("enabled").value_or(false));
    EXPECT_TRUE(saved.get_bool("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get_string("deviceName").value_or(String()), "absent microphone");
    EXPECT_FALSE(controller->closeAudioInputDevice());
}

const GameTestRegistration unavailable_audio(
    "OptionalDevices", "NoAudioDriverKeepsClientAndVoiceSettings", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_unavailable_audio, "asterbound-nonexistent-driver");
    });

void exercise_unavailable_microphone(GameTest& fixture, Application const& application) {
    ASSERT_TRUE(SDL_WasInit(SDL_INIT_AUDIO));
    auto const& controller = application.appController();
    auto created = Voice::create(fixture.root(), controller);
    ASSERT_TRUE(created) << created.error().what();
    auto& voice = **created;
    auto devices = voice.available_devices();
    ASSERT_FALSE(devices.empty());
    Json prefs = JsonObject{{"inputEnabled", true}, {"deviceName", devices.front()}};
    ASSERT_TRUE(voice.load_json(prefs, true));
    ASSERT_TRUE(voice.init());
    EXPECT_FALSE(controller->closeAudioInputDevice());
    auto saved = voice.save_json();
    EXPECT_TRUE(saved.get_bool("inputEnabled").value_or(false));
    EXPECT_EQ(saved.get_string("deviceName").value_or(String()), devices.front());

    ASSERT_TRUE(
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE, "/dev/zero", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(voice.load_json(saved, true));
    ASSERT_TRUE(voice.update(0));
    EXPECT_FALSE(controller->closeAudioInputDevice());
    ASSERT_TRUE(voice.set_device_name(std::nullopt));
    EXPECT_TRUE(controller->closeAudioInputDevice());
}

const GameTestRegistration unavailable_microphone(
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
      "buttonHoverSound":["bad/path"],"buttonHoverOffSound":[]})"),
                         File::relative_to(overlay, "interface.config.patch")));
    auto created =
        createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "optional-ui.config");
    ASSERT_TRUE(created) << created.error().what();
    auto& root = **created;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    ASSERT_TRUE(context);
    (*context)->bind_input(**input);

    class CursorWarnings : public LogSink {
    public:
        std::expected<void, StarException> log(std::string_view message, LogLevel) override {
            if (message.contains("Ignoring invalid cursor override"))
                ++count;
            return {};
        }
        std::atomic<unsigned> count{};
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
    ASSERT_TRUE(application.renderer()->setScissorRect(clip));
    cinema.set_time(6);
    ASSERT_TRUE(cinema.render());
    EXPECT_EQ(application.renderer()->scissorRect(), clip);
    EXPECT_TRUE(cinema.completed());
    EXPECT_FALSE(cinema.suppress_input());
    EXPECT_FALSE(cinema.mute_music());
    EXPECT_FALSE(cinema.mute_sfx());
    ASSERT_TRUE(application.renderer()->setScissorRect({}));
    auto database = root.item_database();
    ASSERT_TRUE(database);
    auto item =
        (*database)->from_json(JsonObject{{"name", "perfectlygenericitem"},
                                          {"count", 2},
                                          {"parameters", JsonObject{{"rarityBorder", 17}}}});
    ASSERT_TRUE(item && *item);
    auto slot = ItemSlotWidget::create(**context, *item, {});
    ASSERT_TRUE(slot) << slot.error().what();
    // Visibility is updated after the border and icon are submitted. A
    // successful but prematurely skipped render would leave this bar visible.
    auto durability = (*slot)->require_child<ProgressWidget>("durabilityBar");
    ASSERT_TRUE(durability);
    ASSERT_TRUE((*durability)->show());
    (*slot)->show_durability(true);
    ASSERT_TRUE((*slot)->render((*slot)->screen_bound_rect()));
    EXPECT_FALSE((*durability)->active());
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
    for (int n = 1; n <= 2; ++n) {
        auto down = (*button)->send_event(MouseButtonDownEvent{MouseButton::Left, {1, 1}});
        ASSERT_TRUE(down && *down);
        ASSERT_TRUE((*button)->is_pressed());
        auto up = (*button)->send_event(MouseButtonUpEvent{MouseButton::Left, {1, 1}});
        EXPECT_EQ(up.has_value(), n == 1);
        EXPECT_EQ(releases, n);
        if (n == 1)
            EXPECT_FALSE((*button)->is_pressed());
    }
}

const GameTestRegistration optional_ui_content(
    "OptionalUiContent", "BadMediaDoesNotInterruptInputOrEscapeOverlay",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_optional_ui_content); });

const GameTestRegistration
    cursor_ui_scale("InterfaceCursor", "SwitchingToAReticlePreservesLogicalSizeAndHotspot",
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

const GameTestRegistration sail_navigation("AiInterface", "PageSnapshotsAndSpeechReveal",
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
    auto voice = Voice::create(root, application.appController());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screenSize());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warpPlayer(InstanceWorldId("outpost")));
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
    auto expectDestination = [](TeleportDialog& dialog, String const& name) {
        auto list = dialog.require_child<ListWidget>("bookmarkList.bookmarkItemList");
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_EQ((*list)->list_size(), 1u);
        auto label = (*list)->item_at(0)->require_child<LabelWidget>("name");
        ASSERT_TRUE(label) << label.error().what();
        EXPECT_EQ((*label)->text(), name);
    };
    expectDestination(*previous, "Ship");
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
        {"destinations", JsonArray{JsonObject{{"warpAction", "Return"}, {"name", "Return trip"}}}}};
    ASSERT_TRUE(player->interact(open(std::move(replacement))));
    auto actions = player->pull_interact_actions();
    ASSERT_TRUE(actions);
    ASSERT_EQ(actions->size(), 2u);
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[0])));
    EXPECT_EQ(manager.top_pane({PaneLayer::ModalWindow}), previous);
    EXPECT_FALSE(previous->is_dismissed());
    expectDestination(*previous, "Ship");
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[1])));
    auto next = as<TeleportDialog>(manager.top_pane({PaneLayer::ModalWindow}));
    ASSERT_TRUE(next);
    EXPECT_NE(previous, next);
    EXPECT_TRUE(previous->is_dismissed());
    EXPECT_FALSE(next->is_dismissed());
    expectDestination(*next, "Return trip");
    auto after = player->universe_map()->to_json();
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, *saved);
    EXPECT_EQ(client->player_world(), world);
    EXPECT_FALSE(player->is_teleporting());
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration teleport_replacement(
    "TeleportDialog", "RejectedRequestKeepsOldPaneAndNextActionOpens",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_teleport_replacement); });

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
    auto voice = Voice::create(root, application.appController());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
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
    auto warped = (*universe)->warpPlayer(ClientShipWorldId(*primaryId));
    ASSERT_TRUE(warped) << warped.error().what();
    auto world = client->world_client();
    ASSERT_TRUE(world && world->in_world());

    auto items = root.item_database();
    auto objects = root.object_database();
    auto factory = root.player_factory();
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
    (*painter)->camera().set_screen_size(application.renderer()->screenSize());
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
            .and_then([](Json const& name) { return name.to_string(); });
    auto hitBox = (*assets)->json("/interface.config:itemDraggableArea").and_then(json_to_recti);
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
        (*assets)->json("/player.config:inventory.itemBags").and_then([](Json const& value) {
            return value.to_object();
        });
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

const GameTestRegistration character_focus_handoff(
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
    auto settings = fixture.rootSettings();
    settings.assetsSettings.missingImage.reset();
    auto private_root =
        createPrivateOverlayRoot(std::move(settings), *directory, overlay, "inventory-pets.config");
    ASSERT_TRUE(private_root) << private_root.error().what();
    auto& root = **private_root;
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
    auto voice = Voice::create(root, application.appController());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screenSize());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto player_id = player->uuid();
    ASSERT_TRUE(player_id);
    auto warped = (*universe)->warpPlayer(ClientShipWorldId(*player_id));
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

    String const first_image = "/interface/title/joinserverUp.png";
    String const second_image = "/assetmissing.png";
    // Use a real progress widget with a single fill quad, independent of
    // whether the assets supply the optional bar or how its skin is composed.
    pane.remove_child("companionHealthBar");
    ImageStretchSet fill{{}, first_image, {}, ImageStretchSet::ImageStretchType::Stretch};
    auto health = ProgressWidget::create(**context, {}, {}, fill, GuiDirection::Horizontal);
    ASSERT_TRUE(health) << health.error().what();
    (*health)->set_size({40, 5});
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    auto expect_labels = [&](String const& expected_name, String const& expected_attack,
                             String const& expected_defense) {
        EXPECT_TRUE((*name)->visibility());
        EXPECT_TRUE((*attack)->visibility());
        EXPECT_TRUE((*defense)->visibility());
        EXPECT_EQ((*name)->text(), expected_name);
        EXPECT_EQ((*attack)->text(), expected_attack);
        EXPECT_EQ((*defense)->text(), expected_defense);
    };
    auto expect_portrait = [&](bool visible, String const& expected_image) {
        EXPECT_EQ((*portrait)->visibility(), visible);
        auto image = (*portrait)->image();
        ASSERT_TRUE(image) << image.error().what();
        EXPECT_EQ(*image, expected_image);
    };
    auto expect_health = [&](float fraction) {
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*health)->render((*health)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediatePrimitives();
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
    expect_labels(fallback, "", "");
    expect_health(0);

    String const pod_id = "9234567890abcdef1234567890abcdef";
    Json first =
        JsonObject{{"name", "Flame"},
                   {"podUuid", pod_id},
                   {"portrait", JsonArray{JsonObject{{"image", first_image}}}},
                   {"status", JsonObject{{"stats", JsonObject{{"attack", 12.5}, {"defense", 0}}},
                                         {"resources", JsonObject{{"health", 5}}},
                                         {"resourceMax", JsonObject{{"health", 20}}}}}};
    Json other = JsonObject{{"name", "Not the first pet"},
                            {"portrait", JsonArray{JsonObject{{"image", second_image}}}}};
    ASSERT_TRUE(publish(JsonArray{first, other}));
    auto updated = pane.update(0);
    ASSERT_TRUE(updated) << updated.error().what();
    expect_portrait(true, first_image);
    expect_labels("FLAME", "12.5", "0.0");
    expect_health(0.25f);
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
    expect_portrait(true, first_image);

    // Same pod identifier, newly published immutable companion, no name or
    // stats, and only half the health input: no stale text or fill survives.
    Json replacement = JsonObject{{"podUuid", pod_id},
                                  {"portrait", JsonArray{JsonObject{{"image", second_image}}}},
                                  {"status", JsonObject{{"resources", JsonObject{{"health", 5}}}}}};
    ASSERT_TRUE(publish(JsonArray{replacement}));
    ASSERT_TRUE(pane.update(0));
    expect_portrait(true, second_image);
    expect_labels(fallback, "", "");
    expect_health(0);

    Json bad_health =
        JsonObject{{"name", ""},
                   {"portrait", JsonArray{JsonObject{{"image", second_image}}}},
                   {"status", JsonObject{{"resources", JsonObject{{"health", "bad"}}}}}};
    ASSERT_TRUE(publish(JsonArray{bad_health}));
    EXPECT_FALSE(pane.update(0));
    ASSERT_TRUE(pane.remove_child("companionHealthBar"));
    ASSERT_TRUE(pane.update(0));
    expect_labels("", "", "");  // An explicit empty name is not the default.
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    Json bad_portrait = JsonObject{
        {"portrait", JsonArray{JsonObject{{"image", "relative.png"}, {"centered", false}}}}};
    ASSERT_TRUE(publish(JsonArray{bad_portrait}));
    EXPECT_FALSE(pane.update(0));
    EXPECT_FALSE((*portrait)->visibility());
    EXPECT_FALSE(pane.update(0));  // A failed upload cannot be a cache hit.
    ASSERT_TRUE(publish(JsonArray{first}));
    ASSERT_TRUE(pane.update(0));
    expect_portrait(true, first_image);
    expect_health(0.25f);

    ASSERT_TRUE(publish({}));
    ASSERT_TRUE(pane.update(0));
    expect_portrait(false, "");
    expect_labels(fallback, "", "");
    expect_health(0);
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration
    inventory_pet_panel("InventoryPane", "PetPanelRefreshesVisibleControls", [](GameTest& fixture) {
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
    auto asset_dir = File::relative_to(overlay, "tech-icon-fixture");
    if (!succeeded(File::create_directories(asset_dir), "create the private asset source"))
        return;

    auto tech_file = [&](String const& name) {
        return File::relative_to(asset_dir, name + ".tech");
    };
    auto write_tech = [&](String const& name, String const& type, String const& icon,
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
               succeeded(File::write_file(*bytes, tech_file(name)), "write a fixture tech");
    };
    auto write_icon = [&](String const& filename, Vec2U size) {
        Buffer png;
        return succeeded(Image::filled(size, {255, 255, 255, 255})
                             .write_png(fixture.root().logger(), png),
                         "encode a fixture icon") &&
               succeeded(File::write_file(png.data(), File::relative_to(asset_dir, filename)),
                         "write a fixture icon");
    };
    String const first_icon = "/tech-icon-fixture/one.png";
    String const second_icon = "/tech-icon-fixture/two.png";
    String const first_head = "inventory-icon-fixture-head-one";
    String const second_head = "inventory-icon-fixture-head-two";
    String const shared_head = "inventory-icon-fixture-head-shared";
    String const missing_head = "inventory-icon-fixture-head-missing";
    String const body_name = "inventory-icon-fixture-body";
    String const legs_name = "inventory-icon-fixture-legs";
    if (!write_icon("one.png", {8, 8}) || !write_icon("two.png", {10, 8}) ||
        !write_tech(first_head, "Head", first_icon, "First head tech") ||
        !write_tech(second_head, "Head", second_icon, "Second head tech") ||
        !write_tech(shared_head, "Head", second_icon, "Same icon, different tech") ||
        !write_tech(missing_head, "Head", "/tech-icon-fixture/missing.png", "Missing image") ||
        !write_tech(body_name, "Body", first_icon, "Body tech") ||
        !write_tech(legs_name, "Legs", second_icon, "Legs tech"))
        return;

    auto settings = fixture.rootSettings();
    settings.assetsSettings.missingImage.reset();
    auto private_root = createPrivateOverlayRoot(std::move(settings), *directory, overlay,
                                                 "inventory-tech-icons.config");
    if (!succeeded(private_root, "create the private inventory root"))
        return;
    auto& root = **private_root;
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
    auto voice = Voice::create(root, application.appController());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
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
    (*painter)->camera().set_screen_size(application.renderer()->screenSize());
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto player_id = player->uuid();
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    auto cinema = Cinematic::create(**context);
    if (!succeeded(player_id, "read the character ID") ||
        !succeeded((*universe)->warpPlayer(ClientShipWorldId(*player_id)),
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
    auto head = pane.require_child<ImageWidget>("techHead");
    auto body = pane.require_child<ImageWidget>("techBody");
    auto legs = pane.require_child<ImageWidget>("techLegs");
    if (!succeeded(head, "get the head widget") || !succeeded(body, "get the body widget") ||
        !succeeded(legs, "get the legs widget"))
        return;

    auto refresh = [&] { return succeeded(pane.update(0), "refresh the visible inventory"); };
    auto expect_icon = [&](ImageWidget const& widget, String const& path) {
        auto image = widget.image();
        return succeeded(image, "read the displayed image") &&
               fixture.check(*image == path, "the displayed icon has the expected path");
    };
    auto expect_tooltip = [&](Vec2I position, std::optional<String> expected) {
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
    if (!refresh() || !expect_icon(**head, "") || !expect_icon(**body, "") ||
        !expect_icon(**legs, "") ||
        !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "the cold empty slots retain their layout"))
        return;
    if (!equip(first_head) || !equip(body_name) || !equip(legs_name) || !refresh() ||
        !expect_icon(**head, first_icon) || !expect_icon(**body, first_icon) ||
        !expect_icon(**legs, second_icon) ||
        !expect_tooltip((*head)->screen_bound_rect().center(), String("First head tech")))
        return;
    (*head)->set_size(marker);
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (!refresh() || !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                                         (*legs)->size() == marker,
                                     "stable equipped icons do not touch any widget"))
        return;
    if (!equip(second_head) || !refresh() || !expect_icon(**head, second_icon) ||
        !fixture.check((*head)->size() != marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "changing one icon does not redraw the other two") ||
        !expect_tooltip((*head)->screen_bound_rect().center(), String("Second head tech")))
        return;
    (*head)->set_size(marker);
    auto head_position = (*head)->screen_bound_rect().center();
    if (!equip(shared_head) ||
        !expect_tooltip(head_position, String("Same icon, different tech")) || !refresh() ||
        !fixture.check((*head)->size() == marker,
                       "switching techs with a shared icon does not redraw it"))
        return;

    auto replacement = ImageWidget::create(**context);
    if (!succeeded(replacement, "create the replacement image widget") ||
        !fixture.check(pane.remove_child("techHead"), "remove the optional head widget") ||
        !expect_tooltip(head_position, {}) || !refresh())
        return;
    (*replacement)->set_position((*head)->relative_position());
    if (!succeeded(pane.add_child("techHead", *replacement), "replace the optional head widget") ||
        !refresh() || !expect_icon(**replacement, second_icon) ||
        !fixture.check((*head)->size() == marker, "the detached widget is not touched"))
        return;
    head = std::move(replacement);

    if (!equip(missing_head) || !fixture.check(!pane.update(0), "a missing image is diagnosed") ||
        !fixture.check(!pane.update(0), "an unsuccessful image assignment is not a cache hit") ||
        !equip(shared_head) || !refresh() || !expect_icon(**head, second_icon))
        return;

    auto previous_catalog = root.tech_database();
    auto body_position = (*body)->screen_bound_rect().center();
    if (!succeeded(previous_catalog, "retain the old catalog through the reload") ||
        !write_icon("two.png", {12, 9}) ||
        !write_tech(shared_head, "Head", second_icon, "Reloaded description") ||
        !succeeded(File::remove(tech_file(body_name)), "retire the equipped body tech") ||
        !succeeded(root.reload(), "reload the private asset root") ||
        !fixture.check(bool((*previous_catalog)->find_tech(body_name)),
                       "the old catalog still contains the body tech") ||
        !fixture.check(bool(player->techs().equipped_tech(TechType::Body)),
                       "the player still references the retired tech") ||
        !expect_tooltip(body_position, {}) ||
        !expect_tooltip((*head)->screen_bound_rect().center(), String("Reloaded description")) ||
        !refresh() || !expect_icon(**head, second_icon) || !expect_icon(**body, "") ||
        !fixture.check((*head)->size() == Vec2I{12, 9},
                       "same-path reload rebuilds the icon from the new PNG"))
        return;

    player->techs().unequip(legs_name);
    if (!refresh() || !expect_icon(**legs, ""))
        return;
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (refresh())
        fixture.check((*body)->size() == marker && (*legs)->size() == marker,
                      "unknown and unequipped slots clear only once");
}

const GameTestRegistration inventory_tech_icons(
    "InventoryPane", "TechIconsRebindAndTooltipsFollowEquipment",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_inventory_tech_icons); });

void exercise_tooltip_effect_sources(GameTest& fixture, Application const& application) {
    String const icon_path = "/interface/inventory/portrait.png";
    Json const armor_config = JsonObject{{"itemName", "fixture-tooltip-effects"},
                                         {"rarity", "common"},
                                         {"shortdescription", "Tooltip effects"},
                                         {"inventoryIcon", icon_path},
                                         {"maleFrames", icon_path},
                                         {"femaleFrames", icon_path},
                                         {"mask", ""},
                                         {"tooltipKind", "/fixture-effects.tooltip"}};
    Json const base = JsonObject{{"stat", "fixturePower"}, {"baseMultiplier", 1.25}};
    Json const amount = JsonObject{{"stat", "fixturePower"}, {"amount", -3.5}};
    Json const effective = JsonObject{{"stat", "fixturePower"}, {"effectiveMultiplier", 0.5}};

    for (bool poison_catalog : {true, false}) {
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
        auto write_asset = [&](String const& path, std::string_view data) {
            return File::write_file(String(data), File::relative_to(overlay, path));
        };
        if (!fixture.check(
                write_asset("_metadata", R"({"priority":1000})") &&
                    write_asset("preload.config", "[]") &&
                    write_asset("fixture-effects.tooltip", R"({
      "statusList":{"type":"list","schema":{
        "spacing":[0,0],"memberSize":[80,12],"listTemplate":{
          "statusImage":{"type":"image"},"statusLabel":{"type":"label","position":[12,0]}
        }
      }}
    })") && write_asset("fixture-named.statuseffect", poison_catalog ? "{}" : R"({
      "name":"fixture-tooltip-named","label":"Named effect","icon":"/interface/inventory/portrait.png"
    })") &&
                    write_asset("fixture-iconless.statuseffect",
                                R"({"name":"fixture-tooltip-iconless"})") &&
                    write_asset(
                        "interface/stats/stats.config",
                        poison_catalog
                            ? R"({"fixturePower":{"icon":"/interface/inventory/portrait.png"},"fixtureBroken":{}})"
                            : "{"),
                "write tooltip fixture assets"))
            return;

        auto private_root = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
                                                     "tooltip-effects.config");
        if (!fixture.check(bool(private_root), "initialize isolated tooltip root"))
            return;
        auto& root = **private_root;
        auto configuration = root.configuration();
        if (!fixture.check(configuration && (*configuration)->set("bindings", JsonObject{}),
                           "initialize tooltip bindings"))
            return;
        auto context = GuiContext::create(root, {}, application.appController());
        if (!fixture.check(context && (*context)->render_init(application.renderer()),
                           "initialize tooltip renderer"))
            return;

        auto build_tooltip =
            [&](JsonArray effects) -> std::expected<std::shared_ptr<Pane>, StarException> {
            auto armor = HeadArmor::create(root, armor_config, "/",
                                           JsonObject{{"statusEffects", std::move(effects)}});
            if (!armor)
                return std::unexpected(std::move(armor.error()));
            return item_tooltip_builder::build_item_tooltip(**context, *armor);
        };
        auto expect_rows = [&](JsonArray effects, std::initializer_list<std::string_view> labels) {
            auto tooltip = build_tooltip(std::move(effects));
            if (!fixture.check(tooltip && *tooltip, "build effect tooltip"))
                return;
            auto rows = (*tooltip)->require_child<ListWidget>("statusList");
            if (!fixture.check(rows && (*rows)->list_size() == labels.size(),
                               "match number of visible effect rows"))
                return;
            std::size_t index = 0;
            for (auto expected_label : labels) {
                auto row = (*rows)->item_at(index++);
                if (!fixture.check(bool(row), "locate effect row"))
                    return;
                auto label = row->require_child<LabelWidget>("statusLabel");
                auto image = row->require_child<ImageWidget>("statusImage");
                if (!fixture.check(label && image, "locate effect label and image"))
                    return;
                auto path = (*image)->image();
                if (!fixture.check(path && *path == icon_path &&
                                       (*label)->text() == String(expected_label),
                                   "match effect icon and label in display order"))
                    return;
            }
        };

        expect_rows({}, {});
        if (poison_catalog) {
            expect_rows({base, JsonObject{{"stat", "fixtureUnmapped"}, {"amount", 1}}, amount,
                         effective},
                        {"25.0%", "--3.50", "-50.0%"});
            auto missing_icon =
                build_tooltip({JsonObject{{"stat", "fixtureBroken"}, {"amount", 1}}});
            fixture.check(!missing_icon &&
                              std::string_view(missing_icon.error().what()).contains("icon"),
                          "missing stat icon fails at the row");
            fixture.check(!build_tooltip({"fixture-tooltip-named"}),
                          "named item reports the malformed catalog");
        } else {
            expect_rows({"fixture-tooltip-iconless", "fixture-tooltip-named",
                         "fixture-tooltip-named"},
                        {"Named effect", "Named effect"});
            auto unknown_first = build_tooltip({"fixture-tooltip-unknown", base});
            fixture.check(!unknown_first &&
                              std::string_view(unknown_first.error().what())
                                  .contains("No such unique stat effect 'fixture-tooltip-unknown'"),
                          "unknown first name fails before reading numeric config");
            auto numeric_first = build_tooltip({base, "fixture-tooltip-unknown"});
            auto assets = root.assets();
            if (!fixture.check(bool(assets), "load tooltip fixture assets"))
                return;
            auto stats = (*assets)->json("/interface/stats/stats.config");
            fixture
                .check(!numeric_first && !stats &&
                           std::string_view(numeric_first.error().what()) == stats.error().what(),
                       "first numeric effect reports the stats asset error before an unknown name");
        }
    }
}

const GameTestRegistration tooltip_effect_sources(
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
                                      application.appController());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    // This test player has no starter outfit for the tutorial to reclaim on exit.
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warpPlayer(InstanceWorldId("outpost")));
    auto item = ItemDescriptor::create("perfectlygenericitem", 1);
    ASSERT_TRUE(item);
    auto produced = [&] { return player->inventory()->has_count_of_item(*item); };

    constexpr float short_duration = 1.0f / 128;
    for (auto [duration, disable_timer] : {std::pair{short_duration, false}, std::pair{0.0f, false},
                                           std::pair{short_duration, true}}) {
        SCOPED_TRACE(Star::format("duration={}, disableTimer={}", duration, disable_timer));
        Json recipe = JsonObject{{"duration", duration},
                                 {"input", JsonArray{}},
                                 {"output", JsonObject{{"item", item->name()}, {"count", 3}}}};
        Json settings = JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                                   {"craftCount", 2},
                                   {"disableTimer", disable_timer},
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
        if (duration > 0 && !disable_timer) {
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

const GameTestRegistration crafting_batches("CraftingPane", "TimedBatchesAndInstantQuantity",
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
                                      application.appController());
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
    if (!succeeded((*universe)->warpPlayer(InstanceWorldId("outpost")), "enter test world"))
        return;
    player->set_admin(false);

    auto inventory = player->inventory();
    auto database = root.item_database();
    auto wrong_material = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "wrong"}});
    auto material = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "right"}});
    auto output = ItemDescriptor::create("torch");
    if (!succeeded(database, "load item database") ||
        !succeeded(wrong_material, "create the mismatched material descriptor") ||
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
    Json item_list = JsonObject{{"callback", "filter"}};
    Json scroll_area = JsonObject{{"children", JsonObject{{"itemList", std::move(item_list)}}}};
    Json settings =
        JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                   {"requiresBlueprint", false},
                   {"paneLayoutOverride", JsonObject{{"scrollArea", std::move(scroll_area)}}}};
    auto created = CraftingPane::create(**context, client->world_client(), player, settings);
    if (!succeeded(created, "construct native crafting pane"))
        return;
    Pane& pane = **created;
    if (!succeeded(pane.displayed(), "display native crafting pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss crafting pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto count = pane.require_child<TextBoxWidget>("tbSpinCount");
    auto craft_button = pane.require_child<ButtonWidget>("btnCraft");
    auto materials_button = pane.require_child<ButtonWidget>("btnFilterHaveMaterials");
    if (!succeeded(list, "find recipe list") || !succeeded(count, "find count") ||
        !succeeded(craft_button, "find craft button") ||
        !succeeded(materials_button, "find materials filter") ||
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
    auto expect_blocked = [&](std::string_view reason) {
        auto before = produced();
        auto money = inventory->currency("money");
        auto exact_stock = inventory->has_count_of_item(*material, true);
        return fixture.check((*overlay)->active(), reason) && press(**craft_button) &&
               fixture.check(produced() == before && inventory->currency("money") == money &&
                                 inventory->has_count_of_item(*material, true) == exact_stock,
                             "even direct invocation of the blocked craft action cannot debit or "
                             "produce items");
    };

    if (!install(*wrong_material) ||
        !succeeded(inventory->add_currency("money", 14), "fund two crafts") || !refresh() ||
        !expect_blocked("a name-only match is visibly uncraftable"))
        return;
    if (!install(*material) ||
        !fixture.check(inventory->consume_currency("money", 8), "leave only six pixels") ||
        !refresh() || !expect_blocked("an insufficient balance is visibly uncraftable"))
        return;
    if (!succeeded(inventory->add_currency("money", 8), "restore balance") || !refresh() ||
        !fixture.check((*list)->selected_widget() == row, "refresh retains the selected row") ||
        !fixture.check(!(*overlay)->active(),
                       "exact stock and sufficient balance hide the overlay") ||
        !succeeded((*count)->set_text("5"), "enter an unaffordable craft count") ||
        !fixture.check((*count)->get_text() == "x2", "quantity is clamped to available batches") ||
        !press(**materials_button) ||
        !fixture.check((*materials_button)->is_checked(), "enable the materials filter") ||
        !fixture.check((*list)->selected_widget() == row,
                       "filter retains the selected affordable row"))
        return;

    auto before = produced();
    if (!press(**craft_button))
        return;
    fixture.check(produced() == before + 6, "craft two batches from the selected row");
    fixture.check(inventory->currency("money") == 0, "craft debits the exact money cost");
    fixture.check(inventory->has_count_of_item(*material, true) == 0,
                  "craft consumes only the exact material");
    fixture.check(inventory->has_count_of_item(*wrong_material, true) == 4,
                  "craft retains mismatched stock");
    fixture.check((*list)->list_size() == 0, "the refresh after debiting removes the filtered row");
    fixture.check((*count)->get_text() == "x1", "craft count resets after production");
}

const GameTestRegistration crafting_inventory_refresh(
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
                                      application.appController());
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
    if (!succeeded((*universe)->warpPlayer(InstanceWorldId("outpost")), "enter test world"))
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
    auto old_blueprints = player->blueprints();
    old_blueprints->add(*shared);
    old_blueprints->add(*retired);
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

    auto row_for = [&](ItemDescriptor const& descriptor) -> std::shared_ptr<Widget> {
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
    auto shared_row = row_for(*shared);
    if (!fixture.check((*list)->list_size() == 2,
                       "the pane initially lists exactly two blueprints") ||
        !fixture.check(shared_row && row_for(*retired) && !row_for(*incoming),
                       "the open pane lists only the old library's exact blueprints"))
        return;
    auto shared_unread = shared_row->require_child<ImageWidget>("newIcon");
    if (!succeeded(shared_unread, "find retained recipe's unread indicator") ||
        !fixture.check((*shared_unread)->active(), "the retained recipe begins unread") ||
        !succeeded((*list)->set_selected_widget(shared_row), "select the retained recipe") ||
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
    auto current_blueprints = player->blueprints();
    if (!fixture.check(current_blueprints != old_blueprints,
                       "the player publishes a distinct blueprint library"))
        return;
    for (int i = 0; i < 30; ++i) {
        if (!succeeded(pane.update(0), "advance the open pane to its periodic refresh"))
            return;
    }
    auto incoming_row = row_for(*incoming);
    if (!fixture.check(!pane.is_dismissed() && (*list)->list_size() == 2 && !row_for(*retired) &&
                           incoming_row,
                       "the same open pane filters using the replacement library") ||
        !fixture.check((*list)->selected_widget() == shared_row,
                       "the common recipe remains selected"))
        return;
    auto incoming_unread = incoming_row->require_child<ImageWidget>("newIcon");
    if (!succeeded(incoming_unread, "find new recipe's unread indicator") ||
        !fixture.check((*incoming_unread)->active() && (*shared_unread)->active(),
                       "row indicators query the current library"))
        return;

    auto produced = [&] { return player->inventory()->has_count_of_item(*shared, true); };
    auto before = produced();
    if (!succeeded((*craft)->set_pressed(true), "press the native craft button") ||
        !succeeded((*craft)->set_pressed(false), "release the native craft button"))
        return;
    fixture.check(produced() == before + 3,
                  "the open pane actually crafts the retained multi-output recipe");
    fixture.check(current_blueprints->is_known(*shared) && !current_blueprints->is_new(*shared) &&
                      !(*shared_unread)->active(),
                  "crafting marks the current library's recipe read and hides its indicator");
    fixture.check(current_blueprints->is_new(*incoming) && (*incoming_unread)->active(),
                  "other current blueprints stay unread");
    fixture.check(old_blueprints->is_new(*shared) && old_blueprints->is_new(*retired) &&
                      !old_blueprints->is_known(*incoming),
                  "the old library retained outside the player remains unchanged");
}

const GameTestRegistration crafting_blueprint_reload(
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

    auto owned_root = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
                                               "printer-test.config");
    if (!succeeded(owned_root, "open isolated printer test root"))
        return;
    auto& root = **owned_root;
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
                                      application.appController());
    if (!succeeded(context, "create printer GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize the native renderer"))
        return;

    auto factory = root.player_factory();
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

    auto expect_rows = [&](StringList const& names, std::string_view stage) {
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
    auto names_before = log.scanned_object_names();
    auto spaced_prefix = prefix + " ";
    bool reentered = false;
    {
        // Both initial items use the same builder, so the first build mutates the
        // live log before enumeration can visit the second, regardless of order.
        class BuilderSink final : public LogSink {
        public:
            explicit BuilderSink(std::function<std::expected<void, StarException>()> callback)
                : m_callback(std::move(callback)) {}

            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "asterbound printer refresh builder" &&
                    std::this_thread::get_id() == m_thread)
                    return m_callback();
                return {};
            }
        private:
            std::function<std::expected<void, StarException>()> m_callback;
            std::thread::id const m_thread = std::this_thread::get_id();
        };
        auto sink = std::make_shared<BuilderSink>([&]() -> std::expected<void, StarException> {
            if (std::exchange(reentered, true))
                return {};
            log.clear_scanned_objects();
            if (!log.add_scanned_object(replacement))
                return std::unexpected(
                    StarException("Printer probe failed to replace the scan list"));
            return search(spaced_prefix);  // Ask for a second refresh from inside the first.
        });
        root.logger().add_sink(sink);
        auto remove_sink = make_scope_exit([&] { root.logger().remove_sink(sink); });
        if (!refresh(prefix, "refresh while the item builder replaces the scans"))
            return;
    }
    if (!fixture.check(reentered, "item construction reentered the printer UI"))
        return;
    fixture.check(log.scanned_object_names() == StringList{replacement},
                  "the live log contains the replacement scan");
    fixture.check(StringSet::from(std::move(names_before)) ==
                      StringSet{first, second, unprintable, missing},
                  "the pre-refresh scan snapshot owns its names after replacement");
    if (!expect_rows({first, second}, "in-flight refresh retains captured scans") ||
        !refresh(prefix, "refresh after scan replacement") ||
        !expect_rows({replacement}, "next refresh replaces both stale rows"))
        return;
    log.clear_scanned_objects();
    if (!refresh(spaced_prefix, "refresh after clearing scans") ||
        !expect_rows({}, "clearing scans removes the replacement row"))
        return;

    (*player)->set_admin(true);
    if (!refresh(prefix, "refresh in administrator mode") ||
        !expect_rows({first, second, replacement},
                     "administrator lists all matching printable objects"))
        return;
    fixture.check(log.scanned_object_names().empty(),
                  "administrator enumeration leaves scans empty");
    (*player)->set_admin(false);
    if (refresh(spaced_prefix, "refresh after leaving administrator mode"))
        expect_rows({}, "ordinary player sees no rows with an empty scan log");
}

const GameTestRegistration crafting_printer_scan_refresh(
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
    auto owned = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
                                          "merchant-test.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warpPlayer(InstanceWorldId("outpost")));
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

    constexpr std::uint64_t wide_price = 1'500'000'000;
    constexpr std::uint64_t huge_bundle = std::uint64_t{1} << 62;
    Json parameters = JsonObject{{"maxStack", 10}, {"merchantProbe", true}};
    auto item = ItemDescriptor::create("merchantprobeitem", 5, parameters);
    ASSERT_TRUE(item);
    JsonObject
        settings{{"buyFactor", 1.0},
                 {"items",
                  JsonArray{
                      JsonObject{{"item", item->to_json()}, {"price", wide_price}},
                      JsonObject{{"item", item->to_json()}, {"price", 0}},
                      JsonObject{{"item", JsonArray{item->name(), 0, parameters}}, {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), 5, JsonObject{{"maxStack", 0}}}},
                                 {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), huge_bundle,
                                                    JsonObject{{"maxStack", huge_bundle}}}},
                                 {"price", 1}},
                      JsonObject{{"item", item->to_json()}, {"price", huge_bundle}},
                  }}};
    auto created = MerchantPane::create(**context, client->world_client(), player, settings,
                                        player->entity_id());
    ASSERT_TRUE(created) << created.error().what();
    Pane& pane = **created;
    ASSERT_TRUE(pane.displayed());
    auto list = pane.find_child<ListWidget>("itemList");
    auto count = pane.find_child<TextBoxWidget>("tbCount");
    auto total = pane.find_child<LabelWidget>("lblBuyTotal");
    auto button = pane.find_child<ButtonWidget>("btnBuy");
    ASSERT_TRUE(list && *list && count && *count && total && *total && button && *button);
    ASSERT_EQ((*list)->list_size(), 6u);
    auto click_buy = [&] {
        return (*button)->set_pressed(true).and_then([&] { return (*button)->set_pressed(false); });
    };

    ASSERT_TRUE((*list)->set_selected(0));
    ASSERT_TRUE(pane.update(0));
    ASSERT_TRUE((*count)->set_text("3"));
    ASSERT_EQ((*count)->get_text(), "x3");
    ASSERT_EQ((*total)->text(), "4500000000");
    auto bought = click_buy();
    ASSERT_TRUE(bought) << bought.error().what();
    EXPECT_EQ(inventory->currency("money"), before - 3 * wide_price);
    std::vector<std::uint64_t> received;
    ASSERT_TRUE(std::as_const(*inventory)
                    .for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const& slot_item)
                                       -> std::expected<void, StarException> {
                        if (slot_item->matches(*item, true))
                            received.push_back(slot_item->count());
                        return {};
                    }));
    std::ranges::sort(received);
    EXPECT_EQ(received, (std::vector<std::uint64_t>{5, 10}));
    auto status = report();
    ASSERT_TRUE(status && *status);
    auto summary = JsonObject{{"item", item->with_count(15).to_json()}, {"total", 3 * wide_price}};
    EXPECT_EQ(**status, (JsonObject{{"calls", 1}, {"summary", std::move(summary)}}))
        << (**status).repr().value().utf8();

    // Exercise the callback itself even for the invalid rows that disable the button.
    for (std::size_t row = 1; row < (*list)->list_size(); ++row) {
        SCOPED_TRACE(row);
        ASSERT_TRUE((*list)->set_selected(row));
        ASSERT_TRUE(pane.update(0));
        bool price_overflow = row == 5;
        ASSERT_TRUE((*count)->set_text(price_overflow ? "3" : "4"));
        ASSERT_EQ((*count)->get_text(), price_overflow ? "x3" : "x4");
        ASSERT_EQ((*total)->text(), row == 1 || price_overflow ? "0" : "4");
        auto rejected = click_buy();
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_EQ(inventory->currency("money"), before - 3 * wide_price);
        EXPECT_EQ(inventory->has_count_of_item(*item), 15u);
        auto unchanged = report();
        ASSERT_TRUE(unchanged && *unchanged);
        EXPECT_EQ(**unchanged, **status);
    }

    ASSERT_TRUE(pane.dismissed());
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration merchant_purchase(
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

const GameTestRegistration voiceSettings(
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
            auto inputName = saved.get_string("inputMode");
            auto channelName = saved.get_string("channelMode");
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

const GameTestRegistration keybindingSpecificity(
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
        EXPECT_EQ(bindings->actions(Key::A), (Set<InterfaceAction>{InterfaceAction::PlayerLeft}));
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, KeyMod::LShift}),
                  (Set<InterfaceAction>{InterfaceAction::PlayerRight}));
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, KeyMod::LCtrl}),
                  (Set<InterfaceAction>{InterfaceAction::PlayerUp}));
        auto both = KeyMod::LShift | KeyMod::LCtrl;
        EXPECT_EQ(bindings->actions(KeyChord{Key::A, both}),
                  (Set<InterfaceAction>{InterfaceAction::PlayerDown, InterfaceAction::PlayerJump}));
        EXPECT_EQ(bindings->actions(InputEvent{KeyDownEvent{Key::A, both | KeyMod::LAlt}}),
                  (Set<InterfaceAction>{InterfaceAction::PlayerDown, InterfaceAction::PlayerJump}));
        EXPECT_TRUE(bindings->actions(InputEvent{KeyUpEvent{Key::A}}).empty());
        EXPECT_TRUE(bindings->actions(Key::B).empty());
        EXPECT_TRUE(bindings->actions_for_key(Key::B).empty());
        EXPECT_EQ(bindings->actions_for_key(Key::A),
                  (Set<InterfaceAction>{InterfaceAction::PlayerLeft, InterfaceAction::PlayerRight,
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
                  (Set<InterfaceAction>{InterfaceAction::PlayerRight, InterfaceAction::PlayerUp}));
    });

const GameTestRegistration item_slot_indicator(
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
        auto animation_path = File::relative_to(overlay, "slot-indicator.animation");
        ASSERT_TRUE(File::write_file(String(R"({"mode":"stop"})"), animation_path));
        auto root =
            createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "slot.config");
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(**root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto items = (*root)->item_database();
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

        ASSERT_TRUE(File::write_file(String(R"({"mode":"loopForever"})"), animation_path));
        ASSERT_TRUE((*root)->reload());
        auto looping = ItemSlotWidget::create(**context, *item, {});
        ASSERT_TRUE(looping) << looping.error().what();
        ASSERT_TRUE((*looping)->update(2.0f));
        EXPECT_FALSE((*looping)->indicating_new());
        (*looping)->indicate_new();
        ASSERT_TRUE((*looping)->update(2.0f));
        EXPECT_TRUE((*looping)->indicating_new());
    });

#if defined(__linux__)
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
                                      application.appController());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    ASSERT_TRUE(storage) << storage.error().what();
    auto factory = root.player_factory();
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
        [](Uuid) -> std::expected<void, StarException> {
            ADD_FAILURE() << "Unexpected delete";
            return {};
        });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->show());
    auto first = (*pane)->require_child<ButtonWidget>("charSelector1");
    ASSERT_TRUE(first);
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

const GameTestRegistration staleCharacterSelection(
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
    auto owned_root =
        createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "preview.config");
    if (!succeeded(owned_root, "create isolated preview root"))
        return;
    auto& root = **owned_root;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load preview configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}),
                   "initialize preview input bindings"))
        return;
    auto input = Input::create(root);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.appController());
    if (!succeeded(input, "create preview input") ||
        !succeeded(context, "create preview GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()), "initialize preview renderer"))
        return;
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    auto factory = root.player_factory();
    if (!succeeded(storage, "open player storage") || !succeeded(factory, "load player factory"))
        return;

    constexpr std::size_t player_count = 5;
    std::array<String, player_count> const names{"Broken", "Alpha Pilot", "Bravo Pilot",
                                                 "Charlie Pilot", "Delta Pilot"};
    std::array<std::shared_ptr<Player>, player_count> players;
    std::array ids{Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil()};
    static_assert(ids.size() == player_count);
    auto const& broken_name = names[0];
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
        [&](Uuid uuid) -> std::expected<void, StarException> {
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
    auto second_name = (*second)->require_child<LabelWidget>("player");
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
        !succeeded(second_name, "find second character label") ||
        !succeeded(trash, "find writable row delete control") ||
        !fixture.check((*name)->text() == alpha && (*second_name)->text() == bravo &&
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
    auto previously_selected = std::exchange(selected, {});
    if (!succeeded(previously_selected->set_name("Not published"),
                   "mutate the independently selected player") ||
        !click(**first) ||
        !fixture.check(selected && selected != previously_selected,
                       "each selection constructs a fresh player"))
        return;
    auto selected_name = selected->name();
    if (!succeeded(selected_name, "read freshly selected name") ||
        !fixture.check(*selected_name == alpha && (*name)->text() == unchanged,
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
    auto bravo_trash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(bravo_trash, "find the rebound row's delete control") || !click(**bravo_trash) ||
        !fixture.check(deleted == List<Uuid>{ids[2]},
                       "new delete control targets the currently visible UUID") ||
        !filter("   BrAvO   "))
        return;

    String const updated_bravo = "Bravo Updated";
    if (!succeeded(players[2]->set_name(updated_bravo), "change persisted preview name") ||
        !succeeded((*storage)->save_player(*players[2]),
                   "publish a different revision under the same UUID") ||
        !click(**bravo_trash) ||
        !fixture.check(deleted.size() == 1, "a trash control cannot delete the unseen revision") ||
        !click(**first) ||
        !fixture.check(!selected && (*name)->text() == updated_bravo,
                       "a stale click refreshes but does not select the unseen revision"))
        return;
    auto updated_trash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(updated_trash, "find the replaced row's delete control") ||
        !succeeded((*pane)->set_read_only(true), "switch the live pane to read-only") ||
        !fixture.check((*name)->text() == updated_bravo && !(*second)->visibility() &&
                           !(*fourth)->visibility() && !(*create)->visibility(),
                       "read-only filter hides the spare rows and create control") ||
        !click(**updated_trash) || !click(**second) ||
        !fixture.check(deleted.size() == 1 && created == 0,
                       "hidden controls cannot delete or create"))
        return;

    if (!succeeded(players[0]->set_mode_type(PlayerMode::Casual),
                   "repair the failed snapshot's presentation mode") ||
        !succeeded((*storage)->save_player(*players[0]),
                   "publish a replacement for the failed snapshot") ||
        !filter("broken") ||
        !fixture.check((*name)->text() == broken_name && (*first)->visibility(),
                       "a replacement for a failed preview can be displayed") ||
        !filter("bravo") ||
        !succeeded((*name)->set_text(unchanged), "mark the pre-reload binding") ||
        !succeeded(root.hot_reload(), "reload native assets") ||
        !succeeded((*pane)->update(0.0f), "update the selection pane after resource reload") ||
        !fixture.check((*name)->text() == updated_bravo,
                       "root reload invalidates an unchanged saved revision") ||
        !succeeded((*name)->set_text(unchanged), "mark the binding before switching tabs") ||
        !succeeded((*pane)->dismissed(), "leave the selection tab") ||
        !fixture.check(!(*first)->visibility(), "dismissing releases the visible layout") ||
        !succeeded((*pane)->displayed(), "re-enter with the same saved characters"))
        return;
    fixture.check((*search)->get_text().empty() && (*name)->text() == broken_name,
                  "re-entering the pane resets the search and binds the newest snapshots");
}

const GameTestRegistration character_preview_revisions(
    "CharSelectionPane", "PreviewRevisionsStayLocalToTheVisiblePane",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_character_preview_revisions); });
#endif

const GameTestRegistration
    stack_page_visibility("StackWidget", "PageSelectionPreservesVisibleChild",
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
                          });

const GameTestRegistration
    widgetParentLifetime("WidgetBorrow", "ReparentAndDestructionDetachEscapedChild",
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
    buttonGroupLifetime("WidgetBorrow", "ButtonDestructionRemovesWeakGroupEntries",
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
                            (*first)->set_button_group(group, 10);
                            (*second)->set_button_group(group, 20);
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

std::expected<std::shared_ptr<GuiContext>, StarException> textEditorContext(GameTest& fixture) {
    auto configuration = fixture.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto configured = (*configuration)->set("bindings", JsonObject{});
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return GuiContext::create(fixture.root(), {}, {});
}

const GameTestRegistration client_command_routing(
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
        auto owned = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        ASSERT_TRUE((*universe)->warpPlayer(ClientShipWorldId(*uuid)));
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
        StringList network_replies;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (network_replies.empty() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            for (auto& received : client->pull_chat_messages())
                if (received.context.mode == MessageContext::CommandResult)
                    network_replies.push_back(std::move(received.text));
        }
        ASSERT_EQ(network_replies.size(), 1u);
        EXPECT_TRUE(network_replies.front().utf8().starts_with("Server: You are "));
        ASSERT_TRUE((*universe)->close());
    });

std::expected<std::shared_ptr<Font>, StarException> clone_test_font(Assets const& assets,
                                                                    String const& path) {
    auto source = assets.font(path);
    if (!source)
        return std::unexpected(std::move(source.error()));
    return (*source)->clone();
}

const GameTestRegistration replace_named_font(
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

const GameTestRegistration replace_fixed_fonts(
    "FontTextureGroup", "AbsentFixedRolesNeverUsePreviousFaces", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto base = clone_test_font(**assets, "/hobo.ttf");
        ASSERT_TRUE(base) << base.error().what();
        ASSERT_FALSE((*base)->exists(U'中'));
        FontTextureGroup group(fixture.root(), {});
        std::weak_ptr<Font> fallback_lifetime, emoji_lifetime;
        {
            auto fallback = clone_test_font(**assets, "/font/unifont.woff2");
            auto emoji = clone_test_font(**assets, "/font/twemoji.woff2");
            ASSERT_TRUE(fallback) << fallback.error().what();
            ASSERT_TRUE(emoji) << emoji.error().what();
            ASSERT_TRUE((*fallback)->exists(U'中'));
            ASSERT_TRUE((*emoji)->exists(U'☀'));
            fallback_lifetime = *fallback;
            emoji_lifetime = *emoji;
            FontTextureGroup::FontSet first;
            ASSERT_TRUE(first.insert_or_assign("base", *base));
            ASSERT_TRUE(first.insert_or_assign("fallback", *fallback));
            ASSERT_TRUE(first.insert_or_assign("emoji", *emoji));
            ASSERT_TRUE(group.replace_fonts(std::move(first), "base", "fallback", "emoji"));
            auto fallback_width = (*fallback)->width(U'中', 32);
            auto emoji_width = (*emoji)->width(U'☀', 32);
            ASSERT_TRUE(fallback_width);
            ASSERT_TRUE(emoji_width);
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallback_width);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emoji_width);
            FontTextureGroup::FontSet invalid;
            ASSERT_TRUE(invalid.insert_or_assign("base", *base));
            EXPECT_FALSE(group.replace_fonts(std::move(invalid), "base", "fallback",
                                             String(std::string_view("\xff", 1))));
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallback_width);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emoji_width);
        }
        ASSERT_FALSE(fallback_lifetime.expired());
        ASSERT_FALSE(emoji_lifetime.expired());
        FontTextureGroup::FontSet second;
        ASSERT_TRUE(second.insert_or_assign("base", *base));
        ASSERT_TRUE(group.replace_fonts(std::move(second), "base", "fallback", "emoji"));
        EXPECT_TRUE(fallback_lifetime.expired());
        EXPECT_TRUE(emoji_lifetime.expired());
        auto missing = (*base)->width(U'中', 32);
        ASSERT_TRUE(missing);
        EXPECT_EQ(group.glyph_width(U'中', 32).value_or(~0u), *missing);
        EXPECT_FALSE(group.glyph_width(U'☀', 32));  // Cold-start missing-emoji behavior.
    });

const GameTestRegistration trailing_wrap_separator(
    "TextPainter", "TrailingWrapSeparatorDoesNotAddALine", [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto width = (*painter)->stringWidth("Tip");
        ASSERT_TRUE(width);
        TextPositioning position;
        position.wrapWidth = *width;
        auto single_line = (*painter)->determineLineSize("Tip", position);
        ASSERT_TRUE(single_line);
        for (StringView text : {StringView("Tip "), StringView("Tip\t")}) {
            auto block = (*painter)->determineTextSize(text, position);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(*block, *single_line);
        }
        auto lines = (*painter)->wrapTextViews("Tip\n\nTip ", position.wrapWidth);
        ASSERT_TRUE(lines);
        ASSERT_EQ(lines->size(), 3u);
        EXPECT_TRUE((*lines)[1].empty());
        EXPECT_EQ(lines->back().utf8(), "Tip");
    });

const GameTestRegistration
    measurement_fonts("TextPainter", "MeasurementCommandsDoNotMutateTheActiveOrSavedStyle",
                      [](GameTest& fixture) {
                          // No renderer or texture group: even layered directives may only measure.
                          auto painter = TextPainter::create(fixture.root(), {}, {});
                          ASSERT_TRUE(painter) << painter.error().what();
                          TextStyle style;
                          style.font = "hobo";
                          style.fontSize = 32;
                          style.backDirectives = String("?border=1;ff0000");
                          auto active = (*painter)->setTextStyle(style);
                          ASSERT_TRUE(active);
                          ASSERT_TRUE((*painter)->applyCommands("set"));
                          auto primary = (*painter)->glyphWidth(U'i');
                          ASSERT_TRUE(primary);
                          auto other = (*painter)->stringWidth("^font=unifont;i");
                          ASSERT_TRUE(other);
                          ASSERT_NE(*primary, *other);
                          StringView text("^font=unifont,set;i^font=hobo;i^reset;i");
                          auto line = (*painter)->determineLineSize(text, TextPositioning{});
                          ASSERT_TRUE(line) << line.error().what();
                          EXPECT_EQ(line->width(), 2 * *other + *primary);
                          auto block = (*painter)->determineTextSize(text, TextPositioning{});
                          ASSERT_TRUE(block) << block.error().what();
                          EXPECT_EQ(block->width(), line->width());
                          EXPECT_EQ(active->get().font, "hobo");
                          ASSERT_TRUE((*painter)->setFont("unifont"));
                          ASSERT_TRUE((*painter)->reloadFonts());
                          EXPECT_EQ((*painter)->glyphWidth(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->setFont("unifont"));
                          EXPECT_EQ((*painter)->glyphWidth(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->applyCommands("reset"));
                          EXPECT_EQ(active->get().font, "hobo");
                          EXPECT_EQ((*painter)->glyphWidth(U'i').value_or(-1), *primary);
                      });

const GameTestRegistration text_directive_aliases(
    "TextDirectives", "ApplyingStylesDoesNotMutateSharedBorderSyntax", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
        ASSERT_TRUE(context) << context.error().what();
        // Style installation and measurement use real asset-backed fonts without a
        // renderer. Pixel/cache policy is exercised separately in the native GUI gate.
        auto painter = TextPainter::create((*context)->root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        TextStyle style;
        style.directives = String("?border=1;ff0000");
        style.backDirectives = String("?outline=2;00ff00");
        TextStyle alias = style;
        auto const& front_entries = style.directives.entries();
        auto const& back_entries = style.backDirectives.entries();
        ASSERT_FALSE(front_entries.empty());
        ASSERT_FALSE(back_entries.empty());
        auto const& front = style.directives.entry_operation(front_entries.back());
        auto const& back = style.backDirectives.entry_operation(back_entries.back());
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(front));
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(back));
        EXPECT_FALSE(std::get<BorderImageOperation>(front).includeTransparent);
        EXPECT_FALSE(std::get<BorderImageOperation>(back).includeTransparent);
        Image before = Image::filled({2, 2}, {200, 100, 50, 128});
        ASSERT_TRUE(process_image_operation(front, before));

        auto applied = (*painter)->setTextStyle(style);
        ASSERT_TRUE(applied) << applied.error().what();
        auto measured = (*painter)->determineTextSize("Aliased style", TextPositioning{});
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
            process_image_operation(alias.directives.entry_operation(front_entries.back()), after));
        EXPECT_EQ(before.size(), after.size());
        EXPECT_TRUE(std::ranges::equal(before.span(), after.span()));

        ASSERT_TRUE((*painter)->setProcessingDirectives("?border=3;0000ff"));
        ASSERT_TRUE((*painter)->setProcessingDirectives("?outline=4;ffffff", true));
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

const GameTestRegistration panePositionQueryFailure(
    "PaneAnchor", "LuaPositionQueriesFailBeforeChangingAnyAnchorPosition", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration
    guiMousePosition("GuiContext", "OnlyFourMouseEventsConvertFractionalPixels",
                     [](GameTest& fixture) {
                         auto context = textEditorContext(fixture);
                         ASSERT_TRUE(context) << context.error().what();
                         for (InputEvent const& event :
                              {InputEvent{MouseMoveEvent{{999, -999}, {-12.9f, 8.9f}}},
                               InputEvent{MouseButtonDownEvent{MouseButton::Left, {-12.9f, 8.9f}}},
                               InputEvent{MouseButtonUpEvent{MouseButton::Right, {-12.9f, 8.9f}}},
                               InputEvent{MouseWheelEvent{MouseWheel::Down, {-12.9f, 8.9f}}}}) {
                             EXPECT_EQ((*context)->mouse_position(event, 1.25f), (Vec2I{-10, 7}));
                         }
                         for (InputEvent const& event :
                              {InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}},
                               InputEvent{KeyUpEvent{Key::A}}, InputEvent{TextInputEvent{"中"}},
                               InputEvent{ControllerAxisEvent{0, ControllerAxis::LeftX, 0.5f}},
                               InputEvent{ControllerButtonDownEvent{0, ControllerButton::A}},
                               InputEvent{ControllerButtonUpEvent{0, ControllerButton::A}}}) {
                             EXPECT_FALSE((*context)->mouse_position(event, 1.25f));
                         }
                     });

std::expected<std::shared_ptr<TextBoxWidget>, StarException> textEditor(GuiContext& context,
                                                                        String const& text) {
    return TextBoxWidget::create(context, text, "",
                                 [](Widget&) -> std::expected<void, StarException> { return {}; });
}

void sendEditorEvent(TextBoxWidget& editor, InputEvent const& event) {
    auto handled = editor.send_event(event);
    ASSERT_TRUE(handled) << handled.error().what();
    EXPECT_TRUE(*handled);
}

const GameTestRegistration
    textEditorUnicode("TextEditor", "CommittedUnicodeReplacesSelectionWithoutDrawing",
                      [](GameTest& fixture) {
                          auto context = textEditorContext(fixture);
                          ASSERT_TRUE(context) << context.error().what();
                          auto created = textEditor(**context, "A中🙂Z");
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
                          sendEditorEvent(editor, TextInputEvent{"é界"});
                          EXPECT_EQ(editor.get_text(), String("Aé界Z"));
                          EXPECT_EQ(editor.get_cursor_position(), 3);
                          // A second commit inserts rather than replacing the former selection.
                          sendEditorEvent(editor, TextInputEvent{"🙂"});
                          EXPECT_EQ(editor.get_text(), String("Aé界🙂Z"));
                          EXPECT_EQ(editor.get_cursor_position(), 4);
                      });

const GameTestRegistration text_editor_word_navigation(
    "TextEditor", "ControlArrowsCrossBomWhitespaceByCodepoint", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = textEditor(**context, "中a\ufeff🙂b");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        sendEditorEvent(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        for (int expected : {3, 5, 5}) {
            sendEditorEvent(editor, KeyDownEvent{Key::Right, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
        // Backward navigation stops at the preceding word's end, before the separator.
        for (int expected : {2, 0, 0}) {
            sendEditorEvent(editor, KeyDownEvent{Key::Left, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
    });

const GameTestRegistration textEditorSelectionDelete(
    "TextEditor", "RealShiftNavigationAndBothDeletionKeys", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = textEditor(**context, "A中🙂Z");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        sendEditorEvent(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        sendEditorEvent(editor, KeyDownEvent{Key::Right, KeyMod::NoMod});
        sendEditorEvent(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        sendEditorEvent(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        sendEditorEvent(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        sendEditorEvent(editor, TextInputEvent{"界"});
        EXPECT_EQ(editor.get_text(), String("A界Z"));

        auto reset = editor.set_text("A中🙂Z");
        ASSERT_TRUE(reset) << reset.error().what();
        ASSERT_TRUE(*reset);
        ASSERT_TRUE(editor.set_selection(3, 1));
        sendEditorEvent(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        sendEditorEvent(editor, TextInputEvent{"🙂"});
        EXPECT_EQ(editor.get_text(), String("A🙂Z"));
    });

const GameTestRegistration
    textEditorRejectedEdit("TextEditor", "RejectedInputAndDeletionRetainSelection",
                           [](GameTest& fixture) {
                               auto context = textEditorContext(fixture);
                               ASSERT_TRUE(context) << context.error().what();
                               auto created = textEditor(**context, "A中🙂Z");
                               ASSERT_TRUE(created) << created.error().what();
                               auto& editor = **created;
                               ASSERT_TRUE(editor.focus());
                               editor.set_regex("[A-Z中🙂]*");
                               ASSERT_TRUE(editor.set_selection(3, 1));
                               sendEditorEvent(editor, TextInputEvent{"1"});
                               EXPECT_EQ(editor.get_text(), String("A中🙂Z"));
                               EXPECT_EQ(editor.get_cursor_position(), 1);
                               // This succeeds only if the rejected commit retained both selection endpoints.
                               sendEditorEvent(editor, TextInputEvent{"Q"});
                               EXPECT_EQ(editor.get_text(), String("AQZ"));
                               EXPECT_EQ(editor.get_cursor_position(), 2);

                               editor.set_regex("[A-Z中🙂]{3}");
                               ASSERT_TRUE(editor.set_selection(1, 2));
                               sendEditorEvent(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
                               EXPECT_EQ(editor.get_text(), String("AQZ"));
                               EXPECT_EQ(editor.get_cursor_position(), 2);
                               // A rejected deletion must not turn this replacement into an insertion.
                               sendEditorEvent(editor, TextInputEvent{"中"});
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
                               sendEditorEvent(editor, TextInputEvent{"Q"});
                               EXPECT_EQ(editor.get_text(), String("AQ中Z"));
                               EXPECT_EQ(editor.get_cursor_position(), 2);
                           });

const GameTestRegistration textEditorLegacy(
    "TextEditor", "UnselectedEditingFocusAndSubmitRemainUnchanged", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = textEditor(**context, "ab");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        auto unfocused = editor.send_event(TextInputEvent{"ignored"});
        ASSERT_TRUE(unfocused) << unfocused.error().what();
        EXPECT_FALSE(*unfocused);
        EXPECT_EQ(editor.get_text(), String("ab"));
        ASSERT_TRUE(editor.focus());

        sendEditorEvent(editor, TextInputEvent{"中"});
        sendEditorEvent(editor, KeyDownEvent{Key::Left, KeyMod::NoMod});
        sendEditorEvent(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a中"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        sendEditorEvent(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        sendEditorEvent(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        sendEditorEvent(editor, TextInputEvent{"b"});
        EXPECT_EQ(editor.get_text(), String("ba"));
        sendEditorEvent(editor, KeyDownEvent{Key::End, KeyMod::NoMod});
        EXPECT_EQ(editor.get_cursor_position(), 2);

        int submitted = 0;
        editor.set_on_enter_key_callback([&](Widget&) -> std::expected<void, StarException> {
            ++submitted;
            return {};
        });
        sendEditorEvent(editor, KeyDownEvent{Key::Return, KeyMod::NoMod});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba"));
        sendEditorEvent(editor, KeyDownEvent{Key::Return, KeyMod::LShift});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba\n"));
        EXPECT_EQ(editor.get_cursor_position(), 3);
    });

class ScriptTestPane : public BaseScriptPane {
public:
    using BaseScriptPane::construct;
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
    bool scriptsInitialized() const {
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
        createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "chat.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, {}, application.appController());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    auto config = (*assets)->json("/interface/asterbound/chat/chat.config");
    ASSERT_TRUE(config);
    auto scripts = config->get_array("scripts");
    ASSERT_TRUE(scripts);
    scripts->push_back("/observe-chat.lua");
    auto augmented = config->set("scripts", std::move(*scripts));
    ASSERT_TRUE(augmented);
    auto pane = ScriptTestPane::create(**context, *augmented);
    ASSERT_TRUE(pane) << pane.error().what();
    auto lua_root = LuaRoot::create(root);
    ASSERT_TRUE(lua_root);
    ASSERT_TRUE((*pane)->set_lua_root(*lua_root));
    auto root_bindings = lua_bindings::make_root_callbacks(root);
    ASSERT_TRUE(root_bindings);
    ASSERT_TRUE((*pane)->add_callbacks("root", std::move(*root_bindings)));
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
    auto history = (*metadata)->get_metadata("chatHistory");
    EXPECT_EQ(history, (JsonArray{"sent", "previous", "earlier"}));
    ASSERT_TRUE(panes.dismiss_all_panes());
}

const GameTestRegistration chat_history_surface(
    "LuaChat", "ChronologicalBatchesKeepNewestAtBottomAcrossReload",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_chat_history); });
#endif

struct ScriptPaneContext {
    std::shared_ptr<GuiContext> context;
    std::shared_ptr<LuaRoot> luaRoot;
    std::shared_ptr<ScriptTestPane> pane;
};

std::expected<ScriptPaneContext, StarException> scriptPaneContext(GameTest& fixture,
                                                                  bool interactive = true) {
    auto context = textEditorContext(fixture);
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
pane_input_editor(ScriptPaneContext& setup, bool editor_rendering = true) {
    auto editor = textEditor(*setup.context, "A中");
    if (!editor)
        return std::unexpected(std::move(editor.error()));
    if (!editor_rendering)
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
void expectIsolatedPaneError(Function&& operation) {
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

const GameTestRegistration paneErrorIsolation(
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
        auto createdRoot = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        expectIsolatedPaneError([&] { EXPECT_TRUE(manager.update(0.01f)); });
        EXPECT_EQ(healthyUpdates, 1u);
        EXPECT_FALSE(pane->scriptsInitialized());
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
                expectIsolatedPaneError([&] { EXPECT_TRUE(display()); });
            else
                ASSERT_TRUE(display());
            EXPECT_TRUE(manager.is_displayed(pane));
            ASSERT_FALSE(retained.empty());
            auto callback = retained.back();
            pane->dismiss();
            if (failingHook == "dismissed" || failingHook == "uninit")
                expectIsolatedPaneError([&] { EXPECT_TRUE(manager.update(0.01f)); });
            else
                ASSERT_TRUE(manager.update(0.01f));
            EXPECT_FALSE(manager.is_displayed(pane));
            EXPECT_FALSE(pane->scriptsInitialized());
            EXPECT_FALSE(callback.invoke<bool>());
            EXPECT_EQ(dismissals, before + 1);
            EXPECT_NE(std::ranges::find(reached, String(hook)), reached.end());
            failingHook = {};
            ASSERT_TRUE(display());
            EXPECT_TRUE(pane->scriptsInitialized());
            ASSERT_TRUE(pane->call("missing", {}));
            ASSERT_TRUE(manager.dismiss_pane(pane));
            EXPECT_FALSE(retained.back().invoke<bool>());
        }
        ASSERT_TRUE(manager.dismiss_all_panes());
    });

const GameTestRegistration paneErrorDefaults(
    "ScriptPane", "HostDefaultsRecoverButInfrastructureErrorsPropagate", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
        ASSERT_TRUE(setup) << setup.error().what();
        auto& pane = *setup->pane;
        ASSERT_TRUE(pane.displayed());
        auto prepare = [&](String const& method) {
            EXPECT_TRUE(pane.resume_scripts());
            EXPECT_TRUE(pane.evaluate("function " + method +
                                      "() error('intentional pane call failure') end"));
        };
        prepare("invokeFailure");
        expectIsolatedPaneError([&] {
            auto result = pane.call("invokeFailure", {});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scriptsInitialized());
        prepare("cursorOverride");
        expectIsolatedPaneError([&] {
            auto result = pane.cursor_override({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("createTooltip");
        expectIsolatedPaneError([&] {
            auto result = pane.create_tooltip({});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        prepare("onInput");
        expectIsolatedPaneError([&] {
            auto result = pane.send_event(TextInputEvent{"ignored"});
            ASSERT_TRUE(result);
            EXPECT_FALSE(*result);
        });
        EXPECT_FALSE(pane.scriptsInitialized());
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
        EXPECT_TRUE(pane.scriptsInitialized());
        ASSERT_TRUE((*manager)->dismiss_all_panes());
    });

const GameTestRegistration scriptStorage(
    "ScriptPane", "StorageSurvivesLifecycleReloadAndEngineReplacement", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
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

const GameTestRegistration canvasSessionLifetime(
    "ScriptPane", "CanvasCapabilitiesRetireWithoutChangingSurfaceOwnership", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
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

const GameTestRegistration canvasHostLifetime(
    "WidgetBorrow", "CanvasRejectsDestroyedOwnerAndRetiredInterfaceHost", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
        ASSERT_TRUE(host.request_stop());
        EXPECT_FALSE(lua->eval<Json>("return surface:size()"));
    });

const GameTestRegistration widgetMemberLifetime(
    "ScriptPane", "RetiringMemberCallbacksReleasesLuaRootsAndLeavesOldRowsInert",
    [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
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

const GameTestRegistration memberCallbackErrorIsolation(
    "ScriptPane", "MemberCallbackFailureRetiresIssuerNotTargetPane", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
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
        expectIsolatedPaneError([&] { EXPECT_TRUE((*editor)->set_text("failure")); });
        EXPECT_FALSE(setup->pane->scriptsInitialized());
        EXPECT_TRUE((*target)->scriptsInitialized());
        ASSERT_TRUE((*editor)->set_text("retired"));
        setup->pane.reset();
        ASSERT_TRUE((*editor)->set_text("destroyed issuer"));
        ASSERT_TRUE((*target)->dismissed());
    });

const GameTestRegistration componentCallbackOwnership(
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

const GameTestRegistration scriptReloadReentry(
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

const GameTestRegistration scriptShutdownFailure(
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

const GameTestRegistration scriptHiddenInput(
    "ScriptPane", "HiddenDisplayedPaneRejectsInputBeforeScriptHook", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture);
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

const GameTestRegistration scriptTransparentInput(
    "ScriptPane", "NoninteractivePaneRejectsInputAndHitTests", [](GameTest& fixture) {
        auto setup = scriptPaneContext(fixture, false);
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
        auto backEditor = textEditor(*setup->context, "B");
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

const GameTestRegistration scriptInputEditor(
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
        auto editor = textEditor(**context, "A中");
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
        auto actions = (**action).get_array("actions");
        ASSERT_TRUE(actions) << actions.error().what();
        EXPECT_EQ(*actions, (JsonArray{"ChatStop"}));
        auto release = pane.input_json(KeyUpEvent{Key::Backspace});
        ASSERT_TRUE(release) << release.error().what();
        auto releaseActions = release->get_array("actions");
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

const GameTestRegistration scriptPaneBounds(
    "ScriptPane", "WidgetOnlyPaneHasAutomaticOrExplicitRootBounds", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration scriptPaneEstablishedBounds(
    "ScriptPane", "EstablishedRootBoundsIgnoreOffscreenControls", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
        return m_consumes && std::holds_alternative<MouseButtonDownEvent>(event);
    }
private:
    InputOrderPane(GuiContext& context, bool consumes) : Pane(context), m_consumes(consumes) {}
    bool m_consumes;
};

const GameTestRegistration stableHudOrder(
    "ScriptedHud", "PointerConsumptionRaisesWindowsButNotFixedLayers", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration uiWorldScope(
    "LuaUiManager", "WorldAndPlayerTransitionsDropScopedEventsBeforeReleasingNativePane",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration uiInputAndQueue(
    "LuaUiManager", "NativePriorityReloadPairingAndDeferredHandlerEvents", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
            return static_cast<bool>(panes.top_pane({PaneLayer::ModalWindow}));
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
        auto editor = textEditor(**context, "");
        ASSERT_TRUE(editor) << editor.error().what();
        ASSERT_TRUE(b->add_child("editor", *editor));
        ASSERT_TRUE((*editor)->focus());
        auto captured = panes.input_target_panes();
        ASSERT_TRUE(captured) << captured.error().what();
        EXPECT_EQ(*captured, (List<std::shared_ptr<Pane>>{b}));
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
        ASSERT_TRUE(controller.eval<Json>("manager:shutdown()"));
        ASSERT_TRUE(controller.uninit());
        EXPECT_TRUE(instances.empty());
        EXPECT_FALSE(panes.top_pane());
    });

const GameTestRegistration statusPresentation(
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

const GameTestRegistration breathPresentation(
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

const GameTestRegistration bookmarkEditor(
    "LuaBookmarkEditor", "NativeTextEditingIdentityPersistenceAndSessionGuards",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/bookmarks/bookmarkeditor.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->to_object();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        auto textboxLayout =
            (*assets)->json("/interface/windowconfig/editbookmark.config:paneLayout.name");
        ASSERT_TRUE(textboxLayout) << textboxLayout.error().what();
        // Keep the real configured TextBox and production script/domain model. The
        // display-only image/label widgets need a renderer and are covered by GUI smoke.
        paneConfig->set("gui", JsonObject{{"name", *textboxLayout}});
        auto factory = fixture.root().player_factory();
        if (!fixture.check(bool(factory), factory ? "load player factory" : factory.error().what()))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), player ? "create player" : player.error().what()))
            return;
        auto model = (*player)->universe_map();
        model->set_server_uuid(Uuid::nil());
        auto player_callbacks = lua_bindings::make_player_callbacks(fixture.root(), **player);
        if (!fixture.check(bool(player_callbacks), player_callbacks
                                                       ? "create production player callbacks"
                                                       : player_callbacks.error().what()))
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
            if (auto added = editor->add_callbacks("player", *player_callbacks); !added)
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
        sendEditorEvent(**textbox, TextInputEvent{"Saved"});
        ASSERT_TRUE(fixture.root().reload());
        ASSERT_TRUE(editor->call("name", {}));
        EXPECT_EQ((*textbox)->get_text(), String("Saved"));
        sendEditorEvent(**textbox, KeyDownEvent{Key::Return, KeyMod::NoMod});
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
        sendEditorEvent(**textbox, KeyDownEvent{Key::Return, KeyMod::NoMod});
        saved = model->teleport_bookmarks();
        ASSERT_TRUE(saved);
        ASSERT_EQ(saved->size(), 2u);
        auto first_target = TeleportBookmark::from_json(first);
        auto second_target = TeleportBookmark::from_json(second);
        ASSERT_TRUE(first_target);
        ASSERT_TRUE(second_target);
        for (auto const& bookmark : *saved) {
            EXPECT_EQ(bookmark.bookmarkName,
                      bookmark == *first_target ? String("Remote Planet") : String("Duplicate"));
        }
        ASSERT_TRUE(open(first));
        textbox = editor->fetch_child<TextBoxWidget>("name");
        ASSERT_TRUE(textbox);
        ASSERT_TRUE((*textbox)->set_text("Cancelled"));
        sendEditorEvent(**textbox, KeyDownEvent{Key::Escape, KeyMod::NoMod});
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
        EXPECT_EQ((*saved)[0], *first_target);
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
                                                          m_sounds.push_back(sound);
                                                      });
            !added)
            return std::unexpected(std::move(added.error()));
        return callbacks;
    }
private:
    PopupSoundTestPane(GuiContext& context, StringList& sounds)
        : BaseScriptPane(context),
          m_sounds(sounds) {}
    StringList& m_sounds;
};

const GameTestRegistration popupPresentation(
    "LuaPopup", "NativeTitleLatestTextSoundPrecedenceAndReloadLifecycle", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
        auto paneConfig = config->to_object();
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
        auto message = textEditor(**context, "");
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
        auto defaultSounds = defaults->to_array();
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

const GameTestRegistration songbookPresentation(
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
        auto createdRoot = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        auto paneConfig = config->to_object();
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
            auto textbox = textEditor(**context, "");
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
            auto path = (*list)->item_at(index)->data().to_string();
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
            auto path = (*list)->item_at(index)->data().to_string();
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
            auto path = (*list)->item_at(index)->data().to_string();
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

const GameTestRegistration uiRetainedWindow(
    "LuaUiManager", "RetainedDismissalReopensNativeStateButPlayerExpiryAndShutdownDestroy",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
        auto textbox = textEditor(**context, "Retained band Ω");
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

const GameTestRegistration songbookCallbackScope(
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

const GameTestRegistration scriptReloadDuringEditorCallback(
    "ScriptPane", "ReloadDuringNativeTextChangeDefersRetirementUntilOuterScriptReturns",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration uiGlobalActions(
    "LuaUiManager", "LazyGlobalToggleRespectsNativeModalFocusRepeatAndReload",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
            return static_cast<bool>(panes.top_pane({PaneLayer::ModalWindow}));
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
        auto editor = textEditor(**context, "");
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

const GameTestRegistration uiPausePolicy(
    "LuaUiManager", "OnlyDisplayedPauseMenusPauseRegardlessOfOtherModals", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration codexPresentation(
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
        auto createdRoot =
            createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "codex.config");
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
        auto factory = root.player_factory();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto player_callbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(player_callbacks) << player_callbacks.error().what();
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller) << controller.error().what();
        ASSERT_TRUE(controller->set_callbacks("player", *player_callbacks));
        auto empty_lists = controller->eval<Json>(R"LUA(
      local legacy, summaries = player.getCodexList(), player.getCodexSummaries()
      assert(#legacy == 0 and #summaries == 0)
      assert(getmetatable(legacy).__typehint == getmetatable(jarray()).__typehint)
      assert(getmetatable(summaries) == nil)
      return {legacy, summaries}
    )LUA");
        ASSERT_TRUE(empty_lists) << empty_lists.error().what();
        EXPECT_EQ(*empty_lists, (Json(JsonArray{JsonArray{}, JsonObject{}})));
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
        auto first_book = domain->find("zzcodex-one");
        ASSERT_TRUE(first_book);
        EXPECT_EQ(first_book->icon(), String("/interface/codex/iconBook.png"));
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto config = (*assets)->json("/interface/asterbound/codex/codex.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->to_object();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", JsonObject{});
        paneConfig->set("scripts",
                        JsonArray{"/interface/asterbound/codex/codex.lua", "/observe-codex.lua"});
        auto createdPane = BaseScriptPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
        // Actual native controls and domain callbacks; only renderer-dependent label
        // drawing is replaced by the same widget.setText-capable native TextBox.
        for (auto const& name : {String("pageText"), String("titleLabel"), String("pageLabel"),
                                 String("pageNum"), String("selectLabel")}) {
            auto text = textEditor(**context, "");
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
            (*button)->set_button_group(group, entry.first);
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
        auto list_contracts = controller->eval<Json>(R"LUA(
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
        ASSERT_TRUE(list_contracts) << list_contracts.error().what();
        EXPECT_EQ(*list_contracts,
                  (Json(JsonArray{JsonArray{Json()}, JsonObject{{"id", "changed"},
                                                                {"read", true},
                                                                {"nullField", Json()}}})));
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneLayerOccupied", [&](String const&) {
            return static_cast<bool>(panes.top_pane({PaneLayer::ModalWindow}));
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
        auto pending_id = domain->first_unread()->id();
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_FALSE(panes.is_displayed(pane));
        EXPECT_FALSE(domain->is_read(pending_id));
        ASSERT_TRUE(panes.dismiss_pane(*modal));
        ASSERT_TRUE(controller->eval<LuaValue>("CodexUnread.update(manager)"));
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_TRUE(domain->is_read(pending_id));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(pending_id));
        auto queries = pane->call("codexQueries");
        ASSERT_TRUE(queries && *queries);
        // Initial rows and the first read-state change each need one snapshot;
        // no detail query for the other visible title or the hidden species.
        EXPECT_EQ(**queries, (Json(JsonArray{2, 0, JsonArray{pending_id}})));
        auto selected_row = (*list)->selected_widget();
        for (unsigned frame = 0; frame != 8; ++frame)
            ASSERT_TRUE(pane->call("update"));
        auto idle_queries = pane->call("codexQueries");
        ASSERT_TRUE(idle_queries && *idle_queries);
        EXPECT_EQ(**idle_queries, **queries);
        EXPECT_EQ((*list)->selected_widget(), selected_row);
        // Selecting either identical title must retain ID, even when marking it read
        // changes unread-first domain order and synchronously rebuilds the real list.
        auto remaining_id = domain->first_unread()->id();
        ASSERT_EQ((*list)->list_size(), 2u);
        EXPECT_EQ((*list)->item_at(0)->data(), Json(remaining_id));
        ASSERT_TRUE((*list)->set_selected(0));
        EXPECT_TRUE(domain->is_read(remaining_id));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json(remaining_id));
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
        auto without_empty = flags->erase("zzcodex-empty");
        ASSERT_TRUE(without_empty);
        auto first_save = save->set("codexes", std::move(*without_empty));
        ASSERT_TRUE(first_save);
        auto loaded = (*player)->disk_load(*first_save);
        ASSERT_TRUE(loaded) << loaded.error().what();
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String("Reloaded only page"));
        EXPECT_EQ((*pageNumber)->get_text(), String("1 of 1"));
        ASSERT_TRUE((*list)->selected_widget());
        EXPECT_EQ((*list)->selected_widget()->data(), Json("zzcodex-one"));

        // Same UUID, same initial revision, but the selected ID no longer exists.
        auto replacement = (*player)->codexes();
        auto without_book = flags->erase("zzcodex-one");
        ASSERT_TRUE(without_book);
        auto other_save = save->set("codexes", std::move(*without_book));
        ASSERT_TRUE(other_save);
        loaded = (*player)->disk_load(*other_save);
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_NE(replacement->domain_id(), (*player)->codexes()->domain_id());
        EXPECT_EQ(replacement->revision(), (*player)->codexes()->revision());
        auto replacement_lists = controller->eval<bool>(R"LUA(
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
        ASSERT_TRUE(replacement_lists) << replacement_lists.error().what();
        EXPECT_TRUE(*replacement_lists);
        ASSERT_TRUE(pane->call("update"));
        EXPECT_EQ((*text)->get_text(), String(""));
        EXPECT_FALSE((*list)->selected_widget());
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration questTrackerPresentation(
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
        auto createdRoot =
            createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay, "tracker.config");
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
        auto factory = root.player_factory();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.versioning_database();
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
        auto player_callbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(player_callbacks) << player_callbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *player_callbacks));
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
        auto layoutJson = style->get_object("paneLayout");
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
        auto paneConfig = config->to_object();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", *layoutJson);
        auto createdPane = ScriptTestPane::create(**context, Json(*paneConfig));
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
        LuaCallbacks interface;
        bool hasPlayer = true;
        ASSERT_TRUE(interface.register_callback("session", [&] {
            return JsonObject{{"hasPlayer", hasPlayer}};
        }));
        ASSERT_TRUE(pane->add_callbacks("interface", interface));
        // Headless GuiContext has no font painter. Keep actual image/stretch/progress
        // widgets and a native text-capable TextBox; supply its measured bounds here.
        // Real label wrapping and pixels are covered by the renderer-backed GUI run.
        auto label = textEditor(**context, "");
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
        EXPECT_EQ(*frameImage, *style->get_string("expandedCompassFrameImage"));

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
        EXPECT_EQ(*compactCompass, *style->get_string("compassFrameImage"));

        auto acceleration = style->get_float("compassAcceleration");
        auto friction = style->get_float("compassFriction");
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
        auto replacement_callbacks = lua_bindings::make_player_callbacks(root, **replacement);
        ASSERT_TRUE(replacement_callbacks) << replacement_callbacks.error().what();
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *replacement_callbacks));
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
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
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

const GameTestRegistration drawableGeometry(
    "LuaDrawable", "SerializedImagesPreserveGeometryWithoutDoubleCentering", [](GameTest& fixture) {
        auto luaRoot = LuaRoot::create(fixture.root());
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto context = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto metadata = fixture.root().image_metadata_database();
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
    image_widget_layout("ImageWidget", "CenteredTrimAndCeilUseBaseGeometry", [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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

const GameTestRegistration questLogPresentation(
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
        auto createdRoot = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        auto factory = root.player_factory();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.versioning_database();
        ASSERT_TRUE(versions) << versions.error().what();
        auto items = root.item_database();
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
        auto player_callbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(player_callbacks) << player_callbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *player_callbacks));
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
        auto paneConfig = config->to_object();
        ASSERT_TRUE(paneConfig);
        paneConfig->set("gui", JsonObject{});
        auto createdPane = ScriptTestPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
        for (auto const& name :
             {String("lblQuestTitle"), String("lblQuestBody"), String("lblPortraitTitle")}) {
            auto text = textEditor(**context, "");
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
            (*button)->set_button_group(group, entry.first);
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
            auto world = WorldServer::create(root, Vec2U(2048, 2048), *storage);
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
        auto aData = storedA->content.to_object();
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

const GameTestRegistration questDialogs(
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
        auto createdRoot = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        auto factory = root.player_factory();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto versions = root.versioning_database();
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
        auto world = WorldServer::create(root, Vec2U(2048, 2048), *storage);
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
        auto player_callbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(player_callbacks);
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
            return static_cast<bool>(panes.top_pane({PaneLayer::ModalWindow}));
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
                                            if (auto bound = pane->add_callbacks("player",
                                                                                 *player_callbacks);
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
        ASSERT_TRUE(controller->set_callbacks("player", *player_callbacks));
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
            return pane->config().query("questDialog.token").and_then([](Json const& value) {
                return value.to_uint();
            });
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
        auto check_result = []<typename T>(std::expected<T, StarException> const& result,
                                           std::string_view operation,
                                           std::source_location at =
                                               std::source_location::current()) {
            return result ||
                   GameTest::check(false, std::string(operation) + ": " + result.error().what(),
                                   at);
        };
        if (!check_result(domain->preview_dialog(*offered, "complete"),
                          "queue the completion preview") ||
            !check_result(domain->preview_dialog(*offered, "failed"), "queue the failure preview"))
            return;
        auto priority_result = controller->eval<bool>(R"LUA(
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
        if (!check_result(priority_result, "poll dialogs with explicit Lua priorities") ||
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
        if (!check_result(controller->eval<bool>(R"LUA(
      local pending = player.nextQuestDialog({"complete", "offer"})
      assert(pending and pending.kind == "offer", "an acknowledged ephemeral lease is not polled again")
      return true
    )LUA"),
                          "poll after the ephemeral quest retires"))
            return;
        EXPECT_TRUE(domain->dialog_valid(*completionToken));
        auto resolved = domain->dialog_cinema(*completionToken);
        ASSERT_TRUE(resolved) << resolved.error().what();
        EXPECT_EQ(resolved->get_bool("suppressInput"), true);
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
        EXPECT_EQ(repeatView->get_uint("token"), *offerToken);
        auto objective = pane->fetch_child<ImageWidget>("objectivePortraitImage");
        ASSERT_TRUE(objective && *objective);
        EXPECT_NE((*objective)->size(), Vec2I{});
        // This is the generic centralized capability-retirement primitive, not a
        // dialog-specific reload path. Native display membership survives it.
        ASSERT_TRUE(pane->stop_scripts());
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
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
        auto errorToken = errorView->get_uint("token");
        ASSERT_TRUE(errorToken);
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', true)"));
        // A failed quest hook is isolated; the dialog decision and cleanup complete.
        ASSERT_TRUE(controller->eval<LuaValue>(
            Star::format("player.finishQuestDialog({},'cancel')", *errorToken)));
        EXPECT_FALSE(domain->dialog_valid(*errorToken));
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', false)"));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:shutdown()"));
    });

const GameTestRegistration planetTextPresentation(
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
        auto createdRoot = createPrivateOverlayRoot(fixture.rootSettings(), *directory, overlay,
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
        auto paneConfig = config->to_object();
        ASSERT_TRUE(paneConfig);
        // Real LabelWidget construction requires renderInit, even for an empty
        // string. Use a real native TextBox for text/visibility policy, not a mock
        // renderer or callback echo. Label metrics/style pixels are a GUI gate.
        paneConfig->set("gui", JsonObject{});
        auto createdPane = ScriptTestPane::create(**context, Json(*paneConfig));
        ASSERT_TRUE(createdPane);
        auto pane = *createdPane;
        pane->set_anchor(PaneAnchor::Center);
        auto text = textEditor(**context, "");
        ASSERT_TRUE(text);
        (*text)->set_max_width(-1);
        ASSERT_TRUE(pane->add_child("planetText", *text));
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        auto factory = root.player_factory();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto player_callbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(player_callbacks);
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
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
            return WorldServer::create(root, std::move(worldTemplate), *storage);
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
            auto callbacks = lua_bindings::make_world_callbacks(root, world);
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
        auto check_step = [&](ScriptTestPane& subject, GameTimer& expected, float fade,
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
            auto timer_value = (**timer).to_float();
            if (!timer_value)
                return testing::AssertionFailure() << timer_value.error().what();
            if (*timer_value != expected.remaining)
                return testing::AssertionFailure()
                       << "Countdown: " << *timer_value << " != " << expected.remaining;
            if ((*cinematic)->completed() && !ready) {
                float alpha = expected.remaining < fade ? expected.remaining / fade : 1.0f;
                auto actual = subject.evaluate("return storage.alpha");
                if (!actual)
                    return testing::AssertionFailure() << actual.error().what();
                if (!*actual)
                    return testing::AssertionFailure() << "Missing planet alpha";
                auto actualAlpha = (**actual).to_float();
                if (!actualAlpha)
                    return testing::AssertionFailure() << actualAlpha.error().what();
                if (*actualAlpha != alpha)
                    return testing::AssertionFailure()
                           << "Alpha: " << *actualAlpha << " != " << alpha;
            }
            return testing::AssertionSuccess();
        };
        auto step = [&](float dt) { return check_step(*pane, expected, fade, dt); };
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
        auto replacement_callbacks = lua_bindings::make_player_callbacks(root, **replacement);
        ASSERT_TRUE(replacement_callbacks);
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *replacement_callbacks));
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
        ASSERT_TRUE(pane->add_callbacks("player", *player_callbacks));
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
        for (auto [duration, fade_time] :
             {std::pair{0.0f, 0.0f}, std::pair{-0.5f, 0.3f}, std::pair{0.7f, 0.0f},
              std::pair{0.7f, -0.2f}, std::pair{0.7f, 1.3f}}) {
            SCOPED_TRACE(Star::format("duration={}, fade={}", duration, fade_time));
            auto boundaryPane = ScriptTestPane::create(**context, Json(*paneConfig));
            ASSERT_TRUE(boundaryPane) << boundaryPane.error().what();
            auto boundaryText = textEditor(**context, "");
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
                                                      return Json(fade_time);
                                                  return (*assets)->json(path);
                                              }));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("root", std::move(styleInputs)));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("player", *player_callbacks));
            ASSERT_TRUE((*boundaryPane)->add_callbacks("interface", interface));
            ASSERT_TRUE((*boundaryPane)->displayed());
            GameTimer boundary_timer(duration);
            ASSERT_TRUE(startCinema());
            ASSERT_TRUE(check_step(**boundaryPane, boundary_timer, fade_time, 0.0f));
            (*cinematic)->stop();
            for (float dt : {0.0f, -0.1f, 0.1f, 0.2f, 1.0f}) {
                SCOPED_TRACE(dt);
                ASSERT_TRUE(check_step(**boundaryPane, boundary_timer, fade_time, dt));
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

const GameTestRegistration notificationPresentation(
    "LuaNotifications", "OverflowEvictsOldestAndPickupIdentitySurvivesReload",
    [](GameTest& fixture) {
        auto context = textEditorContext(fixture);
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
        auto capacity = maximum->to_uint();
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

const GameTestRegistration mainbarGeometry(
    "LuaMainBar", "PhysicalPolygonTransformsPreserveNativeBoundaryRules", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/interface.config:mainBar");
        ASSERT_TRUE(config);
        auto sizeJson = config->get("size");
        ASSERT_TRUE(sizeJson);
        auto barSize = json_to_vec2i(*sizeJson);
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
                    auto original = json_to_polyi(*polygonJson);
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

const GameTestRegistration main_mixer_volume(
    "MainMixerTest", "InitiallyMutedVolumeRestoresAndTracksLiveConfiguration",
    [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        std::array<String, 3> keys{"sfxVol", "musicVol", "instrumentVol"};
        std::array<Json, 3> previous_values;
        for (std::size_t i = 0; i != keys.size(); ++i) {
            auto value = (*configuration)->get(keys[i]);
            ASSERT_TRUE(value);
            previous_values[i] = std::move(*value);
        }
        auto restore = make_scope_exit([&] {
            for (std::size_t i = 0; i != keys.size(); ++i)
                EXPECT_TRUE((*configuration)->set(keys[i], previous_values[i]));
        });
        for (auto const& key : keys)
            ASSERT_TRUE((*configuration)->set(key, Json(100)));

        std::array<unsigned char, 48> encoded{'R', 'I', 'F', 'F', 40,   0,    0,    0,   'W', 'A',
                                              'V', 'E', 'f', 'm', 't',  ' ',  16,   0,   0,   0,
                                              1,   0,   1,   0,   8,    0,    0,    0,   16,  0,
                                              0,   0,   2,   0,   16,   0,    'd',  'a', 't', 'a',
                                              4,   0,   0,   0,   0xe0, 0x2e, 0xe0, 0x2e};
        auto wav_bytes = std::bit_cast<std::array<char, 48>>(encoded);
        auto audio = Audio::create(std::make_shared<Buffer>(ByteArray(std::span(wav_bytes))),
                                   "main-mixer-volume.wav");
        ASSERT_TRUE(audio);
        auto instance = AudioInstance::create(*audio);
        ASSERT_TRUE(instance);
        (*instance)->set_loops(-1);
        MainMixer main_mixer(fixture.root(), 8, 1);
        ASSERT_TRUE(main_mixer.update(0, true));
        ASSERT_TRUE(main_mixer.mixer()->play(*instance));
        std::array<std::int16_t, 8> output{};
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        ASSERT_TRUE(main_mixer.update(0));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        EXPECT_EQ(output.front(), 0);
        // Perceptual conversion precedes int16 quantization under optimized float math.
        EXPECT_LE(std::abs(static_cast<int>(output.back()) - 10500), 1);
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        EXPECT_TRUE(std::ranges::all_of(output, [](std::int16_t sample) {
            return std::abs(static_cast<int>(sample) - 12000) <= 1;
        }));

        ASSERT_TRUE((*configuration)->set("sfxVol", Json(0)));
        ASSERT_TRUE(main_mixer.update(0));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
        ASSERT_TRUE((*configuration)->set("sfxVol", Json(100)));
        ASSERT_TRUE(main_mixer.update(0));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        EXPECT_TRUE(std::ranges::all_of(output, [](std::int16_t sample) {
            return std::abs(static_cast<int>(sample) - 12000) <= 1;
        }));

        ASSERT_TRUE(main_mixer.update(0, true));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        ASSERT_TRUE((*configuration)->set("sfxVol", Json(0)));
        ASSERT_TRUE(main_mixer.update(0, true));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        ASSERT_TRUE(main_mixer.update(0));
        ASSERT_TRUE(main_mixer.read(output, output.size()));
        EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
        EXPECT_FALSE((*instance)->finished());

        // Muted groups do not decode their settings; unmuting must see the live value.
        ASSERT_TRUE((*configuration)->set("musicVol", Json("invalid")));
        ASSERT_TRUE((*configuration)->set("instrumentVol", Json("invalid")));
        EXPECT_TRUE(main_mixer.update(0, true, true));
        EXPECT_FALSE(main_mixer.update(0, true, false));
        ASSERT_TRUE((*configuration)->set("musicVol", Json(100)));
        EXPECT_FALSE(main_mixer.update(0));
        ASSERT_TRUE((*configuration)->set("instrumentVol", Json(100)));
        EXPECT_TRUE(main_mixer.update(0));
    });
}  // namespace
