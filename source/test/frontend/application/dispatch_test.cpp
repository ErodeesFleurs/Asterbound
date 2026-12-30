import std;
import star.chat_types;
import star.client_command_processor;
import star.main_interface_types;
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
import star.voice;
import star.unicode;
import star.audio;
import star.buffer;
import star.byte_array;
import star.data_stream_devices;
import star.main_mixer;
import star.mixer;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

const GameTestRegistration VOICE_CAPTURE(
    "VoiceSettings", "ChannelChangeDiscardsPartialFrameAndEncodesSingleSubmission",
    [](GameTest& fixture) {
        auto capture = [&](bool switchChannels, std::optional<DataStreamBuffer>& packet) {
            auto created = Voice::create(fixture.root(), {});
            ASSERT_TRUE(created);
            auto& voice = **created;
            ASSERT_TRUE(voice.load_json(JsonObject{{"inputMode", "VoiceActivity"}}, true));
            ASSERT_TRUE(voice.init());
            std::array<std::int16_t, 960> pcm;
            auto bytes = std::span(reinterpret_cast<std::uint8_t*>(pcm.data()),
                                   pcm.size() * sizeof(std::int16_t));
            if (switchChannels) {
                ASSERT_TRUE(voice.load_json(JsonObject{{"channelMode", "Stereo"}}, true));
                pcm.fill(12000);
                voice.read_audio_data(bytes.first(bytes.size() / 2));  // Partial stereo frame.
                ASSERT_TRUE(voice.load_json(JsonObject{{"channelMode", "Mono"}}, true));
            }
            pcm.fill(-9000);
            voice.read_audio_data(bytes);
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do {
                auto sent = voice.send(packet.emplace());
                ASSERT_TRUE(sent);
                if (*sent)
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL() << "Single full capture frame was not encoded";
        };
        std::optional<DataStreamBuffer> reference;
        std::optional<DataStreamBuffer> switched;
        ASSERT_NO_FATAL_FAILURE(capture(false, reference));
        ASSERT_NO_FATAL_FAILURE(capture(true, switched));
        EXPECT_EQ(reference->data(), switched->data());
    });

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

TEST(FaultNotifications, IgnoresStartupAndCoalescesUntilVisibleCooldownExpires) {
    Logger logger;
    ASSERT_TRUE(logger.warn_exception("startup", StarException("old")));
    FaultNotifications notices(logger);
    EXPECT_EQ(notices.poll(logger, 2.0f), 0u);
    ASSERT_TRUE(logger.warn_exception("render", StarException("first")));
    EXPECT_EQ(notices.poll(logger, 0.1f), 1u);
    ASSERT_TRUE(logger.warn_exception("render", StarException("first")));
    ASSERT_TRUE(logger.warn_exception("render", StarException("second")));
    ASSERT_TRUE(logger.warn_exception("render", StarException("third")));
    EXPECT_EQ(notices.poll(logger, 10.0f), 0u);
    EXPECT_EQ(notices.poll(logger, 5.0f), 2u);
    EXPECT_EQ(notices.poll(logger, 20.0f), 0u);
    ASSERT_TRUE(logger.warn_exception("render", StarException("pending")));
    logger.reset_exception_repeats();
    EXPECT_EQ(notices.poll(logger, 20.0f), 0u);
}

void exercise_local_faults(ClientCommandProcessor& commands, Logger& logger) {
    logger.reset_exception_repeats();
    auto empty = commands.handle_command("/faults");
    ASSERT_TRUE(empty);
    EXPECT_EQ(*empty, (StringList{"No recent local faults."}));
    ASSERT_TRUE(logger.warn_exception("earlier", StarException("Older failure")));
    std::string wide;
    for (unsigned i = 0; i < 200; ++i)
        wide += "雪";
    ASSERT_TRUE(logger.warn_exception("middle", StarException(wide)));
    ExceptionSummary summary;
    summary.reason = "/scripts/tool.lua:12: Invalid ^red;value\x1b; at /home/private/file\nforged";
    summary.asset = "/items/test.png?replace;abc=def";
    summary.assetProvider = "asset source '/home/private/mod', friendlyName 'Art', name 'mod-art'";
    summary.imageCall = std::make_shared<ExceptionSummary::ImageCall>(
        "/scripts/tool.lua", 12, "asset source 'C:\\private\\mod', name 'Tool'", "imageSize");
    summary.locations.push_back({"/scripts/tool.lua", 12, summary.imageCall->provider});
    summary.locations.push_back({"/scripts/action.lua", 77,
                                 "asset source '/private', friendlyName '^bad;\x1b;\nforged'"});
    auto error = StarException("hidden").with_summary(std::move(summary));
    FaultCircuit circuit;
    for (unsigned i = 0; i < 3; ++i) {
        ASSERT_FALSE(circuit.blocked(logger));
        ASSERT_TRUE(circuit.failure(logger, "render\x1b;^red;\rforged", error));
    }
    auto newest = commands.handle_command("/FaUlTs");
    ASSERT_TRUE(newest);
    ASSERT_EQ(newest->size(), 1u);
    auto const& text = newest->front().utf8();
    EXPECT_NE(text.find("x3 | trips: 1"), text.npos);
    EXPECT_NE(text.find("Invalid value"), text.npos);
    EXPECT_NE(text.find("雪..."), text.npos);
    EXPECT_EQ(text.find(wide), text.npos);
    EXPECT_TRUE(utf8_length(text));
    EXPECT_NE(text.find("Asset: test.png (provider: Art)"), text.npos);
    EXPECT_NE(text.find("Requester: tool.lua:12 (provider: Tool)"), text.npos);
    EXPECT_EQ(text.find_first_of("^\x1b\r\\"), text.npos);
    EXPECT_EQ(text.find("forged"), text.npos);
    EXPECT_EQ(text.find("private"), text.npos);
    EXPECT_EQ(text.find("Older failure"), text.npos);
    EXPECT_NE(text.find("/faults 2"), text.npos);
    auto older = commands.handle_command("/faults 2");
    ASSERT_TRUE(older);
    ASSERT_EQ(older->size(), 1u);
    EXPECT_NE(older->front().utf8().find("Older failure"), text.npos);
    EXPECT_EQ(older->front().utf8().find("Invalid"), text.npos);
    auto invalid = commands.handle_command("/faults 18446744073709551616^red;");
    ASSERT_TRUE(invalid);
    EXPECT_EQ(*invalid, (StringList{"Usage: /faults [page number]"}));
}

const GameTestRegistration CLIENT_COMMAND_ROUTING(
    "ClientCommandProcessor", "MacroPathAndLocalBeforeServerDispatch", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"op":"add","path":"/genericScriptContexts/commandProbe","value":"/commandProbe.lua"}])"),
            File::relative_to(overlay, "player.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      for _, name in ipairs({"/DeBuG", "/Probe", "/probe", "/faults"}) do
        message.setHandler(name, function(_, isLocal, args)
          assert(isLocal)
          return "local:" .. args
        end)
      end
    end
  )LUA"),
                                     File::relative_to(overlay, "commandProbe.lua")));
        auto settings = fixture.root_settings();
        settings.quiet = false;
        settings.logLevel = LogLevel::Warn;
        auto owned = create_private_overlay_root(std::move(settings), *directory, overlay,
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
                      {"FaUlTs", {"shadowed faults"}},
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

        exercise_local_faults(commands, root.logger());

        for (String const& command : {String("/serverwhoami"), String("/NotACommand arg")}) {
            auto forwarded = commands.handle_command(command);
            ASSERT_TRUE(forwarded);
            EXPECT_TRUE(forwarded->empty());
        }
        StringList networkReplies;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (networkReplies.size() < 2 && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            for (auto& received : client->pull_chat_messages())
                if (received.context.mode == MessageContext::CommandResult)
                    networkReplies.push_back(std::move(received.text));
        }
        ASSERT_EQ(networkReplies.size(), 2u);
        EXPECT_TRUE(networkReplies.front().utf8().starts_with("Server: You are "));
        EXPECT_EQ(networkReplies.back(),
                  "Unknown command '/NotACommand'. Type /help for a list of available commands.");
        ASSERT_TRUE((*universe)->close());
    });

const GameTestRegistration MAIN_MIXER_FOCUS(
    "MainMixerTest", "OutputFadeReversesAcrossBuffersAndKeepsStereoAligned",
    [](GameTest& fixture) {
        MainMixer mixer(fixture.root(), 1000, 2);
        std::array<std::int16_t, 220> output;
        auto read = [&](std::size_t frames, bool muted) {
            output.fill(123);
            return mixer.read(
                output, frames,
                [](std::span<std::int16_t> data, std::size_t frames,
                   unsigned) -> std::expected<void, StarException> {
                    for (std::size_t i = 0; i < frames; ++i) {
                        data[2 * i] = 10000;
                        data[2 * i + 1] = -10000;
                    }
                    return {};
                },
                muted);
        };
        ASSERT_TRUE(read(1, false));
        EXPECT_EQ(output[0], 10000);
        ASSERT_TRUE(read(20, true));
        EXPECT_EQ(output[38], 6000);
        EXPECT_EQ(output[39], -6000);
        EXPECT_EQ(output[40], 123);
        ASSERT_TRUE(read(10, false));
        EXPECT_EQ(output[0], 6100);
        EXPECT_EQ(output[19], -7000);
        ASSERT_TRUE(read(40, true));
        EXPECT_EQ(output[66], 200);
        EXPECT_EQ(output[68], 0);
        EXPECT_EQ(output[79], 0);
        EXPECT_EQ(output[80], 123);
        ASSERT_TRUE(read(110, false));
        EXPECT_EQ(output[0], 100);
        EXPECT_EQ(output[197], -9900);
        EXPECT_EQ(output[199], -10000);
        EXPECT_EQ(output.back(), -10000);
    });

const GameTestRegistration MAIN_MIXER_BACKGROUND(
    "MainMixerTest", "BackgroundStartupConsumesVoiceAndSilencesEchoTail", [](GameTest& fixture) {
        auto voice = Voice::create(fixture.root(), {});
        ASSERT_TRUE(voice);
        auto speaker = (*voice)->speaker(1);
        ASSERT_TRUE(speaker);
        // A mono 48 kHz Opus packet encoding two opposite impulses, no capture device.
        static constexpr char PACKET[] = "\x01\x00\x13\x00\x00\x00"
                                         "\x48\x82\x8a\xd9\xf7\xf3\x32\x56\x3c\x1f"
                                         "\x2a\x4c\xf6\x76\xd5\xeb\x7e\x40\xa0";
        for (int i = 0; i < 6; ++i)
            ASSERT_EQ((*voice)->receive(*speaker, {PACKET, sizeof(PACKET) - 1}), true);
        ASSERT_TRUE((*speaker)->playing);
        MainMixer mixer(fixture.root(), 44100, 2);
        auto engine = mixer.mixer();
        ASSERT_TRUE(engine->add_effect("delay", engine->echo(0.2f, 1, 0.5f), 0));
        std::array<std::int16_t, 8820> output;
        bool heardVoice = false;
        auto mixVoice = [&](std::span<std::int16_t> data, std::size_t frames,
                            unsigned channels) -> std::expected<void, StarException> {
            (*voice)->mix(data, frames, channels);
            heardVoice |= std::ranges::any_of(data, [](auto sample) { return sample != 0; });
            return {};
        };
        for (int i = 0; i < 4; ++i) {
            ASSERT_TRUE(mixer.read(output, 4410, mixVoice, true));
            EXPECT_TRUE(std::ranges::all_of(output, [](auto sample) { return sample == 0; }));
        }
        EXPECT_TRUE(heardVoice);
        EXPECT_FALSE((*speaker)->playing);
        // Only a delayed repeat remains. Muting did not freeze the effect's history.
        ASSERT_TRUE(mixer.read(output, 4410, mixVoice, false));
        EXPECT_TRUE(std::ranges::any_of(output, [](auto sample) { return sample != 0; }));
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

        for (auto group : {MixerGroup::Effects, MixerGroup::Music, MixerGroup::Cinematic,
                           MixerGroup::Instruments}) {
            MainMixer background(fixture.root(), 8, 1);
            auto clip = AudioInstance::create(*audio);
            ASSERT_TRUE(clip);
            (*clip)->set_mixer_group(group);
            ASSERT_TRUE(background.mixer()->play(*clip));
            ASSERT_TRUE(background.read(output, output.size(), {}, true));
            EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
            EXPECT_TRUE((*clip)->finished());
            ASSERT_TRUE(background.read(output, output.size()));
            EXPECT_EQ(output, (std::array<std::int16_t, 8>{}));
        }
    });

}  // namespace
