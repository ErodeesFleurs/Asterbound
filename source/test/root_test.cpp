import star.json;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.image;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.path_embed;
import std;
import star.format;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.ai_database;
import star.behavior_database;
import star.damage_database;
import star.effect_source_database;
import star.emote_processor;
import star.entity_factory;
import star.particle_database;
import star.projectile_database;
import star.spawn_type_database;
import star.stagehand_database;
import star.tenant_database;
import star.terrain_database;
import star.treasure;
import star.content_runtime;
import star.task;
import star.resource_loader;
import star.resource_graph;
import star.liquids_database;
import star.asset_graph;
import star.algorithm;
import star.input;
import star.input_event;
import star.input_lua_bindings;
import star.file;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.random;
import star.static_random;
import star.root_lua_bindings;
import star.string;
import star.tech_controller;
import star.tech_database;
import star.statistics;
import star.statistics_service;
import star.statistics_database;
import star.collision_block;
import star.game_types;
import star.map;
import star.biome_database;
import star.material_database;
import star.material_types;
import star.rect;
import star.codex;
import star.codex_database;
import star.tile_modification;
import star.tile_damage;
import star.utility_lua_bindings;
import star.vector;
import star.world_server;
import star.object;
import star.object_database;
import star.world_tiles;
import star.networked_animator;
import star.networked_animator_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.drawable;
import star.image_metadata_database;
import star.dungeon_generator;
import star.dungeon_image_part;
import star.liquid_types;
import star.set;
import star.world_geometry;
import star.item;
import star.item_bag;
import star.item_database;
import star.inventory_types;
import star.interaction_types;
import star.player_inventory;
import star.player;
import star.player_types;
import star.humanoid;
import star.particle;
import star.player_factory;
import star.player_log;
import star.radio_message_database;
import star.npc;
import star.npc_database;
import star.world_parameters;
import star.world_template;
import star.net_compatibility;
import star.net_element;
import star.name_generator;
import star.species_database;
import star.item_descriptor;
import star.plant;
import star.plant_database;
import star.quest_template_database;
import star.monster_database;
import star.monster;
import star.actor_movement_controller;
import star.damage;
import star.damage_types;
import star.line;
import star.poly;
import star.stored_functions;
import star.status_controller;
import star.status_controller_lua_bindings;
import star.status_effect_database;
import star.status_types;
import star.consumable_item;
import star.light_source;
import star.world_lua_bindings;
import star.lua_game_converters;
import star.lua_http_bindings;
import star.tcp;
import star.socket;
import star.host_address;
import star.curve25519;
import star.casting;
import star.entity;
import star.net_packets;
import star.test_universe;
import star.universe_client;
import star.universe_server;
import star.client_context;
import star.rpc_promise;
import star.message_types;
import star.uuid;
import star.mixer;
import star.world_client;
import star.sky;
import star.sky_parameters;
import star.sky_types;
import star.world_render_data;
import star.entity_rendering_types;
import star.warping;
import star.data_stream_devices;
import star.byte_array;
import star.buffer;
import star.data_stream_extra;
import star.encode;
import star.net_element_top;

import star.dance_database;
import star.versioning_database;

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

class RootIsolationErrorSink : public LogSink {
public:
    RootIsolationErrorSink() {
        set_level(LogLevel::Error);
    }
    [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                         LogLevel) override {
        ADD_FAILURE() << "Error was logged: " << message;
        return {};
    }
};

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

const GameTestRegistration DUNGEON_PART_OFFSETS(
    "DungeonPartTest", "OutpostOffsetsMatchOrderedTileEvents", [](GameTest& fixture) {
        auto definitions = fixture.root().content().get<DungeonDefinitions>();
        ASSERT_TRUE(definitions) << definitions.error().what();
        auto definition = (*definitions)->get("outpost");
        ASSERT_TRUE(definition) << definition.error().what();
        std::size_t occupiedCount = 0;
        for (auto const& [name, part] : (*definition)->parts()) {
            SCOPED_TRACE(name.utf8());
            List<Vec2I> occupied;
            List<Vec2I> modified;
            auto visited = part->for_each_tile(
                [&](Vec2I pos, dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                    if (tile.uses_places())
                        occupied.push_back(pos);
                    if (tile.modifies_places())
                        modified.push_back(pos);
                    return false;
                });
            ASSERT_TRUE(visited) << visited.error().what();
            EXPECT_TRUE(std::ranges::equal(occupied, part->occupied_offsets()));
            EXPECT_TRUE(std::ranges::equal(modified, part->modified_offsets()));
            occupiedCount += occupied.size();
        }
        EXPECT_GT(occupiedCount, 0u);
    });

const GameTestRegistration ROOT_ALL("RootTest", "All", [](GameTest& fixture) {
    auto& root = fixture.root();

    auto expectCatalogs = [&](char const* phase) {
        SCOPED_TRACE(phase);
        auto expectCatalog = [](char const* name, auto result) {
            SCOPED_TRACE(name);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_TRUE(*result);
        };
        ASSERT_NO_FATAL_FAILURE(expectCatalog("assets", root.assets()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("objectDatabase", root.content().get<ObjectDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("plant_database", root.content().get<PlantDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("projectileDatabase", root.content().get<ProjectileDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("monsterDatabase", root.content().get<MonsterDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("npcDatabase", root.content().get<NpcDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("player_factory", root.content().get<PlayerFactory>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("entity_factory", root.content().get<EntityFactory>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("nameGenerator", root.content().get<PatternedNameGenerator>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("itemDatabase", root.content().get<ItemDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("materialDatabase", root.content().get<MaterialDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("terrainDatabase", root.content().get<TerrainDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("biome_database", root.content().get<BiomeDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("liquids_database", root.content().get<LiquidsDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("statusEffectDatabase", root.content().get<StatusEffectDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("damageDatabase", root.content().get<DamageDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("particle_database", root.content().get<ParticleDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("effect_source_database", root.content().get<EffectSourceDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("functionDatabase", root.content().get<FunctionDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("treasureDatabase", root.content().get<TreasureDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("dungeonDefinitions", root.content().get<DungeonDefinitions>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("emote_processor", root.content().get<EmoteProcessor>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("species_database", root.content().get<SpeciesDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("image_metadata_database", root.content().get<ImageMetadataDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("versioningDatabase", root.content().get<VersioningDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("questTemplateDatabase", root.content().get<QuestTemplateDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("aiDatabase", root.content().get<AiDatabase>()));
        ASSERT_NO_FATAL_FAILURE(expectCatalog("techDatabase", root.content().get<TechDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("codexDatabase", root.content().get<CodexDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("stagehand_database", root.content().get<StagehandDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("behavior_database", root.content().get<BehaviorDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("tenantDatabase", root.content().get<TenantDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("dance_database", root.content().get<DanceDatabase>()));
        ASSERT_NO_FATAL_FAILURE(
            expectCatalog("spawn_type_database", root.content().get<SpawnTypeDatabase>()));
    };
    ASSERT_NO_FATAL_FAILURE(expectCatalogs("before reload"));

    ASSERT_TRUE(root.reload());

    ASSERT_NO_FATAL_FAILURE(expectCatalogs("after reload"));
});

const GameTestRegistration CODEX_CATALOG(
    "CodexCatalog", "EmptyDefaultsRelativeIconsAndDuplicateSource", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = [&](String const& name) { return File::relative_to(*directory, name); };
        ASSERT_TRUE(File::create_directories(path("books")));
        ASSERT_TRUE(File::write_file(String("[]"), path("preload.config")));
        ASSERT_TRUE(File::write_file(String("{}"), path("codex.config")));
        Logger logger;
        auto loadCatalog = [&]() -> std::expected<std::shared_ptr<CodexDatabase>, StarException> {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets = Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                         settings, {*directory});
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            return CodexDatabase::create(**assets);
        };
        auto empty = loadCatalog();
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_TRUE((*empty)->entries().empty());

        String book(R"({"id":"sample","title":"Sample","contentPages":["one","two"]})");
        ASSERT_TRUE(File::write_file(book, path("books/first.codex")));
        auto missingDefault = loadCatalog();
        ASSERT_FALSE(missingDefault);
        EXPECT_NE(std::string_view(missingDefault.error().what()).find("/codex.config"),
                  std::string_view::npos);
        ASSERT_TRUE(
            File::write_file(String(R"({"defaultIcon":"images/book.png"})"), path("codex.config")));
        auto catalog = loadCatalog();
        ASSERT_TRUE(catalog) << catalog.error().what();
        auto held = (*catalog)->find("sample");
        ASSERT_TRUE(held);
        EXPECT_EQ(held->icon(), String("/books/images/book.png"));
        EXPECT_EQ(held->page(1), String("two"));

        ASSERT_TRUE(File::write_file(book, path("books/duplicate.codex")));
        auto duplicate = loadCatalog();
        ASSERT_FALSE(duplicate);
        auto message = std::string_view(duplicate.error().what());
        EXPECT_NE(message.find("sample"), std::string_view::npos);
        EXPECT_NE(message.find(".codex"), std::string_view::npos);
    });

[[nodiscard]] std::expected<void, StarException> write_isolation_assets(String const& overlay,
                                                                        String const& owner) {
    auto config = Json(JsonObject{{"owner", owner}}).repr();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto writeConfig =
        File::write_file(*config, File::relative_to(overlay, "root-isolation.config"));
    if (!writeConfig)
        return std::unexpected(std::move(writeConfig.error()));
    auto tech = Json(JsonObject{{"name", "root-isolation"},
                                {"type", "Head"},
                                {"scripts", JsonArray{}},
                                {"description", owner},
                                {"shortDescription", owner},
                                {"rarity", "common"},
                                {"icon", "/interface/missing.png"}})
                    .repr();
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    auto writeTech = File::write_file(*tech, File::relative_to(overlay, "root-isolation.tech"));
    if (!writeTech)
        return std::unexpected(std::move(writeTech.error()));
    auto quotedOwner = Json(owner).repr();
    if (!quotedOwner)
        return std::unexpected(std::move(quotedOwner.error()));
    return File::write_file("function isolationScriptOwner() return " + *quotedOwner + " end",
                            File::relative_to(overlay, "root-isolation.lua"));
}

[[nodiscard]] std::expected<Root::Settings, StarException>
isolation_settings(Root::Settings const& base, String const& directory, String const& owner) {
    auto settings = base;
    auto overlay = File::relative_to(directory, "assets");
    auto makeOverlay = File::create_directory(overlay);
    if (!makeOverlay)
        return std::unexpected(std::move(makeOverlay.error()));
    auto writeAssets = write_isolation_assets(overlay, owner);
    if (!writeAssets)
        return std::unexpected(std::move(writeAssets.error()));
    // Keep the fixture's legal base pak and production mod sources; only the
    // test-owned overlay, runtime configuration, storage, and logs are private.
    settings.assetSources.push_back(overlay);
    // Isolate explicit reload invalidation from maintenance-thread TTL eviction
    // while loading the real pak on slower test hosts.
    settings.assetsSettings.assetTimeToLive = std::numeric_limits<float>::max();
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = String("root-isolation.config");
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    auto configuration = settings.defaultConfiguration.set("rootIsolationOwner", owner);
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    settings.defaultConfiguration = std::move(*configuration);
    return settings;
}

const GameTestRegistration CONTENT_PUBLICATION(
    "ContentRuntime", "SnapshotsPinMatchingProvidersAndReleaseRetiredCatalogs",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        std::array<String, 2> const names{"first", "second"};
        std::array<String, 2> mods;
        for (unsigned i = 0; i < mods.size(); ++i) {
            auto const& name = names[i];
            mods[i] = File::relative_to(*directory, name);
            auto source = File::relative_to(mods[i], "source");
            ASSERT_TRUE(File::create_directory(mods[i]));
            ASSERT_TRUE(File::create_directory(source));
            ASSERT_TRUE(
                File::write_file(String("[]"), File::relative_to(source, "preload.config")));
            ASSERT_TRUE(write_isolation_assets(source, name));
            ASSERT_TRUE(File::write_file(
                String(R"({"name":")") + name +
                    R"(","states":[],"steps":[],"duration":2,"cycle":1,"cyclic":false})",
                File::relative_to(source, "pose.dance")));
        }
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.assetDirectories.clear();
        settings.assetSources.clear();
        settings.runtimeConfigFile.reset();
        settings.logFile.reset();
        settings.logDirectory.reset();
        settings.includeUGC = false;
        auto created = Root::create(std::move(settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        ASSERT_TRUE(root.load_mods({mods[0]}, false));

        auto capture = [&] { return root.content().snapshot<TechDatabase, DanceDatabase>(); };
        auto check = [&](ResourceSnapshot<TechDatabase, DanceDatabase> const& snapshot) {
            auto const& expected = names[snapshot.generation().publication % names.size()];
            auto owner = snapshot.assets().json("/root-isolation.config:owner");
            ASSERT_TRUE(owner) << owner.error().what();
            EXPECT_EQ(*owner, Json(expected));
            auto const& tech = snapshot.get<TechDatabase>();
            EXPECT_EQ(tech.generation(), snapshot.generation());
            auto entry = tech.get().require_tech("root-isolation");
            ASSERT_TRUE(entry) << entry.error().what();
            EXPECT_EQ(*entry->get().description, expected);
            auto pose = snapshot.get<DanceDatabase>().get().get_dance(expected);
            EXPECT_TRUE(pose) << pose.error().what();
        };

        std::weak_ptr<TechDatabase const> retired;
        std::optional<ResourceHandle<TechDatabase>> retained;
        {
            auto original = root.content().capture();
            auto first = capture();
            ASSERT_TRUE(first) << first.error().what();
            check(*first);
            retained = first->get<TechDatabase>();
            retired = retained->owner();
            EXPECT_EQ(root.content().get<TechDatabase>(), retained->owner());
            ASSERT_TRUE(root.load_mods({mods[1]}));
            auto second = capture();
            ASSERT_TRUE(second) << second.error().what();
            check(*second);
            check(*first);
            EXPECT_FALSE(first->graph().same_contents(second->graph()));
            // A transferred view wins over a different ambient generation,
            // without changing the receiving thread's bindings.
            auto reader = std::async(std::launch::async, [original, &root] {
                auto current = root.content().pin();
                auto previous = original.snapshot<TechDatabase, DanceDatabase>();
                return std::pair{std::move(previous), root.content().get<TechDatabase>()};
            });
            auto [previous, current] = reader.get();
            ASSERT_TRUE(previous) << previous.error().what();
            check(*previous);
            EXPECT_EQ(previous->get<TechDatabase>().owner(), retained->owner());
            EXPECT_EQ(current, second->get<TechDatabase>().owner());
        }
        auto oldTech = retained->get().require_tech("root-isolation");
        ASSERT_TRUE(oldTech);
        EXPECT_EQ(*oldTech->get().description, "first");
        retained.reset();
        EXPECT_TRUE(retired.expired());

        for (unsigned i = 0; i != 6; ++i) {
            std::barrier start(2);
            auto reader = std::async(std::launch::async, [&] {
                start.arrive_and_wait();
                return capture();
            });
            start.arrive_and_wait();
            auto switched = root.load_mods({mods[i % 2]});
            auto view = reader.get();
            ASSERT_TRUE(switched) << switched.error().what();
            ASSERT_TRUE(view) << view.error().what();
            check(*view);
        }
    });

const GameTestRegistration
    CONTENT_GRAPH("ContentRuntime", "CycleExcludesBlockedConsumersAndInvalidKeysAreRejected",
                  [](GameTest& fixture) {
                      using K = ResourceKey;
                      auto graph = RESOURCE_DESCRIPTORS;
                      graph[resource_index(K::ParticleDatabase)].dependencies |=
                          resource_bit(K::MaterialDatabase);
                      auto cycle = plan_resources(graph);
                      EXPECT_FALSE(cycle.valid);
                      EXPECT_EQ(cycle.cycle, resource_bit(K::ParticleDatabase) |
                                                 resource_bit(K::MaterialDatabase));
                      graph = RESOURCE_DESCRIPTORS;
                      graph[resource_index(K::Assets)].dependencies |= resource_bit(K::Count);
                      EXPECT_FALSE(plan_resources(graph).valid);
                      EXPECT_FALSE(fixture.root().content().load(K::Count));
                  });

const GameTestRegistration CONTENT_PATCH_DELTA(
    "ContentRuntime", "SelectiveReloadTracksWarmPatchesScansMissesAndOverrides",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "first");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        auto overlay = File::relative_to(*directory, "overlay");
        ASSERT_TRUE(File::create_directory(overlay));
        settings->assetDirectories.clear();
        settings->assetSources = {source, overlay};
        auto write = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(source, path));
        };
        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE(write("suffix.json", R"({"label":"A"})"));
        auto patch = File::relative_to(overlay, "root-isolation.tech.patch.lua");
        ASSERT_TRUE(File::write_file(String(R"(
            function patch(data)
                local label = assets.json("/suffix.json").label
                if assets.exists("/special.flag") then label = label .. "!" end
                data.description = data.description .. label .. #assets.scan("/levels/", ".entry")
                return data
            end
        )"),
                                     patch));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto cached = (*assets)->json("/root-isolation.tech:description");
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_EQ(*cached, Json("firstA0"));
        auto capture = [&] { return root.content().snapshot<TechDatabase, DanceDatabase>(); };
        auto check = [](auto const& snapshot, String const& text) {
            auto entry = snapshot.template get<TechDatabase>().get().require_tech("root-isolation");
            ASSERT_TRUE(entry) << entry.error().what();
            EXPECT_EQ(*entry->get().description, text);
        };
        auto before = capture();
        ASSERT_TRUE(before) << before.error().what();
        auto dance = before->get<DanceDatabase>().owner();
        auto tech = before->get<TechDatabase>().owner();
        ASSERT_TRUE(write("outside.entry", "{}"));
        ASSERT_TRUE(root.reload_changed({}));
        EXPECT_EQ(root.content().get<TechDatabase>(), tech);
        ASSERT_TRUE(write("suffix.json", R"({"label":"B"})"));
        ASSERT_TRUE(root.reload_changed({"/SUFFIX.json:label"}));
        auto updated = capture();
        ASSERT_TRUE(updated) << updated.error().what();
        check(*updated, "firstB0");
        check(*before, "firstA0");
        EXPECT_NE(updated->get<TechDatabase>().owner(), tech);
        EXPECT_NE(updated->graph().owner(), before->graph().owner());
        ASSERT_TRUE(write("special.flag", "1"));
        ASSERT_TRUE(root.reload_changed({}));
        auto flagged = capture();
        ASSERT_TRUE(flagged);
        check(*flagged, "firstB!0");
        ASSERT_TRUE(File::create_directory(File::relative_to(source, "levels")));
        ASSERT_TRUE(write("levels/one.entry", "{}"));
        ASSERT_TRUE(root.reload_changed({}));
        auto added = capture();
        ASSERT_TRUE(added);
        check(*added, "firstB!1");
        auto overridePath = File::relative_to(overlay, "suffix.json");
        ASSERT_TRUE(File::write_file(String(R"({"label":"C"})"), overridePath));
        ASSERT_TRUE(root.reload_changed({}));
        auto overridden = capture();
        ASSERT_TRUE(overridden);
        check(*overridden, "firstC!1");
        ASSERT_TRUE(File::remove(overridePath));
        ASSERT_TRUE(File::remove(File::relative_to(source, "levels/one.entry")));
        ASSERT_TRUE(root.reload_changed({}));
        auto removed = capture();
        ASSERT_TRUE(removed);
        check(*removed, "firstB!0");
        ASSERT_TRUE(
            File::write_file(String("function patch(data) data.description='new' return data end"),
                             patch));
        ASSERT_TRUE(root.reload_changed({"/root-isolation.tech.patch.lua"}));
        auto amended = capture();
        ASSERT_TRUE(amended);
        check(*amended, "new");
        // A replacement must remove obsolete reverse edges, not only append new reads.
        ASSERT_TRUE(write("suffix.json", R"({"label":"D"})"));
        ASSERT_TRUE(root.reload_changed({"/suffix.json"}));
        EXPECT_EQ(root.content().get<TechDatabase>(), amended->get<TechDatabase>().owner());
        ASSERT_TRUE(File::remove(patch));
        ASSERT_TRUE(root.reload_changed({}));
        auto plain = capture();
        ASSERT_TRUE(plain);
        check(*plain, "first");
        EXPECT_EQ(root.content().get<DanceDatabase>(), dance);
        auto publication = root.assets_generation();
        EXPECT_FALSE(root.reload_changed({"not-a-virtual-path"}));
        EXPECT_EQ(root.assets_generation(), publication);
        EXPECT_EQ(root.content().get<TechDatabase>(), plain->get<TechDatabase>().owner());
        ASSERT_TRUE(root.reload());
        auto replaced = root.content().get<DanceDatabase>();
        ASSERT_TRUE(replaced);
        EXPECT_NE(*replaced, dance);
    });

const GameTestRegistration CONTENT_MATERIAL_DELTA(
    "ContentRuntime", "MaterialEditsPropagateToLiquidsWithoutRetiringOtherCatalogs",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "unchanged");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        auto write = [&](String const& path, String const& data) {
            return File::write_file(data, File::relative_to(source, path));
        };
        ASSERT_TRUE(File::create_directory(File::relative_to(source, "tiles")));
        ASSERT_TRUE(write("preload.config", "[]"));
        ASSERT_TRUE(write("metamaterials.config", "[]"));
        ASSERT_TRUE(write("client.config", R"({"defaultFootstepSound":"/fixture.ogg"})"));
        ASSERT_TRUE(
            write("tiles/defaultDamage.config", R"({"damageFactors":{},"damageRecovery":0})"));
        ASSERT_TRUE(write("fixture.material",
                          R"({"materialId":1,"materialName":"before","category":"fixture"})"));
        ASSERT_TRUE(write("liquids.config", R"({"backgroundDrain":12,"liquidEngineParameters":{
            "lateralMoveFactor":1,"spreadOverfillUpFactor":2,"spreadOverfillLateralFactor":3,
            "spreadOverfillDownFactor":4,"pressureEqualizeFactor":5,"pressureMoveFactor":6,
            "maximumPressureLevelImbalance":7,"minimumLivenPressureChange":8,
            "minimumLivenLevelChange":9,"minimumLiquidLevel":10,"interactTransformationLevel":11}})"));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto capture = [&] {
            return root.content().snapshot<LiquidsDatabase, MaterialDatabase, TechDatabase>();
        };
        auto before = capture();
        ASSERT_TRUE(before) << before.error().what();
        auto config = root.configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE(write("fixture.material",
                          R"({"materialId":1,"materialName":"after","category":"fixture"})"));
        ASSERT_TRUE(root.reload_changed({"/fixture.material"}));
        std::barrier start(3);
        auto read = [&] {
            start.arrive_and_wait();
            return capture();
        };
        auto a = std::async(std::launch::async, read);
        auto b = std::async(std::launch::async, read);
        auto after = read();
        ASSERT_TRUE(after) << after.error().what();
        for (auto& reader : {std::ref(a), std::ref(b)}) {
            auto view = reader.get().get();
            ASSERT_TRUE(view);
            EXPECT_EQ(view->get<LiquidsDatabase>().owner(), after->get<LiquidsDatabase>().owner());
            EXPECT_EQ(view->get<MaterialDatabase>().owner(),
                      after->get<MaterialDatabase>().owner());
        }
        EXPECT_TRUE(before->get<MaterialDatabase>().get().is_material_name("before"));
        EXPECT_TRUE(after->get<MaterialDatabase>().get().is_material_name("after"));
        EXPECT_NE(before->get<LiquidsDatabase>().owner(), after->get<LiquidsDatabase>().owner());
        EXPECT_EQ(before->get<TechDatabase>().owner(), after->get<TechDatabase>().owner());
        EXPECT_EQ(root.configuration(), *config);
    });

const GameTestRegistration CONTENT_ROLLBACK(
    "ContentRuntime", "RejectedCandidateKeepsFrozenBytesCatalogAndNotifications",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created);
        auto& root = **created;
        auto before = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(before);
        auto listener = std::make_shared<TrackerListener>();
        auto subscription = root.subscribe_reload(listener);
        ASSERT_TRUE(write_isolation_assets(source, "broken"));
        ASSERT_TRUE(
            File::write_file(String("{}"), File::relative_to(source, "root-isolation.tech")));
        TaskFuture failed(root.reload_async(StringList{}));
        auto result = failed.get();
        ASSERT_FALSE(result);
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Failed);
        ASSERT_TRUE(progress.failure);
        ASSERT_TRUE(progress.report);
        EXPECT_EQ((*progress.report)[ResourceKey::TechDatabase].status, ResourceLoadStatus::Failed);
        EXPECT_FALSE(listener->consume());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
        EXPECT_EQ(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        EXPECT_EQ(before->assets().json("/root-isolation.config:owner"), Json("before"));
        EXPECT_FALSE(root.hot_reload());
        EXPECT_FALSE(root.reload());
        EXPECT_FALSE(listener->consume());
        ASSERT_TRUE(write_isolation_assets(source, "after"));
        auto retained = root.content().capture();
        {
            auto pin = root.content().pin();
            ASSERT_TRUE(root.reload_changed({}));
            EXPECT_TRUE(listener->consume());
            EXPECT_EQ(root.assets_generation(), retained.publication());
        }
        EXPECT_GT(root.assets_generation(), progress.candidate);
        auto old =
            std::async(std::launch::async, [retained] { return retained.get<TechDatabase>(); });
        EXPECT_EQ(old.get(), before->get<TechDatabase>().owner());
        auto now = root.content().get<TechDatabase>();
        ASSERT_TRUE(now);
        auto tech = (*now)->require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "after");
    });

const GameTestRegistration CONTENT_ASYNC(
    "ContentRuntime", "SupersededRequestsMergeCancelAndDrainWithoutLatePublication",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created);
        auto& root = **created;
        ASSERT_TRUE(root.content().get<TechDatabase>());
        auto cold = root.reload_async();
        std::binary_semaphore entered(0), release(0);
        std::atomic<bool> block = true;
        auto gate = std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
            if (!root.content().validating())
                return std::unexpected(StarException("Validator observed live content"));
            if (block.exchange(false)) {
                entered.release();
                release.acquire();
            }
            return {};
        });
        auto validator = root.subscribe_validation(gate);
        unsigned notifications = 0;
        auto listener =
            std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                ++notifications;
                return {};
            });
        auto subscription = root.subscribe_reload(listener);
        TaskFuture first(root.reload_async(StringList{"/root-isolation.tech"}));
        ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Validating);
        EXPECT_EQ(progress.completed, resource_bit(ResourceKey::TechDatabase));
        TaskFuture second(root.reload_async(StringList{"/root-isolation.config"}));
        release.release();
        auto a = first.get();
        auto b = second.get();
        ASSERT_TRUE(a);
        ASSERT_TRUE(b);
        EXPECT_EQ(a->get().publication, b->get().publication);
        EXPECT_GT(a->get().publication, progress.candidate);
        EXPECT_EQ(a->get().rebuilt, resource_bit(ResourceKey::TechDatabase));
        ASSERT_TRUE(a->get().analysis);
        EXPECT_EQ(a->get().analysis->direct, resource_bit(ResourceKey::TechDatabase));
        EXPECT_EQ(a->get().analysis->changedPaths, 2u);
        EXPECT_EQ(a->get().analysis->affected & a->get().rebuilt, a->get().rebuilt);
        EXPECT_EQ(notifications, 1u);
        block = true;
        TaskFuture cancelled(root.reload_async());
        ASSERT_TRUE(entered.try_acquire_for(std::chrono::seconds(5)));
        root.content().cancel_reload();
        release.release();
        EXPECT_FALSE(cancelled.get());
        validator.disconnect();
        subscription.disconnect();
        created->reset();
        EXPECT_EQ(notifications, 1u);
        TaskFuture orphan(std::move(cold));
        EXPECT_FALSE(orphan.get());
    });

const GameTestRegistration CONTENT_LAZY_RETRY(
    "ContentRuntime", "LazyFailureRetriesOnNewGenerationAndOldSourcesStayFrozen",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        ASSERT_TRUE(
            File::write_file(String("{}"), File::relative_to(source, "root-isolation.tech")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto before = root.content().snapshot();
        ASSERT_TRUE(before) << before.error().what();
        EXPECT_FALSE(root.content().snapshot<TechDatabase>());
        ASSERT_TRUE(write_isolation_assets(source, "fixed"));
        ASSERT_TRUE(root.hot_reload());
        auto fixed = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(fixed) << fixed.error().what();
        EXPECT_NE(before->graph().owner(), fixed->graph().owner());
        EXPECT_LT(before->generation().publication, fixed->generation().publication);
        EXPECT_EQ(before->generation().reloadEpoch, fixed->generation().reloadEpoch);
        EXPECT_FALSE(before->graph().same_contents(fixed->graph()));
        auto tech = fixed->get<TechDatabase>().get().require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "fixed");
        auto binding = before->bind();
        EXPECT_FALSE(root.content().get<TechDatabase>());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
    });

const GameTestRegistration CONTENT_RELOAD_CONFIGURATION_CONFLICT(
    "ContentRuntime", "ConfigurationRevisionConflictRejectsReloadAndKeepsPublishedGeneration",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "before");
        ASSERT_TRUE(settings);
        auto source = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {source};
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto before = root.content().snapshot<TechDatabase>();
        ASSERT_TRUE(before) << before.error().what();

        std::atomic<bool> conflict{true};
        auto gate = std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
            if (!conflict.exchange(false))
                return {};
            // A different thread binds the published generation, then advances
            // its configuration revision while validation is preparing the candidate.
            auto mutated =
                std::async(std::launch::async, [&]() -> std::expected<void, StarException> {
                    auto config = root.configuration();
                    if (!config)
                        return std::unexpected(std::move(config.error()));
                    return (*config)->set("reloadConflictProbe", 1);
                });
            return mutated.get();
        });
        auto validator = root.subscribe_validation(gate);
        ASSERT_TRUE(write_isolation_assets(source, "after"));
        TaskFuture requested(root.reload_async(StringList{}));
        auto failed = requested.get();
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what())
                      .find("Configuration changed during content reload"),
                  std::string_view::npos);
        auto progress = root.content().reload_progress();
        EXPECT_EQ(progress.phase, ReloadPhase::Failed);
        EXPECT_EQ(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        EXPECT_EQ(root.assets_generation(), before->generation().publication);
        auto mutation = root.configuration();
        ASSERT_TRUE(mutation) << mutation.error().what();
        EXPECT_EQ((*mutation)->get("reloadConflictProbe"), Json(1));

        // The independent configuration change stays committed; a later reload
        // with a stable revision publishes the mod changes.
        ASSERT_TRUE(root.reload_changed({}));
        auto after = root.content().get<TechDatabase>();
        ASSERT_TRUE(after);
        auto tech = (*after)->require_tech("root-isolation");
        ASSERT_TRUE(tech);
        EXPECT_EQ(*tech->get().description, "after");
        EXPECT_NE(root.content().get<TechDatabase>(), before->get<TechDatabase>().owner());
        validator.disconnect();
    });

const GameTestRegistration STORED_FUNCTION_DUPLICATE(
    "StoredFunctionCatalog", "DuplicateWinsBeforeDescriptorParsing", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create duplicate fixture directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove duplicate fixture directory");
        });
        auto path = [&](String const& name) { return File::relative_to(*directory, name); };
        if (!fixture.check(bool(File::write_file(String("[]"), path("preload.config"))),
                           "write empty preload list"))
            return;
        if (!fixture.check(bool(File::write_file(String(
                                                     R"({"name":"stored-function-test-provider"})"),
                                                 path("_metadata"))),
                           "write duplicate fixture provider metadata"))
            return;
        String const valid(R"({"sample":["Linear","Clamp",[0,4],[1,8]]})");
        if (!fixture.check(bool(File::write_file(valid, path("a.functions"))),
                           "write first candidate catalog file"))
            return;
        if (!fixture.check(bool(File::write_file(valid, path("b.functions"))),
                           "write second candidate catalog file"))
            return;

        Logger logger;
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto loadAssets = [&] {
            return Assets::create(logger, fixture.root().random(), fixture.root().log_map(),
                                  settings, {*directory});
        };
        auto assets = loadAssets();
        if (!fixture.check(bool(assets),
                           assets ? "load duplicate fixture assets" : assets.error().what()))
            return;
        auto files = (*assets)->scan_extension("functions");
        if (!fixture.check(bool(files),
                           files ? "scan duplicate fixture assets" : files.error().what()))
            return;
        if (!fixture.check(files->get().size() == 2,
                           "extension index contains both candidate catalog files"))
            return;
        // The catalog traverses the extension index, not sorted filenames.
        String const second = std::next(files->get().begin())->string();
        auto secondFile = path(File::base_name(second));
        if (!fixture.check(bool(File::write_file(String(R"({"sample":["Linear","Clamp",[0]]})"),
                                                 secondFile)),
                           "make the second declaration malformed"))
            return;

        auto duplicate = FunctionDatabase::create(**assets);
        if (!fixture.check(!duplicate, "duplicate name must reject catalog creation"))
            return;
        auto const& duplicateSummary = *duplicate.error().diagnostic_summary();
        auto duplicateText = std::string_view(duplicate.error().what());
        fixture.check(duplicateSummary.asset == second.utf8(),
                      "duplicate identifies the second declaration's asset");
        fixture.check(duplicateSummary.assetProvider.contains("stored-function-test-provider"),
                      "duplicate identifies its provider");
        fixture.check(duplicateText.contains("'sample' defined twice"), duplicateText);
        fixture.check(!duplicateText.contains("Each point must be a list of size 2"),
                      "duplicate is detected before parsing its descriptor");

        assets->reset();
        if (!fixture.check(bool(File::write_file(String(R"({"invalid":["Linear","Clamp",[0]]})"),
                                                 secondFile)),
                           "write the same malformed descriptor under a unique name"))
            return;
        assets = loadAssets();
        if (!fixture.check(bool(assets), assets ? "reload descriptor error fixture assets"
                                                : assets.error().what()))
            return;
        auto invalid = FunctionDatabase::create(**assets);
        if (!fixture.check(!invalid, "a malformed descriptor must reject catalog creation"))
            return;
        auto const& invalidSummary = *invalid.error().diagnostic_summary();
        auto invalidText = std::string_view(invalid.error().what());
        fixture.check(invalidSummary.asset == second.utf8(),
                      "descriptor error identifies the defining asset");
        fixture.check(invalidSummary.assetProvider.contains("stored-function-test-provider"),
                      "descriptor error identifies its provider");
        fixture.check(invalidText.contains("'invalid'"), invalidText);
        fixture.check(invalidText.contains("Each point must be a list of size 2"),
                      "descriptor error preserves the parser's cause");
    });

const GameTestRegistration STORED_FUNCTION_GENERATIONS(
    "StoredFunctionCatalog", "NamespacesAndOwnedLookupsSurviveReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "create generation fixture directory"
                                                      : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove generation fixture directory");
        });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "stored-function-generations");
        if (!fixture.check(bool(settings), settings ? "prepare generation fixture settings"
                                                    : settings.error().what()))
            return;
        auto path = [&](String const& name) {
            return File::relative_to(*directory, "assets/" + name);
        };
        auto curveFile = path("registry.functions");
        auto gridFile = path("registry.2functions");
        auto configFile = path("registry.configfunctions");
        if (!fixture.check(
                bool(File::write_file(
                    String(R"({"stored-function-registry-shared":["Linear","Clamp",[0,4],[1,8]]})"),
                    curveFile)),
                "write first-generation curve"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[[null,0,2],[0,[10,14]],[2,[16,20]]]]})"),
                    gridFile)),
                "write first-generation grid"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":[[1,{"generation":"first"}],[2,false],[3,true]]})"),
                    configFile)),
                "write first-generation config table"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-ores":[[1,[["copperore",1]]],[2,[["ironore",1]]],[3,[["goldore",1]]]]})"),
                    path("registry-ores.configfunctions"))),
                "write named biome ore bins"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"name":"stored-function-registry-biome","ores":"stored-function-registry-ores"})"),
                    path("registry.biome"))),
                "write biome using the named ore table"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), root ? "create isolated root" : root.error().what()))
            return;
        auto first = (*root)->content().get<FunctionDatabase>();
        if (!fixture.check(bool(first),
                           first ? "load first function catalog generation" : first.error().what()))
            return;

        auto biomes = (*root)->content().get<BiomeDatabase>();
        if (!fixture.check(bool(biomes), biomes ? "load the biome catalog" : biomes.error().what()))
            return;
        auto ores = (*biomes)->biome_ores("stored-function-registry-biome", 2.9f);
        fixture.check(ores == StringList{"copperore"},
                      ores ? "biome threat 2.9 selects the bin before truncated key 2"
                           : ores.error().what());
        ores = (*biomes)->biome_ores("stored-function-registry-biome", 3.0f);
        fixture.check(ores == StringList{"ironore"},
                      ores ? "biome threat 3 selects the strict predecessor bin"
                           : ores.error().what());

        String const name = "stored-function-registry-shared";
        Json const firstConfig = JsonObject{{"generation", "first"}};
        Json const secondConfig = JsonObject{{"generation", "second"}};
        for (auto const& names : {(*first)->named_functions(), (*first)->named_functions_2d(),
                                  (*first)->named_config_functions()})
            fixture.check(std::ranges::count(names, name) == 1,
                          "each namespace contains the shared name exactly once");
        fixture.check((*first)->evaluate(name, 0.5) == 6.0,
                      "first-generation direct curve evaluation");
        fixture.check((*first)->evaluate_2d(name, 1.0, 1.0) == 15.0,
                      "first-generation direct grid evaluation");
        fixture.check(!(*first)->evaluate("stored-function-registry-missing", 0.5),
                      "missing curve name reports an error");
        fixture.check(!(*first)->evaluate_2d("stored-function-registry-missing", 1.0, 1.0),
                      "missing grid name reports an error");
        auto curve = (*first)->named_function(name);
        auto grid = (*first)->function_2d(Json(name));
        auto config = (*first)->config_function(Json(name));
        if (!fixture.check(bool(curve), curve ? "hold the named curve" : curve.error().what()))
            return;
        if (!fixture.check(bool(grid), grid ? "hold the named grid" : grid.error().what()))
            return;
        if (!fixture.check(bool(config),
                           config ? "hold the named config table" : config.error().what()))
            return;
        fixture.check((*first)->function(Json(name)) == *curve,
                      "JSON string and direct name resolve the same curve");
        auto inlineCurve =
            (*first)->function(JsonArray{"Linear", "Clamp", JsonArray{0, 3}, JsonArray{1, 7}});
        auto inlineGrid = (*first)->function_2d(
            JsonArray{"Linear", "Clamp",
                      JsonArray{JsonArray{Json(), 0, 2}, JsonArray{0, JsonArray{8, 12}},
                                JsonArray{2, JsonArray{14, 18}}}});
        auto inlineConfig = (*first)->config_function(JsonArray{JsonArray{1, firstConfig}});
        if (!fixture.check(bool(inlineCurve),
                           inlineCurve ? "build inline curve" : inlineCurve.error().what()))
            return;
        if (!fixture.check(bool(inlineGrid),
                           inlineGrid ? "build inline grid" : inlineGrid.error().what()))
            return;
        if (!fixture.check(bool(inlineConfig), inlineConfig ? "build inline config table"
                                                            : inlineConfig.error().what()))
            return;

        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[0,8],[1,12]]})"),
                    curveFile)),
                "write second-generation curve"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":["Linear","Clamp",[[null,0,2],[0,[20,24]],[2,[26,30]]]]})"),
                    gridFile)),
                "write second-generation grid"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(
                        R"({"stored-function-registry-shared":[[1,{"generation":"second"}],[2,false],[3,true]]})"),
                    configFile)),
                "write second-generation config table"))
            return;
        auto reloaded = (*root)->reload();
        if (!fixture.check(bool(reloaded),
                           reloaded ? "reload isolated root" : reloaded.error().what()))
            return;
        auto second = (*root)->content().get<FunctionDatabase>();
        if (!fixture.check(bool(second), second ? "load second function catalog generation"
                                                : second.error().what()))
            return;
        fixture.check(*first != *second, "reload publishes a new catalog generation");
        fixture.check((*first)->evaluate(name, 0.5) == 6.0, "retired catalog retains its curve");
        fixture.check((*first)->evaluate_2d(name, 1.0, 1.0) == 15.0,
                      "retired catalog retains its grid");
        fixture.check((*second)->evaluate(name, 0.5) == 10.0,
                      "reloaded catalog evaluates the new curve");
        fixture.check((*second)->evaluate_2d(name, 1.0, 1.0) == 25.0,
                      "reloaded catalog evaluates the new grid");
        auto reloadedConfig = (*second)->config_function(Json(name));
        if (!fixture.check(bool(reloadedConfig), reloadedConfig ? "get the reloaded config table"
                                                                : reloadedConfig.error().what()))
            return;
        fixture.check((*reloadedConfig)->get(2.9) == secondConfig,
                      "reloaded config table selects its first bin");

        first->reset();
        fixture.check((*curve)->evaluate(0.5) == 6.0,
                      "named curve survives retirement of its catalog");
        fixture.check((*grid)->evaluate(1.0, 1.0) == 15.0,
                      "named grid survives retirement of its catalog");
        fixture.check((*config)->get(2.9) == firstConfig,
                      "named config table survives retirement of its catalog");
        fixture.check((*inlineCurve)->evaluate(0.5) == 5.0,
                      "inline curve owns its descriptor data");
        fixture.check((*inlineGrid)->evaluate(1.0, 1.0) == 13.0,
                      "inline grid owns its descriptor data");
        fixture.check((*inlineConfig)->get(2.9) == firstConfig,
                      "inline config table owns its descriptor data");
    });

const GameTestRegistration TECH_SYNC(
    "TechControllerRegression", "StableEquipmentAndForcedOverrideRestoration",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create tech test directory"))
            return;
        auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "tech-sync");
        if (!fixture.check(bool(settings), "prepare isolated tech assets"))
            return;
        auto bodyPath = File::relative_to(*directory, "assets/tech-sync-body.tech");
        auto bodyAsset =
            File::write_file(String(R"({"name":"tech-sync-body","type":"Body","scripts":[],
    "description":"Body fixture","shortDescription":"Body fixture","rarity":"common","icon":"/interface/missing.png"})"),
                             bodyPath);
        if (!fixture.check(bool(bodyAsset), "write body tech asset"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "create tech test root"))
            return;
        auto created = TechController::create(**root);
        if (!fixture.check(bool(created), "create tech controller"))
            return;
        auto& controller = **created;

        HashMap<TechType, String> equipped{{TechType::Head, "root-isolation"},
                                           {TechType::Body, "tech-sync-body"}};
        auto makeSave = [](StringList const& names, JsonObject const& storage) {
            JsonArray modules;
            for (auto const& name : names)
                modules.emplace_back(JsonObject{{"module", name}, {"scriptData", storage}});
            return Json(JsonObject{{"techModules", std::move(modules)}});
        };
        auto expectedOrder = equipped.values();
        auto saved = makeSave(expectedOrder, JsonObject{{"sentinel", 42}});
        if (!fixture.check(bool(controller.disk_load(saved)), "restore tech storage"))
            return;
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "synchronize unchanged equipment"))
            return;
        fixture.check(controller.disk_store() == saved,
                      "stable synchronization preserves order and script storage");

        auto restored = makeSave(expectedOrder, {});
        if (!fixture.check(bool(controller.reload_tech()), "force reload unchanged equipment"))
            return;
        fixture.check(controller.disk_store() == restored, "forced reload clears script storage");
        if (!fixture.check(bool(controller.set_override_tech({"root-isolation"})),
                           "activate tech override"))
            return;
        if (!fixture.check(bool(controller.set_override_tech({"tech-sync-body"})),
                           "replace tech override"))
            return;
        equipped.clear();
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "ignore equipment changes under override"))
            return;
        if (!fixture.check(bool(controller.clear_override_tech()), "clear tech override"))
            return;
        fixture.check(!controller.tech_overridden() && controller.disk_store() == restored,
                      "clear restores original ordered equipment");
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "apply equipment changes after restoration"))
            return;
        fixture.check(controller.disk_store() == makeSave({}, {}),
                      "synchronization resumes after clearing override");
    });

std::expected<void, StarException> write_tech_recovery_assets(String const& overlay) {
    for (auto const& [file, source] : std::initializer_list<
             std::pair<String, String>>{{"tech-recovery.animation", R"({"lights":{"lamp":{}}})"},
                                        {"tech-recovery-invalid.animation",
                                         R"({"lights":{"lamp":{"active":"invalid"}}})"},
                                        {"tech-recovery.lua", R"LUA(
        local function check_nested_switch()
          if techRecoveryNative then assert(techRecoveryNative.rejectsNestedSwitch()) end
        end
        local function set_effects(directives)
          tech.setToolUsageSuppressed(true)
          tech.setParentDirectives(directives)
        end
        function init()
          check_nested_switch()
          message.setHandler("techRecovery", function()
            storage.visits = (storage.visits or 0) + 1
            return storage.visits
          end)
          message.setHandler("enableRecoveryEffects", function()
            set_effects("?hueshift=30")
            return true
          end)
          local initDirectives = config.getParameter("initDirectives")
          if initDirectives then
            set_effects(initDirectives)
            tech.setParentState("Duck")
            tech.setParentHidden(true)
            tech.setParentOffset({1, 2})
            message.setHandler("disableInitRecoveryEffects", function()
              tech.setToolUsageSuppressed(false)
              tech.setParentDirectives(nil)
              return true
            end)
          end
          message.setHandler("corruptOnUninit", function()
            self.corrupt = true
            return true
          end)
        end
        function uninit()
          check_nested_switch()
          if self.corrupt then
            set_effects("?hueshift=60")
            storage = 17
          end
        end
      )LUA"},
                                        {"tech-input.lua", R"LUA(
        function init()
          script.setUpdateDelta(config.getParameter("delta"))
          self.mutate = config.getParameter("mutate", false)
          self.count = 0
          message.setHandler(config.getParameter("reply"), function()
            return {count = self.count, current = self.current, first = self.first,
                    dt = script.updateDt()}
          end)
        end
        function update(args)
          self.count = self.count + 1
          self.current = args
          self.first = self.first or args
          if self.mutate then
            args.mutated = true
            args.moves.mutated = true
            if self.count == 1 then techInputNative.changeInputs() end
          end
        end
      )LUA"},
                                        {"tech-recovery-bad-setup.lua", R"LUA(
        local reject, assign = error, rawset
        storage = {}
        setmetatable(_ENV, {__newindex = function(env, name, value)
          if name == "self" then reject("tech recovery fixture rejected native setup") end
          assign(env, name, value)
        end})
      )LUA"}}) {
        if (auto written = File::write_file(source, File::relative_to(overlay, file)); !written)
            return written;
    }

    JsonObject const live = {{"scripts", JsonArray{"tech-recovery.lua"}},
                             {"animator", "tech-recovery.animation"}};
    for (auto [name, config] : std::initializer_list<
             std::pair<String, JsonObject>>{{"tech-recovery-live", live},
                                            {"tech-recovery-override", live},
                                            {"tech-recovery-effects",
                                             {{"scripts", JsonArray{"tech-recovery.lua"}},
                                              {"initDirectives", "?brightness=15"}}},
                                            {"tech-input-two",
                                             {{"scripts", JsonArray{"tech-input.lua"}},
                                              {"delta", 2},
                                              {"mutate", true},
                                              {"reply", "techInputTwo"}}},
                                            {"tech-input-three",
                                             {{"scripts", JsonArray{"tech-input.lua"}},
                                              {"delta", 3},
                                              {"reply", "techInputThree"}}},
                                            {"tech-recovery-bad-visible", {{"visible", "invalid"}}},
                                            {"tech-recovery-bad-parts",
                                             {{"animationParts", JsonObject{{"part", false}}}}},
                                            {"tech-recovery-bad-animator",
                                             {{"animator", "tech-recovery-invalid.animation"}}},
                                            {"tech-recovery-bad-setup",
                                             {{"scripts",
                                               JsonArray{"tech-recovery-bad-setup.lua"}}}}}) {
        config["name"] = name;
        config["type"] = "Head";
        config["description"] = name;
        config["shortDescription"] = name;
        config["rarity"] = "common";
        config["icon"] = "/interface/missing.png";
        if (!config.contains("scripts"))
            config["scripts"] = JsonArray{};
        auto source = Json(std::move(config)).repr();
        if (!source)
            return std::unexpected(std::move(source.error()));
        if (auto written = File::write_file(*source, File::relative_to(overlay, name + ".tech"));
            !written)
            return written;
    }
    return {};
}

template <typename Body>
requires std::invocable<Body, TechController&, LuaRoot&, Npc&>
void run_tech_recovery_test(GameTest& fixture, Body&& body) {
    auto directory = File::temporary_directory(fixture.root().random());
    if (!fixture.check(bool(directory), "create tech recovery directory"))
        return;
    auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
    auto settings = isolation_settings(fixture.root_settings(), *directory, "tech-recovery");
    if (!fixture.check(bool(settings), "prepare tech recovery settings"))
        return;
    if (!fixture.check(bool(write_tech_recovery_assets(File::relative_to(*directory, "assets"))),
                       "write tech recovery assets"))
        return;
    auto root = Root::create(std::move(*settings));
    if (!fixture.check(bool(root), "create tech recovery root"))
        return;
    auto storage = File::ephemeral_file((*root)->random());
    if (!fixture.check(bool(storage), "allocate isolated tech recovery world storage"))
        return;
    auto world = WorldServer::create(**root, Vec2U(128, 128), std::move(*storage));
    if (!fixture.check(bool(world), "create tech recovery world"))
        return;
    auto close = make_scope_exit(
        [&] { fixture.check(bool((*world)->close()), "close tech recovery world"); });
    auto npcs = (*root)->content().get<NpcDatabase>();
    if (!fixture.check(bool(npcs), "load tech recovery parent catalog"))
        return;
    auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
    if (!fixture.check(bool(variant), "generate tech recovery parent"))
        return;
    auto parent = (*npcs)->create_npc(std::move(*variant));
    if (!fixture.check(bool(parent), "create tech recovery parent"))
        return;
    (*parent)->set_position(Vec2F(10, 10));
    if (!fixture.check(bool((*world)->add_entity(*parent)), "add tech recovery parent to world"))
        return;

    auto created = TechController::create(**root);
    if (!fixture.check(bool(created), "create tech recovery controller"))
        return;
    auto& controller = **created;
    auto stop = make_scope_exit(
        [&] { fixture.check(bool(controller.uninit()), "uninitialize tech recovery controller"); });
    if (!fixture.check(bool(controller.init(**parent, (*parent)->movement_controller(),
                                            (*parent)->status_controller())),
                       "initialize tech recovery controller"))
        return;
    auto luaRoot = (*world)->lua_root();
    if (!fixture.check(bool(luaRoot), "access tech recovery world's Lua root"))
        return;
    std::invoke(std::forward<Body>(body), controller, *luaRoot, **parent);
}

bool tech_recovery_replies(TechController& controller, String const& message,
                           Json const& expected) {
    auto reply = controller.receive_message(message, true);
    return reply && *reply && std::holds_alternative<Json>(**reply) &&
           std::get<Json>(**reply) == expected;
}

bool tech_recovery_effects(TechController const& controller, bool suppressed,
                           String const& directives) {
    return controller.tool_usage_suppressed() == suppressed &&
           controller.parent_directives().to_string() == directives;
}

const GameTestRegistration TECH_PREPARE_FAILURE(
    "TechControllerRegression", "PreparationFailureKeepsActiveEquipmentAndOverride",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot&, Npc&) {
            HashMap<TechType, String> const equipped{{TechType::Head, "tech-recovery-live"}};
            auto hasLight = [&] {
                List<LightSource> lights;
                return controller.append_light_sources(lights) && lights.size() == 1;
            };
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                   bool(controller.tick_master(0.0f)) && hasLight(),
                               "start equipped script and animator"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "techRecovery", 1) &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects",
                                                         true) &&
                                   tech_recovery_effects(controller, true, "?hueshift=30"),
                               "seed live equipment storage and aggregate effects"))
                return;
            int visits = 1;
            for (auto const& invalid :
                 StringList{"tech-recovery-bad-visible", "tech-recovery-bad-parts",
                            "tech-recovery-bad-animator"}) {
                if (!fixture.check(!controller.set_override_tech({"root-isolation", invalid}),
                                   "reject invalid first override after staging a valid candidate"))
                    return;
                if (!fixture.check(!controller.tech_overridden() && hasLight() &&
                                       tech_recovery_effects(controller, true, "?hueshift=30") &&
                                       tech_recovery_replies(controller, "techRecovery", ++visits),
                                   "failed first override preserves the equipped script, storage, "
                                   "animator, effects and gate"))
                    return;
            }
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                   tech_recovery_replies(controller, "techRecovery", ++visits),
                               "unchanged equipment sync does not restart the preserved script"))
                return;

            if (!fixture.check(bool(controller.set_override_tech({"tech-recovery-override"})) &&
                                   bool(controller.tick_master(0.0f)),
                               "activate a different valid override"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "techRecovery", 1) &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects", true),
                               "seed live override storage and aggregate effects"))
                return;
            if (!fixture.check(!controller.set_override_tech(
                                   {"root-isolation", "tech-recovery-bad-parts"}),
                               "reject a replacement override"))
                return;
            if (!fixture.check(controller.tech_overridden() && hasLight() &&
                                   tech_recovery_effects(controller, true, "?hueshift=30") &&
                                   bool(controller.sync_equipped_tech({})) &&
                                   tech_recovery_replies(controller, "techRecovery", 2),
                               "failed replacement keeps the running override and continues "
                               "ignoring equipment sync"))
                return;
            if (!fixture.check(bool(controller.clear_override_tech()),
                               "clear the preserved override"))
                return;
            fixture.check(!controller.tech_overridden() &&
                              tech_recovery_effects(controller, false, {}) &&
                              controller.disk_store() ==
                                  Json(JsonObject{
                                      {"techModules",
                                       JsonArray{JsonObject{{"module", "tech-recovery-live"},
                                                            {"scriptData", JsonObject{}}}}}}),
                          "clearing the preserved override restores equipment without its effects");
        });
    });

const GameTestRegistration TECH_LIFECYCLE_FAILURE(
    "TechControllerRegression", "LifecycleFailureCancelsOverrideAndRetriesSameEquipment",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot& luaRoot, Npc&) {
            LuaCallbacks native;
            auto registered = native.register_callback("rejectsNestedSwitch", [&controller] {
                return !controller.set_override_tech({"root-isolation"}) &&
                       !controller.clear_override_tech();
            });
            if (!fixture.check(bool(registered), "register native reentry probe"))
                return;
            luaRoot.add_callbacks("techRecoveryNative", native);

            HashMap<TechType, String> const equipped{{TechType::Head, "tech-recovery-live"}};
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                               "start equipment for lifecycle failure probes"))
                return;
            enum class Operation { First, Replace, Clear, Reload };
            for (auto operation :
                 {Operation::First, Operation::Replace, Operation::Clear, Operation::Reload}) {
                if (operation != Operation::First &&
                    !fixture.check(bool(controller.set_override_tech({"tech-recovery-live"})),
                                   "override with the same module name"))
                    return;
                if (!fixture
                         .check(tech_recovery_replies(controller, "enableRecoveryEffects", true) &&
                                    tech_recovery_replies(controller, "corruptOnUninit", true),
                                "publish effects and arm native storage failure after Lua uninit"))
                    return;
                auto failed = [&] {
                    if (operation == Operation::Clear)
                        return controller.clear_override_tech();
                    if (operation == Operation::Reload)
                        return controller.reload_tech();
                    return controller.set_override_tech({"root-isolation"});
                }();
                if (!fixture.check(!failed && !controller.tech_overridden(),
                                   "destructive uninit failure reports the error and cancels the "
                                   "override"))
                    return;
                auto retired = controller.receive_message("techRecovery", true);
                if (!fixture
                         .check(retired && !*retired &&
                                    tech_recovery_effects(controller, false, {}),
                                "failed uninit retires the Lua session and its aggregate effects"))
                    return;
                if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                       tech_recovery_replies(controller, "techRecovery", 1),
                                   "normal sync retries even though module names still match "
                                   "equipment"))
                    return;
            }

            if (!fixture.check(bool(controller.set_override_tech({"tech-recovery-live"})),
                               "activate override before native setup failure"))
                return;
            auto failed =
                controller.set_override_tech({"tech-recovery-effects", "tech-recovery-bad-setup"});
            if (!fixture.check(!failed && !controller.tech_overridden(),
                               "native script initialization failure cancels the override"))
                return;
            auto retired = controller.receive_message("techRecovery", true);
            if (!fixture
                     .check(retired && !*retired && tech_recovery_effects(controller, false, {}),
                            "initialization failure retires the earlier candidate and its effects"))
                return;
            fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                              tech_recovery_replies(controller, "techRecovery", 1),
                          "equipment sync rebuilds live scripts after failed initialization");
        });
    });

const GameTestRegistration TECH_EFFECT_RETIREMENT(
    "TechControllerRegression", "RetiresOnlyModuleAggregatesAndReappliesInitEffects",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot&, Npc& parent) {
            if (!fixture.check(bool(controller.set_override_tech(
                                   {"tech-recovery-live", "tech-recovery-effects"})) &&
                                   tech_recovery_effects(controller, true, "?brightness=15") &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects",
                                                         true) &&
                                   tech_recovery_effects(controller, true,
                                                         "?hueshift=30?brightness=15"),
                               "new init publishes effects and combines them in module order"))
                return;
            if (!fixture.check(bool(controller.uninit()) &&
                                   tech_recovery_effects(controller, false, {}),
                               "detach clears aggregate effects before another tick"))
                return;
            if (!fixture.check(bool(controller.init(parent, parent.movement_controller(),
                                                    parent.status_controller())) &&
                                   tech_recovery_effects(controller, true, "?brightness=15"),
                               "reattach publishes new effects without reviving old contributions"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "disableInitRecoveryEffects",
                                                     true) &&
                                   tech_recovery_effects(controller, false, {}),
                               "a silent reinitialized module no longer suppresses tools"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "enableRecoveryEffects", true) &&
                                   bool(controller.set_override_tech({"root-isolation"})) &&
                                   tech_recovery_effects(controller, false, {}),
                               "successful replacement clears retired aggregate effects"))
                return;
            fixture.check(controller.parent_state() == TechController::ParentState::Duck &&
                              controller.parent_hidden() &&
                              controller.parent_offset() == Vec2F(1, 2),
                          "retirement does not reset independent direct parent setters");
        });
    });

const GameTestRegistration TECH_INPUT_CADENCE(
    "TechControllerRegression", "PeriodicUpdatesKeepIndependentInputSnapshots",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot& luaRoot, Npc&) {
            LuaCallbacks native;
            auto registered = native.register_callback("changeInputs", [&controller] {
                controller.move_right();
                controller.begin_alt_fire();
            });
            if (!fixture.check(bool(registered),
                               "register native input change from the first module"))
                return;
            luaRoot.add_callbacks("techInputNative", native);
            if (!fixture.check(bool(controller.set_override_tech(
                                   {"tech-input-two", "tech-input-three"})),
                               "start two real scripts with different update deltas"))
                return;

            auto stepDt = [](unsigned tick) { return static_cast<float>(tick) / 128.0f; };
            auto expectedArgs = [&](unsigned updateTick, unsigned delta, bool firstModule) {
                JsonObject moves{{"run", updateTick == 1},
                                 {"up", false},
                                 {"down", updateTick == 4},
                                 {"left", updateTick == 1},
                                 {"right", (updateTick == 1 && !firstModule) || updateTick == 7},
                                 {"jump", updateTick == 1},
                                 {"primaryFire", updateTick < 5},
                                 {"altFire", (updateTick != 1 || !firstModule) && updateTick < 7},
                                 {"special1", updateTick == 1},
                                 {"special2", false},
                                 {"special3", updateTick == 4}};
                if (firstModule)
                    moves["mutated"] = true;
                JsonObject args{{"moves", std::move(moves)}, {"dt", delta * stepDt(updateTick)}};
                if (firstModule)
                    args["mutated"] = true;
                return Json(std::move(args));
            };
            for (unsigned tick = 1; tick <= 7; ++tick) {
                if (tick == 1) {
                    controller.set_should_run(true);
                    controller.move_left();
                    controller.jump();
                    controller.special(1);
                    controller.begin_primary_fire();
                } else if (tick == 2) {
                    controller.move_up();
                    controller.move_right();
                    controller.special(2);
                } else if (tick == 4) {
                    controller.move_down();
                    controller.special(3);
                } else if (tick == 5) {
                    controller.end_primary_fire();
                } else if (tick == 7) {
                    controller.move_right();
                    controller.end_alt_fire();
                }
                // Delta 2 runs on 1/3/5/7, delta 3 on 1/4/7; both skip 2 and 6.
                if (!fixture.check(bool(controller.tick_master(stepDt(tick))),
                                   "tick the real tech controller"))
                    return;
                auto checkModule = [&](String const& reply, unsigned delta, bool firstModule) {
                    unsigned priorUpdates = (tick - 1) / delta;
                    unsigned lastUpdate = 1 + priorUpdates * delta;
                    JsonObject expected{{"count", priorUpdates + 1},
                                        {"current", expectedArgs(lastUpdate, delta, firstModule)},
                                        {"first", expectedArgs(1, delta, firstModule)},
                                        {"dt", delta * stepDt(tick)}};
                    return tech_recovery_replies(controller, reply, Json(std::move(expected)));
                };
                if (!fixture.check(checkModule("techInputTwo", 2, true) &&
                                       checkModule("techInputThree", 3, false),
                                   "keep Lua tables independent, sample live moves per module, "
                                   "reset transient moves and update dt even on skipped ticks"))
                    return;
            }
        });
    });

[[nodiscard]] std::expected<void, StarException>
expect_isolation_consumers(Root& root, LuaContext& context, String const& owner,
                           String const& scriptOwner, String const& configurationOwner) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/root-isolation.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    EXPECT_EQ(config->get<String>("owner"), owner);
    auto database = root.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto tech = (*database)->require_tech("root-isolation");
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    EXPECT_EQ(*tech->get().description, owner);
    auto configuration = root.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto value = (*configuration)->get("rootIsolationOwner");
    if (!value)
        return std::unexpected(std::move(value.error()));
    EXPECT_EQ(value->as<String>(), configurationOwner);
    EXPECT_EQ(context.eval<String>("root.assetJson('/root-isolation.config').owner"), owner);
    EXPECT_EQ(context.eval<String>("root.techConfig('root-isolation').description"), owner);
    EXPECT_EQ(context.eval<String>("root.getConfiguration('rootIsolationOwner')"),
              configurationOwner);
    EXPECT_EQ(context.invoke_path<String>("isolationScriptOwner"), scriptOwner);
    return {};
}

[[nodiscard]] std::expected<std::shared_ptr<LuaRoot>, StarException>
isolation_lua(Root& root, bool utilities = false) {
    auto lua = LuaRoot::create(root);
    if (!lua)
        return std::unexpected(std::move(lua.error()));
    auto callbacks = lua_bindings::make_root_callbacks(root);
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    (*lua)->add_callbacks("root", *callbacks);
    if (utilities) {
        auto utilityCallbacks =
            lua_bindings::make_utility_callbacks(root.random(), root.logger(), root.log_map());
        if (!utilityCallbacks)
            return std::unexpected(std::move(utilityCallbacks.error()));
        (*lua)->add_callbacks("sb", *utilityCallbacks);
    }
    return std::move(*lua);
}

const GameTestRegistration DAMAGE_LUA_LOOKUP(
    "DamageLuaTest", "ResolvesDamageKindAgainstCurrentElementCatalog", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create damage Lua fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove damage Lua fixture");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "damage-lua");
        if (!fixture.check(bool(settings), "prepare damage Lua overlay"))
            return;
        auto damagePath = File::relative_to(*directory, "assets/damage");
        if (!fixture.check(bool(File::create_directories(damagePath)),
                           "create isolated damage asset path"))
            return;
        auto patchPath = File::relative_to(damagePath, "elementaltypes.config.patch");
        auto writeElement = [&](String const& resistance) {
            Json const element =
                JsonObject{{"resistanceStat", resistance}, {"damageNumberParticles", JsonObject{}}};
            Json const patch = JsonArray{
                JsonObject{{"op", "add"}, {"path", "/FixtureElement"}, {"value", element}}};
            return patch.repr().and_then(
                [&](String const& text) { return File::write_file(text, patchPath); });
        };
        if (!fixture
                 .check(writeElement("firstResistance") &&
                            File::write_file(
                                String(
                                    R"({"kind":"FixtureKind","elementalType":"FixtureElement"})"),
                                File::relative_to(damagePath, "fixture.damage")),
                        "write independent element and kind"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "initialize damage Lua fixture root"))
            return;
        auto lua = isolation_lua(**root);
        if (!fixture.check(bool(lua), "register real root callbacks"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create damage callback context"))
            return;
        auto checked = context->eval<bool>(R"LUA(
    assert(root.elementalType("fIXTUREkIND") == "FixtureElement")
    assert(root.elementalResistance("fixturekind") == "firstResistance")
    assert(root.elementalType("") == root.elementalType("DEFAULT"))
    assert(not pcall(root.elementalResistance, "FixtureElement"))
    return not pcall(root.elementalType, "FixtureElement")
  )LUA");
        if (!fixture.check(checked && *checked, checked
                                                    ? "callbacks look up kinds, not element names"
                                                    : checked.error().what()))
            return;
        if (!fixture.check(writeElement("secondResistance") && (*root)->reload(),
                           "replace the element catalog"))
            return;
        auto resistance = context->eval<String>("root.elementalResistance('FixtureKind')");
        fixture.check(resistance && *resistance == "secondResistance",
                      "the retained Lua callback reads the current catalog");
    });

const GameTestRegistration
    LIQUID_CONFIG_BINDING("LiquidsDatabaseTest", "LuaLookupPreservesNameAndIdSemantics",
                          [](GameTest& fixture) {
                              auto lua = isolation_lua(fixture.root());
                              if (!fixture.check(bool(lua), "create Lua root"))
                                  return;
                              auto context = (*lua)->create_context(StringList{});
                              if (!fixture.check(bool(context), "create liquid lookup context"))
                                  return;
                              auto checked = context->eval<bool>(R"LUA(
    local id = root.liquidId("water")
    local named, numbered = root.liquidConfig("water"), root.liquidConfig(id)
    assert(named.path == numbered.path and root.assetJson(named.path).liquidId == id)
    assert(named.config.name == "water" and numbered.config.liquidId == id)
    assert(root.liquidConfig("empty") == nil and root.liquidConfig(0) == nil)
    assert(not pcall(root.liquidConfig, "missing_liquid_lookup_fixture"))
    return root.liquidName(id) == "water"
  )LUA");
                              fixture.check(checked && *checked, checked ? "liquid name round-trip"
                                                                         : checked.error().what());
                          });

const GameTestRegistration LUA_NAME_SEED(
    "NameGeneratorConsumerTest", "LuaSeedOnlyDrawsFromRootWhenOmitted", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "lua-name-seed");
        ASSERT_TRUE(settings) << settings.error().what();
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto species = root.content().get<SpeciesDatabase>();
        ASSERT_TRUE(species) << species.error().what();
        auto human = (*species)->species("human");
        ASSERT_TRUE(human) << human.error().what();
        auto generator = root.content().get<PatternedNameGenerator>();
        ASSERT_TRUE(generator) << generator.error().what();
        auto lua = isolation_lua(root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();

        auto const& rules = (*human)->name_gen(Gender::Male);
        constexpr std::uint64_t GLOBAL_SEED = 31097;
        RandomService reference(GLOBAL_SEED);
        root.random().seed(GLOBAL_SEED);
        auto seeded = context->eval<String>(R"LUA(
    return root.generateName(root.assetJson("/species/human.species").nameGen[1], 0)
  )LUA");
        auto expectedSeeded = (*generator)->generate_name(rules, std::uint64_t{0});
        ASSERT_TRUE(seeded) << seeded.error().what();
        ASSERT_TRUE(expectedSeeded) << expectedSeeded.error().what();
        EXPECT_EQ(*seeded, *expectedSeeded);
        EXPECT_EQ(root.random().next_u64(), reference.next_u64());

        auto unseeded = context->eval<String>(R"LUA(
    return root.generateName(root.assetJson("/species/human.species").nameGen[1])
  )LUA");
        auto expectedUnseeded = (*generator)->generate_name(rules, reference.next_u64());
        ASSERT_TRUE(unseeded) << unseeded.error().what();
        ASSERT_TRUE(expectedUnseeded) << expectedUnseeded.error().what();
        EXPECT_EQ(*unseeded, *expectedUnseeded);
        EXPECT_EQ(root.random().next_u64(), reference.next_u64());
    });

const GameTestRegistration MATERIAL_CONFIG_BINDING(
    "MaterialDatabaseTest", "LuaLookupDistinguishesRealAndMetaAssets", [](GameTest& fixture) {
        auto lua = isolation_lua(fixture.root());
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create material lookup context"))
            return;
        auto checked = context->eval<bool>(R"LUA(
    local dirt = root.materialConfig("dirt")
    assert(root.materialConfig(dirt.config.materialId).path == dirt.path)
    assert(root.assetJson(dirt.path).materialName == "dirt")
    assert(root.materialConfig("metamaterial:empty") == nil and root.modConfig("metamod:none") == nil)
    assert(not pcall(root.materialConfig, "missing_material_lookup_fixture"))
    assert(not pcall(root.modConfig, "missing_mod_lookup_fixture"))
    return root.materialHealth("dirt") > 0
  )LUA");
        fixture.check(checked && *checked,
                      checked ? "material lookup contract" : checked.error().what());
    });

[[nodiscard]] std::expected<bool, StarException> isolation_log_contains(String const& path,
                                                                        String const& text) {
    auto content = File::read_file_string(path);
    if (!content)
        return std::unexpected(std::move(content.error()));
    return content->contains(text);
}

[[nodiscard]] std::expected<String, StarException> isolation_stored_owner(String const& directory) {
    auto content = File::read_file_string(File::relative_to(directory, "root-isolation.config"));
    if (!content)
        return std::unexpected(std::move(content.error()));
    auto json = Json::parse_json(*content);
    if (!json)
        return std::unexpected(std::move(json.error()));
    return json->get<String>("rootIsolationOwner");
}

const GameTestRegistration
    TIMED_DANCE("DanceTest", "RefreshAndFailedReplacement", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "dance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {
            overlay};  // No assetmissing fallback: exercise a real lookup failure.
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"name":"pose","states":[],"steps":[],"duration":2,"cycle":1,"cyclic":false})"),
            File::relative_to(overlay, "pose.dance")));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        TimedDance playback;
        ASSERT_TRUE(playback.set(**root, String("pose")));
        playback.tick(1.5f);
        ASSERT_TRUE(playback.set(**root, String("pose")));
        playback.tick(1.0f);
        ASSERT_EQ(playback.name, std::optional<String>("pose"));
        ASSERT_FALSE(playback.set(**root, String("missing")));
        playback.tick(0.75f);
        EXPECT_EQ(playback.name, std::optional<String>("pose"));
        playback.tick(0.25f);
        EXPECT_FALSE(playback.name);
    });

const GameTestRegistration
    SECURE_IDENTITY("RootTest", "SecureIdentityStability", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "identity");
        ASSERT_TRUE(settings) << settings.error().what();
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;

        auto const publicKey = root.identity().public_key();
        std::string_view message("identity\0regression", sizeof("identity\0regression") - 1);
        auto signature = root.identity().sign(std::span<char const>(message));
        EXPECT_TRUE(curve25519::verify(signature, publicKey, std::span<char const>(message)));
        ASSERT_TRUE(root.reload());
        EXPECT_EQ(root.identity().public_key(), publicKey);
        EXPECT_EQ(root.identity().sign(std::span<char const>(message)), signature);
    });

const GameTestRegistration
    ALT_MUSIC_LIFECYCLE("WorldClientTest", "AltMusicStopAndWorldChange", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto player = (*universe)->client()->main_player();
        auto uuid = player->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        ASSERT_TRUE((*universe)->client()->player_on_own_ship());
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);

        String const path = "/sfx/interface/voice_on.ogg";
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        // update_ambient uses nonblocking asset reads. Keep the real clip loaded.
        auto clip = (*assets)->audio(path);
        ASSERT_TRUE(clip) << clip.error().what();
        constexpr int ALT_LOOPS = 1234;
        JsonArray const playArgs{JsonArray{path}, 0, ALT_LOOPS};
        auto takeAltVoice = [&]() -> std::shared_ptr<AudioInstance> {
            for (auto& voice : world->pull_pending_music()) {
                if (voice->loops() == ALT_LOOPS)
                    return std::move(voice);
            }
            return {};
        };
        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "playAltMusic", playArgs));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        auto first = takeAltVoice();
        ASSERT_TRUE(first);

        Mixer mixer(root.logger(), 8000, 1);
        ASSERT_TRUE(mixer.play(first));
        first->set_volume(1.0f);  // Start the measured fade at full gain.
        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "stopAltMusic", {0.25}));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice());
        std::array<std::int16_t, 1000> samples{};
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_FALSE(first->finished());
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE(first->finished());
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice()) << "The finished alternate track must not restart";

        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "playAltMusic", playArgs));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        auto second = takeAltVoice();
        ASSERT_TRUE(second);
        ASSERT_TRUE(mixer.play(second));
        second->set_volume(1.0f);
        auto destination = InstanceWorldId("outpost");
        ASSERT_TRUE((*universe)->warp_player(destination));
        ASSERT_EQ((*universe)->current_player_world(), WorldId(destination));
        ASSERT_EQ(world, (*universe)->world_client());
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE(second->finished()) << "World reset must cancel the active voice";
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice()) << "The new world must not inherit the old playlist";
    });

const GameTestRegistration PRESENTATION_MESSAGE_FAILURES(
    "WorldClientTest", "PresentationMessageFailuresSettleBothPeers", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto player = (*universe)->client()->main_player();
        auto uuid = player->uuid();
        ASSERT_TRUE(uuid);
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        auto world = (*universe)->world_client();
        auto owner = connection_for_entity(player->entity_id());
        ASSERT_TRUE(owner);

        String const path = "/sfx/interface/voice_on.ogg";
        Json const invalidRadioVariant = JsonObject{{"text", JsonArray{}}};
        Json const invalidRadio =
            JsonObject{{"messageId", "radio-invalid-unselected"},
                       {"speciesMessage",
                        JsonObject{{"radio-regression-unselected", invalidRadioVariant}}}};
        std::pair<String, JsonArray> const invalid[] =
            {{"playCinematic", {}},
             {"playCinematic", {Json{}}},
             {"playCinematic", {JsonObject{}, 1}},
             {"playAltMusic", {Json(JsonArray{path, JsonObject{}})}},
             {"playAltMusic", {path, "slow"}},
             {"playAltMusic", {path, 0, 1e30}},
             {"playAltMusic", {path + ":subpath"}},
             {"stopAltMusic", {Json(JsonArray{})}},
             {"queueRadioMessage",
              {JsonObject{{"messageId", "radio-invalid"}, {"text", JsonArray{}}}}},
             {"queueRadioMessage",
              {JsonObject{{"messageId", "radio-invalid"}, {"speciesMessage", 3}}}},
             {"queueRadioMessage", {"radio-regression-missing-name"}},
             {"queueRadioMessage", {invalidRadio}}};

        // The relay must answer the original calling client's UUID (even for null
        // cinematics), rather than forwarding or losing the request.
        std::vector<RpcPromise<Json>> fromClient, fromServer;
        for (auto const& [message, args] : invalid) {
            auto sent = world->send_entity_message(String("missing-presentation-test-entity"),
                                                   message, args);
            ASSERT_TRUE(sent);
            fromClient.push_back(std::move(*sent));
        }

        // A server-originated request bypasses the relay check. Exercise the real
        // player and original server keepers, including a success after the errors.
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (fromServer.empty() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            auto sent =
                (*universe)
                    ->server()
                    ->execute_for_client(*owner,
                                         [&](WorldServer& server, std::shared_ptr<Player> remote)
                                             -> std::expected<void, StarException> {
                                             auto send = [&](String const& message,
                                                             JsonArray const& args)
                                                 -> std::expected<void, StarException> {
                                                 auto result =
                                                     server.send_entity_message(remote->entity_id(),
                                                                                message, args);
                                                 if (!result)
                                                     return std::unexpected(
                                                         std::move(result.error()));
                                                 fromServer.push_back(std::move(*result));
                                                 return {};
                                             };
                                             for (auto const& [message, args] : invalid) {
                                                 if (auto result = send(message, args); !result)
                                                     return result;
                                             }
                                             if (auto result =
                                                     send("unhandled-presentation-test-message",
                                                          {});
                                                 !result)
                                                 return result;
                                             if (auto result =
                                                     send("queueRadioMessage",
                                                          {JsonObject{{"messageId",
                                                                       "radio-after-errors"},
                                                                      {"important", true},
                                                                      {"portraitImage", ""},
                                                                      {"text", "Received"}}});
                                                 !result)
                                                 return result;
                                             return send("playCinematic",
                                                         {JsonObject{{"test", true}}});
                                         });
            ASSERT_TRUE(sent) << sent.error().what();
        }
        ASSERT_EQ(fromServer.size(), std::size(invalid) + 3);
        while (std::chrono::steady_clock::now() < deadline) {
            if (std::ranges::all_of(fromClient,
                                    [](auto const& p) { return p.finished() == true; }) &&
                std::ranges::all_of(fromServer, [](auto const& p) { return p.finished() == true; }))
                break;
            ASSERT_TRUE((*universe)->update());
        }
        for (std::size_t i = 0; i < std::size(invalid); ++i) {
            SCOPED_TRACE(i);
            auto reason = fromClient[i].error();
            ASSERT_TRUE(reason && *reason);
            EXPECT_NE(**reason, String("Unknown entity"));
            EXPECT_NE(**reason, String("Message not handled by entity"));
            auto serverReason = fromServer[i].error();
            ASSERT_TRUE(serverReason);
            EXPECT_EQ(*serverReason, *reason);
        }
        auto unhandled = fromServer[std::size(invalid)].error();
        ASSERT_TRUE(unhandled && *unhandled);
        EXPECT_EQ(**unhandled, "Message not handled by entity");
        auto radioResponse = fromServer[std::size(invalid) + 1].result();
        ASSERT_TRUE(radioResponse && *radioResponse);
        EXPECT_TRUE((**radioResponse).is_null());
        auto queued = player->pull_pending_radio_message();
        ASSERT_TRUE(queued && *queued);
        EXPECT_EQ((**queued).messageId, "radio-after-errors");
        auto accepted = fromServer.back().result();
        ASSERT_TRUE(accepted && *accepted);
        EXPECT_TRUE((**accepted).is_null());
        EXPECT_TRUE((*universe)->client()->is_connected());

        // Rejection is transactional. A malformed replacement cannot discard a
        // previously queued request; a single string track is not an empty list.
        ASSERT_TRUE(
            world->send_entity_message(player->entity_id(), "playAltMusic", {path, 0.25, 2}));
        auto bad = world->send_entity_message(player->entity_id(), "playAltMusic",
                                              {Json(JsonArray{path, 7})});
        ASSERT_TRUE(bad);
        EXPECT_EQ(bad->failed(), true);
        auto pending = player->pull_pending_alt_music();
        ASSERT_TRUE(pending && pending->tracks);
        EXPECT_EQ(*pending->tracks, StringList{path});
        EXPECT_EQ(pending->loops, 2);
        EXPECT_EQ(pending->fadeTime, 0.25f);
        // Unrelated native errors are not mistaken for a rejected cosmetic RPC.
        EXPECT_FALSE(world->send_entity_message(player->entity_id(), "recordEvent", {}));
    });

const GameTestRegistration MISSING_DEATH_BURST(
    "WorldClientTest", "MissingPlayerDeathBurstPreservesDropsAndRemoval", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto uuid = (*universe)->client()->main_player()->uuid();
        ASSERT_TRUE(uuid);
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        auto world = (*universe)->world_client();
        ASSERT_EQ(world->disable_death_drops(), false);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto created = (*factory)->create();
        ASSERT_TRUE(created);
        auto player = std::move(*created);
        auto const& client = (*universe)->client();
        player->set_client_context(client->client_context());
        player->set_statistics(client->statistics());
        player->set_universe_client(std::ref(*client));
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE(player->set_mode_type(PlayerMode::Hardcore));
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        auto descriptor = ItemDescriptor::create("dirtmaterial", 1);
        ASSERT_TRUE(descriptor);
        auto item = (*items)->item(*descriptor);
        ASSERT_TRUE(item && *item);
        ASSERT_TRUE(player->inventory()->set_swap_slot_item(*item));
        String const burst = "unconfigured-test-death-burst";
        ASSERT_TRUE(player->set_humanoid_parameter("deathParticles", Json(burst)));
        ASSERT_TRUE(player->refresh_humanoid_parameters());
        ASSERT_TRUE(world->add_entity(player));
        ASSERT_EQ(player->humanoid()->default_death_particles(), burst);
        ASSERT_FALSE(player->humanoid()->particles(burst));

        auto const deaths = player->log().death_count();
        auto const id = player->entity_id();
        std::shared_ptr<EntityCreatePacket> birth;
        for (auto const& packet : world->get_outgoing_packets())
            if (auto create = as<EntityCreatePacket>(packet); create && create->entityId == id)
                birth = std::move(create);
        ASSERT_TRUE(birth);
        ASSERT_TRUE(world->remove_entity(id, true));
        EXPECT_FALSE(world->entity(id));
        EXPECT_FALSE(player->in_world());
        EXPECT_EQ(player->log().death_count(), deaths + 1);
        EXPECT_FALSE(player->inventory()->swap_slot_item());
        std::shared_ptr<EntityDestroyPacket> death;
        bool sentDrop = false;
        for (auto const& packet : world->get_outgoing_packets()) {
            if (auto spawn = as<SpawnEntityPacket>(packet))
                sentDrop |= spawn->entityType == EntityType::ItemDrop;
            if (auto create = as<EntityCreatePacket>(packet))
                sentDrop |= create->entityType == EntityType::ItemDrop;
            if (auto remove = as<EntityDestroyPacket>(packet);
                remove && remove->entityId == id && remove->death)
                death = std::move(remove);
        }
        EXPECT_TRUE(sentDrop);
        ASSERT_TRUE(death);

        // Replay the actual master packets through the replica's immediate or
        // interpolated death path, including its final network state.
        ASSERT_TRUE(world->handle_incoming_packets({birth}));
        auto replica = world->entity(id);
        ASSERT_TRUE(replica && replica->is_slave());
        ASSERT_TRUE(world->handle_incoming_packets({death}));
        for (unsigned tick = 0; tick < 120 && replica->in_world(); ++tick)
            ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(replica->in_world());
        EXPECT_FALSE(world->entity(id));
    });

const GameTestRegistration
    DEATH_DROP_JSON("PlayerModeConfig", "DeathDropPolicyPreservesJsonRules", [](GameTest& fixture) {
        auto makeMode = [](Json value) {
            return PlayerModeConfig::create(JsonObject{{"deathDropItemTypes", std::move(value)}});
        };
        for (Json const& value : {Json{}, Json(JsonObject{}),
                                  Json(JsonObject{{"hunger", Json{}},
                                                  {"allowBeamUpUnderground", Json{}},
                                                  {"reviveCostPercentile", Json{}},
                                                  {"permadeath", Json{}}})}) {
            auto defaults = PlayerModeConfig::create(value);
            if (!fixture.check(bool(defaults),
                               "null or missing mode values retain legacy defaults"))
                return;
            fixture.check(defaults->hunger && !defaults->allowBeamUpUnderground &&
                              defaults->reviveCostPercentile == 0 && !defaults->permadeath &&
                              !defaults->deathDropPolicy.drops_all() &&
                              defaults->deathDropPolicy.selected_types() == std::nullopt,
                          "defaults do not drop inventory");
        }

        auto all = makeMode("all");
        fixture.check(all && all->deathDropPolicy.drops_all(),
                      "only the exact scalar all drops everything");
        for (String const& spelling :
             {String("ALL"), String("material"), String("unexpected-scalar")}) {
            auto none = makeMode(spelling);
            fixture.check(none && !none->deathDropPolicy.drops_all() &&
                              none->deathDropPolicy.selected_types() == std::nullopt,
                          "other scalars select no drops without validating an item type name");
        }
        fixture.check(!makeMode(Json{}) && !makeMode(7) &&
                          !makeMode(JsonArray{"unknown-before-wrong-shape", 7}),
                      "explicit null, non-string scalars and non-string list entries fail at "
                      "configuration load");

        auto empty = makeMode(JsonArray{});
        auto mixed = makeMode(JsonArray{"MATerial", "material", "GENERIC", "generic"});
        auto unknown = makeMode(JsonArray{"material", "all", "later-unknown"});
        if (!fixture.check(empty && mixed && unknown,
                           "all correctly shaped lists load regardless of ItemType names"))
            return;
        auto noMatches = empty->deathDropPolicy.selected_types();
        fixture.check(noMatches && *noMatches && !(**noMatches).contains(ItemType::MaterialItem),
                      "empty list stays a selection with no matching types");
        auto types = mixed->deathDropPolicy.selected_types();
        fixture.check(types && *types && (**types).contains(ItemType::MaterialItem) &&
                          (**types).contains(ItemType::Generic) &&
                          !(**types).contains(ItemType::ActiveItem),
                      "mixed case and duplicates select exactly the named types");
        auto deferred = unknown->deathDropPolicy.selected_types();
        fixture.check(!deferred && std::string_view(deferred.error().what()).find("Key 'all'") !=
                                       std::string_view::npos,
                      "selection reports the first invalid array item, including all used as an "
                      "ItemType");
    });

const GameTestRegistration DEATH_DROP_WORLD(
    "WorldClientTest", "DeathDropPolicyDefersInvalidTypesAndDropsOnlySelectedItems",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create death-drop fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove death-drop fixture directory");
        });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "death-drop-policy");
        if (!fixture.check(bool(settings), "isolate death-drop configuration"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        auto modes = File::write_file(String(R"([
    {"op":"add","path":"/casual/deathDropItemTypes","value":["material","unknown-death-drop-item-type"]},
    {"op":"add","path":"/hardcore/deathDropItemTypes","value":["MATerial","material","MATERIAL"]}
  ])"),
                                      File::relative_to(overlay, "playermodes.config.patch"));
        auto instances =
            File::write_file(String(R"([
    {"op":"add","path":"/outpost/disableDeathDrops","value":true}
  ])"),
                             File::relative_to(overlay, "instance_worlds.config.patch"));
        if (!fixture.check(modes && instances, "write isolated mode and instance rules"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "open death-drop fixture root"))
            return;
        auto universe = TestUniverse::create(**root, {100, 100});
        if (!fixture.check(bool(universe),
                           universe ? "connect death-drop fixture" : universe.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*universe)->close()), "close death-drop fixture"); });

        auto const& client = (*universe)->client();
        auto uuid = client->main_player()->uuid();
        if (!fixture.check(uuid && (*universe)->warp_player(ClientShipWorldId(*uuid)),
                           "enter the enabled ship world"))
            return;
        auto world = (*universe)->world_client();
        auto factory = (*root)->content().get<PlayerFactory>();
        auto database = (*root)->content().get<ItemDatabase>();
        if (!fixture.check(world->disable_death_drops() == false && factory && database,
                           "load enabled-world player and item catalogs"))
            return;
        auto created = (*factory)->create();
        if (!fixture.check(bool(created),
                           "create master test player despite an invalid type in casual rules"))
            return;
        auto player = std::move(*created);
        player->set_client_context(client->client_context());
        player->set_statistics(client->statistics());
        player->set_universe_client(std::ref(*client));
        if (!fixture.check(player->finalize_creation() && player->set_mode_type(PlayerMode::Casual),
                           "publish the invalid selection before death"))
            return;

        auto bagMaterial = ItemDescriptor::create("dirtmaterial", 3);
        auto generic = ItemDescriptor::create("plantfibre", 2);
        if (!fixture.check(bagMaterial && generic &&
                               (*database)->item_type(bagMaterial->name()) ==
                                   ItemType::MaterialItem &&
                               (*database)->item_type(generic->name()) == ItemType::Generic,
                           "use known material and generic item types"))
            return;
        auto inventory = player->inventory();
        auto fillMaterial = [&] {
            auto bag = (*database)->item(*bagMaterial);
            auto swap = (*database)->item(bagMaterial->with_count(1));
            if (!fixture.check(bag && *bag && swap && *swap, "create two distinct material stacks"))
                return false;
            auto leftover = inventory->add_to_bags(*bag);
            return fixture.check(leftover && !*leftover && inventory->set_swap_slot_item(*swap),
                                 "fill a bag and the swap slot");
        };
        auto unselected = (*database)->item(*generic);
        if (!fixture.check(unselected && *unselected &&
                               inventory->add_to_bags(*unselected) == std::shared_ptr<Item>{},
                           "put unselected generic items in a bag") ||
            !fillMaterial())
            return;
        auto const materialCount = [&] { return inventory->has_count_of_item(*bagMaterial); };
        auto const genericCount = [&] { return inventory->has_count_of_item(*generic); };
        auto const countDropPackets = [&] {
            return std::ranges::count_if(world->get_outgoing_packets(),
                                         [](std::shared_ptr<Packet> const& packet) {
                                             if (auto spawn = as<SpawnEntityPacket>(packet))
                                                 return spawn->entityType == EntityType::ItemDrop;
                                             if (auto create = as<EntityCreatePacket>(packet))
                                                 return create->entityType == EntityType::ItemDrop;
                                             return false;
                                         });
        };

        (void)world->get_outgoing_packets();
        if (!fixture.check(bool(world->add_entity(player)), "add test player to the enabled world"))
            return;
        auto id = player->entity_id();
        auto rejected = world->remove_entity(id, true);
        if (!fixture.check(!rejected && std::string_view(rejected.error().what())
                                                .find("unknown-death-drop-item-type") !=
                                            std::string_view::npos,
                           "invalid selection fails only at death in the enabled world"))
            return;
        if (!fixture.check(world->entity(id) == player && materialCount() == 4 &&
                               genericCount() == 2 && countDropPackets() == 0,
                           "error prevents partial inventory drops and player removal"))
            return;
        if (!fixture.check(player->set_mode_type(PlayerMode::Hardcore) &&
                               world->remove_entity(id, true),
                           "retry the death with the valid mode's case-insensitive selection"))
            return;
        fixture
            .check(!world->entity(id) && !player->in_world() && !inventory->swap_slot_item() &&
                       materialCount() == 0 && genericCount() == 2 && countDropPackets() == 2,
                   "selected bags and swap stack drop once each while other item types are kept");

        if (!fixture.check(bool((*universe)->warp_player(InstanceWorldId("outpost"))),
                           "enter patched outpost"))
            return;
        world = (*universe)->world_client();
        (void)world->get_outgoing_packets();
        if (!fixture.check(world->disable_death_drops() == true &&
                               player->set_mode_type(PlayerMode::Casual) && fillMaterial() &&
                               world->add_entity(player),
                           "add player with invalid mode rules to the disabled world"))
            return;
        id = player->entity_id();
        if (!fixture.check(bool(world->remove_entity(id, true)),
                           "disabled world bypasses invalid ItemType names at death"))
            return;
        fixture.check(!world->entity(id) && !player->in_world() && inventory->swap_slot_item() &&
                          materialCount() == 4 && genericCount() == 2 && countDropPackets() == 0,
                      "disabled world removes the player without dropping inventory");
    });

const GameTestRegistration MISSING_FLIGHT_CUES(
    "SkyPresentationTest", "BadCuesAreConsumedAcrossFlightStages", [](GameTest& fixture) {
        auto sky = Sky::create(fixture.root());
        ASSERT_TRUE(sky);
        SkyParameters destination;
        destination.seed = 1234;
        destination.settings =
            JsonObject{{"disembarkPath", JsonArray{}},   {"arrivalPath", JsonArray{}},
                       {"hyperspaceSpeedupTime", 1},     {"flyingTimer", 1},
                       {"hyperspaceSlowdownTime", 1},    {"enterHyperspaceAudioLeadIn", 1},
                       {"exitHyperspaceAudioLeadIn", 1}, {"enterHyperspaceAudio", false},
                       {"exitHyperspaceAudio", false},   {"arrivalAudio", false}};
        auto consume = [&](String const& cue) {
            auto first = (*sky)->pull_sounds();
            ASSERT_TRUE(first);
            EXPECT_TRUE(first->empty());
            // Repair only the cue in the same phase: it must not play late.
            auto repaired = destination;
            repaired.settings =
                json_merge(destination.settings, JsonObject{{cue, "/sfx/interface/voice_on.ogg"}});
            ASSERT_TRUE((*sky)->jump_to(repaired));
            auto second = (*sky)->pull_sounds();
            ASSERT_TRUE(second);
            EXPECT_TRUE(second->empty());
        };
        ASSERT_TRUE((*sky)->start_flying(true, false, destination.settings));
        ASSERT_TRUE((*sky)->update(0.1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::SpeedingUp);
        consume("enterHyperspaceAudio");
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::Maintain);
        consume("exitHyperspaceAudio");
        ASSERT_TRUE((*sky)->stop_flying_at(destination));
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::SlowingDown);
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->flying_type(), FlyingType::Arriving);
        consume("arrivalAudio");
        ASSERT_TRUE((*sky)->update(1));
        EXPECT_FALSE((*sky)->flying());
        EXPECT_EQ((*sky)->seed(), destination.seed);
    });

const GameTestRegistration VANISHED_WARP_TARGET(
    "UniverseServerTest", "ReturnsAfterSpawnTargetDisappearsDuringWarp", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto client = (*universe)->client();
        auto player = client->main_player();
        player->log().set_intro_complete(true);
        WorldId const original = InstanceWorldId("outpost");
        ASSERT_TRUE((*universe)->warp_player(original));
        ASSERT_EQ((*universe)->current_player_world(), original);
        auto world = (*universe)->world_client();
        auto owner = connection_for_entity(player->entity_id());
        ASSERT_TRUE(owner);

        // A real client-owned teleporter in the same world passes the spawn check,
        // then removeClient erases it before addClient resolves the unique target.
        String const targetId = "temporary-warp-regression";
        SpawnTarget const target = SpawnTargetUniqueEntity(targetId);
        auto objects = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto object =
            (*objects)->create_object("stoneteleporter",
                                      JsonObject{{"clientEntityMode", "ClientMasterAllowed"},
                                                 {"uniqueId", targetId},
                                                 {"unbreakable", true},
                                                 {"scripts", JsonArray{}}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position(Vec2I::floor(player->position()) + Vec2I(12, 0)));
        ASSERT_TRUE(world->add_entity(*object));
        ASSERT_TRUE((*object)->is_master());
        bool available = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!available && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            auto observed =
                (*universe)
                    ->server()
                    ->execute_for_client(*owner,
                                         [&](WorldServer& server, std::shared_ptr<Player>)
                                             -> std::expected<void, StarException> {
                                             auto valid = server.spawn_target_valid(target);
                                             if (!valid)
                                                 return std::unexpected(std::move(valid.error()));
                                             available = *valid;
                                             return {};
                                         });
            ASSERT_TRUE(observed) << observed.error().what();
        }
        ASSERT_TRUE(available);
        ASSERT_TRUE(client->warp_player(WarpToWorld(original, target), false));
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (((*object)->in_world() || !world->in_world() ||
                (*universe)->current_player_world() != original) &&
               std::chrono::steady_clock::now() < deadline) {
            auto updated = (*universe)->update();
            ASSERT_TRUE(updated) << updated.error().what();
        }
        EXPECT_FALSE((*object)->in_world()) << "The original world was never left";
        EXPECT_TRUE(world->in_world());
        EXPECT_EQ((*universe)->current_player_world(), original)
            << "The queued return position must survive the failed join";
        EXPECT_TRUE(client->is_connected());
    });

const GameTestRegistration HIGHLIGHT_SETTINGS_ASSET_INVALIDATION(
    "WorldClientTest", "HighlightSettingsFollowAssetInvalidationAndLiveOption",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "highlights");
        ASSERT_TRUE(settings) << settings.error().what();
        auto path = File::relative_to(settings->assetSources.back(), "highlights.config.patch");
        auto write = [&](String const& contents) { return File::write_file(contents, path); };
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.5,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        auto objectPath =
            File::relative_to(settings->assetSources.back(), "highlight-target.object");
        ASSERT_TRUE(File::write_file(String(R"({
            "objectName":"highlight-target", "hasObjectItem":false,
            "clientEntityMode":"ClientMasterAllowed", "interactAction":"ScriptPane",
            "orientations":[{"imageLayers":[], "spaces":[[0,0]], "anchors":[]}]
        })"),
                                     objectPath));
        auto isolated = Root::create(std::move(*settings));
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;

        auto input = Input::create(root);
        ASSERT_TRUE(input) << input.error().what();
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto inputCallbacks = lua_bindings::make_input_callbacks(**input);
        ASSERT_TRUE(inputCallbacks) << inputCallbacks.error().what();
        ASSERT_TRUE((*universe)->set_lua_callbacks("input", *inputCallbacks));
        auto players = root.content().get<PlayerFactory>();
        ASSERT_TRUE(players) << players.error().what();
        auto player = (*players)->create();
        ASSERT_TRUE(player) << player.error().what();
        ASSERT_TRUE((*player)->finalize_creation());
        (*player)->set_admin(true);
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        auto context =
            ClientContext::create(root.logger(), Uuid::nil(), *uuid, MIN_CLIENT_CONNECTION_ID, {});
        ASSERT_TRUE(context) << context.error().what();
        (*player)->set_client_context(*context);
        auto client = WorldClient::create(root, *player, (*universe)->lua_root(), **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        auto worldTemplate = WorldTemplate::create(root, Vec2U{128, 128});
        ASSERT_TRUE(worldTemplate) << worldTemplate.error().what();
        auto templateData = (*worldTemplate)->store();
        ASSERT_TRUE(templateData) << templateData.error().what();
        auto sky = Sky::create(root, (*worldTemplate)->sky_parameters(), false);
        ASSERT_TRUE(sky) << sky.error().what();
        auto skyUpdate = (*sky)->write_update();
        ASSERT_TRUE(skyUpdate) << skyUpdate.error().what();
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = MIN_CLIENT_CONNECTION_ID;
        start->templateData = std::move(*templateData);
        start->skyData = std::move(skyUpdate->first);
        start->playerStart = start->playerRespawn = {64, 64};
        start->respawnInWorld = true;
        start->worldProperties = JsonObject{};
        auto started = world.handle_incoming_packets({start});
        ASSERT_TRUE(started) << started.error().what();
        world.set_client_window({60, 60, 70, 70});
        world.set_full_bright(true);

        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        Vec2I const target{66, 64};
        auto tiles = std::make_shared<TileArrayUpdatePacket>();
        tiles->min = target;
        NetTile air;
        air.foreground = air.background = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        ASSERT_TRUE(tiles->array.set_size({1, 1}, air));
        ASSERT_TRUE(world.handle_incoming_packets({tiles}));
        auto object = (*objects)->create_object("highlight-target");
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position(target));
        ASSERT_TRUE(world.add_entity(*object));
        ASSERT_TRUE((*object)->is_interactive());
        ASSERT_FALSE((*object)->interactive_spaces().empty());
        (*player)->aim(Vec2F(target) + Vec2F::filled(0.5f));
        auto aimed = (*player)->best_interaction_entity(false);
        ASSERT_TRUE(aimed && *aimed);
        ASSERT_EQ((*aimed)->entity_id(), (*object)->entity_id());

        auto config = root.configuration();
        ASSERT_TRUE(config) << config.error().what();
        WorldRenderData frame;
        auto render = [&] { return world.render(frame, 0, std::nullopt, PresentationContext{}); };
        auto isInteractive = [](EntityDrawables const& drawable) {
            return drawable.highlightEffect.type == EntityHighlightEffectType::Interactive;
        };
        auto expectPulse = [&](float level) {
            auto rendered = render();
            ASSERT_TRUE(rendered) << rendered.error().what();
            auto effect = std::ranges::find_if(frame.entityDrawables, isInteractive);
            ASSERT_NE(effect, frame.entityDrawables.end());
            EXPECT_FLOAT_EQ(effect->highlightEffect.level, level);
        };
        auto tick = [&] { return world.update(1.0f / 60.0f); };

        ASSERT_TRUE((*config)->set("interactiveHighlight", true));
        expectPulse(0.75f);
        ASSERT_TRUE((*config)->set("interactiveHighlight", false));
        ASSERT_TRUE(render());
        EXPECT_FALSE(std::ranges::any_of(frame.entityDrawables, isInteractive));
        world.set_interactive_highlight_mode(true);
        ASSERT_TRUE(tick());

        ASSERT_TRUE(write(R"({"interactivePulseAmount":1,"interactivePulseRate":0,
                              "inspectionFlickerAmount":"invalid"})"));
        expectPulse(0.75f);
        ASSERT_TRUE(root.hot_reload());
        expectPulse(0.5f);
        auto badFlicker = tick();
        ASSERT_FALSE(badFlicker);
        EXPECT_TRUE(badFlicker.error().is<JsonException>()) << badFlicker.error().what();

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.25,"interactivePulseRate":"invalid",
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(tick());
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto badRate = render();
            ASSERT_FALSE(badRate);
            EXPECT_TRUE(badRate.error().is<JsonException>()) << badRate.error().what();
        }
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.25,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.hot_reload());
        expectPulse(0.875f);

        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.75,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.reload());
        expectPulse(0.625f);
        ASSERT_TRUE(tick());
    });

const GameTestRegistration TILE_ARRAY_PATCH_AND_RESEND(
    "WorldClientTest", "TileArrayPatchesPreserveOtherCellsAndFullResendResetsDamage",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world && world->in_world());

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        NetTile air;
        air.foreground = EMPTY_MATERIAL_ID;
        air.background = *dirt;
        air.collision = CollisionKind::None;
        auto solid = air;
        solid.foreground = *dirt;
        solid.collision = CollisionKind::Block;

        constexpr int SIZE = WORLD_SECTOR_SIZE;
        auto const geometry = world->geometry();
        int const width = static_cast<int>(geometry.width());
        int const height = static_cast<int>(geometry.height());
        ASSERT_GT(width, SIZE);
        ASSERT_GE(height, SIZE);
        int const lastSectorX = (width - 1) / SIZE * SIZE;
        Vec2I const damaged{8, 8}, predicted{11, 11}, haloSpace{width - 1, 9};
        auto snapshot = std::make_shared<TileArrayUpdatePacket>();
        snapshot->min = {0, 0};
        ASSERT_TRUE(snapshot->array.set_size({SIZE, SIZE}, air));
        snapshot->array(damaged[0], damaged[1]) = solid;
        auto lastSector = std::make_shared<TileArrayUpdatePacket>();
        lastSector->min = {lastSectorX, 0};
        ASSERT_TRUE(lastSector->array.set_size(Vec2S(width - lastSectorX, SIZE), air));
        lastSector->array(width - 1 - lastSectorX, 10).backgroundHueShift = 41;
        ASSERT_TRUE(world->handle_incoming_packets({snapshot, lastSector}));

        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto const coefficient =
            parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f});
        ASSERT_GT(coefficient, 0);
        TileDamageStatus status;
        status.damage(parameters->get(), {}, {TileDamageType::Blockish, 0.75f / coefficient});
        auto foregroundDamage =
            std::make_shared<TileDamageUpdatePacket>(damaged, TileLayer::Foreground, status);
        auto backgroundDamage =
            std::make_shared<TileDamageUpdatePacket>(damaged, TileLayer::Background, status);
        ASSERT_TRUE(world->handle_incoming_packets({foregroundDamage, backgroundDamage}));
        TileDamage const hit{TileDamageType::Blockish, 0.5f / coefficient};

        PlaceMaterial const placement{TileLayer::Foreground, *dirt, 53,
                                      TileCollisionOverride::Block};
        auto edit = world->apply_tile_modifications({{predicted, placement}}, true);
        ASSERT_TRUE(edit) << edit.error().what();
        ASSERT_TRUE(edit->empty());
        auto const insidePrediction = Vec2F(predicted) + Vec2F(0.625f, 0.625f);
        ASSERT_EQ(world->point_collision(insidePrediction), true);

        auto const hasHaloBlock = [&] {
            return world->collision_blocks_satisfy(RectI::with_size(haloSpace, {1, 1}),
                                                   [](CollisionBlock const& block)
                                                       -> std::expected<bool, StarException> {
                                                       return block.kind == CollisionKind::Block;
                                                   });
        };
        ASSERT_EQ(hasHaloBlock(), false);
        auto first = std::make_shared<TileArrayUpdatePacket>();
        first->min = damaged;
        ASSERT_TRUE(first->array.set_size({1, 1}, solid));
        first->array(0, 0).foregroundHueShift = 37;
        ASSERT_TRUE(world->handle_incoming_packets({first}));

        // A tile at wrapped x=0 generates geometry in the preceding sector's
        // already-warm, untouched output space.
        auto second = std::make_shared<TileArrayUpdatePacket>();
        second->min = {width, 10};
        ASSERT_TRUE(second->array.set_size({1, 1}, solid));
        ASSERT_TRUE(world->handle_incoming_packets({second}));
        EXPECT_EQ(world->material_hue_shift(damaged, TileLayer::Foreground), MaterialHue{37});
        EXPECT_EQ(world->material_hue_shift({width - 1, 10}, TileLayer::Background),
                  MaterialHue{41});
        EXPECT_EQ(world->material({0, 10}, TileLayer::Foreground), *dirt);
        for (auto layer : {TileLayer::Foreground, TileLayer::Background})
            EXPECT_EQ(world->damage_would_destroy(damaged, layer, hit), true);
        EXPECT_EQ(hasHaloBlock(), true);
        EXPECT_EQ(world->point_collision(insidePrediction), true);

        ASSERT_TRUE(world->handle_incoming_packets({snapshot}));
        EXPECT_EQ(world->material_hue_shift(damaged, TileLayer::Foreground), MaterialHue{0});
        EXPECT_EQ(world->material_hue_shift({width - 1, 10}, TileLayer::Background),
                  MaterialHue{41});
        for (auto layer : {TileLayer::Foreground, TileLayer::Background})
            EXPECT_EQ(world->damage_would_destroy(damaged, layer, hit), false);
        EXPECT_EQ(hasHaloBlock(), false);
        EXPECT_EQ(world->point_collision(insidePrediction), true);

        auto confirm = std::make_shared<TileArrayUpdatePacket>();
        confirm->min = predicted;
        ASSERT_TRUE(confirm->array.set_size({1, 1}, solid));
        confirm->array(0, 0).foregroundHueShift = 53;
        ASSERT_TRUE(world->handle_incoming_packets({confirm}));
        confirm->array(0, 0) = air;
        ASSERT_TRUE(world->handle_incoming_packets({confirm}));
        EXPECT_EQ(world->point_collision(insidePrediction), false);

        // The same canonical tile occurs twice. Both images must be applied in payload order.
        auto repeated = std::make_shared<TileArrayUpdatePacket>();
        repeated->min = {-1, 12};
        ASSERT_TRUE(repeated->array.set_size(Vec2S(width + 1, 1), air));
        repeated->array(0, 0) = solid;
        repeated->array(width, 0).backgroundHueShift = 77;
        ASSERT_TRUE(world->handle_incoming_packets({repeated}));
        EXPECT_EQ(world->material({width - 1, 12}, TileLayer::Foreground), EMPTY_MATERIAL_ID);
        EXPECT_EQ(world->material_hue_shift({width - 1, 12}, TileLayer::Background),
                  MaterialHue{77});
    });

const GameTestRegistration PREDICTION_LIQUID_UPDATE(
    "WorldClientTest", "LiquidPacketPreservesPredictedTerrain", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        // A local packet batch gives us a known loaded neighborhood, independently
        // of the outpost layout. No network tick can acknowledge our pending edit.
        NetTile air;
        air.background = *dirt;
        air.foreground = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        air.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({7, 7}, air));
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        Vec2I const position(11, 11);
        auto change =
            world->apply_tile_modifications({{position,
                                              PlaceMaterial{TileLayer::Foreground, *dirt, 53,
                                                            TileCollisionOverride::Block}}},
                                            true);
        ASSERT_TRUE(change) << change.error().what();
        ASSERT_TRUE(change->empty());
        auto inside = Vec2F(position) + Vec2F(0.625f, 0.625f);
        auto cached = world->point_collision(inside);
        ASSERT_TRUE(cached) << cached.error().what();
        ASSERT_TRUE(*cached);

        auto liquid = std::make_shared<TileLiquidUpdatePacket>(position, air.liquid);
        auto neighbor = std::make_shared<TileUpdatePacket>();
        neighbor->position = position + Vec2I(1, 0);
        neighbor->tile = air;
        neighbor->tile.collision = CollisionKind::Platform;
        ASSERT_TRUE(world->handle_incoming_packets({liquid, neighbor}));
        auto rebuilt = world->point_collision(inside);
        ASSERT_TRUE(rebuilt) << rebuilt.error().what();
        EXPECT_TRUE(*rebuilt)
            << "Neighbor refresh lost a foreground prediction after an unrelated liquid packet";

        auto falling = (*materials)->material_id("redtoyblock");
        auto cascading = (*materials)->material_id("sand");
        ASSERT_TRUE(falling);
        ASSERT_TRUE(cascading);
        Vec2I const fallingPos(10, 11), cascadingPos(12, 11), invalidPos(11, 12);
        auto placements =
            world->apply_tile_modifications({{fallingPos,
                                              PlaceMaterial{TileLayer::Foreground, *falling, 63}},
                                             {cascadingPos,
                                              PlaceMaterial{TileLayer::Foreground, *cascading, 73}},
                                             {invalidPos, PlaceLiquid{1, 1.0f}}},
                                            true);
        ASSERT_TRUE(placements) << placements.error().what();
        ASSERT_TRUE(placements->empty());
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        EXPECT_FALSE(
            world->apply_tile_modifications({{invalidPos,
                                              PlaceMaterial{TileLayer::Foreground, missing, 83}}},
                                            true));

        world->set_client_window(RectI::with_size({8, 8}, {7, 7}));
        WorldRenderData frame;
        auto rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto predictedTile = [&](Vec2I pos) -> RenderTile const& {
            auto index = pos - frame.tileMinPosition;
            return frame.tiles(index[0], index[1]);
        };
        EXPECT_EQ(predictedTile(position).foreground, *dirt);
        EXPECT_EQ(predictedTile(position).foregroundHueShift, 53);
        for (auto pos : {fallingPos, cascadingPos}) {
            EXPECT_EQ(predictedTile(pos).foreground, STRUCTURE_MATERIAL_ID);
            EXPECT_EQ(predictedTile(pos).foregroundHueShift, air.foregroundHueShift);
        }
        EXPECT_EQ(predictedTile(invalidPos).foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(predictedTile(invalidPos).liquidId, 1);
        EXPECT_EQ(predictedTile(invalidPos).liquidLevel, 255);
    });

const GameTestRegistration FAILED_TILE_EDIT_PREDICTION(
    "WorldClientTest", "FailedTileEditBatchRestoresPredictions", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        ASSERT_FALSE(world->is_headless());
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));

        constexpr LiquidId WATER = 1;
        Vec2I const position(11, 11), earlierPos(10, 11), invalidPos(11, 12);
        NetTile air;
        air.background = *dirt;
        air.foreground = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        air.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({7, 7}, air));
        auto index = position - patch->min;
        patch->array(index[0], index[1]).liquid = {WATER, 255};
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        world->set_client_window(RectI::with_size(patch->min, {7, 7}));
        world->set_full_bright(true);

        // Remove the outgoing requests without acknowledging either one.
        auto collected = world->collect_liquid({position}, WATER);
        ASSERT_TRUE(collected && *collected);
        TileModificationList const earlier{{earlierPos, PlaceLiquid{WATER, 1.0f}}};
        auto prior = world->apply_tile_modifications(earlier, true);
        ASSERT_TRUE(prior) << prior.error().what();
        ASSERT_TRUE(prior->empty());
        (void)world->get_outgoing_packets();

        WorldRenderData frame;
        auto renderedTile = [&](Vec2I pos) -> RenderTile const& {
            auto local = pos - frame.tileMinPosition;
            return frame.tiles(local[0], local[1]);
        };
        auto rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        ASSERT_EQ(renderedTile(position).liquidId, EMPTY_LIQUID_ID);
        ASSERT_EQ(renderedTile(position).liquidLevel, 0);
        ASSERT_EQ(world->liquid_level(position).liquid, WATER);

        auto inside = Vec2F(position) + Vec2F(0.625f, 0.625f);
        auto before = world->point_collision(inside);
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_FALSE(*before);
        PlaceMaterial const terrain{TileLayer::Foreground, *dirt, 53, TileCollisionOverride::Block};
        PlaceMaterial const malformed{TileLayer::Foreground, missing, {}};
        TileModificationList const good{{position, PlaceLiquid{WATER, 0.25f}}, {position, terrain}};
        auto broken = good;
        broken.emplace_back(invalidPos, malformed);
        EXPECT_FALSE(world->apply_tile_modifications(broken, true));
        EXPECT_TRUE(world->get_outgoing_packets().empty());

        auto after = world->point_collision(inside);
        ASSERT_TRUE(after) << after.error().what();
        EXPECT_FALSE(*after);
        rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        EXPECT_EQ(renderedTile(position).foreground, air.foreground);
        EXPECT_EQ(renderedTile(position).foregroundHueShift, air.foregroundHueShift);
        EXPECT_EQ(renderedTile(position).liquidId, EMPTY_LIQUID_ID);
        EXPECT_EQ(renderedTile(position).liquidLevel, 0);
        EXPECT_EQ(renderedTile(earlierPos).liquidId, WATER);
        EXPECT_EQ(renderedTile(earlierPos).liquidLevel, 255);

        auto duplicate = world->apply_tile_modifications(earlier, true);
        ASSERT_TRUE(duplicate) << duplicate.error().what();
        EXPECT_EQ(duplicate->size(), 1u);
        EXPECT_TRUE(world->get_outgoing_packets().empty());

        // Replacement preflight only looks up the material for background
        // eligibility. Fail there after queuing the valid foreground key.
        PlaceMaterial const malformedBackground{TileLayer::Background, missing, {}};
        EXPECT_FALSE(world->replace_tiles({{position, terrain}, {invalidPos, malformedBackground}},
                                          TileDamage{}, false));
        EXPECT_TRUE(world->get_outgoing_packets().empty());
        auto retried = world->apply_tile_modifications(good, true);
        ASSERT_TRUE(retried) << retried.error().what();
        ASSERT_TRUE(retried->empty());
        auto outgoing = world->get_outgoing_packets();
        ASSERT_EQ(outgoing.size(), 1u);
        auto packet = as<ModifyTileListPacket>(outgoing.front());
        ASSERT_TRUE(packet);
        ASSERT_EQ(packet->modifications.size(), 2u);
        EXPECT_TRUE(std::holds_alternative<PlaceLiquid>(packet->modifications[0].second));
        EXPECT_TRUE(std::holds_alternative<PlaceMaterial>(packet->modifications[1].second));
        auto collided = world->point_collision(inside);
        ASSERT_TRUE(collided) << collided.error().what();
        EXPECT_TRUE(*collided);
    });

const GameTestRegistration SIGNED_BROADCAST_LIFECYCLE(
    "RootTest", "SignedBroadcastPublicationAndKeyReplacement", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, Vec2U(100, 100));
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto ready = (*universe)->wait_for_world_ready();
        ASSERT_TRUE(ready) << ready.error().what();
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        std::shared_ptr<Player> player;
        ASSERT_TRUE(world->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (auto candidate = as<Player>(entity); candidate && candidate->is_master())
                    player = std::move(candidate);
                return {};
            }));
        ASSERT_TRUE(player);
        String const property = "SecretBroadcastPublicKey";
        String const legacyTag(
            std::string("\0SE_VOICE_SIGNING_KEY", sizeof("\0SE_VOICE_SIGNING_KEY") - 1));
        auto const& key = root.identity().public_key();
        String const expectedKey(std::string(key.begin(), key.end()));
        DataStreamBuffer encodedKey;
        ASSERT_TRUE(encodedKey.write(Json(expectedKey)));
        String const expectedProperty(
            std::string(encodedKey.data().span().begin(), encodedKey.data().span().end()));
        auto expectPublished = [&] {
            auto published = player->get_secret_property_ref(property);
            ASSERT_TRUE(published);
            EXPECT_EQ(published->get(), expectedProperty);
            auto legacy = player->effects_animator()->global_tag(legacyTag);
            ASSERT_TRUE(legacy);
            EXPECT_EQ(legacy->get(), expectedKey);
        };
        ASSERT_NO_FATAL_FAILURE(expectPublished());
        ASSERT_TRUE(player->set_secret_property(property, Json()));
        player->effects_animator()->remove_global_tag(legacyTag);
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());
        ASSERT_TRUE(player->set_secret_property(property, 17));
        player->effects_animator()->set_global_tag(legacyTag, "replaced");
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());

        std::vector<std::string> received;
        world->broadcast_callback() =
            [&](std::shared_ptr<Player> source,
                StringView message) -> std::expected<bool, StarException> {
            EXPECT_EQ(source, player);
            received.emplace_back(message.utf8());
            return true;
        };
        auto clearCallback = make_scope_exit([&] { world->broadcast_callback() = {}; });
        std::string_view outbound("outbound\0payload", sizeof("outbound\0payload") - 1);
        ASSERT_TRUE(world->send_secret_broadcast(StringView(outbound), false, false));
        std::size_t outboundCount = 0;
        for (auto const& packet : world->get_outgoing_packets()) {
            auto damage = as<DamageNotificationPacket>(packet);
            if (!damage)
                continue;
            auto wire =
                damage->remoteDamageNotification.damageNotification.targetMaterialKind.utf8();
            constexpr std::string_view PREFIX("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
            if (!wire.starts_with(PREFIX))
                continue;
            ASSERT_EQ(wire.size(), PREFIX.size() + curve25519::SIGNATURE_SIZE + outbound.size());
            EXPECT_EQ(wire.substr(PREFIX.size() + curve25519::SIGNATURE_SIZE), outbound);
            auto verifier = curve25519::Verifier::create(key);
            ASSERT_TRUE(verifier);
            EXPECT_TRUE(
                verifier->verify(std::span<char const>(
                                     wire.substr(PREFIX.size(), curve25519::SIGNATURE_SIZE)),
                                 std::span<char const>(outbound)));
            ++outboundCount;
        }
        EXPECT_EQ(outboundCount, 1u);
        curve25519::SecretKey replacementSeed{};
        replacementSeed[0] = 71;
        auto replacement = curve25519::KeySet::from_seed(replacementSeed);
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto makePacket = [&](curve25519::KeySet const& signer, bool legacy) {
            std::string_view payload("signed\0payload", sizeof("signed\0payload") - 1);
            auto signature = signer.sign(std::span<char const>(payload));
            std::string wire = legacy ? std::string("data\0voice\0", sizeof("data\0voice\0") - 1)
                                      : std::string("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
            wire.append(signature.begin(), signature.end());
            wire.append(payload);
            auto packet = std::make_shared<DamageNotificationPacket>();
            packet->remoteDamageNotification.sourceEntityId = player->entity_id();
            packet->remoteDamageNotification.damageNotification.targetMaterialKind =
                String(std::move(wire));
            return packet;
        };
        for (bool legacy : {false, true}) {
            SCOPED_TRACE(legacy ? "StarExtensions" : "secret broadcast");
            auto publish = [&](String const& publicKey) -> std::expected<void, StarException> {
                if (legacy) {
                    player->effects_animator()->set_global_tag(legacyTag, publicKey);
                    return {};
                }
                return player->set_secret_property(property, publicKey);
            };
            ASSERT_TRUE(publish(expectedKey));
            auto originalPacket = makePacket(root.identity(), legacy);
            auto before = received.size();
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            ASSERT_EQ(received.size(), before + 1);
            EXPECT_EQ(received.back(),
                      legacy ? std::string("Voice\0signed\0payload",
                                           sizeof("Voice\0signed\0payload") - 1)
                             : std::string("signed\0payload", sizeof("signed\0payload") - 1));
            for (std::size_t length : {0u, 1u, 31u, 33u, 32u}) {
                ASSERT_TRUE(publish(String(std::string(length, '\0'))));
                ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
                EXPECT_EQ(received.size(), before + 1);
            }
            if (legacy) {
                player->effects_animator()->remove_global_tag(legacyTag);
            } else {
                ASSERT_TRUE(player->set_secret_property(property, Json()));
            }
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            EXPECT_EQ(received.size(), before + 1);
            auto const& replacementKey = replacement->public_key();
            ASSERT_TRUE(publish(String(std::string(replacementKey.begin(), replacementKey.end()))));
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            EXPECT_EQ(received.size(), before + 1);
            ASSERT_TRUE(world->handle_incoming_packets({makePacket(*replacement, legacy)}));
            EXPECT_EQ(received.size(), before + 2);
        }
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());
    });

const GameTestRegistration
    LUA_CONFIGURATION_PATHS("RootTest", "LuaConfigurationPaths", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "lua-paths");
        ASSERT_TRUE(settings) << settings.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        auto version = (*configuration)->get("configurationVersion");
        ASSERT_TRUE(version) << version.error().what();
        auto exercised = context->eval(R"LUA(
    assert(not pcall(root.getConfigurationPath, ""))
    assert(not pcall(root.getConfigurationPath, "title.multiPlayerAccount"))
    assert(not pcall(root.setConfigurationPath, "safe.luaHttp.enabled", true))
    for _, path in ipairs({"", "configurationVersion", "configurationVersion.client"}) do
      assert(not pcall(root.setConfigurationPath, path, 0))
      assert(not pcall(root.setConfigurationPath, path, nil))
    end
    local key = "configurationVersion]extra"
    root.setConfigurationPath(key, false)
    assert(root.getConfiguration(key) == false)
    root.setConfiguration(key, 0)
    assert(root.getConfigurationPath(key) == 0)
    root.setConfigurationPath(key, nil)
    assert(root.getConfiguration(key) == nil)
  )LUA");
        ASSERT_TRUE(exercised) << exercised.error().what();
        EXPECT_EQ((*configuration)->get("configurationVersion"), *version);
    });

const GameTestRegistration MOD_PUBLICATION(
    "RootTest", "ModSwitchPublishesMatchingSourcesAndPermissions", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create isolated mod switch fixture"))
            return;
        auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
        auto makeMods = [&](String const& name) -> std::expected<String, StarException> {
            auto mods = File::relative_to(*directory, name);
            auto source = File::relative_to(mods, "source");
            if (auto made = File::create_directory(mods); !made)
                return std::unexpected(std::move(made.error()));
            if (auto made = File::create_directory(source); !made)
                return std::unexpected(std::move(made.error()));
            auto metadata = Json(JsonObject{{"name", name}}).repr();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            if (auto saved = File::write_file(*metadata, File::relative_to(source, "_metadata"));
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved =
                    File::write_file(String("[]"), File::relative_to(source, "preload.config"));
                !saved)
                return std::unexpected(std::move(saved.error()));
            return mods;
        };
        auto first = makeMods("first");
        auto second = makeMods("second");
        if (!fixture.check(first && second, "write two real mod sources"))
            return;
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources.clear();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.assetsSettings.allowRemoteAssets = true;
        auto defaults = settings.defaultConfiguration.set_path("safe.allowRemoteAssets", true);
        if (!fixture.check(bool(defaults), "install initial asset policy"))
            return;
        settings.defaultConfiguration = std::move(*defaults);
        auto created = Root::create(std::move(settings));
        if (!fixture.check(bool(created), "create isolated root"))
            return;
        auto& root = **created;
        std::string encoded = "/opensb_data;bin;";
        if (!fixture.check(bool(append_embedded_data(encoded, std::span(std::string_view("probe")),
                                                     EmbeddedCompressionMethod::None)),
                           "encode permission probe"))
            return;
        String const path(std::move(encoded));
        String const firstName = "first", secondName = "second";
        auto matches = [&](Assets const& assets, bool newGeneration) {
            auto data = assets.bytes(path, true);
            return assets.asset_source_path_for_name(newGeneration ? secondName : firstName)
                       .has_value() &&
                   !assets.asset_source_path_for_name(newGeneration ? firstName : secondName) &&
                   (newGeneration ? data && **data == ByteArray::from_string("probe")
                                  : !data && std::string_view(data.error().what())
                                                 .contains("safe.allowRemoteAssets"));
        };
        if (!fixture.check(bool(root.load_mods({*first}, false)), "stage first directory"))
            return;
        auto config = root.configuration();
        if (!fixture.check(config && (*config)->set_path("safe.allowRemoteAssets", false),
                           "deny old-generation probe"))
            return;
        auto held = root.assets();
        if (!fixture.check(held && matches(**held, false), "first source denies embedded data"))
            return;
        auto deferred = root.load_mods({*second}, false);
        auto same = root.assets();
        if (!fixture.check(deferred && same && *same == *held,
                           "staging alone keeps the published assets"))
            return;
        // A racing reader may get either complete generation, never a mixed one.
        auto listener =
            std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                auto loaded = root.assets();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (!matches(**loaded, true))
                    return std::unexpected(
                        StarException("Listener observed stale assets or permissions"));
                return root.load_mods({*first}, false);
            });
        auto subscription = root.subscribe_reload(listener);
        std::barrier start(2);
        auto reader = std::async(std::launch::async, [&] {
            start.arrive_and_wait();
            return root.assets();
        });
        start.arrive_and_wait();
        auto switched = root.load_mods({*second});
        auto observed = reader.get();
        if (!fixture.check(bool(switched), switched ? "switch mods" : switched.error().what()))
            return;
        auto current = root.assets();
        if (!fixture.check(observed && (matches(**observed, false) || matches(**observed, true)) &&
                               current && matches(**current, true) && matches(**held, false),
                           "reader and retained owners see coherent generations"))
            return;
        subscription.disconnect();
        if (!fixture.check(bool(root.reload()), "apply directories staged by listener"))
            return;
        auto next = root.assets();
        fixture.check(next && (*next)->asset_source_path_for_name("first") &&
                          (*next)->bytes(path, true),
                      "listener can stage directories without changing the active generation");
    });

const GameTestRegistration MOD_STORAGE_METADATA_RELOAD(
    "RootTest", "ModStorageMetadataReloadKeepsSourceIdentity", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto mods = File::relative_to(*directory, "mods");
        auto source = File::relative_to(mods, "source");
        auto metadata = File::relative_to(source, "_metadata");
        ASSERT_TRUE(File::create_directory(mods));
        ASSERT_TRUE(File::create_directory(source));
        ASSERT_TRUE(File::write_file(String(R"({"name":"OriginalOwner"})"), metadata));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto settings = fixture.root_settings();
        settings.assetDirectories = {mods};
        settings.assetSources.clear();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto oldAssets = (*root)->assets();
        ASSERT_TRUE(oldAssets) << oldAssets.error().what();
        auto oldPath = (*oldAssets)->asset_source_path_for_name("OriginalOwner");
        ASSERT_TRUE(oldPath);
        EXPECT_EQ(oldPath->get(), source);
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("originalowner"));
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("source"));
        auto oldId = (*root)->mod_storage_id(**oldAssets, oldPath->get());
        ASSERT_TRUE(oldId) << oldId.error().what();
        EXPECT_EQ(oldId->get(), "OriginalOwner");

        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->eval<void>("root.setModStorage('value', 42, 'OriginalOwner')"));
        ASSERT_TRUE(File::write_file(String(R"({"name":"RenamedOwner"})"), metadata));
        ASSERT_TRUE((*root)->hot_reload());
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("RenamedOwner"));
        EXPECT_EQ(context->eval<int>("root.getModStorage('value', 'RenamedOwner')"), 42);

        auto otherSource = File::relative_to(mods, "other-source");
        ASSERT_TRUE(File::create_directory(otherSource));
        ASSERT_TRUE(File::write_file(String(R"({"name":"SeparateOwner"})"),
                                     File::relative_to(otherSource, "_metadata")));
        ASSERT_TRUE((*root)->reload());
        auto newAssets = (*root)->assets();
        ASSERT_TRUE(newAssets) << newAssets.error().what();
        EXPECT_FALSE((*newAssets)->asset_source_path_for_name("OriginalOwner"));
        auto newPath = (*newAssets)->asset_source_path_for_name("RenamedOwner");
        ASSERT_TRUE(newPath);
        EXPECT_EQ(newPath->get(), source);
        auto otherId = (*root)->mod_storage_id(**newAssets, otherSource);
        ASSERT_TRUE(otherId) << otherId.error().what();
        EXPECT_EQ(otherId->get(), "SeparateOwner");
        auto newId = (*root)->mod_storage_id(**newAssets, newPath->get());
        ASSERT_TRUE(newId) << newId.error().what();
        EXPECT_EQ(std::addressof(oldId->get()), std::addressof(newId->get()));
        EXPECT_EQ(oldPath->get(), source);
        EXPECT_TRUE((*oldAssets)->asset_source_path_for_name("OriginalOwner"));
        EXPECT_EQ(context->eval<int>("root.getModStorage('value', 'RenamedOwner')"), 42);
        auto rejected = context->eval<Json>("root.getModStorage('value', 'OriginalOwner')");
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what())
                      .find("no loaded mod is named 'OriginalOwner'"),
                  std::string_view::npos);
    });

const GameTestRegistration
    STRICT_LUA_TAGS("RootTest", "StrictLuaTagFormatting", [](GameTest& fixture) {
        auto lua = isolation_lua(fixture.root(), true);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto result = context->eval<Json>(R"LUA(
    local rejected = {}
    for i, text in ipairs({"<missing>", "<>", "<worldName"}) do
      rejected[i] = not pcall(sb.formatTags, text, {worldName = "日"})
    end
    return {
      text = sb.formatTags("<<worldName> <worldName> {not:std-format}",
        {worldName = "日%<literal>"}),
      binary = sb.formatTags("a\0<x>b", {x = "z\0q"}),
      rejected = rejected,
      recovered = sb.formatTags("<worldName>", {worldName = "again"})
    }
  )LUA");
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(result->get<String>("text"), String("<worldName> 日%<literal> {not:std-format}"));
        EXPECT_EQ(result->get<String>("binary"), String(std::string("a\0z\0qb", 6)));
        EXPECT_EQ(result->get("rejected"), Json(JsonArray{true, true, true}));
        EXPECT_EQ(result->get<String>("recovered"), String("again"));
    });

const GameTestRegistration
    LUA_HTTP_CANCELLATION("RootTest", "LuaHttpCancellation", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "http");
        ASSERT_TRUE(settings) << settings.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        auto session = std::make_shared<LuaHttpSession>(**root);
        auto callbacks = lua_bindings::make_http_callbacks(session, true);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->set_callbacks("http", *callbacks));
        auto lua = [&](String const& script) -> testing::AssertionResult {
            if (auto result = context->eval<void>(script); !result)
                return testing::AssertionFailure() << result.error().what();
            return testing::AssertionSuccess();
        };
        auto listener = TcpSocket::listen((*root)->logger(), {HostAddress::localhost(), 0});
        ASSERT_TRUE(listener) << listener.error().what();
        ASSERT_TRUE((*listener)->set_non_blocking(true));
        ASSERT_TRUE(context->set_path("url", Star::format("http://127.0.0.1:{}/",
                                                          (*listener)->local_address().port())));
        ASSERT_TRUE(lua("unavailable = http.get(url); assert(unavailable:status() == 'failed')"));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua(R"LUA(
    for _, p in ipairs({
      http.createRequest("HEAD", url),
      http.get("http://"),
      http.get("file:///example"),
      http.get("https://user@example.test/"),
      http.get(url .. "\0suffix"),
      http.get(url, {headers = {hOsT = "other.example"}}),
      http.get(url, {headers = {[":authority"] = "example.test"}}),
      http.get(url, {headers = {["Not A Token"] = "value"}}),
      http.get(url, {headers = {["X-Label"] = "embedded\0byte"}}),
      http.get(url, {headers = {["X-Label"] = "carriage\rreturn"}}),
      http.get(url, {headers = {["X-Label"] = "line\nbreak"}}),
      http.get(url, {timeout = -1}),
      http.get(url, {timeout = 2147483647})
    }) do
      assert(p:status() == "failed" and p:error() ~= nil)
    end
  )LUA"));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua("ipv6 = http.get('http://[::1]:8080/?a=b')"));
        auto ipv6 = session->approval();
        ASSERT_TRUE(ipv6);
        EXPECT_EQ(ipv6->domain, String("[::1]"));
        ASSERT_TRUE(lua("assert(ipv6:cancel())"));
        ASSERT_FALSE(session->approval());

        ASSERT_TRUE(lua(R"LUA(
    first = http.get(url)
    second = http.get("https://MiXeD.Example:8443?x=1")
    third = http.get("http://third.example/")
    same = http.get("http://mixed.example/another-path")
    assert(first:status() == "pending" and second:status() == "pending")
  )LUA"));
        auto first = session->approval();
        ASSERT_TRUE(first);
        EXPECT_EQ(first->domain, String("127.0.0.1"));
        ASSERT_TRUE(lua(R"LUA(
    assert(first:cancel() and not first:cancel())
    assert(first:finished() and first:failed() and first:cancelled())
    assert(not first:succeeded() and first:result() == nil and first:error() ~= nil)
    reissued = http.get(url)
  )LUA"));
        auto second = session->approval();
        ASSERT_TRUE(second);
        EXPECT_EQ(second->domain, String("mixed.example"));
        ASSERT_TRUE(
            lua("sibling = http.get('https://MIXED.example/last'); assert(sibling:cancel())"));
        ASSERT_EQ(session->approval(), second);
        ASSERT_TRUE(session->resolve_approval(second->id, false, true));
        ASSERT_TRUE(lua(R"LUA(
    assert(second:status() == "failed" and not second:cancelled())
    assert(same:status() == "failed" and not http.isTrusted("mixed.example"))
    assert(third:status() == "pending" and reissued:status() == "pending")
  )LUA"));
        auto third = session->approval();
        ASSERT_TRUE(third);
        EXPECT_EQ(third->domain, String("third.example"));
        // A preference edit while a prompt is open must not turn a failed Remember
        // into authorization, a stuck queue, or a native UI callback failure.
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", Json(false)));
        ASSERT_TRUE(session->resolve_approval(third->id, true, true));
        ASSERT_TRUE(lua(
            "assert(third:failed() and not third:cancelled() and reissued:status() == 'pending')"));
        EXPECT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"), Json(false));
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        auto reissued = session->approval();
        ASSERT_TRUE(reissued);
        ASSERT_EQ(reissued->domain, first->domain);
        ASSERT_NE(reissued->id, first->id);
        ASSERT_TRUE(session->resolve_approval(first->id, true, true));
        ASSERT_EQ(session->approval(), reissued);
        ASSERT_TRUE(
            lua("assert(reissued:status() == 'pending' and not http.isTrusted('127.0.0.1'))"));
        ASSERT_TRUE(session->resolve_approval(reissued->id, false, false));
        ASSERT_FALSE(session->approval());

        // A discarded Lua value must neither abandon a live request nor outlive its scope.
        std::stop_source discardedScope;
        (*engine)->set_promise_lifetime(discardedScope.get_token());
        ASSERT_TRUE(lua("http.get(url)"));
        ASSERT_TRUE((*engine)->collect_garbage());
        auto discarded = session->approval();
        ASSERT_TRUE(discarded);
        discardedScope.request_stop();
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(session->resolve_approval(discarded->id, true, true));
        ASSERT_TRUE(lua("assert(http.get(url):cancelled())"));
        ASSERT_FALSE(session->approval());
        (*engine)->set_promise_lifetime({});

        ASSERT_TRUE(lua("withdrawn = http.get(url); queued = http.get('http://queued.example/')"));
        auto withdrawn = session->approval();
        ASSERT_TRUE(withdrawn);
        ASSERT_TRUE(session->set_approval_available(false));
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(lua("assert(withdrawn:status() == 'failed' and queued:status() == 'failed')"));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_TRUE(lua("stop_pending = http.get(url)"));
        auto stopPending = session->approval();
        ASSERT_TRUE(stopPending);
        ASSERT_TRUE(session->resolve_approval(withdrawn->id, true, true));
        ASSERT_EQ(session->approval(), stopPending);
        ASSERT_TRUE(session->stop());
        ASSERT_FALSE(session->approval());
        ASSERT_TRUE(session->resolve_approval(stopPending->id, true, true));
        ASSERT_TRUE(session->poll());
        ASSERT_TRUE(lua("assert(stop_pending:cancelled() and http.get(url):cancelled() and "
                        "first:cancelled())"));
        EXPECT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"), Json(JsonArray{}));
        // After joining, a stale approval cannot have left a connection in the backlog.
        auto unexpectedConnection = (*listener)->accept((*root)->logger());
        ASSERT_TRUE(unexpectedConnection) << unexpectedConnection.error().what();
        ASSERT_FALSE(*unexpectedConnection);

        session = std::make_shared<LuaHttpSession>(**root);
        auto liveCallbacks = lua_bindings::make_http_callbacks(session, true);
        ASSERT_TRUE(liveCallbacks) << liveCallbacks.error().what();
        ASSERT_TRUE(context->set_path("http", LUA_NIL));
        ASSERT_TRUE(context->set_callbacks("http", *liveCallbacks));
        ASSERT_TRUE(session->set_approval_available(true));
        ASSERT_TRUE(
            (*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{"Known.Example"}));
        ASSERT_TRUE(
            lua("assert(http.isTrusted('known.example') and http.isTrusted('KNOWN.EXAMPLE'))"));
        ASSERT_TRUE((*configuration)->set_path("safe.luaHttp.trustedSites", JsonArray{}));
        ASSERT_TRUE(lua("assert(not http.isTrusted('KNOWN.EXAMPLE'))"));
        auto acceptRequest = [&](std::string_view method = "GET", std::string_view body = {},
                                 std::string_view expectedHeader = {})
            -> std::expected<std::unique_ptr<TcpSocket>, StarException> {
            auto ready = (*listener)->wait_for_data(false, std::chrono::steady_clock::now() +
                                                               std::chrono::seconds(5));
            if (!ready)
                return std::unexpected(std::move(ready.error()));
            auto socket = (*listener)->accept((*root)->logger());
            if (!socket)
                return std::unexpected(std::move(socket.error()));
            if (!*socket)
                return std::unexpected(StarException("HTTP loopback request was not accepted"));
            if (auto timeout = (*socket)->set_timeout(5000); !timeout)
                return std::unexpected(std::move(timeout.error()));
            std::string headers;
            while (headers.find("\r\n\r\n") == std::string::npos) {
                std::array<char, 1024> buffer;
                auto received = (*socket)->receive(buffer);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                if (!*received)
                    return std::unexpected(
                        StarException("HTTP loopback closed before request headers"));
                headers.append(buffer.data(), *received);
            }
            if (!headers.starts_with(std::format("{} / HTTP/", method)))
                return std::unexpected(StarException("Incorrect HTTP request line"));
            auto bodyOffset = headers.find("\r\n\r\n") + 4;
            if (!expectedHeader.empty() &&
                !std::string_view(headers).substr(0, bodyOffset).contains(expectedHeader))
                return std::unexpected(StarException("Missing expected HTTP request header"));
            while (headers.size() - bodyOffset < body.size()) {
                std::array<char, 1024> buffer;
                auto received = (*socket)->receive(buffer);
                if (!received)
                    return std::unexpected(std::move(received.error()));
                if (!*received)
                    return std::unexpected(StarException("Truncated HTTP request body"));
                headers.append(buffer.data(), *received);
            }
            if (std::string_view(headers).substr(bodyOffset) != body)
                return std::unexpected(StarException("Incorrect HTTP request body"));
            return std::move(*socket);
        };
        auto respond = [](TcpSocket& socket, std::string_view status, std::string_view body,
                          std::string_view headers = {}) -> std::expected<void, StarException> {
            auto response =
                std::format("HTTP/1.1 {}\r\n{}Content-Length: {}\r\nConnection: close\r\n\r\n{}",
                            status, headers, body.size(), body);
            std::span<char const> remaining(response.data(), response.size());
            while (!remaining.empty()) {
                auto sent = socket.send(remaining);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                if (!*sent)
                    return std::unexpected(StarException("HTTP loopback send made no progress"));
                remaining = remaining.subspan(*sent);
            }
            socket.close();
            return {};
        };
        auto awaitResponse = [&]() -> testing::AssertionResult {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (std::chrono::steady_clock::now() < deadline) {
                auto finished = context->eval<bool>("return response:finished()");
                if (!finished)
                    return testing::AssertionFailure() << finished.error().what();
                if (*finished)
                    return testing::AssertionSuccess();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return testing::AssertionFailure() << "HTTP response did not settle";
        };

        std::stop_source activeScope;
        (*engine)->set_promise_lifetime(activeScope.get_token());
        ASSERT_TRUE(lua("active = http.get(url, {timeout = 5})"));
        auto current = session->approval();
        ASSERT_TRUE(current);
        ASSERT_EQ(current->domain, String("127.0.0.1"));
        ASSERT_TRUE(session->resolve_approval(current->id, true, true));
        ASSERT_TRUE(lua("assert(http.isTrusted('127.0.0.1'))"));
        ASSERT_EQ((*configuration)->get_path("safe.luaHttp.trustedSites"),
                  Json(JsonArray{"127.0.0.1"}));
        auto active = acceptRequest();
        ASSERT_TRUE(active) << active.error().what();
        (*engine)->set_promise_lifetime({});
        ASSERT_TRUE(lua("response = http.get(url, {timeout = 5}); successful = response"));
        ASSERT_FALSE(session->approval());
        auto successful = acceptRequest();
        ASSERT_TRUE(successful) << successful.error().what();
        activeScope.request_stop();
        (*active)->close();  // Late native completion cannot overwrite scope cancellation.
        ASSERT_TRUE(respond(**successful, "503 Test", "null"));
        ASSERT_TRUE(awaitResponse());
        ASSERT_TRUE(lua(R"LUA(
    assert(active:cancelled() and active:result() == nil)
    assert(successful:succeeded() and not successful:failed() and not successful:cancel())
    assert(successful:result().status == 503 and successful:result().body == "null")
  )LUA"));
        for (std::string_view body : {std::string_view{}, std::string_view{"a\0b", 3}}) {
            ASSERT_TRUE(lua("response = http.get(url, {timeout = 5})"));
            auto peer = acceptRequest();
            ASSERT_TRUE(peer) << peer.error().what();
            ASSERT_TRUE(respond(**peer, "200 OK", body));
            ASSERT_TRUE(awaitResponse());
            ASSERT_TRUE(
                body.empty()
                    ? lua("assert(response:succeeded() and response:result().body == '')")
                    : lua(R"(assert(response:succeeded() and response:result().body == "a\0b"))"));
        }
        for (std::string_view method : {"GET", "POST", "PUT", "DELETE", "PATCH"}) {
            ASSERT_TRUE(lua(Star::format(
                R"(response = http.createRequest("{}", url, {{body = "a\0b", headers = {{["X-Label"] = "one\ttwo"}}}}))",
                method)));
            auto body = method == "DELETE" || method == "GET" ? std::string_view{}
                                                              : std::string_view{"a\0b", 3};
            auto peer = acceptRequest(method, body, "\r\nX-Label: one\ttwo\r\n");
            ASSERT_TRUE(peer) << peer.error().what();
            ASSERT_TRUE(respond(**peer, "200 OK", "ack"));
            ASSERT_TRUE(awaitResponse());
            ASSERT_TRUE(lua("assert(response:succeeded() and response:result().body == 'ack')"));
        }

        // Even another URL on the same trusted loopback server must not be fetched implicitly.
        ASSERT_TRUE(lua("response = http.get(url, {timeout = 3})"));
        auto redirect = acceptRequest();
        ASSERT_TRUE(redirect) << redirect.error().what();
        ASSERT_TRUE(respond(**redirect, "302 Found", "moved", "Location: /next\r\n"));
        ASSERT_TRUE(awaitResponse());
        ASSERT_TRUE(
            lua("assert(response:result().status == 302 and response:result().body == 'moved')"));
        auto followed = (*listener)->accept((*root)->logger());
        ASSERT_TRUE(followed) << followed.error().what();
        ASSERT_FALSE(*followed);

        // Keep the peer silent. A regression waiting for the infinite request timeout
        // must fail rather than hang the test: the watchdog closes the peer as a last resort.
        ASSERT_TRUE(lua("hanging = http.get(url, {timeout = 0})"));
        auto hanging = acceptRequest();
        ASSERT_TRUE(hanging) << hanging.error().what();
        std::promise<void> stopped;
        bool fallbackUsed = false;
        std::jthread watchdog([&, done = stopped.get_future()] {
            if (done.wait_for(std::chrono::seconds(8)) == std::future_status::timeout) {
                fallbackUsed = true;
                (*hanging)->close();
            }
        });
        auto stopResult = session->stop();
        stopped.set_value();
        watchdog.join();
        ASSERT_FALSE(fallbackUsed) << "Session stop needed peer-side EOF";
        ASSERT_TRUE(stopResult) << stopResult.error().what();
        ASSERT_TRUE(session->poll());
        ASSERT_TRUE(
            lua("assert(hanging:cancelled() and active:cancelled() and successful:succeeded())"));
    });

[[nodiscard]] std::expected<void, StarException>
write_isolation_modules(String const& overlay,
                        std::initializer_list<std::pair<String, String>> modules) {
    for (auto const& [name, source] : modules) {
        auto written = File::write_file(source, File::relative_to(overlay, name));
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    return {};
}

std::expected<std::unique_ptr<Root>, StarException>
make_tenant_test_root(GameTest& fixture, String const& directory,
                      std::initializer_list<std::pair<String, String>> definitions) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "tenant-catalog");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto written = write_isolation_modules(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_isolation_modules(overlay, definitions); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration TENANT_LUA_CONFIGS(
    "TenantDatabaseTest", "LuaReturnsOriginalConfigsInTenantNameOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        String const original(R"JSON({
          "name": "z-furnished",
          "priority": 2,
          "colonyTagCriteria": {"furniture": 2, "optional": 0},
          "tenants": [
            {"spawn": "npc", "type": "villager", "species": "human", "level": 1.5,
             "overrides": {"customName": "Luna"}, "customSpawnField": true},
            {"spawn": "npc", "type": "villager", "species": ["avian", "floran"]},
            {"spawn": "monster", "type": "poptop", "level": 2, "overrides": null}
          ],
          "rent": null,
          "custom": {"flags": [true, null, false], "labels": [], "options": {}}
        })JSON");
        auto root = make_tenant_test_root(fixture, *directory,
                                          {
                                              {"a-furnished.tenant", original},
                                              {"z-zero.tenant", R"JSON({
                  "name": "a-zero", "priority": 1, "colonyTagCriteria": {"optional": 0},
                  "tenants": [], "rent": {"periodRange": [10, 20], "pool": "fixture"}
                })JSON"},
                                              {"duplicate-a.tenant", R"JSON({
                  "name": "m-duplicate", "priority": 3, "colonyTagCriteria": {"furniture": 2},
                  "tenants": [], "provider": "a"
                })JSON"},
                                              {"duplicate-b.tenant", R"JSON({
                  "name": "m-duplicate", "priority": 3, "colonyTagCriteria": {"furniture": 2},
                  "tenants": [], "provider": "b"
                })JSON"},
                                          });
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto files = (*assets)->scan_extension("tenant");
        ASSERT_TRUE(files) << files.error().what();
        ASSERT_EQ(files->get().size(), 4u);
        // Duplicate precedence follows the extension index, not alphabetical filenames.
        auto firstDuplicate = std::ranges::find_if(files->get(), [](auto const& file) {
            return file.string() == "/duplicate-a.tenant" || file.string() == "/duplicate-b.tenant";
        });
        ASSERT_TRUE(firstDuplicate != files->get().end());
        String const provider =
            firstDuplicate->string() == "/duplicate-a.tenant" ? String("a") : String("b");
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto configs = context->eval<Json>(R"LUA(
    local function expectNames(tags, ...)
      local names = {...}
      local matches = root.getMatchingTenants(tags)
      assert(#matches == #names, "unexpected tenant count")
      for index, name in ipairs(names) do
        assert(matches[index].name == name, "unexpected tenant at index " .. index)
      end
      return matches
    end
    expectNames({}, "a-zero")
    expectNames({optional = 0, furniture = 0}, "a-zero")
    expectNames({furniture = 1}, "a-zero")
    expectNames({furniture = 2}, "a-zero", "m-duplicate", "z-furnished")
    local matches = expectNames({furniture = 5, optional = 0, unrelated = 99},
      "a-zero", "m-duplicate", "z-furnished")
    assert(matches[1].rent.pool == "fixture" and matches[1].rent.periodRange[2] == 20)
    local ok, message = pcall(root.tenantConfig, "not-a-tenant")
    assert(not ok and message:find("No such tenant named 'not-a-tenant'", 1, true), message)
    return {
      direct = root.tenantConfig("z-furnished"), matched = matches[3],
      directProvider = root.tenantConfig("m-duplicate").provider,
      matchedProvider = matches[2].provider
    }
  )LUA");
        ASSERT_TRUE(configs) << configs.error().what();
        auto expected = Json::parse(original);
        ASSERT_TRUE(expected) << expected.error().what();
        EXPECT_EQ(configs->get("direct"), *expected);
        EXPECT_EQ(configs->get("matched"), *expected);
        EXPECT_EQ(configs->get<String>("directProvider"), provider);
        EXPECT_EQ(configs->get<String>("matchedProvider"), provider);
    });

const GameTestRegistration TENANT_LUA_LAZY_ERRORS(
    "TenantDatabaseTest", "LuaValidatesNonmatchingConfigsOnDemand", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_tenant_test_root(fixture, *directory,
                                          {
                                              {"valid.tenant", R"JSON({
                  "name": "a-valid", "priority": 1, "colonyTagCriteria": {}, "tenants": []
                })JSON"},
                                              {"a-invalid.tenant", R"JSON({
                  "name": "z-bad-priority", "colonyTagCriteria": [], "tenants": null
                })JSON"},
                                              {"z-invalid.tenant", R"JSON({
                  "name": "m-bad-spawn", "priority": 1, "colonyTagCriteria": {"missing": 1},
                  "tenants": [{"spawn": "unknown"}], "rent": {}
                })JSON"},
                                          });
        ASSERT_TRUE(root) << root.error().what();
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto checked = context->eval<bool>(R"LUA(
    local function expectError(callback, argument, path, missingField)
      local ok, message = pcall(callback, argument)
      assert(not ok, "expected a tenant error for " .. path)
      assert(message:find(path, 1, true), message)
      assert(message:find('Json::get("' .. missingField .. '")', 1, true), message)
    end
    assert(root.tenantConfig("a-valid").name == "a-valid")
    expectError(root.tenantConfig, "z-bad-priority", "/a-invalid.tenant", "priority")
    expectError(root.getMatchingTenants, {}, "/z-invalid.tenant", "type")
    expectError(root.tenantConfig, "m-bad-spawn", "/z-invalid.tenant", "type")
    assert(root.tenantConfig("a-valid").name == "a-valid")
    return true
  )LUA");
        ASSERT_TRUE(checked) << checked.error().what();
        EXPECT_TRUE(*checked);
    });

struct DungeonPartCapture final : DungeonGeneratorWorldFacade {
    std::expected<void, StarException> mark_region(RectI const&) override {
        return {};
    }
    std::expected<void, StarException> mark_terrain(PolyF const&) override {
        return {};
    }
    std::expected<void, StarException> mark_space(PolyF const&) override {
        return {};
    }
    std::expected<void, StarException> set_foreground_material(Vec2I const& pos,
                                                               MaterialId material, MaterialHue,
                                                               MaterialColorVariant) override {
        foreground[pos] = material;
        return {};
    }
    std::expected<void, StarException>
    set_background_material(Vec2I const&, MaterialId, MaterialHue, MaterialColorVariant) override {
        return {};
    }
    std::expected<void, StarException> set_foreground_mod(Vec2I const& pos, ModId mod,
                                                          MaterialHue) override {
        foregroundMods[pos] = mod;
        return {};
    }
    std::expected<void, StarException> set_background_mod(Vec2I const&, ModId,
                                                          MaterialHue) override {
        return {};
    }
    std::expected<void, StarException> place_object(Vec2I const&, String const&, Star::Direction,
                                                    Json const&) override {
        return {};
    }
    std::expected<void, StarException> place_vehicle(Vec2F const&, String const&,
                                                     Json const&) override {
        return {};
    }
    std::expected<void, StarException> place_surface_biome_items(Vec2I const& pos) override {
        biomeItems.push_back(pos);
        return {};
    }
    std::expected<void, StarException> place_biome_tree(Vec2I const&) override {
        return {};
    }
    std::expected<void, StarException> add_drop(Vec2F const&, ItemDescriptor const&) override {
        return {};
    }
    std::expected<void, StarException> spawn_npc(Vec2F const&, Json const&) override {
        return {};
    }
    std::expected<void, StarException> spawn_stagehand(Vec2F const&, Json const&) override {
        return {};
    }
    std::expected<void, StarException> set_liquid(Vec2I const&, LiquidStore const&) override {
        return {};
    }
    std::expected<void, StarException> connect_wire_group(List<Vec2I> const&) override {
        return {};
    }
    std::expected<void, StarException> set_tile_protection(DungeonId, bool) override {
        return {};
    }
    std::expected<bool, StarException> check_solid(Vec2I const&, TileLayer) override {
        return true;
    }
    std::expected<bool, StarException> check_open(Vec2I const& pos, TileLayer) override {
        openChecks.push_back(pos);
        return true;
    }
    std::expected<bool, StarException> check_ocean_liquid(Vec2I const&) override {
        return false;
    }
    std::expected<DungeonId, StarException> get_dungeon_id_at(Vec2I const& pos) override {
        dungeonChecks.push_back(pos);
        return blocked == pos ? DungeonId(91) : NO_DUNGEON_ID;
    }
    std::expected<void, StarException> set_dungeon_id_at(Vec2I const& pos, DungeonId id) override {
        ids[pos] = id;
        return {};
    }
    std::expected<void, StarException> clear_tile_entities(RectI const&, Set<Vec2I> const&,
                                                           bool) override {
        return {};
    }
    WorldGeometry get_world_geometry() const override {
        return {};
    }
    std::expected<void, StarException> set_player_start(Vec2F const& pos) override {
        starts.push_back(pos);
        return {};
    }

    std::optional<Vec2I> blocked;
    List<Vec2I> dungeonChecks;
    List<Vec2I> openChecks;
    List<Vec2F> starts;
    List<Vec2I> biomeItems;
    Map<Vec2I, MaterialId> foreground;
    Map<Vec2I, ModId> foregroundMods;
    Map<Vec2I, DungeonId> ids;
};

template <typename T>
bool check_dungeon_part_result(GameTest& fixture, std::expected<T, StarException> const& result,
                               std::string_view action,
                               std::source_location location = std::source_location::current()) {
    if (result)
        return true;
    return fixture.check(false, Star::format("{}: {}", action, result.error().what()), location);
}

template <typename T>
bool check_dungeon_part_error(GameTest& fixture, std::expected<T, StarException> const& result,
                              std::string_view message,
                              std::source_location location = std::source_location::current()) {
    return fixture.check(!result && std::string_view(result.error().what()).contains(message),
                         result ? message : result.error().what(), location);
}

struct DungeonImageAsset {
    String path;
    unsigned width;
    std::initializer_list<Vec4B> pixels;
};

[[nodiscard]] std::expected<std::unique_ptr<Root>, StarException>
create_dungeon_image_root(GameTest& fixture, String const& directory, String const& owner,
                          std::initializer_list<DungeonImageAsset> images) {
    auto settings = isolation_settings(fixture.root_settings(), directory, owner);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto const overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    settings->mixRandomEntropy = false;
    if (auto written = write_isolation_modules(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    for (auto const& asset : images) {
        Image image(asset.width, static_cast<unsigned>(asset.pixels.size() / asset.width),
                    PixelFormat::RGBA32);
        unsigned i = 0;
        for (auto const& pixel : asset.pixels) {
            if (auto set = image.set(i % asset.width, i / asset.width, pixel); !set)
                return std::unexpected(std::move(set.error()));
            ++i;
        }
        Buffer png;
        if (auto encoded = image.write_png(fixture.root().logger(), png); !encoded)
            return std::unexpected(std::move(encoded.error()));
        if (auto written =
                File::write_file(png.take_data(), File::relative_to(overlay, asset.path));
            !written)
            return std::unexpected(std::move(written.error()));
    }
    return Root::create(std::move(*settings));
}

const GameTestRegistration DUNGEON_TMX_PAINT_PLAN(
    "DungeonPartTest", "TmxPaintOrderDeferredConstraintsAndOffMapOffsets", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create TMX test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove TMX test directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "tmx-paint-plan");
        if (!check_dungeon_part_result(fixture, settings, "configure isolated TMX root"))
            return;
        auto const overlay = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {overlay};
        auto written = write_isolation_modules(
            overlay,
            {{"preload.config", "[]"},
             {"part-plan.dungeon", R"JSON({
      "metadata":{"name":"part-plan","species":"human","anchor":["ordered"]},
      "parts":[
        {"name":"ordered","rules":[],"def":["tmx",["first.json","second.json"]]},
        {"name":"invalid","rules":[],"def":["tmx","invalid.json"]},
        {"name":"offsets","rules":[],"def":["tmx","offsets.json"]},
        {"name":"always","rules":[],"overrideAllowAlways":true,"def":["tmx","offsets.json"]}
      ]
    })JSON"},
             {"tileset.json", R"JSON({"tilecount":4,"tileproperties":{
      "0":{"surface":"2","playerstart":"true","dungeonid":"11"},
      "1":{"worldGenMustContainAir":"true"},
      "2":{"playerstart":"true","dungeonid":"22","allowOverdrawing":"true"},
      "3":{"clear":"true","playerstart":"true","dungeonid":"33"}
    }})JSON"},
             {"first.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
        {"type":"objectgroup","name":"objects","objects":[
          {"id":1,"x":8,"y":8,"width":8,"height":8,"properties":{"playerstart":"true"}}]},
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":2,"height":1,"data":[1,2]},
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":1,"height":1,"data":[3]}
      ]})JSON"},
             {"second.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
        {"type":"tilelayer","name":"front","x":-1,"y":1,"width":1,"height":1,"data":[4]}
      ]})JSON"},
             {"invalid.json",
              R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,"tilesets":[],"layers":[
      {"type":"objectgroup","name":"objects","objects":[
        {"id":1,"x":8,"y":24,"width":8,"height":8,"properties":{"worldGenMustContainSolid":"true"}},
        {"id":2,"x":16,"y":24,"width":8,"height":8,"properties":{"worldGenMustContainSolid":"true"}},
        {"id":3,"x":24,"y":32,"width":8,"height":8,"properties":{"worldGenMustContainAir":"true"}},
        {"id":4,"x":32,"y":32,"width":8,"height":8,"properties":{"worldGenMustContainAir":"true"}},
        {"id":5,"x":40,"y":8,"width":8,"height":8,"properties":{"worldGenMustNotContainLiquid":"true"}}
      ]}]})JSON"},
             {"offsets.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
      {"type":"tilelayer","name":"front","x":-2,"y":3,"width":1,"height":1,"data":[0]},
      {"type":"objectgroup","name":"objects","objects":[
        {"id":1,"x":-8,"y":56,"width":8,"height":8,"properties":{"dungeonid":"11"}},
        {"id":2,"x":12000000000,"y":24,"width":8,"height":8,"properties":{"dungeonid":"11"}},
        {"id":3,"x":12000000000,"y":24,"width":8,"height":8,"properties":{"dungeonid":"11"}}
      ]}]})JSON"},
             {"bad-local.json", R"JSON({"width":4,"height":6,"tilewidth":8,"tileheight":8,
      "tilesets":[{"source":"/tileset.json","firstgid":1}],"layers":[
      {"type":"tilelayer","name":"front","x":0,"y":-2147483648,"width":1,"height":1,"data":[0]}
    ]})JSON"}});
        if (!check_dungeon_part_result(fixture, written, "write TMX fixture assets"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!check_dungeon_part_result(fixture, root, "create isolated TMX root"))
            return;
        auto definitions = (*root)->content().get<DungeonDefinitions>();
        if (!check_dungeon_part_result(fixture, definitions, "open dungeon definitions"))
            return;
        auto definition = (*definitions)->get("part-plan");
        if (!check_dungeon_part_result(fixture, definition,
                                       "load all test parts, including the invalid unselected "
                                       "part"))
            return;
        auto const& parts = (*definition)->parts();
        auto orderedEntry = parts.get("ordered");
        auto invalidEntry = parts.get("invalid");
        auto offsetsEntry = parts.get("offsets");
        auto alwaysEntry = parts.get("always");
        if (!fixture.check(orderedEntry && invalidEntry && offsetsEntry && alwaysEntry,
                           "find all four named TMX test parts"))
            return;
        auto const& ordered = *orderedEntry->get();
        auto const& invalid = *invalidEntry->get();
        auto const& offsets = *offsetsEntry->get();
        auto const& always = *alwaysEntry->get();

        DungeonPartCapture capture;
        dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
        Vec2I const origin{10, 20}, overlap{9, 24};
        fixture.check(ordered.placement_level_constraint() == 4,
                      "ordered part uses its brushless air rule for the placement level");
        fixture.check(ordered.can_place(origin, writer) == true,
                      "allow the ordered TMX part at a valid origin");
        fixture.check(capture.dungeonChecks ==
                          List<Vec2I>{overlap, {10, 24}, overlap, {11, 24}, overlap},
                      "check every tile in reader order, including brushless tiles and duplicates");
        fixture.check(capture.openChecks == List<Vec2I>{{10, 24}},
                      "check the brushless tile's open rule");
        auto painted = ordered.place(origin, Set<Vec2I>{overlap}, writer);
        if (!check_dungeon_part_result(fixture, painted, "paint the ordered part"))
            return;
        fixture.check(capture.starts == List<Vec2F>{{9, 24}, {11, 24}, {9, 24}},
                      "keep layer, object-group and map order with duplicates, skipping the "
                      "preserved overdraw event");
        writer.finish_part();
        if (!check_dungeon_part_result(fixture, writer.flush(), "flush the ordered part"))
            return;
        // Clear is from the last map, but precedes the first map's Wall/Mods.
        fixture.check(capture.foreground[overlap] == BIOME2_MATERIAL_ID,
                      "run the first map's Wall after the last map's Clear");
        fixture.check(capture.foregroundMods[overlap] == BIOME_MOD_ID,
                      "run Mods after the biome wall is staged");
        fixture.check(capture.ids[overlap] == 33, "the last map's DungeonId paint wins");

        fixture.check(invalid.anchor_point() == Vec2I(2, 3),
                      "not-liquid raises the level constraint but not the anchor");
        auto constraint = invalid.placement_level_constraint();
        if (!fixture.check(!constraint,
                           "report the invalid ground/air constraint only when requested"))
            return;
        auto coordinates =
            Star::format("Ground {} can't be above air {}", Vec2I(1, 4), Vec2I(3, 1));
        fixture.check(std::string_view(constraint.error().what()).contains(coordinates),
                      constraint.error().what());
        fixture.check(offsets.anchor_point() == Vec2I(999999999, 6),
                      "the occupied x sum exceeds INT_MAX but its average still fits");
        fixture.check(offsets.placement_level_constraint() == 6,
                      "the unconstrained placement starts at map height");
        constexpr auto MIN = std::numeric_limits<int>::min(), MAX = std::numeric_limits<int>::max();
        Vec2I const negativeEdge{MIN + 1, 20};
        fixture.check(bool(offsets.placement_bounds(negativeEdge)),
                      "only the brushless offset underflows");
        capture.dungeonChecks.clear();
        fixture.check(!offsets.can_place(negativeEdge, writer),
                      "reject the first brushless world coordinate before narrowing");
        fixture.check(capture.dungeonChecks.empty(),
                      "do not query the facade at the underflowing position");

        Vec2I const positiveEdge{MAX - 10, 20};
        Vec2I const firstOccupied{MAX - 11, 18};
        Set<Vec2I> const empty;
        fixture.check(!offsets.placement_bounds(positiveEdge),
                      "reject an overflowing paint offset even when nominal bounds fit");
        fixture.check(!offsets.place(positiveEdge, empty, writer),
                      "reject paint before translating the overflowing positive offset");
        fixture.check(!offsets.collides_with_places(positiveEdge, empty),
                      "report the overflowing collision position if reached");
        fixture.check(offsets.collides_with_places(positiveEdge, Set<Vec2I>{firstOccupied}) == true,
                      "preserve the first collision before reaching the overflowing offset");
        capture.blocked = Vec2I(MAX - 12, 22);
        fixture.check(offsets.can_place(positiveEdge, writer) == false,
                      "an existing dungeon rejects the part before the overflow");
        fixture.check(capture.dungeonChecks == List<Vec2I>{*capture.blocked},
                      "stop after the blocked tile");
        capture.blocked.reset();
        fixture.check(!offsets.can_place(positiveEdge, writer),
                      "report world coordinate overflow when no earlier tile blocks placement");
        capture.dungeonChecks.clear();
        fixture.check(always.can_place(positiveEdge, writer) == true,
                      "override allows anchor placement without world checks");
        fixture.check(capture.dungeonChecks.empty(), "override never queries the facade");
        fixture.check(always.collides_with_places(positiveEdge, empty) == true,
                      "the same override reports connector collisions");
        fixture.check(!always.place(positiveEdge, empty, writer),
                      "override does not bypass coordinate safety when painting");

        auto malformed =
            Json::parse(R"JSON({"metadata":{"name":"bad-local","species":"human","anchor":["bad"]},
      "parts":[{"name":"bad","rules":[],"def":["tmx","bad-local.json"]}]})JSON");
        if (!check_dungeon_part_result(fixture, malformed,
                                       "parse definition with an overflowing local TMX coordinate"))
            return;
        auto data = malformed->as<JsonObject>();
        if (!check_dungeon_part_result(fixture, data, "decode malformed definition object"))
            return;
        fixture.check(!DungeonDefinition::create(**root, *data, "/"),
                      "reject a layer origin whose flipped local y overflows");
    });

const GameTestRegistration DUNGEON_IMAGE_PALETTE(
    "DungeonPartTest", "ImagePaletteValidatesAndParsesEveryDefinitionInOrder",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image palette directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image palette directory");
        });
        auto root = create_dungeon_image_root(fixture, *directory, "image-palette", {});
        if (!check_dungeon_part_result(fixture, root, "create isolated image palette root"))
            return;
        auto config = Json::parse(R"JSON([
    {"value":[17,34,51,0],"brush":[["random",[]]],"connector":true,"connector-value":"transparent alias"},
    {"value":[0,0,0,128],"brush":[["random",[]]],"connector":true,"connector-value":"half-alpha alias"},
    {"value":[255.0,255,255,255],"brush":[["random",[["playerstart"],["biomeitems"]]]],"connector":true},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black first","connectForwardOnly":true,"direction":"left"},
    {"value":[255,255,255,255],"brush":[["random",[["playerstart"],["biomeitems"]]]],"connector":true,"connector-value":"white duplicate","direction":"right"},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black duplicate","direction":"up"},
    {"value":[5,7,9,255],"connector":true,"connector-value":[12,0,255,128],"direction":"down"},
    {"value":[1,2,3,255],"connector":false}
  ])JSON");
        if (!check_dungeon_part_result(fixture, config, "parse palette definitions"))
            return;
        auto entries = config->as<JsonArray>();
        if (!check_dungeon_part_result(fixture, entries, "decode palette definition array"))
            return;
        using dungeon::Direction;
        using dungeon::Phase;
        constexpr std::uint64_t SEED = 781;
        for (bool reversed : {false, true}) {
            if (reversed)
                std::ranges::reverse(*entries);
            (*root)->random().seed(SEED);
            auto palette = dungeon::ImageTileset::create(**root, Json(*entries));
            if (!check_dungeon_part_result(fixture, palette,
                                           "create palette with nonopaque aliases and duplicate "
                                           "opaque keys"))
                return;
            RandomSource expected(SEED);
            std::array<std::int64_t, 4> draws;
            for (auto& draw : draws)
                draw = expected.next_i64();
            fixture.check((*root)->random().next_i64() == expected.next_i64(),
                          "suppressed nonopaque and duplicate definitions still consume their "
                          "RandomBrush seeds");
            auto lookup = [&](Vec4B color) { return (*palette)->find_tile(color); };
            auto checkConnector = [&](Vec4B color, std::string_view value, bool forwardOnly,
                                      Direction direction) {
                auto tile = lookup(color);
                fixture.check(tile && tile->get().connector &&
                                  tile->get().connector->value.utf8() == value &&
                                  tile->get().connector->forwardOnly == forwardOnly &&
                                  tile->get().connector->direction == direction,
                              Star::format("resolve connector {} for palette color {}", value,
                                           color));
            };
            checkConnector({255, 255, 255, 255}, reversed ? "white duplicate" : "255,255,255,255",
                           false, reversed ? Direction::Right : Direction::Unknown);
            checkConnector({0, 0, 0, 255}, reversed ? "black duplicate" : "black first", !reversed,
                           reversed ? Direction::Up : Direction::Left);
            checkConnector({5, 7, 9, 255}, "12,0,255,128", false, Direction::Down);
            auto disabled = lookup({1, 2, 3, 255});
            fixture.check(disabled && !disabled->get().connector,
                          "connector false keeps the tile but does not attach a connector");
            for (Vec4B color : {Vec4B(17, 34, 51, 0), Vec4B(255, 255, 255, 0), Vec4B(0, 0, 0, 128),
                                Vec4B(17, 34, 51, 255)})
                fixture.check(!lookup(color),
                              Star::format("reject nonopaque or unregistered palette color {}",
                                           color));

            auto white = lookup({255, 255, 255, 255});
            if (!fixture.check(bool(white), "find the winning white tile"))
                return;
            DungeonPartCapture capture;
            dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
            List<Vec2F> starts;
            List<Vec2I> biomeItems;
            for (int x = 0; x < 8; ++x) {
                Vec2I const pos{x, 9};
                auto const choice = static_cast<std::size_t>(
                                        static_random_i32(draws[reversed ? 0 : 2], x, pos.y())) %
                                    2;
                if (choice == 0)
                    starts.push_back(Vec2F(pos));
                else
                    biomeItems.push_back(pos);
                for (auto phase : {Phase::BiomeItemsPhase, Phase::NpcPhase})
                    if (!check_dungeon_part_result(fixture, white->get().place(pos, phase, writer),
                                                   "paint the winning white tile"))
                        return;
            }
            if (!check_dungeon_part_result(fixture, writer.flush(), "flush palette paint"))
                return;
            fixture.check(capture.starts == starts && capture.biomeItems == biomeItems,
                          "the winning tile uses its own seed from the original definition order");
        }

        for (Json const& channel : {Json(-1), Json(256), Json(std::int64_t{4294967296}), Json(0.5),
                                    Json(-0.5), Json(1e100), Json()}) {
            fixture.check(!dungeon::ImageTileset::create(**root,
                                                         JsonArray{JsonObject{
                                                             {"value",
                                                              JsonArray{0, 0, 0, channel}}}}),
                          "validate palette alpha before narrowing or suppressing the definition");
            fixture.check(!dungeon::ImageTileset::create(**root,
                                                         JsonArray{
                                                             JsonObject{{"value",
                                                                         JsonArray{0, 0, 0, 255}},
                                                                        {"connector", true},
                                                                        {"connector-value",
                                                                         JsonArray{0, channel, 0,
                                                                                   128}}}}),
                          "validate connector array channels before narrowing");
        }
        for (String const& field :
             {String("brush"), String("rules"), String("connector"), String("connectForwardOnly"),
              String("connector-value"), String("direction")}) {
            JsonObject bad{{"value", JsonArray{1, 2, 3, 255}}, {field, Json()}};
            if (field != "connector")
                bad["connector"] = true;
            fixture.check(!dungeon::ImageTileset::create(**root, JsonArray{std::move(bad)}),
                          Star::format("palette field {} must not treat explicit null as omission",
                                       field));
        }

        Json const random = JsonArray{JsonArray{"random", JsonArray{}}};
        Json const whiteSeed =
            JsonObject{{"value", JsonArray{255, 255, 255, 255}}, {"brush", random}};
        auto rejectInOrder = [&](JsonObject bad, unsigned consumed, std::string_view error) {
            (*root)->random().seed(SEED);
            auto result = dungeon::ImageTileset::create(**root, JsonArray{whiteSeed, std::move(bad),
                                                                          whiteSeed});
            if (error.empty())
                fixture.check(!result,
                              "an invalid palette value fails before consuming its brush seed");
            else
                check_dungeon_part_error(fixture, result, error);
            RandomSource expected(SEED);
            for (unsigned i = 0; i < consumed; ++i)
                expected.next_i64();
            fixture.check((*root)->random().next_i64() == expected.next_i64(),
                          "stop the RNG stream exactly at the first failing field");
        };
        rejectInOrder({{"value", JsonArray{256, 255, 255, 255}}, {"brush", random}}, 1, {});
        rejectInOrder({{"value", JsonArray{255, 255, 255, 255}},
                       {"rules", Json()},
                       {"brush",
                        JsonArray{JsonArray{"random", JsonArray{}}, JsonArray{"bad-image-brush"}}}},
                      2, "Unknown dungeon brush: bad-image-brush");
        rejectInOrder({{"value", JsonArray{0, 0, 0, 128}},
                       {"brush", random},
                       {"rules", Json()},
                       {"connector", Json()}},
                      2, "Improper conversion to JsonArray from null");
    });

const GameTestRegistration DUNGEON_IMAGE_LAYERS(
    "DungeonPartTest", "ImageLayersKeepReaderOrderAndReportFirstPixelError", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image reader directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image reader directory");
        });
        Vec4B const white(255, 255, 255, 255), black(0, 0, 0, 255), cyan(0, 255, 255, 255);
        Vec4B const unknown(68, 85, 102, 255), transparent(17, 34, 51, 0), halfAlpha(0, 0, 0, 128);
        auto root =
            create_dungeon_image_root(fixture, *directory, "image-layers",
                                      {{"small.png", 2, {white, white}},
                                       {"wide.png", 3, {black, cyan, cyan}},
                                       {"mixed.png", 2, {white, unknown}},
                                       {"bad.png",
                                        3,
                                        {unknown, white, white, white, transparent, halfAlpha}}});
        if (!check_dungeon_part_result(fixture, root, "create isolated image reader root"))
            return;
        auto config = Json::parse(R"JSON([
    {"value":[255,255,255,255],"connector":true,"connector-value":"white"},
    {"value":[0,0,0,255],"connector":true,"connector-value":"black"},
    {"value":[0,255,255,255],"connector":true,"connector-value":"cyan"},
    {"value":[17,34,51,0]}, {"value":[0,0,0,128]}
  ])JSON");
        if (!check_dungeon_part_result(fixture, config, "parse reader palette"))
            return;
        auto palette = dungeon::ImageTileset::create(**root, *config);
        if (!check_dungeon_part_result(fixture, palette, "create reader palette"))
            return;
        std::weak_ptr<dungeon::ImageTileset const> paletteLifetime = *palette;
        auto borrowed = (*palette)->find_tile(white);
        if (!fixture.check(bool(borrowed), "borrow a tile before releasing the palette owner"))
            return;
        {
            dungeon::ImagePartReader smallFirst(**root, *palette), wideFirst(**root, *palette);
            dungeon::ImagePartReader badLater(**root, *palette), badFirst(**root, *palette);
            fixture.check(smallFirst.size() == Vec2U(0, 0), "an empty reader has no nominal size");
            check_dungeon_part_result(fixture, smallFirst.for_each_tile({}),
                                      "an empty reader needs no callback for a full traversal");
            check_dungeon_part_result(fixture, smallFirst.for_each_tile_at({0, 0}, {}),
                                      "an empty reader needs no callback for a point query");
            auto load = [&](dungeon::ImagePartReader& reader, std::initializer_list<String> paths) {
                for (auto const& path : paths)
                    if (!check_dungeon_part_result(fixture, reader.read_asset(path),
                                                   Star::format("load image layer {}", path)))
                        return false;
                return true;
            };
            if (!load(smallFirst, {"/small.png", "/wide.png"}) ||
                !load(wideFirst, {"/wide.png", "/small.png"}) ||
                !load(badLater, {"/mixed.png", "/bad.png"}) ||
                !load(badFirst, {"/bad.png", "/small.png"}))
                return;
            palette->reset();
            if (!fixture.check(!paletteLifetime.expired(), "readers keep the palette alive"))
                return;

            using Events = List<std::pair<Vec2I, String>>;
            Events events;
            dungeon::TileCallback record =
                [&](Vec2I pos, dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                if (!tile.connector)
                    return std::unexpected(
                        StarException("Expected connector on the resolved image tile"));
                events.emplace_back(pos, tile.connector->value);
                return false;
            };
            for (bool reversed : {false, true}) {
                auto const& reader = reversed ? wideFirst : smallFirst;
                fixture.check(reader.size() == Vec2U(reversed ? 3 : 2, 1),
                              "the first layer sets nominal size without clipping other layers");
                Events const narrow{{{0, 0}, "white"}, {{1, 0}, "white"}};
                Events const wide{{{0, 0}, "black"}, {{1, 0}, "cyan"}, {{2, 0}, "cyan"}};
                Events expected = reversed ? wide : narrow;
                auto const& secondLayer = reversed ? narrow : wide;
                for (auto const& event : secondLayer)
                    expected.push_back(event);
                events.clear();
                if (!check_dungeon_part_result(fixture, reader.for_each_tile(record),
                                               "visit all image events"))
                    return;
                fixture.check(events == expected, "visit layers and pixels in source order, "
                                                  "including adjacent same-color pixels");
                auto const full = events;
                for (Vec2I pos : {Vec2I(0, 0), Vec2I(1, 0), Vec2I(2, 0), Vec2I(-1, 0), Vec2I(0, -1),
                                  Vec2I(3, 0), Vec2I(0, 1)}) {
                    Events filtered;
                    for (auto const& event : full)
                        if (event.first == pos)
                            filtered.push_back(event);
                    events.clear();
                    if (!check_dungeon_part_result(fixture, reader.for_each_tile_at(pos, record),
                                                   Star::format("visit image point {}", pos)))
                        return;
                    fixture.check(events == filtered,
                                  Star::format("point {} matches the filtered full order", pos));
                    auto withoutCallback = reader.for_each_tile_at(pos, {});
                    if (filtered.empty())
                        check_dungeon_part_result(fixture, withoutCallback,
                                                  "an uncovered point needs no callback");
                    else
                        check_dungeon_part_error(fixture, withoutCallback,
                                                 "Empty dungeon tile callback");
                }
                check_dungeon_part_error(fixture, reader.for_each_tile({}),
                                         "Empty dungeon tile callback");
            }

            auto checkUnknown = [&](std::expected<void, StarException> const& result,
                                    std::string_view path, Vec2I pos, std::string_view rgba) {
                if (!fixture.check(!result, "unknown image color fails traversal"))
                    return;
                std::string_view message = result.error().what();
                fixture.check(message.contains(path) && message.contains(Star::format("{}", pos)) &&
                                  message.contains(rgba),
                              message);
            };
            events.clear();
            checkUnknown(badLater.for_each_tile(record), "/mixed.png", {1, 0}, "#445566ff");
            fixture.check(events == Events{{{0, 0}, "white"}},
                          "full traversal visits only events before the first bad pixel");
            events.clear();
            checkUnknown(badLater.for_each_tile_at({0, 0}, record), "/bad.png", {0, 0},
                         "#445566ff");
            fixture.check(events == Events{{{0, 0}, "white"}},
                          "point traversal visits the good layer before the bad layer");
            checkUnknown(badFirst.for_each_tile({}), "/bad.png", {0, 0}, "#445566ff");
            checkUnknown(badFirst.for_each_tile_at({1, 1}, {}), "/bad.png", {1, 1}, "#11223300");
            checkUnknown(badFirst.for_each_tile_at({2, 1}, {}), "/bad.png", {2, 1}, "#00000080");

            StarException const callbackError("image reader callback sentinel");
            for (bool point : {false, true}) {
                for (bool fail : {false, true}) {
                    unsigned calls = 0;
                    dungeon::TileCallback stop =
                        [&](Vec2I pos,
                            dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                        ++calls;
                        fixture.check(pos == Vec2I(0, 0) && tile.connector &&
                                          tile.connector->value == "white",
                                      "the first callback receives the good pixel");
                        if (fail)
                            return std::unexpected(callbackError);
                        return true;
                    };
                    auto result = point ? badLater.for_each_tile_at({0, 0}, stop)
                                        : badLater.for_each_tile(stop);
                    if (fail)
                        fixture.check(!result && std::string_view(result.error().what()) ==
                                                     callbackError.what(),
                                      "propagate the callback error unchanged before probing later "
                                      "pixels");
                    else
                        check_dungeon_part_result(fixture, result,
                                                  "callback true stops all layers before the bad "
                                                  "pixels");
                    fixture.check(calls == 1, "never call the callback again after true or error");
                }
            }
            fixture.check(borrowed->get().connector && borrowed->get().connector->value == "white",
                          "the borrowed tile stays valid through all traversals after the original "
                          "owner is gone");
        }
        fixture.check(paletteLifetime.expired(), "destroying the readers releases the palette");
    });

const GameTestRegistration DUNGEON_IMAGE_PAINT_PLAN(
    "DungeonPartTest", "ImagePlanReplaysSeededBrushesAndDefersEmptyRandomError",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_dungeon_part_result(fixture, directory, "create image test directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_dungeon_part_result(fixture, File::remove_all(*directory),
                                      "remove image test directory");
        });
        Vec4B const red(255, 0, 0, 255), green(0, 255, 0, 255), blue(0, 0, 255, 255);
        auto root = create_dungeon_image_root(fixture, *directory, "image-paint-plan",
                                              {{"first.png", 2, {red, green}},
                                               {"second.png", 2, {green, red}},
                                               {"empty-random.png", 2, {blue, red}}});
        if (!check_dungeon_part_result(fixture, root, "create isolated image root"))
            return;
        (*root)->random().seed(781);
        auto config = Json::parse(R"JSON({
    "metadata":{"name":"image-plan","species":"human","anchor":["ordered"]},
    "tiles":[
      {"value":[255,0,0,255],"brush":[["random",[["playerstart"],["biomeitems"]]]]},
      {"value":[0,255,0,255],"brush":[],"rules":[["worldGenMustContainAirForeground"]]},
      {"value":[0,0,255,255],"brush":[["random",[]]]}
    ],
    "parts":[
      {"name":"ordered","rules":[],"def":["image",["first.png","second.png"]]},
      {"name":"empty-random","rules":[],"def":["image","empty-random.png"]}
    ]
  })JSON");
        if (!check_dungeon_part_result(fixture, config, "parse image dungeon definition"))
            return;
        auto data = config->as<JsonObject>();
        if (!check_dungeon_part_result(fixture, data, "decode image dungeon definition object"))
            return;
        auto definition = DungeonDefinition::create(**root, *data, "/");
        if (!check_dungeon_part_result(fixture, definition,
                                       "load image parts before an empty RandomBrush can paint"))
            return;
        auto orderedEntry = (*definition)->parts().get("ordered");
        auto emptyEntry = (*definition)->parts().get("empty-random");
        if (!fixture.check(orderedEntry && emptyEntry, "find both named image test parts"))
            return;
        auto ordered = orderedEntry->get();
        auto emptyRandom = emptyEntry->get();
        definition->reset();  // Keep just the parts and their readers alive.

        DungeonPartCapture placement;
        dungeon::DungeonGeneratorWriter placementWriter(**root, placement, {}, {});
        fixture.check(ordered->can_place({10, 20}, placementWriter) == true,
                      "allow an image part with brushless tiles at a valid origin");
        fixture.check(placement.dungeonChecks ==
                          List<Vec2I>{{10, 20}, {11, 20}, {10, 20}, {11, 20}},
                      "check brushless and painted tiles in layer order, without merging duplicate "
                      "positions");
        fixture.check(placement.openChecks == List<Vec2I>{{11, 20}, {10, 20}},
                      "still apply both brushless air rules");
        placement.dungeonChecks.clear();
        placement.blocked = Vec2I(11, 20);
        fixture.check(ordered->can_place({10, 20}, placementWriter) == false,
                      "a brushless tile can reject placement");
        fixture.check(placement.dungeonChecks == List<Vec2I>{{10, 20}, {11, 20}},
                      "stop placement checks at the first blocked tile");

        using dungeon::Phase;
        constexpr std::array PHASES{Phase::ClearPhase,      Phase::WallPhase,
                                    Phase::ModsPhase,       Phase::ObjectPhase,
                                    Phase::BiomeTreesPhase, Phase::BiomeItemsPhase,
                                    Phase::WirePhase,       Phase::ItemPhase,
                                    Phase::NpcPhase,        Phase::DungeonIdPhase};
        for (Vec2I pos : {Vec2I(7, 9), Vec2I(18, 24), Vec2I(29, 35)}) {
            DungeonPartCapture planned, reference;
            dungeon::DungeonGeneratorWriter writer(**root, planned, {}, {});
            dungeon::DungeonGeneratorWriter readerWriter(**root, reference, {}, {});
            if (!check_dungeon_part_result(fixture, ordered->place(pos, {}, writer),
                                           "paint all ten phases through the plan"))
                return;
            for (auto phase : PHASES) {
                auto replayed = ordered->for_each_tile(
                    [&](Vec2I offset,
                        dungeon::Tile const& tile) -> std::expected<bool, StarException> {
                        auto result = tile.place(pos + offset, phase, readerWriter);
                        if (!result)
                            return std::unexpected(std::move(result.error()));
                        return false;
                    });
                if (!check_dungeon_part_result(fixture, replayed,
                                               "replay every reader tile in this phase"))
                    return;
            }
            if (!check_dungeon_part_result(fixture, writer.flush(),
                                           "flush the planned image paint"))
                return;
            if (!check_dungeon_part_result(fixture, readerWriter.flush(),
                                           "flush the reference image paint"))
                return;
            fixture.check(planned.starts == reference.starts,
                          "plan and reader replay choose the same ordered spawn positions");
            fixture.check(planned.biomeItems == reference.biomeItems,
                          "plan and reader replay choose the same biome item positions");
            fixture.check(planned.starts.size() + planned.biomeItems.size() == 2u,
                          "exactly two nonempty image events are painted");
        }
        DungeonPartCapture capture;
        dungeon::DungeonGeneratorWriter writer(**root, capture, {}, {});
        for (auto x : {10, std::numeric_limits<int>::max()}) {
            // The first brush still fails before translating the second tile at x=max.
            auto error = emptyRandom->place({x, 20}, {}, writer);
            if (!fixture.check(!error, "empty RandomBrush fails at paint time"))
                return;
            fixture.check(std::string_view(error.error().what())
                              .contains("Random brush has no options"),
                          error.error().what());
        }
        fixture.check(capture.starts.empty(), "the brush failure precedes player starts");
        if (!check_dungeon_part_result(fixture, writer.flush(),
                                       "flush any event staged before the brush failure"))
            return;
        fixture.check(capture.biomeItems.empty(), "the brush failure precedes biome item paint");
    });

class DeliveryTestStatisticsService final : public StatisticsService {
public:
    std::expected<bool, StarException> status() const override {
        if (failure)
            return std::unexpected(*failure);
        return ready;
    }

    bool supports_events() const override {
        return supportsEvents;
    }

    std::expected<void, StarException> refresh() override {
        return {};
    }

    std::expected<bool, StarException> set_stat(String const& name, String const& type,
                                                Json const& value) override {
        EXPECT_TRUE(ready && !failure);
        statAttempts.emplace_back(name, type, value);
        if (std::exchange(failNextStat, false))
            return std::unexpected(StarException("test stat submission failed"));
        return name != "unsupported";
    }

    Json get_stat(String const&, String const&, Json) const override {
        ADD_FAILURE() << "Platform stats must not replace local values";
        return Json(999);
    }

    bool report_event(String const& name, Json const& fields) override {
        EXPECT_TRUE(ready && !failure && supportsEvents);
        eventAttempts.emplace_back(name, fields);
        return name == "accepted";
    }

    std::expected<UnlockResult, StarException> unlock_achievement(String const& name) override {
        EXPECT_TRUE(ready && !failure);
        unlockAttempts.push_back(name);
        if (rejectUnlockPermanently == name)
            return UnlockResult::Rejected;
        if (std::exchange(rejectNextUnlock, false))
            return UnlockResult::Retry;
        if (name == failUnlock) {
            failUnlock = {};
            return std::unexpected(StarException("test achievement submission failed"));
        }
        return UnlockResult::Accepted;
    }

    StringSet achievements_unlocked() const override {
        EXPECT_TRUE(ready && !failure);
        return remoteAchievements;
    }

    std::expected<void, StarException> flush() override {
        EXPECT_TRUE(ready && !failure);
        ++flushCalls;
        if (std::exchange(failNextFlush, false))
            return std::unexpected(StarException("test flush failed"));
        return {};
    }

    bool reset() override {
        EXPECT_TRUE(ready && !failure);
        ++resetCalls;
        return acceptReset;
    }

    bool ready = false;
    bool supportsEvents = true;
    bool acceptReset = false;
    bool failNextStat = false;
    bool rejectNextUnlock = false;
    bool failNextFlush = false;
    unsigned flushCalls = 0;
    unsigned resetCalls = 0;
    String failUnlock;
    std::optional<String> rejectUnlockPermanently;
    StringSet remoteAchievements;
    std::optional<StarException> failure;
    std::vector<std::tuple<String, String, Json>> statAttempts;
    std::vector<std::pair<String, Json>> eventAttempts;
    StringList unlockAttempts;
};

std::expected<std::unique_ptr<Root>, StarException>
make_statistics_test_root(GameTest& fixture, String const& directory,
                          std::initializer_list<std::pair<String, String>> extra = {}) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "statistics-delivery");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto made = File::create_directory(File::relative_to(overlay, "versioning")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto written =
            write_isolation_modules(overlay,
                                    {
                                        {"preload.config", "[]"},
                                        {"versioning.config", R"({"Statistics":1})"},
                                        {"versioning/subVersioning.config", "{}"},
                                        {"counter.event",
                                         R"({"eventName":"counter","scripts":["/counter.lua"]})"},
                                        {"counter.lua", R"LUA(
          function event(_, fields)
            local name = fields.stat or "count"
            statistics.setStat(name, "int", statistics.stat(name, 0) + fields.amount)
            if fields.fail then error("test event failed after writing a stat") end
          end
        )LUA"},
                                    });
        !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_isolation_modules(overlay, extra); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

template <typename Result>
concept statistics_test_result =
    std::same_as<Result, std::expected<typename Result::value_type, StarException>>;

bool check_statistics_result(statistics_test_result auto const& result, std::string_view operation,
                             std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, Star::format("{}: {}", operation, result.error().what()), at);
}

const GameTestRegistration STATISTICS_ACHIEVEMENT_INDEX(
    "StatisticsDatabaseTest", "AtomicIndexFirstDefinitionAndOptionalTriggers",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics index directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics index directory");
        });
        auto root = make_statistics_test_root(
            fixture, *directory,
            {
                {"alpha.achievement",
                 R"({"name":"shared","triggers":["alpha","both"],"scripts":[]})"},
                {"beta.achievement",
                 R"({"name":"shared","triggers":["beta","both"],"scripts":[]})"},
                {"invalid.achievement",
                 R"({"name":"invalid","triggers":["leaked",3],"scripts":[]})"},
                {"missing.achievement", R"({"name":"missing","scripts":["/optional.lua"]})"},
                {"null.achievement",
                 R"({"name":"null","triggers":null,"scripts":["/optional.lua"]})"},
                {"alpha.event",
                 R"({"eventName":"shared","owner":"alpha","scripts":["/probe.lua"]})"},
                {"beta.event", R"({"eventName":"shared","owner":"beta","scripts":["/probe.lua"]})"},
                {"probe.lua", R"LUA(
      function event()
        assert(statistics.checkAchievement("missing"))
        assert(statistics.checkAchievement("null"))
        statistics.setStat("event-owner", "string", config.getParameter("owner"))
      end
    )LUA"},
                {"optional.lua", R"LUA(
      function check(name)
        assert(config.getParameter("name") == name)
        local triggers = config.getParameter("triggers", "absent")
        return (name == "missing" and triggers == "absent") or (name == "null" and triggers == nil)
      end
    )LUA"},
            });
        if (!check_statistics_result(root, "create statistics index root"))
            return;
        auto assets = (*root)->assets();
        if (!check_statistics_result(assets, "load statistics index assets"))
            return;
        auto winnerFor = [&](String const& extension) -> std::expected<String, StarException> {
            auto paths = (*assets)->scan_extension(extension);
            if (!paths)
                return std::unexpected(std::move(paths.error()));
            String alpha = "/alpha." + extension;
            String beta = "/beta." + extension;
            // Scan order, not lexical filename order, determines which definition wins.
            auto first = std::find_if(paths->get().begin(), paths->get().end(),
                                      [&](CaseInsensitiveString const& path) {
                                          return path.string() == alpha || path.string() == beta;
                                      });
            if (first == paths->get().end())
                return std::unexpected(
                    StarException("Duplicate fixture did not supply a definition"));
            return first->string() == alpha ? String("alpha") : String("beta");
        };
        auto winner = winnerFor("achievement");
        auto eventWinner = winnerFor("event");
        if (!check_statistics_result(winner, "find first achievement definition") ||
            !check_statistics_result(eventWinner, "find first event definition"))
            return;
        String loser = *winner == "alpha" ? String("beta") : String("alpha");

        auto loaded = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(loaded, "register statistics index"))
            return;
        auto const& database = **loaded;
        fixture
            .check(database.achievement_count() == 3u,
                   "register the duplicate winner and the two optional-trigger achievements only");
        auto invalid = database.achievement("invalid");
        if (!check_statistics_result(invalid, "look up rejected achievement"))
            return;
        fixture.check(!*invalid, "invalid trigger element rejects the entire achievement");
        auto unknownEvent = database.event("unknown");
        if (!check_statistics_result(unknownEvent, "look up unknown event"))
            return;
        fixture.check(!*unknownEvent, "unknown event is an empty successful lookup");
        fixture.check(database.achievements_for_stat("leaked").empty(),
                      "rejected triggers did not partially enter the index");
        auto shared = database.achievement("shared");
        if (!check_statistics_result(shared, "look up duplicate achievement") ||
            !fixture.check(bool(*shared), "duplicate achievement remains registered"))
            return;
        fixture.check((*shared)->config.get("triggers") == Json(JsonArray{*winner, "both"}),
                      "duplicate achievement keeps the first definition's JSON");
        auto names = database.achievements_for_stat(*winner);
        fixture.check(names.size() == 1u && names.front() == "shared",
                      "winner trigger indexes the shared achievement exactly once");
        fixture.check(names.data() == database.achievements_for_stat(*winner).data(),
                      "immutable trigger lookups share their backing view");
        fixture.check(database.achievements_for_stat(loser).empty(),
                      "loser trigger did not enter the index");
        fixture.check(database.achievements_for_stat("both").size() == 1u,
                      "shared trigger is not indexed twice");
        for (auto const& name : StringList{"missing", "null"}) {
            auto achievement = database.achievement(name);
            if (!check_statistics_result(achievement, "look up optional-trigger achievement") ||
                !fixture.check(bool(*achievement), name.utf8()))
                return;
            fixture.check((*achievement)->config.contains("triggers") == (name == "null"),
                          "missing trigger key remains absent and explicit null remains present");
            if (name == "null")
                fixture.check((*achievement)->config.get("triggers") == Json(),
                              "explicit trigger null is not normalized");
        }

        auto statistics = Statistics::create(**root, *directory);
        if (!check_statistics_result(statistics, "create Lua statistics consumer"))
            return;
        (*statistics)->record_event("shared", JsonObject{});
        auto updated = (*statistics)->update();
        if (!check_statistics_result(updated, "run duplicate event and optional achievements"))
            return;
        fixture
            .check((*statistics)->stat("event-owner") == Json(*eventWinner),
                   "Lua saw the first event's config and distinguished missing triggers from null");
    });

const GameTestRegistration STATISTICS_CATALOG_SNAPSHOT(
    "StatisticsDatabaseTest", "HotAndColdDefinitionsSurviveBothReloads", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics snapshot directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics snapshot directory");
        });
        auto root = make_statistics_test_root(fixture, *directory);
        if (!check_statistics_result(root, "create statistics snapshot root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        auto trigger = [](String const& name, int revision) {
            return String(Star::format("snapshot-{}-{}", revision, name));
        };
        auto script = [](int revision) {
            return revision == 1 ? String("snapshot-old.lua") : String("snapshot-new.lua");
        };
        auto config = [&](String const& name, bool achievement, int revision) -> Json {
            JsonObject value{
                {achievement ? String("name") : String("eventName"), name},
                {"scripts", JsonArray{"/" + script(revision)}},
                {"payload", JsonObject{{"revision", revision}}},
            };
            if (achievement)
                value.set("triggers", JsonArray{trigger(name, revision)});
            return Json(std::move(value));
        };
        auto writeGeneration = [&](int revision) -> std::expected<void, StarException> {
            for (String const& name : StringList{"warm", "cold-hot", "cold-full"}) {
                for (bool achievement : {false, true}) {
                    auto text = config(name, achievement, revision).repr();
                    if (!text)
                        return std::unexpected(std::move(text.error()));
                    auto path = File::relative_to(overlay, achievement ? name + ".achievement"
                                                                       : name + ".event");
                    if (auto saved = File::write_file(*text, path); !saved)
                        return saved;
                }
            }
            String body(Star::format("local script_revision = {}\n", revision));
            body += R"LUA(
      local function revision()
        local configured = config.getParameter("payload.revision")
        assert(configured == script_revision)
        return configured
      end
      function event(name, triggers)
        assert(config.getParameter("eventName") == name)
        statistics.setStat("event-revision", "int", revision())
        for _, stat in ipairs(triggers) do statistics.setStat(stat, "int", 1) end
      end
      function check(name)
        assert(config.getParameter("name") == name)
        statistics.setStat("achievement-revision", "int", revision())
        statistics.setStat("achievement-trigger", "string", config.getParameter("triggers")[1])
        statistics.setStat("achievement-checks", "int", statistics.stat("achievement-checks", 0) + 1)
        return false
      end
    )LUA";
            return File::write_file(body, File::relative_to(overlay, script(revision)));
        };
        auto expectEntry = [&](StatisticsDatabase const& database, String const& name,
                               int revision) {
            auto event = database.event(name);
            auto achievement = database.achievement(name);
            if (!check_statistics_result(event, "look up snapshot event") ||
                !check_statistics_result(achievement, "look up snapshot achievement"))
                return;
            if (!*event || !*achievement) {
                fixture.check(false,
                              Star::format("missing event or achievement '{}' at revision {}", name,
                                           revision));
                return;
            }
            StringList scripts{"/" + script(revision)};
            if ((*event)->scripts != scripts || (*event)->config != config(name, false, revision))
                fixture.check(false,
                              Star::format("event '{}' has mixed scripts or JSON at revision {}",
                                           name, revision));
            if ((*achievement)->scripts != scripts ||
                (*achievement)->config != config(name, true, revision))
                fixture
                    .check(false,
                           Star::format("achievement '{}' has mixed scripts or JSON at revision {}",
                                        name, revision));
            auto names = database.achievements_for_stat(trigger(name, revision));
            if (names.size() != 1u || names.front() != name ||
                !database.achievements_for_stat(trigger(name, 3 - revision)).empty())
                fixture.check(false,
                              Star::format("trigger index for '{}' does not match revision {}",
                                           name, revision));
        };

        if (!check_statistics_result(writeGeneration(1), "write original statistics generation"))
            return;
        auto original = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(original, "register original statistics generation"))
            return;
        expectEntry(**original, "warm", 1);
        auto statistics = Statistics::create(**root, *directory);
        if (!check_statistics_result(statistics, "create Lua snapshot consumer"))
            return;
        auto expectLua = [&](int revision, int checks) {
            // Submit both generations' triggers: only the currently indexed one may run.
            (*statistics)->record_event("warm", JsonArray{trigger("warm", 1), trigger("warm", 2)});
            auto updated = (*statistics)->update();
            if (!check_statistics_result(updated, "run Lua snapshot event and achievement"))
                return;
            fixture.check((*statistics)->stat("event-revision") == Json(revision),
                          "event Lua saw the current catalog revision");
            fixture.check((*statistics)->stat("achievement-revision") == Json(revision),
                          "achievement Lua saw the current catalog revision");
            fixture.check((*statistics)->stat("achievement-trigger") ==
                              Json(trigger("warm", revision)),
                          "achievement Lua saw the trigger used by the index");
            fixture.check((*statistics)->stat("achievement-checks") == Json(checks),
                          "only one achievement check ran per event");
        };
        expectLua(1, 1);

        if (!check_statistics_result(writeGeneration(2),
                                     "write replacement statistics generation") ||
            !check_statistics_result((*root)->hot_reload(), "hot reload statistics assets"))
            return;
        auto hotCatalog = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(hotCatalog, "retrieve catalog after hot reload"))
            return;
        fixture.check(*hotCatalog != *original, "hot reload replaces the active catalog");
        auto assets = (*root)->assets();
        if (!check_statistics_result(assets, "retrieve assets after hot reload"))
            return;
        fixture.check((*assets)->json("/cold-hot.event") == config("cold-hot", false, 2),
                      "live event asset has replacement JSON");
        fixture.check((*assets)->json("/cold-hot.achievement") == config("cold-hot", true, 2),
                      "live achievement asset has replacement JSON");
        expectEntry(**original, "warm", 1);
        expectEntry(**original, "cold-hot", 1);
        expectEntry(**hotCatalog, "cold-hot", 2);
        expectLua(2, 2);

        if (!check_statistics_result((*root)->reload(), "fully reload statistics resources"))
            return;
        auto replacement = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(replacement, "register replacement statistics generation"))
            return;
        fixture.check(*replacement != *original, "full reload publishes a different catalog");
        for (String const& name : StringList{"warm", "cold-hot", "cold-full"}) {
            expectEntry(**original, name, 1);
            expectEntry(**replacement, name, 2);
        }
        expectLua(2, 3);
    });

const GameTestRegistration STATISTICS_CATALOG_LAZY_ERRORS(
    "StatisticsDatabaseTest", "LazyScriptErrorsKeepRegistrationProviderAfterReload",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_statistics_result(directory, "create statistics provider directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_statistics_result(File::remove_all(*directory),
                                    "remove statistics provider directory");
        });
        auto root = make_statistics_test_root(fixture, *directory);
        if (!check_statistics_result(root, "create statistics provider root"))
            return;
        auto oldMods = File::relative_to(*directory, "old-mods");
        auto newMods = File::relative_to(*directory, "new-mods");
        auto oldSource = File::relative_to(oldMods, "provider");
        auto newSource = File::relative_to(newMods, "provider");
        for (auto const& path : {oldMods, newMods, oldSource, newSource})
            if (!check_statistics_result(File::create_directory(path), "create source directory"))
                return;
        if (!check_statistics_result(
                write_isolation_modules(
                    oldSource,
                    {
                        {"_metadata", R"({"name":"CatalogOriginalProvider"})"},
                        {"repair.event", R"({"eventName":"repair","scripts":false})"},
                        {"repair.achievement",
                         R"({"name":"repair","triggers":["original-trigger"],"scripts":[42]})"},
                    }),
                "write original definitions with invalid scripts"))
            return;
        if (!check_statistics_result(
                write_isolation_modules(
                    newSource,
                    {
                        {"_metadata", R"({"name":"CatalogReplacementProvider"})"},
                        {"repair.event", R"({"eventName":"repair","scripts":["/counter.lua"]})"},
                        {"repair.achievement",
                         R"({"name":"repair","triggers":["replacement-trigger"],"scripts":[]})"},
                    }),
                "write repaired definitions in replacement provider"))
            return;

        if (!check_statistics_result((*root)->load_mods({oldMods}), "load original provider"))
            return;
        auto original = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(original, "register catalog lazily despite invalid scripts"))
            return;
        fixture.check((*original)->achievement_count() == 1u,
                      "bad scripts do not prevent achievement registration");
        auto oldNames = (*original)->achievements_for_stat("original-trigger");
        if (!fixture
                 .check(oldNames.size() == 1u && oldNames.front() == "repair",
                        "valid achievement triggers are indexed before decoding invalid scripts"))
            return;
        auto expectOriginalError = [&](std::expected<
                                           std::shared_ptr<StatisticsScriptDefinition const>,
                                           StarException> const& result,
                                       std::string_view path) {
            if (result) {
                fixture.check(false, Star::format("'{}' should fail lazy script decoding", path));
                return;
            }
            auto summary = result.error().diagnostic_summary();
            if (summary->asset != path || !summary->assetProvider.contains(oldSource.utf8()) ||
                !summary->assetProvider.contains("CatalogOriginalProvider") ||
                summary->assetProvider.contains("CatalogReplacementProvider"))
                fixture.check(false,
                              Star::format("'{}' should report the original asset and provider: {}",
                                           path, result.error().what()));
        };
        auto firstError = (*original)->event("repair");
        expectOriginalError(firstError, "/repair.event");

        if (!check_statistics_result((*root)->load_mods({newMods}),
                                     "replace the asset provider through full reload"))
            return;
        auto replacement = (*root)->content().get<StatisticsDatabase>();
        if (!check_statistics_result(replacement, "register replacement provider catalog"))
            return;
        fixture.check(*original != *replacement, "provider reload publishes a different catalog");
        auto event = (*replacement)->event("repair");
        auto achievement = (*replacement)->achievement("repair");
        if (!check_statistics_result(event, "look up repaired event") ||
            !check_statistics_result(achievement, "look up repaired achievement") ||
            !fixture.check(*event && *achievement,
                           "both repaired definitions resolve in the replacement catalog"))
            return;
        fixture.check((*event)->scripts == StringList{"/counter.lua"},
                      "repaired event decodes new scripts");
        fixture.check((*achievement)->config.get("triggers") ==
                          Json(JsonArray{"replacement-trigger"}),
                      "repaired achievement resolves new JSON");
        fixture.check((*replacement)->achievements_for_stat("original-trigger").empty(),
                      "new catalog drops the original trigger");
        auto newNames = (*replacement)->achievements_for_stat("replacement-trigger");
        fixture.check(newNames.size() == 1u && newNames.front() == "repair",
                      "new catalog indexes only the repaired achievement");
        fixture.check(oldNames.front() == "repair",
                      "retained index view still points into its original catalog");
        fixture.check((*original)->achievements_for_stat("replacement-trigger").empty(),
                      "replacement trigger cannot leak to the old index");

        auto repeatedError = (*original)->event("repair");
        expectOriginalError(repeatedError, "/repair.event");
        if (!firstError && !repeatedError)
            fixture.check(repeatedError.error().what() == firstError.error().what(),
                          "repeat event lookup keeps the original error");
        // This definition was never looked up before the provider changed.
        expectOriginalError((*original)->achievement("repair"), "/repair.achievement");
    });

std::expected<std::unique_ptr<Root>, StarException>
make_statistics_wave_root(GameTest& fixture, String const& directory) {
    return make_statistics_test_root(
        fixture, directory,
        {
            {"first.achievement",
             R"({"name":"first","triggers":["start_wave"],"scripts":["/wave.lua"]})"},
            {"second.achievement",
             R"({"name":"second","triggers":["next_wave"],"scripts":["/wave.lua"]})"},
            {"wave.lua", R"LUA(
      local function increment(name)
        local n = statistics.stat(name, 0) + 1
        statistics.setStat(name, "int", n)
        return n
      end

      function check(name)
        if name == "first" then
          -- A missing native cycle guard would reach this branch a second time.
          if increment("first_checks") ~= 1 then return true end
          increment("next_wave")
          return statistics.checkAchievement("second")
        end

        increment("second_checks")
        if not statistics.achievementUnlocked("first") then
          if statistics.checkAchievement("first") ~= false then return false end
          increment("cycle_returned_false")
        end
        return true
      end
    )LUA"},
        });
}

const GameTestRegistration STATISTICS_PLATFORM_DELIVERY(
    "StatisticsTest", "LateServiceAndNativeFailuresDoNotReplayLocalOrAcceptedWork",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->remoteAchievements = {"remote"};
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        Json offlineFields = JsonObject{{"amount", 2}};
        statistics.record_event("counter", offlineFields);
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(2));
        EXPECT_EQ(statistics.stat_type("count"), std::optional<String>("int"));
        EXPECT_FALSE(statistics.achievement_unlocked("remote"));
        EXPECT_FALSE(statistics.reset());
        EXPECT_EQ(service->resetCalls, 0u);
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_EQ(service->flushCalls, 0u);

        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(2));
        EXPECT_TRUE(statistics.achievement_unlocked("remote"));
        ASSERT_EQ(service->statAttempts.size(), 1u);
        EXPECT_EQ(service->statAttempts.back(),
                  (std::tuple{String("count"), String("int"), Json(2)}));
        ASSERT_EQ(service->eventAttempts.size(), 1u);
        EXPECT_EQ(service->eventAttempts.back(), (std::pair{String("counter"), offlineFields}));

        service->failNextStat = true;
        Json acceptedFields = JsonObject{{"tag", 42}};
        statistics.record_event("accepted", acceptedFields);
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_FALSE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));

        auto flushes = service->flushCalls;
        service->failNextFlush = true;
        ASSERT_FALSE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));
        EXPECT_EQ(service->flushCalls, flushes + 1);
        ASSERT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts[1], (std::tuple{String("count"), String("int"), Json(5)}));
        EXPECT_EQ(service->statAttempts[2], service->statAttempts[1]);
        ASSERT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(std::ranges::count(service->eventAttempts,
                                     std::pair{String("accepted"), acceptedFields}),
                  1);

        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(5));
        EXPECT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(service->flushCalls, flushes + 2);

        flushes = service->flushCalls;
        statistics.record_event("counter", JsonObject{{"amount", 7}, {"stat", "unsupported"}});
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("unsupported"), Json(7));
        EXPECT_EQ(service->statAttempts.size(), 4u);
        EXPECT_EQ(service->eventAttempts.size(), 4u);
        EXPECT_EQ(service->flushCalls, flushes);

        service->failure.emplace("test platform service detached");
        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(6));
        EXPECT_EQ(service->eventAttempts.size(), 4u);
        EXPECT_EQ(service->statAttempts.size(), 4u);
        EXPECT_EQ(service->flushCalls, flushes);
    });

const GameTestRegistration STATISTICS_LOCAL_EVENTS_WITHOUT_PLATFORM_SUPPORT(
    "StatisticsTest", "UnsupportedPlatformEventsStillRunLocalScriptsAndSubmitProgress",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->supportsEvents = false;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("start_wave"), Json(1));
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->unlockAttempts.empty());

        service->ready = true;
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(3));
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_NE(std::ranges::find(service->statAttempts,
                                    std::tuple{String("count"), String("int"), Json(3)}),
                  service->statAttempts.end());
        EXPECT_NE(std::ranges::find(service->statAttempts,
                                    std::tuple{String("start_wave"), String("int"), Json(1)}),
                  service->statAttempts.end());
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("first")), 1);
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("second")), 1);
        EXPECT_EQ(service->flushCalls, 1u);
    });

const GameTestRegistration STATISTICS_IDLE_PLATFORM_STATUS(
    "StatisticsTest", "OnlyActiveNotReadyInvalidatesTheMergeAndIdleErrorsDetach",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        ASSERT_EQ(service->statAttempts.size(), 1u);

        service->ready = false;
        ASSERT_TRUE(statistics.update());
        service->remoteAchievements = {"reconnected"};
        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_FALSE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->statAttempts.size(), 1u);

        statistics.record_event("counter", JsonObject{{"amount", 1}});
        ASSERT_TRUE(statistics.update());
        EXPECT_FALSE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->statAttempts.size(), 2u);

        service->ready = false;
        statistics.record_event("counter", JsonObject{{"amount", 2}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(4));
        EXPECT_EQ(service->eventAttempts.size(), 2u);
        EXPECT_EQ(service->statAttempts.size(), 2u);

        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("reconnected"));
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        ASSERT_EQ(service->statAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts.back(),
                  (std::tuple{String("count"), String("int"), Json(4)}));

        service->failure.emplace("test idle platform service detached");
        ASSERT_TRUE(statistics.update());
        service->failure.reset();
        statistics.record_event("counter", JsonObject{{"amount", 4}});
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(8));
        EXPECT_EQ(service->eventAttempts.size(), 3u);
        EXPECT_EQ(service->statAttempts.size(), 3u);
    });

const GameTestRegistration STATISTICS_ACHIEVEMENT_WAVES(
    "StatisticsTest", "NestedChecksBreakCyclesAndPreserveTheNextWave", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        ASSERT_TRUE(statistics.update());

        service->rejectNextUnlock = true;
        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_FALSE(statistics.achievement_unlocked("second"));
        EXPECT_EQ(statistics.stat("first_checks"), Json(1));
        EXPECT_EQ(statistics.stat("second_checks"), Json(1));
        EXPECT_EQ(statistics.stat("cycle_returned_false"), Json(1));
        EXPECT_EQ(service->unlockAttempts, (StringList{"first"}));

        service->failUnlock = "second";
        ASSERT_FALSE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        EXPECT_EQ(statistics.stat("first_checks"), Json(1));
        EXPECT_EQ(statistics.stat("second_checks"), Json(2));
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("second_checks"), Json(2));
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("first")), 2);
        EXPECT_EQ(std::ranges::count(service->unlockAttempts, String("second")), 2);
    });

const GameTestRegistration STATISTICS_PERMANENT_UNLOCK_REJECTION(
    "StatisticsTest", "PermanentlyRejectedUnlockStaysLocalWithoutBlockingLaterUnlocks",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        String malformed(std::string_view("first\0mod", 9));
        VersionedJson saved{"Statistics",
                            1,
                            JsonObject{{"stats", JsonObject{}},
                                       {"achievements", JsonArray{malformed}}},
                            {}};
        ASSERT_TRUE(VersionedJson::write_file(saved, File::relative_to(*directory, "statistics")));

        auto service = std::make_shared<DeliveryTestStatisticsService>();
        service->ready = true;
        service->rejectUnlockPermanently = malformed;
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        ASSERT_TRUE(statistics.achievement_unlocked(malformed));
        ASSERT_TRUE(statistics.update());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed}));
        EXPECT_EQ(service->flushCalls, 0u);
        EXPECT_FALSE(statistics.achievement_unlocked("first"));

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("first"));
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed, "first"}));
        EXPECT_EQ(service->flushCalls, 1u);

        service->ready = false;
        statistics.record_event("counter", JsonObject{{"amount", 3}});
        ASSERT_TRUE(statistics.update());
        EXPECT_TRUE(statistics.achievement_unlocked("second"));
        service->remoteAchievements = {"first"};
        service->ready = true;
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(service->unlockAttempts, (StringList{malformed, "first", "second"}));
        EXPECT_TRUE(statistics.achievement_unlocked(malformed));
    });

const GameTestRegistration STATISTICS_PENDING_RESET(
    "StatisticsTest", "ResetAcceptanceControlsRetirementOfPendingWork", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();

        for (bool accepted : {false, true}) {
            SCOPED_TRACE(accepted);
            auto service = std::make_shared<DeliveryTestStatisticsService>();
            service->ready = true;
            service->acceptReset = accepted;
            auto created = Statistics::create(**root, *directory, service);
            ASSERT_TRUE(created) << created.error().what();
            auto& statistics = **created;
            ASSERT_TRUE(statistics.update());

            service->failNextFlush = true;
            statistics.record_event("counter", JsonObject{{"amount", 1}, {"stat", "start_wave"}});
            ASSERT_FALSE(statistics.update());
            ASSERT_TRUE(statistics.achievement_unlocked("first"));
            ASSERT_FALSE(statistics.achievement_unlocked("second"));
            statistics.record_event("counter", JsonObject{{"amount", 3}});
            auto flushes = service->flushCalls;
            auto statAttempts = service->statAttempts.size();
            auto eventAttempts = service->eventAttempts.size();

            EXPECT_EQ(statistics.reset(), accepted);
            EXPECT_EQ(service->resetCalls, 1u);
            EXPECT_EQ(statistics.achievement_unlocked("first"), !accepted);
            EXPECT_EQ(statistics.stat("start_wave", 0), Json(accepted ? 0 : 1));
            ASSERT_TRUE(statistics.update());
            if (accepted) {
                EXPECT_FALSE(statistics.achievement_unlocked("second"));
                EXPECT_FALSE(statistics.stat_type("count"));
                EXPECT_FALSE(statistics.stat_type("second_checks"));
                EXPECT_EQ(service->flushCalls, flushes);
                EXPECT_EQ(service->statAttempts.size(), statAttempts);
                EXPECT_EQ(service->eventAttempts.size(), eventAttempts);
            } else {
                EXPECT_TRUE(statistics.achievement_unlocked("second"));
                EXPECT_EQ(statistics.stat("count"), Json(3));
                EXPECT_EQ(statistics.stat("start_wave"), Json(1));
                EXPECT_EQ(statistics.stat("second_checks"), Json(2));
                EXPECT_EQ(service->flushCalls, flushes + 1);
                EXPECT_EQ(service->eventAttempts.size(), eventAttempts + 1);
            }
        }
    });

const GameTestRegistration STATISTICS_FINAL_SAVE(
    "StatisticsTest", "RejectsPartialSaveAndSettlesFinalEventBeforeWriting", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_wave_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        VersionedJson malformed{"Statistics",
                                1,
                                JsonObject{
                                    {"stats", JsonObject{{"count", JsonObject{{"type", "int"},
                                                                              {"value", 8}}}}},
                                    {"achievements", JsonArray{"valid-prefix", 17}},
                                },
                                {}};
        ASSERT_TRUE(
            VersionedJson::write_file(malformed, File::relative_to(*directory, "statistics")));

        auto service = std::make_shared<DeliveryTestStatisticsService>();
        auto created = Statistics::create(**root, *directory, service);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;
        EXPECT_FALSE(statistics.stat_type("count"));
        EXPECT_FALSE(statistics.achievement_unlocked("valid-prefix"));

        statistics.record_event("counter", JsonObject{{"amount", 6}, {"stat", "start_wave"}});
        auto written =
            statistics.write_statistics();  // No update between the event and shutdown save.
        ASSERT_TRUE(written) << written.error().what();
        EXPECT_TRUE(service->statAttempts.empty());
        EXPECT_TRUE(service->eventAttempts.empty());
        EXPECT_EQ(service->flushCalls, 0u);

        auto reloaded = Statistics::create(**root, *directory);
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_EQ((*reloaded)->stat("start_wave"), Json(6));
        EXPECT_EQ((*reloaded)->stat_type("start_wave"), std::optional<String>("int"));
        EXPECT_EQ((*reloaded)->stat("first_checks"), Json(1));
        EXPECT_EQ((*reloaded)->stat("second_checks"), Json(2));
        EXPECT_TRUE((*reloaded)->achievement_unlocked("first"));
        EXPECT_TRUE((*reloaded)->achievement_unlocked("second"));
        EXPECT_FALSE((*reloaded)->stat_type("count"));
        EXPECT_FALSE((*reloaded)->achievement_unlocked("valid-prefix"));
    });

const GameTestRegistration STATISTICS_CATALOG_RETRY(
    "StatisticsTest", "RetriesUnstartedEventWithoutReplayingScriptedSideEffects",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_statistics_test_root(fixture, *directory,
                                              {
                                                  {"repair.event",
                                                   R"({"eventName":"repair","scripts":false})"},
                                              });
        ASSERT_TRUE(root) << root.error().what();
        auto created = Statistics::create(**root, *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& statistics = **created;

        statistics.record_event("counter", JsonObject{{"amount", 1}, {"fail", true}});
        statistics.record_event("repair", JsonObject{{"amount", 10}});
        statistics.record_event("counter", JsonObject{{"amount", 100}});
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            SCOPED_TRACE(attempt);
            ASSERT_FALSE(statistics.update());
            EXPECT_EQ(statistics.stat("count"), Json(1));
        }

        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay,
                                    {
                                        {"repair.event",
                                         R"({"eventName":"repair","scripts":["/counter.lua"]})"},
                                    }));
        ASSERT_TRUE((*root)->reload());
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(111));
        ASSERT_TRUE(statistics.update());
        EXPECT_EQ(statistics.stat("count"), Json(111));
    });

bool check_status_catalog_result(auto const& result, std::string_view operation,
                                 std::source_location at = std::source_location::current()) {
    return result ||
           GameTest::check(false, Star::format("{}: {}", operation, result.error().what()), at);
}

void with_status_catalog_root(GameTest& fixture,
                              std::initializer_list<std::pair<String, String>> definitions,
                              auto&& body) {
    auto directory = File::temporary_directory(fixture.root().random());
    if (!check_status_catalog_result(directory, "create status effect fixture directory"))
        return;
    auto cleanup = make_scope_exit([&] {
        check_status_catalog_result(File::remove_all(*directory),
                                    "remove status effect fixture directory");
    });
    auto settings = isolation_settings(fixture.root_settings(), *directory, "status-catalog");
    if (!check_status_catalog_result(settings, "isolate status effect assets"))
        return;
    auto overlay = File::relative_to(*directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (!check_status_catalog_result(File::create_directory(File::relative_to(overlay, "effects")),
                                     "create effect directory") ||
        !check_status_catalog_result(
            write_isolation_modules(overlay,
                                    {
                                        {"preload.config", "[]"},
                                        {"_metadata", R"({"name":"StatusCatalogFixture"})"},
                                    }),
            "write minimal asset source") ||
        !check_status_catalog_result(write_isolation_modules(overlay, definitions),
                                     "write status effect definitions"))
        return;
    auto root = Root::create(std::move(*settings));
    if (!check_status_catalog_result(root, "create isolated status effect Root"))
        return;
    body(**root, overlay);
}

void check_status_catalog_error(GameTest& fixture, StarException const& error,
                                String const& overlay, std::string_view path,
                                std::string_view reason) {
    auto const& summary = *error.diagnostic_summary();
    fixture.check(summary.asset == path && summary.assetProvider.contains(overlay.utf8()) &&
                      summary.assetProvider.contains("StatusCatalogFixture"),
                  error.what());
    fixture.check(error.what().contains(reason),
                  Star::format("Expected {} in diagnostic: {}", reason, error.what()));
}

const GameTestRegistration STATUS_CATALOG_INVALID(
    "StatusEffectDatabaseTest", "RejectsMalformedAssetsInFieldOrderWithSourceContext",
    [](GameTest& fixture) {
        with_status_catalog_root(fixture, {}, [&](Root& root, String const& overlay) {
            struct InvalidEffect {
                String content;
                std::string_view reason;
            };
            for (auto const& [content, reason] : std::initializer_list<InvalidEffect>{
                     {"{\"name\":", "Cannot parse json file"},
                     {R"({"blockingStat":false,"defaultDuration":"bad"})",
                      R"(No such key in Json::get("name"))"},
                     {R"({"name":"bad","blockingStat":false,"defaultDuration":"bad"})",
                      "Cannot convert from bool to string"},
                     {R"({"name":"bad","defaultDuration":"bad","scripts":null})",
                      "Improper conversion to double from string"},
                     {R"({"name":"bad","scripts":null,"scriptDelta":false})",
                      "Improper conversion to JsonArray from null"},
                     {R"({"name":"bad","scripts":["good.lua",7],"scriptDelta":false})",
                      "Cannot convert from int to string"},
                     {R"({"name":"bad","animationConfig":false,"label":[]})",
                      "Cannot convert from bool to string"},
                 }) {
                if (!check_status_catalog_result(write_isolation_modules(overlay,
                                                                         {{"effects/"
                                                                           "invalid.statuseffect",
                                                                           content}}),
                                                 "write malformed effect") ||
                    !check_status_catalog_result(root.reload(),
                                                 "reload isolated status effect assets"))
                    return;
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (fixture.check(!catalog,
                                  Star::format("Reject malformed status effect: {}", content)))
                    check_status_catalog_error(fixture, catalog.error(), overlay,
                                               "/effects/invalid.statuseffect", reason);
            }
        });
    });

const GameTestRegistration STATUS_CATALOG_DUPLICATE(
    "StatusEffectDatabaseTest", "RejectsDuplicateNamesWithSourceContext", [](GameTest& fixture) {
        with_status_catalog_root(fixture,
                                 {
                                     {"effects/first.statuseffect",
                                      R"({"name":"duplicate-catalog-probe"})"},
                                     {"effects/second.statuseffect",
                                      R"({"name":"duplicate-catalog-probe"})"},
                                 },
                                 [&](Root& root, String const& overlay) {
                                     auto catalog = root.content().get<StatusEffectDatabase>();
                                     if (!fixture.check(!catalog, "duplicate status effects fail "
                                                                  "the entire catalog"))
                                         return;
                                     auto const& error = catalog.error();
                                     auto const& path = error.diagnostic_summary()->asset;
                                     fixture.check(path == "/effects/first.statuseffect" ||
                                                       path == "/effects/second.statuseffect",
                                                   error.what());
                                     check_status_catalog_error(fixture, error, overlay, path,
                                                                "Duplicate stat effect named "
                                                                "'duplicate-catalog-probe'");
                                     fixture.check(error.diagnostic_summary()->operation ==
                                                       "Loading status effect",
                                                   error.what());
                                 });
    });

const GameTestRegistration STATUS_CATALOG_DELTA(
    "StatusEffectDatabaseTest", "ValidatesScriptDeltaBeforeNarrowing", [](GameTest& fixture) {
        constexpr auto MAXIMUM = std::numeric_limits<unsigned>::max();
        with_status_catalog_root(
            fixture,
            {
                {"effects/omitted.statuseffect", R"({"name":"omitted"})"},
                {"effects/zero.statuseffect", R"({"name":"zero","scriptDelta":0})"},
                {"effects/max.statuseffect",
                 String(Star::format(R"({{"name":"max","scriptDelta":{}}})", MAXIMUM))},
            },
            [&](Root& root, String const& overlay) {
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (!check_status_catalog_result(catalog, "load valid script deltas"))
                    return;
                for (auto const& [name, expectedDelta] :
                     {std::pair{String("omitted"), 1u}, std::pair{String("zero"), 0u},
                      std::pair{String("max"), MAXIMUM}}) {
                    auto effect = (*catalog)->unique_effect_config(name);
                    if (check_status_catalog_result(effect, "look up valid script delta"))
                        fixture.check(effect->get().scriptDelta == expectedDelta,
                                      Star::format("Expected scriptDelta {} for {}", expectedDelta,
                                                   name));
                }

                constexpr auto OVERFLOW = static_cast<std::uint64_t>(MAXIMUM) + 1;
                for (auto const& delta : {std::string("-1"), Star::format("{}", OVERFLOW)}) {
                    auto content = String(
                        Star::format(R"({{"name":"invalid-delta","scriptDelta":{}}})", delta));
                    if (!check_status_catalog_result(write_isolation_modules(overlay,
                                                                             {{"effects/"
                                                                               "range.statuseffect",
                                                                               content}}),
                                                     "write invalid script delta"))
                        return;
                    auto invalid = root.reload();
                    if (fixture.check(!invalid, Star::format("Reject scriptDelta {}", delta)))
                        check_status_catalog_error(fixture, invalid.error(), overlay,
                                                   "/effects/range.statuseffect", "scriptDelta");
                }
            });
    });

const GameTestRegistration STATUS_CATALOG_EXPORT(
    "StatusEffectDatabaseTest", "PreservesDefaultsPathOrderAndLuaExport", [](GameTest& fixture) {
        with_status_catalog_root(
            fixture,
            {
                {"effects/defaults.statuseffect", R"({"name":"defaults"})"},
                {"effects/relative.statuseffect", R"({
        "name":"relative","blockingStat":"ward","effectConfig":{"power":2},"defaultDuration":2.5,
        "scripts":["logic.lua","/shared/logic.lua","logic.lua","other.lua"],"scriptDelta":0,
        "animationConfig":"art/effect.animation","label":"Relative","description":"Metadata","icon":"art/icon.png"
      })"},
                {"effects/absolute.statuseffect", R"({
        "name":"absolute","effectConfig":null,"animationConfig":"/shared/effect.animation","icon":"/shared/icon.png"
      })"},
            },
            [&](Root& root, String const&) {
                auto catalog = root.content().get<StatusEffectDatabase>();
                if (!check_status_catalog_result(catalog, "load effect definitions"))
                    return;
                auto defaults = (*catalog)->unique_effect_config("defaults");
                auto relative = (*catalog)->unique_effect_config("relative");
                auto absolute = (*catalog)->unique_effect_config("absolute");
                if (!check_status_catalog_result(defaults, "look up default definition") ||
                    !check_status_catalog_result(relative, "look up relative definition") ||
                    !check_status_catalog_result(absolute, "look up absolute definition"))
                    return;
                auto const& defaultConfig = defaults->get();
                fixture.check(!defaultConfig.blockingStat &&
                                  defaultConfig.effectConfig == Json(JsonObject{}) &&
                                  defaultConfig.defaultDuration == 0.0f &&
                                  defaultConfig.scripts.empty() &&
                                  defaultConfig.scriptDelta == 1u &&
                                  !defaultConfig.animationConfig && defaultConfig.label.empty() &&
                                  defaultConfig.description.empty() && !defaultConfig.icon,
                              "omitted fields get their native defaults");
                auto const& relativeConfig = relative->get();
                fixture.check(relativeConfig.scripts ==
                                  StringList{"/effects/logic.lua", "/shared/logic.lua",
                                             "/effects/logic.lua", "/effects/other.lua"},
                              "resolve scripts in order, retaining duplicates and absolute paths");
                fixture.check(relativeConfig.animationConfig ==
                                      String("/effects/art/effect.animation") &&
                                  relativeConfig.icon == String("/effects/art/icon.png"),
                              "resolve relative animation and icon paths");
                auto const& absoluteConfig = absolute->get();
                auto const exportedAbsolute = Json(absoluteConfig.to_json());
                fixture.check(absoluteConfig.effectConfig.is_null() &&
                                  exportedAbsolute.get("effectConfig") == Json{} &&
                                  absoluteConfig.animationConfig ==
                                      String("/shared/effect.animation") &&
                                  absoluteConfig.icon == String("/shared/icon.png"),
                              "keep explicit config null and absolute metadata paths");
                auto borrowed = (*catalog)->find_unique_effect("relative");
                fixture.check(borrowed &&
                                  std::addressof(borrowed->get()) == std::addressof(relativeConfig),
                              "strict and optional hits borrow the same definition");

                auto lua = isolation_lua(root);
                if (!check_status_catalog_result(lua, "create Lua root with native callbacks"))
                    return;
                auto context = (*lua)->create_context(StringList{});
                if (!check_status_catalog_result(context, "create effectConfig Lua context"))
                    return;
                check_status_catalog_result(context->eval<void>(R"LUA(
      local defaults = root.effectConfig("defaults")
      assert(defaults.name == "defaults" and defaults.defaultDuration == 0 and defaults.scriptDelta == 1)
      assert(defaults.blockingStat == nil and defaults.animationConfig == nil and defaults.icon == nil)
      assert(defaults.label == "" and defaults.description == "")
      assert(type(defaults.effectConfig) == "table" and next(defaults.effectConfig) == nil)
      assert(type(defaults.scripts) == "table" and next(defaults.scripts) == nil)

      local relative = root.effectConfig("relative")
      assert(relative.name == "relative" and relative.blockingStat == "ward" and relative.effectConfig.power == 2)
      assert(relative.defaultDuration == 2.5 and relative.scriptDelta == 0)
      assert(relative.animationConfig == "/effects/art/effect.animation" and relative.icon == "/effects/art/icon.png")
      assert(relative.label == "Relative" and relative.description == "Metadata")
      assert(#relative.scripts == 4 and relative.scripts[1] == "/effects/logic.lua"
        and relative.scripts[2] == "/shared/logic.lua" and relative.scripts[3] == "/effects/logic.lua"
        and relative.scripts[4] == "/effects/other.lua")

      local absolute = root.effectConfig("absolute")
      assert(absolute.effectConfig == nil)
      assert(absolute.animationConfig == "/shared/effect.animation" and absolute.icon == "/shared/icon.png")
    )LUA"),
                                            "exercise normalized root.effectConfig from Lua");
                auto missing = context->eval<Json>(R"(root.effectConfig("missing-catalog-probe"))");
                if (fixture.check(!missing, "root.effectConfig is strict for unknown names"))
                    fixture.check(missing.error().what().contains(
                                      "No such unique stat effect 'missing-catalog-probe'"),
                                  missing.error().what());
            });
    });

const GameTestRegistration STATUS_CATALOG_MISSING(
    "StatusEffectDatabaseTest", "MissingLookupsKeepControllerWarningAndErrorPolicy",
    [](GameTest& fixture) {
        with_status_catalog_root(fixture, {}, [&](Root& root, String const&) {
            class MissingEffectLogSink final : public LogSink {
            public:
                std::expected<void, StarException> log(std::string_view message,
                                                       LogLevel level) override {
                    if (message == "Unique status effect 'missing-catalog-probe' not found in "
                                   "status effect database") {
                        if (level == LogLevel::Warn)
                            ++warnings;
                        else
                            ++wrongLevel;
                    }
                    return {};
                }

                std::atomic<unsigned> warnings = 0;
                std::atomic<unsigned> wrongLevel = 0;
            };
            auto sink = std::make_shared<MissingEffectLogSink>();
            sink->set_level(LogLevel::Debug);
            root.logger().add_sink(sink);
            auto catalog = root.content().get<StatusEffectDatabase>();
            if (!check_status_catalog_result(catalog, "load empty status effect catalog"))
                return;
            UniqueStatusEffect const missing = "missing-catalog-probe";
            auto strict = (*catalog)->unique_effect_config(missing);
            if (!fixture.check(!strict, "strict lookup rejects unknown effects"))
                return;
            fixture.check(strict.error().is<StatusEffectDatabaseException>() &&
                              strict.error().what().contains(
                                  "No such unique stat effect 'missing-catalog-probe'"),
                          strict.error().what());
            fixture.check(!(*catalog)->find_unique_effect(missing) && sink->warnings == 0 &&
                              sink->wrongLevel == 0,
                          "optional lookup silently returns empty");

            auto status =
                StatusController::create(root,
                                         JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                    {"appliesEnvironmentStatusEffects", false},
                                                    {"appliesWeatherStatusEffects", false}});
            if (!check_status_catalog_result(status, "create status controller"))
                return;
            check_status_catalog_result((*status)->add_persistent_effect("equipment", missing),
                                        "ignore missing persistent effect");
            auto equipment = (*status)->persistent_effects_json("equipment");
            fixture.check(sink->warnings == 1 && sink->wrongLevel == 0 && equipment &&
                              equipment->empty() &&
                              !(*status)->unique_status_effect_active(missing),
                          "missing persistent effect warns once and is not installed");

            auto ephemeral = (*status)->add_ephemeral_effect({missing, {}});
            if (fixture.check(!ephemeral, "missing ephemeral effect returns an error"))
                fixture.check(ephemeral.error().is<StatusEffectDatabaseException>() &&
                                  ephemeral.error().what() == strict.error().what(),
                              ephemeral.error().what());
            fixture.check(sink->warnings == 1 && sink->wrongLevel == 0 &&
                              !(*status)->unique_status_effect_active(missing),
                          "missing ephemeral effect adds neither a warning nor an active effect");
        });
    });

const GameTestRegistration STATUS_LUA_CODEC(
    "StatusControllerTest", "LuaBatchDecodingAndLegacyPersistentExportOrder",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!check_status_catalog_result(directory, "create status Lua fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_status_catalog_result(File::remove_all(*directory),
                                        "remove status Lua fixture directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-lua-codec");
        if (!check_status_catalog_result(settings, "isolate status Lua fixture assets"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        StringList names{"status-lua-g", "status-lua-d", "status-lua-e", "status-lua-a",
                         "status-lua-f", "status-lua-b", "status-lua-c"};
        for (auto const& name : names) {
            auto path = File::relative_to(overlay, name + ".statuseffect");
            auto content = String(Star::format(R"({{"name":"{}","defaultDuration":5}})", name));
            if (!check_status_catalog_result(File::write_file(content, path),
                                             "write status Lua effect definition"))
                return;
        }
        auto root = Root::create(std::move(*settings));
        if (!check_status_catalog_result(root, "create isolated status Lua Root"))
            return;
        auto players = (*root)->content().get<PlayerFactory>();
        auto objects = (*root)->content().get<ObjectDatabase>();
        if (!check_status_catalog_result(players, "load player factory") ||
            !check_status_catalog_result(objects, "load object database"))
            return;
        auto player = (*players)->create();
        auto object = (*objects)->create_object("stoneteleporter");
        if (!check_status_catalog_result(player, "create player") ||
            !check_status_catalog_result(object, "create nonactor object"))
            return;
        auto& status = (*player)->status_controller();
        auto engine = LuaEngine::create();
        if (!check_status_catalog_result(engine, "create Lua engine"))
            return;
        auto context = (*engine)->create_context();
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        if (!check_status_catalog_result(context, "create status Lua context") ||
            !check_status_catalog_result(callbacks, "make status Lua callbacks") ||
            !check_status_catalog_result(context->set_callbacks("status", *callbacks),
                                         "install status callbacks") ||
            !check_status_catalog_result(context->set("actor",
                                                      std::static_pointer_cast<Entity>(*player)),
                                         "install actor userdata") ||
            !check_status_catalog_result(context->set("nonactor",
                                                      std::static_pointer_cast<Entity>(*object)),
                                         "install nonactor userdata") ||
            !check_status_catalog_result(context->set("names", names), "install effect names"))
            return;

        StringMap<bool> legacyKeys;
        auto checkExport = [&](JsonArray expected) {
            // Model the old Lua getter: snapshot the hash map before traversing keys.
            auto snapshot = legacyKeys;
            for (auto const& name : snapshot.key_view())
                expected.emplace_back(name);
            auto callbackExport =
                context->eval<JsonArray>("return status.getPersistentEffects('codec')");
            auto actorExport =
                context->eval<JsonArray>("return actor:getPersistentEffects('codec')");
            auto disk = status.disk_store();
            if (!check_status_catalog_result(callbackExport,
                                             "export category through status callbacks") ||
                !check_status_catalog_result(actorExport,
                                             "export category through entity userdata") ||
                !check_status_catalog_result(disk, "store status categories"))
                return;
            auto diskExport =
                disk->get("persistentEffectCategories").and_then([](Json const& categories) {
                    return categories.get<JsonArray>("codec");
                });
            fixture.check(callbackExport == expected && actorExport == expected &&
                              diskExport == expected,
                          "status callbacks, entity userdata and disk preserve modifier order and "
                          "the legacy key snapshot order");
        };

        if (!check_status_catalog_result(context->eval<void>(R"LUA(
    assert(type(status.getPersistentEffects("missing")) == "table" and #status.getPersistentEffects("missing") == 0)
    assert(type(actor:getPersistentEffects("missing")) == "table" and #actor:getPersistentEffects("missing") == 0)
    assert(nonactor:getPersistentEffects("missing") == nil)
    status.addPersistentEffect("codec", {stat = "powerMultiplier", amount = 2})
    local effects = {names[1], {stat = "protection", amount = 3}}
    for i = 2, #names - 1 do effects[#effects + 1] = names[i] end
    effects[#effects + 1] = names[1]
    status.addPersistentEffects("codec", effects)
    assert(not pcall(status.addPersistentEffects, "codec", {{stat = "protection", amount = 123}, 99}))
    assert(not pcall(status.setPersistentEffects, "codec", {{stat = "powerMultiplier", amount = 123}, 99}))
    assert(not pcall(status.addEphemeralEffects, {names[#names], {effect = names[#names], duration = {}}}))
    assert(not status.uniqueStatusEffectActive(names[#names]))
    status.addEphemeralEffect(names[#names], 2)
    assert(status.uniqueStatusEffectActive(names[#names]))
  )LUA"),
                                         "apply single and mixed effects and reject malformed "
                                         "batches"))
            return;
        for (std::size_t i = 0; i + 1 < names.size(); ++i)
            legacyKeys.try_emplace(names[i], false);
        checkExport({JsonObject{{"stat", "powerMultiplier"}, {"amount", 2}},
                     JsonObject{{"stat", "protection"}, {"amount", 3}}});

        if (!check_status_catalog_result(context->eval<void>(R"LUA(
    status.clearPersistentEffects("codec")
    assert(#actor:getPersistentEffects("codec") == 0)
    status.setPersistentEffects("codec", {names[5], names[3], {stat = "protection", baseMultiplier = 2}})
    status.addPersistentEffect("codec", names[1])
  )LUA"),
                                         "clear and repopulate persistent category"))
            return;
        legacyKeys = StringMap<bool>{};
        for (std::size_t index : {4u, 2u, 0u})
            legacyKeys.try_emplace(names[index], false);
        checkExport({JsonObject{{"stat", "protection"}, {"baseMultiplier", 2}}});
    });

const GameTestRegistration STATUS_LIFECYCLE(
    "StatusControllerTest", "ReentrantLuaRemovalPreservesInstanceIdentity", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-lifecycle");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(
            overlay,
            {{"sample-a.statuseffect", R"({"name":"sample-a","defaultDuration":5})"},
             {"sample-b.statuseffect", R"({"name":"sample-b","defaultDuration":5})"},
             {"sample-retry.statuseffect",
              R"({"name":"sample-retry","animationConfig":"/sample-retry.animation"})"},
             {"sample-retry.animation", R"({"version":"malformed"})"},
             {"fallback.statuseffect",
              R"({"name":"reply-fallback","defaultDuration":5,"scripts":["fallback.lua"]})"},
             {"fallback.lua", R"LUA(
      function init()
        local function fallback()
          status.setStatusProperty("fallbackVisits", status.statusProperty("fallbackVisits", 0) + 1)
          return "fallback"
        end
        message.setHandler("handledNil", fallback)
        message.setHandler("onlyFallback", fallback)
      end
    )LUA"},
             {"probe-a.statuseffect",
              R"({"name":"probe-a","defaultDuration":5,"scripts":["probe.lua"],"animationConfig":"probe.animation"})"},
             {"probe-b.statuseffect",
              R"({"name":"probe-b","defaultDuration":5,"scripts":["probe.lua"],"animationConfig":"probe.animation"})"},
             {"probe.animation", R"({"lights":{"lamp":{}}})"},
             {"probe.lua", R"LUA(
      local function bump(key)
        local n = status.statusProperty(key, 0) + 1
        status.setStatusProperty(key, n)
        return n
      end
      function init()
        self.serial = bump("inits")
        effect.addStatModifierGroup({{stat="probePower", amount=1}})
        effect.setToolUsageSuppressed(self.serial <= 2)
        message.setHandler("broadcast", function()
          if bump("broadcastVisits") == 1 then return nil end
          return "second"
        end)
        message.setHandler("observe", function()
          status.setStatusProperty("source", effect.sourceEntity())
          status.setStatusProperty("duration", effect.duration())
        end)
        message.setHandler("mark", function()
          effect.expire()
          assert(status.uniqueStatusEffectActive(effect.name()))
        end)
        message.setHandler("remove", function()
          status.removeEphemeralEffect(effect.name())
          animator.setLightActive("lamp", false)
          status.setStatusProperty("removedInMessage", effect.name())
        end)
      end
      function update()
        bump("updates")
        if self.serial > 2 then return end
        local name = effect.name()
        status.setStatusProperty("winner", name)
        status.removeEphemeralEffect(name == "probe-a" and "probe-b" or "probe-a")
        status.removeEphemeralEffect(name)
        -- onExpire installed a new namesake. These callbacks still address
        -- the outgoing instance, not its new animator, metadata or stat groups.
        assert(status.uniqueStatusEffectActive(name) and effect.sourceEntity() == 11)
        effect.setDuration(123)
        effect.addStatModifierGroup({{stat="probePower", amount=100}})
        animator.setLightActive("lamp", false)
        status.setStatusProperty("returned", true)
      end
      function onExpire()
        local name = effect.name()
        assert(not status.uniqueStatusEffectActive(name))
        status.removeEphemeralEffect(name)
        bump("expirations")
        if self.serial <= 2 and name == status.statusProperty("winner") then
          status.addEphemeralEffect(name, 8, 77)
        end
      end
      function uninit()
        bump("uninits")
      end
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
        ASSERT_TRUE(variant) << variant.error().what();
        auto npc = (*npcs)->create_npc(std::move(*variant));
        ASSERT_TRUE(npc) << npc.error().what();
        (*npc)->set_position(Vec2F(100, 100));
        ASSERT_TRUE((*world)->add_entity(*npc));
        auto installed = (*npc)->eval_script(R"(
    status.addEphemeralEffect("reply-fallback")
    message.setHandler("handledNil", function() return nil end)
  )");
        if (!fixture.check(bool(installed), "install NPC and status handlers"))
            return;
        auto handled = (*world)->send_entity_message((*npc)->entity_id(), "handledNil");
        auto fallback = (*world)->send_entity_message((*npc)->entity_id(), "onlyFallback");
        if (!fixture.check(handled && fallback, "dispatch both local NPC messages"))
            return;
        auto first = handled->result();
        auto second = fallback->result();
        if (!fixture.check(first && *first && (**first).is_null() && second && *second &&
                               **second == Json("fallback") &&
                               (*npc)->status_controller().status_property("fallbackVisits") ==
                                   Json(1),
                           "handled nil stops dispatch; only an unhandled message visits the "
                           "status script"))
            return;
        Json config = JsonObject{{"stats", JsonObject{{"probePower", JsonObject{}}}},
                                 {"minimumLiquidStatusEffectPercentage", 1},
                                 {"appliesEnvironmentStatusEffects", false},
                                 {"appliesWeatherStatusEffects", false},
                                 {"environmentStatusEffectUpdateTimer", 100}};
        auto created = StatusController::create(**root, config);
        ASSERT_TRUE(created) << created.error().what();
        auto& status = **created;
        ASSERT_TRUE(status.init(**npc, (*npc)->movement_controller()));
        auto stop = make_scope_exit([&] { EXPECT_TRUE(status.uninit()); });
        ASSERT_TRUE(status.add_ephemeral_effects({{"probe-a", {}}, {"probe-b", {}}}, 11));
        ASSERT_TRUE(status.tool_usage_suppressed());
        auto broadcast = status.receive_message("broadcast", true);
        if (!fixture
                 .check(broadcast && *broadcast && std::holds_alternative<Json>(**broadcast) &&
                            std::get<Json>(**broadcast).is_null() &&
                            status.status_property("broadcastVisits") == Json(2),
                        "both effects run, but the first handled reply wins even when it is null"))
            return;
        ASSERT_TRUE(status.tick_master(1.0f));
        EXPECT_EQ(status.status_property("updates"), Json(1));
        EXPECT_EQ(status.status_property("returned"), Json(true));
        EXPECT_EQ(status.status_property("inits"), Json(3));
        EXPECT_EQ(status.status_property("expirations"), Json(2));
        EXPECT_EQ(status.status_property("uninits"), Json(2));
        EXPECT_EQ(status.stat("probePower"), 1.0f);
        EXPECT_FALSE(status.tool_usage_suppressed());
        auto name = status.status_property("winner").as<String>();
        ASSERT_TRUE(name) << name.error().what();
        auto summary = status.active_unique_status_effect_summary();
        ASSERT_EQ(summary.size(), 1u);
        EXPECT_EQ(summary.front().first, *name);
        EXPECT_EQ(summary.front().second, 1.0f);
        ASSERT_TRUE(status.add_ephemeral_effect({*name, 8},
                                                88));  // Equal duration must not steal the source.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("duration"), Json(8));
        EXPECT_EQ(status.status_property("source"), Json(77));
        ASSERT_TRUE(status.tick_master(2.0f));
        ASSERT_TRUE(status.add_ephemeral_effect({*name, {}}, 90));  // Default 5 < remaining 6.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("source"), Json(77));
        EXPECT_EQ(status.status_property("duration"), Json(6));
        ASSERT_TRUE(
            status.add_ephemeral_effect({*name, 7},
                                        91));  // Extends duration but not the historical peak.
        ASSERT_TRUE(status.receive_message("observe", true));
        EXPECT_EQ(status.status_property("source"), Json(91));
        DataStreamBuffer wire;
        ASSERT_TRUE(status.net_store(wire));
        ASSERT_TRUE(wire.seek(0));
        auto receiver = StatusController::create(**root, config);
        ASSERT_TRUE(receiver) << receiver.error().what();
        ASSERT_TRUE((*receiver)->init(**npc, (*npc)->movement_controller()));
        auto stopReceiver = make_scope_exit([&] { EXPECT_TRUE((*receiver)->uninit()); });
        ASSERT_TRUE((*receiver)->net_load(wire, {}));
        auto replicated = (*receiver)->active_unique_status_effect_summary();
        ASSERT_EQ(replicated.size(), 1u);
        EXPECT_EQ(replicated.front().second, 7.0f / 8.0f);
        List<LightSource> lightSources;
        if (!fixture.check(bool((*receiver)->append_light_sources(lightSources)),
                           "collect replicated effect lights"))
            return;
        fixture.check(lightSources.size() == 1, "replica emits only the surviving effect's light");

        ASSERT_TRUE(status.receive_message("mark", true));
        EXPECT_TRUE(status.unique_status_effect_active(
            *name));  // effect.expire schedules, it does not remove.
        ASSERT_TRUE(status.tick_master(0.5f));
        EXPECT_FALSE(status.unique_status_effect_active(*name));
        EXPECT_EQ(status.status_property("expirations"), Json(3));
        EXPECT_EQ(status.status_property("uninits"), Json(3));
        ASSERT_TRUE(status.add_ephemeral_effect({*name, {}}, {}));
        ASSERT_TRUE(status.receive_message("remove", true));
        EXPECT_EQ(status.status_property("removedInMessage"), Json(*name));
        EXPECT_EQ(status.status_property("expirations"), Json(4));
        EXPECT_EQ(status.status_property("uninits"), Json(4));
        EXPECT_EQ(status.stat("probePower"), 0.0f);
        EXPECT_TRUE(status.active_unique_status_effect_summary().empty());

        if (!fixture.check(bool(status.add_ephemeral_effect({*name, 0.0f})),
                           "add a zero-duration effect"))
            return;
        auto zero = status.active_unique_status_effect_summary();
        fixture
            .check(zero.size() == 1 && zero.front().first == *name && zero.front().second == 0.0f &&
                       status.unique_status_effect_active(*name) &&
                       status.status_property("expirations") == Json(4),
                   "a zero-duration effect remains named with zero progress until its expire tick");
        if (!fixture.check(bool(status.tick_master(0.5f)), "tick zero-duration effect"))
            return;
        fixture.check(!status.unique_status_effect_active(*name) &&
                          status.status_property("expirations") == Json(5),
                      "zero duration still expires through the normal callback on the next tick");

        auto consumableConfig =
            JsonObject{{"itemName", "status-block-test"},
                       {"rarity", "common"},
                       {"inventoryIcon", JsonArray{}},
                       {"blockingEffects", JsonArray{"absent-blocker", "reply-fallback"}},
                       {"effects", JsonArray{Json(JsonArray{"probe-a"})}},
                       {"emote", ""},
                       {"emitters", JsonArray{}}};
        auto unowned = ConsumableItem::create(**root, consumableConfig, "/",
                                              JsonObject{{"blockingEffects", JsonArray{}}});
        if (!fixture.check(bool(unowned), "create consumable without blocking effects"))
            return;
        fixture.check(!(*unowned)->fire_triggered(),
                      "an empty blocking set must not hide the missing owner error");
        auto consumable = ConsumableItem::create(**root, consumableConfig, "/", JsonObject{});
        if (!fixture.check(consumable && (*consumable)->init(**npc, ToolHand::Primary),
                           "equip a consumable on the fixture NPC"))
            return;
        auto unequip = make_scope_exit(
            [&] { fixture.check(bool((*consumable)->uninit()), "unequip the consumable"); });
        auto& npcStatus = (*npc)->status_controller();
        fixture.check(npcStatus.unique_status_effect_active("reply-fallback"),
                      "fixture holds a blocking effect");
        fixture.check((*consumable)->fire_triggered() &&
                          !npcStatus.unique_status_effect_active("probe-a"),
                      "the consumable does not apply its effect while a blocker is active");
        auto unblocked = npcStatus.remove_ephemeral_effect("reply-fallback");
        if (!fixture.check(unblocked && *unblocked, "remove the only matching blocker"))
            return;
        fixture.check((*consumable)->fire_triggered() &&
                          npcStatus.unique_status_effect_active("probe-a"),
                      "the same consumable applies its effect when no blocker matches");
        auto cleared = npcStatus.remove_ephemeral_effect("probe-a");
        fixture.check(cleared && *cleared, "remove the effect applied by the consumable");

        auto sampled =
            StatusController::create(**root, JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                        {"appliesEnvironmentStatusEffects", true},
                                                        {"appliesWeatherStatusEffects", false},
                                                        {"environmentStatusEffectUpdateTimer", 0}});
        if (!fixture.check(sampled && (*sampled)->init(**npc, (*npc)->movement_controller()),
                           "attach sampled status controller"))
            return;
        auto& controller = **sampled;
        auto stopSample = make_scope_exit(
            [&] { fixture.check(bool(controller.uninit()), "detach sampled status controller"); });
        auto sampleNames = [&](StringList names) -> std::expected<void, StarException> {
            auto parameters = std::make_shared<FloatingDungeonWorldParameters>();
            parameters->environmentStatusEffects = std::move(names);
            auto changed = (*world)->world_template()->set_world_parameters(std::move(parameters));
            if (!changed)
                return changed;
            return controller.tick_master(0.0f);
        };
        if (!fixture.check(bool(sampleNames({"sample-a", "sample-b"})) &&
                               controller.unique_status_effect_active("sample-b"),
                           "environment installs both names"))
            return;
        if (!fixture.check(bool(sampleNames({"sample-a", "sample-a"})) &&
                               !controller.unique_status_effect_active("sample-b"),
                           "duplicate names cannot mask removal of a different effect"))
            return;
        if (!fixture.check(bool(controller.add_ephemeral_effect({"sample-b", 10})),
                           "install independent temporary effect"))
            return;
        controller.set_applies_environment_status_effects(false);
        if (!fixture.check(controller.tick_master(0.0f) &&
                               !controller.unique_status_effect_active("sample-a") &&
                               controller.unique_status_effect_active("sample-b"),
                           "disabled environment only withdraws its own category"))
            return;
        controller.set_applies_environment_status_effects(true);
        if (!fixture.check(controller.tick_master(0.0f) &&
                               controller.unique_status_effect_active("sample-a"),
                           "restore environment"))
            return;
        if (!fixture.check(controller.add_persistent_effect("immunity",
                                                            StatModifier{
                                                                StatValueModifier{"statusImmunity",
                                                                                  1.0f}}) &&
                               controller.tick_master(0.0f) &&
                               !controller.unique_status_effect_active("sample-a"),
                           "immunity withdraws sampled category"))
            return;
        if (!fixture.check(bool(controller.clear_persistent_effects("immunity")),
                           "release immunity"))
            return;
        if (!fixture.check(!sampleNames({"sample-retry"}) &&
                               !controller.unique_status_effect_active("sample-retry"),
                           "malformed animator prevents category publication"))
            return;
        if (!fixture.check(File::write_file(String("{}"),
                                            File::relative_to(overlay, "sample-retry.animation")) &&
                               (*root)->hot_reload(),
                           "repair animation for identical next sample"))
            return;
        fixture.check(controller.tick_master(0.0f) &&
                          controller.unique_status_effect_active("sample-retry"),
                      "unchanged requested category retries failed application");
    });

const GameTestRegistration STATUS_GENERATION(
    "StatusControllerTest", "ExistingDefaultDurationSurvivesAssetReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "status-generation");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        ASSERT_TRUE(
            write_isolation_modules(overlay, {{"preload.config", "[]"},
                                              {"probe.statuseffect",
                                               R"({"name":"probe","defaultDuration":5})"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto status =
            StatusController::create(**root, JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                        {"appliesEnvironmentStatusEffects", false},
                                                        {"appliesWeatherStatusEffects", false}});
        ASSERT_TRUE(status) << status.error().what();
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", 1}));
        ASSERT_TRUE(
            write_isolation_modules(overlay, {{"probe.statuseffect",
                                               R"({"name":"probe","defaultDuration":9})"}}));
        ASSERT_TRUE((*root)->reload());
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", {}}));
        auto old = (*status)->disk_store();
        ASSERT_TRUE(old) << old.error().what();
        EXPECT_EQ(old->query("ephemeralEffects[0].duration"), Json(5));
        ASSERT_EQ((*status)->remove_ephemeral_effect("probe"), true);
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", {}}));
        auto current = (*status)->disk_store();
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_EQ(current->query("ephemeralEffects[0].duration"), Json(9));
        ASSERT_TRUE((*status)->add_persistent_effect("equipment", UniqueStatusEffect("probe")));
        ASSERT_TRUE((*status)->add_ephemeral_effect({"probe", 100}));
        EXPECT_EQ((*status)->remove_ephemeral_effect("probe"), false);
    });

const GameTestRegistration STATUS_METADATA_WIRE(
    "StatusControllerTest", "ReplicatesNamesOnlyForNegotiatedPeers", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create isolated status wire directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove status wire directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "status-wire");
        if (!fixture.check(bool(settings), "configure isolated status wire root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        if (!fixture.check(bool(write_isolation_modules(
                               overlay, {{"preload.config", "[]"},
                                         {"first.statuseffect",
                                          R"({"name":"wire-first","defaultDuration":4})"},
                                         {"second.statuseffect",
                                          R"({"name":"wire-added","defaultDuration":6})"}})),
                           "install two independently named status effects"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "load status wire root"))
            return;
        Json config = JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                 {"appliesEnvironmentStatusEffects", false},
                                 {"appliesWeatherStatusEffects", false}};
        auto const existing = NetCompatibilityRules(OPEN_PROTOCOL_VERSION);
        auto const negotiated = existing.with_status_effect_names(true);
        fixture.check(negotiated != existing && negotiated.version() == existing.version(),
                      "same-version transport rules distinguish recipients which negotiated names");
        for (auto rules : {negotiated, existing, NetCompatibilityRules(21u),
                           NetCompatibilityRules(LEGACY_VERSION).with_status_effect_names(true)}) {
            bool named = rules == negotiated;
            NetElementVersion clock;
            auto sender = StatusController::create(**root, config);
            auto receiver = StatusController::create(**root, config);
            if (!fixture.check(sender && receiver, "create sender and receiver status controllers"))
                return;
            (*sender)->init_net_version(std::cref(clock));
            (*receiver)->init_net_version(std::cref(clock));
            clock.increment();
            if (!fixture.check(bool((*sender)->add_ephemeral_effect({"wire-first", {}})),
                               "add the initial effect"))
                return;

            auto exchange = [&](std::optional<std::uint64_t> since, std::string_view nameOnWire) {
                DataStreamBuffer packet;
                packet.set_stream_compatibility_version(rules);
                if (since) {
                    auto written = (*sender)->write_net_delta(packet, *since, rules);
                    if (!fixture.check(written && *written,
                                       "serialize an incremental status update"))
                        return false;
                } else if (!fixture.check(bool((*sender)->net_store(packet, rules)),
                                          "serialize a full status update")) {
                    return false;
                }
                auto hasName = !std::ranges::search(packet.span(), nameOnWire).empty();
                fixture.check(hasName == named, "only negotiated records contain the name bytes");
                if (!fixture.check(bool(packet.seek(0)), "rewind status update"))
                    return false;
                auto loaded = since ? (*receiver)->read_net_delta(packet, 0.0f, rules)
                                    : (*receiver)->net_load(packet, rules);
                return fixture.check(loaded && packet.at_end() == true,
                                     "read the entire status update using the receiving rules");
            };

            if (!exchange({}, "wire-first"))
                return;
            auto full = (*receiver)->active_unique_status_effect_summary();
            String firstName = named ? String("wire-first") : String();
            fixture.check(full.size() == 1 && full.front() == std::pair(firstName, 1.0f) &&
                              (*receiver)->unique_status_effect_active("wire-first") == named &&
                              !(*receiver)->unique_status_effect_active(""),
                          "full status replication keeps timing; legacy records have no queryable "
                          "name");

            auto addedVersion = clock.increment();
            if (!fixture.check(bool((*sender)->add_ephemeral_effect({"wire-added", {}})),
                               "add another effect after the full snapshot"))
                return;
            if (!exchange(addedVersion, "wire-added"))
                return;
            auto added = (*receiver)->active_unique_status_effect_summary();
            String addedName = named ? String("wire-added") : String();
            fixture.check(added.size() == 2 &&
                              std::ranges::find(added, std::pair(addedName, 1.0f)) != added.end() &&
                              (*receiver)->any_unique_status_effect_active(
                                  {"unknown", "wire-added"}) == named &&
                              !(*receiver)->any_unique_status_effect_active({"unknown", ""}) &&
                              !(*receiver)->any_unique_status_effect_active({}),
                          "delta-added names take part in set membership without matching unknown "
                          "or empty names");

            auto replacementVersion = clock.increment();
            auto removed = (*sender)->remove_ephemeral_effect("wire-first");
            if (!fixture.check(removed && *removed &&
                                   (*sender)->add_ephemeral_effect({"wire-first", 0.0f}),
                               "remove and replace a namesake before sending a delta"))
                return;
            if (!exchange(replacementVersion, "wire-first"))
                return;
            auto replacement = (*receiver)->active_unique_status_effect_summary();
            fixture.check(replacement.size() == 2 &&
                              std::ranges::find(replacement, std::pair(firstName, 0.0f)) !=
                                  replacement.end() &&
                              std::ranges::find(replacement, std::pair(addedName, 1.0f)) !=
                                  replacement.end() &&
                              (*receiver)->unique_status_effect_active("wire-first") == named,
                          "same-name replacement carries the new record and zero progress without "
                          "removing the other effect");
        }
    });

TEST(VersionedJson, ValidatesEnvelopeVersions) {
    constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
    const Json overflow{std::uint64_t{MAX_VERSION} + 1};
    const Json payload{JsonObject{{"value", 7}}};
    const Json metadata{JsonObject{{"zero", 0}, {"max", MAX_VERSION}}};

    auto legacy = VersionedJson::from_json(JsonObject{{"id", Json()},
                                                      {"__id", "Legacy"},
                                                      {"version", Json()},
                                                      {"__version", 0},
                                                      {"__content", payload},
                                                      {"subVersions", Json()}});
    ASSERT_TRUE(legacy) << legacy.error().what();
    EXPECT_EQ(legacy->identifier, "Legacy");
    EXPECT_EQ(legacy->version, 0u);
    EXPECT_EQ(legacy->content, payload);
    EXPECT_TRUE(legacy->subVersions.empty());

    auto modern = VersionedJson::from_json(JsonObject{{"id", "Modern"},
                                                      {"__id", "Legacy"},
                                                      {"version", static_cast<double>(MAX_VERSION)},
                                                      {"__version", 0},
                                                      {"content", payload},
                                                      {"__content", JsonArray{}},
                                                      {"subVersions", metadata}});
    ASSERT_TRUE(modern) << modern.error().what();
    EXPECT_EQ(modern->to_json(), Json(JsonObject{{"id", "Modern"},
                                                 {"version", MAX_VERSION},
                                                 {"content", payload},
                                                 {"subVersions", metadata}}));

    for (auto const& invalid :
         {overflow, Json(std::ldexp(1.0, 32)), Json(-1), Json(1.5), Json("1")}) {
        SCOPED_TRACE(invalid.repr().value().utf8());
        EXPECT_FALSE(VersionedJson::from_json(
            JsonObject{{"id", "Modern"}, {"version", invalid}, {"content", payload}}));
        // The unused legacy field is still validated when a modern version is present.
        EXPECT_FALSE(VersionedJson::from_json(JsonObject{{"id", "Modern"},
                                                         {"version", 1},
                                                         {"__version", invalid},
                                                         {"content", payload}}));
        EXPECT_FALSE(VersionedJson::from_json(
            JsonObject{{"id", "Modern"},
                       {"version", 1},
                       {"content", payload},
                       {"subVersions", JsonObject{{"invalid", invalid}}}}));
    }
}

TEST(VersionedJson, ReadsBodyAndOptionalTrailer) {
    constexpr auto MAX_VERSION = std::numeric_limits<VersionNumber>::max();
    const Json content{JsonObject{{"value", 7}}};
    const VersionedJson embedded{"Wire",
                                 0,
                                 JsonObject{{"value", 7},
                                            {"subVersions",
                                             JsonObject{{"shared", 0}, {"body", 2}}}},
                                 {}};
    DataStreamBuffer wire;
    ASSERT_TRUE(wire.write(embedded));
    auto const bodySize = wire.size();
    ASSERT_TRUE(wire.write(VersionNumber{1}));
    ASSERT_TRUE(
        wire.write(JsonObject{{"subVersions", JsonObject{{"shared", MAX_VERSION}, {"tail", 0}}}}));

    ASSERT_TRUE(wire.seek(0));
    auto body = wire.read<VersionedJson>();
    ASSERT_TRUE(body) << body.error().what();
    EXPECT_EQ(wire.pos(), bodySize);
    EXPECT_EQ(body->content, content);
    EXPECT_EQ(body->subVersions.size(), 2u);
    EXPECT_EQ(body->subVersions.value("shared"), 0u);
    EXPECT_EQ(body->subVersions.value("body"), 2u);

    ASSERT_TRUE(wire.seek(0));
    auto full = VersionedJson::read_record(wire);
    ASSERT_TRUE(full) << full.error().what();
    EXPECT_EQ(full->to_json(),
              Json(JsonObject{{"id", "Wire"},
                              {"version", 0},
                              {"content", content},
                              {"subVersions",
                               JsonObject{{"shared", MAX_VERSION}, {"body", 2}, {"tail", 0}}}}));
    EXPECT_EQ(wire.at_end(), true);

    ASSERT_TRUE(wire.resize(bodySize));
    ASSERT_TRUE(wire.seek(0));
    auto absent = VersionedJson::read_record(wire);
    ASSERT_TRUE(absent) << absent.error().what();
    EXPECT_EQ(absent->to_json(), body->to_json());

    // Some old files have only part of the optional trailer discriminator.
    ASSERT_TRUE(wire.write(std::uint8_t{1}));
    ASSERT_TRUE(wire.seek(0));
    auto partial = VersionedJson::read_record(wire);
    ASSERT_TRUE(partial) << partial.error().what();
    EXPECT_EQ(partial->to_json(), body->to_json());

    wire.clear();
    const VersionedJson legacyNull{"Wire",
                                   0,
                                   JsonObject{{"value", 7}, {"subVersions", Json()}},
                                   {}};
    ASSERT_TRUE(wire.write(legacyNull));
    ASSERT_TRUE(wire.write(VersionNumber{2}));  // Unknown optional trailer format.
    ASSERT_TRUE(wire.seek(0));
    auto unknown = VersionedJson::read_record(wire);
    ASSERT_TRUE(unknown) << unknown.error().what();
    EXPECT_EQ(unknown->content, content);
    EXPECT_TRUE(unknown->subVersions.empty());

    wire.clear();
    ASSERT_TRUE(full->write_record(wire));
    ASSERT_TRUE(wire.seek(0));
    auto roundTrip = VersionedJson::read_record(wire);
    ASSERT_TRUE(roundTrip) << roundTrip.error().what();
    EXPECT_EQ(roundTrip->to_json(), full->to_json());
    EXPECT_EQ(wire.at_end(), true);
}

TEST(VersionedJson, RejectsInvalidTrailerAndEmbeddedVersions) {
    const Json overflow{std::uint64_t{std::numeric_limits<VersionNumber>::max()} + 1};
    const VersionedJson body{"Wire", 0, JsonObject{}, {}};
    for (auto const& trailer : {JsonObject{}, JsonObject{{"subVersions", Json()}},
                                JsonObject{{"subVersions", JsonArray{}}},
                                JsonObject{{"subVersions", JsonObject{{"invalid", overflow}}}}}) {
        DataStreamBuffer wire;
        ASSERT_TRUE(wire.write(body));
        ASSERT_TRUE(wire.write(VersionNumber{1}));
        ASSERT_TRUE(wire.write(trailer));
        ASSERT_TRUE(wire.seek(0));
        EXPECT_FALSE(VersionedJson::read_record(wire));
    }

    DataStreamBuffer wire;
    const VersionedJson embedded{"Wire",
                                 0,
                                 JsonObject{{"subVersions", JsonObject{{"shared", overflow}}}},
                                 {}};
    ASSERT_TRUE(wire.write(embedded));
    ASSERT_TRUE(wire.write(VersionNumber{1}));
    ASSERT_TRUE(wire.write(JsonObject{{"subVersions", JsonObject{{"shared", 1}}}}));
    ASSERT_TRUE(wire.seek(0));
    EXPECT_FALSE(VersionedJson::read_record(wire));
}

std::expected<std::unique_ptr<Root>, StarException>
make_versioning_test_root(GameTest& fixture, String const& directory,
                          std::initializer_list<std::pair<String, String>> definitions) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "versioning");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto made = File::create_directory(File::relative_to(overlay, "versioning")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto written = write_isolation_modules(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_isolation_modules(overlay, definitions); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration VERSIONING_VERSION_BOUNDS(
    "VersioningDatabase", "ValidatesConfigurationAndFilenameVersions", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root =
            make_versioning_test_root(fixture, *directory,
                                      {{"versioning.config", R"({"Edge":4294967295,"Zero":0})"},
                                       {"versioning/subVersioning.config",
                                        R"({"Edge":{"steps":4294967295,"none":0}})"},
                                       {"versioning/Edge_0_4294967295.lua",
                                        "function update(s) return s .. 'main' end"},
                                       {"versioning/Edge_4294967295_steps_0_4294967295.lua",
                                        "function update(s) return s .. 'sub' end"}});
        ASSERT_TRUE(root) << root.error().what();
        {
            auto database = (*root)->content().get<VersioningDatabase>();
            ASSERT_TRUE(database) << database.error().what();
            auto zero = (*database)->make_current_versioned_json("Zero", Json(""));
            ASSERT_TRUE(zero) << zero.error().what();
            EXPECT_EQ(zero->version, 0u);
            auto edge = (*database)->update_versioned_json({"Edge", 0, "", {}});
            ASSERT_TRUE(edge) << edge.error().what();
            const auto maxVersion = std::numeric_limits<VersionNumber>::max();
            EXPECT_EQ(edge->version, maxVersion);
            EXPECT_EQ(edge->subVersions.value("steps"), maxVersion);
            EXPECT_EQ(edge->content, Json("mainsub"));
            auto current = (*database)->make_current_versioned_json("Edge", Json(""));
            ASSERT_TRUE(current) << current.error().what();
            EXPECT_EQ(current->subVersions.size(), 2u);
            EXPECT_EQ(current->subVersions.value("none"), 0u);
        }

        auto expectOverflow = [&](String const& relativePath, String const& source) {
            SCOPED_TRACE(relativePath.utf8());
            auto path = File::relative_to(*directory, "assets/" + relativePath);
            ASSERT_TRUE(File::write_file(source, path));
            auto rejected = (*root)->reload();
            ASSERT_FALSE(rejected);
            ASSERT_TRUE((*root)->content().get<VersioningDatabase>());
            auto message = std::string_view(rejected.error().what());
            EXPECT_TRUE(message.contains(relativePath.utf8())) << message;
            EXPECT_TRUE(message.contains("4294967296")) << message;
        };
        for (auto const& filename :
             StringList{"versioning/Edge_4294967296_1.lua", "versioning/Edge_0_4294967296.lua",
                        "versioning/Edge_4294967296_steps_0_1.lua",
                        "versioning/Edge_0_steps_4294967296_1.lua",
                        "versioning/Edge_0_steps_0_4294967296.lua"}) {
            expectOverflow(filename, "function update(s) return s end");
            ASSERT_TRUE(File::remove(File::relative_to(*directory, "assets/" + filename)));
        }
        expectOverflow("versioning/subVersioning.config", R"({"Edge":{"steps":4294967296}})");
        ASSERT_TRUE(File::write_file(String("{}"),
                                     File::relative_to(*directory,
                                                       "assets/versioning/subVersioning.config")));
        expectOverflow("versioning.config", R"({"Edge":4294967296})");
    });

const GameTestRegistration VERSIONING_MIGRATIONS(
    "VersioningDatabase", "RunsLuaAtEachReachedVersion", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_versioning_test_root(
            fixture, *directory,
            {// No migration may require a usable celestial catalog until the Lua call.
             {"celestial.config", "{}"},
             {"versioning.config", R"({"Chain":2,"OnlySub":4,"Gap":2,"MainGap":2,"Celestial":1})"},
             {"versioning/subVersioning.config",
              R"({"Chain":{"steps":3},"OnlySub":{"steps":1},"Gap":{"steps":3}})"},
             {"versioning/Chain_0_steps_0_1.lua", "function update(s) return s .. 'a' end"},
             {"versioning/Chain_0_1.lua", "function update(s) return s .. 'b' end"},
             {"versioning/Chain_0_2.lua",
              "function update(s) error('skipped ordered main edge') end"},
             {"versioning/Chain_1_steps_1_2.lua", "function update(s) return s .. 'c' end"},
             {"versioning/Chain_1_2.lua", "function update(s) return s .. 'd' end"},
             {"versioning/Chain_2_steps_2_3.lua", "function update(s) return s .. 'e' end"},
             {"versioning/OnlySub_4_steps_0_1.lua", "function update(s) return s .. 'only' end"},
             {"versioning/OnlySub_4_steps_0_2.lua",
              "function update(s) error('skipped ordered sub edge') end"},
             {"versioning/Gap_2_steps_0_1.lua", "function update(s) return s .. 'partial' end"},
             {"versioning/Gap_2_steps_2_3.lua", "function update(s) error('unreachable') end"},
             {"versioning/MainGap_0_1.lua", "function update(s) return s .. 'partial' end"},
             {"versioning/Celestial_0_1.lua", R"(
      function update(s)
        assert(type(celestial.parameters) == 'function')
        local ok, err = pcall(celestial.parameters, '1:2:3')
        assert(not ok, 'invalid celestial catalog unexpectedly accepted')
        return tostring(err)
      end
    )"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<VersioningDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& versions = **database;
        VersionedJson old{"Chain", 0, "", {{"removed-mod", 17}}};
        auto updated = versions.update_versioned_json(old);
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_EQ(updated->content, Json("abcde"));
        EXPECT_EQ(updated->version, 2u);
        EXPECT_EQ(updated->subVersions.value("steps"), 3u);
        EXPECT_EQ(updated->subVersions.value("removed-mod"), 17u);
        EXPECT_EQ(versions.versioned_json_current(*updated), true);

        VersionedJson onlySub{"OnlySub", 4, "", {}};
        EXPECT_EQ(versions.versioned_json_current(onlySub), false);
        EXPECT_EQ(versions.load_versioned_json(onlySub, "OnlySub"), Json("only"));
        onlySub.subVersions["steps"] = 5;
        EXPECT_FALSE(versions.update_versioned_json(
            onlySub));  // Do not silently downgrade a known sub-version.
        VersionedJson gap{"Gap", 2, "", {}};
        auto broken = versions.update_versioned_json(gap);
        ASSERT_FALSE(broken);
        EXPECT_NE(std::string_view(broken.error().what())
                      .find("requires sub identifier 'steps' version 3, reached 1"),
                  std::string_view::npos);
        EXPECT_FALSE(versions.load_versioned_json(gap, "Gap"));
        EXPECT_FALSE(versions.update_versioned_json({"MainGap", 0, "", {}}));
        auto celestial = versions.load_versioned_json({"Celestial", 0, "", {}}, "Celestial");
        ASSERT_TRUE(celestial) << celestial.error().what();
        auto message = celestial->as<String>();
        ASSERT_TRUE(message) << message.error().what();
        EXPECT_EQ(message->contains("celestial.config"), true) << message->utf8();
    });

const GameTestRegistration VERSIONING_MIGRATION_SCOPE(
    "VersioningDatabase", "IsolatesNestedLuaContextsAndKeepsMigrationFlagSticky",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = make_versioning_test_root(fixture, *directory,
                                              {{"versioning.config",
                                                R"({"Outer":2,"Nested":1,"Failure":2,"Probe":1})"},
                                               {"versioning/subVersioning.config", "{}"},
                                               {"versioning/Outer_0_1.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil)
        migrationContext = "outer"
        math.versioningOuterAsset = root.assetJson
        math.versioningOuterLog = sb.logInfo
        math.versioningOuterCelestial = celestial.parameters
        math.versioningOuterLoad = versioning.loadVersionedJson
        math.assertRetiredVersioningCallback = function(callback, ...)
          assert(type(callback) == "function")
          local ok, err = pcall(callback, ...)
          assert(not ok and tostring(err):find("Lua callback scope is retired", 1, true),
            tostring(err))
        end
        root.assetJson = false
        sb.logInfo = false
        local nested = versioning.loadVersionedJson("nested.bin")
        assert(migrationContext == "outer" and root.assetJson == false and sb.logInfo == false)
        math.assertRetiredVersioningCallback(math.versioningNestedAsset, "/versioning.config")
        return s .. ":" .. nested
      end
    )LUA"},
                                               {"versioning/Nested_0_1.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil)
        migrationContext = "nested"
        assert(root.assetJson("/versioning.config").Nested == 1)
        assert(math.versioningOuterAsset("/versioning.config").Outer == 2)
        math.versioningNestedAsset = root.assetJson
        return s .. "-migrated"
      end
    )LUA"},
                                               {"versioning/Outer_1_2.lua", R"LUA(
      function update(s)
        assert(migrationContext == nil and type(sb.logInfo) == "function")
        assert(root.assetJson("/versioning.config").Outer == 2)
        assert(math.versioningOuterAsset("/versioning.config").Outer == 2)
        return s .. ":finish"
      end
    )LUA"},
                                               {"versioning/Failure_0_1.lua", R"LUA(
      function update(s)
        math.versioningFailedAsset = root.assetJson
        return s .. "-partial"
      end
    )LUA"},
                                               {"versioning/Failure_1_2.lua", R"LUA(
      function update(s)
        error("intentional migration failure")
      end
    )LUA"},
                                               {"versioning/Probe_0_1.lua", R"LUA(
      function update(s)
        local retired = math.assertRetiredVersioningCallback
        retired(math.versioningOuterAsset, "/versioning.config")
        retired(math.versioningOuterLog, "retired logger")
        retired(math.versioningOuterCelestial, "1:2:3")
        retired(math.versioningOuterLoad, "nested.bin")
        retired(math.versioningFailedAsset, "/versioning.config")
        math.assertRetiredVersioningCallback = nil
        math.versioningOuterAsset, math.versioningOuterLog = nil, nil
        math.versioningOuterCelestial, math.versioningOuterLoad = nil, nil
        math.versioningFailedAsset, math.versioningNestedAsset = nil, nil
        return s
      end
    )LUA"}});
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<VersioningDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& versions = **database;
        auto nested = VersionedJson::write_file({"Nested", 0, "nested", {}},
                                                (*root)->to_storage_path("nested.bin"));
        ASSERT_TRUE(nested) << nested.error().what();

        bool migrationUsed = false;
        const VersionedJson current{"Outer", 2, "current", {{"removed-mod", 17}}};
        auto unchanged = versions.update_versioned_json(current);
        ASSERT_TRUE(unchanged) << unchanged.error().what();
        EXPECT_EQ(unchanged->to_json(), current.to_json());
        auto loadOuter = [&](VersionedJson const& input) {
            return versions.load_versioned_json(input, "Outer", std::nullopt,
                                                std::ref(migrationUsed));
        };
        EXPECT_EQ(loadOuter(current), Json("current"));
        EXPECT_FALSE(migrationUsed);
        EXPECT_FALSE(
            versions.load_versioned_json(current, "Wrong", std::nullopt, std::ref(migrationUsed)));
        EXPECT_FALSE(migrationUsed);

        const VersionedJson failure{"Failure", 0, "", {}};
        auto loadFailure = [&] {
            auto failed = versions.load_versioned_json(failure, "Failure", std::nullopt,
                                                       std::ref(migrationUsed));
            ASSERT_FALSE(failed);
            EXPECT_TRUE(
                std::string_view(failed.error().what()).contains("intentional migration failure"))
                << failed.error().what();
        };
        loadFailure();
        EXPECT_FALSE(migrationUsed);

        auto loaded = loadOuter({"Outer", 0, "outer", {}});
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_EQ(*loaded, Json("outer:nested-migrated:finish"));
        EXPECT_TRUE(migrationUsed);
        EXPECT_EQ(loadOuter(current), Json("current"));
        EXPECT_TRUE(migrationUsed);
        loadFailure();
        EXPECT_TRUE(migrationUsed);

        auto probe = versions.load_versioned_json({"Probe", 0, "retired", {}}, "Probe");
        ASSERT_TRUE(probe) << probe.error().what();
        EXPECT_EQ(*probe, Json("retired"));
    });

const GameTestRegistration
    QUEST_TEMPLATE_ITEM_BOUNDARIES("RootTest", "QuestTemplateItemBoundaries", [](GameTest& test) {
        for (auto const& config : {Json(JsonObject{{"id", "borrowed-quest"}}),
                                   Json(JsonObject{{"id", "borrowed-quest"},
                                                   {"rewards", Json()},
                                                   {"requiredItems", Json()},
                                                   {"parameters", Json()},
                                                   {"scriptConfig", Json()},
                                                   {"requiredShipLevel", Json()},
                                                   {"updateDelta", Json()}})}) {
            auto quest = QuestTemplate::create(config);
            if (!test.check(quest.has_value(), "accept omitted and nullable fields"))
                return;
            auto const& entry = **quest;
            test.check(entry.rewards.empty() && entry.requiredItems.empty() &&
                           entry.parameterExamples.empty() && entry.moneyRange == Vec2U(0, 0) &&
                           entry.rewardParameters.empty() && entry.prerequisiteQuests.empty() &&
                           entry.scriptConfig == Json(JsonObject{}) && !entry.requiredShipLevel &&
                           entry.updateDelta == 10u,
                       "legacy template defaults");
        }
        auto config = Json::parse_json(R"JSON({
    "id": "borrowed-quest",
    "parameters": {
      "absent": {"type": "item"},
      "null": {"type": "item", "example": null},
      "value": {"type": "item", "example": {"name": "money", "count": 3}}
    },
    "scriptConfig": {"probe": {"source": "shared"}},
    "moneyRange": [3, 8],
    "rewardParameters": ["reward"],
    "prerequisites": ["prerequisite"],
    "requiredShipLevel": 0,
    "updateDelta": 0,
    "rewards": [[], ["money", ["torch", 2, {"colorIndex": 4}]]],
    "requiredItems": [null, {"name": "money", "count": 5}]
  })JSON");
        if (!test.check(config.has_value(), "parse template with examples"))
            return;
        auto quest = QuestTemplate::create(*config);
        if (!test.check(quest.has_value(), "load item-bearing template"))
            return;
        auto const& entry = **quest;
        auto const& examples = entry.parameterExamples;
        auto nullExample = examples.find_ref("null");
        auto valueExample = examples.find_ref("value");
        test.check(!examples.contains("absent") && nullExample &&
                       nullExample->get().type == "item" && nullExample->get().example.is_null(),
                   "distinguish omitted and explicit null examples");
        test.check(valueExample && valueExample->get().type == "item" &&
                       valueExample->get().example.get<std::uint64_t>("count") == 3u,
                   "retain typed item example");
        test.check(entry.scriptConfig.query("probe.source") == Json("shared"),
                   "script config keeps nested fields");
        test.check(entry.moneyRange == Vec2U(3, 8) &&
                       entry.rewardParameters == List<String>{"reward"} &&
                       entry.prerequisiteQuests == List<String>{"prerequisite"} &&
                       entry.requiredShipLevel == 0u && entry.updateDelta == 0u,
                   "accept explicit zero and nonempty requirements");
        test.check(entry.rewards.size() == 2 && entry.rewards[0].empty() &&
                       entry.rewards[1].size() == 2 && entry.rewards[1][0].name() == "money" &&
                       entry.rewards[1][1].name() == "torch" && entry.rewards[1][1].count() == 2 &&
                       entry.rewards[1][1].parameters().get<std::int64_t>("colorIndex") == 4,
                   "preserve empty option, item order, counts and item parameters");
        test.check(entry.requiredItems.size() == 2 && entry.requiredItems[0].is_null() &&
                       entry.requiredItems[1].count() == 5,
                   "retain null and nonempty required items");
        for (auto const& fields :
             {JsonObject{{"rewards", false}}, JsonObject{{"rewards", JsonArray{Json()}}},
              JsonObject{{"rewards", JsonArray{JsonArray{false}}}},
              JsonObject{{"requiredItems", false}}, JsonObject{{"requiredItems", JsonArray{false}}},
              JsonObject{{"parameters", false}}, JsonObject{{"moneyRange", Json()}},
              JsonObject{{"rewardParameters", Json()}}, JsonObject{{"prerequisites", Json()}},
              JsonObject{{"scriptConfig", false}}}) {
            auto invalid = Json(fields).set("id", "borrowed-quest");
            test.check(invalid && !QuestTemplate::create(*invalid),
                       "reject malformed field or explicit null list");
        }

        // Even a parameter without an example must validate before later fields.
        auto invalidType =
            QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                             {"parameters", JsonObject{{"unused", JsonObject{}}}},
                                             {"moneyRange", Json()}});
        test.check(!invalidType && std::string_view(invalidType.error().what())
                                       .contains("No such key in Json::get(\"type\")"),
                   "validate the type of a parameter without an example before moneyRange");

        auto maximum = std::numeric_limits<unsigned>::max();
        auto bounded = QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                                        {"requiredShipLevel", maximum},
                                                        {"updateDelta", maximum}});
        test.check(bounded && (*bounded)->requiredShipLevel == maximum &&
                       (*bounded)->updateDelta == maximum,
                   "accept largest representable level and delta");
        for (String const& key : {String("requiredShipLevel"), String("updateDelta")}) {
            for (auto const& value : {Json(-1), Json(std::uint64_t(maximum) + 1)}) {
                auto outOfRange =
                    QuestTemplate::create(JsonObject{{"id", "borrowed-quest"}, {key, value}});
                test.check(!outOfRange &&
                               std::string_view(outOfRange.error().what()).contains(key.utf8()),
                           "reject rather than wrap out-of-range unsigned fields");
            }
        }
    });

const GameTestRegistration QUEST_TEMPLATE_CATALOG_BOUNDARIES(
    "RootTest", "QuestTemplateCatalogBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(directory.has_value(), "allocate private template catalog"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove catalog fixture"); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "quest-template-catalog");
        if (!fixture.check(settings.has_value(), "prepare isolated template settings"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {overlay};
        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"preload.config", "[]"},
                                {"catalog-probe.questtemplate",
                                 R"({"id":"catalog-probe","scriptConfig":{"value":1}})"}})),
                           "write first template generation"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(root.has_value(), "create isolated Root"))
            return;
        auto catalog = (*root)->content().get<QuestTemplateDatabase>();
        if (!fixture.check(catalog.has_value(), "load first template catalog"))
            return;

        auto owned = (*catalog)->quest_template("catalog-probe");
        auto borrowed = (*catalog)->find_quest_template("catalog-probe");
        if (!fixture.check(owned && *owned && borrowed && *borrowed,
                           "both lookup modes find published template"))
            return;

        class LookupLogSink : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (message != "No quest template found for id 'missing-catalog-probe'")
                    return {};
                if (level != LogLevel::Error)
                    return std::unexpected(StarException("Unexpected missing-template log level"));
                ++misses;
                if (fail)
                    return std::unexpected(StarException("Quest template sink failed"));
                return {};
            }

            unsigned misses = 0;
            bool fail = false;
        };
        auto sink = std::make_shared<LookupLogSink>();
        sink->set_level(LogLevel::Error);
        (*root)->logger().add_sink(sink);
        auto missingOwned = (*catalog)->quest_template("missing-catalog-probe");
        fixture.check(missingOwned && !*missingOwned && sink->misses == 1,
                      "owning miss logs once and returns null");
        auto missingBorrowed = (*catalog)->find_quest_template("missing-catalog-probe");
        fixture.check(missingBorrowed && !*missingBorrowed && sink->misses == 2,
                      "borrowed miss logs once and returns empty");
        sink->fail = true;
        fixture.check(!(*catalog)->quest_template("missing-catalog-probe"),
                      "owning lookup propagates logger failure");
        fixture.check(!(*catalog)->find_quest_template("missing-catalog-probe") &&
                          sink->misses == 4,
                      "borrowed lookup propagates logger failure without retry");

        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"catalog-probe.questtemplate",
                                 R"({"id":"catalog-probe","scriptConfig":{"value":2}})"}})) &&
                               bool((*root)->reload()),
                           "publish second generation"))
            return;
        auto reloaded = (*root)->content().get<QuestTemplateDatabase>();
        if (!fixture.check(reloaded.has_value(), "load second template catalog"))
            return;
        auto current = (*reloaded)->find_quest_template("catalog-probe");
        fixture.check(current && *current &&
                          current->value().get().scriptConfig.get<std::uint64_t>("value") == 2u &&
                          borrowed->value().get().scriptConfig.get<std::uint64_t>("value") == 1u,
                      "each live catalog exposes its own template generation");
        borrowed->reset();
        catalog->reset();
        fixture.check((*owned)->scriptConfig.get<std::uint64_t>("value") == 1u,
                      "owned template outlives released catalog");

        auto overflow = static_cast<std::uint64_t>(std::numeric_limits<unsigned>::max()) + 1;
        if (!fixture.check(bool(write_isolation_modules(
                               overlay,
                               {{"catalog-probe.questtemplate",
                                 String(Star::format(R"({{"id":"catalog-probe","updateDelta":{}}})",
                                                     overflow))}})),
                           "write malformed catalog generation"))
            return;
        auto invalid = (*root)->reload();
        EXPECT_EQ((*root)->content().get<QuestTemplateDatabase>(), *reloaded);
        if (!fixture.check(!invalid, "reject catalog with unrepresentable update interval"))
            return;
        auto const& summary = invalid.error().diagnostic_summary();
        fixture.check(summary->asset == "/catalog-probe.questtemplate" &&
                          summary->operation == "Loading quest template" &&
                          std::string_view(invalid.error().what()).contains("updateDelta"),
                      "numeric failure identifies the template asset, operation and field");
    });

const GameTestRegistration
    BUSH_SHAPE_BOUNDARIES("RootTest", "BushShapeBoundaries", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "bush-shapes");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(
            overlay,
            {{"borrowed-no-mods.bush",
              R"JSON({"name":"borrowed-no-mods","shapes":[{"base":"base.png"}]})JSON"},
             {"borrowed-mods.bush", R"JSON({"name":"borrowed-mods","shapes":[
      {"base":"first.png","mods":{"flower":["red.png","blue.png"]}},
      {"base":"second.png","mods":{}}
    ]})JSON"},
             {"borrowed-null-mods.bush",
              R"JSON({"name":"borrowed-null-mods","shapes":[{"base":"base.png","mods":null}]})JSON"},
             {"borrowed-null-selection.bush",
              R"JSON({"name":"borrowed-null-selection","shapes":[{"base":"base.png","mods":{"flower":null}}]})JSON"},
             {"borrowed-invalid-base.bush",
              R"JSON({"name":"borrowed-invalid-base","shapes":[{"mods":{}}]})JSON"},
             {"borrowed-null-shape.bush",
              R"JSON({"name":"borrowed-null-shape","shapes":[null]})JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<PlantDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        for (auto const& name : {"borrowed-no-mods", "borrowed-null-mods"}) {
            auto variant =
                (*database)->build_bush_variant(String(std::string_view(name)), 12.0f, "", 24.0f);
            ASSERT_TRUE(variant) << variant.error().what();
            ASSERT_EQ(variant->shapes.size(), 1u);
            EXPECT_EQ(variant->shapes[0].image, "base.png");
            EXPECT_TRUE(variant->shapes[0].mods.empty());
            EXPECT_EQ(variant->baseHueShift, 12.0f);
            EXPECT_EQ(variant->modHueShift, 24.0f);
            EXPECT_FALSE((*database)->build_bush_variant(String(std::string_view(name)), 0.0f,
                                                         "flower", 0.0f));
        }
        auto variant = (*database)->build_bush_variant("borrowed-mods", 12.0f, "flower", 24.0f);
        ASSERT_TRUE(variant) << variant.error().what();
        ASSERT_EQ(variant->shapes.size(), 2u);
        EXPECT_EQ(variant->shapes[0].image, "first.png");
        EXPECT_EQ(variant->shapes[0].mods, (StringList{"red.png", "blue.png"}));
        EXPECT_EQ(variant->shapes[1].image, "second.png");
        EXPECT_TRUE(variant->shapes[1].mods.empty());
        for (auto const& name :
             {"borrowed-null-selection", "borrowed-invalid-base", "borrowed-null-shape"})
            EXPECT_FALSE((*database)->build_bush_variant(String(std::string_view(name)), 0.0f,
                                                         "flower", 0.0f));
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto store = variant->to_json();
        ASSERT_TRUE(store) << store.error().what();
        EXPECT_EQ(store->get<String>("bushName"), String("borrowed-mods"));
        EXPECT_EQ(store->get<String>("modName"), String("flower"));
        auto restored = BushVariant::create(**assets, *store);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->to_json(), *store);
    });

const GameTestRegistration PLANT_CATALOG_VARIANTS(
    "PlantCatalogTest", "TreeIdentityLegacyFlagsAndDuplicatePriority", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "plant-catalog");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "catalog-a")));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "catalog-b")));
        ASSERT_TRUE(
            write_isolation_modules(overlay, {
                                                 {"catalog-a/duplicate.modularstem", R"JSON({
      "name":"catalog-probe","shape":"catalog-probe","ephemeral":true,"allowsBlockPlacement":false,
      "avianDescription":"First fixture", "health":5, "dropConfig":{"catalogKind":"stem"},
      "base":{"base":{"image":"/catalog-stem.png","attachment":{"bx":0,"by":0,"x":0,"y":8}}},
      "middle":{},"middleMinSize":0,"middleMaxSize":0
    })JSON"},
                                                 {"catalog-b/duplicate.modularstem", R"JSON({
      "name":"catalog-probe","shape":"catalog-probe","ephemeral":true,"allowsBlockPlacement":false,
      "avianDescription":"Second fixture", "health":5, "dropConfig":{"catalogKind":"stem"},
      "base":{"base":{"image":"/catalog-stem.png","attachment":{"bx":0,"by":0,"x":0,"y":8}}},
      "middle":{},"middleMinSize":0,"middleMaxSize":0
    })JSON"},
                                                 {"catalog-reverse.modularstem", R"JSON({
      "name":"catalog-reverse","shape":"catalog-probe","ephemeral":false,"allowsBlockPlacement":true
    })JSON"},
                                                 {"catalog-fixture.modularfoliage", R"JSON({
      "name":"catalog-leaf","shape":"catalog-probe","dropConfig":{"catalogKind":"foliage"}
    })JSON"},
                                                 {"catalog-fixture.grass", R"JSON({
      "name":"catalog-grass","images":["first.png","second.png"],"description":"Catalog grass","ephemeral":false
    })JSON"},
                                             }));
        Image image(TILE_PIXELS, TILE_PIXELS, PixelFormat::RGBA32);
        for (unsigned y = 0; y < TILE_PIXELS; ++y)
            for (unsigned x = 0; x < TILE_PIXELS; ++x)
                ASSERT_TRUE(image.set(x, y, Vec4B(120, 80, 40, 255)));
        Buffer png;
        ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "catalog-stem.png")));

        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto scanned = (*assets)->scan_extension("modularstem");
        ASSERT_TRUE(scanned) << scanned.error().what();
        auto const& scanOrder = scanned->get();
        auto isDuplicate = [](CaseInsensitiveString const& asset) {
            return asset.string() == "/catalog-a/duplicate.modularstem" ||
                   asset.string() == "/catalog-b/duplicate.modularstem";
        };
        ASSERT_EQ(std::ranges::count_if(scanOrder, isDuplicate), 2);
        auto first = std::ranges::find_if(scanOrder, isDuplicate);
        ASSERT_TRUE(first != scanOrder.end());
        auto firstSettings = (*assets)->json(first->string());
        ASSERT_TRUE(firstSettings) << firstSettings.error().what();
        auto firstObject = firstSettings->object_ptr();
        ASSERT_TRUE(firstObject) << firstObject.error().what();

        auto database = (*root)->content().get<PlantDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& catalog = **database;
        auto winningDirectory = AssetPath::directory(first->string());
        EXPECT_EQ(catalog.tree_stem_directory("catalog-probe"), winningDirectory);
        EXPECT_EQ(catalog.tree_stem_shape("catalog-probe"), String("catalog-probe"));
        EXPECT_EQ(catalog.tree_foliage_shape("catalog-leaf"), String("catalog-probe"));
        auto listedConfig = catalog.tree_stem_config("catalog-probe");
        ASSERT_TRUE(listedConfig) << listedConfig.error().what();
        EXPECT_EQ(listedConfig->get("config"), *firstSettings);
        EXPECT_EQ(listedConfig->get<String>("path"), winningDirectory);

        auto leafless = catalog.build_tree_variant("catalog-probe", 12.0f);
        ASSERT_TRUE(leafless) << leafless.error().what();
        auto leafy = catalog.build_tree_variant("catalog-probe", 12.0f, "catalog-leaf", -6.0f);
        ASSERT_TRUE(leafy) << leafy.error().what();
        EXPECT_EQ(leafless->stemName, "catalog-probe");
        EXPECT_EQ(leafless->stemDirectory, winningDirectory);
        EXPECT_EQ(leafless->stemSettings.object_ptr(), *firstObject);
        auto avian = firstSettings->get("avianDescription");
        ASSERT_TRUE(avian) << avian.error().what();
        EXPECT_EQ(leafless->descriptions.get("avianDescription"), *avian);
        EXPECT_EQ(leafless->descriptions.get<String>("description"), String("catalog-probe"));
        EXPECT_EQ(leafless->stemDropConfig.get<String>("catalogKind"), String("stem"));
        EXPECT_TRUE(leafless->ephemeral);
        EXPECT_TRUE(leafless->foliageName.empty());
        EXPECT_EQ(leafless->foliageSettings, Json(JsonObject{}));
        EXPECT_EQ(leafless->foliageDropConfig, Json(JsonObject{}));
        EXPECT_EQ(leafy->stemSettings.object_ptr(), *firstObject);
        EXPECT_EQ(leafy->foliageName, "catalog-leaf");
        EXPECT_EQ(leafy->foliageHueShift, -6.0f);
        EXPECT_EQ(leafy->descriptions.get<String>("description"),
                  String("catalog-probe with catalog-leaf"));
        EXPECT_EQ(leafy->foliageDropConfig.get<String>("catalogKind"), String("foliage"));
        EXPECT_FALSE(leafy->ephemeral);

        auto reverseLeafless = catalog.build_tree_variant("catalog-reverse", 0.0f);
        ASSERT_TRUE(reverseLeafless) << reverseLeafless.error().what();
        auto reverseLeafy =
            catalog.build_tree_variant("catalog-reverse", 0.0f, "catalog-leaf", 0.0f);
        ASSERT_TRUE(reverseLeafy) << reverseLeafy.error().what();
        EXPECT_FALSE(reverseLeafless->ephemeral);
        EXPECT_TRUE(reverseLeafy->ephemeral);

        auto grass = catalog.build_grass_variant("catalog-grass", 17.0f);
        ASSERT_TRUE(grass) << grass.error().what();
        EXPECT_EQ(grass->images, (StringList{"first.png", "second.png"}));
        EXPECT_EQ(grass->descriptions.get<String>("description"), String("Catalog grass"));
        EXPECT_FALSE(grass->ephemeral);
        auto grassStore = grass->to_json();
        ASSERT_TRUE(grassStore) << grassStore.error().what();
        EXPECT_EQ(grassStore->get<float>("hueShift"), 17.0f);
        auto grassRestored = GrassVariant::create(**assets, *grassStore);
        ASSERT_TRUE(grassRestored) << grassRestored.error().what();
        EXPECT_EQ(grassRestored->to_json(), *grassStore);

        auto stored = leafless->to_json();
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(stored->get<String>("stemName"), String("catalog-probe"));
        EXPECT_EQ(stored->get<float>("stemHueShift"), 12.0f);
        EXPECT_EQ(stored->query<float>("tileDamageParameters.totalHealth"), 5.0f);
        auto restored = TreeVariant::create(**assets, *stored);
        ASSERT_TRUE(restored) << restored.error().what();
        EXPECT_EQ(restored->to_json(), *stored);

        auto plant = catalog.create_plant(*restored, 0x9123ull);
        ASSERT_TRUE(plant) << plant.error().what();
        auto plantStore = (*plant)->disk_store();
        ASSERT_TRUE(plantStore) << plantStore.error().what();
        EXPECT_EQ(plantStore->get("saplingDropConfig"),
                  Json(JsonObject{{"stemName", "catalog-probe"},
                                  {"stemHueShift", 12.0f},
                                  {"foliageName", ""},
                                  {"foliageHueShift", 0.0f}}));
    });

const GameTestRegistration GENDER_NAME_RULES(
    "NameGeneratorConsumerTest", "SpeciesAndNpcUseTheirOwnGenderRules", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "gender-name-rules");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "species")));
        auto written = write_isolation_modules(
            overlay,
            {
                {"species/human.species.patch",
                 R"([{"op":"replace","path":"/nameGen","value":["/species-male-fixture.namegen","/species-female-fixture.namegen"]}])"},
                {"species-male-fixture.namegen", R"([{"mode":"serie"},"SpeciesMaleFixture"])"},
                {"species-female-fixture.namegen", R"([{"mode":"serie"},"SpeciesFemaleFixture"])"},
                {"npc-male-fixture.namegen", R"([{"mode":"serie"},"NpcMaleFixture"])"},
                {"npc-female-fixture.namegen", R"([{"mode":"serie"},"NpcFemaleFixture"])"},
            });
        ASSERT_TRUE(written) << written.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto species = (*root)->content().get<SpeciesDatabase>();
        ASSERT_TRUE(species) << species.error().what();
        auto npcs = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(npcs) << npcs.error().what();

        auto generateNpc = [&](std::uint64_t seed, JsonObject overrides) {
            return (*npcs)->generate_npc_variant("human", "villager", 1.0f, seed,
                                                 std::move(overrides));
        };
        constexpr std::uint64_t MALE_SEED = 1;
        constexpr std::uint64_t FEMALE_SEED = 0;
        JsonArray fullRules{"/npc-male-fixture.namegen", "/npc-female-fixture.namegen"};
        for (auto gender : {Gender::Male, Gender::Female}) {
            bool male = gender == Gender::Male;
            // Force the species gender opposite to the one selected by this seed.
            auto humanoid =
                (*species)->generate_humanoid("human", male ? FEMALE_SEED : MALE_SEED, gender);
            ASSERT_TRUE(humanoid) << humanoid.error().what();
            EXPECT_EQ(humanoid->identity.gender, gender);
            EXPECT_EQ(humanoid->identity.name,
                      std::string_view(male ? "SpeciesMaleFixture" : "SpeciesFemaleFixture"));

            auto npc =
                generateNpc(male ? MALE_SEED : FEMALE_SEED, JsonObject{{"nameGen", fullRules}});
            ASSERT_TRUE(npc) << npc.error().what();
            EXPECT_EQ(npc->humanoidIdentity.gender, gender);
            EXPECT_EQ(npc->humanoidIdentity.name,
                      std::string_view(male ? "NpcMaleFixture" : "NpcFemaleFixture"));
        }

        JsonArray maleOnly{"/npc-male-fixture.namegen"};
        auto maleNpc =
            generateNpc(MALE_SEED, JsonObject{{"nameGen", maleOnly},
                                              {"identity", JsonObject{{"gender", "female"}}}});
        ASSERT_TRUE(maleNpc) << maleNpc.error().what();
        EXPECT_EQ(maleNpc->humanoidIdentity.gender, Gender::Female);
        EXPECT_EQ(maleNpc->humanoidIdentity.name, "NpcMaleFixture");

        auto missingFemale = generateNpc(FEMALE_SEED, JsonObject{{"nameGen", maleOnly}});
        ASSERT_FALSE(missingFemale);
        EXPECT_TRUE(missingFemale.error().is<NpcException>());
        EXPECT_NE(std::string_view(missingFemale.error().what()).find("gender index 1"),
                  std::string_view::npos);
        auto missingMale = generateNpc(MALE_SEED, JsonObject{{"nameGen", JsonArray{}}});
        ASSERT_FALSE(missingMale);
        EXPECT_TRUE(missingMale.error().is<NpcException>());
        EXPECT_NE(std::string_view(missingMale.error().what()).find("gender index 0"),
                  std::string_view::npos);

        auto literal = generateNpc(FEMALE_SEED, JsonObject{{"npcname", "LiteralFixture"},
                                                           {"nameGen", JsonArray{}}});
        ASSERT_TRUE(literal) << literal.error().what();
        EXPECT_EQ(literal->humanoidIdentity.name, "LiteralFixture");
    });

const GameTestRegistration
    NPC_EQUIPMENT_BOUNDARIES("RootTest", "NpcEquipmentBoundaries", [](GameTest& fixture) {
        auto database = fixture.root().content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto overrides = Json::parse_json(R"JSON({
    "levelVariance":[0,0], "npcname":"Borrowed", "matchColorIndices":true,
    "items":{"override":[
      [0,[{"head":["early"]}]],
      [8,[{"head":["higher"]}]],
      [2,[{
        "head":[{"name":"late-head","parameters":{"colorIndex":[2,4]}}],
        "chest":[{"name":"late-chest","parameters":{"colorIndex":[2,4]}}]
      }]],
      [20,[{"head":["unqualified"]}]]
    ]}
  })JSON");
        ASSERT_TRUE(overrides) << overrides.error().what();
        auto variant =
            (*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678, *overrides);
        ASSERT_TRUE(variant) << variant.error().what();
        auto head = variant->items.get("head");
        auto chest = variant->items.get("chest");
        ASSERT_TRUE(head) << head.error().what();
        ASSERT_TRUE(chest) << chest.error().what();
        EXPECT_EQ(head->get().name(), "late-head");
        EXPECT_EQ(chest->get().name(), "late-chest");
        auto color = head->get().parameters().get<std::int64_t>("colorIndex");
        ASSERT_TRUE(color) << color.error().what();
        EXPECT_TRUE(*color == 2 || *color == 4);
        EXPECT_EQ(chest->get().parameters().get<std::int64_t>("colorIndex"), *color);

        // Removing unselected levels cannot change any generated variant field or
        // equipment RNG draw. The last qualifying entry wins, not the greatest level.
        auto items = overrides->get("items");
        ASSERT_TRUE(items) << items.error().what();
        auto levels = items->get("override");
        ASSERT_TRUE(levels) << levels.error().what();
        auto lastSelected = levels->get(2);
        ASSERT_TRUE(lastSelected) << lastSelected.error().what();
        auto collapsed =
            overrides->set("items", JsonObject{{"override", JsonArray{*lastSelected}}});
        ASSERT_TRUE(collapsed) << collapsed.error().what();
        auto expected =
            (*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678, *collapsed);
        ASSERT_TRUE(expected) << expected.error().what();
        expected->overrides = *overrides;
        auto actualJson = (*database)->write_npc_variant_to_json(*variant);
        auto expectedJson = (*database)->write_npc_variant_to_json(*expected);
        ASSERT_TRUE(actualJson) << actualJson.error().what();
        ASSERT_TRUE(expectedJson) << expectedJson.error().what();
        EXPECT_EQ(*actualJson, *expectedJson);
        auto actualBytes = (*database)->write_npc_variant(*variant);
        auto expectedBytes = (*database)->write_npc_variant(*expected);
        ASSERT_TRUE(actualBytes) << actualBytes.error().what();
        ASSERT_TRUE(expectedBytes) << expectedBytes.error().what();
        EXPECT_EQ(*actualBytes, *expectedBytes);

        for (
            auto const& source :
            {R"JSON({"items":{"override":[[0,[]]]}})JSON",
             R"JSON({"items":{"override":[[0,[{"head":[]}]]]}})JSON",
             R"JSON({"items":{"override":[[0,[{"head":[{"name":"empty-color","parameters":{"colorIndex":[]}}]}]]]}})JSON"}) {
            auto invalid = Json::parse_json(String(std::string_view(source)));
            ASSERT_TRUE(invalid) << invalid.error().what();
            EXPECT_FALSE((*database)->generate_npc_variant("human", "villager", 10.0f, 0x12345678,
                                                           *invalid));
        }
    });

const GameTestRegistration NPC_INHERITANCE_AND_LEGACY_VARIANT(
    "RootTest", "NpcInheritanceAndLegacyVariant", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "npc-inheritance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto written = write_isolation_modules(
            File::relative_to(*directory, "assets"),
            {
                {"npc-fixture-base.npctype",
                 R"JSON({"type":"npc-fixture-base","baseType":"villager",
      "probe":{"grandparent":1,"preserve":2},"description":"configured description",
      "humanoidParameters":{"fixtureConfigured":true},"items":{"override":[]}})JSON"},
                {"npc-fixture-mid.npctype",
                 R"JSON({"type":"npc-fixture-mid","baseType":"npc-fixture-base","probe":5})JSON"},
                {"npc-fixture-child.npctype",
                 R"JSON({"type":"npc-fixture-child","baseType":"npc-fixture-mid","probe":{"child":3}})JSON"},
                {"npc-cycle-a.npctype",
                 R"JSON({"type":"npc-cycle-a","baseType":"npc-cycle-b"})JSON"},
                {"npc-cycle-b.npctype",
                 R"JSON({"type":"npc-cycle-b","baseType":"npc-cycle-a"})JSON"},
                {"npc-cycle-tail.npctype",
                 R"JSON({"type":"npc-cycle-tail","baseType":"npc-cycle-a"})JSON"},
                {"npc-self-cycle.npctype",
                 R"JSON({"type":"npc-self-cycle","baseType":"npc-self-cycle"})JSON"},
            });
        ASSERT_TRUE(written) << written.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto const& catalog = **database;
        for (String const& name : StringList{"npc-cycle-a", "npc-cycle-tail", "npc-self-cycle"}) {
            auto result = catalog.build_config(name, JsonObject{{"baseType", "villager"}});
            ASSERT_FALSE(result);
            EXPECT_TRUE(result.error().is<NpcException>());
            EXPECT_NE(std::string_view(result.error().what()).find("inheritance cycle"),
                      std::string_view::npos);
        }

        Json overrides = JsonObject{{"probe", JsonObject{{"preserve", Json()}, {"override", 4}}}};
        auto config = catalog.build_config("npc-fixture-child", overrides);
        ASSERT_TRUE(config) << config.error().what();
        auto probe = config->get("probe");
        ASSERT_TRUE(probe) << probe.error().what();
        EXPECT_EQ(*probe, Json(JsonObject{{"grandparent", 1},
                                          {"preserve", 2},
                                          {"child", 3},
                                          {"override", 4}}));
        auto mid = catalog.build_config("npc-fixture-mid");
        ASSERT_TRUE(mid) << mid.error().what();
        EXPECT_EQ(mid->get<std::int64_t>("probe"), 5);

        auto generated =
            catalog.generate_npc_variant("human", "npc-fixture-child", 1.0f, 1234, overrides);
        ASSERT_TRUE(generated) << generated.error().what();
        generated->description = "encoded description";
        generated->humanoidParameters = JsonObject{{"fixtureEncoded", true}};
        generated->initialScriptDelta = 42;
        generated->persistent = true;
        generated->keepAlive = true;
        generated->damageTeam = 7;
        for (unsigned version : {10u, 11u}) {
            SCOPED_TRACE(version);
            NetCompatibilityRules rules(version);
            auto bytes = catalog.write_npc_variant(*generated, rules);
            ASSERT_TRUE(bytes) << bytes.error().what();
            auto result = catalog.read_npc_variant(*bytes, rules);
            ASSERT_TRUE(result) << result.error().what();
            auto description =
                version == 10 ? String("configured description") : String("encoded description");
            auto parameter = version == 10 ? String("fixtureConfigured") : String("fixtureEncoded");
            EXPECT_EQ(result->description, std::optional<String>(std::move(description)));
            EXPECT_EQ(result->humanoidParameters, (JsonObject{{std::move(parameter), true}}));
            EXPECT_EQ(result->initialScriptDelta, 42u);
            EXPECT_TRUE(result->persistent);
            EXPECT_TRUE(result->keepAlive);
            EXPECT_EQ(result->damageTeam, 7u);
            EXPECT_EQ(result->damageTeamType, generated->damageTeamType);
            EXPECT_EQ(catalog.write_npc_variant(*result, rules), *bytes);
        }
        auto store = catalog.write_npc_variant_to_json(*generated);
        ASSERT_TRUE(store) << store.error().what();
        auto oldStore = store->erase("description").and_then([](Json const& json) {
            return json.erase("humanoidParameters");
        });
        ASSERT_TRUE(oldStore) << oldStore.error().what();
        auto disk = catalog.read_npc_variant_from_json(*oldStore);
        ASSERT_TRUE(disk) << disk.error().what();
        EXPECT_FALSE(disk->description);
        EXPECT_TRUE(disk->humanoidParameters.empty());
    });

const GameTestRegistration
    MONSTER_NUMERIC_FIELDS("RootTest", "MonsterNumericFieldBounds", [](GameTest& fixture) {
        auto database = fixture.root().content().get<MonsterDatabase>();
        if (!fixture.check(bool(database), "load monster catalog"))
            return;
        auto variant = [&](String const& field, Json value) {
            return (*database)->monster_variant("poptop", 123,
                                                JsonObject{{field, std::move(value)}});
        };
        auto team = variant("damageTeam", 255.0);
        auto delta = variant("initialScriptDelta", 0);
        fixture.check(team && team->damageTeam == 255 && delta && delta->initialScriptDelta == 0,
                      "accept exact team and script interval boundaries");
        for (auto value : std::array<Json, 3>{-1, 1.5, 256})
            fixture.check(!variant("damageTeam", value), "reject team alias before narrowing");
        for (auto value : std::array<Json, 3>{-1, 0.5, std::int64_t{1} << 32})
            fixture.check(!variant("initialScriptDelta", value),
                          "reject invalid script interval before narrowing");
    });

const GameTestRegistration
    MONSTER_DROP_POOL_BOUNDARIES("RootTest", "MonsterDropPoolBoundaries", [](GameTest& fixture) {
        auto database = fixture.root().content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto pool = Json(JsonObject{{"default", "borrowed-pool"}, {"fire", "borrowed-fire-pool"}});
        for (auto const& config :
             {Json(JsonArray{}), Json("borrowed-pool"), Json(JsonArray{pool})}) {
            auto variant = (*database)->monster_variant("poptop", 0x12345678,
                                                        JsonObject{{"dropPools", config}});
            ASSERT_TRUE(variant) << variant.error().what();
            auto expected = config.is_type(Json::Type::Array)
                                ? (config == Json(JsonArray{}) ? Json() : pool)
                                : config;
            EXPECT_EQ(variant->dropPoolConfig, expected);
        }
    });

const GameTestRegistration
    MONSTER_PART_MERGE("RootTest", "MonsterPartShallowMerge", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-part-merge");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(overlay, {{"merge-probe.animation", "{}"},
                                                      {"merge-probe.monstertype", R"JSON({
      "type":"merge-probe","categories":["merge-probe"],"parts":["body","tail","eyes","legs"],
      "animation":"merge-probe.animation",
      "baseParameters":{"scripts":["/base.lua"],"baseSkills":null,"specialSkills":["merge-skill-b"],
        "scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{},"selfDamagePoly":[[0,0],[1,0],[0,1]]},
      "partParameterDescription":{
        "list":["mErGe",[1,2]],"map":["merge",{"left":1,"nested":{"old":1}}],
        "same":["merge",1],"different":["merge",1],"absent":["merge",null],"ignored":["merge",true],
        "reset":["merge",[-1]],"keepNull":["merge",[1]],"unknown":["future",42],"latent":[false,"untouched"],
        "sum":["aDD",10],"product":["MULTIPLY",2],"overrideValue":["oVerride","default"],
        "scripts":["merge",["/default.lua"]],"baseSkills":["merge",["merge-skill-a"]],
        "specialSkills":["merge",null]
      }
    })JSON"},
                                                      {"merge-probe.monsterpart", R"JSON({
      "name":"merge-probe-body","category":"merge-probe","type":"body","frames":{},
      "parameters":{"list":[3,4],"map":{"right":2,"nested":{"new":2}},
        "same":2,"different":"changed","absent":[5],"ignored":null,"reset":[0],"keepNull":[2],
        "unknown":"unused input","sum":3,"product":4,"overrideValue":"body","scripts":["/body.lua"]}
    })JSON"},
                                                      {"merge-tail.monsterpart", R"JSON({
      "name":"tail","category":"merge-probe","type":"tail","frames":{},
      "parameters":{"list":[5],"reset":false,"keepNull":null,"sum":-1,"product":3,"overrideValue":null}
    })JSON"},
                                                      {"merge-eyes.monsterpart", R"JSON({
      "name":"eyes","category":"merge-probe","type":"eyes","frames":{},
      "parameters":{"reset":[1],"scripts":[]}
    })JSON"},
                                                      {"merge-legs.monsterpart", R"JSON({
      "name":"legs","category":"merge-probe","type":"legs","frames":{},
      "parameters":{"list":[6],"reset":[2],"keepNull":[],"scripts":["/legs.lua"]}
    })JSON"},
                                                      {"merge-bad-method.monsterpart", R"JSON({
      "name":"bad-method","category":"merge-probe","type":"body","frames":{},"parameters":{"latent":null}
    })JSON"},
                                                      {"merge-missing-rule.monsterpart", R"JSON({
      "name":"missing-rule","category":"merge-probe","type":"body","frames":{},"parameters":{"missing":1}
    })JSON"},
                                                      {"merge-bad-default.monstertype", R"JSON({
      "type":"merge-bad-default","categories":["merge-probe"],"parts":[],"animation":"merge-probe.animation",
      "partParameterDescription":{"unused":["merge"]}
    })JSON"},
                                                      {"merge-skill-a.monsterskill", R"JSON({
      "name":"merge-skill-a","label":"a","image":"a.png",
      "parameters":{"scripts":["/skill-a.lua"],"baseSkills":["later-a"],"specialSkills":null}
    })JSON"},
                                                      {"merge-skill-b.monsterskill", R"JSON({
      "name":"merge-skill-b","label":"b","image":"b.png",
      "parameters":{"scripts":["/skill-b.lua"],"baseSkills":["later-b"],"specialSkills":["later-special"]}
    })JSON"},
                                                      {"merge-bad-script.monsterskill", R"JSON({
      "name":"merge-bad-script","label":"broken","image":"broken.png","parameters":{"scripts":false}
    })JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto selectedBody = [](String const& name) {
            return JsonObject{{"selectedParts", JsonObject{{"body", name}}}};
        };
        auto variant =
            (*database)->monster_variant("merge-probe", 42, selectedBody("merge-probe-body"));
        ASSERT_TRUE(variant) << variant.error().what();
        auto expected = Json::parse_json(R"JSON({
    "list":[1,2,3,4,5,6],"map":{"left":1,"nested":{"new":2},"right":2},
    "same":1,"different":"changed","absent":[5],"ignored":true,"reset":[1,2],"keepNull":[1,2],
    "unknown":42,"latent":"untouched","sum":12,"product":24,"overrideValue":"body",
    "scripts":["/base.lua","/default.lua","/body.lua","/legs.lua","/skill-a.lua","/skill-b.lua"],
    "skills":["merge-skill-a","merge-skill-b"],"baseSkills":["merge-skill-a","later-a","later-b"],
    "specialSkills":["merge-skill-b","later-special"]
  })JSON");
        ASSERT_TRUE(expected) << expected.error().what();
        auto fields = expected->iterate_object();
        ASSERT_TRUE(fields) << fields.error().what();
        for (auto const& [key, value] : *fields)
            EXPECT_EQ(variant->parameters.get(key), value) << key.utf8();

        auto badMethod =
            (*database)->monster_variant("merge-probe", 42, selectedBody("bad-method"));
        ASSERT_FALSE(badMethod);
        EXPECT_NE(std::string_view(badMethod.error().what())
                      .find("Cannot convert from bool to string"),
                  std::string_view::npos);
        auto missingRule =
            (*database)->monster_variant("merge-probe", 42, selectedBody("missing-rule"));
        ASSERT_FALSE(missingRule);
        EXPECT_NE(std::string_view(missingRule.error().what())
                      .find("No such key in Json::get(\"missing\")"),
                  std::string_view::npos);
        auto badDefault = (*database)->monster_variant("merge-bad-default", 42);
        ASSERT_FALSE(badDefault);
        EXPECT_NE(std::string_view(badDefault.error().what()).find("Json::get(1) out of range"),
                  std::string_view::npos);
        auto badScriptParameters = selectedBody("merge-probe-body");
        badScriptParameters["specialSkills"] = JsonArray{"merge-bad-script"};
        auto badScript =
            (*database)->monster_variant("merge-probe", 42, std::move(badScriptParameters));
        ASSERT_FALSE(badScript);
        EXPECT_NE(std::string_view(badScript.error().what())
                      .find("Improper conversion to JsonArray from bool"),
                  std::string_view::npos);
    });

const GameTestRegistration
    MONSTER_GENERATION_RNG("RootTest", "MonsterGenerationRng", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-generation");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(overlay, {{"generation-probe.animation", "{}"},
                                                      {"generation-probe.monstertype", R"JSON({
      "type":"generation-probe","categories":["generation-probe"],"parts":["body","tail"],
      "animation":"generation-probe.animation","dropPools":["pool0","pool1","pool2"],
      "baseParameters":{"scripts":[],"scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{"minimumLiquidStatusEffectPercentage":1,"appliesEnvironmentStatusEffects":false,
          "appliesWeatherStatusEffects":false},"selfDamagePoly":[[0,0],[1,0],[0,1]]}
    })JSON"},
                                                      {"generation-empty.monstertype", R"JSON({
      "type":"generation-empty","categories":["generation-empty"],"parts":[],
      "animation":"generation-probe.animation",
      "baseParameters":{"scripts":[],"scale":1,"metaBoundBox":[0,0,1,1],"mouthOffset":[0,0],"feetOffset":[0,0],
        "statusSettings":{},"selfDamagePoly":[[0,0],[1,0],[0,1]]}
    })JSON"},
                                                      {"generation-a.monsterpart", R"JSON({
      "name":"a","category":"generation-probe","type":"body","frames":{"body":"body-a.png","shared":"body-a.png"}
    })JSON"},
                                                      {"generation-b.monsterpart", R"JSON({
      "name":"b","category":"generation-probe","type":"body","frames":{"body":"body-b.png","shared":"body-b.png"}
    })JSON"},
                                                      {"generation-c.monsterpart", R"JSON({
      "name":"c","category":"generation-probe","type":"body","frames":{"body":5}
    })JSON"},
                                                      {"generation-x.monsterpart", R"JSON({
      "name":"x","category":"generation-probe","type":"tail","frames":{"tail":"tail-x.png","shared":"tail-x.png"}
    })JSON"},
                                                      {"generation-y.monsterpart", R"JSON({
      "name":"y","category":"generation-probe","type":"tail","frames":{"tail":"tail-y.png","shared":"tail-y.png"}
    })JSON"},
                                                      {"generation-a.monsterskill", R"JSON({
      "name":"generation-a","label":"a","image":"a.png",
      "parameters":{"generationMarker":"a"},"animationParameters":{"generationAnimation":"a"}
    })JSON"},
                                                      {"generation-d.monsterskill", R"JSON({
      "name":"generation-d","label":"d","image":"d.png",
      "parameters":{"generationMarker":"d"},"animationParameters":{"generationAnimation":"d"}
    })JSON"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto& monsters = **database;
        constexpr std::uint64_t SEED = 0x8123456789abcdef;

        Json parameters =
            JsonObject{{"seed", "9305357566071262703"},
                       {"skills", JsonArray{"generation-a", "generation-b", "generation-c",
                                            "generation-d", "generation-e"}},
                       {"skillCount", 3}};
        auto generated = monsters.random_monster("generation-probe", parameters);
        ASSERT_TRUE(generated) << generated.error().what();
        EXPECT_EQ(generated->seed, SEED);
        EXPECT_EQ(generated->animatorPartTags.value("body"), "/body-b.png");
        EXPECT_EQ(generated->animatorPartTags.value("tail"), "/tail-y.png");
        EXPECT_EQ(generated->animatorPartTags.value("shared"), "/tail-y.png");
        auto generatedSkills = generated->parameters.get("skills");
        ASSERT_TRUE(generatedSkills) << generatedSkills.error().what();
        EXPECT_EQ(*generatedSkills,
                  Json(JsonArray{"generation-d", "generation-b", "generation-a"}));
        EXPECT_EQ(generated->parameters.get("generationMarker"), Json("a"));
        EXPECT_EQ(generated->animatorConfig.get("generationAnimation"), Json("a"));
        EXPECT_EQ(generated->dropPoolConfig, Json("pool1"));

        auto numericSeed = parameters.set("seed", SEED);
        ASSERT_TRUE(numericSeed) << numericSeed.error().what();
        auto numeric = monsters.random_monster("generation-probe", *numericSeed);
        ASSERT_TRUE(numeric) << numeric.error().what();
        EXPECT_EQ(numeric->seed, SEED);
        EXPECT_EQ(numeric->animatorPartTags, generated->animatorPartTags);
        EXPECT_EQ(numeric->parameters.get("skills"), *generatedSkills);

        auto selectedParts =
            parameters.set("selectedParts", JsonObject{{"body", "a"}, {"tail", "x"}});
        ASSERT_TRUE(selectedParts) << selectedParts.error().what();
        auto selected = monsters.random_monster("generation-probe", *selectedParts);
        ASSERT_TRUE(selected) << selected.error().what();
        EXPECT_EQ(selected->animatorPartTags.value("body"), "/body-a.png");
        EXPECT_EQ(selected->animatorPartTags.value("tail"), "/tail-x.png");
        EXPECT_EQ(selected->animatorPartTags.value("shared"), "/tail-x.png");
        EXPECT_EQ(selected->parameters.get("skills"), *generatedSkills);
        EXPECT_EQ(selected->dropPoolConfig, generated->dropPoolConfig);

        // A binary lookup must reject a non-equal successor as well as the end of the pool.
        for (String const& name : {String("B"), String("z")}) {
            auto missing =
                monsters.monster_variant("generation-probe", SEED,
                                         JsonObject{{"selectedParts", JsonObject{{"body", name}}}});
            ASSERT_FALSE(missing);
            auto message = std::string_view(missing.error().what());
            EXPECT_NE(message.find(Star::format("Key '{}' not found in Map::get()", name)),
                      std::string_view::npos)
                << message;
        }

        auto split =
            monsters.monster_variant("generation-probe", SEED,
                                     JsonObject{{"baseSkills", JsonArray{"base0", "base1"}},
                                                {"specialSkills",
                                                 JsonArray{"generation-a", "generation-b",
                                                           "generation-c", "generation-d"}},
                                                {"skillCount", 5}});
        ASSERT_TRUE(split) << split.error().what();
        EXPECT_EQ(split->parameters.get("skills"), Json(JsonArray{"base1", "base0", "generation-a",
                                                                  "generation-c", "generation-b"}));
        EXPECT_EQ(split->dropPoolConfig, Json("pool0"));

        // A malformed frame is parsed only if its part survives selection. Even a
        // category with no parts must not inspect selectedParts.
        constexpr std::uint64_t MALFORMED_SEED = 0xffffffffffffffff;
        EXPECT_FALSE(monsters.monster_variant("generation-probe", MALFORMED_SEED));
        auto rescued = monsters.monster_variant("generation-probe", MALFORMED_SEED, *selectedParts);
        ASSERT_TRUE(rescued) << rescued.error().what();
        auto empty =
            monsters.monster_variant("generation-empty", SEED, JsonObject{{"selectedParts", 7}});
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_TRUE(empty->animatorPartTags.empty());

        auto stored = monsters.write_monster_variant_to_json(*selected);
        ASSERT_TRUE(stored) << stored.error().what();
        EXPECT_EQ(stored->get<std::uint64_t>("seed"), SEED);
        auto fromDisk = monsters.read_monster_variant_from_json(*stored);
        ASSERT_TRUE(fromDisk) << fromDisk.error().what();
        EXPECT_EQ(fromDisk->seed, SEED);
        EXPECT_EQ(fromDisk->uniqueParameters, *selectedParts);
        EXPECT_EQ(fromDisk->animatorPartTags, selected->animatorPartTags);

        auto wire = monsters.write_monster_variant(*selected);
        ASSERT_TRUE(wire) << wire.error().what();
        auto fromWire = monsters.read_monster_variant(*wire);
        ASSERT_TRUE(fromWire) << fromWire.error().what();
        EXPECT_EQ(fromWire->seed, SEED);
        EXPECT_EQ(fromWire->uniqueParameters, *selectedParts);
        EXPECT_EQ(fromWire->animatorPartTags, selected->animatorPartTags);
        auto created = monsters.create_monster(std::move(*fromWire), 1.0f);
        ASSERT_TRUE(created) << created.error().what();
        EXPECT_EQ((*created)->net_store(), *wire);
    });

const GameTestRegistration
    MONSTER_PART_POOL_DUPLICATE("RootTest", "MonsterPartPoolDuplicate", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-part-pool-duplicate");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        String part =
            R"({"name":"repeated","category":"part-pool-probe","type":"body","frames":{}})";
        ASSERT_TRUE(write_isolation_modules(overlay, {{"part-pool-first.monsterpart", part},
                                                      {"part-pool-second.monsterpart", part}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto parts = (*assets)->scan_extension("monsterpart");
        ASSERT_TRUE(parts) << parts.error().what();
        String duplicateFile;
        for (auto const& file : parts->get()) {
            if (file.string() == "/part-pool-first.monsterpart" ||
                file.string() == "/part-pool-second.monsterpart")
                duplicateFile = file.string();
        }
        ASSERT_FALSE(duplicateFile.empty());
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_FALSE(database);
        auto message = std::string_view(database.error().what());
        EXPECT_NE(message.find(Star::format("Error loading monster part '{}'", duplicateFile)),
                  std::string_view::npos)
            << message;
        EXPECT_NE(message.find(
                      "Repeat monster part name 'repeated' for category 'part-pool-probe'"),
                  std::string_view::npos)
            << message;
    });

void expect_isolation_module_error(Json const& result, String const& field,
                                   String const& fragment) {
    auto message = result.get<String>(field);
    ASSERT_TRUE(message) << message.error().what();
    EXPECT_TRUE(message->contains(fragment)) << message->utf8();
}

const GameTestRegistration LUA_MODULES_EXECUTE_ONCE_PER_CONTEXT(
    "RootTest", "LuaModulesExecuteOncePerContext", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "modules");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay, {{"p5-top.lua", R"LUA(
      topRuns = (topRuns or 0) + 1
      state = {value = 10}
      function advance() state.value = state.value + 1; return state.value end
    )LUA"},
                                              {"p5-dependency.lua",
                                               "dependencyRuns = (dependencyRuns or 0) + 1"},
                                              {"p5-entry.lua", R"LUA(
      entryRuns = (entryRuns or 0) + 1
      topResults = select("#", require("/p5-top.lua"))
      dependencyResults = select("#", require("/p5-dependency.lua"))
      require("/p5-dependency.lua")
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        StringList scripts{"/p5-top.lua", "/p5-entry.lua", "/p5-top.lua", "/p5-dependency.lua",
                           "/p5-entry.lua"};
        auto first = (*lua)->create_context(scripts);
        ASSERT_TRUE(first) << first.error().what();
        auto second = (*lua)->create_context(scripts);
        ASSERT_TRUE(second) << second.error().what();
        for (auto* context : {&*first, &*second}) {
            auto result = context->eval<Json>(R"LUA(
      _SBLOADED = {}
      return {
        top = topRuns, entry = entryRuns, dependency = dependencyRuns,
        topResults = topResults, dependencyResults = dependencyResults,
        repeatedResults = select("#", require("/p5-top.lua")), value = state.value
      }
    )LUA");
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(*result, Json(JsonObject{{"top", 1},
                                               {"entry", 1},
                                               {"dependency", 1},
                                               {"topResults", 0},
                                               {"dependencyResults", 0},
                                               {"repeatedResults", 0},
                                               {"value", 10}}));
            EXPECT_EQ(context->eval<int>("topRuns"), 1);
        }
        EXPECT_EQ(first->invoke_path<int>("advance"), 11);
        EXPECT_EQ(first->invoke_path<int>("advance"), 12);
        EXPECT_EQ(second->eval<int>("state.value"), 10);
        EXPECT_EQ(second->invoke_path<int>("advance"), 11);
        EXPECT_EQ(first->eval<int>("state.value"), 12);
    });

const GameTestRegistration LUA_MODULES_RETRY_FAILURES_AND_CYCLES(
    "RootTest", "LuaModulesRetryFailuresAndCycles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "module-retries");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay, {{"p5-dependency.lua",
                                               "dependencyRuns = (dependencyRuns or 0) + 1"},
                                              {"p5-failure.lua", R"LUA(
      failureRuns = (failureRuns or 0) + 1
      require("/p5-dependency.lua")
      if not allowSuccess then error("controlled module failure") end
      failureReady = true
    )LUA"},
                                              {"p5-self.lua", R"LUA(
      selfRuns = (selfRuns or 0) + 1
      if not allowSelf then require("/p5-self.lua") end
      selfReady = true
    )LUA"},
                                              {"p5-cycle-a.lua", R"LUA(
      cycleARuns = (cycleARuns or 0) + 1
      if not allowCycle then require("/p5-cycle-b.lua") end
      cycleAReady = true
    )LUA"},
                                              {"p5-cycle-b.lua", R"LUA(
      cycleBRuns = (cycleBRuns or 0) + 1
      require("/p5-cycle-a.lua")
      cycleBReady = true
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto failures = context->eval<Json>(R"LUA(
    local firstOk, firstError = pcall(require, "/p5-failure.lua")
    local secondOk, secondError = pcall(require, "/p5-failure.lua")
    return {
      firstOk = firstOk, secondOk = secondOk,
      firstError = tostring(firstError), secondError = tostring(secondError),
      attempts = failureRuns, dependencies = dependencyRuns, ready = failureReady == true
    }
  )LUA");
        ASSERT_TRUE(failures) << failures.error().what();
        EXPECT_EQ(failures->get<bool>("firstOk"), false);
        EXPECT_EQ(failures->get<bool>("secondOk"), false);
        expect_isolation_module_error(*failures, "firstError", "controlled module failure");
        expect_isolation_module_error(*failures, "secondError", "controlled module failure");
        EXPECT_EQ(failures->get<std::int64_t>("attempts"), 2);
        EXPECT_EQ(failures->get<std::int64_t>("dependencies"), 1);
        EXPECT_EQ(failures->get<bool>("ready"), false);
        auto retry = context->eval<Json>(R"LUA(
    allowSuccess = true
    local results = select("#", require("/p5-failure.lua"))
    require("/p5-failure.lua")
    return {results = results, attempts = failureRuns, dependencies = dependencyRuns, ready = failureReady}
  )LUA");
        ASSERT_TRUE(retry) << retry.error().what();
        EXPECT_EQ(*retry, Json(JsonObject{{"results", 0},
                                          {"attempts", 3},
                                          {"dependencies", 1},
                                          {"ready", true}}));
        auto cycles = context->eval<Json>(R"LUA(
    local selfOk, selfError = pcall(require, "/p5-self.lua")
    local cycleOk, cycleError = pcall(require, "/p5-cycle-a.lua")
    return {
      selfOk = selfOk, selfError = tostring(selfError),
      cycleOk = cycleOk, cycleError = tostring(cycleError),
      selfAttempts = selfRuns, aAttempts = cycleARuns, bAttempts = cycleBRuns,
      selfReady = selfReady == true, aReady = cycleAReady == true, bReady = cycleBReady == true
    }
  )LUA");
        ASSERT_TRUE(cycles) << cycles.error().what();
        EXPECT_EQ(cycles->get<bool>("selfOk"), false);
        EXPECT_EQ(cycles->get<bool>("cycleOk"), false);
        expect_isolation_module_error(*cycles, "selfError", "/p5-self.lua -> /p5-self.lua");
        expect_isolation_module_error(*cycles, "cycleError",
                                      "/p5-cycle-a.lua -> /p5-cycle-b.lua -> /p5-cycle-a.lua");
        EXPECT_EQ(cycles->get<std::int64_t>("selfAttempts"), 1);
        EXPECT_EQ(cycles->get<std::int64_t>("aAttempts"), 1);
        EXPECT_EQ(cycles->get<std::int64_t>("bAttempts"), 1);
        EXPECT_EQ(cycles->get<bool>("selfReady"), false);
        EXPECT_EQ(cycles->get<bool>("aReady"), false);
        EXPECT_EQ(cycles->get<bool>("bReady"), false);
        auto recovered = context->eval<Json>(R"LUA(
    allowSelf = true
    allowCycle = true
    local selfResults = select("#", require("/p5-self.lua"))
    local aResults = select("#", require("/p5-cycle-a.lua"))
    local bResults = select("#", require("/p5-cycle-b.lua"))
    require("/p5-self.lua")
    require("/p5-cycle-a.lua")
    require("/p5-cycle-b.lua")
    return {
      selfResults = selfResults, aResults = aResults, bResults = bResults,
      selfAttempts = selfRuns, aAttempts = cycleARuns, bAttempts = cycleBRuns,
      selfReady = selfReady, aReady = cycleAReady, bReady = cycleBReady
    }
  )LUA");
        ASSERT_TRUE(recovered) << recovered.error().what();
        EXPECT_EQ(*recovered, Json(JsonObject{{"selfResults", 0},
                                              {"aResults", 0},
                                              {"bResults", 0},
                                              {"selfAttempts", 2},
                                              {"aAttempts", 2},
                                              {"bAttempts", 2},
                                              {"selfReady", true},
                                              {"aReady", true},
                                              {"bReady", true}}));

        // Fresh contexts must still fail, without publishing the same native-origin
        // require error and Debug stack for every attempt.
        class CycleLogSink : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view, LogLevel level) override {
                if (level == LogLevel::Error)
                    ++errors;
                else if (level == LogLevel::Debug)
                    ++details;
                return {};
            }
            unsigned errors = 0;
            unsigned details = 0;
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto sink = std::make_shared<CycleLogSink>();
        sink->set_level(LogLevel::Debug);
        logger.add_sink(sink);
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            auto failure = (*lua)->create_context("/p5-cycle-a.lua");
            ASSERT_FALSE(failure);
            EXPECT_TRUE(failure.error().is<LuaException>());
            EXPECT_EQ(failure.error().diagnostic_summary()->kind,
                      ExceptionSummaryKind::ScriptRuntime);
            ASSERT_TRUE(
                logger.error_exception("Require cycle", ExceptionDiagnostic(failure.error())));
        }
        EXPECT_EQ(sink->errors, 1u);
        EXPECT_EQ(sink->details, 1u);
    });

const GameTestRegistration LUA_MODULES_REJECT_STALE_CONTEXTS(
    "RootTest", "LuaModulesRejectStaleContexts", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "module-revisions");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay,
                                    {{"p5-version.lua", "versionRuns = (versionRuns or 0) + 1; "
                                                        "function version() return 1 end"},
                                     {"p5-after-reload.lua", "function afterReload() return 1 end"},
                                     {"p5-after-restart.lua",
                                      "function afterRestart() return 1 end"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto original = (*lua)->create_context("/p5-version.lua");
        ASSERT_TRUE(original) << original.error().what();
        EXPECT_EQ(original->invoke_path<int>("version"), 1);
        ASSERT_TRUE(write_isolation_modules(overlay, {{"p5-version.lua",
                                                       "versionRuns = (versionRuns or 0) + "
                                                       "1; function version() return 2 end"},
                                                      {"p5-after-reload.lua",
                                                       "function afterReload() return 2 end"}}));
        ASSERT_TRUE((*root)->reload());
        auto staleReload = original->eval<Json>(R"LUA(
    local ok, message = pcall(require, "/p5-after-reload.lua")
    return {
      ok = ok, message = tostring(message), version = version(),
      loadedResults = select("#", require("/p5-version.lua")), runs = versionRuns,
      unseenAbsent = afterReload == nil
    }
  )LUA");
        ASSERT_TRUE(staleReload) << staleReload.error().what();
        EXPECT_EQ(staleReload->get<bool>("ok"), false);
        expect_isolation_module_error(*staleReload, "message", "/p5-after-reload.lua");
        EXPECT_EQ(staleReload->get<std::int64_t>("version"), 1);
        EXPECT_EQ(staleReload->get<std::int64_t>("loadedResults"), 0);
        EXPECT_EQ(staleReload->get<std::int64_t>("runs"), 1);
        EXPECT_EQ(staleReload->get<bool>("unseenAbsent"), true);
        auto reloaded =
            (*lua)->create_context(StringList{"/p5-version.lua", "/p5-after-reload.lua"});
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        EXPECT_EQ(reloaded->invoke_path<int>("version"), 2);
        EXPECT_EQ(reloaded->invoke_path<int>("afterReload"), 2);
        auto beforeRestart = (*lua)->create_context("/p5-version.lua");
        ASSERT_TRUE(beforeRestart) << beforeRestart.error().what();
        // The asset has never been fetched. Restart retires the engine but
        // cannot make a disk edit visible in this frozen content generation.
        ASSERT_TRUE(write_isolation_modules(overlay, {{"p5-after-restart.lua",
                                                       "function afterRestart() return 3 end"}}));
        ASSERT_TRUE((*lua)->restart());
        auto staleRestart = beforeRestart->eval<Json>(R"LUA(
    local ok, message = pcall(require, "/p5-after-restart.lua")
    return {
      ok = ok, message = tostring(message), version = version(),
      loadedResults = select("#", require("/p5-version.lua")), runs = versionRuns,
      unseenAbsent = afterRestart == nil
    }
  )LUA");
        ASSERT_TRUE(staleRestart) << staleRestart.error().what();
        EXPECT_EQ(staleRestart->get<bool>("ok"), false);
        expect_isolation_module_error(*staleRestart, "message", "/p5-after-restart.lua");
        EXPECT_EQ(staleRestart->get<std::int64_t>("version"), 2);
        EXPECT_EQ(staleRestart->get<std::int64_t>("loadedResults"), 0);
        EXPECT_EQ(staleRestart->get<std::int64_t>("runs"), 1);
        EXPECT_EQ(staleRestart->get<bool>("unseenAbsent"), true);
        EXPECT_EQ(original->invoke_path<int>("version"), 1);
        EXPECT_EQ(reloaded->invoke_path<int>("afterReload"), 2);
        auto restarted =
            (*lua)->create_context(StringList{"/p5-version.lua", "/p5-after-restart.lua"});
        ASSERT_TRUE(restarted) << restarted.error().what();
        EXPECT_EQ(restarted->invoke_path<int>("version"), 2);
        EXPECT_EQ(restarted->invoke_path<int>("afterRestart"), 1);
        ASSERT_TRUE((*root)->hot_reload());
        auto refreshed = (*lua)->create_context("/p5-after-restart.lua");
        ASSERT_TRUE(refreshed) << refreshed.error().what();
        EXPECT_EQ(refreshed->invoke_path<int>("afterRestart"), 3);
    });

const GameTestRegistration LUA_MODULES_REJECT_REENTRANT_INVALIDATION(
    "RootTest", "LuaModulesRejectReentrantInvalidation", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "module-reentrancy");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(write_isolation_modules(overlay, {{"p5-late.lua", "lateVersion = 1"},
                                                      {"p5-reentrant.lua", R"LUA(
      moduleRuns = (moduleRuns or 0) + 1
      if invalidateDuringLoad then test.invalidate() end
      function retainedValue() return moduleRuns end
    )LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        (*root)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        for (bool restart : {false, true}) {
            SCOPED_TRACE(restart ? "native restart" : "native hot reload");
            int invalidations = 0;
            LuaCallbacks callbacks;
            ASSERT_TRUE(callbacks.register_callback("invalidate",
                                                    [&]() -> std::expected<void, StarException> {
                                                        ++invalidations;
                                                        return restart ? (*lua)->restart()
                                                                       : (*root)->hot_reload();
                                                    }));
            auto context = (*lua)->create_context(StringList{});
            ASSERT_TRUE(context) << context.error().what();
            ASSERT_TRUE(context->set_callbacks("test", callbacks));
            if (!restart)
                ASSERT_TRUE(write_isolation_modules(overlay, {{"p5-late.lua", "lateVersion = 2"}}));
            auto interrupted = context->eval<Json>(R"LUA(
      invalidateDuringLoad = true
      local ok, message = pcall(require, "/p5-reentrant.lua")
      local late = pcall(require, "/p5-late.lua")
      return {ok = ok, message = tostring(message), runs = moduleRuns, retained = retainedValue(),
              version = late and lateVersion or -1}
    )LUA");
            ASSERT_TRUE(interrupted) << interrupted.error().what();
            // A published replacement does not interrupt the bound call.
            // Explicit engine retirement still invalidates the loader immediately.
            EXPECT_EQ(interrupted->get<bool>("ok"), !restart);
            EXPECT_EQ(interrupted->get<std::int64_t>("version"), restart ? -1 : 1);
            if (restart)
                expect_isolation_module_error(*interrupted, "message", "/p5-reentrant.lua");
            EXPECT_EQ(interrupted->get<std::int64_t>("runs"), 1);
            EXPECT_EQ(interrupted->get<std::int64_t>("retained"), 1);
            EXPECT_EQ(invalidations, 1);
            auto staleRetry = context->eval<Json>(R"LUA(
      invalidateDuringLoad = false
      local ok, message = pcall(require, "/p5-reentrant.lua")
      return {ok = ok, message = tostring(message), runs = moduleRuns}
    )LUA");
            ASSERT_TRUE(staleRetry) << staleRetry.error().what();
            EXPECT_EQ(staleRetry->get<bool>("ok"), !restart);
            if (restart)
                expect_isolation_module_error(*staleRetry, "message", "/p5-reentrant.lua");
            EXPECT_EQ(staleRetry->get<std::int64_t>("runs"), 1);
            EXPECT_EQ(invalidations, 1);
            auto fresh = (*lua)->create_context("/p5-reentrant.lua");
            ASSERT_TRUE(fresh) << fresh.error().what();
            EXPECT_EQ(fresh->invoke_path<int>("retainedValue"), 1);
            EXPECT_EQ(fresh->eval<int>("require('/p5-late.lua'); return lateVersion"), 2);
            EXPECT_EQ(fresh->eval<int>("select('#', require('/p5-reentrant.lua'))"), 0);
            EXPECT_EQ(fresh->eval<int>("moduleRuns"), 1);
            EXPECT_EQ(context->invoke_path<int>("retainedValue"), 1);
        }
    });

const GameTestRegistration
    SIMULTANEOUS_ROOTS("RootTest", "SimultaneousRoots", [](GameTest& fixture) {
        auto directoryA = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directoryA) << directoryA.error().what();
        auto cleanupA = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directoryA)); });
        auto directoryB = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directoryB) << directoryB.error().what();
        auto cleanupB = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directoryB)); });
        auto settingsResultA = isolation_settings(fixture.root_settings(), *directoryA, "A");
        ASSERT_TRUE(settingsResultA) << settingsResultA.error().what();
        auto settingsA = std::move(*settingsResultA);
        auto settingsResultB = isolation_settings(fixture.root_settings(), *directoryB, "B");
        ASSERT_TRUE(settingsResultB) << settingsResultB.error().what();
        auto settingsB = std::move(*settingsResultB);
        auto overlayA = File::relative_to(*directoryA, "assets");
        auto overlayB = File::relative_to(*directoryB, "assets");
        auto createdA = Root::create(settingsA);
        ASSERT_TRUE(createdA) << createdA.error().what();
        auto rootA = std::move(*createdA);
        rootA->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto createdB = Root::create(settingsB);
        ASSERT_TRUE(createdB) << createdB.error().what();
        auto rootB = std::move(*createdB);
        rootB->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto logPathA = File::relative_to(*directoryA, "isolation.log");
        auto logPathB = File::relative_to(*directoryB, "isolation.log");
        auto sinkA = FileLogSink::create(logPathA, LogLevel::Info, true);
        ASSERT_TRUE(sinkA) << sinkA.error().what();
        auto sinkB = FileLogSink::create(logPathB, LogLevel::Info, true);
        ASSERT_TRUE(sinkB) << sinkB.error().what();
        rootA->logger().add_sink(*sinkA);
        rootB->logger().add_sink(*sinkB);

        EXPECT_NE(rootA->to_storage_path("root-isolation.config"),
                  rootB->to_storage_path("root-isolation.config"));
        {
            auto createdLuaA = isolation_lua(*rootA, true);
            ASSERT_TRUE(createdLuaA) << createdLuaA.error().what();
            auto luaA = std::move(*createdLuaA);
            auto createdLuaB = isolation_lua(*rootB, true);
            ASSERT_TRUE(createdLuaB) << createdLuaB.error().what();
            auto luaB = std::move(*createdLuaB);
            auto createdContextA = luaA->create_context("/root-isolation.lua");
            ASSERT_TRUE(createdContextA) << createdContextA.error().what();
            auto contextA = std::make_unique<LuaContext>(std::move(*createdContextA));
            auto contextB = luaB->create_context("/root-isolation.lua");
            ASSERT_TRUE(contextB) << contextB.error().what();
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B"));

            // Exercise writes through the real Lua root table, not only C++ getters.
            ASSERT_TRUE(contextA->eval("root.setConfiguration('rootIsolationOwner', 'A-written')"));
            ASSERT_TRUE(contextB->eval("root.setConfiguration('rootIsolationOwner', 'B-written')"));
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A-written"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
            ASSERT_TRUE(contextA->eval(
                "sb.logInfo('root-isolation-log-A'); sb.setLogMap('root-isolation', 'A')"));
            ASSERT_TRUE(contextB->eval(
                "sb.logInfo('root-isolation-log-B'); sb.setLogMap('root-isolation', 'B')"));
            EXPECT_EQ(rootA->log_map().get_value("root-isolation"), "A");
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            EXPECT_EQ(rootA->log_map().drain().value("root-isolation"), "A");
            EXPECT_TRUE(rootA->log_map().snapshot().empty());
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-A"), true);
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-B"), false);
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-B"), true);
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-A"), false);

            // A real filesystem failure must leave both live owners usable and must
            // not prevent a subsequent successful Root construction.
            auto failedSettings = settingsA;
            failedSettings.storageDirectory = File::relative_to(*directoryA, "not-a-directory");
            ASSERT_TRUE(File::write_file(String("regular file"), failedSettings.storageDirectory));
            auto failedRoot = Root::create(failedSettings);
            EXPECT_FALSE(failedRoot);
            auto recoveredSettings = settingsA;
            recoveredSettings.storageDirectory =
                File::relative_to(*directoryA, "recovered-storage");
            {
                auto recovered = Root::create(recoveredSettings);
                ASSERT_TRUE(recovered) << recovered.error().what();
                (*recovered)->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
                auto recoveredLua = isolation_lua(**recovered);
                ASSERT_TRUE(recoveredLua) << recoveredLua.error().what();
                auto recoveredContext = (*recoveredLua)->create_context("/root-isolation.lua");
                ASSERT_TRUE(recoveredContext) << recoveredContext.error().what();
                ASSERT_TRUE(
                    expect_isolation_consumers(**recovered, *recoveredContext, "A", "A", "A"));
            }
            ASSERT_TRUE(expect_isolation_consumers(*rootA, *contextA, "A", "A", "A-written"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));

            auto listenerA = std::make_shared<TrackerListener>();
            auto listenerB = std::make_shared<TrackerListener>();
            auto subscriptionA = rootA->subscribe_reload(listenerA);
            auto subscriptionB = rootB->subscribe_reload(listenerB);
            {
                auto assetsA = rootA->assets();
                ASSERT_TRUE(assetsA) << assetsA.error().what();
                auto assetsB = rootB->assets();
                ASSERT_TRUE(assetsB) << assetsB.error().what();
                auto databaseA = rootA->content().get<TechDatabase>();
                ASSERT_TRUE(databaseA) << databaseA.error().what();
                auto databaseB = rootB->content().get<TechDatabase>();
                ASSERT_TRUE(databaseB) << databaseB.error().what();
                ASSERT_TRUE(write_isolation_assets(overlayA, "A-reloaded"));
                ASSERT_TRUE(write_isolation_assets(overlayB, "B-reloaded"));

                ASSERT_TRUE(rootA->reload());
                EXPECT_TRUE(listenerA->consume());
                EXPECT_FALSE(listenerB->consume());
                EXPECT_FALSE(luaA->script_loaded("/root-isolation.lua"));
                EXPECT_TRUE(luaB->script_loaded("/root-isolation.lua"));
                auto reloadedAssetsA = rootA->assets();
                ASSERT_TRUE(reloadedAssetsA) << reloadedAssetsA.error().what();
                auto reloadedDatabaseA = rootA->content().get<TechDatabase>();
                ASSERT_TRUE(reloadedDatabaseA) << reloadedDatabaseA.error().what();
                auto retainedAssetsB = rootB->assets();
                ASSERT_TRUE(retainedAssetsB) << retainedAssetsB.error().what();
                auto retainedDatabaseB = rootB->content().get<TechDatabase>();
                ASSERT_TRUE(retainedDatabaseB) << retainedDatabaseB.error().what();
                EXPECT_NE(reloadedAssetsA->get(), assetsA->get());
                EXPECT_NE(*reloadedDatabaseA, *databaseA);
                EXPECT_EQ(retainedAssetsB->get(), assetsB->get());
                EXPECT_EQ(*retainedDatabaseB, *databaseB);
                auto retainedTech = (*databaseA)->require_tech("root-isolation");
                ASSERT_TRUE(retainedTech) << retainedTech.error().what();
                EXPECT_EQ(*retainedTech->get().description, "A");
                // Existing closures follow their own owner's reloaded services, while
                // already instantiated Lua functions keep their original script body.
                ASSERT_TRUE(
                    expect_isolation_consumers(*rootA, *contextA, "A-reloaded", "A", "A-written"));
                auto reloadedContextA = luaA->create_context("/root-isolation.lua");
                ASSERT_TRUE(reloadedContextA) << reloadedContextA.error().what();
                ASSERT_TRUE(expect_isolation_consumers(*rootA, *reloadedContextA, "A-reloaded",
                                                       "A-reloaded", "A-written"));
                ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
                auto cachedContextB = luaB->create_context("/root-isolation.lua");
                ASSERT_TRUE(cachedContextB) << cachedContextB.error().what();
                ASSERT_TRUE(
                    expect_isolation_consumers(*rootB, *cachedContextB, "B", "B", "B-written"));
            }

            // Destroy all A script borrowers before A. B remains live throughout.
            contextA.reset();
            luaA.reset();
            subscriptionA.disconnect();
            rootA.reset();
            EXPECT_FALSE(listenerB->consume());
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-written"));
            ASSERT_TRUE(
                contextB->eval("root.setConfiguration('rootIsolationOwner', 'B-survives')"));
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *contextB, "B", "B", "B-survives"));
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B");
            ASSERT_TRUE(contextB->eval("sb.logInfo('root-isolation-log-B-survives'); "
                                       "sb.setLogMap('root-isolation', 'B-survives')"));
            EXPECT_EQ(rootB->log_map().get_value("root-isolation"), "B-survives");
            EXPECT_EQ(isolation_log_contains(logPathB, "root-isolation-log-B-survives"), true);
            EXPECT_EQ(isolation_log_contains(logPathA, "root-isolation-log-B-survives"), false);

            ASSERT_TRUE(rootB->reload());
            EXPECT_TRUE(listenerB->consume());
            EXPECT_FALSE(luaB->script_loaded("/root-isolation.lua"));
            ASSERT_TRUE(
                expect_isolation_consumers(*rootB, *contextB, "B-reloaded", "B", "B-survives"));
            auto reloadedContextB = luaB->create_context("/root-isolation.lua");
            ASSERT_TRUE(reloadedContextB) << reloadedContextB.error().what();
            ASSERT_TRUE(expect_isolation_consumers(*rootB, *reloadedContextB, "B-reloaded",
                                                   "B-reloaded", "B-survives"));
        }
        rootB.reset();
        EXPECT_EQ(isolation_stored_owner(settingsA.storageDirectory), "A-written");
        EXPECT_EQ(isolation_stored_owner(settingsB.storageDirectory), "B-survives");
    });

[[nodiscard]] std::expected<void, StarException>
write_isolation_material(String const& overlay, MaterialId material, String const& collisionKind) {
    // These are the required MaterialDatabase parser fields. Omit the optional
    // render profile: the consumer is the real headless world's collision path.
    auto content = Json(JsonObject{{"materialId", material},
                                   {"materialName", "root-isolation"},
                                   {"category", "materials"},
                                   {"collisionKind", collisionKind}})
                       .repr();
    if (!content)
        return std::unexpected(std::move(content.error()));
    return File::write_file(*content, File::relative_to(overlay, "root-isolation.material"));
}

[[nodiscard]] std::expected<void, StarException> place_isolation_material(WorldServer& world,
                                                                          Vec2I const& position,
                                                                          MaterialId material,
                                                                          bool collides) {
    auto generated = world.generate_region(RectI::with_size(position - Vec2I(4, 4), Vec2I(9, 9)));
    if (!generated)
        return std::unexpected(std::move(generated.error()));
    world.set_tile_protection_enabled(false);
    auto tile = world.modify_server_tile(position, true);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (!*tile)
        return std::unexpected(StarException("Isolation material tile is unavailable"));
    EXPECT_EQ((*tile)->get().foreground, EMPTY_MATERIAL_ID);
    if ((*tile)->get().foreground != EMPTY_MATERIAL_ID)
        return std::unexpected(StarException("Isolation material tile is not empty"));
    auto center = Vec2F(position) + Vec2F(0.5f, 0.5f);
    EXPECT_EQ(world.point_tile_collision(center), false);
    // Supply a legitimate attachment surface, then let WorldServer perform the
    // placement and derive its collision from this world's MaterialDatabase.
    (*tile)->get().background = STRUCTURE_MATERIAL_ID;
    auto placed =
        world.force_modify_tile(position,
                                PlaceMaterial{TileLayer::Foreground, material, MaterialHue(0)},
                                true);
    if (!placed)
        return std::unexpected(std::move(placed.error()));
    if (!*placed)
        return std::unexpected(StarException("Isolation material placement was rejected"));
    EXPECT_EQ(world.material(position, TileLayer::Foreground), material);
    EXPECT_EQ(world.point_tile_collision(center), collides);
    EXPECT_EQ(world.line_tile_collision(center - Vec2F(0.25f, 0), center + Vec2F(0.25f, 0)),
              collides);
    return {};
}

const GameTestRegistration
    MONSTER_DAMAGE_SOURCES("RootTest", "MonsterDamageSources", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Vec2I origin(1024, 1024);
        ASSERT_TRUE(
            (*world)->generate_region(RectI::with_size(origin - Vec2I(24, 5), Vec2I(48, 10))));

        auto database = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto variant =
            (*database)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant) << variant.error().what();
        auto animation = Json::parse_json(R"JSON({
    "transformationGroups":{"probe":{}},
    "animatedParts":{"parts":{"body":{"properties":{"transformationGroups":["probe"]}}}}
  })JSON");
        ASSERT_TRUE(animation) << animation.error().what();
        variant->animatorConfig = std::move(*animation);
        variant->animatorPartTags.clear();
        variant->scale = 1;
        auto parts = Json::parse_json(R"JSON({
    "omitted":{"anchorPart":"body","damageSource":{"damage":4,"line":[[0,0],[18,0]],"damageSourceKind":"omitted"}},
    "unchecked":{"anchorPart":"body","checkLineCollision":false,"bounces":"ignored","damageSource":{"damage":4,"line":[[0,0],[18,0]],"damageSourceKind":"unchecked"}},
    "ray":{"anchorPart":"body","checkLineCollision":true,"bounces":2,"damageSource":{"damage":4,"line":[[0,0],[18,0]],"knockback":[2,1],"sourceEntityId":61,"teamType":"enemy","teamNumber":7,"damageSourceKind":"ray"}},
    "poly":{"anchorPart":"body","checkLineCollision":"ignored","damageSource":{"damage":3,"poly":[[0,0],[1,0],[0,1]],"damageSourceKind":"poly"}},
    "shapeless":{"anchorPart":"not-a-part","damageSource":{"damage":5,"damageArea":null,"damageSourceKind":"shapeless"}},
    "brokenSource":{"anchorPart":"body","damageSource":{"damage":"invalid","damageArea":null}},
    "brokenTransform":{"anchorPart":"not-a-part","checkLineCollision":false,"damageSource":{"damage":4,"line":[[0,0],[18,0]]}},
    "brokenFlag":{"anchorPart":"body","checkLineCollision":"invalid","damageSource":{"damage":4,"line":[[0,0],[18,0]]}},
    "brokenBounces":{"anchorPart":"body","checkLineCollision":true,"bounces":"invalid","damageSource":{"damage":4,"line":[[0,0],[18,0]]}}
  })JSON");
        ASSERT_TRUE(parts) << parts.error().what();
        auto partMap = parts->as<JsonObject>();
        ASSERT_TRUE(partMap) << partMap.error().what();
        variant->animationDamageParts = std::move(*partMap);
        StringList partOrder;
        for (auto const& [name, config] : variant->animationDamageParts) {
            if (name == "ray" || name == "poly" || name == "shapeless")
                partOrder.push_back(name);
        }
        variant->touchDamageConfig =
            JsonObject{{"damage", 7},
                       {"poly", JsonArray{JsonArray{0, 0}, JsonArray{1, 0}, JsonArray{0, 1}}},
                       {"sourceEntityId", 62},
                       {"teamType", "enemy"},
                       {"teamNumber", 8},
                       {"damageSourceKind", "touch"}};
        variant->touchDamageMultiplier = 2;
        variant->damageTeamType = TeamType::Enemy;
        variant->damageTeam = 4;

        auto functions = root.content().get<FunctionDatabase>();
        ASSERT_TRUE(functions) << functions.error().what();
        auto power = (*functions)->function(variant->powerLevelFunction);
        ASSERT_TRUE(power) << power.error().what();
        constexpr float LEVEL = 2.5f;
        auto levelPower = (*power)->evaluate(LEVEL);
        ASSERT_TRUE(levelPower) << levelPower.error().what();
        {
            auto uninitialized = Monster::create(root, MonsterVariant(*variant));
            ASSERT_TRUE(uninitialized) << uninitialized.error().what();
            auto idleError = (*uninitialized)->damage_sources();
            ASSERT_FALSE(idleError);
            EXPECT_NE(std::string_view(idleError.error().what())
                          .find("Monster level is not initialized"),
                      std::string_view::npos);
        }
        auto monster = Monster::create(root, MonsterVariant(*variant), LEVEL);
        ASSERT_TRUE(monster) << monster.error().what();
        (*monster)->movement_controller().set_position(Vec2F(origin) + Vec2F(0.5f, 0.5f));
        ASSERT_TRUE((*world)->add_entity(*monster, 17));

        auto script = [&](String const& code) {
            auto result = (*monster)->eval_script(code + "\nreturn true");
            ASSERT_TRUE(result) << result.error().what();
            ASSERT_TRUE(*result);
        };
        auto query = [&] { return (*monster)->damage_sources(); };
        auto sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());
        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageParts({"omitted", "unchecked"})
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());

        // Inactive malformed templates must not poison another source or creation.
        // A false collision flag still requires resolving the line's live anchor.
        for (auto name : {"brokenSource", "brokenTransform", "brokenFlag", "brokenBounces"}) {
            SCOPED_TRACE(name);
            ASSERT_NO_FATAL_FAILURE(
                script(String(Star::format("monster.setDamageParts({{\"{}\"}})", name))));
            auto failed = query();
            auto retried = query();
            ASSERT_FALSE(failed);
            ASSERT_FALSE(retried);
            EXPECT_EQ(std::string_view(failed.error().what()),
                      std::string_view(retried.error().what()));
            if (std::string_view(name) == "brokenTransform")
                EXPECT_NE(std::string_view(failed.error().what()).find("not-a-part"),
                          std::string_view::npos);
        }
        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageOnTouch(true)
    monster.setDamageParts({"omitted", "unchecked", "ray", "poly", "shapeless"})
    monster.setDamageSources({{damage=9, line={{0,0},{1,0}}, damageSourceKind="script", sourceEntityId=60, teamType="enemy", teamNumber=6}})
  )LUA"));

        struct Segment {
            Line2F line;
            Vec2F knockback;
        };
        auto checkSources = [&](List<DamageSource> const& damage, std::span<Segment const> segments,
                                float statusPower, bool changed) {
            ASSERT_EQ(damage.size(), 4 + segments.size());
            auto const& scriptSource = damage[0];
            EXPECT_EQ(scriptSource.damageSourceKind,
                      std::string_view(changed ? "scriptChanged" : "script"));
            EXPECT_EQ(scriptSource.damage, changed ? 11 : 9);
            EXPECT_EQ(scriptSource.sourceEntityId, changed ? 63 : 60);
            EXPECT_EQ(scriptSource.team, changed ? EntityDamageTeam(TeamType::Passive)
                                                 : EntityDamageTeam(TeamType::Enemy, 6));

            auto const& touch = damage[1];
            EXPECT_EQ(touch.damageSourceKind, "touch");
            EXPECT_FLOAT_EQ(touch.damage,
                            7.0f * (2.0f * static_cast<float>(*levelPower) * statusPower));
            EXPECT_EQ(touch.sourceEntityId, 17);
            EXPECT_EQ(touch.team, changed ? EntityDamageTeam(TeamType::Friendly, 9)
                                          : EntityDamageTeam(TeamType::Enemy, 4));
            ASSERT_TRUE(std::holds_alternative<PolyF>(touch.damageArea));
            auto const& touchPoly = std::get<PolyF>(touch.damageArea);
            EXPECT_TRUE(touchPoly.contains(changed ? Vec2F(-0.25f, 0.25f) : Vec2F(0.25f, 0.25f)));
            EXPECT_FALSE(touchPoly.contains(changed ? Vec2F(0.25f, 0.25f) : Vec2F(-0.25f, 0.25f)));

            std::size_t next = 2;
            for (auto const& part : partOrder) {
                if (part == "ray") {
                    for (auto const& segment : segments) {
                        auto const& ray = damage[next++];
                        EXPECT_EQ(ray.damageSourceKind, part);
                        EXPECT_FLOAT_EQ(ray.damage,
                                        4.0f * (static_cast<float>(*levelPower) * statusPower));
                        EXPECT_EQ(ray.sourceEntityId, 61);
                        EXPECT_EQ(ray.team, EntityDamageTeam(TeamType::Enemy, 7));
                        ASSERT_TRUE(std::holds_alternative<Line2F>(ray.damageArea));
                        ASSERT_TRUE(std::holds_alternative<Vec2F>(ray.knockback));
                        auto const& line = std::get<Line2F>(ray.damageArea);
                        auto const& knockback = std::get<Vec2F>(ray.knockback);
                        EXPECT_NEAR(line.min()[0], segment.line.min()[0], 0.0002f);
                        EXPECT_NEAR(line.min()[1], segment.line.min()[1], 0.0002f);
                        EXPECT_NEAR(line.max()[0], segment.line.max()[0], 0.0002f);
                        EXPECT_NEAR(line.max()[1], segment.line.max()[1], 0.0002f);
                        EXPECT_NEAR(knockback[0], segment.knockback[0], 0.00001f);
                        EXPECT_NEAR(knockback[1], segment.knockback[1], 0.00001f);
                    }
                } else {
                    auto const& source = damage[next++];
                    EXPECT_EQ(source.damageSourceKind, part);
                    EXPECT_FLOAT_EQ(source.damage,
                                    (part == "poly" ? 3.0f : 5.0f) *
                                        (static_cast<float>(*levelPower) * statusPower));
                    EXPECT_EQ(source.sourceEntityId, NULL_ENTITY_ID);
                    EXPECT_EQ(source.team, EntityDamageTeam(TeamType::Passive));
                    if (part == "poly") {
                        ASSERT_TRUE(std::holds_alternative<PolyF>(source.damageArea));
                        EXPECT_TRUE(
                            std::get<PolyF>(source.damageArea)
                                .contains(changed ? Vec2F(1.75f, 2.25f) : Vec2F(0.25f, 0.25f)));
                    } else {
                        EXPECT_TRUE(std::holds_alternative<std::monostate>(source.damageArea));
                    }
                }
            }
        };
        constexpr float STATUS_POWER = 1;
        ASSERT_NO_FATAL_FAILURE(script("assert(status.stat('powerMultiplier') == 1)"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array clearSegments{Segment{Line2F({0, 0}, {18, 0}), {2, 1}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, clearSegments, STATUS_POWER, false));

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        (*world)->set_tile_protection_enabled(false);
        for (int wallX : {-4, 4}) {
            auto position = origin + Vec2I(wallX, 0);
            auto tile = (*world)->modify_server_tile(position, true);
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().background = STRUCTURE_MATERIAL_ID;
            auto placed = (*world)->force_modify_tile(position,
                                                      PlaceMaterial{TileLayer::Foreground, *dirt,
                                                                    MaterialHue(0),
                                                                    TileCollisionOverride::Block},
                                                      true);
            ASSERT_TRUE(placed && *placed);
        }
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array bouncedSegments{Segment{Line2F({0, 0}, {3.5f, 0}), {2, 1}},
                                   Segment{Line2F({3.5f, 0}, {-3.5f, 0}), {-2, -1}},
                                   Segment{Line2F({-3.5f, 0}, {3.5f, 0}), {2, 1}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, bouncedSegments, STATUS_POWER, false));

        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    animator.translateTransformationGroup("probe", {0, 2})
    animator.setFlipped(true, 1)
    mcontroller.setRotation(math.pi / 2)
    monster.setDamageTeam({type="friendly", team=9})
    status.setPersistentEffects("probe", {{stat="powerMultiplier", amount=0.75}})
    assert(status.stat("powerMultiplier") == 1.75)
    monster.setDamageSources({{damage=11, line={{0,0},{1,0}}, damageSourceKind="scriptChanged", sourceEntityId=63}})
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        std::array movedSegments{Segment{Line2F({2, 2}, {-16, 2}), {-2, 3}}};
        ASSERT_NO_FATAL_FAILURE(checkSources(*sources, movedSegments, 1.75f, true));

        ASSERT_NO_FATAL_FAILURE(script(R"LUA(
    monster.setDamageOnTouch(false)
    monster.setDamageParts({})
    monster.setDamageSources()
    status.clearPersistentEffects("probe")
  )LUA"));
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        EXPECT_TRUE(sources->empty());

        // A level arriving through the existing wire path must change a warm query's
        // level scaling, even when the receiver reuses the same touch template.
        constexpr float NEW_LEVEL = 6.5f;
        auto newLevelPower = (*power)->evaluate(NEW_LEVEL);
        ASSERT_TRUE(newLevelPower) << newLevelPower.error().what();
        ASSERT_NE(*newLevelPower, *levelPower);
        variant->touchDamageConfig = JsonObject{{"damage", "invalid"}, {"damageArea", Json()}};
        auto donor = Monster::create(root, std::move(*variant), NEW_LEVEL);
        ASSERT_TRUE(donor) << donor.error().what();
        ASSERT_TRUE((*world)->add_entity(*donor, 18));
        auto inactive = (*donor)->damage_sources();
        ASSERT_TRUE(inactive) << inactive.error().what();
        EXPECT_TRUE(inactive->empty());
        auto enabled = (*donor)->eval_script("monster.setDamageOnTouch(true); return true");
        ASSERT_TRUE(enabled && *enabled);
        EXPECT_FALSE((*donor)->damage_sources());
        auto state = (*donor)->write_net_state();
        ASSERT_TRUE(state) << state.error().what();
        ASSERT_TRUE((*monster)->read_net_state(state->first));
        EXPECT_EQ((*monster)->monster_level(), NEW_LEVEL);
        sources = query();
        ASSERT_TRUE(sources) << sources.error().what();
        ASSERT_EQ(sources->size(), 1u);
        EXPECT_EQ(sources->front().damageSourceKind, "touch");
        EXPECT_FLOAT_EQ(sources->front().damage,
                        7.0f * (2.0f * static_cast<float>(*newLevelPower) * STATUS_POWER));
    });

const GameTestRegistration
    MONSTER_APPEARANCE("RootTest", "MonsterAppearanceScaleAndPalettes", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "monster-appearance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(
            write_isolation_modules(overlay,
                                    {{"appearance-probe.animation", R"JSON({
      "animatedParts":{"parts":{"body":{"properties":{"image":"<partImage>"}}}}
    })JSON"},
                                     {"appearance-probe.monstertype", R"JSON({
      "type":"appearance-probe","categories":["appearance-probe"],"parts":["body"],
      "animation":"appearance-probe.animation",
      "baseParameters":{
        "scripts":[],"scale":1,"metaBoundBox":[-8,-8,8,8],"mouthOffset":[0,0],"feetOffset":[0,0],
        "colors":"appearance-palette",
        "movementSettings":{
          "standingPoly":[[-1,-2],[1,-2],[1,2],[-1,2]],
          "crouchingPoly":[[-1,-1],[1,-1],[1,1],[-1,1]]
        },
        "statusSettings":{"minimumLiquidStatusEffectPercentage":1,
          "appliesEnvironmentStatusEffects":false,"appliesWeatherStatusEffects":false}
      }
    })JSON"},
                                     {"appearance-probe.monsterpart", R"JSON({
      "name":"body","category":"appearance-probe","type":"body","frames":{"body":"appearance-probe.png"}
    })JSON"},
                                     {"appearance-palette.monstercolors", R"JSON({
      "name":"appearance-palette","swaps":[{"ff0000":"0000ff","00ff00":"ffff00"}]
    })JSON"},
                                     {"appearance-empty.monstercolors",
                                      R"JSON({"name":"appearance-empty","swaps":[{}]})JSON"}}));

        std::array sourcePixels{Vec4B(255, 0, 0, 255), Vec4B(0, 255, 0, 255)};
        std::array palettePixels{Vec4B(0, 0, 255, 255), Vec4B(255, 255, 0, 255)};
        std::array explicitPixels{Vec4B(255, 0, 255, 255), sourcePixels[1]};
        Image image(2, 1, PixelFormat::RGBA32);
        ASSERT_TRUE(image.set(0, 0, sourcePixels[0]));
        ASSERT_TRUE(image.set(1, 0, sourcePixels[1]));
        Buffer png;
        ASSERT_TRUE(image.write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "appearance-probe.png")));

        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();

        auto checkPortrait = [&](std::expected<List<Drawable>, StarException> const& portrait,
                                 float scale, std::array<Vec4B, 2> const& colors) {
            ASSERT_TRUE(portrait) << portrait.error().what();
            ASSERT_EQ(portrait->size(), 1u);
            auto const& drawable = portrait->front();
            ASSERT_TRUE(drawable.is_image());
            auto const& path = drawable.image_part().image;
            EXPECT_EQ(path.basePath, "/appearance-probe.png");
            EXPECT_EQ(path.directives.empty(), colors == sourcePixels);
            auto bounds = drawable.bound_box(**metadata, false);
            ASSERT_TRUE(bounds) << bounds.error().what();
            EXPECT_FLOAT_EQ(bounds->width(), 2 * scale);
            EXPECT_FLOAT_EQ(bounds->height(), scale);
            auto decoded = (*assets)->image(path);
            ASSERT_TRUE(decoded) << decoded.error().what();
            for (unsigned x = 0; x != colors.size(); ++x) {
                auto pixel = (*decoded)->get(x, 0);
                ASSERT_TRUE(pixel) << pixel.error().what();
                EXPECT_EQ(*pixel, colors[x]);
            }
        };

        auto base = (*database)->monster_variant("appearance-probe", 53);
        ASSERT_TRUE(base) << base.error().what();
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*database)->monster_portrait(*base), 1.0f, palettePixels));
        JsonObject overrides{{"scale", 2.5f}, {"colorSwap", JsonObject{{"ff0000", "ff00ff"}}}};
        auto monster = (*database)->create_monster(*base, 1.0f, overrides);
        ASSERT_TRUE(monster) << monster.error().what();
        EXPECT_EQ((*monster)->collision_area(), RectF(-2.5f, -5, 2.5f, 5));
        auto& movement = (*monster)->movement_controller();
        ASSERT_TRUE(movement.load_state(JsonObject{{"position", JsonArray{0, 0}},
                                                   {"velocity", JsonArray{0, 0}},
                                                   {"rotation", 0.0f},
                                                   {"movingDirection", "left"},
                                                   {"facingDirection", "left"},
                                                   {"crouching", true}}));
        ASSERT_TRUE(movement.update_base_parameters(ActorMovementParameters{}));
        EXPECT_EQ((*monster)->collision_area(), RectF(-2.5f, -2.5f, 2.5f, 2.5f));
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*monster)->portrait(PortraitMode::Full), 2.5f, explicitPixels));
        auto generated = (*database)->monster_variant("appearance-probe", 53, overrides);
        ASSERT_TRUE(generated) << generated.error().what();
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*database)->monster_portrait(*generated), 2.5f, explicitPixels));

        for (auto const& empty : {JsonObject{{"colorSwap", JsonObject{}}},
                                  JsonObject{{"colors", "appearance-empty"}}}) {
            auto variant = (*database)->monster_variant("appearance-probe", 53, empty);
            ASSERT_TRUE(variant) << variant.error().what();
            ASSERT_NO_FATAL_FAILURE(
                checkPortrait((*database)->monster_portrait(*variant), 1.0f, sourcePixels));
            auto entity = (*database)->create_monster(std::move(*variant), 1.0f);
            ASSERT_TRUE(entity) << entity.error().what();
            ASSERT_NO_FATAL_FAILURE(
                checkPortrait((*entity)->portrait(PortraitMode::Full), 1.0f, sourcePixels));
        }

        auto cached = (*database)->monster_variant("appearance-probe", 53);
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_FALSE(cached->colorSwap);
        auto cachedEntity = (*database)->create_monster(*cached, 1.0f);
        ASSERT_TRUE(cachedEntity) << cachedEntity.error().what();
        EXPECT_EQ((*cachedEntity)->collision_area(), RectF(-1, -2, 1, 2));
        ASSERT_NO_FATAL_FAILURE(
            checkPortrait((*cachedEntity)->portrait(PortraitMode::Full), 1.0f, palettePixels));

        auto withDefault =
            (*database)->monster_variant("appearance-probe", 53, JsonObject{{"colors", "default"}});
        ASSERT_TRUE(withDefault) << withDefault.error().what();
        auto withMissing =
            (*database)->monster_variant("appearance-probe", 53,
                                         JsonObject{{"colors", "appearance-missing"}});
        ASSERT_TRUE(withMissing) << withMissing.error().what();
        auto defaultPortrait = (*database)->monster_portrait(*withDefault);
        auto fallbackPortrait = (*database)->monster_portrait(*withMissing);
        ASSERT_TRUE(defaultPortrait) << defaultPortrait.error().what();
        ASSERT_TRUE(fallbackPortrait) << fallbackPortrait.error().what();
        ASSERT_EQ(defaultPortrait->size(), 1u);
        ASSERT_EQ(fallbackPortrait->size(), 1u);
        EXPECT_TRUE(defaultPortrait->front().image_part() ==
                    fallbackPortrait->front().image_part());

        // An empty list defines no palette; unlike [{}], it cannot supply a fallback.
        // Override the real default asset in the test's private source only.
        auto paletteAssets = (*assets)->scan_extension("monstercolors");
        ASSERT_TRUE(paletteAssets) << paletteAssets.error().what();
        std::optional<String> defaultPath;
        for (auto const& asset : paletteAssets->get()) {
            auto config = (*assets)->json(asset.string());
            ASSERT_TRUE(config) << config.error().what();
            if (!config->is_null() && config->get<String>("name") == String("default")) {
                auto relativePath = asset.string().substr(1);
                ASSERT_TRUE(relativePath) << relativePath.error().what();
                defaultPath = File::relative_to(overlay, *relativePath);
                break;
            }
        }
        ASSERT_TRUE(defaultPath);
        ASSERT_TRUE(File::create_directories(File::dir_name(*defaultPath)));
        ASSERT_TRUE(
            File::write_file(String(R"JSON({"name":"default","swaps":[]})JSON"), *defaultPath));
        ASSERT_TRUE((*root)->reload());
        auto reloaded = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(reloaded) << reloaded.error().what();
        for (auto const& swaps : {JsonObject{{"ff0000", "ff00ff"}}, JsonObject{}}) {
            auto missing = (*reloaded)->monster_variant("appearance-probe", 53,
                                                        JsonObject{{"colors", "appearance-missing"},
                                                                   {"colorSwap", swaps}});
            ASSERT_TRUE(missing) << missing.error().what();
            auto portraitError = (*reloaded)->monster_portrait(*missing);
            auto entityError = (*reloaded)->create_monster(std::move(*missing), 1.0f);
            ASSERT_FALSE(portraitError);
            ASSERT_FALSE(entityError);
            EXPECT_EQ(entityError.error().what(), portraitError.error().what());
            EXPECT_NE(std::string_view(entityError.error().what()).find("default"),
                      std::string_view::npos);
        }

        auto malformed =
            (*reloaded)->monster_variant("appearance-probe", 53,
                                         JsonObject{{"colors", false},
                                                    {"colorSwap",
                                                     JsonObject{{"ff0000", "ff00ff"}}}});
        ASSERT_TRUE(malformed) << malformed.error().what();
        auto invalidColors = malformed->parameters.get<String>("colors", "default");
        auto portraitError = (*reloaded)->monster_portrait(*malformed);
        auto entityError = (*reloaded)->create_monster(std::move(*malformed), 1.0f);
        ASSERT_FALSE(invalidColors);
        ASSERT_FALSE(portraitError);
        ASSERT_FALSE(entityError);
        EXPECT_EQ(entityError.error().what(), invalidColors.error().what());
        EXPECT_EQ(portraitError.error().what(), invalidColors.error().what());
    });

const GameTestRegistration
    SIMULTANEOUS_WORLD_MATERIALS("RootTest", "SimultaneousWorldMaterials", [](GameTest& fixture) {
        // Select a genuinely unused real ID, rather than assuming a mod collection
        // leaves a hard-coded material slot free.
        auto materials = fixture.root().content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        MaterialId material = 0;
        while (material < FIRST_META_MATERIAL_ID && (*materials)->is_valid_material_id(material))
            ++material;
        ASSERT_LT(material, FIRST_META_MATERIAL_ID);

        auto directoryA = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directoryA) << directoryA.error().what();
        auto cleanupA = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directoryA)); });
        auto directoryB = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directoryB) << directoryB.error().what();
        auto cleanupB = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directoryB)); });
        auto settingsA = isolation_settings(fixture.root_settings(), *directoryA, "A");
        ASSERT_TRUE(settingsA) << settingsA.error().what();
        auto settingsB = isolation_settings(fixture.root_settings(), *directoryB, "B");
        ASSERT_TRUE(settingsB) << settingsB.error().what();
        auto overlayA = File::relative_to(*directoryA, "assets");
        auto overlayB = File::relative_to(*directoryB, "assets");
        ASSERT_TRUE(write_isolation_material(overlayA, material, "block"));
        ASSERT_TRUE(write_isolation_material(overlayB, material, "none"));

        auto createdA = Root::create(*settingsA);
        ASSERT_TRUE(createdA) << createdA.error().what();
        auto rootA = std::move(*createdA);
        rootA->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto createdB = Root::create(*settingsB);
        ASSERT_TRUE(createdB) << createdB.error().what();
        auto rootB = std::move(*createdB);
        rootB->logger().add_sink(std::make_shared<RootIsolationErrorSink>());
        auto storageA = File::ephemeral_file(rootA->random());
        ASSERT_TRUE(storageA) << storageA.error().what();
        auto createdWorldA = WorldServer::create(*rootA, Vec2U(2048, 2048), std::move(*storageA));
        ASSERT_TRUE(createdWorldA) << createdWorldA.error().what();
        auto worldA = std::move(*createdWorldA);
        auto closeWorldA = make_scope_exit([&] {
            if (worldA)
                EXPECT_TRUE(worldA->close());
        });
        auto storageB = File::ephemeral_file(rootB->random());
        ASSERT_TRUE(storageB) << storageB.error().what();
        auto createdWorldB = WorldServer::create(*rootB, Vec2U(2048, 2048), std::move(*storageB));
        ASSERT_TRUE(createdWorldB) << createdWorldB.error().what();
        auto worldB = std::move(*createdWorldB);
        auto closeWorldB = make_scope_exit([&] { EXPECT_TRUE(worldB->close()); });
        {
            auto materialsA = rootA->content().get<MaterialDatabase>();
            ASSERT_TRUE(materialsA) << materialsA.error().what();
            auto materialsB = rootB->content().get<MaterialDatabase>();
            ASSERT_TRUE(materialsB) << materialsB.error().what();
            EXPECT_EQ((*materialsA)->material_id("root-isolation"), material);
            EXPECT_EQ((*materialsB)->material_id("root-isolation"), material);
        }

        // Identical material IDs and placement requests produce different actual
        // world collision behavior, not merely different catalog properties.
        ASSERT_TRUE(place_isolation_material(*worldA, Vec2I(1024, 1024), material, true));
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1024, 1024), material, false));
        ASSERT_TRUE(write_isolation_material(overlayA, material, "none"));
        ASSERT_TRUE(write_isolation_material(overlayB, material, "block"));
        ASSERT_TRUE(rootA->reload());
        ASSERT_TRUE(place_isolation_material(*worldA, Vec2I(1032, 1024), material, false));
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1032, 1024), material, false));

        ASSERT_TRUE(worldA->close());
        worldA.reset();
        rootA.reset();
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1040, 1024), material, false));
        ASSERT_TRUE(rootB->reload());
        ASSERT_TRUE(place_isolation_material(*worldB, Vec2I(1048, 1024), material, true));
    });

const GameTestRegistration ITEM_SHARED_BUILDER_SEEDS(
    "ItemDatabaseTest", "SharedBuilderSeedsUseRequestIdentity", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(directory.has_value(), "creating the builder fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)),
                            "removing the builder fixture directory");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "item-seed-probe");
        if (!GameTest::check(settings.has_value(), "configuring the builder fixture"))
            return;
        auto written = write_isolation_modules(File::relative_to(*directory, "assets"),
                                               {{"item-seed-probe.item", R"({
      "itemName":"item-seed-probe","rarity":"common","maxStack":10,"builder":"/item-seed-probe.lua"
    })"},
                                                {"item-seed-probe.lua", R"LUA(
      function build(_, config, parameters, level, seed)
        local builds = root.getConfiguration("itemSeedProbeBuilds") + 1
        root.setConfiguration("itemSeedProbeBuilds", builds)
        parameters.buildLevel = level
        if parameters.seedMode == "retain" then
          parameters.seed = seed
        elseif parameters.seedMode == "generate" then
          parameters.wasSeeded = seed ~= nil
          -- Disjoint ranges let the test observe fresh random draws without collision risk.
          parameters.seed = seed or builds * 1000 + sb.makeRandomSource():randInt(0, 999)
        end
        return config, parameters
      end
    )LUA"}});
        if (!GameTest::check(written.has_value(), "writing the builder fixture assets"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!GameTest::check(root.has_value(), "creating the builder fixture root"))
            return;
        auto configuration = (*root)->configuration();
        if (!GameTest::check(configuration && (*configuration)->set("itemSeedProbeBuilds", 0),
                             "initializing the Lua build counter"))
            return;
        auto database = (*root)->content().get<ItemDatabase>();
        if (!GameTest::check(database.has_value(), "loading the builder fixture item database"))
            return;
        auto validItem = [](std::expected<std::shared_ptr<Item>, StarException> const& result) {
            return result && *result && (*result)->name() == "item-seed-probe";
        };

        auto ignore = ItemDescriptor::create("item-seed-probe", 1);
        auto retain =
            ItemDescriptor::create("item-seed-probe", 1, JsonObject{{"seedMode", "retain"}});
        auto generate =
            ItemDescriptor::create("item-seed-probe", 1, JsonObject{{"seedMode", "generate"}});
        if (!GameTest::check(ignore && retain && generate, "creating the seed probe descriptors"))
            return;
        auto& db = **database;
        auto ignored = db.item_shared(*ignore, {}, 0);
        if (!GameTest::check(validItem(ignored),
                             "running the builder that discards the explicit seed"))
            return;
        GameTest::check(db.item_shared(*ignore, {}, 0) == *ignored &&
                            (*configuration)->get("itemSeedProbeBuilds") == Json(1),
                        "the same explicit seed hits before invoking a builder that discards it");
        auto unseeded = db.item_shared(*ignore);
        GameTest::check(validItem(unseeded) && *unseeded != *ignored &&
                            db.item_shared(*ignore) == *unseeded,
                        "a seedless result remains cacheable but cannot alias explicit seed zero");
        auto otherSeed = db.item_shared(*ignore, {}, 1);
        GameTest::check(validItem(otherSeed) && *otherSeed != *ignored &&
                            db.item_shared(*ignore, {}, 1) == *otherSeed,
                        "distinct explicit seeds do not alias even when the builder ignores them");
        auto otherCount = db.item_shared(ignore->with_count(2), {}, 0);
        GameTest::check(validItem(otherCount) && *otherCount != *ignored &&
                            (*otherCount)->count() == 2 && (*ignored)->count() == 1,
                        "shared requests with different counts do not alias");
        auto otherLevel = db.item_shared(*ignore, 2.0f, 0);
        GameTest::check(validItem(otherLevel) && *otherLevel != *ignored &&
                            (*otherLevel)->parameters().get<double>("buildLevel") == 2.0,
                        "shared requests with different levels do not alias");

        auto retained = db.item_shared(*retain, {}, 17);
        GameTest::check(validItem(retained) &&
                            (*retained)->parameters().get<std::uint64_t>("seed") == 17u &&
                            db.item_shared(*retain, {}, 17) == *retained,
                        "an explicit seed still hits when the builder retains it");
        auto first = db.item_shared(*generate);
        auto second = db.item_shared(*generate);
        if (!GameTest::check(validItem(first) && validItem(second),
                             "running the unseeded random builder twice"))
            return;
        auto firstSeed = (*first)->parameters().get<std::uint64_t>("seed");
        auto secondSeed = (*second)->parameters().get<std::uint64_t>("seed");
        if (!GameTest::check(firstSeed && secondSeed && *firstSeed != *secondSeed &&
                                 *first != *second,
                             "unseeded generation runs again and preserves its fresh seed"))
            return;
        auto explicitGeneratedSeed = db.item_shared(*generate, {}, *firstSeed);
        if (!GameTest::check(validItem(explicitGeneratedSeed) && *explicitGeneratedSeed != *first &&
                                 (*explicitGeneratedSeed)->parameters().get<bool>("wasSeeded") ==
                                     true &&
                                 (*explicitGeneratedSeed)
                                         ->parameters()
                                         .get<std::uint64_t>("seed") == *firstSeed &&
                                 db.item_shared(*generate, {}, *firstSeed) ==
                                     *explicitGeneratedSeed,
                             "an unseeded result cannot populate the cache entry for the seed it "
                             "generated"))
            return;
        auto third = db.item_shared(*generate);
        if (!GameTest::check(validItem(third),
                             "running the unseeded random builder after an explicit cache hit"))
            return;
        auto thirdSeed = (*third)->parameters().get<std::uint64_t>("seed");
        GameTest::check(thirdSeed && *thirdSeed != *firstSeed && *thirdSeed != *secondSeed &&
                            *third != *explicitGeneratedSeed &&
                            (*third)->parameters().get<bool>("wasSeeded") == false,
                        "caching an explicit result does not stop later unseeded generation");
    });

const GameTestRegistration
    ANIMATOR_PART_DRAWABLE_FIRST_ADD("AnimatorTest", "PartDrawableFirstAdd", [](GameTest& fixture) {
        auto config =
            Json::parse_json(R"JSON({"animatedParts":{"parts":{"body":{"properties":{}}}}})JSON");
        ASSERT_TRUE(config) << config.error().what();
        for (bool scripted : {false, true}) {
            for (bool emptyFirst : {false, true}) {
                SCOPED_TRACE(scripted ? "scripted" : "networked");
                SCOPED_TRACE(emptyFirst ? "empty first add" : "nonempty first add");
                auto created = NetworkedAnimator::create(fixture.root(), *config);
                ASSERT_TRUE(created) << created.error().what();
                auto animator = std::move(*created);
                auto callbacks =
                    scripted
                        ? lua_bindings::make_scripted_animator_callbacks(*animator,
                                                                         [](String const&,
                                                                            Json const& fallback)
                                                                             -> std::expected<
                                                                                 Json,
                                                                                 StarException> {
                                                                             return fallback;
                                                                         })
                        : lua_bindings::make_networked_animator_callbacks(*animator);
                ASSERT_TRUE(callbacks) << callbacks.error().what();
                auto engine = LuaEngine::create();
                ASSERT_TRUE(engine) << engine.error().what();
                (*engine)->set_execution_host(std::make_unique<LuaExecutionScope>(fixture.root()));
                auto contextResult = (*engine)->create_context();
                ASSERT_TRUE(contextResult) << contextResult.error().what();
                auto context = std::move(*contextResult);
                ASSERT_TRUE(context.set_callbacks("animator", *callbacks));

                auto widths = [&]() -> std::expected<std::vector<float>, StarException> {
                    auto drawables = animator->drawables();
                    if (!drawables)
                        return std::unexpected(std::move(drawables.error()));
                    std::vector<float> result;
                    for (auto const& drawable : *drawables) {
                        auto json = drawable.to_json();
                        if (!json)
                            return std::unexpected(std::move(json.error()));
                        auto width = json->get<float>("width");
                        if (!width)
                            return std::unexpected(std::move(width.error()));
                        result.push_back(*width);
                    }
                    return result;
                };
                if (emptyFirst) {
                    ASSERT_TRUE(context.load("animator.addPartJsonDrawables('body', {})"));
                    auto output = widths();
                    ASSERT_TRUE(output) << output.error().what();
                    EXPECT_TRUE(output->empty());
                }
                ASSERT_TRUE(context.load(
                    R"LUA(animator.addPartJsonDrawables('body', {{line = {{0,0}, {1,1}}, width = 11}}))LUA"));
                auto firstOutput = widths();
                ASSERT_TRUE(firstOutput) << firstOutput.error().what();
                EXPECT_EQ(*firstOutput, (std::vector<float>{11}));
                ASSERT_TRUE(context.load(
                    R"LUA(animator.addPartJsonDrawables('body', {{line = {{0,0}, {2,2}}, width = 22}}))LUA"));
                auto appendedOutput = widths();
                ASSERT_TRUE(appendedOutput) << appendedOutput.error().what();
                EXPECT_EQ(*appendedOutput, (std::vector<float>{11, 22}));

                for (std::string_view operation :
                     {"addPartJsonDrawables", "setPartJsonDrawables"}) {
                    String script =
                        String("animator.") + operation +
                        R"LUA(('body', {{line = {{0,0}, {3,3}}, width = 33}, {line = {{0,0}, {4,4}}, width = 'invalid'}}))LUA";
                    auto failed = context.load(script);
                    EXPECT_FALSE(failed);
                    EXPECT_EQ(context.eval<int>("6 * 7"), 42);
                    auto output = widths();
                    ASSERT_TRUE(output) << output.error().what();
                    EXPECT_EQ(*output, (std::vector<float>{11, 22}));
                }
            }
        }
    });

// Use authored items with actual handedness instead of test-only overrides.
std::expected<std::shared_ptr<Item>, StarException>
hud_authored_item(ItemDatabase const& database, ItemType requiredType, bool twoHanded) {
    auto names = database.all_items();
    names.sort();
    for (auto const& name : names) {
        auto type = database.item_type(name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type != requiredType)
            continue;
        auto item = database.from_json(name);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (*item && (*item)->two_handed() == twoHanded)
            return *item;
    }
    return std::unexpected(ItemException("HUD inventory regression requires an authored item with "
                                         "the requested type and handedness"));
}

std::expected<BagSlot, StarException>
hud_item_bag_slot(Root& root, PlayerInventory const& inventory, std::shared_ptr<Item> const& item) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config:inventory.itemBags");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto bags = config->as<JsonObject>();
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    auto names = bags->keys();
    names.sort();
    for (auto const& name : names) {
        auto bag = inventory.bag_contents(name);
        if (!bag || bag->size() < 2)
            continue;
        auto allowed = inventory.item_allowed_in_bag(item, name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed)
            // An empty earlier slot must not steal the cursor's native return slot.
            return BagSlot{name, static_cast<std::uint8_t>(bag->size() - 1)};
    }
    return std::unexpected(
        ItemException("HUD inventory regression requires a configured accepting bag"));
}

const GameTestRegistration HUD_INVENTORY_LINKS(
    "HudDomainTest", "InventoryLinksPreserveCursorOwnership", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto created = PlayerInventory::create(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& inventory = **created;
        ASSERT_GE(inventory.custom_bar_indexes(), 2u);
        auto expectSlot =
            [](std::expected<std::optional<InventorySlot>, StarException> const& actual,
               std::optional<InventorySlot> const& expected) {
                ASSERT_TRUE(actual) << actual.error().what();
                EXPECT_TRUE(*actual == expected);
            };
        auto expectItem = [](std::expected<std::shared_ptr<Item>, StarException> const& actual,
                             Json const& descriptor) {
            ASSERT_TRUE(actual) << actual.error().what();
            if (descriptor.is_null()) {
                EXPECT_FALSE(*actual);
                return;
            }
            ASSERT_TRUE(*actual);
            EXPECT_EQ((*actual)->descriptor().to_json(), descriptor);
        };
        auto oneHanded = hud_authored_item(**database, ItemType::Consumable, false);
        ASSERT_TRUE(oneHanded) << oneHanded.error().what();
        auto twoHanded = hud_authored_item(**database, ItemType::MiningTool, true);
        ASSERT_TRUE(twoHanded) << twoHanded.error().what();
        Json const oneDescriptor = (*oneHanded)->descriptor().to_json();
        Json const twoDescriptor = (*twoHanded)->descriptor().to_json();
        auto oneSlot = hud_item_bag_slot(root, inventory, *oneHanded);
        auto twoSlot = hud_item_bag_slot(root, inventory, *twoHanded);
        ASSERT_TRUE(oneSlot) << oneSlot.error().what();
        ASSERT_TRUE(twoSlot) << twoSlot.error().what();
        if (*oneSlot == *twoSlot)
            --twoSlot->index;
        ASSERT_EQ(inventory.set_item(*oneSlot, *oneHanded), true);
        ASSERT_EQ(inventory.set_item(*twoSlot, *twoHanded), true);
        ASSERT_TRUE(inventory.set_custom_bar_secondary_slot(1, InventorySlot(*oneSlot)));
        ASSERT_TRUE(inventory.shift_swap(*oneSlot));
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(SwapSlot())));
        ASSERT_TRUE(inventory.link_custom_bar_swap(0, false));
        EXPECT_FALSE(inventory.swap_slot_item());
        expectItem(inventory.items_at(*oneSlot), oneDescriptor);
        expectSlot(inventory.custom_bar_secondary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));

        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(1, InventorySlot(*twoSlot)));
        ASSERT_TRUE(inventory.shift_swap(*twoSlot));
        auto beforeInvalid = inventory.store();
        ASSERT_TRUE(beforeInvalid) << beforeInvalid.error().what();
        for (bool primary : {false, true}) {
            EXPECT_FALSE(inventory.link_custom_bar_swap(inventory.custom_bar_indexes(), primary));
            EXPECT_FALSE(inventory.clear_custom_bar_link(inventory.custom_bar_indexes(), primary));
            auto afterInvalid = inventory.store();
            ASSERT_TRUE(afterInvalid) << afterInvalid.error().what();
            EXPECT_EQ(*afterInvalid, *beforeInvalid);
        }
        // Dropping onto the right half redirects a two-handed tool to primary,
        // returns it to its exact bag slot, and retargets all existing cursor links.
        ASSERT_TRUE(inventory.link_custom_bar_swap(0, false));
        EXPECT_FALSE(inventory.swap_slot_item());
        expectItem(inventory.items_at(*twoSlot), twoDescriptor);
        expectSlot(inventory.custom_bar_primary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        expectSlot(inventory.custom_bar_primary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        expectSlot(inventory.custom_bar_secondary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex(0)));
        expectItem(inventory.primary_held_item(), twoDescriptor);
        expectItem(inventory.secondary_held_item(), {});
        ASSERT_TRUE(inventory.clear_custom_bar_link(0, false));
        expectSlot(inventory.custom_bar_primary_slot(0), std::optional<InventorySlot>{});
        expectItem(inventory.secondary_held_item(), oneDescriptor);
        expectItem(inventory.items_at(*twoSlot), twoDescriptor);
        expectSlot(inventory.custom_bar_primary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        ASSERT_TRUE(inventory.clear_custom_bar_link(0, false));
        expectSlot(inventory.custom_bar_secondary_slot(0), std::optional<InventorySlot>{});
        expectItem(inventory.items_at(*oneSlot), oneDescriptor);
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        auto items = inventory.all_items();
        ASSERT_TRUE(items) << items.error().what();
        EXPECT_EQ(items->size(), 2u);
        // Empty-cursor clicks select a valid cell, but cannot install an invalid
        // selection that would make subsequent held-item queries fail.
        ASSERT_TRUE(inventory.link_custom_bar_swap(1, false));
        EXPECT_TRUE(inventory.selected_action_bar_location() ==
                    SelectedActionBarLocation(CustomBarIndex(1)));
        auto beforeEmptyInvalid = inventory.store();
        ASSERT_TRUE(beforeEmptyInvalid) << beforeEmptyInvalid.error().what();
        for (bool primary : {false, true}) {
            EXPECT_FALSE(inventory.link_custom_bar_swap(inventory.custom_bar_indexes(), primary));
            EXPECT_FALSE(inventory.clear_custom_bar_link(inventory.custom_bar_indexes(), primary));
            auto afterEmptyInvalid = inventory.store();
            ASSERT_TRUE(afterEmptyInvalid) << afterEmptyInvalid.error().what();
            EXPECT_EQ(*afterEmptyInvalid, *beforeEmptyInvalid);
        }
    });

auto inventory_transaction_probe(Root& root) {
    Json layout = JsonObject{{"customBarGroups", 2},
                             {"customBarIndexes", 2},
                             {"itemBags", JsonObject{{"active", JsonObject{{"size", 1}}},
                                                     {"omitted", JsonObject{{"size", 1}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(layout), JsonObject{});
}

const GameTestRegistration INVENTORY_DISK_RETRY(
    "PlayerInventoryTest", "LateDiskFailureKeepsLiveBagsAndOverflow", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = inventory_transaction_probe(root);
        auto versioning = root.content().get<VersioningDatabase>();
        auto item = ItemDescriptor::create("perfectlygenericitem", 1);
        if (!GameTest::check(inventory && versioning && item,
                             "create a live inventory and versioned item descriptor"))
            return;

        auto oldItem = item->with_count(2).disk_store(**versioning);
        auto newItem = item->with_count(3).disk_store(**versioning);
        auto pendingItem = item->with_count(4).disk_store(**versioning);
        auto nextOverflow = item->with_count(5).disk_store(**versioning);
        auto empty = (*inventory)->store();
        if (!GameTest::check(oldItem && newItem && pendingItem && nextOverflow && empty,
                             "encode real item saves and a blank inventory"))
            return;
        auto initial = empty->set("itemBags", JsonObject{{"active", JsonArray{*oldItem}},
                                                         {"omitted", JsonArray{*oldItem}},
                                                         {"retired", JsonArray{*pendingItem}}});
        if (!GameTest::check(initial && (*inventory)->load(*initial),
                             "seed the live inventory and overflow from a removed bag"))
            return;
        auto active = (*inventory)->bag_contents("active");
        auto omitted = (*inventory)->bag_contents("omitted");
        if (!GameTest::check(active && omitted, "borrow both live bag objects"))
            return;
        auto liveItem = active->at(0);
        auto retained = omitted->at(0);
        auto before = (*inventory)->store();
        if (!GameTest::check(liveItem && *liveItem && retained && *retained && before,
                             "record the current inventory and both item identities"))
            return;

        auto revised =
            before
                ->set("itemBags", JsonObject{{"active", JsonArray{*newItem}},
                                             {"retired", JsonArray{*nextOverflow}}})
                .and_then([&](Json const& save) { return save.set("swapSlot", *newItem); })
                .and_then([](Json const& save) {
                    return save.set("currencies", JsonObject{{"legacy-token", 17}});
                })
                .and_then([](Json const& save) { return save.set("customBarGroup", 1); })
                .and_then([](Json const& save) { return save.set("selectedActionBar", 1); })
                .and_then([&](Json const& save) { return save.set("inspectionTool", *newItem); })
                .and_then([](Json const& save) { return save.set("equipmentVisibilityMask", 0); });
        auto broken = revised.and_then([](Json const& save) {
            return save.set("inspectionTool", Json("not a versioned item record"));
        });
        if (!GameTest::
                check(revised && broken,
                      "construct good and corrupt replacements with different preceding fields"))
            return;
        if (!GameTest::check(!(*inventory)->load(*broken),
                             "reject corruption of the last essential-item record"))
            return;
        GameTest::check((*inventory)->store() == *before && active->at(0) == *liveItem &&
                            omitted->at(0) == *retained &&
                            (*inventory)->bag_contents("active") == active &&
                            (*inventory)->bag_contents("omitted") == omitted,
                        "failed replacement does not publish any field or replace bag or stack "
                        "identities");
        auto overflow = (*inventory)->pull_overflow();
        GameTest::check(overflow.size() == 1 && overflow.front() && overflow.front()->count() == 4,
                        "failed replacement does not lose the previous overflow");

        if (!GameTest::check((*inventory)->load(*revised).has_value(),
                             "retry the corrected replacement"))
            return;
        auto replacement = active->at(0);
        auto inspectionTool = (*inventory)->essential_item(EssentialItem::InspectionTool);
        auto swap = (*inventory)->swap_slot_item();
        GameTest::check(replacement && *replacement && *replacement != *liveItem &&
                            (*replacement)->count() == 3 &&
                            (*inventory)->bag_contents("active") == active &&
                            (*inventory)->bag_contents("omitted") == omitted &&
                            omitted->at(0) == *retained,
                        "retry updates the exposed active bag in place and preserves a missing "
                        "legacy bag");
        GameTest::check(swap && swap->count() == 3 && inspectionTool &&
                            inspectionTool->count() == 3 &&
                            (*inventory)->currency("legacy-token") == 17 &&
                            (*inventory)->custom_bar_group() == 1 &&
                            (*inventory)->selected_action_bar_location() ==
                                SelectedActionBarLocation(CustomBarIndex{1}) &&
                            !(*inventory)->equipment_visibility(EquipmentSlot::Head),
                        "retry publishes the new slots, balance, selection, and visibility");
        overflow = (*inventory)->pull_overflow();
        GameTest::check(overflow.size() == 1 && overflow.front() && overflow.front()->count() == 5,
                        "retry publishes only the replacement overflow");
    });

const GameTestRegistration INVENTORY_NETWORK_RETRY(
    "PlayerInventoryTest", "NetworkItemRetriesAfterBuilderFailure", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(directory.has_value(), "create a private fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)),
                            "remove the private fixture directory");
        });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "inventory-net-retry");
        if (!GameTest::check(settings.has_value(), "configure the isolated fixture root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {
            overlay};  // No perfectlygenericitem fallback: construction errors reach the receiver.
        if (!GameTest::check(bool(File::create_directory(File::relative_to(overlay, "items"))),
                             "create item defaults directory"))
            return;
        auto written = write_isolation_modules(
            overlay,
            {{"preload.config", "[]"},
             {"metamaterials.config", "[]"},
             {"client.config", R"({"defaultFootstepSound":"/fixture.ogg"})"},
             {"codex.config", "{}"},
             {"items/defaultParameters.config",
              R"({"defaultMaxStack":10,"missingIcon":[],"defaultPrice":0,"defaultTimeToLive":10,"pickupSounds":[]})"},
             {"inventory-net-retry.item",
              R"({"itemName":"inventory-net-retry","rarity":"common","builder":"/inventory-net-retry.lua"})"},
             {"inventory-net-retry.lua", R"LUA(
      function build(_, config, parameters)
        if root.getConfiguration("inventoryNetRetryBlocked") then
          error("inventory item construction is blocked")
        end
        if parameters.reenter then
          sb.logInfo("inventory network item construction reentry")
        end
        return config, parameters
      end
    )LUA"}});
        if (!GameTest::check(written.has_value(),
                             "write actual item defaults, config, and Lua builder"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!GameTest::check(root.has_value(), "create the isolated root"))
            return;
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto sender = inventory_transaction_probe(**root);
        ASSERT_TRUE(sender) << sender.error().what();
        auto receiver = inventory_transaction_probe(**root);
        ASSERT_TRUE(receiver) << receiver.error().what();
        ASSERT_TRUE((*config)->set("inventoryNetRetryBlocked", false));

        constexpr auto TOOL = EssentialItem::WireTool;
        auto original = (*database)->from_json("inventory-net-retry");
        if (!GameTest::check(original && *original, "create the original authored item"))
            return;
        auto baseline = (*sender)->write_net_state();
        if (!GameTest::check(baseline && (*receiver)->read_net_state(baseline->first) &&
                                 (*receiver)->enable_net_interpolation(),
                             "synchronize the initial state and enable interpolation"))
            return;
        (*sender)->set_essential_item(TOOL, *original);
        auto delta = (*sender)->write_net_state(baseline->second);
        if (!GameTest::check(delta && !delta->first.empty() &&
                                 (*config)->set("inventoryNetRetryBlocked", true),
                             "publish the authored item while making construction on receive fail"))
            return;
        if (!GameTest::
                check((*receiver)->read_net_state(delta->first, 1.0f) &&
                          !(*receiver)->essential_item(TOOL),
                      "a queued descriptor is not visible before the interpolation deadline"))
            return;
        if (!GameTest::check(!(*receiver)->tick_net_interpolation(1.0f) &&
                                 !(*receiver)->essential_item(TOOL),
                             "the due descriptor really fails before publishing an item"))
            return;
        GameTest::
            check(!(*receiver)->tick_net_interpolation(0.0f) && !(*receiver)->essential_item(TOOL),
                  "the failed descriptor remains pending and fails again without another packet");
        if (!GameTest::check((*config)->set("inventoryNetRetryBlocked", false) &&
                                 (*receiver)->tick_net_interpolation(0.0f),
                             "repair the builder's configuration and retry without resending"))
            return;
        auto replica = (*receiver)->essential_item(TOOL);
        if (!GameTest::check(replica && replica->descriptor() == (*original)->descriptor(),
                             "retry publishes the authored item"))
            return;
        GameTest::check((*receiver)->tick_net_interpolation(0.0f) &&
                            (*receiver)->essential_item(TOOL) == replica,
                        "acknowledged descriptor is not rebuilt");

        auto intermediate =
            (*database)->from_json(JsonObject{{"name", "inventory-net-retry"},
                                              {"parameters", JsonObject{{"reenter", true}}}});
        if (!GameTest::check(intermediate && *intermediate,
                             "create a replacement that logs during construction"))
            return;
        (*sender)->set_essential_item(TOOL, *intermediate);
        auto older = (*sender)->write_net_state(delta->second);
        if (!GameTest::check(older && !older->first.empty(), "write the replacement delta"))
            return;
        (*sender)->set_essential_item(TOOL, {});
        auto newer = (*sender)->write_net_state(older->second);
        if (!GameTest::check(newer && !newer->first.empty(),
                             "write a newer delta clearing the field"))
            return;

        class ConstructionSink : public LogSink {
        public:
            std::function<std::expected<void, StarException>()> onConstruction;
            [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                                 LogLevel) override {
                if (message.find("inventory network item construction reentry") !=
                    std::string_view::npos) {
                    if (auto callback = std::exchange(onConstruction, {}))
                        return callback();
                }
                return {};
            }
        };
        auto sink = std::make_shared<ConstructionSink>();
        sink->set_level(LogLevel::Info);
        sink->onConstruction = [&] { return (*receiver)->read_net_state(newer->first); };
        (*root)->logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(sink); });
        if (!GameTest::check((*receiver)->read_net_state(older->first) && !sink->onConstruction &&
                                 !(*receiver)->essential_item(TOOL),
                             "a newer reentrant update supersedes the completed construction of an "
                             "older item"))
            return;

        (*sender)->set_essential_item(TOOL, *original);
        auto queued = (*sender)->write_net_state(newer->second);
        if (!GameTest::check(queued && (*receiver)->read_net_state(queued->first, 1.0f) &&
                                 !(*receiver)->essential_item(TOOL),
                             "queue another delayed update without applying it"))
            return;
        auto flushed = (*receiver)->disable_net_interpolation();
        auto visible = (*receiver)->essential_item(TOOL);
        GameTest::check(flushed && visible && visible->descriptor() == (*original)->descriptor(),
                        "disabling interpolation applies its final queued descriptor");
    });

const GameTestRegistration PENDING_INTERACTION_COMPLETION(
    "InteractionQueueTest", "PendingAtObservationDeliversOnNextPoll", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;

        struct CompleteOnSecondPoll {
            RpcPromiseKeeper<InteractAction> keeper;
            unsigned& polls;
            std::expected<void, StarException> poll() {
                if (++polls == 2)
                    return keeper.fulfill({InteractActionType::ShowPopup, 17, "ready"});
                return {};
            }
            std::expected<void, StarException> cancel() {
                return {};
            }
        };
        unsigned polls = 0;
        auto [source, keeper] = RpcPromise<InteractAction>::make_pair();
        auto observation = source.with_cancellation({}, "cancelled",
                                                    CompleteOnSecondPoll{std::move(keeper), polls});
        ASSERT_TRUE(observation) << observation.error().what();
        player.queue_interact_action(std::move(*observation));

        auto pending = player.pull_interact_actions();
        ASSERT_TRUE(pending) << pending.error().what();
        EXPECT_TRUE(pending->empty());
        EXPECT_EQ(polls, 1u);
        auto completed = player.pull_interact_actions();
        ASSERT_TRUE(completed) << completed.error().what();
        ASSERT_EQ(completed->size(), 1u);
        EXPECT_EQ(completed->front().entityId, 17);
        EXPECT_EQ(completed->front().data, Json("ready"));
        auto drained = player.pull_interact_actions();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());
        EXPECT_EQ(polls, 2u);
    });

const GameTestRegistration RETRY_INTERACTION_BATCH(
    "InteractionQueueTest", "DiagnosticPreservesSiblingsAndStableOrder", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        using Promise = RpcPromise<InteractAction>;
        auto action = [](EntityId id) {
            return InteractAction{InteractActionType::Message, id, Json(id)};
        };

        auto [first, firstKeeper] = Promise::make_pair();
        auto [later, laterKeeper] = Promise::make_pair();
        auto shared = Promise::make_fulfilled(action(2));
        unsigned attempts = 0;
        auto retry = Promise::make_fulfilled(action(4)).wrap(
            [&](InteractAction value) -> std::expected<InteractAction, StarException> {
                if (++attempts == 1)
                    return std::unexpected(StarException("retry interaction"));
                return value;
            });
        ASSERT_TRUE(retry) << retry.error().what();
        auto [cancelled, cancelKeeper] = Promise::make_pair();
        auto didCancel = cancelKeeper.cancel("cancelled");
        ASSERT_TRUE(didCancel && *didCancel);
        player.queue_interact_action(std::move(first));
        player.queue_interact_action(shared);
        player.queue_interact_action(Promise::make_failed("failed"));
        player.queue_interact_action(std::move(*retry));
        player.queue_interact_action(std::move(later));
        player.queue_interact_action(std::move(cancelled));
        ASSERT_TRUE(player.interact(action(7)));

        auto diagnostic = player.pull_interact_actions();
        ASSERT_FALSE(diagnostic);
        EXPECT_NE(std::string_view(diagnostic.error().what()).find("retry interaction"),
                  std::string_view::npos);
        auto delivered = player.pull_interact_actions();
        ASSERT_TRUE(delivered) << delivered.error().what();
        ASSERT_EQ(delivered->size(), 3u);
        EXPECT_EQ((*delivered)[0].entityId, 2);
        EXPECT_EQ((*delivered)[1].entityId, 4);
        EXPECT_EQ((*delivered)[2].entityId, 7);
        EXPECT_EQ(attempts, 2u);
        auto sibling = shared.result();
        ASSERT_TRUE(sibling && *sibling);
        EXPECT_EQ((*sibling)->data, Json(2));

        ASSERT_TRUE(laterKeeper.fulfill(action(5)));
        ASSERT_TRUE(firstKeeper.fulfill(action(1)));
        auto remaining = player.pull_interact_actions();
        ASSERT_TRUE(remaining) << remaining.error().what();
        ASSERT_EQ(remaining->size(), 2u);
        EXPECT_EQ((*remaining)[0].entityId, 1);
        EXPECT_EQ((*remaining)[1].entityId, 5);
        auto drained = player.pull_interact_actions();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());
    });

const GameTestRegistration HUD_RADIO_DEQUEUE(
    "HudDomainTest", "RadioUniqueAccountingOccursAtDequeue", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        auto message = [](String const& id, bool unique, bool important = false) {
            return Json(JsonObject{{"messageId", id},
                                   {"type", "generic"},
                                   {"unique", unique},
                                   {"important", important},
                                   {"text", id},
                                   {"portraitImage", ""}});
        };
        auto unique = message("hud-domain-unique", true);
        ASSERT_TRUE(player.queue_radio_message(unique));
        ASSERT_TRUE(player.queue_radio_message(unique));
        EXPECT_FALSE(player.log().has_radio_message("hud-domain-unique"));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-normal", false)));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-important-a", true, true)));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-important-b", true, true)));
        EXPECT_TRUE(player.interrupt_radio_message());
        EXPECT_FALSE(player.interrupt_radio_message());
        for (auto const& id : {String("hud-domain-important-b"), String("hud-domain-important-a"),
                               String("hud-domain-unique"), String("hud-domain-normal")}) {
            EXPECT_FALSE(player.log().has_radio_message(id));
            auto next = player.pull_pending_radio_message();
            ASSERT_TRUE(next) << next.error().what();
            ASSERT_TRUE(*next);
            EXPECT_EQ((**next).messageId, id);
            EXPECT_EQ(player.log().has_radio_message(id), id != "hud-domain-normal");
        }
        auto empty = player.pull_pending_radio_message();
        ASSERT_TRUE(empty);
        EXPECT_FALSE(*empty);  // The duplicate pending unique message was not replayed.
        ASSERT_TRUE(player.queue_radio_message(unique));
        empty = player.pull_pending_radio_message();
        ASSERT_TRUE(empty);
        EXPECT_FALSE(*empty);  // Dequeue, not UI completion, suppresses later resends.
        for (int replay = 0; replay != 2; ++replay) {
            ASSERT_TRUE(player.queue_radio_message(message("hud-domain-normal", false)));
            auto next = player.pull_pending_radio_message();
            ASSERT_TRUE(next && *next);
            EXPECT_EQ((**next).messageId, String("hud-domain-normal"));
            EXPECT_FALSE(player.log().has_radio_message("hud-domain-normal"));
        }
        // The consumed unique set is player-owned, not a shared queue/database cache.
        auto other = (*factory)->create();
        ASSERT_TRUE(other) << other.error().what();
        ASSERT_TRUE((*other)->queue_radio_message(unique));
        auto next = (*other)->pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, String("hud-domain-unique"));
    });

const GameTestRegistration HUD_RADIO_DELAYED(
    "HudDomainTest", "RadioDelayedDispatchPreservesEventOrder", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto player = (*universe)->client()->main_player();
        auto uuid = player->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);

        auto message = [](String const& id, bool important = false,
                          String const& type = "generic") {
            return Json(JsonObject{{"messageId", id},
                                   {"type", type},
                                   {"unique", false},
                                   {"important", important},
                                   {"text", id},
                                   {"portraitImage", ""}});
        };
        auto expectMessages = [&](std::initializer_list<String> ids) {
            for (auto const& id : ids) {
                auto next = player->pull_pending_radio_message();
                ASSERT_TRUE(next) << next.error().what();
                ASSERT_TRUE(*next) << id.utf8();
                EXPECT_EQ((**next).messageId, id);
                EXPECT_EQ((**next).text, id);  // Re-requests must not replace the original payload.
            }
            auto empty = player->pull_pending_radio_message();
            ASSERT_TRUE(empty) << empty.error().what();
            EXPECT_FALSE(*empty);
        };

        constexpr float DT = 1.0f / 64.0f;
        ASSERT_TRUE(player->queue_radio_message(message("radio-survivor-a"), 4 * DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-normal-a"), DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-important-a", true), DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-survivor-b"), 4 * DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-rushed"), 32 * DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-normal-b"), DT));
        ASSERT_TRUE(player->queue_radio_message(message("radio-important-b", true), DT));
        auto mission = message("radio-mission", false, "mission");
        ASSERT_TRUE(player->queue_radio_message(mission, 3 * DT));
        ASSERT_TRUE(player->queue_radio_message(
            mission));  // Mission repeats never accelerate an accepted request.
        ASSERT_TRUE(
            player->queue_radio_message(message("radio-survivor-a"),
                                        DT));  // A positive duplicate leaves the deadline alone.
        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "queueRadioMessage",
                                            {JsonObject{{"messageId", "radio-rushed"},
                                                        {"type", "generic"},
                                                        {"important", true},
                                                        {"text", "replacement"},
                                                        {"portraitImage", ""}}}));
        EXPECT_FALSE(player->interrupt_radio_message());
        expectMessages({});

        ASSERT_TRUE(player->queue_radio_message(message("radio-pending")));
        ASSERT_TRUE(world->update(DT));
        EXPECT_TRUE(player->interrupt_radio_message());
        EXPECT_FALSE(player->interrupt_radio_message());
        expectMessages({"radio-important-b", "radio-important-a", "radio-pending", "radio-normal-a",
                        "radio-rushed", "radio-normal-b"});

        ASSERT_TRUE(world->update(DT));
        expectMessages({});
        ASSERT_TRUE(world->update(DT));
        expectMessages({"radio-mission"});
        EXPECT_FALSE(player->log().has_radio_message("radio-mission"));
        ASSERT_TRUE(player->queue_radio_message(mission));
        expectMessages({});
        ASSERT_TRUE(world->update(DT));
        expectMessages({"radio-survivor-a", "radio-survivor-b"});
        ASSERT_TRUE(world->update(DT));
        expectMessages({});
    });

const GameTestRegistration HUD_RADIO_SPECIES(
    "HudDomainTest", "RadioSpeciesOverrideUsesShipThenPlayer", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        auto const playerSpecies = player.species();
        String const shipSpecies = playerSpecies == "avian" ? String("human") : String("avian");
        player.set_ship_species(shipSpecies);
        Json const nestedOverride = JsonObject{{"text", "nested"}, {"senderName", "nested sender"}};
        Json const shipOverride =
            JsonObject{{"text", "ship"},
                       {"speciesMessage", JsonObject{{playerSpecies, nestedOverride}}}};
        Json const config =
            JsonObject{{"messageId", "radio-override"},
                       {"type", "generic"},
                       {"unique", false},
                       {"text", "base"},
                       {"portraitImage", ""},
                       {"speciesMessage",
                        JsonObject{{playerSpecies, JsonObject{{"text", "player"}}}}},
                       {"speciesAiMessage", JsonObject{{shipSpecies, shipOverride}}}};

        ASSERT_TRUE(player.queue_radio_message(config));
        auto next = player.pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, "radio-override");
        EXPECT_EQ((**next).text, "nested");
        EXPECT_EQ((**next).senderName, "nested sender");

        player.set_ship_species(playerSpecies);
        ASSERT_TRUE(player.queue_radio_message(config));
        next = player.pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, "radio-override");
        EXPECT_EQ((**next).text, "player");
    });

std::expected<std::unique_ptr<Root>, StarException> make_radio_test_root(GameTest& fixture,
                                                                         String const& directory) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "radio-domain");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetSources = {overlay};
    auto written = write_isolation_modules(overlay, {
                                                        {"preload.config", "[]"},
                                                        {"radiomessages.config", R"({
      "messageDefaults": {
        "type": "generic", "unique": true, "important": false, "text": "default text",
        "senderName": "default sender", "portraitImage": "", "portraitFrames": 1,
        "portraitSpeed": 1, "textSpeed": 2, "persistTime": 1, "chatterSound": "",
        "speciesAiMessage": {
          "avian": {"text": "default ship", "speciesMessage": {"floran": {"text": "nested player"}}}
        },
        "speciesMessage": {"floran": {"text": "default player"}}
      }
    })"},
                                                        {"radio-test.radiomessages", R"({
      "radio-target": {
        "messageId": "ignored-configured-id", "text": "named base", "senderName": "named sender",
        "speciesAiMessage": {"novakid": {"text": "named ship"}},
        "speciesMessage": {"apex": {"text": "named player"}}
      }
    })"},
                                                    });
    if (!written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration HUD_RADIO_DEFAULT_VARIANTS(
    "HudDomainTest", "RadioDefaultSpeciesAndAliasResolution", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "" : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove radio catalog fixture");
        });
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        auto checkSelection = [&](Json const& config, String const& ship, String const& player,
                                  String const& text) {
            auto resolved = (*catalog)->resolve_radio_message(config, ship, player);
            if (!fixture.check(bool(resolved), resolved ? "" : resolved.error().what()))
                return;
            fixture.check(resolved->messageId == "radio-target" &&
                              resolved->senderName == "named sender" && resolved->text == text,
                          Star::format("resolve ship={}, player={} to radio-target with text '{}'; "
                                       "got id='{}', sender='{}', text='{}'",
                                       ship, player, text, resolved->messageId,
                                       resolved->senderName, resolved->text));
        };
        Json const named("radio-target");
        fixture.check(bool((*catalog)->validate_radio_message(named)),
                      "validate a known catalog name without species");
        checkSelection(named, "avian", "floran", "nested player");
        checkSelection(named, "avian", "apex", "default ship");
        checkSelection(named, "human", "floran", "default player");
        checkSelection(named, "novakid", "floran", "named ship");
        checkSelection(named, "human", "apex", "named player");
        checkSelection(named, "human", "human", "named base");

        Json const alias =
            JsonObject{{"messageId", "radio-alias-parent"},
                       {"senderName", "alias parent sender"},
                       {"speciesAiMessage", JsonObject{{"avian", "radio-target"}}},
                       {"speciesMessage",
                        JsonObject{{"apex", JsonObject{{"text", "alias parent player"}}}}}};
        fixture.check(bool((*catalog)->validate_radio_message(alias)),
                      "validate a custom species branch that aliases a known name");
        checkSelection(alias, "avian", "floran", "nested player");
        checkSelection(alias, "avian", "apex", "default ship");
        auto fallback = (*catalog)->resolve_radio_message(alias, "human", "apex");
        fixture.check(fallback && fallback->messageId == "radio-alias-parent" &&
                          fallback->text == "alias parent player",
                      "leave the parent ID and its own player branch intact when the alias does "
                      "not match");
    });

const GameTestRegistration HUD_RADIO_VALIDATION(
    "HudDomainTest", "RadioValidationRejectsUnknownAndUnselectedBranches", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "" : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove radio validation fixture");
        });
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        Json const unknown("radio-regression-missing-name");
        auto unknownValidation = (*catalog)->validate_radio_message(unknown);
        auto unknownResolution = (*catalog)->resolve_radio_message(unknown, "avian", "floran");
        fixture.check(!unknownValidation && std::string_view(unknownValidation.error().what())
                                                .contains("radio-regression-missing-name"),
                      "validate rejects an unknown name and identifies it");
        fixture.check(!unknownResolution && std::string_view(unknownResolution.error().what())
                                                .contains("radio-regression-missing-name"),
                      "resolve rejects the same unknown name and identifies it");

        auto withUnselectedText = [](Json text) -> Json {
            Json const nested = JsonObject{{"text", std::move(text)}};
            Json const unselected = JsonObject{{"speciesMessage", JsonObject{{"floran", nested}}}};
            return JsonObject{{"messageId", "radio-validation-probe"},
                              {"speciesAiMessage", JsonObject{{"apex", unselected}}}};
        };
        auto valid = withUnselectedText("unselected nested text");
        fixture.check(bool((*catalog)->validate_radio_message(valid)),
                      "validate a well-formed unselected nested branch");
        auto selected = (*catalog)->resolve_radio_message(valid, "avian", "floran");
        fixture.check(selected && selected->text == "nested player",
                      "the control resolves the default avian/floran path");
        auto malformed = withUnselectedText(JsonArray{});
        fixture.check(!(*catalog)->validate_radio_message(malformed),
                      "validation checks the malformed text in an unselected nested branch");
        fixture.check(!(*catalog)->resolve_radio_message(malformed, "avian", "floran"),
                      "resolve cannot hide a malformed apex branch behind the valid avian/floran "
                      "path");
    });

const GameTestRegistration
    HUD_RADIO_NUMBERS("HudDomainTest", "RadioTimingAndFrameDomains", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), directory ? "" : directory.error().what()))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove radio timing fixture");
        });
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        constexpr auto MAX_FRAMES = std::numeric_limits<int>::max();
        Json const immediate = JsonObject{{"messageId", "radio-immediate"},
                                          {"portraitFrames", MAX_FRAMES},
                                          {"portraitSpeed", 0},
                                          {"textSpeed", 0},
                                          {"persistTime", 0}};
        fixture.check(bool((*catalog)->validate_radio_message(immediate)),
                      "immediate text permits zero portrait speed and persistence");
        auto shown = (*catalog)->resolve_radio_message(immediate, "avian", "floran");
        fixture.check(shown && shown->portraitFrames == MAX_FRAMES && shown->portraitSpeed == 0 &&
                          shown->textSpeed == 0 && shown->persistTime == 0,
                      "immediate text preserves boundary values through species resolution");

        Json const scrolling = JsonObject{{"messageId", "radio-scrolling"},
                                          {"portraitFrames", 1},
                                          {"portraitSpeed", 0.5},
                                          {"textSpeed", 2},
                                          {"persistTime", 0}};
        fixture.check(bool((*catalog)->validate_radio_message(scrolling)),
                      "scrolling accepts a positive portrait speed");
        auto scrolled = (*catalog)->resolve_radio_message(scrolling, "avian", "floran");
        fixture.check(scrolled && scrolled->portraitFrames == 1 &&
                          scrolled->portraitSpeed == 0.5f && scrolled->textSpeed == 2 &&
                          scrolled->persistTime == 0,
                      "scrolling preserves animation and text rates");

        auto reject = [&](Json const& base, String const& field, Json value,
                          std::string_view reason) {
            auto invalid = base.set(field, std::move(value));
            if (!fixture.check(bool(invalid), invalid ? "" : invalid.error().what()))
                return;
            fixture.check(!(*catalog)->validate_radio_message(*invalid),
                          Star::format("validate rejects {} ({})", field, reason));
            fixture.check(!(*catalog)->resolve_radio_message(*invalid, "avian", "floran"),
                          Star::format("resolve rejects {} ({})", field, reason));
        };
        reject(scrolling, "portraitSpeed", 0, "zero divisor during scrolling");
        reject(immediate, "portraitSpeed", -1, "negative speed even when text is immediate");
        reject(scrolling, "portraitFrames", 0, "zero frame divisor");
        reject(scrolling, "portraitFrames", -1, "negative frame count");
        reject(scrolling, "portraitFrames", std::int64_t{MAX_FRAMES} + 1,
               "one above the int bound");
        reject(scrolling, "portraitFrames", (std::int64_t{1} << 32) + 1,
               "overwide count that would narrow to one");
        reject(scrolling, "portraitFrames", 1e100,
               "finite count outside the int64 conversion range");
        for (String const& field :
             {String("portraitSpeed"), String("textSpeed"), String("persistTime")}) {
            reject(scrolling, field, -1, "negative timing");
            reject(scrolling, field, std::numeric_limits<double>::max(),
                   "finite value overflowing float");
            reject(scrolling, field, std::numeric_limits<double>::min(),
                   "positive value narrowing to zero");
        }

        // Preserve the nonfinite binary64 inputs under the Release floating-point flags.
        for (std::uint64_t bits :
             {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL}) {
            volatile std::uint64_t runtimeBits = bits;
            Json const nonfinite(std::bit_cast<double>(std::uint64_t(runtimeBits)));
            auto stored = nonfinite.as<double>();
            if (!fixture.check(stored && std::bit_cast<std::uint64_t>(*stored) == bits,
                               "retain nonfinite radio fixture bits"))
                return;
            reject(immediate, "portraitFrames", nonfinite, "nonfinite frame count");
            for (String const& field :
                 {String("portraitSpeed"), String("textSpeed"), String("persistTime")})
                reject(immediate, field, nonfinite, "nonfinite timing");
        }
    });

const GameTestRegistration HUD_WORLD_VIEWS(
    "HudDomainTest", "WorldPortraitDeltasFollowNativeEntityIdentity", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = root.content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto variant =
            (*database)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject());
        ASSERT_TRUE(variant) << variant.error().what();
        auto first = (*database)->create_npc(*variant);
        auto second = (*database)->create_npc(*variant);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(second) << second.error().what();
        (*first)->set_position(Vec2F(2046, 1024));
        (*second)->set_position(Vec2F(100, 1024));
        ASSERT_TRUE((*world)->add_entity(*first));
        ASSERT_TRUE((*world)->add_entity(*second));
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto context = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), **world);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("world", *callbacks));
        ASSERT_TRUE(context->set("firstId", (*first)->entity_id()));
        ASSERT_TRUE(context->set("secondId", (*second)->entity_id()));
        auto discovery = context->eval<bool>(R"LUA(
    local all = world.damageBarEntities()
    local ids = {}
    for _, entry in ipairs(all) do ids[entry.id] = true end
    assert(ids[firstId] and ids[secondId])
    local wrapped = world.damageBarEntities({-4, 1000, 4, 1048}, "Default")
    assert(#wrapped == 1 and wrapped[1].id == firstId)
    assert(#world.damageBarEntities(nil, "Special") == 0)
    assert(#world.damageBarEntities({500, 1000, 510, 1048}) == 0)
    return true
  )LUA");
        ASSERT_TRUE(discovery) << discovery.error().what();
        EXPECT_TRUE(*discovery);
        auto initial = context->eval<bool>(R"LUA(
    initial = world.entityPortraitView(firstId, "full")
    assert(initial and #initial.drawables > 0 and initial.bounds)
    local delta = world.entityPortraitView(firstId, "full", initial.revision)
    return delta.revision == initial.revision and delta.drawables == nil and delta.bounds == nil
  )LUA");
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_TRUE(*initial);
        ASSERT_TRUE((*first)->status_controller().set_resource_percentage("health", 0.25f));
        auto health = context->eval<bool>(R"LUA(
    local bar = world.entityDamageBar(firstId)
    assert(bar.maxHealth > 0 and math.abs(bar.health / bar.maxHealth - 0.25) < 0.00001)
    local delta = world.entityPortraitView(firstId, "full", initial.revision)
    return delta.revision == initial.revision and delta.drawables == nil
  )LUA");
        ASSERT_TRUE(health) << health.error().what();
        EXPECT_TRUE(*health);
        ASSERT_TRUE((*first)->set_body_directives("?multiply=ff0000"));
        auto changed = context->eval<bool>(R"LUA(
    changed = world.entityPortraitView(firstId, "full", initial.revision)
    assert(changed.revision ~= initial.revision and changed.drawables and changed.bounds)
    local stable = world.entityPortraitView(firstId, "full", changed.revision)
    assert(stable.revision == changed.revision and stable.drawables == nil)
    local head = world.entityPortraitView(firstId, "head", changed.revision)
    assert(head.revision ~= changed.revision and head.drawables and head.bounds)
    local full = world.entityPortraitView(firstId, "full", head.revision)
    assert(full.revision ~= head.revision and full.drawables)
    other = world.entityPortraitView(secondId, "full", full.revision)
    return other.revision ~= full.revision and other.drawables ~= nil
  )LUA");
        ASSERT_TRUE(changed) << changed.error().what();
        EXPECT_TRUE(*changed);
        auto firstId = (*first)->entity_id();
        ASSERT_TRUE((*world)->remove_entity(firstId, false));
        auto missing = context->eval<bool>("return world.entityDamageBar(firstId) == nil and "
                                           "world.entityPortraitView(firstId, 'full') == nil");
        ASSERT_TRUE(missing) << missing.error().what();
        EXPECT_TRUE(*missing);
        auto replacement = (*database)->create_npc(std::move(*variant));
        ASSERT_TRUE(replacement) << replacement.error().what();
        (*replacement)->set_position(Vec2F(2046, 1024));
        ASSERT_TRUE((*world)->add_entity(*replacement, firstId));
        // The two allocations have identical authored portraits; switching providers
        // must still invalidate the token, including a reused entity ID.
        auto replaced = context->eval<bool>(R"LUA(
    local view = world.entityPortraitView(firstId, "full", other.revision)
    assert(view.revision ~= other.revision and view.drawables and view.bounds)
    local stable = world.entityPortraitView(firstId, "full", view.revision)
    return stable.revision == view.revision and stable.drawables == nil and stable.bounds == nil
  )LUA");
        ASSERT_TRUE(replaced) << replaced.error().what();
        EXPECT_TRUE(*replaced);
    });

}  // namespace
