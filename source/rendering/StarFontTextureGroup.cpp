import std;
import star.format;
import star.string;
import star.font;
import star.image;
import star.ref_ptr;
import star.renderer;
import star.resource_budget;
import star.image_processing;
import star.image_operation_budget;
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

constexpr bool is_emoji_candidate(String::Char c) {
    if (c < 0x20D0)
        return false;
    return c <= 0x20FF ||                     // Combining marks for symbols
           (c >= 0x238C && c <= 0x2454) ||    // Miscellaneous items
           (c >= 0x2600 && c <= 0x27BF) ||    // Miscellaneous symbols and dingbats
           (c >= 0xFE00 && c <= 0xFE0F) ||    // Variation selectors
           (c >= 0x1F018 && c <= 0x1F270) ||  // Includes regional flags
           (c >= 0x1F300 && c <= 0x1F64F) ||  // Pictographs and emoticons
           (c >= 0x1F680 && c <= 0x1F6FF) ||  // Transport and map
           (c >= 0x1F900 && c <= 0x1F9FF);    // Supplemental symbols and pictographs
}

std::expected<void, StarException> process_glyph_operation(ImageOperationBudget& budget,
                                                           ImageOperation const& operation,
                                                           Image& image,
                                                           GlyphDirectivePolicy policy) {
    if (policy == GlyphDirectivePolicy::Text &&
        std::holds_alternative<BorderImageOperation>(operation)) {
        auto border = std::get<BorderImageOperation>(operation);
        border.includeTransparent = true;
        return budget.apply(border, image);
    }
    return budget.apply(operation, image);
}
}  // namespace

FontTextureGroup::FontTextureGroup(Root& root, std::shared_ptr<TextureGroup> textureGroup)
    : root_(root),
      textureGroup_(std::move(textureGroup)),
      usage_(root.resource_ledger(), TextureCacheUsage::Kind::Glyph) {}

FontTextureGroup::GlyphTime FontTextureGroup::glyph_time_(bool refresh) {
    if (!refresh && batchTime_)
        return *batchTime_;
    auto now = glyph_time();
    if (batching_)
        batchTime_ = now;
    return now;
}

void FontTextureGroup::cleanup(std::int64_t timeout) {
    auto publish = make_scope_exit([&] { usage_.publish(); });
    if (glyphs_.empty())
        return;
    auto const& budget = root_.resource_budget();
    auto allowance = usage_.allowance(budget);
    auto now = glyph_time();
    auto age = std::chrono::milliseconds(timeout);
    // Hits only advance timestamps, so the previous minimum remains a lower bound.
    if (budget.glyphBytes && now - oldest_ <= age && usage_.bytes() <= allowance)
        return;

    oldest_ = GlyphTime::max();
    Star::erase_if(glyphs_, [&](auto const& entry) {
        if (!allowance || now - entry.second.time > age) {
            usage_.evict(entry.second.bytes);
            return true;
        }
        oldest_ = std::min(oldest_, entry.second.time);
        return false;
    });
    if (usage_.bytes() <= allowance)
        return;

    // Timestamps are shared by an entire batch. Resolve recency within a batch
    // without allocating list nodes or maintaining a second index on every hit.
    std::vector<std::reference_wrapper<GlyphEntry const>> entries;
    entries.reserve(glyphs_.size());
    for (auto const& [key, entry] : glyphs_)
        entries.push_back(std::cref(entry));
    std::ranges::sort(entries, {}, &GlyphEntry::access);
    auto remaining = usage_.bytes();
    std::uint64_t cutoff = 0;
    for (GlyphEntry const& entry : entries) {
        remaining -= entry.bytes;
        cutoff = entry.access;
        if (remaining <= allowance)
            break;
    }
    Star::erase_if(glyphs_, [&](auto const& entry) {
        if (entry.second.access > cutoff)
            return false;
        usage_.evict(entry.second.bytes);
        return true;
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
        return found;
    if (*found)
        return found;
    return defaultFont_;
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
    usage_.clear();
    oldest_ = GlyphTime::max();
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
    if (source.empty())
        policy = GlyphDirectivePolicy::Default;
    GlyphLookup lookup{*font, source, c, std::max(1u, size), policy, font->alpha_threshold()};
    if (auto cached = glyphs_.find_ref(lookup)) {
        usage_.hit();
        cached->get().time = glyph_time_(false);
        cached->get().access = ++access_;
        return std::cref(cached->get());
    }
    usage_.miss();
    return rasterize_glyph_(lookup);
}

std::expected<std::reference_wrapper<FontTextureGroup::GlyphTexture const>, StarException>
FontTextureGroup::rasterize_glyph_(GlyphLookup const& lookup) {
    if (auto pixelSize = lookup.font.set_pixel_size(lookup.size); !pixelSize)
        return std::unexpected(std::move(pixelSize.error()));
    auto rendered = lookup.font.render(lookup.c);
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));

    GlyphKey key{lookup.font, lookup.directives, lookup.c,
                 lookup.size, lookup.policy,     lookup.alphaThreshold};
    auto& image = rendered->image;
    GlyphEntry glyphTexture;
    if (!key.directives.empty()) {
        Vec2F preSize(image.size());
        if (auto applied = apply_glyph_directives_(key, *rendered); !applied)
            return std::unexpected(std::move(applied.error()));
        glyphTexture.offset = (preSize - Vec2F(image.size())) / 2;
    }
    glyphTexture.colored = rendered->colored;
    glyphTexture.offset += Vec2F(rendered->offset);
    if (!image.span().empty()) {
        glyphTexture.bytes = texture_payload_bytes(image);
        auto texture = textureGroup_->create_owned(std::move(image));
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        glyphTexture.texture = std::move(*texture);
    }
    // Rasterization and upload can outlast the previous batch timestamp.
    glyphTexture.time = glyph_time_(true);
    oldest_ = std::min(oldest_, glyphTexture.time);
    glyphTexture.access = ++access_;
    auto [entry, inserted] = glyphs_.try_emplace(std::move(key), std::move(glyphTexture));
    if (inserted)
        usage_.retain(entry->second.bytes);
    return std::cref(entry->second);
}

std::expected<void, StarException> FontTextureGroup::apply_glyph_directives_(GlyphKey const& key,
                                                                             RenderedGlyph& glyph) {
    auto const& directives = key.directives;
    bool broken = false;
    ImageOperationBudget budget(ImageOperationBudget::Target::Glyph);
    for (auto const& entry : directives.entries()) {
        auto const& operation = directives.entry_operation(entry);
        if (std::holds_alternative<ErrorImageOperation>(operation)) {
            auto const& error = std::get<ErrorImageOperation>(operation);
            if (auto reported =
                    directives.report_error(entry,
                                            [&]() -> std::expected<void, StarException> {
                                                return root_.logger()
                                                    .error("Error in parsed font directives: {}",
                                                           error.cause.what());
                                            });
                !reported)
                return reported;
            broken = true;
            continue;
        }
        auto processed = process_glyph_operation(budget, operation, glyph.image, key.policy);
        if (budget.exhausted())
            break;  // Keep the safe prefix; later operations assume the skipped geometry.
        if (!processed) {
            broken = true;
            auto character = String::create(key.c);
            if (!character)
                return std::unexpected(std::move(character.error()));
            if (auto logged =
                    root_.logger().error("Exception processing font directives for {}px '{}': {}",
                                         key.size, *character, processed.error().what());
                !logged)
                return logged;
        }
    }
    if (broken) {
        glyph.colored = true;
        glyph.image.for_each_pixel([](unsigned x, unsigned y, Vec4B& pixel) {
            pixel = ((x + y) % 2 == 0) ? Vec4B(255, 0, 255, pixel[3]) : Vec4B(0, 0, 0, pixel[3]);
        });
    }
    return {};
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
    if (is_emoji_candidate(c)) {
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
