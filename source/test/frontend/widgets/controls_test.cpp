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
import star.button_group;
import star.text_box_widget;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.assets;
import star.asset_path;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.image_widget;
import star.item;
import star.item_database;
import star.item_slot_widget;
import star.color;
import star.casting;
import star.widget_lua_bindings;
import star.unicode;
import star.image;
import star.text;
import star.anchor_types;
import star.renderer;
import star.buffer;
import star.widget_parsing;
#if defined(__linux__)
import star.application;
import star.application_controller;
import star.input;
import star.gui_reader;
import star.base_script_pane;
import star.lua_root;
import star.scroll_area;
import star.tab_set;
import star.gui_types;
import star.asset_texture_group;
#endif
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

const GameTestRegistration ITEM_SLOT_INDICATOR(
    "ItemSlotWidget", "NewIndicatorRequiresTriggerAndRestarts", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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
    ASSERT_TRUE(icon("tool.png", {16, 16}, {255, 255, 255, 255}));
    ASSERT_TRUE(icon("placeholder.png", {64, 64}, {0, 0, 0, 0}));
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
             "text":"Radio","fontSize":0,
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
    EXPECT_EQ((*first)->size(), Vec2I(10, 12));
    EXPECT_EQ((*second)->size(), Vec2I(8, 10));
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
    expectImage(**first, "/child.png", {});
    expectImage(**second, "/disabled.png", {-3, 1});
    ASSERT_TRUE((*second)->check());
    EXPECT_EQ(calls, 1u);
    expectImage(**first, "/disabled.png", {-2, 2});
    expectImage(**second, "/group.png", {});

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
                   "disabled":true,"sustainCallbackOnDownHold":true,"pressedOffset":[4,2],
                   "caption":"^red;Hidden","fontSize":0.5},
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
    EXPECT_EQ((*ordinary)->get_text(), "^red;Hidden");
    EXPECT_EQ((*first)->get_text(), "Radio");
    EXPECT_TRUE((*ordinary)->is_checkable());
    EXPECT_TRUE((*ordinary)->is_checked());
    EXPECT_TRUE((*ordinary)->sustain_callback_on_down_hold());
    EXPECT_EQ((*ordinary)->pressed_offset(), Vec2I(4, 2));
    EXPECT_EQ((*ordinary)->size(), Vec2I(10, 12));
    expectImage(**ordinary, "/child.png", {});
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

    // A 16px toolbar button must not cover the next control 18px away.
    auto tool = reader.make_single("options", JsonObject{{"type", "button"},
                                                         {"base", "/tool.png"},
                                                         {"disabledImage", "/placeholder.png"}});
    ASSERT_TRUE(tool);
    auto toolbarButton = as<ButtonWidget>(*tool);
    ASSERT_TRUE(toolbarButton);
    EXPECT_EQ(toolbarButton->size(), Vec2I(16, 16));
    expectImage(*toolbarButton, "/tool.png", {});
    EXPECT_FALSE(toolbarButton->in_member({8, 18}));
    toolbarButton->disable();
    expectImage(*toolbarButton, "/placeholder.png", {-24, -24});
    toolbarButton->enable();
    expectImage(*toolbarButton, "/tool.png", {});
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
    auto sizedButton = [&](Json size) {
        return reader.make_single("options", JsonObject{{"type", "button"},
                                                        {"invisible", true},
                                                        {"fontSize", std::move(size)}});
    };
    EXPECT_FALSE(sizedButton(-0.5));
    EXPECT_FALSE(sizedButton("8"));
    // Supply non-finite values at runtime so fast-math cannot fold the inputs away.
    for (auto bits : {0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000001ull}) {
        volatile std::uint64_t input = bits;
        Json size(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
        ASSERT_EQ(std::bit_cast<std::uint64_t>(size.as<double>().value_or(0)), bits);
        EXPECT_FALSE(sizedButton(std::move(size)));
    }
    constexpr std::int64_t MAX_FONT_SIZE = std::numeric_limits<int>::max();
    EXPECT_TRUE(sizedButton(8.5));
    EXPECT_TRUE(sizedButton(MAX_FONT_SIZE + 0.5));
    for (auto size : {std::int64_t(-1), std::int64_t(0), MAX_FONT_SIZE, MAX_FONT_SIZE + 1}) {
        SCOPED_TRACE(size);
        auto single = sizedButton(size);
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
    EXPECT_EQ((*second)->size(), Vec2I(8, 10));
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

void exercise_scroll_buttons(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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
    ASSERT_TRUE(click(**down));
    EXPECT_EQ(area->scroll_offset(), Vec2I());
    area->set_scroll_offset(area->max_scroll_position());
    ASSERT_TRUE(click(**up));
    ASSERT_TRUE(click(**right));
    EXPECT_EQ(area->scroll_offset(), area->max_scroll_position());
    area->set_scroll_offset({});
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
        "tabButtonSpacing":[2,3],"tabButtonTextOffset":null,
        "tabButtonPressedImage":null,"tabButtonPressedImageSelected":null,
        "tabButtonHoverImage":"/tab.png","tabButtonBaseImageSelected":"/selected.png",
        "tabs":[{"tabName":"first","tabTitle":"","children":{}},
                {"tabName":"second","tabTitle":"","children":{}}]
    })");
    ASSERT_TRUE(spec);
    auto invalidOffset = Json::parse(R"({
        "type":"tabSet","tabButtonBaseImage":"/tab.png","tabButtonHoverImage":"/tab.png",
        "tabButtonPressedOffset":null,"size":[60,30],
        "tabs":[{"tabName":"first","tabTitle":"","children":{}}]
    })");
    ASSERT_TRUE(invalidOffset);
    EXPECT_FALSE(reader.make_single("invalidOffset", *invalidOffset));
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
    auto verticalThumb = area->require_child<ScrollThumb>("vScrollBar.thumb");
    ASSERT_TRUE(verticalThumb);
    for (auto wheel : {MouseWheel::Down, MouseWheel::Up}) {
        auto const edge = wheel == MouseWheel::Down ? Vec2I{} : area->max_scroll_position();
        ASSERT_TRUE(place(edge));
        auto const position = content->screen_position();
        auto const thumbPosition = (*verticalThumb)->screen_position();
        auto const point = pixel(origin + Vec2I(40, 40));
        for (int i = 0; i < 3; ++i)
            ASSERT_EQ(area->send_event(MouseWheelEvent{wheel, point}), true);
        EXPECT_EQ(area->scroll_offset(), edge);
        ASSERT_TRUE(draw());
        EXPECT_EQ(content->screen_position(), position);
        EXPECT_EQ((*verticalThumb)->screen_position(), thumbPosition);

        auto const outside = edge + (wheel == MouseWheel::Down ? Vec2I(-20, -20) : Vec2I(20, 20));
        ASSERT_TRUE(place(outside));
        EXPECT_EQ(area->scroll_offset(), outside);
        EXPECT_EQ(content->screen_position(), position);
        EXPECT_EQ((*verticalThumb)->screen_position(), thumbPosition);
        auto const reverse = wheel == MouseWheel::Down ? MouseWheel::Up : MouseWheel::Down;
        ASSERT_EQ(area->send_event(MouseWheelEvent{reverse, point}), true);
        EXPECT_NE(area->scroll_offset()[1], edge[1]);
        EXPECT_EQ(area->scroll_offset()[0], outside[0]);
    }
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

void exercise_custom_wheel(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    auto lua = LuaRoot::create(root);
    ASSERT_TRUE(lua);
    PaneManager manager(**context);
    auto layout = Json::parse(R"({
        "view":{"type":"scrollArea","size":[100,80],
            "horizontalScroll":false,"verticalScroll":false,
            "children":{"content":{"type":"widget","size":[100,300]}}}
    })");
    ASSERT_TRUE(layout);
    JsonObject config{{"gui", *layout}};
    auto custom = BaseScriptPane::create(**context, config, true);
    config.set("wheelFallback", true);
    auto fallback = BaseScriptPane::create(**context, config, true);
    ASSERT_TRUE(custom && fallback);
    for (auto const& pane : {*custom, *fallback}) {
        ASSERT_TRUE(pane->set_lua_root(*lua));
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(manager.display_pane(PaneLayer::Hud, pane));
        ASSERT_TRUE(pane->render(pane->screen_bound_rect()));
    }
    auto view = (*custom)->require_child<ScrollArea>("view");
    auto bar = (*fallback)->require_child<ScrollArea>("view");
    ASSERT_TRUE(view && bar);
    (*bar)->set_vertical_scroll(true);
    Vec2I const initial{0, 100};
    (*bar)->set_scroll_offset(initial);
    (*view)->set_scroll_offset(initial);
    auto const inside = Vec2F(40, 40) * (*context)->interface_scale();
    auto const outside = Vec2F(120, 40) * (*context)->interface_scale();
    for (auto wheel : {MouseWheel::Up, MouseWheel::Down}) {
        ASSERT_EQ(manager.send_input_event(MouseWheelEvent{wheel, inside}), true);
        EXPECT_EQ((*view)->scroll_offset(), initial);
        EXPECT_EQ((*bar)->scroll_offset(), initial);
        EXPECT_EQ(manager.send_input_event(MouseWheelEvent{wheel, outside}), false);
    }
    (*view)->set_horizontal_scroll(true);
    ASSERT_EQ(manager.send_input_event(MouseWheelEvent{MouseWheel::Down, inside}), true);
    EXPECT_LT((*bar)->scroll_offset()[1], initial[1]);
    (*bar)->set_scroll_offset(initial);
    ASSERT_TRUE((*view)->hide());
    auto modal = Pane::create(**context);
    ASSERT_TRUE(modal);
    ASSERT_TRUE(manager.display_pane(PaneLayer::ModalWindow, *modal));
    ASSERT_EQ(manager.send_input_event(MouseWheelEvent{MouseWheel::Up, inside}), false);
    EXPECT_EQ((*bar)->scroll_offset(), initial);
    ASSERT_TRUE(manager.dismiss_pane(*modal));
    ASSERT_EQ(manager.send_input_event(MouseWheelEvent{MouseWheel::Up, inside}), true);
    EXPECT_GT((*bar)->scroll_offset()[1], initial[1]);
    ASSERT_TRUE(manager.dismiss_all_panes());
}

const GameTestRegistration CUSTOM_WHEEL("ScrollArea", "ScriptViewportPrecedesGlobalWheelFallback",
                                        [](GameTest& fixture) {
                                            run_surface_scenario(fixture, exercise_custom_wheel);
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
#endif

}  // namespace
