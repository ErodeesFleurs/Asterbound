import std;
import star.algorithm;
import star.format;
import star.unicode;
import star.optional;
import star.memory;
import star.json;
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
import star.listener;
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

std::expected<void, StarException>
TextPainter::apply_measurement_commands_(MeasurementFonts& fonts,
                                         std::string_view remaining) const {
    while (!remaining.empty()) {
        auto comma = remaining.find(',');
        auto command = remaining.substr(0, comma);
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
        if (comma == std::string_view::npos)
            break;
        remaining.remove_prefix(comma + 1);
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
    auto pos = v.opt("position");
    if (!pos)
        return std::unexpected(std::move(pos.error()));
    if (*pos) {
        auto parsed = json_to_vec2f(**pos);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.pos = *parsed;
    }
    auto anchors = text_anchors(v, "horizontalAnchor", HorizontalAnchor::LeftAnchor,
                                "verticalAnchor", VerticalAnchor::TopAnchor);
    if (!anchors)
        return std::unexpected(std::move(anchors.error()));
    std::tie(result.hAnchor, result.vAnchor) = *anchors;
    auto wrap = v.opt_uint("wrapWidth");
    if (!wrap)
        return std::unexpected(std::move(wrap.error()));
    result.wrapWidth = *wrap;
    auto limit = v.opt_uint("charLimit");
    if (!limit)
        return std::unexpected(std::move(limit.error()));
    result.charLimit = *limit;
    return result;
}

std::expected<Json, StarException> TextPositioning::to_json() const {
    auto horizontal = enum_name<HORIZONTAL_ANCHOR_NAMES>(hAnchor);
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto vertical = enum_name<VERTICAL_ANCHOR_NAMES>(vAnchor);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    JsonObject result;
    result.reserve(charLimit ? 5 : 4);
    result.set("position", json_from_vec2f(pos));
    result.set("horizontalAnchor", *horizontal);
    result.set("verticalAnchor", *vertical);
    result.set("wrapWidth", json_from_optional(wrapWidth));
    if (charLimit)
        result.set("charLimit", *charLimit);
    return Json(std::move(result));
}

TextPositioning TextPositioning::translated(Vec2F translation) const {
    return {pos + translation, hAnchor, vAnchor, wrapWidth, charLimit};
}

TextPainter::TextPainter(Root& root, std::shared_ptr<Renderer> renderer,
                         std::shared_ptr<TextureGroup> textureGroup)
    : root_(root),
      renderer_(std::move(renderer)),
      fontTextureGroup_(root, std::move(textureGroup)),
      defaultRenderSettings_(),
      renderSettings_(),
      savedRenderSettings_() {}

std::expected<std::shared_ptr<TextPainter>, StarException>
TextPainter::create(Root& root, std::shared_ptr<Renderer> renderer,
                    std::shared_ptr<TextureGroup> textureGroup) {
    auto painter = std::shared_ptr<TextPainter>(
        new TextPainter(root, std::move(renderer), std::move(textureGroup)));
    painter->reloadTracker_ = std::make_shared<TrackerListener>();
    painter->reloadSubscription_ = root.subscribe_reload(painter->reloadTracker_);
    auto loaded = painter->reload_fonts();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return painter;
}

template <typename Draw>
std::expected<RectF, StarException> TextPainter::render_batch_(Draw&& draw) {
    auto& immediate = renderer_->immediate_primitives();
    auto first = immediate.size();
    bool committed = false;
    fontTextureGroup_.begin_batch_();
    auto finish = make_scope_exit([&] {
        fontTextureGroup_.end_batch_();
        if (!committed) {
            immediate.erase(immediate.begin() + first, immediate.end());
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
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    return render_batch_([&] {
        return do_render_line_(s, position, {}, optional_ref(charLimit));
    });
}

std::expected<RectF, StarException> TextPainter::render_glyph(String::Char c,
                                                              TextPositioning const& position) {
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    return render_batch_([&] {
        return do_render_glyph_(c, position, true, fontTextureGroup_.activeFont_);
    });
}

std::expected<RectF, StarException>
TextPainter::determine_text_size(StringView s, TextPositioning const& position) {
    auto charLimit = position.charLimit;
    return do_render_text_(s, position, false, optional_ref(charLimit));
}

std::expected<RectF, StarException>
TextPainter::determine_line_size(StringView s, TextPositioning const& position) {
    auto charLimit = position.charLimit;
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto saved = fontTextureGroup_.named_font_(savedRenderSettings_.font.utf8());
    if (!saved)
        return std::unexpected(std::move(saved.error()));
    MeasurementFonts fonts{fontTextureGroup_.activeFont_, std::move(*saved)};
    return do_render_line_(s, position, std::ref(fonts), optional_ref(charLimit));
}

std::expected<RectF, StarException>
TextPainter::determine_glyph_size(String::Char c, TextPositioning const& position) {
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    return do_render_glyph_(c, position, false, fontTextureGroup_.activeFont_);
}

std::expected<int, StarException> TextPainter::glyph_width(String::Char c) {
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto width = fontTextureGroup_.glyph_width(c, renderSettings_.fontSize);
    if (!width)
        return std::unexpected(std::move(width.error()));
    return static_cast<int>(*width);
}

std::expected<int, StarException> TextPainter::string_width(StringView s, unsigned charLimit) {
    auto ready = refresh_fonts_();
    if (!ready)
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
            auto characterWidth =
                fontTextureGroup_.glyph_width_(fonts.current, *character, renderSettings_.fontSize);
            if (!characterWidth)
                return std::unexpected(std::move(characterWidth.error()));
            width += *characterWidth;
            if (charLimit && --charLimit == 0)
                return false;
            auto advanced = cursor.advance();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return true;
    };
    auto processed = text::process_text(s, textCallback, commandsCallback);
    if (!processed)
        return std::unexpected(std::move(processed.error()));
    return width;
}

std::expected<bool, StarException>
TextPainter::process_wrap_text(StringView text,
                               std::optional<std::reference_wrapper<unsigned>> wrapWidth,
                               WrapTextCallback textFunc) {
    if (!textFunc)
        return std::unexpected(StarException("Cannot wrap text with an empty callback"));
    // Public visitors may stop early or change the width between lines.
    return split_lines_(text, wrapWidth, textFunc, 0);
}

std::expected<SmallVector<StringView, 4>, StarException>
TextPainter::layout_lines_(StringView text, TextPositioning const& position) {
    std::expected<SmallVector<StringView, 4>, StarException> lines(std::in_place);
    auto collect = [&](StringView line, unsigned) {
        lines->push_back(line);
        return true;
    };
    auto wrapWidth = position.wrapWidth;
    auto split = split_lines_(text, optional_ref(wrapWidth), collect, position.charLimit);
    if (!split)
        return std::unexpected(std::move(split.error()));
    return lines;
}

std::expected<bool, StarException>
TextPainter::split_lines_(StringView text, std::optional<std::reference_wrapper<unsigned>> wrapWidth,
                          WrapTextCallback const& textFunc, std::optional<unsigned> deferredWidths) {
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    // Only unwrapped layout visits the visible prefix again. Keep validation of
    // hidden text, missing emoji roles and font commands in source order.
    if (wrapWidth || !fontTextureGroup_.emojiFont_)
        deferredWidths = 0;
    auto const& active = fontTextureGroup_.activeFont_;
    MeasurementFonts fonts{active, active};
    Utf8Cursor cursor(text.utf8());
    std::size_t cursorBase = 0;
    std::size_t iterator = 0, end = text.utf8_size();

    unsigned lines = 0;
    auto lineStartIterator = iterator, splitIterator = end;
    unsigned linePixelWidth = 0, splitPixelWidth = 0;
    std::size_t commandStart = npos, commandEnd = npos;

    auto slice = [&](std::size_t a, std::size_t b) -> StringView {
        return StringView(text.utf8().substr(a, b - a));
    };

    while (iterator != end) {
        auto decoded = cursor.read();
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        auto character = *decoded;
        bool noMoreCommands = commandStart != npos && commandEnd == npos;
        if (!noMoreCommands && (character == '^' || character == '\x1b')) {
            std::size_t index = iterator;
            if (commandStart == npos) {
                auto range = text::find_next_command(text.utf8(), index, true);
                commandStart = range ? range->begin : index;
                commandEnd = range ? range->end - 1 : npos;
            }
            if (commandStart == index && commandEnd != npos) {
                if (auto changed =
                        apply_measurement_commands_(fonts,
                                                    text.utf8().substr(commandStart + 1,
                                                                       commandEnd - commandStart -
                                                                           1));
                    !changed)
                    return std::unexpected(std::move(changed.error()));
                iterator = cursorBase = commandEnd + 1;
                cursor = Utf8Cursor(std::string_view(text.utf8()).substr(cursorBase));
                commandStart = commandEnd = npos;
                continue;
            }
        }
        // is this a linefeed / cr / whatever that forces a line split ?
        if (character == '\n' || character == '\v') {
            // knock one off the end because we don't render the CR
            auto continued = textFunc(slice(lineStartIterator, iterator), lines++);
            if (!continued)
                return std::unexpected(std::move(continued.error()));
            if (!*continued)
                return false;

            lineStartIterator = iterator;
            ++lineStartIterator;
            // next line starts after the CR with no characters in it and no known splits.
            linePixelWidth = 0;
            splitIterator = end;
        } else if (!deferredWidths || *deferredWidths) {
            if (deferredWidths)
                --*deferredWidths;
        } else {
            auto measured =
                fontTextureGroup_.glyph_width_(fonts.current, character, renderSettings_.fontSize);
            if (!measured)
                return std::unexpected(std::move(measured.error()));
            int characterWidth = *measured;
            // is it a place where we might want to split the line ?
            if (character == ' ' || character == '\t') {
                splitIterator = iterator;
                splitPixelWidth = linePixelWidth + characterWidth;
            }

            // would the line be too long if we render this next character ?
            if (wrapWidth && (linePixelWidth + characterWidth) > wrapWidth->get()) {
                // did we find somewhere to split the line ?
                if (splitIterator != end) {
                    auto continued = textFunc(slice(lineStartIterator, splitIterator), lines++);
                    if (!continued)
                        return std::unexpected(std::move(continued.error()));
                    if (!*continued)
                        return false;
                    // do not include the split character on the next line
                    unsigned stringWidth = linePixelWidth - splitPixelWidth;
                    linePixelWidth = stringWidth + characterWidth;
                    lineStartIterator = ++splitIterator;
                    splitIterator = end;
                } else {
                    auto continued = textFunc(slice(lineStartIterator, iterator), lines++);
                    if (!continued)
                        return std::unexpected(std::move(continued.error()));
                    if (!*continued)
                        return false;
                    // include that character on the next line
                    lineStartIterator = iterator;
                    linePixelWidth = characterWidth;
                }
            } else {
                linePixelWidth += characterWidth;
            }
        }

        auto advanced = cursor.advance();
        if (!advanced)
            return std::unexpected(std::move(advanced.error()));
        iterator = cursorBase + cursor.offset();
    };

    if (lineStartIterator == end)
        return true;
    return textFunc(slice(lineStartIterator, end), lines);
}

std::expected<List<StringView>, StarException>
TextPainter::wrap_text_views(StringView s, std::optional<unsigned> wrapWidth) {
    List<StringView> views = {};
    auto last = views.end();
    unsigned curLine = 0;
    TextPainter::WrapTextCallback textCallback = [&](StringView text, unsigned line) {
        if (line == curLine && last != views.end() && last->utf8().end() == text.utf8().begin()) {
            *last = StringView(std::string_view(last->utf8().begin(), text.utf8().end()));
        } else {
            last = views.insert(views.end(), text);
            curLine = line;
        }
        return true;
    };

    auto wrapped = process_wrap_text(s, optional_ref(wrapWidth), textCallback);
    if (!wrapped)
        return std::unexpected(std::move(wrapped.error()));

    return views;
}

std::expected<StringList, StarException> TextPainter::wrap_text(StringView s,
                                                                std::optional<unsigned> wrapWidth) {
    StringList result;

    String current;
    unsigned lastLine = 0;
    TextPainter::WrapTextCallback textCallback = [&](StringView text, unsigned line) {
        if (lastLine != line) {
            result.push_back(std::move(current));
            lastLine = line;
        }
        current += text;
        return true;
    };

    auto wrapped = process_wrap_text(s, optional_ref(wrapWidth), textCallback);
    if (!wrapped)
        return std::unexpected(std::move(wrapped.error()));

    if (!current.empty())
        result.push_back(std::move(current));

    return result;
};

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
    renderSettings_.color = std::move(color);
}

std::expected<void, StarException> TextPainter::set_processing_directives(StringView directives,
                                                                          bool back) {
    Directives& target = back ? renderSettings_.backDirectives : renderSettings_.directives;
    target = String(directives);
    return {};
}

std::expected<void, StarException> TextPainter::set_font(String const& font) {
    auto switched = fontTextureGroup_.select_font(font);
    if (!switched)
        return std::unexpected(std::move(switched.error()));
    renderSettings_.font = font;
    return {};
}

std::expected<std::reference_wrapper<TextStyle>, StarException>
TextPainter::set_text_style(TextStyle const& textStyle) {
    auto switched = fontTextureGroup_.select_font(textStyle.font);
    if (!switched)
        return std::unexpected(std::move(switched.error()));
    renderSettings_ = textStyle;
    return std::ref(renderSettings_);
}

std::expected<void, StarException> TextPainter::clear_text_style() {
    return set_text_style(defaultRenderSettings_).transform([](std::reference_wrapper<TextStyle>) {
    });
}

std::expected<void, StarException> TextPainter::refresh_fonts_() {
    if (reloadTracker_->consume() || reloadPending_) {
        auto reloaded = reload_fonts();
        if (!reloaded)
            return std::unexpected(std::move(reloaded.error()));
    }
    // setTextStyle exposes mutable settings; honor subsequent direct font edits.
    return fontTextureGroup_.select_font(renderSettings_.font);
}

std::expected<void, StarException> TextPainter::reload_fonts() {
    reloadPending_ = true;
    auto assetsResult = root_.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto& assets = **assetsResult;
    FontTextureGroup::FontSet fonts;
    auto config = assets.json("/interface.config:font");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto defaultName = config->get_string("defaultFont");
    if (!defaultName)
        return std::unexpected(std::move(defaultName.error()));
    auto fallbackName = config->get_string("fallbackFont");
    if (!fallbackName)
        return std::unexpected(std::move(fallbackName.error()));
    auto emojiName = config->get_string("emojiFont");
    if (!emojiName)
        return std::unexpected(std::move(emojiName.error()));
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
                auto threshold = (**options).get_uint("alphaThreshold", 0);
                if (!threshold)
                    return std::unexpected(std::move(threshold.error()));
                (*font)->set_alpha_threshold(*threshold);
            }
            auto inserted = fonts.insert_or_assign(std::move(name), std::move(*font));
            if (!inserted)
                return std::unexpected(std::move(inserted.error()));
        }
    }
    auto replaced = fontTextureGroup_.replace_fonts(std::move(fonts), *defaultName, *fallbackName,
                                                     *emojiName);
    if (replaced)
        reloadPending_ = false;
    return replaced;
}

void TextPainter::cleanup(std::int64_t timeout) {
    fontTextureGroup_.cleanup(timeout);
}

std::expected<void, StarException> TextPainter::apply_commands(StringView unsplitCommands) {
    auto remaining = unsplitCommands.utf8();
    while (!remaining.empty()) {
        auto comma = remaining.find(',');
        auto command = remaining.substr(0, comma);
        auto apply = [&]() -> std::expected<void, StarException> {
            if (command == "reset") {
                return set_text_style(savedRenderSettings_)
                    .transform([](std::reference_wrapper<TextStyle>) {});
            } else if (command == "set") {
                savedRenderSettings_ = renderSettings_;
            } else if (command.starts_with("shadow")) {
                if (command.size() == 6) {
                    renderSettings_.shadow = Color::PALETTE_BLACK.to_rgba();
                } else if (command[6] == '=') {
                    auto color = Color::create(StringView(command.substr(7)));
                    if (!color)
                        return std::unexpected(std::move(color.error()));
                    renderSettings_.shadow = color->to_rgba();
                }
            } else if (command == "noshadow") {
                renderSettings_.shadow = Color::PALETTE_CLEAR.to_rgba();
            } else if (command.starts_with("font=")) {
                return set_font(String(command.substr(5)));
            } else if (command.starts_with("directives=")) {
                return set_processing_directives(StringView(command.substr(11)), false);
            } else if (command.starts_with("backdirectives=")) {
                return set_processing_directives(StringView(command.substr(15)), true);
            } else {
                auto color = Color::create(StringView(command));
                if (!color)
                    return std::unexpected(std::move(color.error()));
                color->set_alpha_f(color->alpha_f() *
                                   (static_cast<float>(savedRenderSettings_.color[3])) / 255);
                renderSettings_.color = color->to_rgba();
            }
            return {};
        };
        auto applied = apply();
        if (!applied && !applied.error().is<JsonException>() &&
            !applied.error().is<ColorException>())
            return std::unexpected(std::move(applied.error()));
        if (comma == std::string_view::npos)
            break;
        remaining.remove_prefix(comma + 1);
    }
    return {};
}

std::expected<RectF, StarException>
TextPainter::do_render_text_(StringView s, TextPositioning const& position, bool reallyRender,
                             std::optional<std::reference_wrapper<unsigned>> charLimit) {
    Vec2F pos = position.pos;
    if (s.empty())
        return RectF(pos, pos);

    auto wrapped = layout_lines_(s, position);
    if (!wrapped)
        return std::unexpected(std::move(wrapped.error()));
    auto& lines = *wrapped;

    int height = (lines.size() - 1) * renderSettings_.lineSpacing * renderSettings_.fontSize +
                 renderSettings_.fontSize;
    if (position.vAnchor == VerticalAnchor::BottomAnchor)
        pos[1] += (height - renderSettings_.fontSize);
    else if (position.vAnchor == VerticalAnchor::VMidAnchor)
        pos[1] += (height - renderSettings_.fontSize) / 2;

    auto layout = [&](MeasureOnly measure) -> std::expected<RectF, StarException> {
        RectF bounds = RectF::with_size(pos, Vec2F());
        for (auto line : lines) {
            auto result = do_render_line_(line, {pos, position.hAnchor, position.vAnchor, {}, {}},
                                          measure, charLimit);
            if (!result)
                return std::unexpected(std::move(result.error()));
            bounds.combine(*result);
            pos[1] -= renderSettings_.fontSize * renderSettings_.lineSpacing;
            if (charLimit && charLimit->get() == 0)
                break;
        }
        return bounds;
    };
    if (!reallyRender) {
        auto const& active = fontTextureGroup_.activeFont_;
        MeasurementFonts fonts{active, active};
        return layout(std::ref(fonts));
    }
    TextStyle backup = savedRenderSettings_ = renderSettings_;
    auto result = layout({});
    renderSettings_ = std::move(backup);
    auto restored = fontTextureGroup_.select_font(renderSettings_.font);
    if (!restored)
        return std::unexpected(result ? std::move(restored.error())
                                      : restored.error().with_context(result.error().what()));
    return result;
}

struct TextPainter::GlyphRun {
    TextPainter& painter;
    TextStyle const& style;
    bool render;
    bool hasShadow;
    bool hasBack;
    bool distinctFront;
    Vec4B shadow;
    float vOffset = 0;

    GlyphRun(TextPainter& owner, bool reallyRender, VerticalAnchor anchor)
        : painter(owner),
          style(owner.renderSettings_),
          render(reallyRender && style.fontSize),
          hasShadow(render && style.shadow[3] > 0),
          hasBack(render && style.backDirectives),
          distinctFront(hasBack && !style.directives.equals(style.backDirectives)),
          shadow(style.shadow) {
        if (hasShadow) {
            std::uint8_t alphaByte = style.color[3] * byte_to_float(shadow[3]);
            float alpha = byte_to_float(alphaByte);
            shadow[3] = alphaByte == 255 ? alphaByte : float_to_byte(alpha * (1.5f - 0.5f * alpha));
        }
        if (anchor == VerticalAnchor::VMidAnchor)
            vOffset = -std::floor(static_cast<float>(style.fontSize) / 2);
        else if (anchor == VerticalAnchor::TopAnchor)
            vOffset = -static_cast<float>(style.fontSize);
    }

    [[nodiscard]] std::expected<RectF, StarException>
    draw(String::Char c, TextPositioning const& position,
         std::shared_ptr<Font> const& active) const;
};

std::expected<RectF, StarException>
TextPainter::do_render_line_(StringView text, TextPositioning const& position, MeasureOnly measure,
                             std::optional<std::reference_wrapper<unsigned>> charLimit) {
    TextPositioning pos = position;
    if (pos.hAnchor == HorizontalAnchor::RightAnchor ||
        pos.hAnchor == HorizontalAnchor::HMidAnchor) {
        auto measureWidth = [&]() -> std::expected<int, StarException> {
            if (charLimit && !charLimit->get())
                return 0;
            unsigned limit = charLimit ? charLimit->get() : 0;
            if (measure)
                return string_width_(text, limit, measure->get());
            auto saved = fontTextureGroup_.named_font_(savedRenderSettings_.font.utf8());
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            return string_width_(text, limit, {fontTextureGroup_.activeFont_, std::move(*saved)});
        };
        auto measured = measureWidth();
        if (!measured)
            return std::unexpected(std::move(measured.error()));
        pos.pos[0] -= pos.hAnchor == HorizontalAnchor::RightAnchor
                          ? static_cast<float>(*measured)
                          : std::floor(static_cast<float>(*measured) / 2);
        pos.hAnchor = HorizontalAnchor::LeftAnchor;
    }

    RectF bounds = RectF::with_size(pos.pos, Vec2F());
    auto textCallback = [&](StringView text) -> std::expected<bool, StarException> {
        GlyphRun run(*this, !measure, pos.vAnchor);
        auto const& active = measure ? measure->get().current : fontTextureGroup_.activeFont_;
        Utf8Cursor cursor(text.utf8());
        while (!cursor.at_end()) {
            auto character = cursor.read();
            if (!character)
                return std::unexpected(std::move(character.error()));
            String::Char c = *character;
            if (charLimit) {
                if (charLimit->get() == 0)
                    return false;
                else
                    --charLimit->get();
            }
            auto glyphBounds = run.draw(c, pos, active);
            if (!glyphBounds)
                return std::unexpected(std::move(glyphBounds.error()));
            bounds.combine(*glyphBounds);
            pos.pos[0] += glyphBounds->width();
            auto advanced = cursor.advance();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return true;
    };

    auto commandsCallback = [&](StringView commands) -> std::expected<bool, StarException> {
        auto applied = measure ? apply_measurement_commands_(measure->get(), commands.utf8())
                               : apply_commands(commands);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        return true;
    };

    auto processed = text::process_text(text, textCallback, commandsCallback);
    if (!processed)
        return std::unexpected(std::move(processed.error()));

    return bounds;
}

std::expected<RectF, StarException>
TextPainter::do_render_glyph_(String::Char c, TextPositioning const& position, bool reallyRender,
                              std::shared_ptr<Font> const& active) {
    return GlyphRun(*this, reallyRender, position.vAnchor).draw(c, position, active);
}

std::expected<RectF, StarException>
TextPainter::GlyphRun::draw(String::Char c, TextPositioning const& position,
                            std::shared_ptr<Font> const& active) const {
    if (c == '\n' || c == '\v' || c == '\r')
        return RectF();

    auto& group = painter.fontTextureGroup_;
    auto resolved = group.resolve_font_(active, c);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    auto const& font = resolved->get();
    auto lookup = [&](Directives const& directives) {
        return group.glyph_texture_(font, c, style.fontSize, std::cref(directives),
                                    GlyphDirectivePolicy::Text);
    };
    std::optional<std::reference_wrapper<FontTextureGroup::GlyphTexture const>> glyph;
    if (render) {
        auto first = lookup(hasBack ? style.backDirectives : style.directives);
        if (!first)
            return std::unexpected(std::move(first.error()));
        glyph = *first;
    }
    // Rasterizing a cold glyph also caches its advance.
    auto measured = font->width(c, style.fontSize);
    if (!measured)
        return std::unexpected(std::move(measured.error()));
    int width = *measured;
    // Offset left by width if right anchored.
    float hOffset = 0;
    if (position.hAnchor == HorizontalAnchor::RightAnchor)
        hOffset = -width;
    else if (position.hAnchor == HorizontalAnchor::HMidAnchor)
        hOffset = -std::floor(static_cast<float>(width) / 2);

    Vec2F pos = position.pos + Vec2F(hOffset, vOffset);
    if (glyph) {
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
            auto front = lookup(style.directives);
            if (!front)
                return std::unexpected(std::move(front.error()));
            glyph = *front;
        }
        auto& output = hasShadow || hasBack ? painter.frontPrimitives_
                                            : painter.renderer_->immediate_primitives();
        append(output, glyph->get(), pos, style.color);
    }

    return RectF::with_size(pos, {static_cast<float>(width), static_cast<int>(style.fontSize)});
}

void TextPainter::render_primitives_() {
    if (shadowPrimitives_.empty() && backPrimitives_.empty() && frontPrimitives_.empty())
        return;
    auto& destination = renderer_->immediate_primitives();
    auto flush = [&](List<RenderPrimitive>& layer) {
        destination.append_range(std::move(layer));
        layer.clear();
    };
    flush(shadowPrimitives_);
    flush(backPrimitives_);
    flush(frontPrimitives_);
}

}  // namespace Star
