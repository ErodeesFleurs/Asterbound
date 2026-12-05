module;
import std;

namespace Star {

// Ordinary diagnostic representations stay on the stack; only longer text spills.
class TextBuffer {
public:
    using value_type = char;

    void append(std::string_view text) {
        if (text.empty())
            return;
        if (dynamic_.empty() && text.size() <= inline_.size() - size_) {
            std::copy_n(text.data(), text.size(), inline_.data() + size_);
            size_ += text.size();
            return;
        }
        if (dynamic_.empty()) {
            dynamic_.reserve(std::max(inline_.size() * 2, size_ + text.size()));
            dynamic_.assign(inline_.data(), size_);
        }
        dynamic_.append(text);
    }

    void push_back(char value) {
        append(std::string_view(&value, 1));
    }

    std::string_view view() const& {
        if (!dynamic_.empty())
            return dynamic_;
        return {inline_.data(), size_};
    }

    std::string_view view() const&& = delete;

    std::string str() && {
        if (!dynamic_.empty())
            return std::move(dynamic_);
        return std::string(inline_.data(), size_);
    }
private:
    std::array<char, 512> inline_;
    std::size_t size_ = 0;
    std::string dynamic_;
};

namespace text_detail {

// Reject conversions to unrelated owners (for example primitive -> Json).
// Exact owner overloads and constrained generic writers still win ADL.
template <typename T>
void write_text(TextBuffer&, T const&) = delete;

template <typename T>
concept adl_text_writable =
    requires(TextBuffer& output, T const& value) { write_text(output, value); };

template <adl_text_writable T>
decltype(auto) write_adl_text(TextBuffer& output, T const& value) {
    return write_text(output, value);
}

// Test the formatter operation itself. In particular, do not ask whether a
// project TextFormatter is formattable while deciding its own write_text hook.
template <typename T>
concept standard_text_writable =
    requires(std::formatter<std::remove_cvref_t<T>>& formatter,
             std::formatter<std::remove_cvref_t<T>> const& constFormatter, T const& value,
             std::format_parse_context& parseContext, std::format_context& context) {
        std::formatter<std::remove_cvref_t<T>>{};
        { formatter.parse(parseContext) } -> std::same_as<std::format_parse_context::iterator>;
        { constFormatter.format(value, context) } -> std::same_as<std::format_context::iterator>;
    };

template <typename T>
concept scalar_enum_text_writable = std::is_enum_v<T> && requires(T const& value) { +value; } &&
                                    standard_text_writable<decltype(+std::declval<T const&>())>;

template <typename T>
struct StandardSmartPointer : std::false_type {};

template <typename T>
struct StandardSmartPointer<std::shared_ptr<T>> : std::true_type {};

template <typename T, typename Deleter>
struct StandardSmartPointer<std::unique_ptr<T, Deleter>> : std::true_type {};

template <typename T>
concept smart_pointer_text_writable =
    StandardSmartPointer<std::remove_cvref_t<T>>::value &&
    requires(T const& value) { static_cast<void const volatile*>(value.get()); };

}  // namespace text_detail

inline void append_text(TextBuffer& output, std::string_view value) {
    output.append(value);
}

template <typename T>
requires text_detail::adl_text_writable<T>
decltype(auto) append_text(TextBuffer& output, T const& value) {
    return text_detail::write_adl_text(output, value);
}

template <typename T>
requires(!text_detail::adl_text_writable<T>) &&
        (text_detail::standard_text_writable<T> || text_detail::scalar_enum_text_writable<T> ||
         text_detail::smart_pointer_text_writable<T>)
void append_text(TextBuffer& output, T const& value) {
    using Value = std::remove_cvref_t<T>;
    if constexpr (std::same_as<Value, bool>) {
        output.push_back(value ? '1' : '0');
    } else if constexpr (std::same_as<Value, signed char> || std::same_as<Value, unsigned char>) {
        output.push_back(static_cast<char>(value));
    } else if constexpr (std::floating_point<Value>) {
        std::format_to(std::back_inserter(output), "{:.6g}", value);
    } else if constexpr (text_detail::scalar_enum_text_writable<Value>) {
        std::format_to(std::back_inserter(output), "{}", +value);
    } else if constexpr (std::same_as<Value, std::nullptr_t>) {
        output.append("nullptr");
    } else if constexpr (text_detail::smart_pointer_text_writable<Value>) {
        if (!value) {
            output.push_back('0');
        } else {
            std::format_to(std::back_inserter(output), "{}",
                           const_cast<void const*>(static_cast<void const volatile*>(value.get())));
        }
    } else if constexpr (std::is_pointer_v<Value> && std::is_void_v<std::remove_pointer_t<Value>>) {
        if (!value)
            output.push_back('0');
        else
            std::format_to(std::back_inserter(output), "{}", value);
    } else if constexpr (std::same_as<Value, std::string> ||
                         (std::is_pointer_v<Value> &&
                          std::same_as<std::remove_const_t<std::remove_pointer_t<Value>>, char>)) {
        output.append(value);
    } else {
        std::format_to(std::back_inserter(output), "{}", value);
    }
}

template <typename T>
concept text_writable =
    requires(TextBuffer& output, T const& value) { append_text(output, value); };

template <typename T>
concept nonfallible_text_writable = requires(TextBuffer& output, T const& value) {
    { append_text(output, value) } -> std::same_as<void>;
};

template <typename T>
concept nonfallible_text_writer =
    text_detail::adl_text_writable<T> && requires(TextBuffer& output, T const& value) {
        { text_detail::write_adl_text(output, value) } -> std::same_as<void>;
    };

// Compose the standard string formatter so alignment, width and precision are
// preserved without allocating a string for short project representations.
struct TextFormatter {
    constexpr auto parse(std::format_parse_context& context) {
        return stringFormatter_.parse(context);
    }

    void set_debug_format() = delete;

    template <typename T, typename Context>
    requires nonfallible_text_writer<T>
    auto format(T const& value, Context& context) const -> typename Context::iterator {
        TextBuffer output;
        text_detail::write_adl_text(output, value);
        return stringFormatter_.format(output.view(), context);
    }
private:
    std::formatter<std::string_view> stringFormatter_;
};

}  // namespace Star

export module star.text_formatter;

export namespace Star {
using ::Star::TextBuffer;
using ::Star::TextFormatter;
using ::Star::append_text;
using ::Star::text_writable;
using ::Star::nonfallible_text_writable;
using ::Star::nonfallible_text_writer;
}  // namespace Star
