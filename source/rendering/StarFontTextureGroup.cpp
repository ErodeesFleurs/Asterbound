import std;
import star.format;
import star.string;
import star.font;
import star.image;
import star.ref_ptr;
import star.renderer;
import star.image_processing;
import star.directives;
import star.font_texture_group;
import star.logging;
import star.root;

import star.vector;
import star.algorithm;
namespace Star {
namespace {
auto glyph_time() {
    return std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
}
}  // namespace

FontTextureGroup::FontTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup)
    : root_(root),
      textureGroup_(std::move(textureGroup)) {}

void FontTextureGroup::cleanup(std::int64_t timeout) {
    auto now = glyph_time();
    auto age = std::chrono::milliseconds(timeout);
    Star::erase_if(glyphs_, [&](decltype(glyphs_)::value_type const& entry) {
        return now - entry.second.time > age;
    });
}

std::expected<void, StarException>
FontTextureGroup::FontSet::insert_or_assign(String name, std::shared_ptr<Font> font) {
    if (!font)
        return std::unexpected(FontException("Cannot register an empty font"));
    auto key = CaseInsensitiveString::create(std::move(name));
    if (!key)
        return std::unexpected(std::move(key.error()));
    fonts_.insert_or_assign(std::move(*key), std::move(font));
    return {};
}

std::expected<std::shared_ptr<Font>, StarException>
FontTextureGroup::FontSet::find_(std::string_view name) const {
    auto key = CaseInsensitiveStringView::create(name);
    if (!key)
        return std::unexpected(std::move(key.error()));
    return fonts_.value(*key);
}

std::expected<std::shared_ptr<Font>, StarException>
FontTextureGroup::named_font_(std::string_view name) const {
    if (name.empty())
        return defaultFont_;
    auto found = fonts_.find_(name);
    if (!found)
        return std::unexpected(std::move(found.error()));
    return *found ? std::move(*found) : defaultFont_;
}

std::expected<void, StarException> FontTextureGroup::select_font(String const& name) {
    if (name != fontName_) {
        auto selected = named_font_(name.utf8());
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        activeFont_ = std::move(*selected);
        fontName_ = name;
    }
    return {};
}

std::expected<void, StarException> FontTextureGroup::replace_fonts(FontSet&& fonts,
                                                                   String const& defaultName,
                                                                   String const& fallbackName,
                                                                   String const& emojiName) {
    auto defaultFont = fonts.find_(defaultName.utf8());
    if (!defaultFont)
        return std::unexpected(std::move(defaultFont.error()));
    if (!*defaultFont)
        return std::unexpected(FontException::format("Default font '{}' not found", defaultName));
    auto fallbackFont = fonts.find_(fallbackName.utf8());
    if (!fallbackFont)
        return std::unexpected(std::move(fallbackFont.error()));
    auto emojiFont = fonts.find_(emojiName.utf8());
    if (!emojiFont)
        return std::unexpected(std::move(emojiFont.error()));
    auto selected = fontName_.empty() ? defaultFont : fonts.find_(fontName_.utf8());
    if (!selected)
        return std::unexpected(std::move(selected.error()));

    // Missing named selections use this generation's default. Missing fallback
    // and emoji fonts are never inherited from the previous registry.
    glyphs_.clear();
    fonts_ = std::move(fonts);
    activeFont_ = *selected ? std::move(*selected) : *defaultFont;
    defaultFont_ = std::move(*defaultFont);
    fallbackFont_ = std::move(*fallbackFont);
    emojiFont_ = std::move(*emojiFont);
    return {};
}

std::expected<std::reference_wrapper<FontTextureGroup::GlyphTexture const>, StarException>
FontTextureGroup::glyph_texture(String::Char c, unsigned size,
                                std::optional<std::reference_wrapper<Directives const>> directives,
                                GlyphDirectivePolicy policy) & {
    auto font = resolve_font_(activeFont_, c);
    if (!font)
        return std::unexpected(std::move(font.error()));
    return glyph_texture_(font->get(), c, size, directives, policy);
}

std::expected<std::reference_wrapper<FontTextureGroup::GlyphTexture const>, StarException>
FontTextureGroup::glyph_texture_(
    std::shared_ptr<Font> const& font, String::Char c, unsigned size,
    std::optional<std::reference_wrapper<Directives const>> processingDirectives,
    GlyphDirectivePolicy policy) {
    static Directives const empty;
    auto const& source =
        font != emojiFont_ && processingDirectives ? processingDirectives->get() : empty;
    bool applyDirectives = !source.empty();
    if (!applyDirectives)
        policy = GlyphDirectivePolicy::Default;
    GlyphLookup lookup{c, size, source, policy, font};
    if (auto cached = glyphs_.find_ref(lookup)) {
        cached->get().time = glyph_time();
        return std::cref(cached->get());
    }

    auto pixelSize = font->set_pixel_size(size);
    if (!pixelSize)
        return std::unexpected(std::move(pixelSize.error()));
    auto rendered = font->render(c);
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));
    auto& image = rendered->image;
    GlyphTexture glyphTexture;
    GlyphKey key{c, size, source, policy, font};
    if (applyDirectives) {
        auto const& directives = key.directives;
        Vec2F preSize(image.size());
        bool broken = false;
        for (auto const& entry : directives.entries()) {
            auto const& operation = directives.entry_operation(entry);
            if (std::holds_alternative<ErrorImageOperation>(operation)) {
                auto const& error = std::get<ErrorImageOperation>(operation);
                auto reported =
                    directives.report_error(entry, [&]() -> std::expected<void, StarException> {
                        return root_.logger().error("Error in parsed font directives: {}",
                                                    error.cause.what());
                    });
                if (!reported)
                    return std::unexpected(std::move(reported.error()));
                broken = true;
            } else {
                auto processed = [&]() -> std::expected<void, StarException> {
                    if (policy == GlyphDirectivePolicy::Text &&
                        std::holds_alternative<BorderImageOperation>(operation)) {
                        ImageOperation textOperation = std::get<BorderImageOperation>(operation);
                        std::get<BorderImageOperation>(textOperation).includeTransparent = true;
                        return process_image_operation(textOperation, image);
                    }
                    return process_image_operation(operation, image);
                }();
                if (!processed) {
                    broken = true;
                    auto character = String::create(c);
                    if (!character)
                        return std::unexpected(std::move(character.error()));
                    auto logged =
                        root_.logger()
                            .error("Exception processing font directives for {}px '{}': {}", size,
                                   *character, processed.error().what());
                    if (!logged)
                        return std::unexpected(std::move(logged.error()));
                }
            }
        }
        if (broken) {
            glyphTexture.colored = true;
            image.for_each_pixel([](unsigned x, unsigned y, Vec4B& pixel) {
                pixel =
                    ((x + y) % 2 == 0) ? Vec4B(255, 0, 255, pixel[3]) : Vec4B(0, 0, 0, pixel[3]);
            });
        }
        glyphTexture.offset = (preSize - Vec2F(image.size())) / 2;
    }
    glyphTexture.colored |= rendered->colored;
    glyphTexture.offset += Vec2F(rendered->offset);
    auto texture = textureGroup_->create(image);
    if (!texture)
        return std::unexpected(std::move(texture.error()));
    glyphTexture.texture = std::move(*texture);
    glyphTexture.time = glyph_time();
    auto entry = glyphs_.try_emplace(std::move(key), std::move(glyphTexture)).first;
    return std::cref(entry->second);
}

std::expected<unsigned, StarException> FontTextureGroup::glyph_width(String::Char c,
                                                                     unsigned size) const {
    return glyph_width_(activeFont_, c, size);
}

std::expected<unsigned, StarException>
FontTextureGroup::glyph_width_(std::shared_ptr<Font> const& active, String::Char c,
                               unsigned size) const {
    auto font = resolve_font_(active, c);
    if (!font)
        return std::unexpected(std::move(font.error()));
    return font->get()->width(c, size);
}

std::expected<std::reference_wrapper<std::shared_ptr<Font> const>, StarException>
FontTextureGroup::resolve_font_(std::shared_ptr<Font> const& active, String::Char c) const {
    if (!active)
        return std::unexpected(FontException("No default font is configured"));
    if (((c >= 0x1F600 && c <= 0x1F64F) ||  // Emoticons
         (c >= 0x1F300 && c <= 0x1F5FF) ||  // Misc Symbols and Pictographs
         (c >= 0x1F680 && c <= 0x1F6FF) ||  // Transport and Map
         (c >= 0x1F1E6 && c <= 0x1F1FF) ||  // Regional country flags
         (c >= 0x2600 && c <= 0x26FF) ||    // Misc symbols 9728 - 9983
         (c >= 0x2700 && c <= 0x27BF) ||    // Dingbats
         (c >= 0xFE00 && c <= 0xFE0F) ||    // Variation Selectors
         (c >= 0x1F900 && c <= 0x1F9FF) ||  // Supplemental Symbols and Pictographs
         (c >= 0x1F018 && c <= 0x1F270) ||  // Various asian characters
         (c >= 9100 && c <= 9300) ||        // Misc items
         (c >= 8400 && c <= 8447))) {       // Combining Diacritical Marks for Symbols
        if (!emojiFont_)
            return std::unexpected(FontException("No emoji font is configured"));
        if (emojiFont_->exists(c))
            return std::cref(emojiFont_);
        if (active == emojiFont_)
            return std::cref(fallbackFont_ ? fallbackFont_ : active);
    }
    if (!fallbackFont_ || active == fallbackFont_ || active->exists(c))
        return std::cref(active);
    return std::cref(fallbackFont_);
}

}  // namespace Star
