import star.json_extra;
import std;
import star.algorithm;
import star.memory;
import star.json;
import star.id_map;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.casting;
import star.game_types;
import star.strong_typedef;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.data_stream;
import star.lua;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.string;
import star.text;
import star.poly;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;

import star.lua_root;
import star.lua_components;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_recipe;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.widget_lua_bindings;
import star.lua_game_converters;
import star.canvas_widget;
import star.label_widget;
import star.list_widget;
import star.button_group;
import star.button_widget;
import star.text_box_widget;
import star.progress_widget;
import star.portrait_entity;
import star.portrait_widget;
import star.image_widget;
import star.slider_bar;
import star.animation;
import star.item_slot_widget;
import star.item_grid_widget;
import star.layout;
import star.flow_layout;
import star.image_stretch_widget;
import star.scroll_area;

import star.item_bag;

import star.matrix3;
namespace Star {

namespace {

template <typename T, typename Function>
[[nodiscard]] auto with_widget(std::weak_ptr<Widget> const& parent, String const& name,
                               Function&& function)
    -> std::invoke_result_t<Function, std::shared_ptr<T>> {
    auto owner = parent.lock();
    if (!owner)
        return std::unexpected(GuiException("Widget callback target no longer exists"));
    auto widget = owner->fetch_child<T>(name);
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    if (!*widget)
        return {};
    return std::invoke(std::forward<Function>(function), std::move(*widget));
}

std::expected<TextStyle, StarException> canvas_text_style(Json const& sizeOrStyle,
                                                          std::optional<Color> const& color,
                                                          std::optional<float> spacing,
                                                          std::optional<String> const& font,
                                                          std::optional<String> const& directives) {
    if (sizeOrStyle.is_type(Json::Type::Object))
        return TextStyle::create(sizeOrStyle);
    auto size = sizeOrStyle.to_uint();
    if (!size)
        return std::unexpected(std::move(size.error()));
    TextStyle style;
    style.fontSize = *size;
    style.color = color.value_or(Color::PALETTE_WHITE).to_rgba();
    style.lineSpacing = spacing.value_or(DEFAULT_LINE_SPACING);
    style.font = font.value_or("");
    style.directives = directives.value_or("");
    return style;
}

struct RetireMemberCallback {
    std::reference_wrapper<std::optional<LuaFunction>> callback;
    void operator()() const {
        callback.get().reset();
    }
};

struct ScopedMemberCallback {
    ScopedMemberCallback(LuaFunction function, std::stop_token lifetime,
                         std::optional<std::reference_wrapper<LuaBaseComponent>> issuer)
        : callback(std::move(function)),
          lifetime(lifetime),
          issuer(issuer),
          retirement(lifetime, RetireMemberCallback{std::ref(callback)}) {}

    std::optional<LuaFunction> callback;
    std::stop_token lifetime;
    std::optional<std::reference_wrapper<LuaBaseComponent>> issuer;
    std::stop_callback<RetireMemberCallback> retirement;
};
}  // namespace

std::expected<LuaMethods<LuaCanvas>, StarException> LuaUserDataMethods<LuaCanvas>::make() {
    LuaMethods<LuaCanvas> methods;
    auto registerCanvasMethod = [&]<typename Function>(String name, Function function)
    requires requires {
        typename FunctionTraits<Function>::result_type;
        typename FunctionTraits<Function>::ArgumentTypes;
    }
    {
        using Return = typename AlgorithmResultInfo<
            typename FunctionTraits<Function>::result_type>::value_type;
        auto guarded =
            [function = std::move(function)]<typename... Args>(
                std::type_identity<std::tuple<std::shared_ptr<CanvasWidget>, Args...>>) mutable {
                return [function = std::move(function)](LuaCanvas const& handle,
                                                        Args... args) mutable
                           -> std::expected<Return, StarException> {
                    if (handle.lifetime.stop_requested() || handle.hostLifetime.stop_requested())
                        return std::unexpected(GuiException("Canvas callback scope is retired"));
                    auto owner = handle.owner ? handle.owner->lock() : std::shared_ptr<Widget>{};
                    if (handle.owner && !owner)
                        return std::unexpected(
                            GuiException("Canvas callback target no longer exists"));
                    if constexpr (std::is_void_v<typename FunctionTraits<Function>::result_type>) {
                        std::invoke(function, handle.canvas, std::forward<Args>(args)...);
                        return {};
                    } else {
                        return std::invoke(function, handle.canvas, std::forward<Args>(args)...);
                    }
                };
            }(std::type_identity<typename FunctionTraits<Function>::ArgumentTypes>{});
        return methods.register_method(std::move(name), std::move(guarded));
    };
    if (auto registered = registerCanvasMethod("size",
                                               [](std::shared_ptr<CanvasWidget> canvas) {
                                                   return canvas->size();
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = registerCanvasMethod("mousePosition",
                                               [](std::shared_ptr<CanvasWidget> canvas) {
                                                   return canvas->mouse_position();
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("clear",
                                 [](std::shared_ptr<CanvasWidget> canvas) { canvas->clear(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("pushClipRect",
                                 [](std::shared_ptr<CanvasWidget> canvas, RectF const& rect) {
                                     canvas->push_clip_rect(rect);
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = registerCanvasMethod("popClipRect",
                                               [](std::shared_ptr<CanvasWidget> canvas) {
                                                   return canvas->pop_clip_rect();
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawDrawable",
                                 [](std::shared_ptr<CanvasWidget> canvas, Drawable drawable,
                                    std::optional<Vec2F> position, std::optional<float> scale,
                                    std::optional<Vec2F> translation,
                                    std::optional<float> finalScale) {
                                     canvas->draw_drawable(std::move(drawable),
                                                           position.value_or(Vec2F()),
                                                           scale.value_or(1),
                                                           translation.value_or(Vec2F()),
                                                           finalScale.value_or(1));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawDrawables",
                                 [](std::shared_ptr<CanvasWidget> canvas, List<Drawable> drawables,
                                    std::optional<Vec2F> position, std::optional<float> scale,
                                    std::optional<Vec2F> translation,
                                    std::optional<float> finalScale) {
                                     canvas->draw_drawables(std::move(drawables),
                                                            position.value_or(Vec2F()),
                                                            scale.value_or(1),
                                                            translation.value_or(Vec2F()),
                                                            finalScale.value_or(1));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawJsonDrawable",
                                 [](std::shared_ptr<CanvasWidget> canvas, Json config,
                                    std::optional<Vec2F> position)
                                     -> std::expected<void, StarException> {
                                     auto metadata =
                                         canvas->context().root().image_metadata_database();
                                     if (!metadata)
                                         return std::unexpected(std::move(metadata.error()));
                                     auto drawable = Drawable::create(**metadata, config);
                                     if (!drawable)
                                         return std::unexpected(std::move(drawable.error()));
                                     canvas->draw_drawable(std::move(*drawable),
                                                           position.value_or(Vec2F()));
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawJsonDrawables",
                                 [](std::shared_ptr<CanvasWidget> canvas, JsonArray configs,
                                    std::optional<Vec2F> position)
                                     -> std::expected<void, StarException> {
                                     auto metadata =
                                         canvas->context().root().image_metadata_database();
                                     if (!metadata)
                                         return std::unexpected(std::move(metadata.error()));
                                     for (auto const& config : configs) {
                                         auto drawable = Drawable::create(**metadata, config);
                                         if (!drawable)
                                             return std::unexpected(std::move(drawable.error()));
                                         canvas->draw_drawable(std::move(*drawable),
                                                               position.value_or(Vec2F()));
                                     }
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawImage",
                                 [](std::shared_ptr<CanvasWidget> canvas, String image,
                                    Vec2F position, std::optional<float> scale,
                                    std::optional<Color> color, std::optional<bool> centered) {
                                     if (centered.value_or(false))
                                         canvas->draw_image_centered(image, position,
                                                                     scale.value_or(1.0f),
                                                                     color
                                                                         .value_or(
                                                                             Color::PALETTE_WHITE)
                                                                         .to_rgba());
                                     else
                                         canvas->draw_image(image, position, scale.value_or(1.0f),
                                                            color.value_or(Color::PALETTE_WHITE)
                                                                .to_rgba());
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawImageDrawable",
                                 [](std::shared_ptr<CanvasWidget> canvas, String image,
                                    Vec2F position,
                                    std::variant<std::monostate, Vec2F, float> scale,
                                    std::optional<Color> color, std::optional<float> rotation)
                                     -> std::expected<void, StarException> {
                                     auto metadata =
                                         canvas->context().root().image_metadata_database();
                                     if (!metadata)
                                         return std::unexpected(std::move(metadata.error()));
                                     auto drawable =
                                         Drawable::make_image(**metadata, image, 1.0, true,
                                                              {0.0, 0.0},
                                                              color.value_or(Color::PALETTE_WHITE));
                                     if (!drawable)
                                         return std::unexpected(std::move(drawable.error()));
                                     if (std::holds_alternative<Vec2F>(scale))
                                         drawable->transform(
                                             Mat3F::scaling(std::get<Vec2F>(scale)));
                                     else if (std::holds_alternative<float>(scale))
                                         drawable->transform(
                                             Mat3F::scaling(std::get<float>(scale)));
                                     if (rotation)
                                         drawable->rotate(*rotation);
                                     canvas->draw_drawable(std::move(*drawable), position);
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawImageRect",
                                 [](std::shared_ptr<CanvasWidget> canvas, String image,
                                    RectF texture, RectF screen, std::optional<Color> color) {
                                     canvas->draw_image_rect(std::move(image), texture, screen,
                                                             color.value_or(Color::PALETTE_WHITE)
                                                                 .to_rgba());
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawTiledImage",
                                 [](std::shared_ptr<CanvasWidget> canvas, String image,
                                    Vec2D offset, RectF screen, std::optional<float> scale,
                                    std::optional<Color> color) {
                                     canvas->draw_tiled_image(std::move(image),
                                                              scale.value_or(1.0f), offset, screen,
                                                              color.value_or(Color::PALETTE_WHITE)
                                                                  .to_rgba());
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawLine",
                                 [](std::shared_ptr<CanvasWidget> canvas, Vec2F begin, Vec2F end,
                                    std::optional<Color> color, std::optional<float> width) {
                                     canvas
                                         ->draw_line(begin, end,
                                                     color.value_or(Color::PALETTE_WHITE).to_rgba(),
                                                     width.value_or(1.0f));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawRect",
                                 [](std::shared_ptr<CanvasWidget> canvas, RectF rect,
                                    std::optional<Color> color) {
                                     canvas->draw_rect(rect, color.value_or(Color::PALETTE_WHITE)
                                                                 .to_rgba());
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawPoly",
                                 [](std::shared_ptr<CanvasWidget> canvas, PolyF poly,
                                    std::optional<Color> color, std::optional<float> width) {
                                     canvas
                                         ->draw_poly(poly,
                                                     color.value_or(Color::PALETTE_WHITE).to_rgba(),
                                                     width.value_or(1.0f));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawTriangles",
                                 [](std::shared_ptr<CanvasWidget> canvas, List<PolyF> polygons,
                                    std::optional<Color> color)
                                     -> std::expected<void, StarException> {
                                     List<std::tuple<Vec2F, Vec2F, Vec2F>> triangles;
                                     triangles.reserve(polygons.size());
                                     for (auto const& polygon : polygons) {
                                         if (polygon.sides() != 3)
                                             return std::unexpected(StarException(
                                                 "Triangle must have exactly 3 sides"));
                                         triangles.emplace_back(polygon.vertex(0),
                                                                polygon.vertex(1),
                                                                polygon.vertex(2));
                                     }
                                     canvas->draw_triangles(triangles,
                                                            color.value_or(Color::PALETTE_WHITE)
                                                                .to_rgba());
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawText",
                                 [](std::shared_ptr<CanvasWidget> canvas, String text, Json config,
                                    Json sizeOrStyle, std::optional<Color> color,
                                    std::optional<float> spacing, std::optional<String> font,
                                    std::optional<String> directives)
                                     -> std::expected<void, StarException> {
                                     auto positioning = TextPositioning::create(config);
                                     if (!positioning)
                                         return std::unexpected(std::move(positioning.error()));
                                     auto style = canvas_text_style(sizeOrStyle, color, spacing,
                                                                    font, directives);
                                     if (!style)
                                         return std::unexpected(std::move(style.error()));
                                     canvas->draw_text(std::move(text), *positioning,
                                                       std::move(*style));
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("measureText",
                                 [](std::shared_ptr<CanvasWidget> canvas, String text, Json config,
                                    Json sizeOrStyle, std::optional<Color> color,
                                    std::optional<float> spacing, std::optional<String> font,
                                    std::optional<String> directives)
                                     -> std::expected<RectF, StarException> {
                                     auto positioning = TextPositioning::create(config);
                                     if (!positioning)
                                         return std::unexpected(std::move(positioning.error()));
                                     auto style = canvas_text_style(sizeOrStyle, color, spacing,
                                                                    font, directives);
                                     if (!style)
                                         return std::unexpected(std::move(style.error()));
                                     return canvas->measure_text(text, *positioning, *style);
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return methods;
}

namespace lua_bindings {

std::expected<LuaCallbacks, StarException>
make_widget_callbacks(GuiContext& context, Widget& widget, std::shared_ptr<GuiReader> reader) {
    auto parentWidget = widget.weak_from_this();
    if (!reader)
        reader = std::make_shared<GuiReader>(context);
    LuaCallbacks callbacks;
    if (auto registered =
            callbacks.register_callback("playSound",
                                        [parentWidget](String const& audio,
                                                       std::optional<int> loops,
                                                       std::optional<float> volume)
                                            -> std::expected<void, StarException> {
                                            auto owner = parentWidget.lock();
                                            if (!owner)
                                                return std::unexpected(GuiException(
                                                    "Widget callback target no longer exists"));
                                            auto played =
                                                owner->context().play_audio(audio,
                                                                            loops.value_or(0),
                                                                            volume.value_or(1.0f));
                                            if (!played)
                                                return std::unexpected(std::move(played.error()));
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback(
            "bindCanvas",
            [parentWidget](LuaEngine& engine, String const& widgetName)
                -> std::expected<std::optional<LuaCanvas>, StarException> {
                return with_widget<CanvasWidget>(parentWidget, widgetName,
                                                 [&](std::shared_ptr<CanvasWidget> widget)
                                                     -> std::expected<std::optional<LuaCanvas>,
                                                                      StarException> {
                                                     return LuaCanvas{.canvas = std::move(widget),
                                                                      .lifetime =
                                                                          engine.promise_lifetime(),
                                                                      .hostLifetime = {},
                                                                      .owner = parentWidget};
                                                 });
            });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getPosition",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<std::optional<Vec2I>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<Vec2I>,
                                                                             StarException> {
                                                            return widget->relative_position();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setPosition",
                                        [parentWidget](String const& widgetName,
                                                       Vec2I const& position)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->set_position(position);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getSize",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<std::optional<Vec2I>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<Vec2I>,
                                                                             StarException> {
                                                            return widget->size();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setSize",
                                        [parentWidget](String const& widgetName, Vec2I const& size)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->set_size(size);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setDrawingOffset",
                                        [parentWidget](String const& widgetName,
                                                       Vec2I const& offset)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->set_drawing_offset(offset);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setScissoringEnabled",
                                        [parentWidget](String const& widgetName, bool enabled)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            if (enabled)
                                                                widget->enable_scissoring();
                                                            else
                                                                widget->disable_scissoring();
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setVisible",
                                        [parentWidget](String const& widgetName, bool visible)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->set_visibility(visible);
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("active",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<bool>,
                                                                             StarException> {
                                                            return widget->active();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("focus",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->focus();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("hasFocus",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<bool>,
                                                                             StarException> {
                                                            auto focused = widget->has_focus();
                                                            if (!focused)
                                                                return std::unexpected(
                                                                    std::move(focused.error()));
                                                            return *focused;
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("blur",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->blur();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getData",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<Json, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<Json, StarException> {
                                                            return widget->data();
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setData",
                                        [parentWidget](String const& widgetName, Json const& data)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->set_data(data);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getChildAt",
                                        [parentWidget](Vec2I const& position)
                                            -> std::expected<std::optional<String>, StarException> {
                                            auto owner = parentWidget.lock();
                                            if (!owner)
                                                return std::unexpected(GuiException(
                                                    "Widget callback target no longer exists"));
                                            if (auto widget = owner->get_child_at(position))
                                                return widget->full_name();
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("inMember",
                                        [parentWidget](String const& widgetName,
                                                       Vec2I const& position)
                                            -> std::expected<std::optional<bool>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<bool>,
                                                                             StarException> {
                                                            return widget->in_member(position);
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("addChild",
                                        [parentWidget,
                                         reader](String const& widgetName, Json const& config,
                                                 std::optional<String> const& childName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            String name = childName.value_or(
                                                                Star::to_string(widget->context()
                                                                                    .root()
                                                                                    .random()
                                                                                    .next_u64()));
                                                            auto child =
                                                                reader->make_single(name, config);
                                                            if (!child)
                                                                return std::unexpected(
                                                                    std::move(child.error()));
                                                            if (*child)
                                                                return widget
                                                                    ->add_child(name,
                                                                                std::move(*child));
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("removeAllChildren",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->remove_all_children();
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("removeChild",
                                        [parentWidget](String const& widgetName,
                                                       String const& childName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            widget->remove_child(childName);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setHint",
                                   [parentWidget](String const& widgetName, String const& hint)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           TextBoxWidget>(parentWidget, widgetName,
                                                          [&](std::shared_ptr<TextBoxWidget> widget)
                                                              -> std::expected<void,
                                                                               StarException> {
                                                              widget->set_hint(hint);
                                                              return {};
                                                          });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getHint",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<String>, StarException> {
                                       return with_widget<
                                           TextBoxWidget>(parentWidget, widgetName,
                                                          [&](std::shared_ptr<TextBoxWidget> widget)
                                                              -> std::expected<
                                                                  std::optional<String>,
                                                                  StarException> {
                                                              return widget->get_hint();
                                                          });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setCursorPosition",
                                   [parentWidget](String const& widgetName, int position)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           TextBoxWidget>(parentWidget, widgetName,
                                                          [&](std::shared_ptr<TextBoxWidget> widget)
                                                              -> std::expected<void,
                                                                               StarException> {
                                                              return widget->set_cursor_position(
                                                                  position);
                                                          });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getCursorPosition",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<int>, StarException> {
                                       return with_widget<
                                           TextBoxWidget>(parentWidget, widgetName,
                                                          [&](std::shared_ptr<TextBoxWidget> widget)
                                                              -> std::expected<std::optional<int>,
                                                                               StarException> {
                                                              return widget->get_cursor_position();
                                                          });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setTextEditorRendering",
                                   [parentWidget](String const& name, bool enabled)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           TextBoxWidget>(parentWidget, name,
                                                          [&](std::shared_ptr<TextBoxWidget> editor)
                                                              -> std::expected<void,
                                                                               StarException> {
                                                              editor->set_editor_rendering(enabled);
                                                              return {};
                                                          });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getTextEditorState",
                                        [parentWidget](String const& name)
                                            -> std::expected<Json, StarException> {
                                            return with_widget<
                                                TextBoxWidget>(parentWidget, name,
                                                               [&](std::shared_ptr<TextBoxWidget>
                                                                       editor) {
                                                                   return editor->editor_state();
                                                               });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setTextSelection",
                                        [parentWidget](String const& name, int anchor, int cursor)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                TextBoxWidget>(parentWidget, name,
                                                               [&](std::shared_ptr<TextBoxWidget>
                                                                       editor) {
                                                                   return editor
                                                                       ->set_selection(anchor,
                                                                                       cursor);
                                                               });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setTextStyle",
                                        [parentWidget](String const& name, Json const& config)
                                            -> std::expected<void, StarException> {
                                            auto style = TextStyle::create(config);
                                            if (!style)
                                                return std::unexpected(std::move(style.error()));
                                            return with_widget<
                                                Widget>(parentWidget, name,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            if (auto label =
                                                                    as<LabelWidget>(widget))
                                                                return label->set_text_style(
                                                                    *style);
                                                            if (auto editor =
                                                                    as<TextBoxWidget>(widget))
                                                                editor->set_text_style(*style);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("getText",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<std::optional<String>, StarException> {
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<std::optional<String>,
                                                                             StarException> {
                                                            if (auto label =
                                                                    as<LabelWidget>(widget))
                                                                return label->text();
                                                            if (auto button =
                                                                    as<ButtonWidget>(widget))
                                                                return button->get_text();
                                                            if (auto textBox =
                                                                    as<TextBoxWidget>(widget))
                                                                return textBox->get_text();
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setText",
                                   [parentWidget](String const& widgetName, String const& text)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           Widget>(parentWidget, widgetName,
                                                   [&](std::shared_ptr<Widget> widget)
                                                       -> std::expected<void, StarException> {
                                                       if (auto label = as<LabelWidget>(widget))
                                                           return label->set_text(text);
                                                       if (auto button = as<ButtonWidget>(widget))
                                                           button->set_text(text);
                                                       else if (auto textBox =
                                                                    as<TextBoxWidget>(widget)) {
                                                           auto changed = textBox->set_text(text);
                                                           if (!changed)
                                                               return std::unexpected(
                                                                   std::move(changed.error()));
                                                       }
                                                       return {};
                                                   });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setTextCharLimit",
                                   [parentWidget](String const& name, std::optional<unsigned> limit)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           LabelWidget>(parentWidget, name,
                                                        [&](std::shared_ptr<LabelWidget> label) {
                                                            return label->set_text_char_limit(
                                                                limit);
                                                        });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setProgressColor",
                                   [parentWidget](String const& name, Color color,
                                                  std::optional<Color> mix,
                                                  std::optional<float> amount)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ProgressWidget>(parentWidget, name,
                                                           [&](std::shared_ptr<ProgressWidget>
                                                                   progress)
                                                               -> std::expected<void,
                                                                                StarException> {
                                                               progress->set_color(
                                                                   mix ? color.mix(*mix,
                                                                                   amount.value_or(
                                                                                       0))
                                                                       : color);
                                                               return {};
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setProgressOverlay",
                                        [parentWidget](String const& name, String const& image)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                ProgressWidget>(parentWidget, name,
                                                                [&](std::shared_ptr<ProgressWidget>
                                                                        progress)
                                                                    -> std::expected<
                                                                        void, StarException> {
                                                                    progress->set_overlay(image);
                                                                    return {};
                                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setPortraitEntity",
                                   [parentWidget](String const& name,
                                                  std::optional<LuaUserData> const& handle)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           PortraitWidget>(parentWidget, name,
                                                           [&](std::shared_ptr<PortraitWidget>
                                                                   portrait)
                                                               -> std::expected<void,
                                                                                StarException> {
                                                               std::shared_ptr<PortraitEntity>
                                                                   entity;
                                                               if (handle) {
                                                                   auto value =
                                                                       handle->get<std::shared_ptr<
                                                                           PortraitEntity>>();
                                                                   if (!value)
                                                                       return std::unexpected(
                                                                           std::move(
                                                                               value.error()));
                                                                   entity = value->get();
                                                               }
                                                               return portrait->set_entity(
                                                                   std::move(entity));
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setFontColor",
                                        [parentWidget](String const& widgetName, Color color,
                                                       std::optional<float> alpha)
                                            -> std::expected<void, StarException> {
                                            if (alpha)
                                                color.set_alpha_f(*alpha);
                                            return with_widget<
                                                Widget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<Widget> widget)
                                                            -> std::expected<void, StarException> {
                                                            if (auto label =
                                                                    as<LabelWidget>(widget))
                                                                label->set_color(color);
                                                            else if (auto button =
                                                                         as<ButtonWidget>(widget))
                                                                button->set_font_color(color);
                                                            else if (auto textBox =
                                                                         as<TextBoxWidget>(widget))
                                                                textBox->set_color(color);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setImage",
                                   [parentWidget](String const& widgetName, String const& image)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ImageWidget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<ImageWidget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->set_image(image);
                                                        });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setImageScale",
                                   [parentWidget](String const& widgetName, float scale)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ImageWidget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<ImageWidget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->set_scale(scale);
                                                        });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setImageRotation",
                                   [parentWidget](String const& widgetName, float rotation)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ImageWidget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<ImageWidget> widget)
                                                            -> std::expected<void, StarException> {
                                                            return widget->set_rotation(rotation);
                                                        });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setButtonEnabled",
                                   [parentWidget](String const& widgetName, bool enabled)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             widget->set_enabled(enabled);
                                                             return {};
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setButtonImage",
                                   [parentWidget](String const& widgetName, String const& image)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             return widget->set_images(image);
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setButtonImages",
                                   [parentWidget](String const& widgetName, Json const& images)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             auto base = images.get_string("base");
                                                             if (!base)
                                                                 return std::unexpected(
                                                                     std::move(base.error()));
                                                             auto hover =
                                                                 images.get_string("hover", "");
                                                             if (!hover)
                                                                 return std::unexpected(
                                                                     std::move(hover.error()));
                                                             auto pressed =
                                                                 images.get_string("pressed", "");
                                                             if (!pressed)
                                                                 return std::unexpected(
                                                                     std::move(pressed.error()));
                                                             auto disabled =
                                                                 images.get_string("disabled", "");
                                                             if (!disabled)
                                                                 return std::unexpected(
                                                                     std::move(disabled.error()));
                                                             return widget->set_images(*base,
                                                                                       *hover,
                                                                                       *pressed,
                                                                                       *disabled);
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setButtonCheckedImages",
                                   [parentWidget](String const& widgetName, Json const& images)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             auto base = images.get_string("base");
                                                             if (!base)
                                                                 return std::unexpected(
                                                                     std::move(base.error()));
                                                             auto hover =
                                                                 images.get_string("hover", "");
                                                             if (!hover)
                                                                 return std::unexpected(
                                                                     std::move(hover.error()));
                                                             auto pressed =
                                                                 images.get_string("pressed", "");
                                                             if (!pressed)
                                                                 return std::unexpected(
                                                                     std::move(pressed.error()));
                                                             auto disabled =
                                                                 images.get_string("disabled", "");
                                                             if (!disabled)
                                                                 return std::unexpected(
                                                                     std::move(disabled.error()));
                                                             return widget
                                                                 ->set_checked_images(*base, *hover,
                                                                                      *pressed,
                                                                                      *disabled);
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setButtonOverlayImage",
                                   [parentWidget](String const& widgetName, String const& image)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             widget->set_overlay_image(image);
                                                             return {};
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getChecked",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<bool>, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<std::optional<bool>,
                                                                              StarException> {
                                                             return widget->is_checked();
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setChecked",
                                   [parentWidget](String const& widgetName, bool checked)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonWidget>(parentWidget, widgetName,
                                                         [&](std::shared_ptr<ButtonWidget> widget)
                                                             -> std::expected<void, StarException> {
                                                             widget->set_checked(checked);
                                                             return {};
                                                         });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getSelectedOption",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<int>, StarException> {
                                       return with_widget<
                                           ButtonGroupWidget>(parentWidget, widgetName,
                                                              [&](std::shared_ptr<ButtonGroupWidget>
                                                                      widget)
                                                                  -> std::expected<
                                                                      std::optional<int>,
                                                                      StarException> {
                                                                  return widget->checked_id();
                                                              });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getSelectedData",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<Json, StarException> {
                                       return with_widget<
                                           ButtonGroupWidget>(parentWidget, widgetName,
                                                              [&](std::shared_ptr<ButtonGroupWidget>
                                                                      widget)
                                                                  -> std::expected<Json,
                                                                                   StarException> {
                                                                  if (auto button =
                                                                          widget->checked_button())
                                                                      return button->get().data();
                                                                  return {};
                                                              });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setSelectedOption",
                                   [parentWidget](String const& widgetName,
                                                  std::optional<int> index)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonGroupWidget>(parentWidget, widgetName,
                                                              [&](std::shared_ptr<ButtonGroupWidget>
                                                                      widget)
                                                                  -> std::expected<void,
                                                                                   StarException> {
                                                                  return widget->select(
                                                                      index.value_or(
                                                                          ButtonGroup::NO_BUTTON));
                                                              });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setOptionEnabled",
                                   [parentWidget](String const& widgetName, int index, bool enabled)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonGroupWidget>(parentWidget, widgetName,
                                                              [&](std::shared_ptr<ButtonGroupWidget>
                                                                      widget)
                                                                  -> std::expected<void,
                                                                                   StarException> {
                                                                  if (auto button =
                                                                          widget->button(index))
                                                                      button->get().set_enabled(
                                                                          enabled);
                                                                  return {};
                                                              });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setOptionVisible",
                                   [parentWidget](String const& widgetName, int index, bool visible)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ButtonGroupWidget>(parentWidget, widgetName,
                                                              [&](std::shared_ptr<ButtonGroupWidget>
                                                                      widget)
                                                                  -> std::expected<void,
                                                                                   StarException> {
                                                                  if (auto button =
                                                                          widget->button(index))
                                                                      return button->get()
                                                                          .set_visibility(visible);
                                                                  return {};
                                                              });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setProgress",
                                   [parentWidget](String const& widgetName, float value)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ProgressWidget>(parentWidget, widgetName,
                                                           [&](std::shared_ptr<ProgressWidget>
                                                                   widget)
                                                               -> std::expected<void,
                                                                                StarException> {
                                                               widget->set_current_progress_level(
                                                                   value);
                                                               return {};
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setSliderEnabled",
                                   [parentWidget](String const& widgetName, bool enabled)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           SliderBarWidget>(parentWidget, widgetName,
                                                            [&](std::shared_ptr<SliderBarWidget>
                                                                    widget)
                                                                -> std::expected<void,
                                                                                 StarException> {
                                                                widget->set_enabled(enabled);
                                                                return {};
                                                            });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getSliderValue",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<int>, StarException> {
                                       return with_widget<
                                           SliderBarWidget>(parentWidget, widgetName,
                                                            [&](std::shared_ptr<SliderBarWidget>
                                                                    widget)
                                                                -> std::expected<std::optional<int>,
                                                                                 StarException> {
                                                                return widget->val();
                                                            });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setSliderValue",
                                   [parentWidget](String const& widgetName,
                                                  int value) -> std::expected<void, StarException> {
                                       return with_widget<
                                           SliderBarWidget>(parentWidget, widgetName,
                                                            [&](std::shared_ptr<SliderBarWidget>
                                                                    widget)
                                                                -> std::expected<void,
                                                                                 StarException> {
                                                                return widget->set_val(value);
                                                            });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setSliderRange",
                                   [parentWidget](String const& widgetName, int min, int max,
                                                  std::optional<int> delta)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           SliderBarWidget>(parentWidget, widgetName,
                                                            [&](std::shared_ptr<SliderBarWidget>
                                                                    widget)
                                                                -> std::expected<void,
                                                                                 StarException> {
                                                                return widget
                                                                    ->set_range(min, max,
                                                                                delta.value_or(1));
                                                            });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("clearListItems",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<void, StarException> {
                                                           return widget->clear();
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("addListItem",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<String>, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<std::optional<String>,
                                                                            StarException> {
                                                           auto item = widget->add_item();
                                                           if (!item)
                                                               return std::unexpected(
                                                                   std::move(item.error()));
                                                           return (*item)->name();
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("removeListItem",
                                   [parentWidget](String const& widgetName, std::size_t index)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<void, StarException> {
                                                           return widget->remove_item(index);
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getListSelected",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<String>, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<std::optional<String>,
                                                                            StarException> {
                                                           if (widget->selected_item() != npos)
                                                               return widget->selected_widget()
                                                                   ->name();
                                                           return {};
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setListSelected",
                                   [parentWidget](String const& widgetName, String const& name)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<void, StarException> {
                                                           auto selected =
                                                               widget->fetch_child(name);
                                                           if (!selected)
                                                               return std::unexpected(
                                                                   std::move(selected.error()));
                                                           if (*selected)
                                                               return widget->set_selected_widget(
                                                                   *selected);
                                                           return {};
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("clearListSelected",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ListWidget>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ListWidget> widget)
                                                           -> std::expected<void, StarException> {
                                                           return widget->clear_selected();
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback(
            "registerMemberCallback",
            [parentWidget](LuaEngine& engine, String const& widgetName, String const& name,
                           LuaFunction callback) -> std::expected<void, StarException> {
                return with_widget<
                    ListWidget>(parentWidget, widgetName,
                                [&](std::shared_ptr<ListWidget> widget)
                                    -> std::expected<void, StarException> {
                                    auto scoped = std::make_shared<
                                        ScopedMemberCallback>(std::move(callback),
                                                              engine.promise_lifetime(),
                                                              LuaBaseComponent::active_component());
                                    widget->register_member_callback(
                                        name,
                                        [scoped = std::move(scoped)](
                                            Widget& member) -> std::expected<void, StarException> {
                                            if (scoped->lifetime.stop_requested() ||
                                                !scoped->callback)
                                                return {};
                                            // The call may retire its own group and release the stored reference.
                                            auto callback = *scoped->callback;
                                            if (scoped->issuer) {
                                                auto result = recover_lua_script_error(
                                                    scoped->issuer->get()
                                                        .invoke_callback<LuaValue>(callback,
                                                                                   member.name(),
                                                                                   member.data()));
                                                if (!result)
                                                    return std::unexpected(
                                                        std::move(result.error()));
                                                return {};
                                            }
                                            return callback.invoke<void>(member.name(),
                                                                         member.data());
                                        });
                                    return {};
                                });
            });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("refreshLayout",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<void, StarException> {
                                            return with_widget<Layout>(parentWidget, widgetName,
                                                                       [](std::shared_ptr<Layout>
                                                                              widget) {
                                                                           return widget->update(0);
                                                                       });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setImageDrawables",
                                   [parentWidget](String const& widgetName,
                                                  List<Drawable> drawables,
                                                  std::optional<Vec2F> scale)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ImageWidget>(parentWidget, widgetName,
                                                        [&](std::shared_ptr<ImageWidget> widget)
                                                            -> std::expected<void, StarException> {
                                                            if (scale)
                                                                Drawable::scale_all(drawables,
                                                                                    *scale);
                                                            return widget->set_drawables(
                                                                std::move(drawables));
                                                        });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback(
            "setItemGridItems",
            [parentWidget](String const& widgetName, JsonArray const& items,
                           std::optional<std::size_t> size) -> std::expected<void, StarException> {
                return with_widget<
                    ItemGridWidget>(parentWidget, widgetName,
                                    [&](std::shared_ptr<ItemGridWidget> widget)
                                        -> std::expected<void, StarException> {
                                        auto database = widget->context().root().item_database();
                                        if (!database)
                                            return std::unexpected(std::move(database.error()));
                                        auto bag =
                                            std::make_shared<ItemBag>(widget->context().root(),
                                                                      size.value_or(
                                                                          widget->item_slots()));
                                        for (auto const& descriptor : items) {
                                            auto item = (*database)->from_json(descriptor);
                                            if (!item)
                                                return std::unexpected(std::move(item.error()));
                                            auto added = bag->add_items(std::move(*item));
                                            if (!added)
                                                return std::unexpected(std::move(added.error()));
                                        }
                                        return widget->set_item_bag(std::move(bag));
                                    });
            });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("itemGridItems",
                                        [parentWidget](String const& widgetName)
                                            -> std::expected<Json, StarException> {
                                            return with_widget<
                                                ItemGridWidget>(parentWidget, widgetName,
                                                                [&](std::shared_ptr<ItemGridWidget>
                                                                        widget)
                                                                    -> std::expected<
                                                                        Json, StarException> {
                                                                    return widget->bag()->to_json();
                                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("itemSlotItem",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<Json>, StarException> {
                                       return with_widget<
                                           ItemSlotWidget>(parentWidget, widgetName,
                                                           [&](std::shared_ptr<ItemSlotWidget>
                                                                   widget)
                                                               -> std::expected<std::optional<Json>,
                                                                                StarException> {
                                                               if (auto item = widget->item())
                                                                   return item->descriptor()
                                                                       .to_json();
                                                               return {};
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setItemSlotHandle",
                                   [parentWidget](String const& name,
                                                  std::optional<LuaUserData> const& handle)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ItemSlotWidget>(parentWidget, name,
                                                           [&](std::shared_ptr<ItemSlotWidget> slot)
                                                               -> std::expected<void,
                                                                                StarException> {
                                                               std::shared_ptr<Item> item;
                                                               if (handle) {
                                                                   auto value = handle->get<
                                                                       std::shared_ptr<Item>>();
                                                                   if (!value)
                                                                       return std::unexpected(
                                                                           std::move(
                                                                               value.error()));
                                                                   item = value->get();
                                                               }
                                                               slot->set_item(item);
                                                               return {};
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback(
            "setItemSlotDisplay",
            [parentWidget](String const& name,
                           Json const& display) -> std::expected<void, StarException> {
                return with_widget<
                    ItemSlotWidget>(parentWidget, name,
                                    [&](std::shared_ptr<ItemSlotWidget> slot)
                                        -> std::expected<void, StarException> {
                                        static auto const fields = std::
                                            array{std::pair{String("durability"),
                                                            &ItemSlotWidget::show_durability},
                                                  std::pair{String("count"),
                                                            &ItemSlotWidget::show_count},
                                                  std::pair{String("secondaryIcon"),
                                                            &ItemSlotWidget::show_secondary_icon},
                                                  std::
                                                      pair{String("highlight"),
                                                           &ItemSlotWidget::set_highlight_enabled}};
                                        for (auto const& [field, setter] : fields) {
                                            auto found = display.contains(field);
                                            if (!found)
                                                return std::unexpected(std::move(found.error()));
                                            if (!*found)
                                                continue;
                                            auto enabled = display.get_bool(field);
                                            if (!enabled)
                                                return std::unexpected(std::move(enabled.error()));
                                            std::invoke(setter, *slot, *enabled);
                                        }
                                        auto hasCountPosition = display.contains("countPosition");
                                        if (!hasCountPosition)
                                            return std::unexpected(
                                                std::move(hasCountPosition.error()));
                                        if (*hasCountPosition) {
                                            auto config = display.get("countPosition");
                                            if (!config)
                                                return std::unexpected(std::move(config.error()));
                                            auto position = TextPositioning::create(*config);
                                            if (!position)
                                                return std::unexpected(std::move(position.error()));
                                            slot->set_count_position(*position);
                                        }
                                        return {};
                                    });
            });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setItemSlotItem",
                                   [parentWidget](String const& widgetName, Json const& config)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ItemSlotWidget>(parentWidget, widgetName,
                                                           [&](std::shared_ptr<ItemSlotWidget>
                                                                   widget)
                                                               -> std::expected<void,
                                                                                StarException> {
                                                               auto database = widget->context()
                                                                                   .root()
                                                                                   .item_database();
                                                               if (!database)
                                                                   return std::unexpected(
                                                                       std::move(database.error()));
                                                               auto item =
                                                                   (*database)->from_json(config);
                                                               if (!item)
                                                                   return std::unexpected(
                                                                       std::move(item.error()));
                                                               widget->set_item(*item);
                                                               return {};
                                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setItemSlotProgress",
                                        [parentWidget](String const& widgetName, float progress)
                                            -> std::expected<void, StarException> {
                                            return with_widget<
                                                ItemSlotWidget>(parentWidget, widgetName,
                                                                [&](std::shared_ptr<ItemSlotWidget>
                                                                        widget)
                                                                    -> std::expected<
                                                                        void, StarException> {
                                                                    widget->set_progress(progress);
                                                                    return {};
                                                                });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("addFlowImage",
                                   [parentWidget](String const& widgetName, String const& name,
                                                  String const& image)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           FlowLayout>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<FlowLayout> widget)
                                                           -> std::expected<void, StarException> {
                                                           auto child =
                                                               ImageWidget::create(widget
                                                                                       ->context(),
                                                                                   image);
                                                           if (!child)
                                                               return std::unexpected(
                                                                   std::move(child.error()));
                                                           return widget->add_child(name,
                                                                                    std::move(
                                                                                        *child));
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setImageStretchSet",
                                   [parentWidget](String const& widgetName, Json const& images)
                                       -> std::expected<void, StarException> {
                                       return with_widget<ImageStretchWidget>(
                                           parentWidget, widgetName,
                                           [&](std::shared_ptr<ImageStretchWidget> widget)
                                               -> std::expected<void, StarException> {
                                               auto begin = images.get_string("begin", "");
                                               if (!begin)
                                                   return std::unexpected(std::move(begin.error()));
                                               auto inner = images.get_string("inner", "");
                                               if (!inner)
                                                   return std::unexpected(std::move(inner.error()));
                                               auto end = images.get_string("end", "");
                                               if (!end)
                                                   return std::unexpected(std::move(end.error()));
                                               widget->set_image_stretch_set(*begin, *inner, *end);
                                               return {};
                                           });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getScrollOffset",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<Vec2I>, StarException> {
                                       return with_widget<
                                           ScrollArea>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ScrollArea> widget)
                                                           -> std::expected<std::optional<Vec2I>,
                                                                            StarException> {
                                                           return widget->scroll_offset();
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setScrollOffset",
                                   [parentWidget](String const& widgetName, Vec2I const& offset)
                                       -> std::expected<void, StarException> {
                                       return with_widget<
                                           ScrollArea>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ScrollArea> widget)
                                                           -> std::expected<void, StarException> {
                                                           widget->scroll_area_by(
                                                               offset - widget->scroll_offset());
                                                           return {};
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("getMaxScrollPosition",
                                   [parentWidget](String const& widgetName)
                                       -> std::expected<std::optional<Vec2I>, StarException> {
                                       return with_widget<
                                           ScrollArea>(parentWidget, widgetName,
                                                       [&](std::shared_ptr<ScrollArea> widget)
                                                           -> std::expected<std::optional<Vec2I>,
                                                                            StarException> {
                                                           return widget->max_scroll_position();
                                                       });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}

}  // namespace lua_bindings

}  // namespace Star
