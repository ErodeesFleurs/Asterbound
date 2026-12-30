import std;
import star.algorithm;
import star.format;
import star.unicode;
import star.optional;
import star.memory;
import star.json;
import star.json_codec;
import star.json_schema;
import star.json_extra;
import star.color;
import star.font;
import star.list;
import star.small_vector;
import star.rect;
import star.string_view;
import star.directives;
import star.bi_map;
import star.asset_path;
import star.ref_ptr;
import star.content_runtime;
import star.string;
import star.vector;
import star.text;

import star.renderer;
import star.font_texture_group;
import star.anchor_types;
import star.assets;
import star.root;
import star.text_painter;

import star.math_common;
namespace Star {
namespace {
using namespace json_fields;

constexpr auto TEXT_LIMIT = converted(
    [](Json const& value) {
        return value.as<std::uint64_t>().transform([](auto n) { return static_cast<unsigned>(n); });
    },
    [](unsigned n) { return Json(n); });
constexpr auto POSITIONING =
    json_schema(defaulted("position", &TextPositioning::pos),
                defaulted("horizontalAnchor", &TextPositioning::hAnchor,
                          HorizontalAnchor::LeftAnchor, enum_codec<HORIZONTAL_ANCHOR_NAMES>()),
                defaulted("verticalAnchor", &TextPositioning::vAnchor, VerticalAnchor::TopAnchor,
                          enum_codec<VERTICAL_ANCHOR_NAMES>()),
                optional("wrapWidth", &TextPositioning::wrapWidth, TEXT_LIMIT),
                optional_omit("charLimit", &TextPositioning::charLimit, TEXT_LIMIT));

std::string_view next_command(std::string_view& remaining) {
    auto const comma = remaining.find(',');
    auto const command = remaining.substr(0, comma);
    remaining.remove_prefix(command.size() + (comma != std::string_view::npos));
    return command;
}
}  // namespace

std::expected<void, StarException>
TextPainter::apply_measurement_commands_(MeasurementFonts& fonts,
                                         std::string_view remaining) const {
    while (!remaining.empty()) {
        auto command = next_command(remaining);
        if (command == "reset") {
            fonts.current = fonts.saved;
        } else if (command == "set") {
            fonts.saved = fonts.current;
        } else if (command.starts_with("font=")) {
            auto selected = fontTextureGroup_.named_font_(command.substr(5));
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            fonts.current = std::move(*selected);
        }
    }
    return {};
}

TextPositioning::TextPositioning() : TextPositioning(Vec2F()) {}

TextPositioning::TextPositioning(Vec2F pos, HorizontalAnchor hAnchor, VerticalAnchor vAnchor,
                                 std::optional<unsigned> wrapWidth,
                                 std::optional<unsigned> charLimit)
    : pos(pos),
      hAnchor(hAnchor),
      vAnchor(vAnchor),
      wrapWidth(wrapWidth),
      charLimit(charLimit) {}

std::expected<TextPositioning, StarException> TextPositioning::create(Json const& v) {
    TextPositioning result;
    if (auto read = POSITIONING.read_into(v, result); !read)
        return std::unexpected(std::move(read.error()));
    return result;
}

std::expected<Json, StarException> TextPositioning::to_json() const {
    return POSITIONING.encode(*this);
}

TextPositioning TextPositioning::translated(Vec2F translation) const {
    return {pos + translation, hAnchor, vAnchor, wrapWidth, charLimit};
}

TextPainter::TextPainter(ConstructionKey, Root& root, std::shared_ptr<Renderer> renderer,
                         std::shared_ptr<TextureGroup> textureGroup)
    : content_(root.content()),
      renderer_(std::move(renderer)),
      fontTextureGroup_(root, std::move(textureGroup)) {}

std::expected<std::shared_ptr<TextPainter>, StarException>
TextPainter::create(Root& root, std::shared_ptr<Renderer> renderer,
                    std::shared_ptr<TextureGroup> textureGroup) {
    auto painter = std::make_shared<TextPainter>(ConstructionKey{}, root, std::move(renderer),
                                                 std::move(textureGroup));
    if (auto loaded = painter->reload_fonts(); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return painter;
}

template <typename Draw>
std::expected<RectF, StarException> TextPainter::render_batch_(Draw&& draw) {
    // Creating a cold texture can move the renderer's immediate list into a
    // threaded command. Keep even unlayered glyphs local until the draw succeeds.
    bool committed = false;
    fontTextureGroup_.begin_batch_();
    auto finish = make_scope_exit([&] {
        fontTextureGroup_.end_batch_();
        if (!committed) {
            directPrimitives_.clear();
            shadowPrimitives_.clear();
            backPrimitives_.clear();
            frontPrimitives_.clear();
        }
    });
    auto bounds = draw();
    if (bounds) {
        render_primitives_();
        committed = true;
    }
    return bounds;
}

std::expected<RectF, StarException> TextPainter::render_text(StringView s,
                                                             TextPositioning const& position) {
    return render_batch_([&] {
        auto charLimit = position.charLimit;
        return do_render_text_(s, position, true, optional_ref(charLimit));
    });
}

std::expected<RectF, StarException> TextPainter::render_line(StringView s,
                                                             TextPositioning const& position) {
    auto charLimit = position.charLimit;
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return render_batch_([&] {
        if (s.utf8().find_first_of("^\x1b") == std::string_view::npos)
            return do_render_line_(s, position, {}, optional_ref(charLimit));
        auto current = renderSettings_;
        auto saved = savedRenderSettings_;
        auto result = do_render_line_(s, position, {}, optional_ref(charLimit));
        if (!result) {
            renderSettings_ = std::move(current);
            savedRenderSettings_ = std::move(saved);
            if (auto restored = fontTextureGroup_.select_font(renderSettings_.font); !restored)
                return decltype(result)(
                    std::unexpected(restored.error().with_context(result.error().what())));
        }
        return result;
    });
}

std::expected<RectF, StarException> TextPainter::render_glyph(String::Char c,
                                                              TextPositioning const& position) {
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return render_batch_(
        [&] { return do_render_glyph_(c, position, true, fontTextureGroup_.activeFont_); });
}

std::expected<RectF, StarException>
TextPainter::determine_text_size(StringView s, TextPositioning const& position) {
    auto charLimit = position.charLimit;
    return do_render_text_(s, position, false, optional_ref(charLimit));
}

std::expected<RectF, StarException>
TextPainter::determine_line_size(StringView s, TextPositioning const& position) {
    auto charLimit = position.charLimit;
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    auto saved = fontTextureGroup_.named_font_(savedRenderSettings_.font.utf8());
    if (!saved)
        return std::unexpected(std::move(saved.error()));
    MeasurementFonts fonts{fontTextureGroup_.activeFont_, std::move(*saved)};
    return do_render_line_(s, position, std::ref(fonts), optional_ref(charLimit));
}

std::expected<RectF, StarException>
TextPainter::determine_glyph_size(String::Char c, TextPositioning const& position) {
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return do_render_glyph_(c, position, false, fontTextureGroup_.activeFont_);
}

std::expected<int, StarException> TextPainter::glyph_width(String::Char c) {
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    if (c == '\r' || c == '\n' || c == '\v')
        return 0;
    auto width = fontTextureGroup_.glyph_width(c, renderSettings_.fontSize);
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (!std::in_range<int>(*width))
        return std::unexpected(StarException("Glyph width out of range"));
    return static_cast<int>(*width);
}

std::expected<int, StarException> TextPainter::string_width(StringView s, unsigned charLimit) {
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    auto const& active = fontTextureGroup_.activeFont_;
    return string_width_(s, charLimit, {active, active});
}

std::expected<int, StarException> TextPainter::string_width_(StringView s, unsigned charLimit,
                                                             MeasurementFonts fonts) const {
    if (s.empty())
        return 0;
    auto commandsCallback = [&](StringView commands) -> std::expected<bool, StarException> {
        if (auto changed = apply_measurement_commands_(fonts, commands.utf8()); !changed)
            return std::unexpected(std::move(changed.error()));
        return true;
    };
    int width = 0;
    auto textCallback = [&](StringView text) -> std::expected<bool, StarException> {
        Utf8Cursor cursor(text.utf8());
        while (!cursor.at_end()) {
            auto character = cursor.read();
            if (!character)
                return std::unexpected(std::move(character.error()));
            if (*character != '\r' && *character != '\n' && *character != '\v') {
                auto advance = fontTextureGroup_.glyph_width_(fonts.current, *character,
                                                              renderSettings_.fontSize);
                if (!advance)
                    return std::unexpected(std::move(advance.error()));
                if (std::cmp_greater(*advance, std::numeric_limits<int>::max() - width))
                    return std::unexpected(StarException("Text width out of range"));
                width += static_cast<int>(*advance);
                if (charLimit && --charLimit == 0)
                    return false;
            }
            if (auto advanced = cursor.advance(); !advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return true;
    };
    if (auto processed = text::process_text(s, textCallback, commandsCallback); !processed)
        return std::unexpected(std::move(processed.error()));
    return width;
}

template <typename Visit>
std::expected<bool, StarException>
TextPainter::split_lines_(StringView text,
                          std::optional<std::reference_wrapper<unsigned>> wrapWidth, Visit&& visit,
                          LayoutTarget target) {
    auto const& active = fontTextureGroup_.activeFont_;
    MeasurementFonts fonts{active, active};
    auto bytes = text.utf8();
    std::size_t start = 0, glyphs = 0;
    unsigned width = 0;
    struct Separator {
        std::size_t offset, glyphs;
        unsigned before, after;
    };
    std::optional<Separator> separator;

    auto emit = [&](std::size_t end, std::size_t count, unsigned pixels) {
        // At a soft break, glyphs includes the separator and the pending suffix.
        auto first = target ? target->get().glyphs.size() - glyphs : 0;
        return visit(LayoutLine{start, end - start, first, {count, pixels}});
    };
    auto commands = [&](StringView part) -> std::expected<bool, StarException> {
        if (auto applied = apply_measurement_commands_(fonts, part.utf8()); !applied)
            return std::unexpected(std::move(applied.error()));
        if (target) {
            auto& layout = target->get();
            auto remaining = part.utf8();
            while (!remaining.empty()) {
                auto token = next_command(remaining);
                auto offset = static_cast<std::size_t>(token.data() - bytes.data());
                layout.commands.push_back({offset, token.size(), layout.glyphs.size(), {}});
            }
        }
        return true;
    };
    auto characters = [&](StringView part) -> std::expected<bool, StarException> {
        std::size_t base = part.utf8().data() - bytes.data();
        Utf8Cursor cursor(part.utf8());
        while (!cursor.at_end()) {
            auto offset = base + cursor.offset();
            auto decoded = cursor.read();
            if (!decoded)
                return std::unexpected(std::move(decoded.error()));
            if (auto advanced = cursor.advance(); !advanced)
                return std::unexpected(std::move(advanced.error()));
            auto c = *decoded;
            if (c == '\r')
                continue;
            if (c == '\n' || c == '\v') {
                auto end = offset;
                if (end > start && bytes[end - 1] == '\r')
                    --end;
                auto more = emit(end, glyphs, width);
                if (!more || !*more)
                    return more;
                start = offset + 1;
                glyphs = width = 0;
                separator.reset();
                continue;
            }

            auto advance =
                fontTextureGroup_.glyph_width_(fonts.current, c, renderSettings_.fontSize);
            if (!advance)
                return std::unexpected(std::move(advance.error()));
            std::uint64_t next = std::uint64_t(width) + *advance;
            bool space = c == ' ' || c == '\t';
            if (wrapWidth && glyphs && next > wrapWidth->get()) {
                if (!space && separator) {
                    auto more = emit(separator->offset, separator->glyphs - 1, separator->before);
                    if (!more || !*more)
                        return more;
                    start = separator->offset + 1;
                    glyphs -= separator->glyphs;
                    width -= separator->after;
                    next -= separator->after;
                    separator.reset();
                }
                // The suffix can still overflow, or the visitor may have changed
                // the limit. A lone oversized glyph always gets its own line.
                if (glyphs && next > wrapWidth->get()) {
                    auto more = emit(offset, glyphs, width);
                    if (!more || !*more)
                        return more;
                    separator.reset();
                    glyphs = width = 0;
                    start = offset + (space ? 1 : 0);
                    if (space)
                        continue;
                    next = *advance;
                }
            }
            if (!std::in_range<int>(next))
                return std::unexpected(StarException("Text line width out of range"));
            if (wrapWidth && space && glyphs)
                separator = Separator{offset, glyphs + 1, width, static_cast<unsigned>(next)};
            if (target) {
                auto& layout = target->get();
                // Unsigned differences stay exact within each range-checked line.
                auto end = layout.prefix(layout.glyphs.size()) + static_cast<unsigned>(*advance);
                layout.glyphs.push_back({c, end});
            }
            ++glyphs;
            width = static_cast<unsigned>(next);
        }
        return true;
    };
    auto split = text::process_text(text, characters, commands);
    if (!split || !*split || start == bytes.size())
        return split;
    return emit(bytes.size(), glyphs, width);
}

std::expected<bool, StarException>
TextPainter::process_wrap_text(StringView text,
                               std::optional<std::reference_wrapper<unsigned>> wrapWidth,
                               WrapTextCallback textFunc) {
    if (!textFunc)
        return std::unexpected(StarException("Cannot wrap text with an empty callback"));
    auto binding = content_.pin();
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    std::size_t index = 0;
    auto visit = [&](LayoutLine const& line) -> std::expected<bool, StarException> {
        if (!std::in_range<unsigned>(index))
            return std::unexpected(StarException("Text line index out of range"));
        return textFunc(StringView(text.utf8().substr(line.offset, line.length)),
                        static_cast<unsigned>(index++));
    };
    return split_lines_(text, wrapWidth, visit, {});
}

std::expected<std::reference_wrapper<TextPainter::TextLayout>, StarException>
TextPainter::layout_lines_(StringView text, TextPositioning const& position,
                           std::optional<TextLayout>& transient) {
    // Short labels alternate every frame. Bound both the slot count and the
    // input per slot; keep long dialogue separate from ordinary paragraphs.
    constexpr std::size_t MAX_CACHED_BYTES = 16uz * 1024;
    auto bytes = text.utf8();
    auto const& font = fontTextureGroup_.activeFont_;
    auto select = [&]() -> CachedLayout& {
        if (bytes.size() > 512)
            return position.charLimit ? revealLayout_ : fullLayout_;
        auto index = std::hash<std::string_view>{}(bytes) ^ renderSettings_.fontSize ^
                     position.wrapWidth.value_or(0);
        auto& slot = shortLayouts_[index % shortLayouts_.size()];
        if (!slot)
            slot = std::make_unique<CachedLayout>();
        return *slot;
    };
    auto& cache = select();
    if (cache.font == font && cache.fontSize == renderSettings_.fontSize &&
        cache.wrapWidth == position.wrapWidth && cache.text == bytes)
        return std::ref(cache.layout);

    auto& layout = bytes.size() > MAX_CACHED_BYTES ? transient.emplace() : cache.layout;
    if (!transient) {
        cache.font.reset();
        layout.lines.clear();
        layout.glyphs.clear();
        layout.commands.clear();
    }

    auto wrapWidth = position.wrapWidth;
    auto collect = [&](LayoutLine const& line) -> std::expected<bool, StarException> {
        layout.lines.push_back(line);
        return true;
    };
    // Validate even undisplayed text and font commands before publishing the key.
    if (auto split = split_lines_(text, optional_ref(wrapWidth), collect, std::ref(layout)); !split)
        return std::unexpected(std::move(split.error()));
    if (!transient) {
        cache.text.assign(bytes);
        cache.font = font;
        cache.fontSize = renderSettings_.fontSize;
        cache.wrapWidth = position.wrapWidth;
    }
    return std::ref(layout);
}

std::expected<List<StringView>, StarException>
TextPainter::wrap_text_views(StringView s, std::optional<unsigned> wrapWidth) {
    List<StringView> views;
    if (auto wrapped = process_wrap_text(s, optional_ref(wrapWidth),
                                         [&](StringView line, unsigned) {
                                             views.push_back(line);
                                             return true;
                                         });
        !wrapped)
        return std::unexpected(std::move(wrapped.error()));
    return views;
}

std::expected<StringList, StarException> TextPainter::wrap_text(StringView s,
                                                                std::optional<unsigned> wrapWidth) {
    StringList result;
    if (auto wrapped = process_wrap_text(s, optional_ref(wrapWidth),
                                         [&](StringView line, unsigned) {
                                             result.emplace_back(line);
                                             return true;
                                         });
        !wrapped)
        return std::unexpected(std::move(wrapped.error()));
    // The owning API historically omits the last empty slice.
    if (!result.empty() && result.back().empty())
        result.pop_back();
    return result;
}

unsigned TextPainter::font_size() const {
    return renderSettings_.fontSize;
}

void TextPainter::set_font_size(unsigned size) {
    renderSettings_.fontSize = size;
}

void TextPainter::set_line_spacing(float lineSpacing) {
    renderSettings_.lineSpacing = lineSpacing;
}

void TextPainter::set_mode(FontMode mode) {
    renderSettings_.shadow = font_mode_to_color(mode).to_rgba();
}

void TextPainter::set_font_color(Vec4B color) {
    renderSettings_.color = color;
}

std::expected<void, StarException> TextPainter::set_processing_directives(StringView directives,
                                                                          bool back) {
    Directives& target = back ? renderSettings_.backDirectives : renderSettings_.directives;
    target = String(directives);
    return {};
}

std::expected<void, StarException> TextPainter::set_font(String const& font) {
    if (auto switched = fontTextureGroup_.select_font(font); !switched)
        return switched;
    renderSettings_.font = font;
    return {};
}

std::expected<std::reference_wrapper<TextStyle>, StarException>
TextPainter::set_text_style(TextStyle const& textStyle) {
    if (auto switched = fontTextureGroup_.select_font(textStyle.font); !switched)
        return std::unexpected(std::move(switched.error()));
    renderSettings_ = textStyle;
    return std::ref(renderSettings_);
}

std::expected<void, StarException> TextPainter::clear_text_style() {
    return set_text_style(defaultRenderSettings_).transform([](std::reference_wrapper<TextStyle>) {
    });
}

std::expected<void, StarException> TextPainter::refresh_fonts_() {
    if (fontPublication_ != content_.publication()) {
        if (auto reloaded = reload_fonts(); !reloaded)
            return reloaded;
    }
    // setTextStyle exposes mutable settings; honor subsequent direct font edits.
    return fontTextureGroup_.select_font(renderSettings_.font);
}

std::expected<std::uint64_t, StarException> TextPainter::font_revision() {
    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    return fontRevision_;
}

std::expected<void, StarException> TextPainter::reload_fonts() {
    auto content = content_.capture();
    auto assetsResult = content.get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto& assets = **assetsResult;
    FontTextureGroup::FontSet fonts;
    struct FontNames {
        String primary, fallback, emoji;
    } names;
    constexpr auto schema = json_read_schema(read_required("defaultFont", &FontNames::primary),
                                             read_required("fallbackFont", &FontNames::fallback),
                                             read_required("emojiFont", &FontNames::emoji));
    auto config = assets.read_json("/interface.config:font", [&](Json const& source) {
        return schema.read_into(source, names).transform([&] { return source; });
    });
    if (!config)
        return std::unexpected(std::move(config.error()));
    for (auto extension : std::array<std::string_view, 2>{"ttf", "woff2"}) {
        auto paths = assets.scan_extension(extension);
        if (!paths)
            return std::unexpected(std::move(paths.error()));
        for (auto const& key : paths->get()) {
            auto const& path = key.string();
            auto bytes = AssetPath::filename(path).utf8();
            if (auto dot = bytes.find_last_of('.'); dot != std::string::npos)
                bytes.resize(dot);
            String name(std::move(bytes));
            auto source = assets.font(path);
            if (!source)
                return std::unexpected(std::move(source.error()));
            auto font = (*source)->clone();
            if (!font)
                return std::unexpected(std::move(font.error()));
            auto options = config->opt(name);
            if (!options)
                return std::unexpected(std::move(options.error()));
            if (*options) {
                auto threshold = (**options).get<std::uint64_t>("alphaThreshold", 0);
                if (!threshold)
                    return std::unexpected(std::move(threshold.error()));
                if (!std::in_range<std::uint8_t>(*threshold))
                    return std::unexpected(
                        FontException::format("Font '{}' alphaThreshold must be between 0 and 255",
                                              name));
                (*font)->set_alpha_threshold(static_cast<std::uint8_t>(*threshold));
            }
            if (auto inserted = fonts.insert_or_assign(std::move(name), std::move(*font));
                !inserted)
                return inserted;
        }
    }
    auto replaced = fontTextureGroup_.replace_fonts(std::move(fonts), names.primary, names.fallback,
                                                    names.emoji);
    if (replaced) {
        static std::atomic<std::uint64_t> gNextFontRevision{1};
        fontRevision_ = gNextFontRevision.fetch_add(1, std::memory_order_relaxed);
        for (auto& slot : shortLayouts_)
            slot.reset();
        fullLayout_.font.reset();
        revealLayout_.font.reset();
        fontPublication_ = content.publication();
    }
    return replaced;
}

void TextPainter::cleanup(std::int64_t timeout) {
    fontTextureGroup_.cleanup(timeout);
}

std::expected<TextPainter::Command, StarException>
TextPainter::compile_command_(std::string_view command) {
    using Kind = Command::Kind;
    if (command == "reset")
        return Command{Kind::Reset, {}};
    if (command == "set")
        return Command{Kind::Set, {}};
    if (command == "noshadow")
        return Command{Kind::Shadow, Color::PALETTE_CLEAR};
    if (command == "shadow")
        return Command{Kind::Shadow, Color::PALETTE_BLACK};
    if (command.starts_with("font="))
        return Command{Kind::Font, String(command.substr(5))};
    if (command.starts_with("directives="))
        return Command{Kind::Front, Directives(command.substr(11))};
    if (command.starts_with("backdirectives="))
        return Command{Kind::Back, Directives(command.substr(15))};
    bool shadow = command.starts_with("shadow");
    if (shadow && !command.starts_with("shadow="))
        return Command{};
    auto color = Color::create(StringView(shadow ? command.substr(7) : command));
    if (!color) {
        if (color.error().is<JsonException>() || color.error().is<ColorException>())
            return Command{};
        return std::unexpected(std::move(color.error()));
    }
    return Command{shadow ? Kind::Shadow : Kind::Tint, *color};
}

std::expected<void, StarException> TextPainter::apply_command_(Command const& command) {
    using Kind = Command::Kind;
    switch (command.kind) {
        case Kind::Ignore:
            break;
        case Kind::Reset:
            return set_text_style(savedRenderSettings_)
                .transform([](std::reference_wrapper<TextStyle>) {});
        case Kind::Set:
            savedRenderSettings_ = renderSettings_;
            break;
        case Kind::Shadow:
            renderSettings_.shadow = std::get<Color>(command.value).to_rgba();
            break;
        case Kind::Font:
            return set_font(std::get<String>(command.value));
        case Kind::Front:
            renderSettings_.directives = std::get<Directives>(command.value);
            break;
        case Kind::Back:
            renderSettings_.backDirectives = std::get<Directives>(command.value);
            break;
        case Kind::Tint:
            {
                auto color = std::get<Color>(command.value);
                color.set_alpha_f(color.alpha_f() *
                                  static_cast<float>(savedRenderSettings_.color[3]) / 255);
                renderSettings_.color = color.to_rgba();
                break;
            }
    }
    return {};
}

std::expected<void, StarException> TextPainter::apply_commands(StringView unsplitCommands) {
    auto remaining = unsplitCommands.utf8();
    while (!remaining.empty()) {
        auto command = compile_command_(next_command(remaining));
        if (!command)
            return std::unexpected(std::move(command.error()));
        if (auto result = apply_command_(*command); !result)
            return result;
    }
    return {};
}

std::expected<RectF, StarException>
TextPainter::do_render_text_(StringView s, TextPositioning const& position, bool reallyRender,
                             std::optional<std::reference_wrapper<unsigned>> charLimit) {
    Vec2F pos = position.pos;
    if (s.empty())
        return RectF(pos, pos);

    if (auto ready = refresh_fonts_(); !ready)
        return std::unexpected(std::move(ready.error()));
    auto size = renderSettings_.fontSize;
    auto spacing = renderSettings_.lineSpacing;
    if (!std::in_range<int>(size) || !is_finite(spacing) || spacing < 0)
        return std::unexpected(StarException("Invalid text size or line spacing"));

    auto bytes = s.utf8();
    bool plain = !bytes.contains('^') && !bytes.contains('\x1b');
    auto layout = [&](MeasureOnly measure) -> std::expected<RectF, StarException> {
        // With a hidden suffix, splitting also validates the undisplayed bytes.
        if (plain && !position.wrapWidth && (!charLimit || charLimit->get() >= bytes.size()) &&
            !bytes.contains('\n') && !bytes.contains('\v'))
            return do_render_line_(s, position, measure, charLimit);

        std::optional<TextLayout> transient;
        auto split = layout_lines_(s, position, transient);
        if (!split)
            return std::unexpected(std::move(split.error()));
        auto const& lines = split->get().lines;
        std::size_t command = 0;
        float advance = 0;
        if (lines.size() > 1) {
            float const pixels = static_cast<float>(size);
            float height = static_cast<float>(lines.size() - 1) * spacing * pixels + pixels;
            if (!is_finite(height) || static_cast<double>(height) > std::numeric_limits<int>::max())
                return std::unexpected(StarException("Text height out of range"));
            int offset = static_cast<int>(height) - static_cast<int>(size);
            if (position.vAnchor == VerticalAnchor::BottomAnchor)
                pos[1] += static_cast<float>(offset);
            else if (position.vAnchor == VerticalAnchor::VMidAnchor) {
                auto const halfPixels = offset / 2;
                pos[1] += static_cast<float>(halfPixels);
            }
            advance = pixels * spacing;
        }

        RectF bounds(pos, pos);
        for (auto const& line : lines) {
            auto result = layout_line_(split->get(), line, bytes,
                                       {pos, position.hAnchor, position.vAnchor, {}, {}},
                                       reallyRender, command, charLimit);
            if (!result)
                return result;
            bounds.combine(*result);
            if (charLimit && !charLimit->get())
                break;
            pos[1] -= advance;
        }
        return bounds;
    };
    if (!reallyRender) {
        auto const& active = fontTextureGroup_.activeFont_;
        MeasurementFonts fonts{active, active};
        return layout(std::ref(fonts));
    }
    if (plain) {
        auto result = layout({});
        if (result)
            savedRenderSettings_ = renderSettings_;
        return result;
    }

    auto previous = std::move(savedRenderSettings_);
    TextStyle backup = savedRenderSettings_ = renderSettings_;
    auto result = layout({});
    renderSettings_ = std::move(backup);
    auto restored = fontTextureGroup_.select_font(renderSettings_.font);
    if (!result || !restored)
        savedRenderSettings_ = std::move(previous);
    if (!restored)
        return std::unexpected(result ? std::move(restored.error())
                                      : restored.error().with_context(result.error().what()));
    return result;
}

struct TextPainter::GlyphRun {
    TextPainter& painter;
    TextStyle const& style;
    bool hasShadow;
    bool hasBack;
    bool distinctFront;
    Vec4B shadow;

    explicit GlyphRun(TextPainter& owner)
        : painter(owner),
          style(owner.renderSettings_),
          hasShadow(style.shadow[3] > 0),
          hasBack(style.backDirectives),
          distinctFront(hasBack && !style.directives.equals(style.backDirectives)),
          shadow(style.shadow) {
        if (hasShadow) {
            // Truncate the byte product before applying the shadow curve.
            auto alphaByte = static_cast<std::uint8_t>(static_cast<float>(style.color[3]) *
                                                       byte_to_float(shadow[3]));
            float alpha = byte_to_float(alphaByte);
            shadow[3] = alphaByte == 255 ? alphaByte : float_to_byte(alpha * (1.5f - 0.5f * alpha));
        }
    }

    static float left(TextPositioning const& position, unsigned width) {
        if (position.hAnchor == HorizontalAnchor::RightAnchor)
            return position.pos[0] - static_cast<float>(width);
        if (position.hAnchor == HorizontalAnchor::HMidAnchor)
            return position.pos[0] - std::floor(static_cast<float>(width) / 2);
        return position.pos[0];
    }

    static float bottom(TextPositioning const& position, unsigned size) {
        if (position.vAnchor == VerticalAnchor::VMidAnchor)
            return position.pos[1] - std::floor(static_cast<float>(size) / 2);
        if (position.vAnchor == VerticalAnchor::TopAnchor)
            return position.pos[1] - static_cast<float>(size);
        return position.pos[1];
    }

    [[nodiscard]] std::expected<unsigned, StarException>
    draw(String::Char c, Vec2F pos, HorizontalAnchor anchor = HorizontalAnchor::LeftAnchor,
         std::optional<unsigned> advance = {}) const;
};

std::expected<RectF, StarException>
TextPainter::layout_line_(TextLayout& layout, LayoutLine const& line, std::string_view bytes,
                          TextPositioning const& position, bool draw, std::size_t& command,
                          std::optional<std::reference_wrapper<unsigned>> charLimit) {
    if (!line.length || (charLimit && !charLimit->get()))
        return RectF(position.pos, position.pos);
    auto count = line.metrics.glyphs;
    if (charLimit) {
        count = std::min<std::size_t>(count, charLimit->get());
        charLimit->get() -= static_cast<unsigned>(count);
    }
    auto first = line.firstGlyph;
    auto end = first + count;
    auto base = layout.prefix(first);
    auto width = count == line.metrics.glyphs ? line.metrics.width : layout.prefix(end) - base;
    auto size = renderSettings_.fontSize;
    auto bottom = GlyphRun::bottom(position, size);
    auto left = GlyphRun::left(position, width);
    if (draw) {
        // Byte boundaries distinguish commands on adjacent empty lines and
        // commands on either side of a discarded wrap separator.
        auto pending = [&] {
            return command < layout.commands.size() &&
                   layout.commands[command].offset < line.offset + line.length;
        };
        auto index = first;
        while (true) {
            if (index == end && charLimit && !charLimit->get())
                break;
            while (pending() && layout.commands[command].glyph <= index) {
                auto& op = layout.commands[command++];
                if (!op.compiled) {
                    auto parsed = compile_command_(bytes.substr(op.offset, op.length));
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    op.compiled.emplace(std::move(*parsed));
                }
                if (auto applied = apply_command_(*op.compiled); !applied)
                    return std::unexpected(std::move(applied.error()));
            }
            if (index == end)
                break;
            auto stop = pending() ? std::min(end, layout.commands[command].glyph) : end;
            if (!size) {
                index = stop;
                continue;
            }
            GlyphRun run(*this);
            for (; index < stop; ++index) {
                auto const& glyph = layout.glyphs[index];
                auto before = layout.prefix(index);
                float const x = left + static_cast<float>(before - base);
                if (auto drawn = run.draw(glyph.character, {x, bottom},
                                          HorizontalAnchor::LeftAnchor, glyph.end - before);
                    !drawn)
                    return std::unexpected(std::move(drawn.error()));
            }
        }
    }
    if (!count)
        return RectF(position.pos, position.pos);
    return RectF::with_size({left, bottom}, {static_cast<float>(width), static_cast<float>(size)});
}

std::expected<RectF, StarException>
TextPainter::do_render_line_(StringView text, TextPositioning const& position, MeasureOnly measure,
                             std::optional<std::reference_wrapper<unsigned>> charLimit) {
    if (text.empty() || (charLimit && !charLimit->get()))
        return RectF(position.pos, position.pos);

    auto size = renderSettings_.fontSize;
    float bottom = GlyphRun::bottom(position, size);
    auto bounds = [&](unsigned width) {
        return RectF::with_size({GlyphRun::left(position, width), bottom},
                                {static_cast<float>(width), static_cast<float>(size)});
    };
    unsigned alignedWidth = 0;
    if (!measure && position.hAnchor != HorizontalAnchor::LeftAnchor) {
        auto saved = fontTextureGroup_.named_font_(savedRenderSettings_.font.utf8());
        if (!saved)
            return std::unexpected(std::move(saved.error()));
        auto width = string_width_(text, charLimit ? charLimit->get() : 0,
                                   {fontTextureGroup_.activeFont_, std::move(*saved)});
        if (!width)
            return std::unexpected(std::move(width.error()));
        alignedWidth = *width;
    }

    unsigned width = 0;
    bool hasGlyph = false;
    float left = GlyphRun::left(position, alignedWidth);
    auto visit = [&](StringView span, auto&& advance) -> std::expected<bool, StarException> {
        Utf8Cursor cursor(span.utf8());
        while (!cursor.at_end()) {
            auto c = cursor.read();
            if (!c)
                return std::unexpected(std::move(c.error()));
            if (*c != '\r' && *c != '\n' && *c != '\v') {
                hasGlyph = true;
                auto delta = advance(*c);
                if (!delta)
                    return std::unexpected(std::move(delta.error()));
                width += *delta;
                if (charLimit && --charLimit->get() == 0)
                    return false;
            }
            if (auto advanced = cursor.advance(); !advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return true;
    };
    auto textCallback = [&](StringView span) -> std::expected<bool, StarException> {
        if (measure || !size) {
            auto const& active = measure ? measure->get().current : fontTextureGroup_.activeFont_;
            return visit(span, [&](String::Char c) {
                return fontTextureGroup_.glyph_width_(active, c, size);
            });
        }
        GlyphRun run(*this);
        return visit(span, [&](String::Char c) {
            return run.draw(c, {left + static_cast<float>(width), bottom});
        });
    };
    auto commandsCallback = [&](StringView commands) -> std::expected<bool, StarException> {
        if (auto applied = measure ? apply_measurement_commands_(measure->get(), commands.utf8())
                                   : apply_commands(commands);
            !applied)
            return std::unexpected(std::move(applied.error()));
        return true;
    };
    if (auto processed = text::process_text(text, textCallback, commandsCallback); !processed)
        return std::unexpected(std::move(processed.error()));
    return hasGlyph ? bounds(width) : RectF(position.pos, position.pos);
}

std::expected<RectF, StarException>
TextPainter::do_render_glyph_(String::Char c, TextPositioning const& position, bool reallyRender,
                              std::shared_ptr<Font> const& active) {
    if (c == '\n' || c == '\v' || c == '\r')
        return RectF();
    auto size = renderSettings_.fontSize;
    auto bottom = GlyphRun::bottom(position, size);
    auto advance = [&]() -> std::expected<unsigned, StarException> {
        if (reallyRender && size)
            return GlyphRun(*this).draw(c, {position.pos[0], bottom}, position.hAnchor);
        return fontTextureGroup_.glyph_width_(active, c, size);
    }();
    if (!advance)
        return std::unexpected(std::move(advance.error()));
    return RectF::with_size({GlyphRun::left(position, *advance), bottom},
                            {static_cast<float>(*advance), static_cast<float>(size)});
}

std::expected<unsigned, StarException>
TextPainter::GlyphRun::draw(String::Char c, Vec2F pos, HorizontalAnchor anchor,
                            std::optional<unsigned> advance) const {
    auto& group = painter.fontTextureGroup_;
    auto resolved = group.resolve_font_(group.activeFont_, c);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    auto const& font = resolved->get();
    auto lookup = [&](Directives const& directives) {
        return group.glyph_texture_(font, c, style.fontSize, std::cref(directives),
                                    GlyphDirectivePolicy::Text);
    };
    auto glyph = lookup(hasBack ? style.backDirectives : style.directives);
    if (!glyph)
        return std::unexpected(std::move(glyph.error()));
    // Rasterizing a cold glyph also caches its advance.
    if (!advance) {
        auto measured = font->width(c, style.fontSize);
        if (!measured)
            return measured;
        advance = *measured;
    }
    if (anchor == HorizontalAnchor::RightAnchor)
        pos[0] -= static_cast<float>(*advance);
    else if (anchor == HorizontalAnchor::HMidAnchor)
        pos[0] -= std::floor(static_cast<float>(*advance) / 2);

    auto append = [](List<RenderPrimitive>& out, FontTextureGroup::GlyphTexture const& glyph,
                     Vec2F point, Vec4B color) {
        if (!glyph.texture)
            return;
        if (glyph.colored)
            color[0] = color[1] = color[2] = 255;
        out.emplace_back(std::in_place_type_t<RenderQuad>(), glyph.texture,
                         Vec2F::round(point + glyph.offset), 1.0f, color, 0.0f);
    };
    if (hasShadow)
        append(painter.shadowPrimitives_, glyph->get(), pos + Vec2F(0, -2), shadow);
    if (hasBack)
        append(painter.backPrimitives_, glyph->get(), pos, style.color);
    // A second insertion can relocate the cache; finish the first borrow before it.
    if (distinctFront && font != group.emojiFont_) {
        glyph = lookup(style.directives);
        if (!glyph)
            return std::unexpected(std::move(glyph.error()));
    }
    auto& output = hasShadow || hasBack ? painter.frontPrimitives_ : painter.directPrimitives_;
    append(output, glyph->get(), pos, style.color);
    return *advance;
}

void TextPainter::render_primitives_() {
    if (directPrimitives_.empty() && shadowPrimitives_.empty() && backPrimitives_.empty() &&
        frontPrimitives_.empty())
        return;
    auto& destination = renderer_->immediate_primitives();
    auto flush = [&](List<RenderPrimitive>& layer) {
        destination.append_range(std::move(layer));
        layer.clear();
    };
    flush(directPrimitives_);
    flush(shadowPrimitives_);
    flush(backPrimitives_);
    flush(frontPrimitives_);
}

}  // namespace Star
