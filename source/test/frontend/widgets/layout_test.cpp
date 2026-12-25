#if defined(__linux__)
import std;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.image_metadata_database;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.assets;
import star.asset_path;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.player;
import star.player_factory;
import star.image_widget;
import star.item;
import star.item_database;
import star.item_slot_widget;
import star.color;
import star.casting;
import star.vertical_layout;
import star.flow_layout;
import star.widget_lua_bindings;
import star.image;
import star.text;
import star.string_view;
import star.anchor_types;
import star.text_painter;
import star.renderer;
import star.buffer;
import star.widget_parsing;
import star.item_bag;
import star.item_grid_widget;
import star.item_descriptor;
import star.application;
import star.application_controller;
import star.input;
import star.label_widget;
import star.gui_reader;
import star.slider_bar;
import star.large_char_plate_widget;
import star.player_types;
import star.gui_types;
import star.asset_texture_group;
import star.frontend_test;
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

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
    // At 1.5x this must match 13 * 1.5 (19 px), not 13.9 * 1.5 (20 px).
    spec.set("fontSize", 13.9);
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

    ASSERT_TRUE(renderer.flush());
    ASSERT_TRUE(label->set_font_size(0));
    EXPECT_EQ(label->size().y(), 0);
    EXPECT_FALSE(label->set_font_size(-1));
    ASSERT_TRUE(label->render(clip));
    EXPECT_TRUE(draws.empty());
    ASSERT_TRUE(label->set_font_size(13));
    checkPrefix();
    ASSERT_TRUE(label->render(clip));
    EXPECT_EQ(draws.size(), 2u);

    auto owner = std::make_shared<Widget>(gui);
    ASSERT_TRUE(owner->add_child("panel", std::make_shared<Widget>(gui)));
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua);
    auto dynamic = std::make_shared<GuiReader>(gui);
    dynamic->register_callback("edit",
                               [](Widget&) -> std::expected<void, StarException> { return {}; });
    auto callbacks = lua_bindings::make_widget_callbacks(gui, *owner, dynamic);
    ASSERT_TRUE(callbacks && lua->set_callbacks("widget", *callbacks));
    auto created = lua->eval<bool>(R"LUA(
        local function add(kind, size, name)
            widget.addChild("panel", {type=kind, fontSize=size, value="WWW"}, name)
        end
        for _, size in ipairs({-1, -0.5, "8", "8.5", 4294967296}) do
            assert(not pcall(add, "label", size, "bad"))
            assert(not pcall(add, "textbox", size, "edit"))
        end
        for _, size in ipairs({0, 0.5, 2147483646}) do
            assert(not pcall(add, "textbox", size, "edit"))
        end
        add("textbox", 9.99, "edit")
        assert(widget.getSize("panel.edit")[2] == 11)
        assert(not pcall(widget.setTextStyle, "panel.edit", {fontSize=0}))
        add("label", 8.5, "fraction")
        assert(widget.getSize("panel.fraction")[2] == 8)
        add("label", 0.5, "subpixel")
        assert(widget.getSize("panel.subpixel")[2] == 0)
        add("label", 0, "name")
        assert(widget.getText("panel.name") == "WWW" and widget.getSize("panel.name")[2] == 0)
        widget.setTextStyle("panel.name", {fontSize=8})
        return widget.getSize("panel.name")[2] == 8
    )LUA");
    ASSERT_TRUE(created) << created.error().what();
    EXPECT_TRUE(*created);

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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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

}  // namespace
#endif
