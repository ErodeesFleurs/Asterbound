import std;
import star.main_interface_types;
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
import star.player_lua_bindings;
import star.math_common;
import star.color;
import star.line;
import star.cinematic;
import star.world_server;
import star.logging;
import star.game_timers;
import star.world_template;
import star.world_lua_bindings;
import star.celestial_parameters;
import star.celestial_coordinate;
import star.camera_lua_bindings;
import star.widget_lua_bindings;
import star.world_camera;
import star.world_geometry;
import star.world_render_data;
import star.entity_rendering_types;
import star.poly;
import star.json_extra;
import star.widget_parsing;
import star.frontend_test;
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

const GameTestRegistration LUA_FRAME_SAMPLE(
    "LuaRenderFrame", "NestedDrawsRestoreTimingAndCameraWithoutLeakingIntoLogic",
    [](GameTest& fixture) {
        auto root = LuaRoot::create(fixture.root());
        ASSERT_TRUE(root);
        auto script = (*root)->lua_engine().create_context();
        ASSERT_TRUE(script);
        WorldCamera camera;
        camera.set_world_geometry(WorldGeometry(Vec2U{1000, 1000}));
        camera.set_screen_size({800, 600});
        camera.set_center_world_position({100, 100});
        auto callbacks = lua_bindings::make_camera_callbacks(fixture.root(), camera);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(script->set_callbacks("camera", *callbacks));
        auto check = [&](JsonArray const& expected) {
            auto result = script->eval<Json>(R"LUA(
                return {camera.renderTime(), camera.renderDelta(), camera.renderInterpolation(),
                        camera.position()[1], camera.worldToScreen({101,100})[1],
                        camera.screenToWorld({400,300})[1], camera.pixelRatio()}
            )LUA");
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(*result, Json(expected));
        };
        auto config = fixture.root().configuration();
        ASSERT_TRUE(config);
        auto zoom = (*config)->get("zoomLevel");
        ASSERT_TRUE(zoom);
        auto restore = make_scope_exit([&] { EXPECT_TRUE((*config)->set("zoomLevel", *zoom)); });
        WorldFrameView outer{camera.render_transform(), PresentationContext(.25f), 4, .125};
        {
            lua_bindings::RenderFrameScope frame(outer, {}, {});
            auto changed = script->eval<void>(R"LUA(
                camera.setPixelRatio(2)
                assert(not pcall(camera.setPixelRatio, 0.24))
                assert(not pcall(camera.setPixelRatio, 1000001, true))
                assert(camera.pixelRatio() == 1)
            )LUA");
            ASSERT_TRUE(changed) << changed.error().what();
            EXPECT_EQ((*config)->get("zoomLevel"), Json(2.f));
            camera.set_center_world_position({101, 100});
            check({4, .125, .25, 100, 408, 100, 1});
            WorldFrameView inner{camera.render_transform(), PresentationContext(.5f), 5, .25};
            {
                lua_bindings::RenderFrameScope nested(inner, {}, {});
                check({5, .25, .5, 101, 400, 101, 2});
            }
            check({4, .125, .25, 100, 408, 100, 1});
        }
        check({0, 0, 1, 101, 400, 101, 2});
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

const GameTestRegistration
    SONGBOOK_PLAYBACK("LuaSongbook", "PlaybackAndInstrumentStateThroughBindings",
                      [](GameTest& fixture) {
                          auto domain = Songbook::create(fixture.root(), "human");
                          ASSERT_TRUE(domain) << domain.error().what();
                          auto callbacks = lua_bindings::make_songbook_callbacks(**domain);
                          ASSERT_TRUE(callbacks) << callbacks.error().what();
                          auto engine = LuaEngine::create();
                          ASSERT_TRUE(engine) << engine.error().what();
                          auto context = (*engine)->create_context();
                          ASSERT_TRUE(context) << context.error().what();
                          ASSERT_TRUE(context->set_callbacks("songbook", *callbacks));
                          auto played = context->load(R"LUA(
            assert(not songbook.active())
            assert(select('#', songbook.play({resource="/songs/test.abc"}, "group")) == 1)
            assert(songbook.active() and songbook.band() == "group")
            assert(songbook.song().resource == "/songs/test.abc")
            assert(songbook.keepAlive("piano", {3, 4}) == nil)
            assert(not pcall(songbook.keepAlive, "flute", false))
            assert(songbook.instrument() == "piano")
            assert(not songbook.instrumentPlaying())
            assert(songbook.stop() == nil)
            assert(not songbook.active() and songbook.song() == nil)
        )LUA");
                          ASSERT_TRUE(played) << played.error().what();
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

const GameTestRegistration PLANET_TEXT_PRESENTATION(
    "LuaPlanetText", "NativeTimerDomainAndPersistentSessionPresentation", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

}  // namespace
