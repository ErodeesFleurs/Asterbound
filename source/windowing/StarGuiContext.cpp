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
import star.listener;
import star.input_event;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.format;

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
import star.mixer;

import star.image_metadata_database;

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
      applicationController_(std::move(appController)),
      interfaceScale_(1),
      shiftHeld_(false) {}

std::expected<std::shared_ptr<GuiContext>, StarException>
GuiContext::create(Root& root, std::shared_ptr<Mixer> mixer,
                   std::shared_ptr<ApplicationController> appController) {
    auto context = std::shared_ptr<GuiContext>(
        new GuiContext(root, std::move(mixer), std::move(appController)));
    auto loaded = context->refresh_keybindings();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return context;
}

GuiContext::~GuiContext() = default;

Root& GuiContext::root() const {
    return root_;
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
    auto textureGroup = renderer->create_texture_group();
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));
    auto textures = std::make_shared<AssetTextureGroup>(root_, *textureGroup);
    auto drawables = std::make_shared<DrawablePainter>(renderer, textures);
    auto text = TextPainter::create(root_, renderer, *textureGroup);
    if (!text)
        return std::unexpected(std::move(text.error()));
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
        return std::unexpected(std::move(size.error()));
    return Vec2U::ceil(Vec2F(*size) / interface_scale());
}

float GuiContext::interface_scale() const {
    float displayScale{std::max(1.0f, std::round(get_display_scale()))};
    return interfaceScale_ * displayScale;
}

void GuiContext::set_interface_scale(float interfaceScale) {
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
}  // namespace

std::optional<Vec2I> GuiContext::mouse_position(InputEvent const& event, float pixelRatio) const {
    return event_mouse_position(event).transform(
        [pixelRatio](Vec2F const& position) { return Vec2I(position / pixelRatio); });
}

std::optional<Vec2I> GuiContext::mouse_position(InputEvent const& event) const {
    return event_mouse_position(event).transform(
        [this](Vec2F const& position) { return Vec2I(position / interface_scale()); });
}

Set<InterfaceAction> GuiContext::actions(InputEvent const& event) const {
    return keyBindings_.actions(event);
}

Set<InterfaceAction> GuiContext::actions_for_key(Key key) const {
    return keyBindings_.actions_for_key(key);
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

std::expected<Vec2U, StarException> GuiContext::texture_size(AssetPath const& texName) {
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto texture = textures->get().load_texture(texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    return (*texture)->size();
}

std::expected<void, StarException> GuiContext::draw_quad(RectF const& screenCoords,
                                                         Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    target->get().immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                      screenCoords, color, 0.0f);
    return {};
}

std::expected<void, StarException>
GuiContext::draw_quad(AssetPath const& texName, RectF const& screenCoords, Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto texture = textures->get().load_texture(texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    target->get().immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                      std::move(*texture), screenCoords, color,
                                                      0.0f);
    return {};
}

std::expected<void, StarException> GuiContext::draw_quad(AssetPath const& texName,
                                                         Vec2F const& screenPos, float pixelRatio,
                                                         Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto texture = textures->get().load_texture(texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    target->get().immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                      std::move(*texture), screenPos, pixelRatio,
                                                      color, 0.0f);
    return {};
}

std::expected<void, StarException> GuiContext::draw_quad(AssetPath const& texName,
                                                         RectF const& texCoords,
                                                         RectF const& screenCoords,
                                                         Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto texture = textures->get().load_texture(texName);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    target->get()
        .immediate_primitives()
        .emplace_back(std::in_place_type_t<RenderQuad>(), std::move(*texture), screenCoords.min(),
                      texCoords.min(), Vec2F(screenCoords.x_max(), screenCoords.y_min()),
                      Vec2F(texCoords.x_max(), texCoords.y_min()), screenCoords.max(),
                      texCoords.max(), Vec2F(screenCoords.x_min(), screenCoords.y_max()),
                      Vec2F(texCoords.x_min(), texCoords.y_max()), color, 0.0f);
    return {};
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

std::expected<void, StarException> GuiContext::draw_line(Vec2F const& begin, Vec2F const end,
                                                         Vec4B const& color, float lineWidth) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    Vec2F left = vnorm(Vec2F(end) - Vec2F(begin)).rot90() * lineWidth / 2.0f;
    target->get().immediate_primitives().emplace_back(std::in_place_type_t<RenderQuad>(),
                                                      begin + left, begin - left, end - left,
                                                      end + left, color, 0.0f);
    return {};
}

std::expected<void, StarException>
GuiContext::draw_poly_lines(PolyF const& poly, Vec4B const& color, float lineWidth) {
    for (std::size_t i = 0; i < poly.sides(); ++i) {
        auto drawn = draw_line(poly.vertex(i), poly.vertex(i + 1), color, lineWidth);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    return {};
}

std::expected<void, StarException>
GuiContext::draw_triangles(List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles,
                           Vec4B const& color) {
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    for (auto const& poly : triangles)
        target->get().immediate_primitives().emplace_back(std::in_place_type_t<RenderTriangle>(),
                                                          std::get<0>(poly), std::get<1>(poly),
                                                          std::get<2>(poly), color, 0.0f);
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
    return draw_line(begin * interface_scale(), end * interface_scale(), color,
                     lineWidth * interface_scale());
}

std::expected<void, StarException>
GuiContext::draw_interface_poly_lines(PolyF poly, Vec4B const& color, float lineWidth) {
    poly.scale(interface_scale());
    return draw_poly_lines(poly, color, lineWidth * interface_scale());
}

std::expected<void, StarException>
GuiContext::draw_centered_interface_quad(AssetPath const& path, Vec2F position, Vec2U bounds) {
    auto textures = asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto texture = textures->get().load_texture(path);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    auto target = renderer();
    if (!target)
        return std::unexpected(std::move(target.error()));
    position += (Vec2F(bounds) - Vec2F((*texture)->size())) / 2;
    auto scale = interface_scale();
    target->get().immediate_primitives().emplace_back(std::in_place_type<RenderQuad>,
                                                      std::move(*texture), position * scale, scale,
                                                      Vec4B::filled(255), 0.0f);
    return {};
}

std::expected<void, StarException> GuiContext::draw_interface_quad(RectF const& screenCoords,
                                                                   Vec4B const& color) {
    return draw_quad(screenCoords.scaled(interface_scale()), color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   Vec2F const& screenCoords,
                                                                   Vec4B const& color) {
    return draw_quad(texName, screenCoords * interface_scale(), interface_scale(), color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   Vec2F const& screenCoords,
                                                                   float scale,
                                                                   Vec4B const& color) {
    return draw_quad(texName, screenCoords * interface_scale(), interface_scale() * scale, color);
}

std::expected<void, StarException> GuiContext::draw_interface_quad(AssetPath const& texName,
                                                                   RectF const& texCoords,
                                                                   RectF const& screenCoords,
                                                                   Vec4B const& color) {
    return draw_quad(texName, texCoords, screenCoords.scaled(interface_scale()), color);
}

std::expected<void, StarException>
GuiContext::draw_interface_triangles(List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles,
                                     Vec4B const& color) {
    return draw_triangles(triangles.transformed([this](
                                                    std::tuple<Vec2F, Vec2F, Vec2F> const& poly) {
        return std::tuple<Vec2F, Vec2F, Vec2F>(std::get<0>(poly) * interface_scale(),
                                               std::get<1>(poly) * interface_scale(),
                                               std::get<2>(poly) * interface_scale());
    }),
                          color);
}

std::expected<void, StarException>
GuiContext::draw_image_stretch_set(ImageStretchSet const& imageSet, RectF const& screenPos,
                                   GuiDirection direction, Vec4B const& color) {
    Vec2F beginSize, endSize;
    if (!imageSet.begin.empty()) {
        auto size = texture_size(imageSet.begin);
        if (!size)
            return std::unexpected(std::move(size.error()));
        beginSize = Vec2F(*size);
    }
    if (!imageSet.end.empty()) {
        auto size = texture_size(imageSet.end);
        if (!size)
            return std::unexpected(std::move(size.error()));
        endSize = Vec2F(*size);
    }
    auto innerSizeResult = texture_size(imageSet.inner);
    if (!innerSizeResult)
        return std::unexpected(std::move(innerSizeResult.error()));
    Vec2F texSize(*innerSizeResult);
    bool horizontal = direction == GuiDirection::Horizontal;
    unsigned axis = horizontal ? 0 : 1;
    int offset = beginSize[axis];
    int length = std::max(0, static_cast<int>(screenPos.size()[axis]) - offset -
                                 static_cast<int>(endSize[axis]));
    RectF begin = RectF::with_size(screenPos.min(), horizontal ? Vec2F(offset, screenPos.height())
                                                               : Vec2F(screenPos.width(), offset));
    RectF inner =
        RectF::with_size(screenPos.min() + (horizontal ? Vec2F(offset, 0) : Vec2F(0, offset)),
                         horizontal ? Vec2F(length, screenPos.height())
                                    : Vec2F(screenPos.width(), length));
    RectF end = RectF::with_size(screenPos.min() + (horizontal ? Vec2F(offset + length, 0)
                                                               : Vec2F(0, offset + length)),
                                 horizontal ? Vec2F(endSize[0], screenPos.height())
                                            : Vec2F(screenPos.width(), endSize[1]));
    if (!imageSet.begin.empty()) {
        auto drawn = draw_interface_quad(imageSet.begin, RectF(Vec2F(), beginSize), begin, color);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    if (imageSet.type == ImageStretchSet::ImageStretchType::Stretch) {
        auto drawn = draw_interface_quad(imageSet.inner, RectF(Vec2F(), texSize), inner, color);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    } else {
        if (texSize[axis] <= 0)
            return std::unexpected(
                GuiContextException("Cannot repeat an empty stretch-set texture"));
        int position = 0;
        while (position < length) {
            float partLength = std::min(static_cast<float>(length - position), texSize[axis]);
            RectF partial =
                horizontal
                    ? RectF::with_size(Vec2F(), Vec2F(partLength, texSize[1]))
                    : RectF::with_size(Vec2F(0, std::max(0.0f, texSize[1] - (length - position))),
                                       Vec2F(texSize[0], partLength));
            auto drawn = draw_interface_quad(imageSet.inner, partial,
                                             RectF::with_size(inner.min() +
                                                                  (horizontal ? Vec2F(position, 0)
                                                                              : Vec2F(0, position)),
                                                              partial.size()),
                                             color);
            if (!drawn)
                return std::unexpected(std::move(drawn.error()));
            position += partLength;
        }
    }
    if (!imageSet.end.empty())
        return draw_interface_quad(imageSet.end, RectF(Vec2F(), endSize), end, color);
    return {};
}

std::expected<bool, StarException>
GuiContext::try_set_cursor(Drawable const& drawable, Vec2I const& offset, float pixelRatio) {
    if (!drawable.is_image())
        return false;
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto const& imagePath = drawable.image_part().image;
    auto image = (*assets)->image(imagePath);
    if (!image)
        return std::unexpected(std::move(image.error()));
    return application_controller()->set_cursor_image(AssetPath::join(imagePath), *image,
                                                      pixelRatio, offset);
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
    auto res = render_text(s, pixel_text_position(position, scale));
    if (!res)
        return std::unexpected(std::move(res.error()));
    return res->scaled(1.0f / scale);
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
    auto res = determine_text_size(s, pixel_text_position(positioning, scale));
    if (!res)
        return std::unexpected(std::move(res.error()));
    return res->scaled(1.0f / scale);
}

namespace {
std::expected<unsigned, StarException> scaled_font_size(unsigned size, float pixelRatio) {
    float scaled = size * pixelRatio;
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

std::expected<void, StarException>
GuiContext::set_font_processing_directives(String const& directives) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().set_processing_directives(directives);
}

std::expected<void, StarException> GuiContext::set_font(String const& font) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().set_font(font);
}

std::expected<void, StarException> GuiContext::set_default_font() {
    return set_font("");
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
        return std::unexpected(std::move(style.error()));
    style->get().fontSize = *scaled;
    return *style;
}

std::expected<std::reference_wrapper<TextStyle>, StarException>
GuiContext::set_text_style(TextStyle const& textStyle) {
    return set_text_style(textStyle, interface_scale());
}

std::expected<void, StarException> GuiContext::clear_text_style() {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().clear_text_style();
}

std::expected<void, StarException> GuiContext::set_line_spacing(float lineSpacing) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    painter->get().set_line_spacing(lineSpacing);
    return {};
}

std::expected<void, StarException> GuiContext::set_default_line_spacing() {
    return set_line_spacing(DEFAULT_LINE_SPACING);
}

std::expected<int, StarException> GuiContext::string_width(String const& s) {
    auto painter = text_painter();
    if (!painter)
        return std::unexpected(std::move(painter.error()));
    return painter->get().string_width(s);
}

std::expected<int, StarException> GuiContext::string_interface_width(String const& s) {
    if (interface_scale() == 0)
        return 0;
    auto width = string_width(s);
    if (!width)
        return std::unexpected(std::move(width.error()));
    return *width / interface_scale();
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
    return shiftHeld_;
}

void GuiContext::set_shift_held(bool held) {
    shiftHeld_ = held;
}

std::expected<void, StarException>
GuiContext::play_audio(std::shared_ptr<AudioInstance> audioInstance) {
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
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto audioInstance = load_gui_audio(**assets, audioAsset);
    if (!audioInstance)
        return std::unexpected(std::move(audioInstance.error()));
    (*audioInstance)->set_volume(volume);
    (*audioInstance)->set_pitch_multiplier(pitch);
    (*audioInstance)->set_loops(loops);
    auto played = mixer_->play(*audioInstance);
    if (!played)
        return std::unexpected(std::move(played.error()));
    return std::move(*audioInstance);
}

String GuiContext::get_clipboard() const {
    return applicationController_->get_clipboard().value_or(String{});
}

bool GuiContext::set_clipboard(String text) {
    return applicationController_->set_clipboard(std::move(text));
}

bool GuiContext::set_clipboard_data(StringMap<ByteArray> data) {
    return applicationController_->set_clipboard_data(std::move(data));
}

std::expected<bool, StarException>
GuiContext::set_clipboard_image(Image const& image,
                                std::optional<std::reference_wrapper<ByteArray>> png,
                                std::optional<std::reference_wrapper<String const>> path) {
    return applicationController_->set_clipboard_image(image, png, path);
}

std::expected<bool, StarException> GuiContext::set_clipboard_file(String const& path) {
    return applicationController_->set_clipboard_file(path);
}

float GuiContext::get_display_scale() const {
    return applicationController_->get_display_scale();
}

std::expected<void, StarException> GuiContext::cleanup() {
    if (!textureCollection_)
        return {};
    auto timeout = textureCollection_->texture_timeout();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    textureCollection_->cleanup(*timeout);
    textPainter_->cleanup(*timeout);
    return {};
}

}  // namespace Star
