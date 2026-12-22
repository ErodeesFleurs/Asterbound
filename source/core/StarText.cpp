import std;
import star.memory;
import star.format;
import star.json;
import star.json_fields;
import star.color;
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
        auto font = config.as<String>();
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
    using namespace json_fields;
    float spacing;
    std::optional<Color> nextColor, nextShadow;
    std::uint64_t size;
    auto style = read_fields(config, defaulted("lineSpacing", spacing, lineSpacing),
                             optional("color", nextColor), optional("shadow", nextShadow),
                             defaulted("fontSize", size, fontSize));
    if (!style)
        return style;
    if (!std::in_range<unsigned>(size))
        return std::unexpected(StarException("fontSize out of range"));

    std::optional<String> nextFont, nextDirectives, nextBackDirectives;
    auto text =
        read_fields(config, optional("font", nextFont), optional("directives", nextDirectives),
                    optional("backDirectives", nextBackDirectives));
    if (!text)
        return text;
    lineSpacing = spacing;
    fontSize = static_cast<unsigned>(size);
    if (nextColor)
        color = nextColor->to_rgba();
    if (nextShadow)
        shadow = nextShadow->to_rgba();
    if (nextFont)
        font = std::move(*nextFont);
    if (nextDirectives)
        directives = std::move(*nextDirectives);
    if (nextBackDirectives)
        backDirectives = std::move(*nextBackDirectives);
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