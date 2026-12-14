import std;
import star.memory;
import star.format;
import star.json;
import star.json_extra;
import star.string;
import star.string_view;
import star.unicode;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.thread;
import star.directives;
import star.text;

namespace Star {

std::expected<TextStyle, StarException> TextStyle::create(Json const& config) {
    TextStyle result;
    if (config.is_type(Json::Type::String)) {
        auto font = config.to_string();
        if (!font)
            return std::unexpected(std::move(font.error()));
        result.font = std::move(*font);
    } else {
        auto loaded = result.load_json(config);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    return result;
}
std::expected<void, StarException> TextStyle::load_json(Json const& config) {
    if (!config)
        return {};
    auto spacing = config.get_float("lineSpacing", lineSpacing);
    if (!spacing)
        return std::unexpected(std::move(spacing.error()));
    auto colorJson = config.find("color");
    if (!colorJson)
        return std::unexpected(std::move(colorJson.error()));
    auto nextColor = color;
    if (*colorJson && !(*colorJson)->get().is_null()) {
        auto converted = json_to_color((*colorJson)->get());
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        nextColor = converted->to_rgba();
    }
    auto shadowJson = config.find("shadow");
    if (!shadowJson)
        return std::unexpected(std::move(shadowJson.error()));
    auto nextShadow = shadow;
    if (*shadowJson && !(*shadowJson)->get().is_null()) {
        auto converted = json_to_color((*shadowJson)->get());
        if (!converted)
            return std::unexpected(std::move(converted.error()));
        nextShadow = converted->to_rgba();
    }
    auto size = config.get_uint("fontSize", fontSize);
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (!std::in_range<unsigned>(*size))
        return std::unexpected(StarException("fontSize out of range"));
    auto fontJson = config.opt_string("font");
    if (!fontJson)
        return std::unexpected(std::move(fontJson.error()));
    auto directivesJson = config.opt_string("directives");
    if (!directivesJson)
        return std::unexpected(std::move(directivesJson.error()));
    auto backDirectivesJson = config.opt_string("backDirectives");
    if (!backDirectivesJson)
        return std::unexpected(std::move(backDirectivesJson.error()));
    lineSpacing = *spacing;
    fontSize = static_cast<unsigned>(*size);
    color = nextColor;
    shadow = nextShadow;
    if (*fontJson)
        font = std::move(**fontJson);
    if (*directivesJson)
        directives = std::move(**directivesJson);
    if (*backDirectivesJson)
        backDirectives = std::move(**backDirectivesJson);
    return {};
}

namespace text {
std::optional<CommandRange> find_next_command(std::string_view text, std::size_t offset,
                                              bool allowEsc) {
    auto starts = allowEsc ? std::string_view("^\x1b") : std::string_view("^");
    auto delimiters = allowEsc ? std::string_view("^\x1b;") : std::string_view("^;");
    auto begin = text.find_first_of(starts, offset);
    while (begin != text.npos) {
        auto next = text.find_first_of(delimiters, begin + 1);
        if (next == text.npos)
            break;
        if (text[next] != ';') {
            begin = next;
            continue;
        }
        // The historical stripping regex consumes Unicode scalars, not invalid bytes.
        if (allowEsc || StringView(text.substr(begin + 1, next - begin - 1)).size())
            return CommandRange{begin, next + 1};
        begin = text.find('^', next + 1);
    }
    return {};
}

String strip_escape_codes(String const& input) {
    std::string_view text = input.utf8();
    auto range = find_next_command(text, 0, false);
    if (!range)
        return input;
    std::string result;
    result.reserve(text.size() - (range->end - range->begin));
    do {
        result.append(text.substr(0, range->begin));
        text.remove_prefix(range->end);
        range = find_next_command(text, 0, false);
    } while (range);
    result.append(text);
    return String(std::move(result));
}

std::expected<std::size_t, StarException> visible_length(String const& input) {
    std::string_view text = input.utf8();
    std::size_t count = 0;
    while (auto range = find_next_command(text, 0, false)) {
        auto size = StringView(text.substr(0, range->begin)).size();
        if (!size)
            return strip_escape_codes(input).size();  // deletion can join split UTF-8 bytes
        count += *size;
        text.remove_prefix(range->end);
    }
    auto tail = StringView(text).size();
    if (!tail)
        return std::unexpected(std::move(tail.error()));
    return count + *tail;
}

std::expected<std::size_t, StarException> reveal_length(String const& input) {
    std::size_t count = 0;
    auto countText = [&](StringView part) -> std::expected<bool, StarException> {
        Utf8Cursor cursor(part.utf8());
        while (!cursor.at_end()) {
            auto character = cursor.read();
            if (!character)
                return std::unexpected(std::move(character.error()));
            if (*character != '\r' && *character != '\n' && *character != '\v')
                ++count;
            if (auto advanced = cursor.advance(); !advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return true;
    };
    auto skipCommand = [](StringView) -> std::expected<bool, StarException> { return true; };
    if (auto processed = process_text(StringView(input.utf8()), countText, skipCommand); !processed)
        return std::unexpected(std::move(processed.error()));
    return count;
}
}  // namespace text

}  // namespace Star