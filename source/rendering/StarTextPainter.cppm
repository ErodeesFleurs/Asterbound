module;
import std;
import star.format;
import star.json;
import star.color;
import star.font;
import star.list;
import star.small_vector;
import star.rect;
import star.string_view;
import star.directives;
import star.string;
import star.vector;
import star.text;

import star.renderer;
import star.font_texture_group;
import star.anchor_types;

namespace Star {

class Root;
class ContentRuntime;

// deprecated in favor of explicit shadow color
enum class FontMode : std::uint8_t { Normal, Shadow };

inline Color const& font_mode_to_color(FontMode mode) {
    return mode == FontMode::Shadow ? Color::PALETTE_BLACK : Color::PALETTE_CLEAR;
}

struct TextPositioning {
    TextPositioning();

    TextPositioning(Vec2F pos, HorizontalAnchor hAnchor = HorizontalAnchor::LeftAnchor,
                    VerticalAnchor vAnchor = VerticalAnchor::BottomAnchor,
                    std::optional<unsigned> wrapWidth = {}, std::optional<unsigned> charLimit = {});

    [[nodiscard]] static std::expected<TextPositioning, StarException> create(Json const& v);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    TextPositioning translated(Vec2F translation) const;

    Vec2F pos;
    HorizontalAnchor hAnchor;
    VerticalAnchor vAnchor;
    std::optional<unsigned> wrapWidth;
    std::optional<unsigned> charLimit;
};

// Renders text while caching individual glyphs for fast rendering but with *no
// kerning*.
class TextPainter {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    TextPainter(ConstructionKey, Root& root, std::shared_ptr<Renderer> renderer,
                std::shared_ptr<TextureGroup> textureGroup);
    // Root must outlive this painter.
    [[nodiscard]] static std::expected<std::shared_ptr<TextPainter>, StarException>
    create(Root& root, std::shared_ptr<Renderer> renderer,
           std::shared_ptr<TextureGroup> textureGroup);

    [[nodiscard]] std::expected<RectF, StarException> render_text(StringView s,
                                                                  TextPositioning const& position);
    [[nodiscard]] std::expected<RectF, StarException> render_line(StringView s,
                                                                  TextPositioning const& position);
    [[nodiscard]] std::expected<RectF, StarException> render_glyph(String::Char c,
                                                                   TextPositioning const& position);

    [[nodiscard]] std::expected<RectF, StarException>
    determine_text_size(StringView s, TextPositioning const& position);
    [[nodiscard]] std::expected<RectF, StarException>
    determine_line_size(StringView s, TextPositioning const& position);
    [[nodiscard]] std::expected<RectF, StarException>
    determine_glyph_size(String::Char c, TextPositioning const& position);

    [[nodiscard]] std::expected<int, StarException> glyph_width(String::Char c);
    [[nodiscard]] std::expected<int, StarException> string_width(StringView s,
                                                                 unsigned charLimit = 0);

    using WrapTextCallback =
        std::function<std::expected<bool, StarException>(StringView, unsigned)>;
    [[nodiscard]] std::expected<bool, StarException>
    process_wrap_text(StringView s, std::optional<std::reference_wrapper<unsigned>> wrapWidth,
                      WrapTextCallback textFunc);

    [[nodiscard]] std::expected<List<StringView>, StarException>
    wrap_text_views(StringView s, std::optional<unsigned> wrapWidth);
    [[nodiscard]] std::expected<StringList, StarException>
    wrap_text(StringView s, std::optional<unsigned> wrapWidth);

    unsigned font_size() const;
    void set_font_size(unsigned size);
    void set_line_spacing(float lineSpacing);
    void set_mode(FontMode mode);
    void set_font_color(Vec4B color);
    [[nodiscard]] std::expected<void, StarException>
    set_processing_directives(StringView directives, bool back = false);
    [[nodiscard]] std::expected<void, StarException> set_font(String const& font);
    [[nodiscard]] std::expected<std::reference_wrapper<TextStyle>, StarException>
    set_text_style(TextStyle const& textStyle);
    [[nodiscard]] std::expected<void, StarException> clear_text_style();
    [[nodiscard]] std::expected<void, StarException> reload_fonts();
    // Refresh pending changes before identifying the installed font set, even across painters.
    [[nodiscard]] std::expected<std::uint64_t, StarException> font_revision();

    void cleanup(std::int64_t textureTimeout);
    [[nodiscard]] std::expected<void, StarException> apply_commands(StringView unsplitCommands);
private:
    struct GlyphRun;
    struct MeasurementFonts {
        std::shared_ptr<Font> current;
        std::shared_ptr<Font> saved;
    };
    using MeasureOnly = std::optional<std::reference_wrapper<MeasurementFonts>>;
    [[nodiscard]] std::expected<void, StarException> refresh_fonts_();
    [[nodiscard]] std::expected<void, StarException>
    apply_measurement_commands_(MeasurementFonts& fonts, std::string_view commands) const;
    [[nodiscard]] std::expected<int, StarException>
    string_width_(StringView text, unsigned charLimit, MeasurementFonts fonts) const;
    struct LineMetrics {
        std::size_t glyphs;
        unsigned width;
    };
    struct LayoutLine {
        std::size_t offset, length, firstGlyph;
        LineMetrics metrics;
    };
    struct Command {
        enum class Kind { Ignore, Reset, Set, Shadow, Font, Front, Back, Tint };
        Kind kind = Kind::Ignore;
        std::variant<std::monostate, Color, String, Directives> value;
    };
    struct LayoutCommand {
        std::size_t offset, length, glyph;
        // Paint-only commands (including malformed colors) are evaluated only
        // when the reveal cursor reaches them, never during measurement.
        std::optional<Command> compiled;
    };
    struct LayoutGlyph {
        String::Char character;
        unsigned end;
    };
    struct TextLayout {
        SmallVector<LayoutLine, 4> lines;
        std::vector<LayoutGlyph> glyphs;
        std::vector<LayoutCommand> commands;

        unsigned prefix(std::size_t count) const {
            return count ? glyphs[count - 1].end : 0;
        }
    };
    [[nodiscard]] static std::expected<Command, StarException>
    compile_command_(std::string_view command);
    [[nodiscard]] std::expected<void, StarException> apply_command_(Command const& command);
    struct CachedLayout {
        std::string text;
        std::shared_ptr<Font> font;
        unsigned fontSize{};
        std::optional<unsigned> wrapWidth;
        TextLayout layout;
    };
    using LayoutTarget = std::optional<std::reference_wrapper<TextLayout>>;
    template <typename Visit>
    [[nodiscard]] std::expected<bool, StarException>
    split_lines_(StringView text, std::optional<std::reference_wrapper<unsigned>> wrapWidth,
                 Visit&& visit, LayoutTarget target = {});
    [[nodiscard]] std::expected<std::reference_wrapper<TextLayout>, StarException>
    layout_lines_(StringView text, TextPositioning const& position,
                  std::optional<TextLayout>& transient);
    template <typename Draw>
    [[nodiscard]] std::expected<RectF, StarException> render_batch_(Draw&& draw);
    [[nodiscard]] std::expected<RectF, StarException>
    do_render_text_(StringView s, TextPositioning const& position, bool reallyRender,
                    std::optional<std::reference_wrapper<unsigned>> charLimit);
    [[nodiscard]] std::expected<RectF, StarException>
    do_render_line_(StringView s, TextPositioning const& position, MeasureOnly measure,
                    std::optional<std::reference_wrapper<unsigned>> charLimit);
    [[nodiscard]] std::expected<RectF, StarException>
    layout_line_(TextLayout& layout, LayoutLine const& line, std::string_view bytes,
                 TextPositioning const& position, bool draw, std::size_t& command,
                 std::optional<std::reference_wrapper<unsigned>> charLimit);
    [[nodiscard]] std::expected<RectF, StarException>
    do_render_glyph_(String::Char c, TextPositioning const& position, bool reallyRender,
                     std::shared_ptr<Font> const& active);

    void render_primitives_();

    ContentRuntime& content_;
    std::shared_ptr<Renderer> renderer_;
    List<RenderPrimitive> directPrimitives_;
    List<RenderPrimitive> shadowPrimitives_;
    List<RenderPrimitive> backPrimitives_;
    List<RenderPrimitive> frontPrimitives_;
    FontTextureGroup fontTextureGroup_;

    TextStyle defaultRenderSettings_;
    TextStyle renderSettings_;
    TextStyle savedRenderSettings_;

    std::array<std::unique_ptr<CachedLayout>, 256> shortLayouts_;
    CachedLayout fullLayout_;
    CachedLayout revealLayout_;
    std::uint64_t fontRevision_{};
    std::optional<std::uint64_t> fontPublication_;
};

}  // namespace Star

export module star.text_painter;

export namespace Star {
using ::Star::FontMode;
using ::Star::font_mode_to_color;
using ::Star::TextPositioning;
using ::Star::TextPainter;
}  // namespace Star
