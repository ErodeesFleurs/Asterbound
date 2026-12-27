import std;
import star.algorithm;
import star.format;
import star.json;
import star.json_extra;
import star.random;
import star.casting;
import star.vector;
import star.rect;
import star.lua;
import star.lua_converters;
import star.color;
import star.list;
import star.string_view;
import star.string;
import star.text;
import star.poly;
import star.map;
import star.lua_components;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.content_runtime;
import star.image_metadata_database;
import star.root;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.drawable;
import star.mixer;
import star.gui_types;
import star.text_painter;
import star.widget_lua_bindings;
import star.lua_game_converters;
import star.canvas_widget;
import star.math_common;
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

constexpr std::size_t MAX_GRID_CAPACITY = 65536;
// Only used as an argument of synchronous Lua callbacks. Numeric names need owned formatting.
struct WidgetPath {
    std::variant<std::string_view, String> value;
    std::string_view view() const {
        if (auto text = std::get_if<String>(&value))
            return text->utf8();
        return std::get<std::string_view>(value);
    }
};
struct CanvasTriangles {
    CanvasWidget::TriangleList values;
};
}  // namespace
template <>
struct LuaConverter<WidgetPath> {
    static std::expected<std::optional<WidgetPath>, StarException> to(LuaStackValue v) {
        if (v.is<LuaString>())
            return WidgetPath{v.string_view().utf8()};
        auto name = v.maybe_to<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (!*name)
            return std::nullopt;
        return WidgetPath{std::move(**name)};
    }
};
template <>
struct LuaConverter<CanvasTriangles> {
    static std::expected<std::optional<CanvasTriangles>, StarException> to(LuaStackValue v) {
        if (!v.is<LuaTable>())
            return std::nullopt;
        CanvasTriangles result;
        if (auto read =
                v.iterate([&](LuaStackValue key,
                              LuaStackValue triangle) -> std::expected<bool, StarException> {
                    if (!key.is<LuaInt>() || !triangle.is<LuaTable>())
                        return std::unexpected(GuiException("Expected triangle array"));
                    std::array<Vec2F, 3> points;
                    std::size_t count{};
                    if (auto vertices = triangle.iterate(
                            [&](LuaStackValue index,
                                LuaStackValue point) -> std::expected<bool, StarException> {
                                if (!index.is<LuaInt>() || count == points.size())
                                    return std::unexpected(
                                        GuiException("Triangle must have exactly 3 sides"));
                                auto vertex = point.maybe_to<Vec2F>();
                                if (!vertex)
                                    return std::unexpected(std::move(vertex.error()));
                                if (!*vertex)
                                    return std::unexpected(GuiException("Invalid triangle vertex"));
                                points[count++] = **vertex;
                                return true;
                            });
                        !vertices)
                        return std::unexpected(std::move(vertices.error()));
                    if (count != points.size())
                        return std::unexpected(GuiException("Triangle must have exactly 3 sides"));
                    result.values.emplace_back(points[0], points[1], points[2]);
                    return true;
                });
            !read)
            return std::unexpected(std::move(read.error()));
        return std::optional<CanvasTriangles>(std::move(result));
    }
};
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

std::expected<void, StarException> apply_button_images(ButtonWidget& button, Json const& images,
                                                       bool checked) {
    auto object = images.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    constexpr std::array<std::string_view, 4> KEYS{"base", "hover", "pressed", "disabled"};
    String empty;
    std::array fields{std::cref(empty), std::cref(empty), std::cref(empty), std::cref(empty)};
    for (std::size_t i = 0; i < KEYS.size(); ++i) {
        auto field = object->get().find_ref(KEYS[i]);
        if (!field) {
            if (!i)
                return std::unexpected(GuiException("Missing base button image"));
            continue;
        }
        if (i && field->get().is_type(Json::Type::Null))
            continue;
        auto text = field->get().string_ref();
        if (!text)
            return std::unexpected(std::move(text.error()));
        fields[i] = *text;
    }
    auto const& [base, hover, pressed, disabled] = fields;
    return checked ? button.set_checked_images(base, hover, pressed, disabled)
                   : button.set_images(base, hover, pressed, disabled);
}

Vec4B canvas_color(std::optional<Color> const& color) {
    return color ? color->to_rgba() : Vec4B::filled(255);
}

std::expected<TextStyle, StarException> canvas_text_style(Json const& sizeOrStyle,
                                                          std::optional<Color> const& color,
                                                          std::optional<float> spacing,
                                                          std::optional<String>&& font,
                                                          std::optional<String>&& directives) {
    if (sizeOrStyle.is_type(Json::Type::Object))
        return TextStyle::create(sizeOrStyle);
    auto size = sizeOrStyle.as<std::uint64_t>();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (!std::in_range<unsigned>(*size))
        return std::unexpected(StarException("fontSize out of range"));
    TextStyle style;
    style.fontSize = *size;
    style.color = canvas_color(color);
    style.lineSpacing = spacing.value_or(DEFAULT_LINE_SPACING);
    if (font)
        style.font = std::move(*font);
    if (directives)
        style.directives = std::move(*directives);
    return style;
}

std::expected<void, StarException> draw_json(CanvasWidget& canvas, std::span<Json const> configs,
                                             Vec2F position) {
    auto metadata = canvas.context().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    // Keep the successfully parsed prefix queued on error.
    if (configs.size() > 1)
        canvas.reserve_drawables(configs.size());
    for (auto const& config : configs) {
        auto drawable = Drawable::create(**metadata, config);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        canvas.draw_drawable(std::move(*drawable), position);
    }
    return {};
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
        auto guarded = [function = std::move(function)]<typename... Args>(
                           std::type_identity<std::tuple<CanvasWidget&, Args...>>) mutable {
            return [function = std::move(function)](LuaCanvas const& handle, Args... args) mutable
                       -> std::expected<Return, StarException> {
                if (handle.lifetime.stop_requested() || handle.hostLifetime.stop_requested())
                    return std::unexpected(GuiException("Canvas callback scope is retired"));
                auto owner = handle.owner ? handle.owner->lock() : std::shared_ptr<Widget>{};
                if (handle.owner && !owner)
                    return std::unexpected(GuiException("Canvas callback target no longer exists"));
                if constexpr (std::is_void_v<typename FunctionTraits<Function>::result_type>) {
                    std::invoke(function, *handle.canvas, std::forward<Args>(args)...);
                    return {};
                } else {
                    return std::invoke(function, *handle.canvas, std::forward<Args>(args)...);
                }
            };
        }(std::type_identity<typename FunctionTraits<Function>::ArgumentTypes>{});
        return methods.register_method(std::move(name), std::move(guarded));
    };
    auto registerImageCommand = [&](String const& name, auto function) {
        if (auto registered = registerCanvasMethod(name, std::move(function)); !registered)
            return registered;
        return methods.track_image_call(name);
    };
    if (auto registered =
            registerCanvasMethod("size", [](CanvasWidget& canvas) { return canvas.size(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("mousePosition",
                                 [](CanvasWidget& canvas) { return canvas.mouse_position(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("clear", [](CanvasWidget& canvas) { canvas.clear(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = registerCanvasMethod("pushClipRect",
                                               [](CanvasWidget& canvas, RectF const& rect) {
                                                   canvas.push_clip_rect(rect);
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("popClipRect",
                                 [](CanvasWidget& canvas) { return canvas.pop_clip_rect(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawDrawable",
                                 [](CanvasWidget& canvas, Drawable drawable,
                                    std::optional<Vec2F> position, std::optional<float> scale,
                                    std::optional<Vec2F> translation,
                                    std::optional<float> finalScale) {
                                     canvas.draw_drawable(std::move(drawable),
                                                          position.value_or(Vec2F()),
                                                          scale.value_or(1),
                                                          translation.value_or(Vec2F()),
                                                          finalScale.value_or(1));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawDrawables",
                                 [](CanvasWidget& canvas, List<Drawable> drawables,
                                    std::optional<Vec2F> position, std::optional<float> scale,
                                    std::optional<Vec2F> translation,
                                    std::optional<float> finalScale) {
                                     canvas.draw_drawables(std::move(drawables),
                                                           position.value_or(Vec2F()),
                                                           scale.value_or(1),
                                                           translation.value_or(Vec2F()),
                                                           finalScale.value_or(1));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawJsonDrawable",
                                 [](CanvasWidget& canvas, Json config,
                                    std::optional<Vec2F> position)
                                     -> std::expected<void, StarException> {
                                     return draw_json(canvas, std::span<Json const>(&config, 1),
                                                      position.value_or(Vec2F()));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = registerImageCommand("drawJsonDrawables",
                                               [](CanvasWidget& canvas, JsonArray configs,
                                                  std::optional<Vec2F> position)
                                                   -> std::expected<void, StarException> {
                                                   return draw_json(canvas, configs,
                                                                    position.value_or(Vec2F()));
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawImage",
                                 [](CanvasWidget& canvas, String image, Vec2F position,
                                    std::optional<float> scale, std::optional<Color> color,
                                    std::optional<bool> centered) {
                                     if (centered.value_or(false))
                                         canvas.draw_image_centered(std::move(image), position,
                                                                    scale.value_or(1.0f),
                                                                    canvas_color(color));
                                     else
                                         canvas.draw_image(std::move(image), position,
                                                           scale.value_or(1.0f),
                                                           canvas_color(color));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawImageDrawable",
                                 [](CanvasWidget& canvas, String image, Vec2F position,
                                    std::variant<std::monostate, Vec2F, float> scale,
                                    std::optional<Color> color, std::optional<float> rotation)
                                     -> std::expected<void, StarException> {
                                     auto metadata =
                                         canvas.context().content().get<ImageMetadataDatabase>();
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
                                     canvas.draw_drawable(std::move(*drawable), position);
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = registerImageCommand("drawImageRect",
                                               [](CanvasWidget& canvas, String image, RectF texture,
                                                  RectF screen, std::optional<Color> color) {
                                                   canvas.draw_image_rect(std::move(image), texture,
                                                                          screen,
                                                                          canvas_color(color));
                                               });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerImageCommand("drawTiledImage",
                                 [](CanvasWidget& canvas, String image, Vec2D offset, RectF screen,
                                    std::optional<float> scale, std::optional<Color> color)
                                     -> std::expected<void, StarException> {
                                     auto textureScale = scale.value_or(1.0f);
                                     if (!is_finite(textureScale) || textureScale <= 0)
                                         return std::unexpected(GuiException(
                                             "drawTiledImage scale must be finite and positive"));
                                     canvas.draw_tiled_image(std::move(image), textureScale, offset,
                                                             screen, canvas_color(color));
                                     return {};
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawLine",
                                 [](CanvasWidget& canvas, Vec2F begin, Vec2F end,
                                    std::optional<Color> color, std::optional<float> width) {
                                     canvas.draw_line(begin, end, canvas_color(color),
                                                      width.value_or(1.0f));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawRect",
                                 [](CanvasWidget& canvas, RectF rect, std::optional<Color> color) {
                                     canvas.draw_rect(rect, canvas_color(color));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawPoly",
                                 [](CanvasWidget& canvas, PolyF poly, std::optional<Color> color,
                                    std::optional<float> width) {
                                     canvas.draw_poly(std::move(poly), canvas_color(color),
                                                      width.value_or(1.0f));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerCanvasMethod("drawTriangles",
                                 [](CanvasWidget& canvas, CanvasTriangles triangles,
                                    std::optional<Color> color) {
                                     canvas.draw_triangles(std::move(triangles.values),
                                                           canvas_color(color));
                                 });
        !registered)
        return std::unexpected(std::move(registered.error()));
    auto textMethod = [](auto action) {
        return
            [action](CanvasWidget& canvas, String text, Json const& config, Json const& sizeOrStyle,
                     std::optional<Color> color, std::optional<float> spacing,
                     std::optional<String> font, std::optional<String> directives)
                -> std::invoke_result_t<decltype(action), CanvasWidget&, String&&,
                                        TextPositioning&&, TextStyle&&> {
                auto positioning = TextPositioning::create(config);
                if (!positioning)
                    return std::unexpected(std::move(positioning.error()));
                auto style = canvas_text_style(sizeOrStyle, color, spacing, std::move(font),
                                               std::move(directives));
                if (!style)
                    return std::unexpected(std::move(style.error()));
                return action(canvas, std::move(text), std::move(*positioning), std::move(*style));
            };
    };
    auto drawText = textMethod([](CanvasWidget& canvas, String&& text, TextPositioning&& position,
                                  TextStyle&& style) -> std::expected<void, StarException> {
        canvas.draw_text(std::move(text), std::move(position), std::move(style));
        return {};
    });
    if (auto registered = registerCanvasMethod("drawText", drawText); !registered)
        return std::unexpected(std::move(registered.error()));
    auto measureText = textMethod(
        [](CanvasWidget& canvas, String const& text, TextPositioning const& position,
           TextStyle const& style) { return canvas.measure_text(text, position, style); });
    if (auto registered = registerCanvasMethod("measureText", measureText); !registered)
        return std::unexpected(std::move(registered.error()));
    return methods;
}

namespace lua_bindings {
std::expected<std::shared_ptr<Widget>, StarException>
add_widget(Widget& parent, GuiReader& reader, Json const& config,
           std::optional<String> const& name) {
    // Explicit names consume the same random draw as generated names.
    auto id = parent.context().root().random().next_u64();
    String generated;
    if (!name)
        generated = Star::to_string(id);
    auto const& key = name ? *name : generated;
    auto child = reader.make_single(key, config);
    if (!child || !*child)
        return child;
    if (auto added = parent.add_child(key, *child); !added)
        return std::unexpected(std::move(added.error()));
    return child;
}

std::expected<LuaCallbacks, StarException>
make_widget_callbacks(GuiContext& context, Widget& widget, std::shared_ptr<GuiReader> reader) {
    auto parentWidget = widget.weak_from_this();
    LuaCallbacks callbacks;
    callbacks.reserve(76);
    auto bindChild = [&]<typename Function>(String name, Function action) {
        auto guarded = [parentWidget, action = std::move(action)]<typename T, typename... Args>(
                           std::type_identity<std::tuple<T&, Args...>>) mutable {
            return [parentWidget, action = std::move(action)](WidgetPath const& path,
                                                              Args... args) mutable
                       -> std::invoke_result_t<Function&, T&, Args...> {
                auto owner = parentWidget.lock();
                if (!owner)
                    return std::unexpected(GuiException("Widget callback target no longer exists"));
                auto child = owner->fetch_child_view(path.view());
                if (!child)
                    return std::unexpected(std::move(child.error()));
                if (!*child)
                    return {};
                auto target = as_ref<T>(**child);
                if (!target)
                    return {};
                return std::invoke(action, target->get(), std::forward<Args>(args)...);
            };
        }(std::type_identity<typename FunctionTraits<Function>::ArgumentTypes>{});
        return callbacks.register_callback(std::move(name), std::move(guarded));
    };
    auto bindImage = [&](String const& name, auto action) {
        if (auto registered = bindChild(name, std::move(action)); !registered)
            return registered;
        return callbacks.track_image_call(name);
    };
    if (auto registered =
            callbacks
                .register_callback("playSound",
                                   [parentWidget](String const& audio, std::optional<int> loops,
                                                  std::optional<float> volume)
                                       -> std::expected<std::shared_ptr<AudioInstance>,
                                                        StarException> {
                                       auto owner = parentWidget.lock();
                                       if (!owner)
                                           return std::unexpected(GuiException(
                                               "Widget callback target no longer exists"));
                                       return owner->context().play_audio(audio, loops.value_or(0),
                                                                          volume.value_or(1.0f));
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
            bindChild("getPosition",
                      [](Widget& widget) -> std::expected<std::optional<Vec2I>, StarException> {
                          return widget.relative_position();
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setPosition",
                      [](Widget& widget,
                         Vec2I const& position) -> std::expected<void, StarException> {
                          widget.set_position(position);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("getSize",
                      [](Widget& widget) -> std::expected<std::optional<Vec2I>, StarException> {
                          return widget.size();
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setSize",
                      [](Widget& widget, Vec2I const& size) -> std::expected<void, StarException> {
                          widget.set_size(size);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setDrawingOffset",
                                    [](Widget& widget,
                                       Vec2I const& offset) -> std::expected<void, StarException> {
                                        widget.set_drawing_offset(offset);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setScissoringEnabled",
                      [](Widget& widget, bool enabled) -> std::expected<void, StarException> {
                          if (enabled)
                              widget.enable_scissoring();
                          else
                              widget.disable_scissoring();
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setVisible",
                      [](Widget& widget, bool visible) -> std::expected<void, StarException> {
                          return widget.set_visibility(visible);
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("active",
                      [](Widget& widget) -> std::expected<std::optional<bool>, StarException> {
                          return widget.active();
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("focus",
                                    [](Widget& widget) -> std::expected<void, StarException> {
                                        return widget.focus();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("hasFocus",
                      [](Widget& widget) -> std::expected<std::optional<bool>, StarException> {
                          auto focused = widget.has_focus();
                          if (!focused)
                              return std::unexpected(std::move(focused.error()));
                          return *focused;
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("blur",
                                    [](Widget& widget) -> std::expected<void, StarException> {
                                        return widget.blur();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getData",
                                    [](Widget& widget) -> std::expected<Json, StarException> {
                                        return widget.data();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setData",
                      [](Widget& widget, Json const& data) -> std::expected<void, StarException> {
                          widget.set_data(data);
                          return {};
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
    if (auto registered = bindChild("inMember",
                                    [](Widget& widget, Vec2I const& position)
                                        -> std::expected<std::optional<bool>, StarException> {
                                        return widget.in_member(position);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("addChild",
                                    [reader = std::move(reader),
                                     &context](Widget& parent, Json const& config,
                                               std::optional<String> const& name) mutable
                                        -> std::expected<void, StarException> {
                                        if (!reader)
                                            reader = std::make_shared<GuiReader>(context);
                                        auto added = add_widget(parent, *reader, config, name);
                                        if (!added)
                                            return std::unexpected(std::move(added.error()));
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("removeAllChildren",
                                    [](Widget& widget) -> std::expected<void, StarException> {
                                        widget.remove_all_children();
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("removeChild",
                      [](Widget& widget,
                         String const& childName) -> std::expected<void, StarException> {
                          widget.remove_child(childName);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setHint",
                                    [](TextBoxWidget& widget,
                                       String const& hint) -> std::expected<void, StarException> {
                                        widget.set_hint(hint);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getHint",
                                    [](TextBoxWidget& widget)
                                        -> std::expected<std::optional<String>, StarException> {
                                        return widget.get_hint();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setCursorPosition",
                                    [](TextBoxWidget& widget,
                                       int position) -> std::expected<void, StarException> {
                                        return widget.set_cursor_position(position);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getCursorPosition",
                                    [](TextBoxWidget& widget)
                                        -> std::expected<std::optional<int>, StarException> {
                                        return widget.get_cursor_position();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setTextEditorRendering",
                                    [](TextBoxWidget& editor,
                                       bool enabled) -> std::expected<void, StarException> {
                                        editor.set_editor_rendering(enabled);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getTextEditorState",
                                    [](TextBoxWidget& editor) { return editor.editor_state(); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setTextSelection",
                                    [](TextBoxWidget& editor, int anchor, int cursor) {
                                        return editor.set_selection(anchor, cursor);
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
                                                                    as_ref<LabelWidget>(*widget))
                                                                return label->get().set_text_style(
                                                                    *style);
                                                            if (auto editor =
                                                                    as_ref<TextBoxWidget>(*widget))
                                                                return editor->get().set_text_style(
                                                                    *style);
                                                            return {};
                                                        });
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("getText",
                      [](Widget& widget) -> std::expected<std::optional<String>, StarException> {
                          if (auto label = as_ref<LabelWidget>(widget))
                              return label->get().text();
                          if (auto button = as_ref<ButtonWidget>(widget))
                              return button->get().get_text();
                          if (auto textBox = as_ref<TextBoxWidget>(widget))
                              return textBox->get().get_text();
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setText",
                      [](Widget& widget, String text) -> std::expected<void, StarException> {
                          if (auto label = as_ref<LabelWidget>(widget))
                              return label->get().set_text(std::move(text));
                          if (auto button = as_ref<ButtonWidget>(widget))
                              button->get().set_text(text);
                          else if (auto textBox = as_ref<TextBoxWidget>(widget)) {
                              if (auto changed = textBox->get().set_text(text); !changed)
                                  return std::unexpected(std::move(changed.error()));
                          }
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setTextCharLimit",
                      [](LabelWidget& label,
                         std::optional<LuaInt> limit) -> std::expected<void, StarException> {
                          if (limit && !std::in_range<unsigned>(*limit))
                              return std::unexpected(GuiException("Invalid text character limit"));
                          return label.set_text_char_limit(std::optional<unsigned>(limit));
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setProgressColor",
                      [](ProgressWidget& progress, Color color, std::optional<Color> mix,
                         std::optional<float> amount) -> std::expected<void, StarException> {
                          progress.set_color(mix ? color.mix(*mix, amount.value_or(0)) : color);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setProgressOverlay",
                                    [](ProgressWidget& progress,
                                       String const& image) -> std::expected<void, StarException> {
                                        progress.set_overlay(image);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setPortraitEntity",
                      [](PortraitWidget& portrait, std::optional<LuaUserData> const& handle)
                          -> std::expected<void, StarException> {
                          if (!handle)
                              return portrait.set_entity({});
                          auto entity = handle->get<std::shared_ptr<PortraitEntity>>();
                          if (!entity)
                              return std::unexpected(std::move(entity.error()));
                          return portrait.set_entity(entity->get());
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks
                .register_callback("setFontColor",
                                   [parentWidget](String const& widgetName, Color color,
                                                  std::optional<float> alpha)
                                       -> std::expected<void, StarException> {
                                       if (alpha && !is_finite(*alpha))
                                           return std::unexpected(GuiException("Non-finite alpha"));
                                       if (alpha)
                                           color.set_alpha_f(*alpha);
                                       return with_widget<
                                           Widget>(parentWidget, widgetName,
                                                   [&](std::shared_ptr<Widget> widget)
                                                       -> std::expected<void, StarException> {
                                                       if (auto label =
                                                               as_ref<LabelWidget>(*widget))
                                                           label->get().set_color(color);
                                                       else if (auto button =
                                                                    as_ref<ButtonWidget>(*widget))
                                                           button->get().set_font_color(color);
                                                       else if (auto textBox =
                                                                    as_ref<TextBoxWidget>(*widget))
                                                           textBox->get().set_color(color);
                                                       return {};
                                                   });
                                   });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setImage",
                                    [](ImageWidget& widget,
                                       String const& image) -> std::expected<void, StarException> {
                                        return widget.set_image(image);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setImageScale",
                      [](ImageWidget& widget, float scale) -> std::expected<void, StarException> {
                          return widget.set_scale(scale);
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setImageRotation",
                                    [](ImageWidget& widget,
                                       float rotation) -> std::expected<void, StarException> {
                                        return widget.set_rotation(rotation);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setButtonEnabled",
                      [](ButtonWidget& widget, bool enabled) -> std::expected<void, StarException> {
                          widget.set_enabled(enabled);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setButtonImage",
                                    [](ButtonWidget& widget,
                                       String const& image) -> std::expected<void, StarException> {
                                        return widget.set_images(image);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setButtonImages",
                                    [](ButtonWidget& button, Json const& images) {
                                        return apply_button_images(button, images, false);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setButtonCheckedImages",
                                    [](ButtonWidget& button, Json const& images) {
                                        return apply_button_images(button, images, true);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setButtonOverlayImage",
                                    [](ButtonWidget& widget,
                                       String const& image) -> std::expected<void, StarException> {
                                        widget.set_overlay_image(image);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getChecked",
                                    [](ButtonWidget& widget)
                                        -> std::expected<std::optional<bool>, StarException> {
                                        return widget.is_checked();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setChecked",
                      [](ButtonWidget& widget, bool checked) -> std::expected<void, StarException> {
                          widget.set_checked(checked);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getSelectedOption",
                                    [](ButtonGroupWidget& group)
                                        -> std::expected<std::optional<int>, StarException> {
                                        return group.checked_id();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("getSelectedData",
                      [](ButtonGroupWidget& group) -> std::expected<Json, StarException> {
                          if (auto button = group.checked_button())
                              return button->get().data();
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setSelectedOption",
                                    [](ButtonGroupWidget& group, std::optional<int> index) {
                                        return group.select(index.value_or(ButtonGroup::NO_BUTTON));
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setOptionEnabled",
                                    [](ButtonGroupWidget& group, int index,
                                       bool enabled) -> std::expected<void, StarException> {
                                        if (auto button = group.button(index))
                                            button->get().set_enabled(enabled);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setOptionVisible",
                                    [](ButtonGroupWidget& group, int index,
                                       bool visible) -> std::expected<void, StarException> {
                                        if (auto button = group.button(index))
                                            return button->get().set_visibility(visible);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setProgress",
                      [](ProgressWidget& widget,
                         float const& value) -> std::expected<void, StarException> {
                          if (!is_finite(value))
                              return std::unexpected(GuiException("Non-finite progress"));
                          widget.set_current_progress_level(value);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setSliderEnabled",
                                    [](SliderBarWidget& widget,
                                       bool enabled) -> std::expected<void, StarException> {
                                        widget.set_enabled(enabled);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getSliderValue",
                                    [](SliderBarWidget& widget)
                                        -> std::expected<std::optional<int>, StarException> {
                                        return widget.val();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setSliderValue",
                      [](SliderBarWidget& widget, int value) -> std::expected<void, StarException> {
                          return widget.set_val(value);
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setSliderRange",
                      [](SliderBarWidget& widget, LuaInt min, LuaInt max,
                         std::optional<LuaInt> delta) -> std::expected<void, StarException> {
                          if (!std::in_range<int>(min) || !std::in_range<int>(max) ||
                              !std::in_range<int>(delta.value_or(1)))
                              return std::unexpected(GuiException("Slider range out of bounds"));
                          return widget.set_range(static_cast<int>(min), static_cast<int>(max),
                                                  static_cast<int>(delta.value_or(1)));
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("clearListItems",
                                    [](ListWidget& widget) -> std::expected<void, StarException> {
                                        return widget.clear();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("addListItem",
                                    [](ListWidget& widget)
                                        -> std::expected<std::optional<String>, StarException> {
                                        auto item = widget.add_item();
                                        if (!item)
                                            return std::unexpected(std::move(item.error()));
                                        return (*item)->name();
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("removeListItem",
                                    [](ListWidget& widget,
                                       std::size_t index) -> std::expected<void, StarException> {
                                        return widget.remove_item(index);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("getListSelected",
                                    [](ListWidget& widget)
                                        -> std::expected<std::optional<String>, StarException> {
                                        if (auto selected = widget.selected_widget())
                                            return selected->name();
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setListSelected",
                                    [](ListWidget& widget,
                                       String const& name) -> std::expected<void, StarException> {
                                        auto selected = widget.fetch_child(name);
                                        if (!selected)
                                            return std::unexpected(std::move(selected.error()));
                                        if (*selected)
                                            return widget.set_selected_widget(*selected);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("clearListSelected",
                                    [](ListWidget& widget) -> std::expected<void, StarException> {
                                        return widget.clear_selected();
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
            bindChild("refreshLayout", [](Layout& widget) { return widget.update(0); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindImage("setImageDrawables",
                      [](ImageWidget& widget, List<Drawable> drawables,
                         std::optional<Vec2F> scale) -> std::expected<void, StarException> {
                          if (scale)
                              Drawable::scale_all(drawables, *scale);
                          return widget.set_drawables(std::move(drawables));
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setItemGridItems",
                      [](ItemGridWidget& widget, JsonArray const& items,
                         std::optional<LuaInt> size) -> std::expected<void, StarException> {
                          auto capacity = widget.item_slots();
                          if (size) {
                              if (!std::in_range<std::size_t>(*size))
                                  return std::unexpected(GuiException("Invalid grid capacity"));
                              capacity = static_cast<std::size_t>(*size);
                          }
                          if (capacity > MAX_GRID_CAPACITY)
                              return std::unexpected(GuiException("Grid capacity exceeds limit"));
                          auto binding = widget.context().content().pin();
                          auto database = binding.snapshot().get<ItemDatabase>();
                          if (!database)
                              return std::unexpected(std::move(database.error()));
                          auto bag = std::make_shared<ItemBag>(widget.context().root(), capacity);
                          for (auto const& descriptor : items) {
                              auto item = (*database)->from_json(descriptor);
                              if (!item)
                                  return std::unexpected(std::move(item.error()));
                              auto added = bag->add_items(std::move(*item));
                              if (!added)
                                  return std::unexpected(std::move(added.error()));
                          }
                          return widget.set_item_bag(std::move(bag));
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("itemGridItems",
                      [](ItemGridWidget& widget) -> std::expected<Json, StarException> {
                          if (auto bag = widget.bag())
                              return bag->to_json();
                          return Json(JsonArray{});
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("itemSlotItem",
                                    [](ItemSlotWidget& widget)
                                        -> std::expected<std::optional<Json>, StarException> {
                                        if (auto const& item = widget.item_ref())
                                            return item->descriptor().to_json();
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setItemSlotHandle",
                      [](ItemSlotWidget& slot, std::optional<LuaUserData> const& handle)
                          -> std::expected<void, StarException> {
                          if (!handle) {
                              slot.set_item({});
                              return {};
                          }
                          auto item = handle->get<std::shared_ptr<Item>>();
                          if (!item)
                              return std::unexpected(std::move(item.error()));
                          slot.set_item(item->get());
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setItemSlotDisplay",
                      [](ItemSlotWidget& slot,
                         Json const& display) -> std::expected<void, StarException> {
                          auto object = display.object_ref();
                          if (!object)
                              return std::unexpected(std::move(object.error()));
                          static constexpr std::array
                              FIELDS{std::pair{"durability", &ItemSlotWidget::show_durability},
                                     std::pair{"count", &ItemSlotWidget::show_count},
                                     std::pair{"secondaryIcon",
                                               &ItemSlotWidget::show_secondary_icon},
                                     std::pair{"highlight",
                                               &ItemSlotWidget::set_highlight_enabled}};
                          std::array<std::optional<bool>, FIELDS.size()> flags{};
                          for (std::size_t i = 0; i < FIELDS.size(); ++i) {
                              auto field =
                                  object->get().find_ref(std::string_view(FIELDS[i].first));
                              if (!field)
                                  continue;
                              auto value = field->get().as<bool>();
                              if (!value)
                                  return std::unexpected(std::move(value.error()));
                              flags[i] = *value;
                          }
                          if (auto field =
                                  object->get().find_ref(std::string_view("countPosition"))) {
                              auto position = TextPositioning::create(field->get());
                              if (!position)
                                  return std::unexpected(std::move(position.error()));
                              slot.set_count_position(std::move(*position));
                          }
                          for (std::size_t i = 0; i < FIELDS.size(); ++i)
                              if (flags[i])
                                  std::invoke(FIELDS[i].second, slot, *flags[i]);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setItemSlotItem",
                                    [](ItemSlotWidget& widget,
                                       Json const& config) -> std::expected<void, StarException> {
                                        auto binding = widget.context().content().pin();
                                        auto database = binding.snapshot().get<ItemDatabase>();
                                        if (!database)
                                            return std::unexpected(std::move(database.error()));
                                        auto item = (*database)->from_json(config);
                                        if (!item)
                                            return std::unexpected(std::move(item.error()));
                                        widget.set_item(*item);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("setItemSlotProgress",
                      [](ItemSlotWidget& widget,
                         float progress) -> std::expected<void, StarException> {
                          if (!is_finite(progress))
                              return std::unexpected(GuiException("Non-finite slot progress"));
                          widget.set_progress(progress);
                          return {};
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("addFlowImage",
                                    [](FlowLayout& widget, String const& name,
                                       String const& image) -> std::expected<void, StarException> {
                                        auto child = ImageWidget::create(widget.context(), image);
                                        if (!child)
                                            return std::unexpected(std::move(child.error()));
                                        return widget.add_child(name, std::move(*child));
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindImage("setImageStretchSet",
                                    [](ImageStretchWidget& widget,
                                       Json const& images) -> std::expected<void, StarException> {
                                        return widget.set_image_stretch_set(images);
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("getScrollOffset",
                      [](ScrollArea& widget) -> std::expected<std::optional<Vec2I>, StarException> {
                          return widget.scroll_offset();
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = bindChild("setScrollOffset",
                                    [](ScrollArea& widget,
                                       Vec2I const& offset) -> std::expected<void, StarException> {
                                        widget.set_scroll_offset(offset);
                                        return {};
                                    });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            bindChild("getMaxScrollPosition",
                      [](ScrollArea& widget) -> std::expected<std::optional<Vec2I>, StarException> {
                          return widget.max_scroll_position();
                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}
}  // namespace lua_bindings
}  // namespace Star
