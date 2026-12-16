module;
import std;
import star.format;
import star.directives;
import star.string;
import star.map;
import star.font;
import star.renderer;
import star.hash;
import star.vector;
namespace Star {
class Root;

enum class GlyphDirectivePolicy : std::uint8_t { Default, Text };

class TextPainter;
class FontTextureGroup {
    using GlyphTime = std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;
public:
    // Build the complete case-insensitive registry before replacing the live set.
    class FontSet {
    public:
        [[nodiscard]] std::expected<void, StarException>
        insert_or_assign(String name, std::shared_ptr<Font> font);
    private:
        friend class FontTextureGroup;
        [[nodiscard]] std::expected<std::shared_ptr<Font>, StarException>
        find_(std::string_view name) const;
        CaseInsensitiveStringMap<std::shared_ptr<Font>> fonts_;
    };

    struct GlyphTexture {
        // Empty final bitmaps have an advance but no texture to draw.
        TexturePtr texture;
        bool colored = false;
        GlyphTime time{};
        Vec2F offset;
    };

    FontTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup);
    [[nodiscard]] std::expected<void, StarException> replace_fonts(FontSet&& fonts,
                                                                   String const& defaultName,
                                                                   String const& fallbackName,
                                                                   String const& emojiName);
    [[nodiscard]] std::expected<void, StarException> select_font(String const& name);
    [[nodiscard]] std::expected<unsigned, StarException> glyph_width(String::Char c,
                                                                     unsigned size) const;
    [[nodiscard]] std::expected<std::reference_wrapper<GlyphTexture const>, StarException>
    glyph_texture(String::Char c, unsigned size,
                  std::optional<std::reference_wrapper<Directives const>> directives = {},
                  GlyphDirectivePolicy policy = GlyphDirectivePolicy::Default) &;

    // Removes glyphs that haven't been used in more than the given timeout in
    // milliseconds (configuration units).
    void cleanup(std::int64_t timeout);
private:
    friend class TextPainter;
    struct GlyphLookup {
        Font& font;
        Directives const& directives;
        String::Char c;
        unsigned size;
        GlyphDirectivePolicy policy;
        std::uint8_t alphaThreshold;
    };
    struct GlyphKey {
        // The registry owns every face, and glyphs are cleared before it is replaced.
        std::reference_wrapper<Font> font;
        Directives directives;
        String::Char c;
        unsigned size;
        GlyphDirectivePolicy policy;
        std::uint8_t alphaThreshold;
        operator GlyphLookup() const {
            return {font.get(), directives, c, size, policy, alphaThreshold};
        }
    };
    struct GlyphHash {
        using is_transparent = void;
        std::size_t operator()(GlyphLookup key) const {
            return hash_of(key.c, key.size, key.directives.hash(), key.policy, key.alphaThreshold,
                           std::addressof(key.font));
        }
    };
    struct GlyphEqual {
        using is_transparent = void;
        bool operator()(GlyphLookup lhs, GlyphLookup rhs) const {
            return lhs.c == rhs.c && lhs.size == rhs.size && lhs.policy == rhs.policy &&
                   lhs.alphaThreshold == rhs.alphaThreshold &&
                   std::addressof(lhs.font) == std::addressof(rhs.font) &&
                   lhs.directives.equals(rhs.directives);
        }
    };
    [[nodiscard]] std::expected<std::shared_ptr<Font>, StarException>
    named_font_(std::string_view name) const;
    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<Font> const>, StarException>
    resolve_font_(std::shared_ptr<Font> const& active, String::Char c) const;
    [[nodiscard]] std::expected<unsigned, StarException>
    glyph_width_(std::shared_ptr<Font> const& active, String::Char c, unsigned size) const;
    [[nodiscard]] std::expected<std::reference_wrapper<GlyphTexture const>, StarException>
    glyph_texture_(std::shared_ptr<Font> const& font, String::Char c, unsigned size,
                   std::optional<std::reference_wrapper<Directives const>> directives,
                   GlyphDirectivePolicy policy);
    [[nodiscard]] std::expected<std::reference_wrapper<GlyphTexture const>, StarException>
    rasterize_glyph_(GlyphLookup const& lookup);
    [[nodiscard]] std::expected<void, StarException> apply_glyph_directives_(GlyphKey const& key,
                                                                             RenderedGlyph& glyph);

    void begin_batch_() noexcept {
        batching_ = true;
    }
    void end_batch_() noexcept {
        batchTime_.reset();
        batching_ = false;
    }
    GlyphTime glyph_time_(bool refresh);

    Root& root_;
    FontSet fonts_;
    String fontName_;
    std::shared_ptr<Font> activeFont_;
    std::shared_ptr<Font> defaultFont_;
    std::shared_ptr<Font> fallbackFont_;
    std::shared_ptr<Font> emojiFont_;
    std::shared_ptr<TextureGroup> textureGroup_;
    struct GlyphEntry : GlyphTexture {
        std::uint64_t bytes = 0;
        std::uint64_t access = 0;
    };
    TextureCacheUsage usage_;
    HashMap<GlyphKey, GlyphEntry, GlyphHash, GlyphEqual> glyphs_;
    std::uint64_t access_ = 0;
    GlyphTime oldest_ = GlyphTime::max();
    std::optional<GlyphTime> batchTime_;
    bool batching_ = false;
};

}  // namespace Star

export module star.font_texture_group;

export namespace Star {
using ::Star::FontTextureGroup;
using ::Star::GlyphDirectivePolicy;
}  // namespace Star
