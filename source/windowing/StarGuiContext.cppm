module;
import std;
import star.format;
import star.json;
import star.byte_array;

import star.string;
import star.poly;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.input_event;
import star.vector;
import star.set;
import star.renderer;

namespace Star {
class Image;
class ContentRuntime;
class Root;
class Input;
class Voice;
class TileDrawer;
struct Drawable;
struct TextStyle;
struct TextPositioning;
enum class FontMode : std::uint8_t;
class ApplicationController;
class Renderer;
class Mixer;
class TextPainter;
class AssetTextureGroup;
class DrawablePainter;
class AudioInstance;
}  // namespace Star

import star.gui_types;
import star.key_bindings;

namespace Star {

struct GuiContextExceptionTag {
    static constexpr std::string_view name() {
        return "GuiContextException";
    }
};
using GuiContextException = StarError<GuiContextExceptionTag, StarException>;

class GuiContext {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<GuiContext>, StarException>
    create(Root& root, std::shared_ptr<Mixer> mixer,
           std::shared_ptr<ApplicationController> appController);
    ~GuiContext();

    Root& root() const;
    ContentRuntime& content() const;
    void bind_input(Input& input);
    [[nodiscard]] std::expected<std::reference_wrapper<Input>, StarException> input() const;
    void bind_voice(Voice& voice);
    [[nodiscard]] std::expected<std::reference_wrapper<Voice>, StarException> voice() const;
    void set_tile_drawer(std::optional<std::reference_wrapper<TileDrawer>> tileDrawer);
    std::optional<std::reference_wrapper<TileDrawer>> tile_drawer() const;

    GuiContext(GuiContext const&) = delete;
    GuiContext& operator=(GuiContext const&) = delete;

    [[nodiscard]] std::expected<void, StarException>
    render_init(std::shared_ptr<Renderer> renderer);
    std::shared_ptr<Mixer> const& mixer() const;
    std::shared_ptr<ApplicationController> const& application_controller() const;
    [[nodiscard]] std::expected<std::reference_wrapper<Renderer>, StarException> renderer() const;
    [[nodiscard]] std::expected<std::reference_wrapper<AssetTextureGroup>, StarException>
    asset_texture_group() const;
    [[nodiscard]] std::expected<std::reference_wrapper<TextPainter>, StarException>
    text_painter() const;

    [[nodiscard]] std::expected<unsigned, StarException> window_width() const;
    [[nodiscard]] std::expected<unsigned, StarException> window_height() const;
    [[nodiscard]] std::expected<Vec2U, StarException> window_size() const;
    [[nodiscard]] std::expected<Vec2U, StarException> window_interface_size() const;
    float interface_scale() const;
    void set_interface_scale(float interfaceScale);
    RenderPreferences& render_preferences() {
        return renderPreferences_;
    }
    std::optional<Vec2I> mouse_position(InputEvent const& event, float pixelRatio) const;
    std::optional<Vec2I> mouse_position(InputEvent const& event) const;
    [[nodiscard]] InterfaceActions actions(InputEvent const& event) const;
    [[nodiscard]] InterfaceActions actions(std::span<KeyDownEvent const> events) const;
    [[nodiscard]] std::expected<void, StarException> set_game_bindings(Json const& json);
    bool has_action(InputEvent const& event, InterfaceAction action) const;
    bool has_action_for_key(Key key, InterfaceAction action) const;
    [[nodiscard]] std::expected<void, StarException> refresh_keybindings();

    [[nodiscard]] std::expected<void, StarException>
    set_interface_scissor_rect(RectI const& scissor);
    [[nodiscard]] std::expected<void, StarException> reset_interface_scissor_rect();
    [[nodiscard]] std::expected<Vec2U, StarException> texture_size(AssetPath const& texName);
    [[nodiscard]] std::expected<void, StarException>
    draw_primitives(std::span<RenderPrimitive const> primitives);
    [[nodiscard]] std::expected<void, StarException>
    draw_quad(RectF const& screenCoords, Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_quad(AssetPath const& texName, RectF const& screenCoords,
              Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_quad(AssetPath const& texName, Vec2F const& screenPos, float pixelRatio,
              Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_quad(AssetPath const& texName, RectF const& texCoords, RectF const& screenCoords,
              Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable(Drawable const& drawable, Vec2F const& screenPos, float pixelRatio,
                  Vec4B const& color = Vec4B::filled(255),
                  std::optional<float> lineWidthScale = std::nullopt);
    [[nodiscard]] std::expected<void, StarException>
    draw_line(Vec2F const& begin, Vec2F const end, Vec4B const& color, float lineWidth = 1);
    [[nodiscard]] std::expected<void, StarException>
    draw_poly_lines(PolyF const& poly, Vec4B const& color, float lineWidth, Vec2F const& offset,
                    float pixelRatio);
    [[nodiscard]] std::expected<void, StarException>
    draw_triangles(List<std::tuple<Vec2F, Vec2F, Vec2F>> const& triangles, Vec4B const& color,
                   Vec2F const& offset, float pixelRatio);
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_drawable(Drawable const& drawable, Vec2F const& screenPos,
                            Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException> draw_interface_line(Vec2F const& begin,
                                                                         Vec2F const end,
                                                                         Vec4B const& color,
                                                                         float lineWidth = 1);
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_poly_lines(PolyF const& poly, Vec4B const& color, float lineWidth = 1);
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_quad(RectF const& screenCoords, Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_centered_interface_quad(AssetPath const& path, Vec2F position, Vec2U bounds);
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_quad(AssetPath const& texName, Vec2F const& screenPos,
                        Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_quad(AssetPath const& texName, Vec2F const& screenPos, float scale,
                        Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_interface_quad(AssetPath const& texName, RectF const& texCoords, RectF const& screenCoords,
                        Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<void, StarException>
    draw_image_stretch_set(ImageStretchSet const& imageSet, RectF const& screenPos,
                           GuiDirection direction = GuiDirection::Horizontal,
                           Vec4B const& color = Vec4B::filled(255));
    [[nodiscard]] std::expected<bool, StarException>
    try_set_cursor(Drawable const& drawable, Vec2I const& offset, float pixelRatio);
    [[nodiscard]] std::expected<RectF, StarException>
    render_text(String const& s, TextPositioning const& positioning);
    [[nodiscard]] std::expected<RectF, StarException>
    render_interface_text(String const& s, TextPositioning const& positioning);
    [[nodiscard]] std::expected<RectF, StarException>
    determine_text_size(String const& s, TextPositioning const& positioning);
    [[nodiscard]] std::expected<RectF, StarException>
    determine_interface_text_size(String const& s, TextPositioning const& positioning);
    [[nodiscard]] std::expected<void, StarException> set_font_size(unsigned size);
    [[nodiscard]] std::expected<void, StarException> set_font_size(unsigned size, float pixelRatio);
    [[nodiscard]] std::expected<void, StarException> set_font_color(Vec4B const& color);
    [[nodiscard]] std::expected<void, StarException> set_font_mode(FontMode mode);
    [[nodiscard]] std::expected<void, StarException> set_font(String const& font);
    [[nodiscard]] std::expected<std::reference_wrapper<TextStyle>, StarException>
    set_text_style(TextStyle const& textStyle, float pixelRatio);
    [[nodiscard]] std::expected<std::reference_wrapper<TextStyle>, StarException>
    set_text_style(TextStyle const& textStyle);
    [[nodiscard]] std::expected<TextStyle, StarException> label_style();
    [[nodiscard]] std::expected<void, StarException> clear_text_style();
    [[nodiscard]] std::expected<void, StarException> set_line_spacing(float lineSpacing);
    [[nodiscard]] std::expected<int, StarException> string_width(String const& s);
    [[nodiscard]] std::expected<int, StarException> string_interface_width(String const& s);
    [[nodiscard]] std::expected<StringList, StarException>
    wrap_text(String const& s, std::optional<unsigned> wrapWidth);
    [[nodiscard]] std::expected<StringList, StarException>
    wrap_interface_text(String const& s, std::optional<unsigned> wrapWidth);
    [[nodiscard]] std::expected<void, StarException>
    play_audio(std::shared_ptr<AudioInstance> audioInstance);
    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    play_audio(String const& audioAsset, int loops = 0, float volume = 1.0f, float pitch = 1.0f);
    [[nodiscard]] std::expected<void, StarException> play_optional_audio(String const& audioAsset);
    bool shift_held() const;
    void set_shift_source(Key key, bool held);
    void clear_shift_sources() noexcept {
        shiftSources_.reset();
    }
    String get_clipboard() const;
    bool set_clipboard(String text);
    [[nodiscard]] std::expected<bool, StarException>
    set_clipboard_image(Image const& image, std::optional<std::reference_wrapper<ByteArray>> png,
                        std::optional<std::reference_wrapper<String const>> path = std::nullopt);
    [[nodiscard]] std::expected<bool, StarException> set_clipboard_file(String const& path);
    float get_display_scale() const;
    [[nodiscard]] std::expected<void, StarException> cleanup();
private:
    GuiContext(Root& root, std::shared_ptr<Mixer> mixer,
               std::shared_ptr<ApplicationController> appController);
    Root& root_;
    std::optional<std::reference_wrapper<Input>> input_;
    std::optional<std::reference_wrapper<Voice>> voice_;
    std::optional<std::reference_wrapper<TileDrawer>> tileDrawer_;

    std::shared_ptr<Mixer> mixer_;
    std::shared_ptr<ApplicationController> applicationController_;
    std::shared_ptr<Renderer> renderer_;

    std::shared_ptr<AssetTextureGroup> textureCollection_;
    std::shared_ptr<TextPainter> textPainter_;
    std::unique_ptr<TextStyle> labelStyle_;
    std::uint64_t labelStyleRevision_{};
    std::unique_ptr<DrawablePainter> drawablePainter_;

    KeyBindings keyBindings_;
    AssetPath cursorPath_;
    String cursorId_;

    float interfaceScale_{1.0f};
    RenderPreferences renderPreferences_;

    std::bitset<KEY_NAMES.size()> shiftSources_;
};

}  // namespace Star

export module star.gui_context;

export namespace Star {
using ::Star::GuiContextExceptionTag;
using ::Star::GuiContext;
using ::Star::GuiContextException;
using ::Star::Image;
using ::Star::Drawable;
using ::Star::TextStyle;
using ::Star::TextPositioning;
using ::Star::FontMode;
using ::Star::ApplicationController;
using ::Star::Renderer;
using ::Star::Mixer;
using ::Star::TextPainter;
using ::Star::AssetTextureGroup;
using ::Star::DrawablePainter;
using ::Star::AudioInstance;
}  // namespace Star
