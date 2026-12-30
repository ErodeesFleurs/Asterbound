import std;
import star.memory;
import star.format;
import star.json;
import star.json_schema;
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
        if (auto loaded = result.load_json(config); !loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    return result;
}
std::expected<void, StarException> TextStyle::load_json(Json const& config) {
    if (!config)
        return {};
    using namespace json_fields;
    struct Patch {
        std::optional<float> spacing;
        std::optional<Color> color, shadow;
        std::optional<unsigned> size;
        std::optional<String> font, directives, backDirectives;
    } patch;
    constexpr auto SCHEMA =
        json_read_schema(read_optional("lineSpacing", &Patch::spacing),
                         read_optional("color", &Patch::color),
                         read_optional("shadow", &Patch::shadow),
                         read_optional("fontSize", &Patch::size,
                                       [](Json const& input)
                                           -> std::expected<unsigned, StarException> {
                                           auto size = input.as<std::uint64_t>();
                                           if (!size)
                                               return std::unexpected(std::move(size.error()));
                                           if (!std::in_range<unsigned>(*size))
                                               return std::unexpected(
                                                   StarException("fontSize out of range"));
                                           return static_cast<unsigned>(*size);
                                       }),
                         read_optional("font", &Patch::font),
                         read_optional("directives", &Patch::directives),
                         read_optional("backDirectives", &Patch::backDirectives));
    if (auto read = SCHEMA.read_into(config, patch); !read)
        return read;
    if (patch.spacing)
        lineSpacing = *patch.spacing;
    if (patch.size)
        fontSize = *patch.size;
    if (patch.color)
        color = patch.color->to_rgba();
    if (patch.shadow)
        shadow = patch.shadow->to_rgba();
    if (patch.font)
        font = std::move(*patch.font);
    if (patch.directives)
        directives = std::move(*patch.directives);
    if (patch.backDirectives)
        backDirectives = std::move(*patch.backDirectives);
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
        return tail;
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