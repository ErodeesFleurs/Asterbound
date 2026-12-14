module;
import std;
import star.format;
import star.string_view;
import star.unicode;
import star.string;
import star.vector;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.thread;
import star.directives;

namespace Star {

class Json;

inline constexpr unsigned DEFAULT_FONT_SIZE = 8;
inline constexpr float DEFAULT_LINE_SPACING = 1.3f;

struct TextStyle {
    float lineSpacing = DEFAULT_LINE_SPACING;
    Vec4B color = Vec4B::filled(255);
    Vec4B shadow = Vec4B::filled(0);
    unsigned fontSize = DEFAULT_FONT_SIZE;
    String font = "";
    Directives directives;
    Directives backDirectives;

    TextStyle() = default;
    [[nodiscard]] static std::expected<TextStyle, StarException> create(Json const& config);
    [[nodiscard]] std::expected<void, StarException> load_json(Json const& config);
};

namespace text {
struct CommandRange {
    std::size_t begin, end;
};
std::optional<CommandRange> find_next_command(std::string_view text, std::size_t offset,
                                              bool allowEsc);
String strip_escape_codes(String const& text);
std::expected<std::size_t, StarException> visible_length(String const& text);
// Character budget for gradual rendering, excluding painter commands and hard breaks.
std::expected<std::size_t, StarException> reveal_length(String const& text);

template <typename Visitor>
concept text_visitor = requires(Visitor& visit, StringView part) {
    { visit(part) } -> std::same_as<std::expected<bool, StarException>>;
};

template <text_visitor TextVisitor, text_visitor CommandVisitor>
std::expected<bool, StarException> process_text(StringView input, TextVisitor&& visitText,
                                                CommandVisitor&& visitCommand,
                                                bool includeSides = false) {
    auto text = input.utf8();
    while (auto range = find_next_command(text, 0, true)) {
        if (range->begin) {
            auto result = visitText(StringView(text.substr(0, range->begin)));
            if (!result || !*result)
                return result;
        }
        auto command = text.substr(range->begin, range->end - range->begin);
        if (!includeSides)
            command = command.substr(1, command.size() - 2);
        if (!command.empty()) {
            auto result = visitCommand(StringView(command));
            if (!result || !*result)
                return result;
        }
        text.remove_prefix(range->end);
    }
    if (!text.empty())
        return visitText(StringView(text));
    return true;
}
}  // namespace text

}  // namespace Star

export module star.text;

export namespace Star {
using ::Star::DEFAULT_FONT_SIZE;
using ::Star::DEFAULT_LINE_SPACING;
using ::Star::TextStyle;
}  // namespace Star

export namespace Star::text {
using ::Star::text::CommandRange;
using ::Star::text::find_next_command;
using ::Star::text::strip_escape_codes;
using ::Star::text::visible_length;
using ::Star::text::reveal_length;
using ::Star::text::text_visitor;
using ::Star::text::process_text;
}  // namespace Star::text
