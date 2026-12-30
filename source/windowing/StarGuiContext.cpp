import std;
import star.json;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.color;
import star.font;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.vector;
import star.text;
import star.poly;
import star.content_runtime;
import star.input_event;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.format;

import star.application;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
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
import star.configuration;

import star.byte_array;
import star.math_common;
namespace Star {

class Input;
class Voice;
class TileDrawer;

GuiContext::GuiContext(Root& root, std::shared_ptr<Mixer> mixer,
                       std::shared_ptr<ApplicationController> appController)
    : root_(root),
      mixer_(std::move(mixer)),
      applicationController_(std::move(appController)) {}

std::expected<std::shared_ptr<GuiContext>, StarException>
GuiContext::create(Root& root, std::shared_ptr<Mixer> mixer,
                   std::shared_ptr<ApplicationController> appController) {
    auto context = std::shared_ptr<GuiContext>(
        new GuiContext(root, std::move(mixer), std::move(appController)));
    if (auto loaded = context->refresh_keybindings(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return context;
}

GuiContext::~GuiContext() = default;

Root& GuiContext::root() const {
    return root_;
}

ContentRuntime& GuiContext::content() const {
    return root_.content();
}

void GuiContext::bind_input(Input& input) {
    input_ = std::ref(input);
}

std::expected<std::reference_wrapper<Input>, StarException> GuiContext::input() const {
    if (!input_)
        return std::unexpected(GuiContextException("GuiContext::input() called before bindInput"));
    return *input_;
}

void GuiContext::bind_voice(Voice& voice) {
    voice_ = std::ref(voice);
}

std::expected<std::reference_wrapper<Voice>, StarException> GuiContext::voice() const {
    if (!voice_)
        return std::unexpected(GuiContextException("GuiContext::voice() called before bindVoice"));
    return *voice_;
}

void GuiContext::set_tile_drawer(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer) {
    tileDrawer_ = tileDrawer;
}

std::optional<std::reference_wrapper<TileDrawer>> GuiContext::tile_drawer() const {
    return tileDrawer_;
}

std::expected<void, StarException> GuiContext::render_init(std::shared_ptr<Renderer> renderer) {
    auto binding = root_.content().pin();
    auto textureGroup = renderer->create_texture_group();
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    auto textures = std::make_shared<AssetTextureGroup>(root_, *textureGroup);
    auto text = TextPainter::create(root_, renderer, *textureGroup);
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto drawables = std::make_unique<DrawablePainter>(renderer, textures);
    renderer_ = std::move(renderer);
    textureCollection_ = std::move(textures);
    drawablePainter_ = std::move(drawables);
    textPainter_ = std::move(*text);
    return {};
}

std::shared_ptr<Mixer> const& GuiContext::mixer() const {
    return mixer_;
}

std::shared_ptr<ApplicationController> const& GuiContext::application_controller() const {
    return applicationController_;
}

std::expected<std::reference_wrapper<Renderer>, StarException> GuiContext::renderer() const {
    if (!renderer_)
        return std::unexpected(
            GuiContextException("GuiContext::renderer() called before renderInit"));
    return std::ref(*renderer_);
}

std::expected<std::reference_wrapper<AssetTextureGroup>, StarException>
GuiContext::asset_texture_group() const {
    if (!textureCollection_)
        return std::unexpected(
            GuiContextException("GuiContext::assetTextureGroup() called before renderInit"));
    return std::ref(*textureCollection_);
}

std::expected<std::reference_wrapper<TextPainter>, StarException> GuiContext::text_painter() const {
    if (!textPainter_)
        return std::unexpected(
            GuiContextException("GuiContext::textPainter() called before renderInit"));
    return std::ref(*textPainter_);
}

std::expected<unsigned, StarException> GuiContext::window_width() const {
    auto size = window_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    return (*size)[0];
}

std::expected<unsigned, StarException> GuiContext::window_height() const {
    auto size = window_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    return (*size)[1];
}

std::expected<Vec2U, StarException> GuiContext::window_size() const {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    return target->get().screen_size();
}

std::expected<Vec2U, StarException> GuiContext::window_interface_size() const {
    auto size = window_size();
    if (!size)
        return size;
    return Vec2U::ceil(Vec2F(*size) / interface_scale());
}

float GuiContext::interface_scale() const {
    float displayScale{std::max(1.0f, std::round(get_display_scale()))};
    return interfaceScale_ * displayScale;
}

void GuiContext::set_interface_scale(float interfaceScale) {
    if (is_finite(interfaceScale) && interfaceScale > 0)
        interfaceScale_ = interfaceScale;
}

namespace {
std::optional<Vec2F> event_mouse_position(InputEvent const& event) {
    return std::visit(
        [](auto const& input) -> std::optional<Vec2F> {
            using Event = std::remove_cvref_t<decltype(input)>;
            if constexpr (std::same_as<Event, MouseMoveEvent> ||
                          std::same_as<Event, MouseButtonDownEvent> ||
                          std::same_as<Event, MouseButtonUpEvent> ||
                          std::same_as<Event, MouseWheelEvent>)
                return input.mousePosition;
            else
                return {};
        },
        event);
}

std::optional<Vec2I> logical_mouse_position(Vec2F position, float pixelRatio) {
    if (!is_finite(pixelRatio) || pixelRatio <= 0)
        return {};
    auto logical = position / pixelRatio;
    for (auto coordinate : logical)
        if (!is_finite(coordinate) || double(coordinate) < std::numeric_limits<int>::min() ||
            static_cast<double>(coordinate) > std::numeric_limits<int>::max())
            return {};
    return Vec2I(logical);
}
}  // namespace

std::optional<Vec2I> GuiContext::mouse_position(InputEvent const& event, float pixelRatio) const {
    return event_mouse_position(event).and_then(
        [pixelRatio](Vec2F position) { return logical_mouse_position(position, pixelRatio); });
}

std::optional<Vec2I> GuiContext::mouse_position(InputEvent const& event) const {
    return event_mouse_position(event).and_then(
        [this](Vec2F position) { return logical_mouse_position(position, interface_scale()); });
}

InterfaceActions GuiContext::actions(InputEvent const& event) const {
    return keyBindings_.actions(event);
}

InterfaceActions GuiContext::actions(std::span<KeyDownEvent const> events) const {
    InterfaceActions result;
    for (auto const& event : events)
        result |= keyBindings_.actions(KeyChord{event.key, event.mods});
    return result;
}

std::expected<void, StarException> GuiContext::set_game_bindings(Json const& json) {
    auto bindings = KeyBindings::create(root_, json, KeyBindings::Mode::Strict);
    if (!bindings)
        return std::unexpected(std::move(bindings.error()));
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto saved = (*configuration)->set("bindings", json); !saved)
        return saved;
    keyBindings_ = std::move(*bindings);
    return {};
}

bool GuiContext::has_action(InputEvent const& event, InterfaceAction action) const {
    return keyBindings_.has_action(event, action);
}

bool GuiContext::has_action_for_key(Key key, InterfaceAction action) const {
    return keyBindings_.has_action_for_key(key, action);
}

std::expected<void, StarException> GuiContext::refresh_keybindings() {
    auto configuration = root_.configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto json = (*configuration)->get("bindings");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto bindings = KeyBindings::create(root_, *json);
    if (!bindings)
        return std::unexpected(std::move(bindings.error()));
    keyBindings_ = std::move(*bindings);
    return {};
}

std::expected<void, StarException> GuiContext::set_interface_scissor_rect(RectI const& scissor) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    return target->get().set_scissor_rect(RectI(RectF(scissor).scaled(interface_scale())));
}

std::expected<void, StarException> GuiContext::reset_interface_scissor_rect() {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    return target->get().set_scissor_rect({});
}

static std::expected<TexturePtr, StarException> load_gui_texture(GuiContext const& gui,
                                                                 AssetPath const& path) {
    auto textures = gui.asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    return textures->get().load_texture(path);
}

static void append_quad_region(List<RenderPrimitive>& primitives, TexturePtr texture,
                               RectF const& uv, RectF const& screen, Vec4B const& color) {
    primitives.emplace_back(std::in_place_type<RenderQuad>, std::move(texture), screen.min(),
                            uv.min(), Vec2F(screen.x_max(), screen.y_min()),
                            Vec2F(uv.x_max(), uv.y_min()), screen.max(), uv.max(),
                            Vec2F(screen.x_min(), screen.y_max()), Vec2F(uv.x_min(), uv.y_max()),
                            color, 0.0f);
}

static std::expected<void, StarException> draw_textured_quad(GuiContext const& gui,
                                                             AssetPath const& path, auto append) {
    auto target = gui.renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto texture = load_gui_texture(gui, path);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    append(target->get().immediate_primitives(), std::move(*texture));
    return {};
}

std::expected<Vec2U, StarException> GuiContext::texture_size(AssetPath const& texName) {
    auto texture = load_gui_texture(*this, texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    return (*texture)->size();
}

std::expected<void, StarException>
GuiContext::draw_primitives(std::span<RenderPrimitive const> primitives) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto& draws = target->get().immediate_primitives();
    draws.insert(draws.end(), primitives.begin(), primitives.end());
    return {};
}

std::expected<void, StarException> GuiContext::draw_quad(RectF const& screenCoords,
                                                         Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    target->get().immediate_primitives().emplace_back(std::in_place_type<RenderQuad>, screenCoords,
                                                      color, 0.0f);
    return {};
}

std::expected<void, StarException>
GuiContext::draw_quad(AssetPath const& texName, RectF const& screenCoords, Vec4B const& color) {
    return draw_textured_quad(*this, texName, [&](auto& primitives, TexturePtr texture) {
        primitives.emplace_back(std::in_place_type<RenderQuad>, std::move(texture), screenCoords,
                                color, 0.0f);
    });
}

std::expected<void, StarException> GuiContext::draw_quad(AssetPath const& texName,
                                                         Vec2F const& screenPos, float pixelRatio,
                                                         Vec4B const& color) {
    return draw_textured_quad(*this, texName, [&](auto& primitives, TexturePtr texture) {
        primitives.emplace_back(std::in_place_type<RenderQuad>, std::move(texture), screenPos,
                                pixelRatio, color, 0.0f);
    });
}

std::expected<void, StarException> GuiContext::draw_quad(AssetPath const& texName,
                                                         RectF const& texCoords,
                                                         RectF const& screenCoords,
                                                         Vec4B const& color) {
    return draw_textured_quad(*this, texName, [&](auto& primitives, TexturePtr texture) {
        append_quad_region(primitives, std::move(texture), texCoords, screenCoords, color);
    });
}

std::expected<void, StarException> GuiContext::draw_drawable(Drawable const& drawable,
                                                             Vec2F const& screenPos,
                                                             float pixelRatio, Vec4B const& color,
                                                             std::optional<float> lineWidthScale) {
    if (!drawablePainter_)
        return std::unexpected(
            GuiContextException("GuiContext::drawDrawable() called before renderInit"));
    auto position = drawable.position * pixelRatio + screenPos;
    float widthScale = lineWidthScale.value_or(pixelRatio);
    if (color == Vec4B::filled(255))
        return drawablePainter_->draw_drawable_projected(drawable, position, pixelRatio,
                                                         widthScale);
    return drawablePainter_->draw_drawable_projected(drawable, position, pixelRatio, widthScale,
                                                     drawable.color * Color::rgba(color));
}

static void append_line(List<RenderPrimitive>& primitives, Vec2F const& begin, Vec2F const& end,
                        Vec4B const& color, float lineWidth) {
    Vec2F left = vnorm(end - begin).rot90() * lineWidth / 2.0f;
    primitives.emplace_back(std::in_place_type<RenderQuad>, begin + left, begin - left, end - left,
                            end + left, color, 0.0f);
}

std::expected<void, StarException> GuiContext::draw_line(Vec2F const& begin, Vec2F const end,
                                                         Vec4B const& color, float lineWidth) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    append_line(target->get().immediate_primitives(), begin, end, color, lineWidth);
    return {};
}

std::expected<void, StarException> GuiContext::draw_poly_lines(PolyF const& poly,
                                                               Vec4B const& color, float lineWidth,
                                                               Vec2F const& offset,
                                                               float pixelRatio) {
    auto const& vertices = poly.vertices();
    if (vertices.empty())
        return {};
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto& primitives = target->get().immediate_primitives();
    auto width = lineWidth * pixelRatio;
    auto first = (vertices[0] + offset) * pixelRatio;
    auto begin = first;
    for (std::size_t i = 1; i < vertices.size(); ++i) {
        auto end = (vertices[i] + offset) * pixelRatio;
        append_line(primitives, begin, end, color, width);
        begin = end;
    }
    append_line(primitives, begin, first, color, width);
    return {};
}

std::expected<void, StarException>
GuiContext::draw_triangles(List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles,
                           Vec4B const& color, Vec2F const& offset, float pixelRatio) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto& primitives = target->get().immediate_primitives();
    for (auto const& [a, b, c] : triangles)
        primitives.emplace_back(std::in_place_type<RenderTriangle>, (a + offset) * pixelRatio,
                                (b + offset) * pixelRatio, (c + offset) * pixelRatio, color, 0.0f);
    return {};
}

std::expected<void, StarException> GuiContext::draw_interface_drawable(Drawable const& drawable,
                                                                       Vec2F const& screenPos,
                                                                       Vec4B const& color) {
    float scale = interface_scale();
    return draw_drawable(drawable, screenPos * scale, scale, color, std::nullopt);
}

std::expected<void, StarException> GuiContext::draw_interface_line(Vec2F const& begin,
                                                                   Vec2F const end,
                                                                   Vec4B const& color,
                                                                   float lineWidth) {
    float const scale{interface_scale()};
    return draw_line(begin * scale, end * scale, color, lineWidth * scale);
}

std::expected<void, StarException>
GuiContext::draw_interface_poly_lines(PolyF const& poly, Vec4B const& color, float lineWidth) {
    return draw_poly_lines(poly, color, lineWidth, {}, interface_scale());
}

std::expected<void, StarException>
GuiContext::draw_centered_interface_quad(AssetPath const& path, Vec2F position, Vec2U bounds) {
    auto texture = load_gui_texture(*this, path);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    Vec2F const size((*texture)->size());
    position += (Vec2F(bounds) - size) / 2;
    auto scale = interface_scale();
    append_quad_region(target->get().immediate_primitives(), std::move(*texture), RectF({}, size),
                       RectF::with_size(position * scale, size * scale), Vec4B::filled(255));
    return {};
}

std::expected<void, StarException> GuiContext::draw_interface_quad(RectF const& screenCoords,
                                                                   Vec4B const& color) {
    return draw_quad(screenCoords.scaled(interface_scale()), color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   Vec2F const& screenCoords,
                                                                   Vec4B const& color) {
    float const scale{interface_scale()};
    return draw_quad(texName, screenCoords * scale, scale, color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   Vec2F const& screenCoords,
                                                                   float scale,
                                                                   Vec4B const& color) {
    float const ratio{interface_scale()};
    return draw_quad(texName, screenCoords * ratio, ratio * scale, color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   RectF const& texCoords,
                                                                   RectF const& screenCoords,
                                                                   Vec4B const& color) {
    return draw_quad(texName, texCoords, screenCoords.scaled(interface_scale()), color);
}

std::expected<void, StarException>
GuiContext::draw_image_stretch_set(ImageStretchSet const& imageSet, RectF const& screenPos,
                                   GuiDirection direction, Vec4B const& color) {
    auto binding = root_.content().pin();
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto loadCap = [&](AssetPath const& path) -> std::expected<TexturePtr, StarException> {
        if (!ImageStretchSet::has_image(path))
            return TexturePtr{};
        return textures->get().load_texture(path);
    };
    auto begin = loadCap(imageSet.begin);
    if (!begin)
        return std::unexpected(std::move(begin.error()));
    auto end = loadCap(imageSet.end);
    if (!end)
        return std::unexpected(std::move(end.error()));
    auto inner = textures->get().load_texture(imageSet.inner);
    if (!inner)
        return std::unexpected(std::move(inner.error()));
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));

    auto& primitives = target->get().immediate_primitives();
    float const scale = interface_scale();
    auto const axis = direction_axis(direction);
    bool const horizontal{axis == 0};
    Vec2U const beginSize = *begin ? (*begin)->size() : Vec2U{};
    Vec2U const endSize = *end ? (*end)->size() : Vec2U{};
    Vec2U const innerSize = (*inner)->size();
    if (!std::in_range<int>(beginSize[axis]) || !std::in_range<int>(endSize[axis]) ||
        !std::in_range<int>(innerSize[axis]))
        return std::unexpected(GuiContextException("Stretch-set texture length out of range"));
    int const offset = static_cast<int>(beginSize[axis]);
    int const endLength = static_cast<int>(endSize[axis]);
    float const span = screenPos.size(axis);
    if (!is_finite(span) || double(span) > std::numeric_limits<int>::max())
        return std::unexpected(GuiContextException("Invalid stretch-set length"));
    int const available = std::max(0, static_cast<int>(std::max(0.0f, span)) - offset);
    int const length = std::max(0, available - endLength);
    auto appendSection = [&](TexturePtr texture, Vec2U const& size, int position, int extent) {
        auto screen = screenPos;
        screen.min()[axis] += float(position);
        screen.max()[axis] = screen.min()[axis] + float(extent);
        append_quad_region(primitives, std::move(texture), RectF({}, Vec2F(size)),
                           screen.scaled(scale), color);
    };

    if (*begin)
        appendSection(std::move(*begin), beginSize, 0, offset);
    if (imageSet.type == ImageStretchSet::ImageStretchType::Stretch) {
        appendSection(std::move(*inner), innerSize, offset, length);
    } else {
        int const tileLength = static_cast<int>(innerSize[axis]);
        if (tileLength <= 0)
            return std::unexpected(
                GuiContextException("Cannot repeat an empty stretch-set texture"));
        // Repeats keep their native cross-axis size. A vertical tail uses the top of the tile.
        auto origin = screenPos.min();
        origin[axis] += float(offset);
        Vec2F tileSize(innerSize);
        RectF uv({}, tileSize);
        // Cull whole tiles only. The actual tail (not the clip edge) determines its UVs.
        RectD visible({}, Vec2D(target->get().screen_size()));
        if (auto clip = target->get().scissor_rect())
            visible.limit(RectD(*clip));
        auto distance = [&](double pixel) {
            return std::clamp(pixel / scale - origin[axis], 0.0, double(length));
        };
        auto const first = static_cast<int>(distance(visible.min()[axis])) / tileLength;
        auto const stop = static_cast<int>(std::ceil(distance(visible.max()[axis])));
        int position = first * tileLength;
        constexpr int MAX_VISIBLE_TILES = 1 << 20;
        if (stop - position > std::int64_t(MAX_VISIBLE_TILES) * tileLength)
            return std::unexpected(GuiContextException("Stretch set exceeds visible tile limit"));
        for (; position < stop && length - position > tileLength; position += tileLength) {
            auto start = origin;
            start[axis] += float(position);
            append_quad_region(primitives, *inner, uv,
                               RectF::with_size(start, tileSize).scaled(scale), color);
        }
        if (position < stop) {
            int const part = length - position;
            origin[axis] += float(position);
            tileSize[axis] = float(part);
            if (horizontal)
                uv.max()[0] = tileSize[axis];
            else
                uv.min()[1] = float(tileLength - part);
            append_quad_region(primitives, std::move(*inner), uv,
                               RectF::with_size(origin, tileSize).scaled(scale), color);
        }
    }
    if (*end)
        appendSection(std::move(*end), endSize, offset + length, endLength);
    return {};
}

std::expected<bool, StarException>
GuiContext::try_set_cursor(Drawable const& drawable, Vec2I const& offset, float pixelRatio) {
    if (!applicationController_ || !drawable.is_image())
        return false;
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto const& imagePath = drawable.image_part().image;
    auto image = (*assets)->image(imagePath);
    if (!image)
        return std::unexpected(std::move(image.error()));
    // Reuse only the serialized ID. The image may have reloaded and the platform
    // decides whether the current scale, hotspot and hardware state still match.
    if (!imagePath.subPath && imagePath.directives.empty())
        return applicationController_->set_cursor_image(imagePath.basePath, *image, pixelRatio,
                                                        offset);
    if (cursorPath_ != imagePath) {
        cursorPath_ = imagePath;
        cursorId_ = AssetPath::join(imagePath);
    }
    return applicationController_->set_cursor_image(cursorId_, *image, pixelRatio, offset);
}

std::expected<RectF, StarException> GuiContext::render_text(String const& s,
                                                            TextPositioning const& position) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().render_text(s, position);
}

namespace {
std::optional<unsigned> pixel_wrap_width(std::optional<unsigned> width, float scale) {
    return width.transform([scale](unsigned logicalWidth) {
        double pixels = static_cast<double>(logicalWidth) * scale;
        return static_cast<unsigned>(
            std::clamp(pixels, 0.0, static_cast<double>(std::numeric_limits<unsigned>::max())));
    });
}

TextPositioning pixel_text_position(TextPositioning const& position, float scale) {
    return {position.pos * scale, position.hAnchor, position.vAnchor,
            pixel_wrap_width(position.wrapWidth, scale), position.charLimit};
}
}  // namespace

std::expected<RectF, StarException>
GuiContext::render_interface_text(String const& s, TextPositioning const& position) {
    float scale = interface_scale();
    return render_text(s, pixel_text_position(position, scale))
        .transform([scale](RectF const& bounds) { return bounds.scaled(1.0f / scale); });
}

std::expected<RectF, StarException>
GuiContext::determine_text_size(String const& s, TextPositioning const& positioning) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().determine_text_size(s, positioning);
}

std::expected<RectF, StarException>
GuiContext::determine_interface_text_size(String const& s, TextPositioning const& positioning) {
    float scale = interface_scale();
    return determine_text_size(s, pixel_text_position(positioning, scale))
        .transform([scale](RectF const& bounds) { return bounds.scaled(1.0f / scale); });
}

namespace {
std::expected<unsigned, StarException> scaled_font_size(unsigned size, float pixelRatio) {
    if (!is_finite(pixelRatio) || pixelRatio <= 0)
        return std::unexpected(GuiContextException("Invalid font pixel ratio"));
    // Zero suppresses glyphs but retains advances. Never round a positive size into that mode.
    if (!size)
        return 0u;
    float scaled = float(size) * pixelRatio;
    if (!is_finite(scaled) || scaled < 1.0f ||
        static_cast<double>(scaled) > std::numeric_limits<unsigned>::max())
        return std::unexpected(GuiContextException("Invalid scaled font size"));
    return static_cast<unsigned>(scaled);
}
}  // namespace

std::expected<void, StarException> GuiContext::set_font_size(unsigned size) {
    return set_font_size(size, interface_scale());
}

std::expected<void, StarException> GuiContext::set_font_size(unsigned size, float pixelRatio) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    auto scaled = scaled_font_size(size, pixelRatio);
    if (!scaled)
        return std::unexpected(std::move(scaled.error()));
    painter->get().set_font_size(*scaled);
    return {};
}

std::expected<void, StarException> GuiContext::set_font_color(Vec4B const& color) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    painter->get().set_font_color(color);
    return {};
}

std::expected<void, StarException> GuiContext::set_font_mode(FontMode mode) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    painter->get().set_mode(mode);
    return {};
}

std::expected<void, StarException> GuiContext::set_font(String const& font) {
    return text_painter().and_then([&](TextPainter& painter) { return painter.set_font(font); });
}

std::expected<std::reference_wrapper<TextStyle>, StarException>
GuiContext::set_text_style(TextStyle const& textStyle, float pixelRatio) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    auto scaled = scaled_font_size(textStyle.fontSize, pixelRatio);
    if (!scaled)
        return std::unexpected(std::move(scaled.error()));
    auto style = painter->get().set_text_style(textStyle);
    if (!style)
        return style;
    style->get().fontSize = *scaled;
    return *style;
}

std::expected<std::reference_wrapper<TextStyle>, StarException>
GuiContext::set_text_style(TextStyle const& textStyle) {
    return set_text_style(textStyle, interface_scale());
}

std::expected<TextStyle, StarException> GuiContext::label_style() {
    auto binding = root_.content().pin();
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto revision = textures->get().revision();
    if (!labelStyle_ || revision != labelStyleRevision_) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:labelTextStyle");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto style = TextStyle::create(*json);
        if (!style)
            return style;
        labelStyle_ = std::make_unique<TextStyle>(std::move(*style));
        labelStyleRevision_ = revision;
    }
    return *labelStyle_;
}

std::expected<void, StarException> GuiContext::clear_text_style() {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().clear_text_style();
}

std::expected<void, StarException> GuiContext::set_line_spacing(float lineSpacing) {
    return text_painter().transform(
        [lineSpacing](TextPainter& painter) { painter.set_line_spacing(lineSpacing); });
}

std::expected<int, StarException> GuiContext::string_width(String const& s) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().string_width(s);
}

std::expected<int, StarException> GuiContext::string_interface_width(String const& s) {
    auto width = string_width(s);
    if (!width)
        return std::unexpected(std::move(width.error()));
    float logical = float(*width) / interface_scale();
    if (!is_finite(logical) || double(logical) < std::numeric_limits<int>::min() ||
        double(logical) > std::numeric_limits<int>::max())
        return std::unexpected(GuiContextException("Interface text width out of range"));
    return static_cast<int>(logical);
}

std::expected<StringList, StarException> GuiContext::wrap_text(String const& s,
                                                               std::optional<unsigned> wrapWidth) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().wrap_text(s, wrapWidth);
}

std::expected<StringList, StarException>
GuiContext::wrap_interface_text(String const& s, std::optional<unsigned> wrapWidth) {
    return wrap_text(s, pixel_wrap_width(wrapWidth, interface_scale()));
}

bool GuiContext::shift_held() const {
    return shiftSources_.any();
}

void GuiContext::set_shift_source(Key key, bool held) {
    auto index = std::to_underlying(key);
    if (index < shiftSources_.size())
        shiftSources_[index] = held;
}

std::expected<void, StarException>
GuiContext::play_audio(std::shared_ptr<AudioInstance> audioInstance) {
    if (!mixer_)
        return std::unexpected(GuiContextException("GUI audio playback requires a mixer"));
    return mixer_->play(std::move(audioInstance));
}

static std::expected<std::shared_ptr<AudioInstance>, StarException>
load_gui_audio(Assets const& assets, String const& path) {
    auto audio = assets.audio(path);
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    return AudioInstance::create(**audio);
}

std::expected<void, StarException> GuiContext::play_optional_audio(String const& audioAsset) {
    if (!mixer_)
        return {};
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto instance = load_gui_audio(**assets, audioAsset);
    if (!instance)
        return root_.logger().warn("Skipping optional GUI sound '{}': {}", audioAsset,
                                   instance.error().what());
    return mixer_->play(std::move(*instance));
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
GuiContext::play_audio(String const& audioAsset, int loops, float volume, float pitch) {
    if (!mixer_)
        return std::unexpected(GuiContextException("GUI audio playback requires a mixer"));
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto audioInstance = load_gui_audio(**assets, audioAsset);
    if (!audioInstance)
        return audioInstance;
    (*audioInstance)->set_volume(volume);
    (*audioInstance)->set_pitch_multiplier(pitch);
    (*audioInstance)->set_loops(loops);
    if (auto played = mixer_->play(*audioInstance); !played)
        return std::unexpected(std::move(played.error()));
    return std::move(*audioInstance);
}

String GuiContext::get_clipboard() const {
    if (!applicationController_)
        return {};
    return applicationController_->get_clipboard().value_or(String{});
}

bool GuiContext::set_clipboard(String text) {
    return applicationController_ && applicationController_->set_clipboard(std::move(text));
}

std::expected<bool, StarException>
GuiContext::set_clipboard_image(Image const& image,
                                std::optional<std::reference_wrapper<ByteArray>> png,
                                std::optional<std::reference_wrapper<String const>> path) {
    if (!applicationController_)
        return std::unexpected(GuiContextException("GUI clipboard requires a platform controller"));
    return applicationController_->set_clipboard_image(image, png, path);
}

std::expected<bool, StarException> GuiContext::set_clipboard_file(String const& path) {
    if (!applicationController_)
        return std::unexpected(GuiContextException("GUI clipboard requires a platform controller"));
    return applicationController_->set_clipboard_file(path);
}

float GuiContext::get_display_scale() const {
    return applicationController_ ? applicationController_->get_display_scale() : 1.0f;
}

std::expected<void, StarException> GuiContext::cleanup() {
    if (!textureCollection_)
        return {};
    auto binding = root_.content().pin();
    auto timeout = textureCollection_->texture_timeout();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    textureCollection_->cleanup(*timeout);
    textPainter_->cleanup(*timeout);
    return {};
}

}  // namespace Star
