module;
import star.format;
import std;

import star.byte_array;
import star.unicode;

namespace Star {

struct JsonStream {
    // Each text range is borrowed only through its synchronous callback.
    virtual ~JsonStream() = default;
    virtual std::expected<void, StarException> begin_object() = 0;
    virtual std::expected<void, StarException> object_key(std::span<char32_t const>) = 0;
    virtual std::expected<void, StarException> end_object() = 0;
    virtual std::expected<void, StarException> begin_array() = 0;
    virtual std::expected<void, StarException> end_array() = 0;
    virtual std::expected<void, StarException> put_string(std::span<char32_t const>) = 0;
    // UTF-8 producers retain their borrowed storage through the synchronous call.
    // UTF-32 consumers receive a complete, validated string before their callback.
    virtual std::expected<void, StarException> object_key_utf8(std::string_view bytes) {
        auto text = decode_utf8_(bytes);
        if (!text)
            return std::unexpected(std::move(text.error()));
        return object_key(*text);
    }
    virtual std::expected<void, StarException> put_string_utf8(std::string_view bytes) {
        auto text = decode_utf8_(bytes);
        if (!text)
            return std::unexpected(std::move(text.error()));
        return put_string(*text);
    }
    // Numeric tokens are ASCII, borrowed through the synchronous callback.
    virtual std::expected<void, StarException> put_double(std::string_view) = 0;
    virtual std::expected<void, StarException> put_integer(std::string_view) = 0;
    virtual std::expected<void, StarException> put_boolean(bool) = 0;
    virtual std::expected<void, StarException> put_null() = 0;
    virtual std::expected<void, StarException> put_whitespace(std::span<char32_t const>) = 0;
    virtual std::expected<void, StarException> put_whitespace_utf8(std::string_view bytes) {
        auto text = decode_utf8_(bytes);
        if (!text)
            return std::unexpected(std::move(text.error()));
        return put_whitespace(*text);
    }
    virtual std::expected<void, StarException> put_colon() = 0;
    virtual std::expected<void, StarException> put_comma() = 0;
private:
    static std::expected<std::u32string, StarException> decode_utf8_(std::string_view bytes) {
        std::u32string text;
        auto decoded = for_each_codepoint(bytes, [&](char32_t point, std::size_t, std::size_t) {
            text.push_back(point);
        });
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        return text;
    }
};

struct JsonParserExceptionTag {
    static constexpr std::string_view name() {
        return "JsonParserException";
    }
};
using JsonParserException = StarError<JsonParserExceptionTag, StarException>;

enum class JsonParseType : std::uint8_t {
    Top,      // Top-level Object or Array
    Value,    // Any singular Json value
    Sequence  // Like an array, but without needing the [] or commas.
};

// Parsing needs copyable positions for sequence recovery, but UTF-8 adapters
// intentionally expose fallible read/advance rather than iterator dereference.
template <typename Input>
concept json_input_adapter = std::copyable<Input> && std::default_initializable<Input> &&
                             std::equality_comparable<Input> && requires(Input& input) {
                                 {
                                     input.read()
                                 } -> std::same_as<std::expected<char32_t, StarException>>;
                                 {
                                     input.advance()
                                 } -> std::same_as<std::expected<void, StarException>>;
                             };

template <typename Input>
concept json_input_iterator =
    json_input_adapter<Input> ||
    (std::input_iterator<Input> && std::copyable<Input> && std::default_initializable<Input> &&
     std::sentinel_for<Input, Input> &&
     std::convertible_to<std::iter_reference_t<Input>, char32_t>);

template <typename Input>
concept json_utf8_view_input = json_input_iterator<Input> && requires(Input const& input) {
    { input.utf8_remaining() } -> std::same_as<std::string_view>;
};

template <typename Output, typename Character>
concept json_push_output = requires(Output& output, Character character) {
    { output.push(character) } -> std::same_as<std::expected<void, StarException>>;
};

template <typename Output>
concept json_append_output = requires(Output& output, std::string_view bytes) {
    { output.append(bytes) } -> std::same_as<std::expected<void, StarException>>;
};

template <typename Output, typename Character>
concept json_write_output = requires(Output& output, Character character) {
    *output = character;
    ++output;
};

template <typename Output, typename Character>
concept json_output_iterator =
    std::move_constructible<Output> &&
    (json_push_output<Output, Character> || json_write_output<Output, Character>);

// Will parse JSON and output to a given JsonStream.  Parses an *extension* to
// the JSON format that includes comments.
template <json_input_iterator InputIterator, bool retainWhitespace = true>
class JsonParser {
public:
    explicit JsonParser(JsonStream& stream) : stream_(stream) {}

    std::expected<InputIterator, StarException>
    parse(InputIterator begin, InputIterator end, JsonParseType parseType = JsonParseType::Top) {
        current_ = begin;
        end_ = end;
        line_ = column_ = 0;
        auto initialized = read_();
        if (!initialized)
            return diagnostic_(std::move(initialized.error()));
        auto parsed = parse_document_(parseType);
        if (!parsed)
            return diagnostic_(std::move(parsed.error()));
        return current_;
    }

    std::size_t line() const {
        return line_ + 1;
    }
    std::size_t column() const {
        return column_ + 1;
    }
private:
    using CharArray = std::basic_string<char32_t>;

    std::unexpected<StarException> diagnostic_(StarException error) const {
        return std::unexpected(
            error.with_context(Star::format("Error parsing json at {}:{}", line(), column())));
    }

    std::expected<void, StarException> error_(std::string_view message) const {
        return std::unexpected(JsonParserException(std::string(message)));
    }

    std::expected<void, StarException> read_() {
        if (current_ == end_) {
            character_ = 0;
            return {};
        }
        if constexpr (json_input_adapter<InputIterator>) {
            auto c = current_.read();
            if (!c)
                return std::unexpected(std::move(c.error()));
            character_ = *c;
        } else {
            character_ = *current_;
        }
        return {};
    }

    std::expected<void, StarException> next_() {
        if (current_ == end_)
            return {};
        if (character_ == '\n') {
            ++line_;
            column_ = 0;
        } else {
            ++column_;
        }
        if constexpr (json_input_adapter<InputIterator>) {
            auto advanced = current_.advance();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        } else {
            ++current_;
        }
        return read_();
    }

    std::expected<void, StarException> parse_document_(JsonParseType parseType) {
        auto whitespace = white_();
        if (!whitespace)
            return std::unexpected(std::move(whitespace.error()));
        std::expected<void, StarException> result;
        if (parseType == JsonParseType::Sequence)
            result = sequence_();
        else if (parseType == JsonParseType::Top && character_ != '{' && character_ != '[')
            return error_("expected JSON object or array at top level");
        else
            result = value_();
        if (!result)
            return std::unexpected(std::move(result.error()));
        return white_();
    }

    std::expected<void, StarException> value_() {
        switch (character_) {
            case '{':
                return object_();
            case '[':
                return array_();
            case '"':
                return parse_string_();
            case '-':
                return number_();
            case 0:
                return error_("unexpected end of stream parsing value");
            default:
                return character_ >= '0' && character_ <= '9' ? number_() : word_();
        }
    }

    std::expected<void, StarException> object_() {
        auto advance = next_();
        if (!advance)
            return std::unexpected(std::move(advance.error()));
        auto begun = stream_.begin_object();
        if (!begun)
            return std::unexpected(std::move(begun.error()));
        auto whitespace = white_();
        if (!whitespace)
            return std::unexpected(std::move(whitespace.error()));
        if (character_ == '}') {
            auto advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            return stream_.end_object();
        }
        while (true) {
            auto written = parse_string_(true);
            if (!written)
                return std::unexpected(std::move(written.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
            if (character_ != ':')
                return error_("bad object, should be ':'");
            advance = next_();
            if (!advance)
                return std::unexpected(std::move(advance.error()));
            written = stream_.put_colon();
            if (!written)
                return std::unexpected(std::move(written.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
            auto parsed = value_();
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
            if (character_ == '}') {
                advance = next_();
                if (!advance)
                    return std::unexpected(std::move(advance.error()));
                return stream_.end_object();
            }
            if (character_ != ',')
                return error_(character_ == 0 ? "unexpected end of stream parsing object."
                                              : "bad object, should be '}' or ','");
            advance = next_();
            if (!advance)
                return std::unexpected(std::move(advance.error()));
            written = stream_.put_comma();
            if (!written)
                return std::unexpected(std::move(written.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
        }
    }

    std::expected<void, StarException> array_() {
        auto advanced = next_();
        if (!advanced)
            return std::unexpected(std::move(advanced.error()));
        auto begun = stream_.begin_array();
        if (!begun)
            return std::unexpected(std::move(begun.error()));
        auto whitespace = white_();
        if (!whitespace)
            return std::unexpected(std::move(whitespace.error()));
        if (character_ == ']') {
            advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            return stream_.end_array();
        }
        while (true) {
            auto parsed = value_();
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
            if (character_ == ']') {
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
                return stream_.end_array();
            }
            if (character_ != ',')
                return error_(character_ == 0 ? "unexpected end of stream parsing array."
                                              : "bad array, should be ',' or ']'");
            advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            auto comma = stream_.put_comma();
            if (!comma)
                return std::unexpected(std::move(comma.error()));
            whitespace = white_();
            if (!whitespace)
                return std::unexpected(std::move(whitespace.error()));
        }
    }

    std::expected<void, StarException> sequence_() {
        auto begun = stream_.begin_array();
        if (!begun)
            return std::unexpected(std::move(begun.error()));
        while (character_ != 0) {
            if (is_space_(character_)) {
                auto advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
                continue;
            }
            if (character_ == '{' || character_ == '[' || character_ == '"' || character_ == '-') {
                auto parsed = value_();
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
            } else {
                auto begin = current_;
                auto character = character_;
                auto savedLine = line_;
                auto savedColumn = column_;
                bool recognized = false;
                if ((character_ >= '0' && character_ <= '9') || character_ == 't' ||
                    character_ == 'f' || character_ == 'n') {
                    // Only lexical failures permit the sequence's existing bare-string
                    // recovery. Stream/callback failures must never be swallowed.
                    auto token =
                        character_ >= '0' && character_ <= '9' ? number_(true) : word_(true);
                    if (token) {
                        recognized = true;
                    } else if (!token.error().template is<JsonParserException>()) {
                        return std::unexpected(std::move(token.error()));
                    } else {
                        current_ = begin;
                        character_ = character;
                        line_ = savedLine;
                        column_ = savedColumn;
                    }
                }
                if (!recognized) {
                    CharArray text;
                    do {
                        text += character_;
                        auto advanced = next_();
                        if (!advanced)
                            return std::unexpected(std::move(advanced.error()));
                    } while (character_ != 0 && !is_space_(character_));
                    auto written = stream_.put_string(text);
                    if (!written)
                        return std::unexpected(std::move(written.error()));
                }
            }
            auto advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return stream_.end_array();
    }

    std::expected<void, StarException> number_(bool seq = false) {
        std::string buffer;
        std::string_view begin;
        if constexpr (json_utf8_view_input<InputIterator>)
            begin = current_.utf8_remaining();
        bool isDouble = false;
        auto consume = [&]() -> std::expected<void, StarException> {
            if constexpr (!json_utf8_view_input<InputIterator>)
                buffer += static_cast<char>(character_);
            return next_();
        };
        if (character_ == '-') {
            auto result = consume();
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        if (character_ == '0') {
            auto result = consume();
            if (!result)
                return std::unexpected(std::move(result.error()));
        } else if (character_ > '0' && character_ <= '9') {
            do {
                auto result = consume();
                if (!result)
                    return std::unexpected(std::move(result.error()));
            } while (character_ >= '0' && character_ <= '9');
        } else {
            return error_("bad number, must start with digit");
        }
        if (character_ == '.' || character_ == 'e' || character_ == 'E') {
            if (character_ == '.') {
                isDouble = true;
                auto result = consume();
                if (!result)
                    return std::unexpected(std::move(result.error()));
                while (character_ >= '0' && character_ <= '9') {
                    result = consume();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
            }
            if (character_ == 'e' || character_ == 'E') {
                isDouble = true;
                auto result = consume();
                if (!result)
                    return std::unexpected(std::move(result.error()));
                if (character_ == '-' || character_ == '+') {
                    result = consume();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
                while (character_ >= '0' && character_ <= '9') {
                    result = consume();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }
        if (seq && character_ != 0 && !is_space_(character_))
            return error_("unexpected character after number");
        std::string_view token = buffer;
        if constexpr (json_utf8_view_input<InputIterator>)
            token = begin.substr(0, begin.size() - current_.utf8_remaining().size());
        return isDouble ? stream_.put_double(token) : stream_.put_integer(token);
    }

    std::expected<void, StarException> word_(bool seq = false) {
        char32_t first = character_;
        std::u32string_view tail;
        if (first == 't')
            tail = U"rue";
        else if (first == 'f')
            tail = U"alse";
        else if (first == 'n')
            tail = U"ull";
        else
            return error_("unexpected character parsing word");
        auto advanced = next_();
        if (!advanced)
            return std::unexpected(std::move(advanced.error()));
        for (auto c : tail) {
            auto checked = check_(c);
            if (!checked)
                return std::unexpected(std::move(checked.error()));
        }
        if (seq && character_ != 0 && !is_space_(character_))
            return error_("unexpected character after word");
        return first == 'n' ? stream_.put_null() : stream_.put_boolean(first == 't');
    }

    // Consume the opening quote and borrow up to the first escape or terminator.
    std::expected<std::string_view, StarException> string_prefix_()
    requires json_utf8_view_input<InputIterator>
    {
        if constexpr (requires(std::size_t bytes) {
                          { current_.advance_validated_utf8(bytes) } -> std::same_as<void>;
                      }) {
            auto bytes = current_.utf8_remaining();
            std::size_t offset = 1;
            auto column = column_ + 1;
            while (offset < bytes.size()) {
                auto c = static_cast<unsigned char>(bytes[offset]);
                if (c == '"' || c == '\\' || c == 0)
                    break;
                if (c < 0x80) {
                    ++offset;
                } else {
                    char32_t point;
                    auto width = unicode_detail::decode_char(bytes.substr(offset), point);
                    if (!width)
                        break;  // read_ reports the error at the first invalid byte.
                    offset += *width;
                }
                if (c == '\n') {
                    ++line_;
                    column = 0;
                } else {
                    ++column;
                }
            }
            column_ = column;
            current_.advance_validated_utf8(offset);
            auto result = read_();
            if (!result)
                return std::unexpected(std::move(result.error()));
            return bytes.substr(1, offset - 1);
        } else {
            auto advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            auto begin = current_.utf8_remaining();
            while (character_ != '\\' && character_ != '"' && character_ != 0) {
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
            }
            return begin.substr(0, begin.size() - current_.utf8_remaining().size());
        }
    }

    std::expected<void, StarException> parse_string_(bool key = false) {
        if (character_ != '"')
            return error_("bad string, should be '\"'");
        std::expected<void, StarException> advanced;
        CharArray text;
        if constexpr (json_utf8_view_input<InputIterator>) {
            auto prefix = string_prefix_();
            if (!prefix)
                return std::unexpected(std::move(prefix.error()));
            auto bytes = *prefix;
            if (character_ == '"') {
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
                return key ? stream_.object_key_utf8(bytes) : stream_.put_string_utf8(bytes);
            }
            auto decoded = for_each_codepoint(bytes, [&](char32_t point, std::size_t, std::size_t) {
                text += point;
            });
            if (!decoded)
                return std::unexpected(std::move(decoded.error()));
        } else {
            advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        while (true) {
            if (character_ == '\\') {
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
                if (character_ == 'u') {
                    auto codepoint = read_hex_escape_();
                    if (!codepoint)
                        return std::unexpected(std::move(codepoint.error()));
                    if (is_utf16_lead_surrogate(*codepoint)) {
                        auto checked = check_('\\');
                        if (!checked)
                            return std::unexpected(std::move(checked.error()));
                        checked = check_('u');
                        if (!checked)
                            return std::unexpected(std::move(checked.error()));
                        auto trail = read_hex_digits_();
                        if (!trail)
                            return std::unexpected(std::move(trail.error()));
                        codepoint = utf32_from_utf16_surrogate_pair(*codepoint, *trail);
                        if (!codepoint)
                            return std::unexpected(std::move(codepoint.error()));
                    }
                    text += *codepoint;
                } else {
                    switch (character_) {
                        case '"':
                            text += '"';
                            break;
                        case '\\':
                            text += '\\';
                            break;
                        case '/':
                            text += '/';
                            break;
                        case 'b':
                            text += '\b';
                            break;
                        case 'f':
                            text += '\f';
                            break;
                        case 'n':
                            text += '\n';
                            break;
                        case 'r':
                            text += '\r';
                            break;
                        case 't':
                            text += '\t';
                            break;
                        default:
                            return std::unexpected(
                                JsonParserException("bad string escape character"));
                    }
                    advanced = next_();
                    if (!advanced)
                        return std::unexpected(std::move(advanced.error()));
                }
            } else if (character_ == '"') {
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
                return key ? stream_.object_key(text) : stream_.put_string(text);
            } else if (character_ == 0) {
                return std::unexpected(
                    JsonParserException("unexpected end of stream reading string!"));
            } else {
                text += character_;
                advanced = next_();
                if (!advanced)
                    return std::unexpected(std::move(advanced.error()));
            }
        }
    }

    std::expected<char32_t, StarException> read_hex_escape_() {
        auto advanced = next_();
        if (!advanced)
            return std::unexpected(std::move(advanced.error()));
        return read_hex_digits_();
    }

    std::expected<char32_t, StarException> read_hex_digits_() {
        char32_t codeunit = 0;
        for (unsigned i = 0; i < 4; ++i) {
            unsigned digit;
            if (character_ >= U'0' && character_ <= U'9')
                digit = character_ - U'0';
            else if (character_ >= U'a' && character_ <= U'f')
                digit = character_ - U'a' + 10;
            else if (character_ >= U'A' && character_ <= U'F')
                digit = character_ - U'A' + 10;
            else
                return std::unexpected(
                    JsonParserException("expected hexadecimal digit in unicode escape"));
            codeunit = (codeunit << 4) | digit;
            auto advanced = next_();
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
        }
        return codeunit;
    }

    std::expected<void, StarException> check_(char32_t c) {
        if (character_ == 0)
            return error_("unexpected end of stream parsing word");
        if (character_ != c)
            return error_("unexpected character in word");
        return next_();
    }

    std::expected<void, StarException> white_() {
        CharArray buffer;
        std::string_view begin;
        if constexpr (retainWhitespace && json_utf8_view_input<InputIterator>)
            begin = current_.utf8_remaining();
        auto consume = [&]() -> std::expected<void, StarException> {
            if constexpr (retainWhitespace && !json_utf8_view_input<InputIterator>)
                buffer += character_;
            return next_();
        };
        while (current_ != end_) {
            if (character_ == '/') {
                auto consumed = consume();
                if (!consumed)
                    return std::unexpected(std::move(consumed.error()));
                if (character_ == '/') {
                    do {
                        consumed = consume();
                        if (!consumed)
                            return std::unexpected(std::move(consumed.error()));
                    } while (current_ != end_ && character_ != '\n');
                } else if (character_ == '*') {
                    consumed = consume();
                    if (!consumed)
                        return std::unexpected(std::move(consumed.error()));
                    while (current_ != end_) {
                        auto c = character_;
                        consumed = consume();
                        if (!consumed)
                            return std::unexpected(std::move(consumed.error()));
                        if (c == '*' && character_ == '/') {
                            consumed = consume();
                            if (!consumed)
                                return std::unexpected(std::move(consumed.error()));
                            break;
                        }
                        if (c != '*' && current_ == end_)
                            return error_("/* comment has no matching */");
                    }
                } else {
                    return error_(
                        "/ character in whitespace is not followed by '/' or '*', invalid comment");
                }
            } else if (is_space_(character_)) {
                auto consumed = consume();
                if (!consumed)
                    return std::unexpected(std::move(consumed.error()));
            } else {
                break;
            }
        }
        if constexpr (retainWhitespace) {
            if constexpr (json_utf8_view_input<InputIterator>) {
                auto count = begin.size() - current_.utf8_remaining().size();
                if (count != 0)
                    return stream_.put_whitespace_utf8(begin.substr(0, count));
            } else if (!buffer.empty()) {
                return stream_.put_whitespace(buffer);
            }
        }
        return {};
    }

    static bool is_space_(char32_t c) {
        return c == 0x20 || c == 0x09 || c == 0x0a || c == 0x0d || c == 0xfeff;
    }

    char32_t character_ = 0;
    InputIterator current_;
    InputIterator end_;
    std::size_t line_ = 0;
    std::size_t column_ = 0;
    JsonStream& stream_;
};

// Write JSON through JsonStream interface.
// Escaped object keys are an explicit opt-in; ordinary JSON output retains its
// historical raw-key spelling and first-NUL truncation.
template <typename OutputIterator, bool utf8 = false, bool escapeObjectKeys = false>
requires json_output_iterator<OutputIterator, std::conditional_t<utf8, char, char32_t>>
class JsonWriter : public JsonStream {
public:
    JsonWriter(OutputIterator out, unsigned pretty = 0) : output_(out), pretty_(pretty) {}
    std::expected<void, StarException> begin_object() override {
        auto r = start_value_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        parserState_.push_back(Object);
        return write_('{');
    }
    std::expected<void, StarException> object_key(std::span<char32_t const> s) override {
        if (state_() != ObjectElement)
            parserState_.push_back(ObjectElement);
        auto r = indent_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        if constexpr (escapeObjectKeys) {
            r = quoted_(s);
            if (!r)
                return std::unexpected(std::move(r.error()));
            return pretty_ ? write_(' ') : std::expected<void, StarException>{};
        }
        r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        for (std::size_t i = 0; i < s.size() && s[i]; ++i) {
            r = write_(s[i]);
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        return pretty_ ? write_(' ') : std::expected<void, StarException>{};
    }
    std::expected<void, StarException> object_key_utf8(std::string_view bytes) override {
        auto prefix = validated_prefix_<true>(bytes);
        if (!prefix)
            return std::unexpected(std::move(prefix.error()));
        if (state_() != ObjectElement)
            parserState_.push_back(ObjectElement);
        auto r = indent_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        if constexpr (escapeObjectKeys) {
            r = put_string_utf8(bytes);
            if (!r)
                return std::unexpected(std::move(r.error()));
            return pretty_ ? write_(' ') : std::expected<void, StarException>{};
        }
        r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        // Object keys historically bypass value escaping and stop at the first
        // NUL. Validate the entire key above, including that unprinted suffix.
        r = utf8_text_(bytes.substr(0, *prefix));
        if (!r)
            return std::unexpected(std::move(r.error()));
        r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        return pretty_ ? write_(' ') : std::expected<void, StarException>{};
    }
    std::expected<void, StarException> end_object() override {
        bool nonempty = state_() == ObjectElement;
        pop_(Object);
        if (nonempty) {
            auto r = indent_();
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        return write_('}');
    }
    std::expected<void, StarException> begin_array() override {
        auto r = start_value_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        parserState_.push_back(Array);
        return write_('[');
    }
    std::expected<void, StarException> end_array() override {
        pop_(Array);
        return write_(']');
    }
    std::expected<void, StarException> put_string(std::span<char32_t const> s) override {
        auto r = start_value_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        return quoted_(s);
    }
    std::expected<void, StarException> put_string_utf8(std::string_view bytes) override {
        // Preserve wide_string's all-or-nothing validation before start_value_() or any
        // output, but do not inspect later JSON values before earlier output.
        auto prefix = validated_prefix_<false>(bytes);
        if (!prefix)
            return std::unexpected(std::move(prefix.error()));
        auto r = start_value_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        auto count = *prefix;
        while (!bytes.empty()) {
            if (count != 0) {
                r = utf8_text_(bytes.substr(0, count));
                if (!r)
                    return std::unexpected(std::move(r.error()));
                bytes.remove_prefix(count);
                if (bytes.empty())
                    break;
            }
            r = escaped_(static_cast<unsigned char>(bytes.front()));
            if (!r)
                return std::unexpected(std::move(r.error()));
            bytes.remove_prefix(1);
            count = 0;
            while (count < bytes.size() && !needs_escape_(bytes[count]))
                ++count;
        }
        return write_('"');
    }
    std::expected<void, StarException> put_double(std::string_view s) override {
        auto r = start_value_();
        if (!r)
            return std::unexpected(std::move(r.error()));
        return ascii_text_(s);
    }
    std::expected<void, StarException> put_integer(std::string_view s) override {
        return put_double(s);
    }
    std::expected<void, StarException> put_boolean(bool b) override {
        return put_double(b ? "true" : "false");
    }
    std::expected<void, StarException> put_null() override {
        return put_double("null");
    }
    std::expected<void, StarException> put_whitespace(std::span<char32_t const> s) override {
        return text_(s);
    }
    std::expected<void, StarException> put_whitespace_utf8(std::string_view bytes) override {
        auto valid = utf8_length(bytes);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        return utf8_text_(bytes);
    }
    std::expected<void, StarException> put_colon() override {
        auto r = write_(':');
        if (!r)
            return std::unexpected(std::move(r.error()));
        return pretty_ ? write_(' ') : std::expected<void, StarException>{};
    }
    std::expected<void, StarException> put_comma() override {
        return write_(',');
    }
private:
    enum State { Top, Object, ObjectElement, Array, ArrayElement };
    static bool needs_escape_(unsigned char c) {
        return c < 0x20 || c == '"' || c == '\\';
    }
    // Validate the whole token before writing, returning its first verbatim run.
    // A raw key stops at NUL, but the suffix must still be valid UTF-8.
    template <bool rawKey>
    static std::expected<std::size_t, StarException> validated_prefix_(std::string_view bytes) {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            auto c = static_cast<unsigned char>(bytes[offset]);
            if (rawKey ? c == 0 : needs_escape_(c)) {
                auto valid = utf8_length(bytes.substr(offset + 1));
                if (!valid)
                    return std::unexpected(std::move(valid.error()));
                break;
            }
            if (c < 0x80) {
                ++offset;
            } else {
                char32_t point;
                auto width = unicode_detail::decode_char(bytes.substr(offset), point);
                if (!width)
                    return std::unexpected(unicode_detail::decode_exception(width.error()));
                offset += *width;
            }
        }
        return offset;
    }
    std::expected<void, StarException> quoted_(std::span<char32_t const> s) {
        auto r = write_('"');
        if (!r)
            return std::unexpected(std::move(r.error()));
        for (std::size_t i = 0; i < s.size(); ++i) {
            auto r = escaped_(s[i]);
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        return write_('"');
    }
    std::expected<void, StarException> escaped_(char32_t c) {
        std::u32string_view escape;
        switch (c) {
            case '"':
                escape = U"\\\"";
                break;
            case '\\':
                escape = U"\\\\";
                break;
            case '\b':
                escape = U"\\b";
                break;
            case '\f':
                escape = U"\\f";
                break;
            case '\n':
                escape = U"\\n";
                break;
            case '\r':
                escape = U"\\r";
                break;
            case '\t':
                escape = U"\\t";
                break;
            default:
                break;
        }
        if (!escape.empty())
            return text_(escape);
        if (c < 0x20) {
            constexpr char32_t DIGITS[] = U"0123456789abcdef";
            char32_t encoded[] = {U'\\', U'u', U'0', U'0', DIGITS[c >> 4], DIGITS[c & 0xf]};
            return text_(encoded);
        }
        if (c > 0x10ffff)
            return std::unexpected(
                UnicodeException("Invalid codepoint passed to utf32ToUtf16SurrogatePair"));
        return write_(c);
    }
    std::expected<void, StarException> text_(std::span<char32_t const> s) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            auto r = write_(s[i]);
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        return {};
    }
    std::expected<void, StarException> ascii_text_(std::string_view s) {
        if constexpr (utf8)
            return utf8_text_(s);
        for (unsigned char c : s) {
            auto r = write_(c);
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        return {};
    }
    // bytes have already passed complete-string UTF-8 validation.
    std::expected<void, StarException> utf8_text_(std::string_view bytes) {
        if constexpr (utf8) {
            if constexpr (json_append_output<OutputIterator>) {
                return output_.append(bytes);
            } else {
                for (char c : bytes) {
                    auto r = write_byte_(c);
                    if (!r)
                        return std::unexpected(std::move(r.error()));
                }
            }
        } else {
            return for_each_codepoint(bytes, [&](char32_t point, std::size_t, std::size_t) {
                return write_(point);
            });
        }
        return {};
    }
    std::expected<void, StarException> start_value_() {
        if (state_() == ArrayElement && pretty_)
            return write_(' ');
        if (state_() == Array)
            parserState_.push_back(ArrayElement);
        return {};
    }
    std::expected<void, StarException> indent_() {
        if (pretty_) {
            auto r = write_('\n');
            if (!r)
                return std::unexpected(std::move(r.error()));
        }
        for (unsigned i = 0; i < parserState_.size() / 2; ++i)
            for (unsigned j = 0; j < pretty_; ++j) {
                auto r = write_(' ');
                if (!r)
                    return std::unexpected(std::move(r.error()));
            }
        return {};
    }
    void pop_(State target) {
        while (!parserState_.empty()) {
            auto last = parserState_.back();
            parserState_.pop_back();
            if (last == target)
                return;
        }
    }
    State state_() const {
        return parserState_.empty() ? Top : parserState_.back();
    }
    std::expected<void, StarException> write_(char32_t c) {
        if constexpr (utf8) {
            if (c < 0x80)
                return write_byte_(static_cast<char>(c));
            char bytes[4];
            auto width = utf8_encode_char(std::span<char>(bytes), c);
            if (!width)
                return std::unexpected(std::move(width.error()));
            return utf8_text_(std::string_view(bytes, *width));
        } else {
            if constexpr (json_push_output<OutputIterator, char32_t>) {
                return output_.push(c);
            } else {
                *output_ = c;
                ++output_;
                return {};
            }
        }
    }
    std::expected<void, StarException> write_byte_(char c) {
        if constexpr (json_push_output<OutputIterator, char>) {
            return output_.push(c);
        } else {
            *output_ = c;
            ++output_;
            return {};
        }
    }
    OutputIterator output_;
    unsigned pretty_;
    std::vector<State> parserState_;
};
}  // namespace Star

export module star.json_parser;

export namespace Star {
using ::Star::json_append_output;
using ::Star::json_input_adapter;
using ::Star::json_input_iterator;
using ::Star::json_output_iterator;
using ::Star::json_push_output;
using ::Star::json_utf8_view_input;
using ::Star::json_write_output;
using ::Star::JsonParser;
using ::Star::JsonParserException;
using ::Star::JsonParserExceptionTag;
using ::Star::JsonParseType;
using ::Star::JsonStream;
using ::Star::JsonWriter;
}  // namespace Star
