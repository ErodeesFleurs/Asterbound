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
import star.lua;
import star.lua_root;
import star.lua_components;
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
import star.player;
import star.player_factory;
import star.image_widget;
import star.image_stretch_widget;
import star.progress_widget;
import star.math_common;
import star.color;
import star.line;
import star.drawable;
import star.casting;
import star.flow_layout;
import star.canvas_widget;
import star.widget_lua_bindings;
import star.entity_rendering_types;
import star.poly;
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
import star.buffer;
import star.widget_parsing;
#if defined(__linux__)
import star.button_widget;
import star.fuel_widget;
import star.application;
import star.application_controller;
import star.gui_reader;
import star.gui_types;
import star.asset_texture_group;
import star.humanoid;
import star.portrait_entity;
import star.portrait_widget;
#endif
import star.frontend_test;
#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

#if defined(__linux__)
void exercise_gui_texture_reload(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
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

void exercise_deferred_image_calls(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    String script = R"LUA(function submit()
    local path = "/objects/outpost/techlab/techlabscientistportrait.png"
    local bad = path .. "?replace;010=373737;110=1c1d1c.2"
    widget.bindCanvas("direct"):drawImage(bad, {0, 0})
    widget.bindCanvas("batch"):drawDrawables({{image=bad, centered=false}})
    widget.bindCanvas("json"):drawJsonDrawable({image=bad, centered=false})
    widget.setButtonCheckedImages("button", {base=bad})
    widget.setButtonOverlayImage("button", bad)
end)LUA";
    ASSERT_TRUE(write_test_assets(overlay, {{"_metadata", R"({"name":"DeferredImageProbe"})"},
                                            {"submit.lua", script}}));
    auto settings = fixture.root_settings();
    settings.assetsSettings.missingImage = {};
    auto owned = create_private_overlay_root(std::move(settings), *directory, overlay);
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    auto owner = std::make_shared<Widget>(gui);
    auto direct = CanvasWidget::create(gui);
    auto batch = CanvasWidget::create(gui);
    auto json = CanvasWidget::create(gui);
    auto button = ButtonWidget::create(gui);
    ASSERT_TRUE(direct && batch && json && button);
    ASSERT_TRUE(owner->add_child("direct", *direct));
    ASSERT_TRUE(owner->add_child("batch", *batch));
    ASSERT_TRUE(owner->add_child("json", *json));
    ASSERT_TRUE(owner->add_child("button", *button));
    {
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto lua = (*luaRoot)->create_context("/submit.lua");
        ASSERT_TRUE(lua) << lua.error().what();
        auto callbacks = lua_bindings::make_widget_callbacks(gui, *owner);
        ASSERT_TRUE(callbacks && lua->set_callbacks("widget", *callbacks));
        auto submitted = lua->load("submit()");
        ASSERT_TRUE(submitted) << submitted.error().what();
    }

    // All consumers request the same failed texture after the VM is gone.
    auto check = [](Widget& widget, std::string_view api, int line) {
        SCOPED_TRACE(api);
        widget.set_size({20, 20});
        auto rendered = widget.render(widget.screen_bound_rect());
        ASSERT_FALSE(rendered);
        EXPECT_TRUE(exception_summary(rendered.error()).contains("Invalid hex digit"));
        auto const& call = rendered.error().diagnostic_summary()->imageCall;
        ASSERT_TRUE(call);
        EXPECT_EQ(call->source, "/submit.lua");
        EXPECT_TRUE(call->provider.contains("DeferredImageProbe"));
        EXPECT_EQ(call->line, line);
        EXPECT_EQ(call->api, api);
    };
    check(**direct, "drawImage", 4);
    check(**batch, "drawDrawables", 5);
    check(**json, "drawJsonDrawable", 6);
    check(**button, "setButtonOverlayImage", 8);
    (*button)->set_checked(true);
    check(**button, "setButtonCheckedImages", 7);
}

const GameTestRegistration DEFERRED_IMAGE_CALLS(
    "GuiContext", "DeferredImageFailuresKeepLuaCallSites",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_deferred_image_calls); });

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
#endif

const GameTestRegistration DRAWABLE_BATCH_SOURCE(
    "LuaDrawable", "BatchScopesIncludeArgumentConversionAndStopOnDuplicate", [](GameTest& fixture) {
        struct Submissions {
            std::vector<Drawable> images;

            void submit(Drawable image) {
                images.push_back(std::move(image));
            }
        } submissions;
        LuaCallbacks callbacks;
        auto result =
            callbacks.register_all(bind_image_method<&Submissions::submit>("submit", submissions),
                                   bind_image_callback("paint",
                                                       [&](Drawable image) {
                                                           submissions.submit(std::move(image));
                                                       }),
                                   bind_method<&Submissions::submit>("plain", submissions),
                                   bind_image_method<&Submissions::submit>("plain", submissions),
                                   bind_callback("later", [] { return true; }));
        ASSERT_FALSE(result);
        EXPECT_TRUE(std::string_view(result.error().what())
                        .contains("Lua callback 'plain' was registered twice"));

        auto root = LuaRoot::create(fixture.root());
        ASSERT_TRUE(root) << root.error().what();
        auto context = (*root)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->set_callbacks("draw", callbacks));
        auto loaded = context->load(
            R"LUA(local image = {image="/humanoid/human/malehead.png?flipx", centered=false}
draw.submit(image)
draw.paint(image)
assert(not pcall(draw.paint, {}))
draw.plain(image)
assert(draw.later == nil))LUA",
            "/draw.lua");
        ASSERT_TRUE(loaded) << loaded.error().what();
        EXPECT_FALSE(ImageScriptScope::current());
        ASSERT_EQ(submissions.images.size(), 3u);
        for (size_t i = 0; i < submissions.images.size(); ++i) {
            auto const& image = submissions.images[i];
            ASSERT_TRUE(image.is_image());
            auto const& directives = image.image_part().image.directives.list();
            ASSERT_EQ(directives.size(), 1u);
            auto source = directives[0].script_source();
            if (i == 2) {
                EXPECT_FALSE(source);
            } else {
                ASSERT_TRUE(source);
                EXPECT_EQ(source->source, "/draw.lua");
                EXPECT_EQ(source->line, static_cast<int>(i) + 2);
                EXPECT_EQ(source->api, i == 0 ? "submit" : "paint");
            }
        }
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

}  // namespace
