import std;
import star.main_interface_types;
import star.test_universe;
import star.universe_client;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.button_widget;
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
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.color;
import star.canvas_widget;
import star.widget_lua_bindings;
import star.voice;
import star.renderer;
import star.audio;
import star.mixer;
import star.widget_parsing;
#if defined(__linux__)
import star.application;
import star.application_controller;
import star.input;
import star.gui_reader;
import star.gui_types;
#endif
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

const GameTestRegistration GUI_READER_INCLUDES(
    "GuiReader", "RecursiveIncludesRejectOnlyActivePathsAndRecover", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

const GameTestRegistration PANE_INPUT_FAILURE(
    "PaneManager", "BadInputReleasesCaptureButKeepsCleanupAndHostFailures", [](GameTest& fixture) {
        struct InputPane final : Pane {
            explicit InputPane(GuiContext& context) : Pane(context) {}
            std::expected<bool, StarException> send_event(InputEvent const&) override {
                return std::unexpected(pane_local_input_error(error));
            }
            StarException error = JsonException("bad pane field");
        };
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        PaneManager manager(**context);
        auto window = Pane::create(**context);
        auto editor = text_editor(**context, "A");
        ASSERT_TRUE(window && editor);
        (*window)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE((*window)->add_child("editor", *editor));
        ASSERT_TRUE(manager.display_pane(PaneLayer::Window, *window));
        ASSERT_TRUE((*editor)->focus());

        auto pane = std::make_shared<InputPane>(**context);
        pane->set_anchor(PaneAnchor::BottomLeft);
        auto captured = text_editor(**context, "");
        ASSERT_TRUE(captured);
        ASSERT_TRUE(pane->add_child("captured", *captured));
        ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, pane));
        ASSERT_TRUE((*captured)->focus());
        pane->set_drag_active(true, {});
        ASSERT_EQ(manager.keyboard_captured_pane(), pane);
        ASSERT_EQ(manager.send_input_event(TextInputEvent{"B"}), true);
        EXPECT_FALSE(manager.is_displayed(pane));
        EXPECT_FALSE(pane->drag_active());
        EXPECT_FALSE(pane->has_focused_child());
        EXPECT_EQ((*editor)->get_text(), String("A"));
        ASSERT_EQ(manager.send_input_event(TextInputEvent{"C"}), true);
        EXPECT_EQ((*editor)->get_text(), String("AC"));

        auto fail = [](std::shared_ptr<Pane> const&) -> std::expected<void, StarException> {
            return std::unexpected(StarException("dismissal failed"));
        };
        ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, pane, fail));
        pane->error = StarException("host failed");
        EXPECT_FALSE(manager.send_input_event(TextInputEvent{"D"}));
        ASSERT_TRUE(manager.is_displayed(pane));
        pane->error = JsonException("bad pane field");
        auto result = manager.send_input_event(TextInputEvent{"E"});
        ASSERT_FALSE(result);
        EXPECT_TRUE(result.error().has_related_error());
        EXPECT_FALSE(manager.is_displayed(pane));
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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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

}  // namespace
