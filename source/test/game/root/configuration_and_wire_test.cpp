import std;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.format;
import star.root_base;
import star.configuration;
import star.root;
import star.algorithm;
import star.input;
import star.input_event;
import star.input_lua_bindings;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.string;
import star.game_types;
import star.map;
import star.vector;
import star.inventory_types;
import star.player_types;
import star.item_descriptor;
import star.light_source;
import star.lua_game_converters;
import star.uuid;
import star.warping;
import star.data_stream_devices;
import star.byte_array;
import star.data_stream_extra;
import star.encode;

#include "gtest/gtest.h"

using namespace Star;

namespace {

const GameTestRegistration
    INPUT_TICK_STATE("InputBindings", "KeySnapshotsAndMousePositionsBelongToOneLogicTick",
                     [](GameTest& fixture) {
                         auto created = Input::create(fixture.root());
                         ASSERT_TRUE(created) << created.error().what();
                         auto& input = **created;

                         input.handle_input(KeyDownEvent{Key::K, KeyMod::Caps});
                         input.handle_input(KeyUpEvent{Key::K}, true);
                         input.handle_input(KeyUpEvent{Key::K});
                         input.handle_input(KeyDownEvent{Key::K, KeyMod::LCtrl});
                         input.handle_input(KeyDownEvent{Key::K, KeyMod::LCtrl | KeyMod::Num});
                         EXPECT_EQ(input.key_down(Key::K, {}), 3u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::NoMod), 1u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::Caps), 1u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::LCtrl), 2u);
                         EXPECT_EQ(input.key_down(Key::K, KeyMod::LCtrl | KeyMod::Num), 1u);
                         EXPECT_FALSE(input.key_down(Key::K, KeyMod::RCtrl));
                         EXPECT_FALSE(input.key_down(Key::K, KeyMod::LCtrl | KeyMod::Scroll));
                         EXPECT_EQ(input.key_up(Key::K), 1u);
                         EXPECT_TRUE(input.key_held(Key::K));

                         constexpr auto BUTTON = MouseButton::Right;
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(1, 2)});
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(3, 4)}, true);
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(5, 6)});
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(7, 8)});
                         EXPECT_EQ(input.mouse_down(BUTTON).size(), 2u);
                         EXPECT_EQ(input.mouse_up(BUTTON).size(), 1u);
                         EXPECT_EQ(input.input_events_this_frame().size(), 9u);
                         EXPECT_TRUE(input.input_events_this_frame()[1].second);
                         input.finish_tick();
                         EXPECT_TRUE(input.key_held(Key::K));
                         EXPECT_FALSE(input.key_down(Key::K, {}));
                         EXPECT_FALSE(input.key_up(Key::K));
                         EXPECT_TRUE(input.mouse_held(BUTTON));
                         EXPECT_TRUE(input.mouse_down(BUTTON).empty());
                         EXPECT_TRUE(input.mouse_up(BUTTON).empty());
                         EXPECT_TRUE(input.input_events_this_frame().empty());
                         input.handle_input(MouseButtonUpEvent{BUTTON, Vec2F(9, 10)});
                         input.handle_input(MouseButtonDownEvent{BUTTON, Vec2F(11, 12)});
                         ASSERT_EQ(input.mouse_up(BUTTON).size(), 1u);
                         EXPECT_EQ(input.mouse_up(BUTTON).front(), Vec2F(9, 10));
                         ASSERT_EQ(input.mouse_down(BUTTON).size(), 1u);
                         EXPECT_EQ(input.mouse_down(BUTTON).front(), Vec2F(11, 12));
                         EXPECT_EQ(input.mouse_position(), Vec2F(11, 12));

                         input.set_text_input_active(true);
                         input.handle_input(KeyDownEvent{Key::X, KeyMod::NoMod});
                         input.handle_input(KeyUpEvent{Key::K}, true);
                         EXPECT_FALSE(input.key_down(Key::X, {}));
                         EXPECT_FALSE(input.key_held(Key::K));
                         EXPECT_EQ(input.key_up(Key::K), 1u);
                     });

const GameTestRegistration INPUT_SOURCE_ATTRIBUTION(
    "InputBindings", "PressAttributionSurvivesRepeatsTiesAndOtherDevices", [](GameTest& fixture) {
        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto previous = (*config)->get("modBindings");
        ASSERT_TRUE(previous);
        auto restore =
            make_scope_exit([&] { EXPECT_TRUE((*config)->set("modBindings", *previous)); });
        Json chord = JsonObject{{"type", "key"}, {"value", "A"}, {"mods", JsonArray{"LCtrl"}}};
        Json alternate = JsonObject{{"type", "key"}, {"value", "A"}, {"mods", JsonArray{"LShift"}}};
        Json mouse =
            JsonObject{{"type", "mouse"}, {"value", "MouseLeft"}, {"mods", JsonArray{"LCtrl"}}};
        Json pad = JsonObject{{"type", "controller"}, {"value", "X"}, {"controller", 3}};
        Json otherPad = JsonObject{{"type", "controller"}, {"value", "X"}, {"controller", 4}};
        Json plain = JsonObject{{"type", "key"}, {"value", "A"}};
        // Legacy mod-binding selection ignores lock state even for a named lock.
        Json otherKey = JsonObject{{"type", "key"}, {"value", "B"}, {"mods", JsonArray{"Caps"}}};
        ASSERT_TRUE(
            (*config)->set("modBindings",
                           JsonObject{{"opensb",
                                       JsonObject{{"editingCopyItemJson",
                                                   JsonArray{chord, chord, alternate, mouse, pad}},
                                                  {"zoomIn", JsonArray{chord, otherPad}},
                                                  {"zoomOut", JsonArray{plain, otherKey}}}}}));
        auto created = Input::create(fixture.root());
        ASSERT_TRUE(created) << created.error().what();
        auto& input = **created;
        String const category = "opensb";
        String const action = "editingCopyItemJson";
        input.handle_input(KeyDownEvent{Key::B, KeyMod::NoMod});
        input.handle_input(KeyDownEvent{Key::A, KeyMod::LCtrl | KeyMod::LShift});
        input.handle_input(KeyDownEvent{Key::A, KeyMod::NoMod});
        EXPECT_EQ(input.bind_down(category, action), 2u);
        EXPECT_EQ(input.bind_down(category, "zoomIn"), 2u);
        EXPECT_EQ(input.bind_down(category, "zoomOut"), 1u);
        EXPECT_EQ(input.get_tag("clipboard"), 1u);
        input.handle_input(ControllerButtonDownEvent{3, ControllerButton::X});
        input.handle_input(KeyUpEvent{Key::A}, true);
        input.handle_input(KeyUpEvent{Key::A});
        EXPECT_TRUE(input.bind_held(category, action));
        EXPECT_EQ(input.bind_up(category, action), 1u);
        EXPECT_FALSE(input.bind_held(category, "zoomIn"));
        EXPECT_TRUE(input.bind_held(category, "zoomOut"));
        EXPECT_FALSE(input.bind_up(category, "zoomOut"));

        input.finish_tick();
        input.handle_input(ControllerButtonDownEvent{4, ControllerButton::X});
        input.handle_input(ControllerButtonUpEvent{4, ControllerButton::X}, true);
        input.handle_input(ControllerButtonUpEvent{4, ControllerButton::X});
        EXPECT_TRUE(input.bind_held(category, action));
        EXPECT_FALSE(input.bind_up(category, action));
        EXPECT_EQ(input.bind_up(category, "zoomIn"), 1u);
        input.handle_input(ControllerButtonUpEvent{3, ControllerButton::X});
        EXPECT_FALSE(input.bind_held(category, action));
        EXPECT_EQ(input.bind_up(category, action), 1u);
        EXPECT_TRUE(input.clipboard_allowed());
        input.finish_tick();
        EXPECT_FALSE(input.clipboard_allowed());

        input.handle_input(KeyDownEvent{Key::LCtrl, KeyMod::LCtrl}, true);
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_TRUE(input.clipboard_allowed());
        ASSERT_TRUE(input.set_binds(category, action, JsonArray{mouse}));
        EXPECT_FALSE(input.clipboard_allowed());
        EXPECT_FALSE(input.mouse_held(MouseButton::Left));
        EXPECT_EQ(input.input_events_this_frame().size(), 2u);
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_TRUE(input.bind_held(category, action));
        input.clear_input_state();
        EXPECT_FALSE(input.clipboard_allowed());
        {
            auto unlock = input.unlock_clipboard();
            input.clear_input_state();
            EXPECT_TRUE(input.clipboard_allowed());
        }
        EXPECT_FALSE(input.clipboard_allowed());
        EXPECT_TRUE(input.input_events_this_frame().empty());
        input.handle_input(MouseButtonDownEvent{MouseButton::Left, {}});
        EXPECT_FALSE(input.bind_down(category, action));
    });

TEST(ConfigurationTest, ProtectsOnlyTheParsedVersionRoot) {
    Json initial =
        JsonObject{{"configurationVersion", JsonObject{{"client", 1}}}, {"nested", JsonObject{}}};
    Configuration config(initial, initial);
    EXPECT_EQ(config.get_path(""), initial);
    EXPECT_FALSE(config.set("configurationVersion", {}));
    for (String const& path :
         {String(""), String("configurationVersion"), String("configurationVersion.client")}) {
        SCOPED_TRACE(path.utf8());
        EXPECT_FALSE(config.set_path(path, 2));
        EXPECT_FALSE(config.set_path(path, {}));
    }
    for (String const& path :
         {String(".nested"), String("nested..field"), String("nested[not-an-index]")}) {
        auto expectedError = initial.set_path(path, 2);
        ASSERT_FALSE(expectedError);
        auto result = config.set_path(path, 2);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().what(), expectedError.error().what());
    }
    EXPECT_EQ(config.snapshot().revision, 0u);
    EXPECT_EQ(config.current_configuration(), initial);

    ASSERT_TRUE(config.set_path("configurationVersion]extra", false));
    EXPECT_EQ(config.get("configurationVersion]extra"), Json(false));
    ASSERT_TRUE(config.set_path("nested.configurationVersion", 0));
    EXPECT_EQ(config.get_path("nested.configurationVersion"), Json(0));
    ASSERT_TRUE(config.set("configurationVersion.client", 2));
    EXPECT_EQ(config.get_path("configurationVersion.client"), Json(1));
    EXPECT_EQ(config.get("configurationVersion.client"), Json(2));
    ASSERT_TRUE(config.set("", 3));
    EXPECT_EQ(config.get(""), Json(3));
    ASSERT_TRUE(config.set("", {}));
    EXPECT_EQ(config.get("", 4), Json(4));
}

TEST(ConfigurationTest, RetainsSnapshotsAndCommitsOnlySuccessfulWrites) {
    Json initial = JsonObject{{"nullable", Json{}}, {"items", JsonArray{1}}};
    Configuration config(initial, initial);
    auto original = config.snapshot();
    EXPECT_EQ(config.get("nullable", 2), Json{});
    EXPECT_EQ(config.get_path("nullable", 2), Json{});
    EXPECT_EQ(config.get("missing", 2), Json(2));
    EXPECT_EQ(config.get_path("items[9]", 2), Json(2));

    ASSERT_TRUE(config.set_path("items[0]", 0));
    auto changed = config.snapshot();
    EXPECT_EQ(changed.revision, original.revision + 1);
    EXPECT_EQ(changed.value.query("items[0]"), Json(0));
    ASSERT_TRUE(config.set_path("items[0]", {}));
    ASSERT_TRUE(config.set("missing", {}));
    EXPECT_FALSE(config.set_path("missing", {}));
    auto afterErases = config.snapshot();
    EXPECT_EQ(afterErases.revision, changed.revision + 2);
    EXPECT_EQ(afterErases.value.get("items"), Json(JsonArray{}));
    EXPECT_EQ(changed.value.query("items[0]"), Json(0));
    EXPECT_EQ(original.value, initial);
    EXPECT_EQ(config.get_default("items"), Json(JsonArray{1}));
}

TEST(ConfigurationTest, LiteralEditsDistinguishMissingParentsNullLeavesAndNumericTypes) {
    String const group = "controls.v2", action = "[jump]", leaf = "key";
    std::array keys{std::cref(group), std::cref(action), std::cref(leaf)};
    Json initial = JsonObject{{group, 7}, {"sibling", true}};
    Configuration config(initial, initial);
    ASSERT_TRUE(config.set_object_path(keys, {}));  // Erasing below a scalar keeps that scalar.
    EXPECT_EQ(config.snapshot().value, initial);
    ASSERT_TRUE(config.set_object_path(keys, 1));
    auto saved = config.snapshot();
    EXPECT_EQ(saved.revision, 2u);
    ASSERT_TRUE(config.set_object_path(keys, 1.0));
    auto readLeaf = [&](Json const& root) {
        return root.get(group)
            .and_then([&](Json const& obj) { return obj.get(action); })
            .and_then([&](Json const& obj) { return obj.get(leaf); });
    };
    auto before = readLeaf(saved.value);
    auto after = readLeaf(config.current_configuration());
    ASSERT_TRUE(before);
    ASSERT_TRUE(after);
    EXPECT_EQ(before->type(), Json::Type::Int);
    EXPECT_EQ(after->type(), Json::Type::Float);
    ASSERT_TRUE(config.set_object_path(keys, {}));
    ASSERT_TRUE(config.set_object_path(keys, {}));
    EXPECT_EQ(config.snapshot().revision, 5u);
    EXPECT_EQ(config.get(group), Json(JsonObject{{action, JsonObject{}}}));
    EXPECT_EQ(config.get("sibling"), Json(true));

    Json nullable = JsonObject{{group, JsonObject{{action, JsonObject{{leaf, Json{}}}}}}};
    Configuration explicitNull(nullable, nullable);
    ASSERT_TRUE(explicitNull.set_object_path(keys, {}));
    EXPECT_EQ(explicitNull.get(group), Json(JsonObject{{action, JsonObject{}}}));
    Configuration invalid({}, JsonArray{});
    EXPECT_FALSE(invalid.set_object_path(keys, {}));
    EXPECT_EQ(invalid.snapshot().revision, 0u);
}

const GameTestRegistration
    LIGHT_SOURCE_DEFAULTS("LightSourceTest", "SafeAggregateDefaults", [](GameTest& fixture) {
        static_assert(std::is_aggregate_v<LightSource>);
        LightSource lightSource;
        fixture.check(lightSource.position == Vec2F(), "default position is the origin");
        fixture.check(lightSource.color == Vec3F(), "default color is black");
        fixture.check(lightSource.type == LightType::Spread, "default light type is Spread");
        fixture.check(lightSource.pointBeam == 0.0f, "default beam strength is zero");
        fixture.check(lightSource.beamAngle == 0.0f, "default beam angle is zero");
        fixture.check(lightSource.beamAmbience == 0.0f, "default beam ambience is zero");
    });

const GameTestRegistration
    LIGHT_SOURCE_WIRE("LightSourceTest", "LegacyWireAndTruncatedRead", [](GameTest& fixture) {
        static_assert(stream_readable<LightSource> && stream_writable<LightSource>);

        auto sameLightSource = [](LightSource const& actual, LightSource const& expected) {
            return actual.position == expected.position && actual.color == expected.color &&
                   actual.type == expected.type && actual.pointBeam == expected.pointBeam &&
                   actual.beamAngle == expected.beamAngle &&
                   actual.beamAmbience == expected.beamAmbience;
        };

        // Two position floats, three color floats, one type byte, then three beam floats.
        LightSource lightSource{Vec2F(1.0f, -2.0f),
                                Vec3F(0.25f, 0.5f, 0.75f),
                                LightType::Spread,
                                2.0f,
                                -1.0f,
                                0.125f};
        auto checkWire = [&](LightType type, std::string_view hex) {
            lightSource.type = type;
            auto legacyWire = hex_decode(hex);
            auto encoded = DataStreamBuffer::serialize(lightSource);
            if (!encoded) {
                fixture.check(false, encoded.error().what());
                return;
            }
            fixture.check(*encoded == legacyWire, "encoded light source matches legacy bytes");
            auto decoded = DataStreamBuffer::deserialize<LightSource>(legacyWire.span());
            if (!decoded) {
                fixture.check(false, decoded.error().what());
                return;
            }
            fixture.check(sameLightSource(*decoded, lightSource),
                          "legacy light source decodes all six fields");
        };
        checkWire(LightType::Spread,
                  "3f800000c00000003e8000003f0000003f4000000040000000bf8000003e000000");
        checkWire(LightType::Point,
                  "3f800000c00000003e8000003f0000003f4000000140000000bf8000003e000000");
        checkWire(LightType::PointAsSpread,
                  "3f800000c00000003e8000003f0000003f4000000240000000bf8000003e000000");

        auto legacyWire =
            hex_decode("3f800000c00000003e8000003f0000003f4000000240000000bf8000003e000000");
        LightSource const original{Vec2F(-4.0f, 8.0f),
                                   Vec3F(0.75f, 0.25f, 0.5f),
                                   LightType::Point,
                                   3.0f,
                                   1.0f,
                                   0.5f};
        for (std::size_t size = 0; size < legacyWire.size(); ++size) {
            auto retained = original;
            if (DataStreamBuffer::deserialize(retained, legacyWire.span().first(size)))
                fixture.check(false, std::format("truncated legacy prefix of {} bytes was accepted",
                                                 size));
            if (!sameLightSource(retained, original))
                fixture
                    .check(false,
                           std::
                               format("truncated legacy prefix of {} bytes changed the destination",
                                      size));
        }
    });

const GameTestRegistration
    LIGHT_SOURCE_CONFIG("LightSourceTest", "LegacyAssetNamesAndFallback", [](GameTest& fixture) {
        fixture.check(parse_light_type(JsonObject{}) == LightType::Spread,
                      "missing light type defaults to Spread");
        fixture.check(parse_light_type(JsonObject{{"pointLight", false}}) == LightType::Spread,
                      "pointLight false selects Spread");
        fixture.check(parse_light_type(JsonObject{{"pointLight", true}}) == LightType::Point,
                      "pointLight true selects Point");
        fixture.check(parse_light_type(JsonObject{{"lightType", "Spread"}, {"pointLight", true}}) ==
                          LightType::Spread,
                      "explicit Spread takes precedence over pointLight true");
        fixture.check(parse_light_type(JsonObject{{"lightType", "Point"}}) == LightType::Point,
                      "explicit Point is accepted");
        fixture.check(parse_light_type(
                          JsonObject{{"lightType", "PointAsSpread"}, {"pointLight", "ignored"}}) ==
                          LightType::PointAsSpread,
                      "explicit PointAsSpread takes precedence over malformed pointLight");
        fixture.check(!parse_light_type(JsonObject{{"lightType", "unknown"}, {"pointLight", true}}),
                      "unknown light type does not fall back to pointLight");
        fixture.check(!parse_light_type(JsonObject{{"lightType", false}}),
                      "non-string light type is rejected");
        fixture.check(!parse_light_type(JsonObject{{"pointLight", "invalid"}}),
                      "non-bool pointLight is rejected");
    });

TEST(WarpTextTest, TextTargetGrammar) {
    WorldId const world = CustomWorldId("area:gate");
    auto check = [&](String const& text, SpawnTarget const& target) {
        SCOPED_TRACE(text.utf8());
        auto parsed = parse_warp_action(text);
        ASSERT_TRUE(parsed) << parsed.error().what();
        EXPECT_EQ(*parsed, WarpAction(WarpToWorld(world, target)));
    };
    check("CustomWorld:area:gate", {});
    check("CustomWorld:area:gate=0", SpawnTargetX{0.f});
    check("CustomWorld:area:gate=12", SpawnTargetX{12.f});
    check("CustomWorld:area:gate=00123", SpawnTargetX{123.f});
    check("CustomWorld:area:gate=2147483647", SpawnTargetX{2147483647.f});
    check("CustomWorld:area:gate=1.5", SpawnTargetPosition(1, 5));
    check("CustomWorld:area:gate=012.034", SpawnTargetPosition(12, 34));
    for (auto name :
         {"", "Return", "12x34", "12=34", "1e2", "-1", "+1", "1.", ".2", "1.-2", "1.2.3", " 12",
          "12 ", "１２.３４", "2147483648gate", "1.2147483648gate", "2147483648.1gate"}) {
        auto text = Star::format("CustomWorld:area:gate={}", name);
        check(String(std::move(text)), SpawnTargetUniqueEntity(std::string_view(name)));
    }
    for (auto text : {"CustomWorld:area:gate=2147483648", "CustomWorld:area:gate=2147483648.1",
                      "CustomWorld:area:gate=1.2147483648"}) {
        EXPECT_FALSE(parse_warp_action(String(std::string_view(text)))) << text;
    }
}

TEST(WarpTextTest, LegacyWorldAndActionText) {
    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    auto checkWorld = [](String const& input, WorldId const& world, String const& canonical) {
        SCOPED_TRACE(input.utf8());
        EXPECT_EQ(parse_world_id(input), world);
        EXPECT_EQ(print_world_id(world), canonical);
    };
    checkWorld("", {}, "Nowhere");
    checkWorld("nOwHeRe:ignored:body", {}, "Nowhere");
    checkWorld("cUsToMwOrLd:区:gate", CustomWorldId("区:gate"), "CustomWorld:区:gate");
    checkWorld("CustomWorld:", CustomWorldId(""), "CustomWorld:");
    checkWorld("InstanceWorld:", InstanceWorldId(""), "InstanceWorld::-:-");
    checkWorld("InstanceWorld:outpost", InstanceWorldId("outpost"), "InstanceWorld:outpost:-:-");
    checkWorld("InstanceWorld:outpost::", InstanceWorldId("outpost"), "InstanceWorld:outpost:-:-");
    checkWorld("InstanceWorld:outpost:-:2.5", InstanceWorldId("outpost", {}, 2.5f),
               "InstanceWorld:outpost:-:2.5");
    checkWorld("InstanceWorld:outpost:00112233445566778899AABBCCDDEEFF:-",
               InstanceWorldId("outpost", *uuid),
               "InstanceWorld:outpost:00112233445566778899aabbccddeeff:-");
    checkWorld("ClientShipWorld:00112233445566778899AABBCCDDEEFF", ClientShipWorldId(*uuid),
               "ClientShipWorld:00112233445566778899aabbccddeeff");
    checkWorld("ClientCustomWorld:00112233445566778899AABBCCDDEEFF:dock:west",
               ClientCustomWorldId(*uuid, "dock:west"),
               "ClientCustomWorld:00112233445566778899aabbccddeeff:dock:west");
    checkWorld("ClientCustomWorld:00112233445566778899aabbccddeeff:",
               ClientCustomWorldId(*uuid, ""),
               "ClientCustomWorld:00112233445566778899aabbccddeeff:");
    checkWorld("CelestialWorld:1 -2_3:4:5", CelestialWorldId(Vec3I(1, -2, 3), 4, 5),
               "CelestialWorld:1:-2:3:4:5");
    checkWorld("CelestialWorld:", CelestialWorldId{}, "CelestialWorld:null");
    for (auto text : {"Unknown:body", "CustomWorld", "InstanceWorld", "InstanceWorld:outpost:-:-1",
                      "InstanceWorld:outpost:-:1:2", "InstanceWorld:outpost:short:1",
                      "ClientCustomWorld:00112233445566778899aabbccddeeff", "ClientShipWorld:"}) {
        EXPECT_FALSE(parse_world_id(String(std::string_view(text)))) << text;
    }

    auto checkAlias = [](String const& text, WarpAlias alias, String const& name) {
        SCOPED_TRACE(text.utf8());
        EXPECT_EQ(parse_warp_action(text), WarpAction(alias));
        EXPECT_EQ(print_warp_action(alias), name);
        EXPECT_EQ(warp_action_to_json(alias),
                  (JsonObject{{"actionKind", "Alias"}, {"actionAlias", name}}));
    };
    checkAlias("rEtUrN", WarpAlias::Return, "Return");
    checkAlias("oRbItEdWoRlD", WarpAlias::OrbitedWorld, "OrbitedWorld");
    checkAlias("oWnShIp", WarpAlias::OwnShip, "OwnShip");
    EXPECT_FALSE(parse_warp_action("OwnShip=12"));
    EXPECT_FALSE(parse_warp_action("Player:short"));
    EXPECT_EQ(parse_warp_action("pLaYeR:00112233445566778899AABBCCDDEEFF"),
              WarpAction(WarpToPlayer(*uuid)));
    EXPECT_EQ(print_warp_action(WarpToPlayer(*uuid)),
              String("Player:00112233445566778899aabbccddeeff"));
    EXPECT_EQ(warp_action_to_json(WarpToPlayer(*uuid)),
              (JsonObject{{"actionKind", "Player"}, {"uuid", "00112233445566778899aabbccddeeff"}}));
    EXPECT_EQ(parse_warp_action(""), WarpAction(WarpToWorld{}));
    EXPECT_EQ(parse_warp_action("=gate"),
              WarpAction(WarpToWorld({}, SpawnTargetUniqueEntity("gate"))));
}

TEST(WarpTextTest, LegacyPublicPrint) {
    WorldId const world = CustomWorldId("area:gate");
    EXPECT_EQ(print_spawn_target({}), String(""));
    EXPECT_EQ(print_spawn_target(SpawnTargetUniqueEntity("door=west")), String("door=west"));
    EXPECT_EQ(print_spawn_target(SpawnTargetX{1.2345678f}), String("1.2345678"));
    EXPECT_EQ(print_spawn_target(SpawnTargetPosition(1.2345678f, -2.5f)), String("1.2345678.-2.5"));
    EXPECT_EQ(print_warp_action(WarpToWorld(world)), String("CustomWorld:area:gate"));
    EXPECT_EQ(print_warp_action(WarpToWorld(world, SpawnTargetUniqueEntity(""))),
              String("CustomWorld:area:gate="));
    EXPECT_EQ(print_warp_action(WarpToWorld(world, SpawnTargetX{1.2345678f})),
              String("CustomWorld:area:gate=1.2345678"));
    EXPECT_EQ(print_warp_action(WarpToWorld(world, SpawnTargetPosition(1.2345678f, -2.5f))),
              String("CustomWorld:area:gate=1.2345678.-2.5"));
    EXPECT_EQ(print_warp_action(WarpToWorld{}), String("Nowhere"));
    EXPECT_EQ(print_warp_action(WarpAction{}), String("UnknownWarpAction"));
    auto negativeLevel = InstanceWorldId("outpost", {}, -1.f);
    EXPECT_FALSE(print_world_id(negativeLevel));
    EXPECT_FALSE(print_warp_action(WarpToWorld(negativeLevel, SpawnTargetX{1.f})));
}

const GameTestRegistration WARP_TARGET_WIRE("WarpTargetTest", "LegacyWireAndJson", [](GameTest&) {
    auto check = [](WarpToWorld const& warp, std::string_view hex, String const& printedWorld,
                    Json const& encodedTarget) {
        SCOPED_TRACE(hex);
        auto bytes = DataStreamBuffer::serialize(warp);
        ASSERT_TRUE(bytes);
        auto expected = hex_decode(hex);
        EXPECT_EQ(*bytes, expected);
        auto decoded = DataStreamBuffer::deserialize<WarpToWorld>(expected.span());
        ASSERT_TRUE(decoded);
        EXPECT_EQ(*decoded, warp);
        auto actualTarget = spawn_target_to_json(warp.target);
        EXPECT_TRUE(actualTarget.is_type(encodedTarget.type()));
        EXPECT_EQ(actualTarget, encodedTarget);
        EXPECT_EQ(spawn_target_from_json(encodedTarget), warp.target);

        Json legacy = JsonObject{{"world", printedWorld}, {"target", encodedTarget}};
        EXPECT_EQ(warp.to_json(), legacy);
        EXPECT_EQ(WarpToWorld::create(legacy), warp);
        JsonObject action{{"actionKind", "World"}, {"worldId", printedWorld}};
        if (!encodedTarget.is_null())
            action.set("spawnTarget", encodedTarget);
        EXPECT_EQ(warp_action_to_json(warp), action);
    };
    // WorldId and SpawnTarget tags each occupy one byte, followed by their payloads.
    check(WarpToWorld{}, "0000", "Nowhere", Json{});
    check(WarpToWorld({}, SpawnTargetUniqueEntity("abc")), "000103616263", "Nowhere", "abc");
    check(WarpToWorld({}, SpawnTargetUniqueEntity("")), "000100", "Nowhere", "");
    check(WarpToWorld({}, SpawnTargetPosition(1, -2)), "00023f800000c0000000", "Nowhere",
          JsonArray{1.f, -2.f});
    check(WarpToWorld({}, SpawnTargetX{1.5f}), "00033fc00000", "Nowhere", Json(1.5f));
    EXPECT_TRUE(spawn_target_to_json(SpawnTargetX{123.f}).is_type(Json::Type::Float));
    EXPECT_FALSE(spawn_target_from_json(Json(123)));
    EXPECT_EQ(spawn_target_from_json(Json("123")), SpawnTarget(SpawnTargetUniqueEntity("123")));

    auto uuid = Uuid::from_hex("00112233445566778899aabbccddeeff");
    ASSERT_TRUE(uuid);
    auto custom = ClientCustomWorldId(*uuid, "dock:west");
    constexpr std::string_view CUSTOM_WIRE =
        "0500112233445566778899aabbccddeeff09646f636b3a7765737400";
    check(WarpToWorld(custom), CUSTOM_WIRE,
          "ClientCustomWorld:00112233445566778899aabbccddeeff:dock:west", Json{});
    WarpToWorld const original(CustomWorldId("retained"), SpawnTargetX{-2.f});
    auto retained = original;
    auto truncated = hex_decode("00033fc0");
    EXPECT_FALSE(DataStreamBuffer::deserialize(retained, truncated.span()));
    EXPECT_EQ(retained, original);

    auto customWire = hex_decode(CUSTOM_WIRE);
    auto customPayload = customWire.span().subspan(1, customWire.size() - 2);
    ClientCustomWorldId const originalCustom(Uuid::nil(), "retained");
    auto retainedCustom = originalCustom;
    ASSERT_TRUE(DataStreamBuffer::deserialize(retainedCustom, customPayload));
    EXPECT_EQ(retainedCustom, custom);
    for (std::size_t size = 0; size < customPayload.size(); ++size) {
        SCOPED_TRACE(size);
        retainedCustom = originalCustom;
        EXPECT_FALSE(DataStreamBuffer::deserialize(retainedCustom, customPayload.first(size)));
        EXPECT_EQ(retainedCustom, originalCustom);
    }
    for (std::size_t size = 0; size < customWire.size(); ++size) {
        SCOPED_TRACE(size);
        retained = original;
        EXPECT_FALSE(DataStreamBuffer::deserialize(retained, customWire.span().first(size)));
        EXPECT_EQ(retained, original);
    }

    auto swap = DataStreamBuffer::serialize(InventorySlot(SwapSlot{}));
    auto trash = DataStreamBuffer::serialize(InventorySlot(TrashSlot{}));
    ASSERT_TRUE(swap);
    ASSERT_TRUE(trash);
    EXPECT_EQ(*swap, hex_decode("02"));
    EXPECT_EQ(*trash, hex_decode("03"));
});

TEST(InventorySlotTest, NamesIndicesAndLegacyWire) {
    auto wire = [](InventorySlot const& slot, std::string_view hex) {
        auto bytes = DataStreamBuffer::serialize(slot);
        ASSERT_TRUE(bytes);
        auto expected = hex_decode(hex);
        EXPECT_EQ(*bytes, expected);
        EXPECT_EQ(DataStreamBuffer::deserialize<InventorySlot>(expected.span()), slot);
    };
    wire(EquipmentSlot::Cosmetic12, "0013");
    wire(BagSlot{"bag", 255}, "0103626167ff");
    wire(SwapSlot{}, "02");
    wire(TrashSlot{}, "03");
    CustomBarLink link{TrashSlot{}, BagSlot{"bag", 255}};
    auto bytes = DataStreamBuffer::serialize(link);
    ASSERT_TRUE(bytes);
    EXPECT_EQ(*bytes, hex_decode("0103010103626167ff"));
    EXPECT_EQ(DataStreamBuffer::deserialize<CustomBarLink>(bytes->span()), link);
    EXPECT_LT((BagSlot{"a", 255}), (BagSlot{"b", 0}));
    EXPECT_LT((BagSlot{"a", 0}), (BagSlot{"a", 1}));

    for (auto const& [value, name] : EQUIPMENT_SLOT_NAMES) {
        Json encoded = JsonObject{{"type", "equipment"}, {"location", name}};
        EXPECT_EQ(json_to_inventory_slot(encoded), InventorySlot(value));
        EXPECT_EQ(json_from_inventory_slot(value), encoded);
    }
    for (auto const& [value, name] : ESSENTIAL_ITEM_NAMES) {
        EXPECT_EQ(json_to_selected_action_bar_location(Json(name)),
                  SelectedActionBarLocation(value));
        EXPECT_EQ(json_from_selected_action_bar_location(value), Json(name));
    }
    EXPECT_EQ(enum_value<EQUIPMENT_SLOT_NAMES>("hEaDcOsMeTiC"), EquipmentSlot::HeadCosmetic);
    EXPECT_EQ(enum_value<ESSENTIAL_ITEM_NAMES>("beamAxe"), EssentialItem::BeamAxe);
    EXPECT_FALSE(enum_value<EQUIPMENT_SLOT_NAMES>("unknown"));
    EXPECT_FALSE(maybe_enum_value<EQUIPMENT_SLOT_NAMES>("head\xff"));
    EXPECT_FALSE(maybe_enum_value<ESSENTIAL_ITEM_NAMES>("\xff"));
    EXPECT_EQ(json_to_inventory_slot(JsonObject{{"type", "swap"}, {"location", false}}),
              InventorySlot(SwapSlot{}));
    EXPECT_EQ(json_to_inventory_slot(JsonObject{{"type", "trash"}}), InventorySlot(TrashSlot{}));
    for (String const& name : {String("swap"), String("trash"), String("equipment")}) {
        EXPECT_TRUE(is_reserved_bag_name(name));
        EXPECT_FALSE(json_from_inventory_slot(BagSlot{name, 0}));
    }
    EXPECT_FALSE(is_reserved_bag_name("Swap"));
    for (auto index : {0, 255}) {
        Json encoded = JsonObject{{"type", "bag"}, {"location", index}};
        InventorySlot slot = BagSlot{"bag", static_cast<std::uint8_t>(index)};
        EXPECT_EQ(json_from_inventory_slot(slot), encoded);
        EXPECT_EQ(json_to_inventory_slot(encoded), slot);
        EXPECT_EQ(json_to_selected_action_bar_location(Json(index)),
                  SelectedActionBarLocation(static_cast<CustomBarIndex>(index)));
    }
    for (Json const& index : {Json(-1), Json(256), Json(std::int64_t{4294967296}), Json(1.5),
                              Json(-0.5), Json(1e100)}) {
        EXPECT_FALSE(json_to_inventory_slot(JsonObject{{"type", "bag"}, {"location", index}}));
        EXPECT_FALSE(json_to_selected_action_bar_location(index));
    }
}

TEST(InventorySlotTest, RealLuaSlotConversion) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto bag = InventorySlot(BagSlot{"trash", 255});
    ASSERT_TRUE(context->set("bag", bag));
    EXPECT_EQ(context->eval<bool>("bag[1] == 'trash' and bag[2] == 255"), true);
    EXPECT_EQ(context->eval<InventorySlot>("bag"), bag);
    EXPECT_EQ(context->eval<InventorySlot>("{'items', 0}"), InventorySlot(BagSlot{"items", 0}));
    EXPECT_EQ(context->eval<InventorySlot>("'hEaD'"), InventorySlot(EquipmentSlot::Head));
    EXPECT_EQ(context->eval<InventorySlot>("'SwAp'"), InventorySlot(SwapSlot{}));
    EXPECT_EQ(context->eval<InventorySlot>("'TRASH'"), InventorySlot(TrashSlot{}));
    EXPECT_FALSE(context->eval<InventorySlot>("'unknown'"));
    EXPECT_FALSE(context->eval<InventorySlot>("string.char(255)"));
    for (std::string_view script :
         {"{'bag', -1}", "{'bag', 256}", "{'bag', 4294967296}", "{'bag', 1.5}", "{'bag', 1e100}",
          "{'bag', 0/0}", "{'bag', math.huge}", "{'bag', '255'}"})
        EXPECT_FALSE(context->eval<InventorySlot>(script)) << script;
}

}  // namespace
