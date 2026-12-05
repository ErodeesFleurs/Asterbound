import std;
import star.format;
import star.unicode;
import star.optional;
import star.memory;
import star.json;
import star.json_extra;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.string;
import star.vector;
import star.text;

import star.image;
import star.renderer;
import star.font_texture_group;
import star.anchor_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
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

TextPositioning::TextPositioning() {
    pos = Vec2F();
    hAnchor = HorizontalAnchor::LeftAnchor;
    vAnchor = VerticalAnchor::BottomAnchor;
}

TextPositioning::TextPositioning(Vec2F pos, HorizontalAnchor hAnchor, VerticalAnchor vAnchor,
                                 std::optional<unsigned> wrapWidth,
                                 std::optional<unsigned> charLimit)
    : pos(pos),
      hAnchor(hAnchor),
      vAnchor(vAnchor),
      wrapWidth(wrapWidth),
      charLimit(charLimit) {}

std::expected<TextPositioning, StarException> TextPositioning::create(Json const& v) {
    if (!HORIZONTAL_ANCHOR_NAMES)
        return std::unexpected(HORIZONTAL_ANCHOR_NAMES.error());
    if (!VERTICAL_ANCHOR_NAMES)
        return std::unexpected(VERTICAL_ANCHOR_NAMES.error());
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
    auto horizontal = v.get_string("horizontalAnchor", "left");
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto hAnchor = HORIZONTAL_ANCHOR_NAMES->get_left(*horizontal);
    if (!hAnchor)
        return std::unexpected(std::move(hAnchor.error()));
    result.hAnchor = hAnchor->get();
    auto vertical = v.get_string("verticalAnchor", "top");
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    auto vAnchor = VERTICAL_ANCHOR_NAMES->get_left(*vertical);
    if (!vAnchor)
        return std::unexpected(std::move(vAnchor.error()));
    result.vAnchor = vAnchor->get();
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
    if (!HORIZONTAL_ANCHOR_NAMES)
        return std::unexpected(HORIZONTAL_ANCHOR_NAMES.error());
    if (!VERTICAL_ANCHOR_NAMES)
        return std::unexpected(VERTICAL_ANCHOR_NAMES.error());
    auto horizontal = HORIZONTAL_ANCHOR_NAMES->get_right(hAnchor);
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    auto vertical = VERTICAL_ANCHOR_NAMES->get_right(vAnchor);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    return JsonObject{{"position", json_from_vec2f(pos)},
                      {"horizontalAnchor", horizontal->get()},
                      {"verticalAnchor", vertical->get()},
                      {"wrapWidth", json_from_optional(wrapWidth)}};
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
    auto loaded = painter->reload_fonts();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    painter->reloadTracker_ = std::make_shared<TrackerListener>();
    painter->reloadSubscription_ = root.subscribe_reload(painter->reloadTracker_);
    return painter;
}

std::expected<RectF, StarException> TextPainter::render_text(StringView s,
                                                             TextPositioning const& position) {
    auto charLimit = position.charLimit;
    auto rect = do_render_text_(s, position, true, optional_ref(charLimit));
    if (!rect)
        return std::unexpected(std::move(rect.error()));
    render_primitives_();
    return rect;
}

std::expected<RectF, StarException> TextPainter::render_line(StringView s,
                                                             TextPositioning const& position) {
    auto charLimit = position.charLimit;
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto rect = do_render_line_(s, position, {}, optional_ref(charLimit));
    if (!rect)
        return std::unexpected(std::move(rect.error()));
    render_primitives_();
    return rect;
}

std::expected<RectF, StarException> TextPainter::render_glyph(String::Char c,
                                                              TextPositioning const& position) {
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
    auto rect = do_render_glyph_(c, position, true, fontTextureGroup_.activeFont_);
    if (!rect)
        return std::unexpected(std::move(rect.error()));
    render_primitives_();
    return rect;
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
    auto ready = refresh_fonts_();
    if (!ready)
        return std::unexpected(std::move(ready.error()));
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
    if (reloadTracker_->consume()) {
        auto reloaded = reload_fonts();
        if (!reloaded)
            return std::unexpected(std::move(reloaded.error()));
    }
    // setTextStyle exposes mutable settings; honor subsequent direct font edits.
    return fontTextureGroup_.select_font(renderSettings_.font);
}

std::expected<void, StarException> TextPainter::reload_fonts() {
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
    return fontTextureGroup_.replace_fonts(std::move(fonts), *defaultName, *fallbackName,
                                           *emojiName);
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

    auto wrapped = wrap_text_views(s, position.wrapWidth);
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

std::expected<RectF, StarException>
TextPainter::do_render_line_(StringView text, TextPositioning const& position, MeasureOnly measure,
                             std::optional<std::reference_wrapper<unsigned>> charLimit) {
    TextPositioning pos = position;
    if (pos.hAnchor == HorizontalAnchor::RightAnchor ||
        pos.hAnchor == HorizontalAnchor::HMidAnchor) {
        StringView trimmedString = text;
        if (charLimit) {
            auto trimmed = text.substr(0, charLimit->get());
            if (!trimmed)
                return std::unexpected(std::move(trimmed.error()));
            trimmedString = *trimmed;
        }
        auto const& active = fontTextureGroup_.activeFont_;
        auto measured = string_width_(trimmedString, 0,
                                      measure ? measure->get() : MeasurementFonts{active, active});
        if (!measured)
            return std::unexpected(std::move(measured.error()));
        pos.pos[0] -= pos.hAnchor == HorizontalAnchor::RightAnchor
                          ? static_cast<float>(*measured)
                          : std::floor(static_cast<float>(*measured) / 2);
        pos.hAnchor = HorizontalAnchor::LeftAnchor;
    }

    RectF bounds = RectF::with_size(pos.pos, Vec2F());
    auto textCallback = [&](StringView text) -> std::expected<bool, StarException> {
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
            auto const& active = measure ? measure->get().current : fontTextureGroup_.activeFont_;
            auto glyphBounds = do_render_glyph_(c, pos, !measure, active);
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
    if (c == '\n' || c == '\v' || c == '\r')
        return RectF();

    auto resolved = fontTextureGroup_.resolve_font_(active, c);
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    auto const& font = resolved->get();
    auto measured = font->width(c, renderSettings_.fontSize);
    if (!measured)
        return std::unexpected(std::move(measured.error()));
    int width = *measured;
    // Offset left by width if right anchored.
    float hOffset = 0;
    if (position.hAnchor == HorizontalAnchor::RightAnchor)
        hOffset = -width;
    else if (position.hAnchor == HorizontalAnchor::HMidAnchor)
        hOffset = -std::floor(static_cast<float>(width) / 2);

    float vOffset = 0;
    if (position.vAnchor == VerticalAnchor::VMidAnchor)
        vOffset = -std::floor(static_cast<float>(renderSettings_.fontSize) / 2);
    else if (position.vAnchor == VerticalAnchor::TopAnchor)
        vOffset = -static_cast<float>(renderSettings_.fontSize);

    Vec2F pos = position.pos + Vec2F(hOffset, vOffset);
    if (reallyRender && renderSettings_.fontSize) {
        auto lookup = [&](Directives const& directives) {
            return fontTextureGroup_.glyph_texture_(font, c, renderSettings_.fontSize,
                                                    std::cref(directives),
                                                    GlyphDirectivePolicy::Text);
        };
        auto append = [](List<RenderPrimitive>& out, FontTextureGroup::GlyphTexture const& glyph,
                         Vec2F point, Vec4B color) {
            if (glyph.colored)
                color[0] = color[1] = color[2] = 255;
            out.emplace_back(std::in_place_type_t<RenderQuad>(), glyph.texture,
                             Vec2F::round(point + glyph.offset), 1.0f, color, 0.0f);
        };
        bool hasShadow = renderSettings_.shadow[3] > 0;
        bool hasBack = renderSettings_.backDirectives;
        auto glyph = lookup(hasBack ? renderSettings_.backDirectives : renderSettings_.directives);
        if (!glyph)
            return std::unexpected(std::move(glyph.error()));
        if (hasShadow) {
            Vec4B shadow = renderSettings_.shadow;
            std::uint8_t alphaByte = renderSettings_.color[3] * byte_to_float(shadow[3]);
            float alpha = byte_to_float(alphaByte);
            shadow[3] = alphaByte == 255 ? alphaByte : float_to_byte(alpha * (1.5f - 0.5f * alpha));
            append(shadowPrimitives_, glyph->get(), pos + Vec2F(0, -2), shadow);
        }
        if (hasBack) {
            append(backPrimitives_, glyph->get(), pos, renderSettings_.color);
            // Finish using the borrowed back entry before a distinct front lookup:
            // an insertion can relocate the cache.
            if (font != fontTextureGroup_.emojiFont_ &&
                !renderSettings_.directives.equals(renderSettings_.backDirectives)) {
                glyph = lookup(renderSettings_.directives);
                if (!glyph)
                    return std::unexpected(std::move(glyph.error()));
            }
        }
        auto& output = hasShadow || hasBack ? frontPrimitives_ : renderer_->immediate_primitives();
        append(output, glyph->get(), pos, renderSettings_.color);
    }

    return RectF::with_size(pos, {static_cast<float>(width),
                                  static_cast<int>(renderSettings_.fontSize)});
}

void TextPainter::render_primitives_() {
    auto& destination = renderer_->immediate_primitives();
    std::move(std::begin(shadowPrimitives_), std::end(shadowPrimitives_),
              std::back_inserter(destination));
    shadowPrimitives_.clear();
    std::move(std::begin(backPrimitives_), std::end(backPrimitives_),
              std::back_inserter(destination));
    backPrimitives_.clear();
    std::move(std::begin(frontPrimitives_), std::end(frontPrimitives_),
              std::back_inserter(destination));
    frontPrimitives_.clear();
}

}  // namespace Star
