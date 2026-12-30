import star.memory;
import star.text_formatter;
import star.string;
import star.string_view;
import star.hash;
import star.unicode;
import star.list;
import star.format;
import std;
#include <re2/re2.h>
import star.byte_array;
import star.algorithm;
import star.pythonic;

namespace Star {
namespace {
// Only for validated UTF-8: ASCII case folding leaves multibyte sequences intact.
bool folded_equal(unsigned char left, unsigned char right) {
    return String::to_lower(left) == String::to_lower(right);
}

// Match reverse()'s validation direction without materializing a reversed owner.
std::expected<void, StarException> validate_reverse(std::string_view bytes) {
    auto cursor = Utf8Cursor::end(bytes);
    while (cursor.offset() != 0) {
        if (auto moved = cursor.retreat(); !moved)
            return moved;
    }
    return {};
}

struct StringByteBounds {
    std::size_t length = 0;
    std::size_t start;
    std::size_t stop;
};

std::expected<StringByteBounds, StarException>
string_byte_bounds(std::string_view bytes, std::size_t position, std::size_t count) {
    StringByteBounds bounds{0, bytes.size(), bytes.size()};
    if (auto scanned = for_each_codepoint(bytes,
                                          [&](Utf32Type, std::size_t offset, std::size_t) {
                                              if (bounds.length == position)
                                                  bounds.start = offset;
                                              if (bounds.length >= position &&
                                                  bounds.length - position == count)
                                                  bounds.stop = offset;
                                              ++bounds.length;
                                          });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return bounds;
}

// Overflow remains the ordinary terminal standard-storage capacity failure.
// Reserving SIZE_MAX asks the storage to report it without wrapping the sum.
std::size_t byte_size_sum(std::size_t left, std::size_t right) {
    auto maximum = std::numeric_limits<std::size_t>::max();
    return right > maximum - left ? maximum : left + right;
}

// The caller reserves space for the full, nonempty repetition.
void append_repeated(std::string& output, std::string_view unit, std::size_t count) {
    if (unit.size() == 1) {
        output.append(count, unit.front());
    } else {
        auto start = output.size();
        output.append(unit);
        auto repeatedSize = count * unit.size();
        for (auto filled = unit.size(); filled < repeatedSize;) {
            auto chunk = std::min(filled, repeatedSize - filled);
            output.append(output, start, chunk);
            filled += chunk;
        }
    }
}

std::expected<String, StarException> repeat_bytes(std::string_view unit, std::size_t count,
                                                  std::string_view base = {},
                                                  bool padLeft = false) {
    std::string output;
    if (count > (output.max_size() - base.size()) / unit.size())
        return std::unexpected(StringException("Repeated text exceeds string capacity"));
    output.reserve(count * unit.size() + base.size());
    if (!padLeft && !base.empty())
        output.append(base);
    append_repeated(output, unit, count);
    if (padLeft && !base.empty())
        output.append(base);
    return String(std::move(output));
}

std::expected<String, StarException> padded_string(String const& base, std::size_t target,
                                                   String const& filler, bool padLeft) {
    auto fillLength = filler.size();
    if (!fillLength)
        return std::unexpected(std::move(fillLength.error()));
    if (*fillLength == 0)
        return base;
    auto length = base.size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    if (target <= *length)
        return base;
    auto count = 1 + (target - *length - 1) / *fillLength;
    return repeat_bytes(filler.utf8(), count, base.utf8(), padLeft);
}
}  // namespace
bool String::is_space(Char c) {
    return c == 0x20 || c == 9 || c == 10 || c == 13 || c == 0xfeff;
}
bool String::is_ascii_number(Char c) {
    return c >= '0' && c <= '9';
}
bool String::is_ascii_letter(Char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
String::Char String::to_lower(Char c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}
String::Char String::to_upper(Char c) {
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}
bool String::char_equal(Char a, Char b, CaseSensitivity cs) {
    return cs == CaseInsensitive ? to_lower(a) == to_lower(b) : a == b;
}
std::expected<String, StarException> String::join_with(String const& join, String const& left,
                                                       String const& right) {
    String result = left;
    if (auto appended = append_joined_(result, join, right); !appended)
        return std::unexpected(std::move(appended.error()));
    return result;
}

std::expected<void, StarException> String::append_joined_(String& accumulator, String const& join,
                                                          String const& right) {
    if (accumulator.empty()) {
        accumulator = right;
        return {};
    }
    if (right.empty())
        return {};
    auto leftJoined = accumulator.ends_with(join);
    if (!leftJoined)
        return std::unexpected(std::move(leftJoined.error()));
    auto rightJoined = right.starts_with(join);
    if (!rightJoined)
        return std::unexpected(std::move(rightJoined.error()));
    std::size_t skip = 0;
    if (*leftJoined && *rightJoined) {
        // The old right.substr() eagerly validated right even for an empty join.
        if (auto validated = right.size(); !validated)
            return std::unexpected(std::move(validated.error()));
        skip = join.utf8_size();
    }
    bool insertJoin = !*leftJoined && !*rightJoined;
    if (insertJoin)
        accumulator.append(join);
    accumulator.append(std::string_view(right.string_).substr(skip));
    return {};
}
String::String() = default;
String::String(String const& s) = default;
String::String(String&& s) noexcept = default;
String::String(std::string const& s) : string_(s) {}
String::String(std::string&& s) noexcept : string_(std::move(s)) {}
std::expected<String, StarException> String::from_wstring(std::wstring_view text) {
    static_assert(sizeof(wchar_t) == 2 || sizeof(wchar_t) == 4);
    String result;
    result.reserve(text.size());
    for (std::size_t i = 0; i != text.size(); ++i) {
        auto point = static_cast<Char>(text[i]);
        if constexpr (sizeof(wchar_t) == 2) {
            if (is_utf16_lead_surrogate(point)) {
                if (++i == text.size())
                    return std::unexpected(UnicodeException("Missing UTF-16 trail surrogate"));
                auto combined = utf32_from_utf16_surrogate_pair(point, static_cast<Char>(text[i]));
                if (!combined)
                    return std::unexpected(std::move(combined.error()));
                point = *combined;
            }
        }
        if (is_utf16_lead_surrogate(point) || is_utf16_trail_surrogate(point))
            return std::unexpected(UnicodeException("Isolated surrogate in native wide string"));
        if (auto appended = result.append(point); !appended)
            return std::unexpected(std::move(appended.error()));
    }
    return result;
}
std::expected<String, StarException> String::create(std::u32string_view text) {
    String result;
    result.reserve(text.size());
    if (auto appended = result.append(text); !appended)
        return std::unexpected(std::move(appended.error()));
    return result;
}
std::expected<String, StarException> String::create(Char point, std::size_t count) {
    if (count == 0)
        return String();
    char bytes[4];
    auto length = utf8_encode_char(bytes, point);
    if (!length)
        return std::unexpected(std::move(length.error()));
    return repeat_bytes(std::string_view(bytes, *length), count);
}
std::expected<String, StarException> String::create(Char point) {
    return create(point, 1);
}
std::string const& String::utf8() const& {
    return string_;
}
std::string String::utf8() && noexcept {
    return std::move(string_);
}
std::string String::utf8() const&& {
    return string_;
}
std::string String::take_utf8() {
    return std::exchange(string_, {});
}
ByteArray String::utf8_bytes() const {
    return ByteArray(std::span<char const>(string_));
}
std::size_t String::utf8_size() const {
    return string_.size();
}
std::expected<std::wstring, StarException> String::to_wstring() const {
    std::wstring result;
    result.reserve(string_.size());
    if (auto scanned = for_each_codepoint(string_,
                                          [&](Char point, std::size_t,
                                              std::size_t) -> std::expected<void, StarException> {
                                              if (is_utf16_lead_surrogate(point) ||
                                                  is_utf16_trail_surrogate(point))
                                                  return std::unexpected(UnicodeException(
                                                      "Surrogate is not a Unicode scalar value"));
                                              if constexpr (sizeof(wchar_t) == 2) {
                                                  if (point >= 0x10000) {
                                                      point -= 0x10000;
                                                      result.push_back(static_cast<wchar_t>(
                                                          0xd800 + (point >> 10)));
                                                      result.push_back(static_cast<wchar_t>(
                                                          0xdc00 + (point & 0x3ff)));
                                                      return {};
                                                  }
                                              }
                                              result.push_back(static_cast<wchar_t>(point));
                                              return {};
                                          });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return result;
}
std::expected<String::WideString, StarException> String::wide_string() const {
    auto first = begin();
    if (!first)
        return std::unexpected(std::move(first.error()));
    WideString result;
    result.reserve(string_.size());
    for (auto it = *first; it != end(); ++it)
        result.push_back(*it);
    return result;
}
std::expected<String::const_iterator, StarException> String::begin() const& {
    return const_iterator::create(string_.begin(), string_.end());
}
String::const_iterator String::end() const& {
    return const_iterator::end(string_.end());
}
std::expected<std::size_t, StarException> String::size() const {
    return utf8_length(std::string_view(string_));
}
std::expected<std::size_t, StarException> String::length() const {
    return size();
}
void String::clear() {
    string_.clear();
}
void String::reserve(std::size_t n) {
    string_.reserve(n);
}
bool String::empty() const {
    return string_.empty();
}
std::expected<String::Char, StarException> String::operator[](std::size_t index) const {
    return StringView(*this).at(index);
}
std::expected<String::Char, StarException> String::at(std::size_t index) const {
    Char result{};
    std::size_t position = 0;
    if (auto scanned = for_each_codepoint(std::string_view(string_),
                                          [&](Char point, std::size_t, std::size_t) {
                                              if (position == index)
                                                  result = point;
                                              ++position;
                                          });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    if (index >= position)
        return std::unexpected(
            OutOfRangeException(Star::format("Out of range in String::at({})", index)));
    return result;
}
CaseInsensitiveString::CaseInsensitiveString() : hash_(PLHasher().hash()) {}
std::expected<CaseInsensitiveStringView, StarException>
CaseInsensitiveStringView::create(String const& string) {
    return create(std::string_view(string.utf8()));
}
std::expected<CaseInsensitiveStringView, StarException>
CaseInsensitiveStringView::create(std::string_view bytes) {
    PLHasher hash;
    if (auto scanned =
            for_each_codepoint(bytes, [&](Utf32Type point, std::size_t,
                                          std::size_t) { hash.put(String::to_lower(point)); });
        !scanned)
        return std::unexpected(std::move(scanned.error()));
    return CaseInsensitiveStringView(bytes, hash.hash());
}
std::expected<CaseInsensitiveString, StarException> CaseInsensitiveString::create(String string) {
    auto validated = CaseInsensitiveStringView::create(string);
    if (!validated)
        return std::unexpected(std::move(validated.error()));
    return CaseInsensitiveString(std::move(string), validated->hash());
}
bool CaseInsensitiveStringCompare::operator()(CaseInsensitiveStringView const& lhs,
                                              CaseInsensitiveStringView const& rhs) const {
    return std::ranges::equal(lhs.utf8(), rhs.utf8(), folded_equal);
}
bool operator==(CaseInsensitiveString const& lhs, CaseInsensitiveString const& rhs) {
    return CaseInsensitiveStringCompare()(lhs, rhs);
}
namespace {
std::expected<String, StarException> transform_ascii(String const& source, auto convert) {
    if (auto validated = source.size(); !validated)
        return std::unexpected(std::move(validated.error()));
    std::string result;
    result.resize_and_overwrite(source.utf8_size(), [&](auto output, std::size_t size) noexcept {
        std::ranges::transform(source.utf8(), output, convert);
        return size;
    });
    return String(std::move(result));
}
}  // namespace

std::expected<String, StarException> String::to_upper() const {
    return transform_ascii(*this, [](unsigned char byte) {
        return static_cast<char>(String::to_upper(byte));
    });
}
std::expected<String, StarException> String::to_lower() const {
    return transform_ascii(*this, [](unsigned char byte) {
        return static_cast<char>(String::to_lower(byte));
    });
}
std::expected<String, StarException> String::title_case() const {
    auto first = begin();
    if (!first)
        return std::unexpected(std::move(first.error()));
    String result;
    result.reserve(string_.size());
    bool capNext = true;
    for (auto it = *first; it != end(); ++it) {
        if (auto appended = result.append(capNext ? to_upper(*it) : to_lower(*it)); !appended)
            return std::unexpected(std::move(appended.error()));
        capNext = *it > std::numeric_limits<unsigned char>::max() ||
                  !std::isalpha(static_cast<unsigned char>(*it));
    }
    return result;
}
std::expected<bool, StarException> String::ends_with(String const& suffix,
                                                     CaseSensitivity cs) const {
    return StringView(*this).ends_with(suffix, cs);
}
std::expected<bool, StarException> String::ends_with(Char point, CaseSensitivity cs) const {
    return StringView(*this).ends_with(point, cs);
}
std::expected<bool, StarException> String::starts_with(String const& prefix,
                                                       CaseSensitivity cs) const {
    auto prefixLength = prefix.size();
    if (!prefixLength)
        return std::unexpected(std::move(prefixLength.error()));
    if (*prefixLength == 0)
        return true;
    if (auto length = size(); !length)
        return std::unexpected(std::move(length.error()));
    if (prefix.string_.size() > string_.size())
        return false;
    if (cs == CaseSensitive)
        return string_.starts_with(prefix.string_);
    return std::ranges::equal(std::string_view(string_).substr(0, prefix.string_.size()),
                              prefix.string_, folded_equal);
}
std::expected<bool, StarException> String::starts_with(Char point, CaseSensitivity cs) const {
    auto first = begin();
    if (!first)
        return std::unexpected(std::move(first.error()));
    return *first != end() && char_equal(**first, point, cs);
}
std::expected<String, StarException> String::reverse() const {
    auto cursor = Utf8Cursor::end(string_);
    String result;
    result.reserve(string_.size());
    while (cursor.offset() != 0) {
        if (auto moved = cursor.retreat(); !moved)
            return std::unexpected(std::move(moved.error()));
        auto point = cursor.read();
        if (!point)
            return std::unexpected(std::move(point.error()));
        if (auto appended = result.append(*point); !appended)
            return std::unexpected(std::move(appended.error()));
    }
    return result;
}
std::expected<String, StarException> String::rot13() const {
    return transform_ascii(*this, [](char byte) {
        if ((byte >= 'a' && byte <= 'm') || (byte >= 'A' && byte <= 'M'))
            byte += 13;
        else if ((byte >= 'n' && byte <= 'z') || (byte >= 'N' && byte <= 'Z'))
            byte -= 13;
        return byte;
    });
}
std::expected<StringList, StarException> String::split(Char point, std::size_t maxSplit) const {
    auto pattern = create(point);
    if (!pattern)
        return std::unexpected(std::move(pattern.error()));
    return split(*pattern, maxSplit);
}
std::expected<StringList, StarException> String::split(String const& pattern,
                                                       std::size_t maxSplit) const {
    // This overload has always operated on byte patterns, including raw UTF-8.
    StringList result;
    if (pattern.empty())
        return StringList(1, *this);
    std::size_t start = 0;
    for (;;) {
        auto stop = result.size() == maxSplit ? npos : string_.find(pattern.string_, start);
        result.push_back(
            String(std::string_view(string_).substr(start, stop == npos ? npos : stop - start)));
        if (stop == npos)
            return result;
        start = stop + pattern.string_.size();
    }
}
std::expected<StringList, StarException> String::rsplit(Char point, std::size_t maxSplit) const {
    auto pattern = create(point);
    if (!pattern)
        return std::unexpected(std::move(pattern.error()));
    return rsplit(*pattern, maxSplit);
}
std::expected<StringList, StarException> String::rsplit(String const& pattern,
                                                        std::size_t maxSplit) const {
    if (auto validated = validate_reverse(string_); !validated)
        return std::unexpected(std::move(validated.error()));
    if (auto patternValidated = validate_reverse(pattern.string_); !patternValidated)
        return std::unexpected(std::move(patternValidated.error()));
    if (pattern.empty())
        return StringList(1, *this);
    StringList result;
    std::size_t stop = string_.size();
    for (;;) {
        auto found = result.size() == maxSplit || stop < pattern.string_.size()
                         ? npos
                         : string_.rfind(pattern.string_, stop - pattern.string_.size());
        auto start = found == npos ? 0 : found + pattern.string_.size();
        result.push_back(String(std::string_view(string_).substr(start, stop - start)));
        if (found == npos)
            break;
        stop = found;
    }
    std::reverse(result.begin(), result.end());
    return result;
}
std::expected<StringList, StarException> String::split_any(String const& chars,
                                                           std::size_t maxSplit) const {
    Utf8Cursor cursor(string_);
    StringList result;
    std::size_t start = 0;
    bool done = false;
    while (!cursor.at_end()) {
        auto point = cursor.read();
        if (!point)
            return std::unexpected(std::move(point.error()));
        bool delimiter = false;
        if (!done) {
            auto match = chars.has_char_or_whitespace(*point);
            if (!match)
                return std::unexpected(std::move(match.error()));
            delimiter = *match;
        }
        if (delimiter) {
            if (start != cursor.offset())
                result.push_back(
                    String(std::string_view(string_).substr(start, cursor.offset() - start)));
        } else {
            if (result.size() == maxSplit)
                done = true;
        }
        if (auto moved = cursor.advance(); !moved)
            return std::unexpected(std::move(moved.error()));
        if (delimiter)
            start = cursor.offset();
    }
    if (start != string_.size())
        result.push_back(String(std::string_view(string_).substr(start)));
    return result;
}
std::expected<StringList, StarException> String::rsplit_any(String const& chars,
                                                            std::size_t maxSplit) const {
    if (auto validated = validate_reverse(string_); !validated)
        return std::unexpected(std::move(validated.error()));
    auto cursor = Utf8Cursor::end(string_);
    StringList result;
    std::size_t fieldEnd = string_.size();
    bool done = false;
    while (cursor.offset() != 0) {
        auto previousEnd = cursor.offset();
        if (auto moved = cursor.retreat(); !moved)
            return std::unexpected(std::move(moved.error()));
        auto point = cursor.read();
        if (!point)
            return std::unexpected(std::move(point.error()));
        bool delimiter = false;
        if (!done) {
            auto match = chars.has_char_or_whitespace(*point);
            if (!match)
                return std::unexpected(std::move(match.error()));
            delimiter = *match;
        }
        if (delimiter) {
            if (fieldEnd != previousEnd)
                result.push_back(
                    String(std::string_view(string_).substr(previousEnd, fieldEnd - previousEnd)));
            fieldEnd = cursor.offset();
        } else if (result.size() == maxSplit) {
            done = true;
        }
    }
    if (fieldEnd != 0)
        result.push_back(String(std::string_view(string_).substr(0, fieldEnd)));
    std::reverse(result.begin(), result.end());
    return result;
}
std::expected<StringList, StarException> String::split_lines(std::size_t maxSplit) const {
    return split_any("\r\n", maxSplit);
}
std::expected<StringList, StarException> String::split_whitespace(std::size_t maxSplit) const {
    return split_any("", maxSplit);
}
namespace {
template <bool fromEnd>
std::expected<String, StarException> extract_token(std::string& source, String const& delimiters) {
    std::string_view bytes(source);
    if constexpr (fromEnd) {
        // A malformed source takes priority over any delimiter error, in reverse order.
        if (auto validated = validate_reverse(bytes); !validated)
            return std::unexpected(std::move(validated.error()));
    }

    // Positions follow the scan direction: leading delimiters, token, separators,
    // then an untouched remainder. Do not mutate source while delimiters may alias it.
    auto backwards = String::const_iterator::end(source.cend());
    std::size_t position = fromEnd ? bytes.size() : 0;
    auto const limit = fromEnd ? 0 : bytes.size();
    std::size_t first = npos, last = npos, remainder = limit;
    while (position != limit) {
        auto before = position;
        String::Char point;
        if constexpr (fromEnd) {
            --backwards;
            point = *backwards;
            position = static_cast<std::size_t>(backwards.base() - source.cbegin());
        } else {
            auto width = utf8_decode_char(bytes.substr(position), point);
            if (!width)
                return std::unexpected(std::move(width.error()));
            position += *width;
        }
        auto match = delimiters.has_char_or_whitespace(point);
        if (!match)
            return std::unexpected(std::move(match.error()));
        if (*match) {
            if (first != npos && last == npos)
                last = before;
        } else if (first == npos) {
            first = before;
        } else if (last != npos) {
            remainder = before;
            if constexpr (!fromEnd) {
                // split_any stopped testing delimiters here, but still decoded the suffix.
                if (auto validated = utf8_length(bytes.substr(position)); !validated)
                    return std::unexpected(std::move(validated.error()));
            }
            break;
        }
    }

    if (first == npos) {
        if constexpr (fromEnd) {
            if (!source.empty())
                return std::unexpected(OutOfRangeException("No token in String::rextract"));
        }
        return String();
    }
    if (last == npos)
        last = limit;
    if constexpr (fromEnd)
        std::swap(first, last);
    if (remainder == limit) {
        source.erase(last);
        source.erase(0, first);
        return String(std::exchange(source, {}));
    }
    String token(bytes.substr(first, last - first));
    if constexpr (fromEnd)
        source.erase(remainder);
    else
        source.erase(0, remainder);
    return token;
}
}  // namespace
std::expected<String, StarException> String::extract(String const& chars) {
    return extract_token<false>(string_, chars);
}
std::expected<String, StarException> String::rextract(String const& chars) {
    return extract_token<true>(string_, chars);
}
std::expected<bool, StarException> String::contains(Char point) const {
    return StringView(*this).contains(point);
}
std::expected<bool, StarException> String::has_char_or_whitespace(Char point) const {
    return StringView(*this).has_char_or_whitespace(point);
}
std::expected<String, StarException> String::replace(String const& pattern, String const& value,
                                                     CaseSensitivity cs) const {
    if (auto length = size(); !length)
        return std::unexpected(std::move(length.error()));
    if (auto patternLength = pattern.size(); !patternLength)
        return std::unexpected(std::move(patternLength.error()));
    if (pattern.empty())
        return *this;
    String result;
    result.reserve(string_.size());
    std::string_view remaining(string_);
    for (;;) {
        std::size_t found;
        if (cs == CaseInsensitive) {
            auto match = std::ranges::search(remaining, pattern.string_, folded_equal);
            if (match.empty())
                break;
            found = static_cast<std::size_t>(match.begin() - remaining.begin());
        } else {
            found = remaining.find(pattern.string_);
            if (found == npos)
                break;
        }
        result.append(remaining.substr(0, found));
        result.append(value);
        remaining.remove_prefix(found + pattern.string_.size());
    }
    result.append(remaining);
    return result;
}
namespace {
enum class TrimEdges { Begin, End, Both };

std::expected<String, StarException> trim_edges(String const& source, String const& pattern,
                                                TrimEdges edges) {
    auto first = source.begin();
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto start = *first;
    auto stop = source.end();
    // trim() historically queries the suffix first. Membership in pattern is lazy.
    if (edges != TrimEdges::Begin) {
        while (stop != start) {
            auto previous = stop;
            --previous;
            auto match = pattern.has_char_or_whitespace(*previous);
            if (!match)
                return std::unexpected(std::move(match.error()));
            if (!*match)
                break;
            stop = previous;
        }
    }
    if (edges != TrimEdges::End) {
        while (start != stop) {
            auto match = pattern.has_char_or_whitespace(*start);
            if (!match)
                return std::unexpected(std::move(match.error()));
            if (!*match)
                break;
            ++start;
        }
    }
    return std::string_view(start.base(), stop.base());
}
}  // namespace
std::expected<String, StarException> String::trim_end(String const& pattern) const {
    return trim_edges(*this, pattern, TrimEdges::End);
}
std::expected<String, StarException> String::trim_begin(String const& pattern) const {
    return trim_edges(*this, pattern, TrimEdges::Begin);
}
std::expected<String, StarException> String::trim(String const& pattern) const {
    return trim_edges(*this, pattern, TrimEdges::Both);
}
std::expected<std::size_t, StarException> String::find(Char point, std::size_t pos,
                                                       CaseSensitivity cs) const {
    return StringView(*this).find(point, pos, cs);
}
std::expected<std::size_t, StarException> String::find(String const& pattern, std::size_t pos,
                                                       CaseSensitivity cs) const {
    return StringView(*this).find(pattern, pos, cs);
}
std::expected<std::size_t, StarException> String::rfind(Char point, CaseSensitivity cs) const {
    return StringView(*this).rfind(point, cs);
}
std::expected<std::size_t, StarException> String::rfind(String const& pattern,
                                                        CaseSensitivity cs) const {
    return StringView(*this).rfind(pattern, cs);
}
std::expected<std::size_t, StarException> String::find_first_of(String const& chars,
                                                                std::size_t pos) const {
    return StringView(*this).find_first_of(chars, pos);
}
std::expected<std::size_t, StarException> String::find_first_not_of(String const& chars,
                                                                    std::size_t pos) const {
    return StringView(*this).find_first_not_of(chars, pos);
}
std::expected<std::size_t, StarException> String::find_next_boundary(std::size_t index,
                                                                     bool backwards) const {
    return StringView(*this).find_next_boundary(index, backwards);
}
std::expected<String, StarException> String::slice(std::optional<int> start,
                                                   std::optional<int> stop, int step) const {
    auto length = size();
    if (!length)
        return std::unexpected(std::move(length.error()));
    auto plan = normalize_slice(*length, start, stop, step);
    if (!plan.count)
        return String{};

    if (*length == string_.size()) {
        if (step == 1)
            return String(std::string_view(string_).substr(plan.start, plan.count));
        std::string result;
        result.reserve(plan.count);
        auto index = plan.start;
        for (auto remaining = plan.count;;) {
            result.push_back(string_[index]);
            if (--remaining == 0)
                break;
            index = plan.reverse ? index - plan.stride : index + plan.stride;
        }
        return String(std::move(result));
    }

    // Every prefix boundary below belongs to the already validated input.
    auto boundary = [&](std::size_t index) {
        if (index <= *length - index)
            return std::ranges::next(const_iterator::end(string_.begin()),
                                     static_cast<std::ptrdiff_t>(index));
        return std::ranges::prev(end(), static_cast<std::ptrdiff_t>(*length - index));
    };
    auto current = boundary(plan.start);
    if (step == 1) {
        auto stopIndex = plan.start + plan.count;
        auto last = *length - stopIndex < plan.count
                        ? boundary(stopIndex)
                        : std::ranges::next(current, static_cast<std::ptrdiff_t>(plan.count));
        return String(std::string(current.base(), last.base()));
    }

    std::string result;
    result.reserve(plan.count);
    auto remaining = plan.count;
    for (;;) {
        auto next = std::ranges::next(current);
        result.append(current.base(), next.base());
        if (--remaining == 0)
            break;
        if (plan.reverse)
            current = std::ranges::prev(current, static_cast<std::ptrdiff_t>(plan.stride));
        else
            current = std::ranges::next(next, static_cast<std::ptrdiff_t>(plan.stride - 1));
    }
    return String(std::move(result));
}
void String::append(String const& s) {
    string_.append(s.string_);
}
void String::append(std::string const& s) {
    string_.append(s);
}
std::expected<void, StarException> String::append(std::u32string_view s) {
    for (auto point : s) {
        if (auto result = append(point); !result)
            return result;
    }
    return {};
}
void String::append(std::string_view s) {
    string_.append(s);
}
std::expected<void, StarException> String::append(Char point) {
    char bytes[4];
    auto count = utf8_encode_char(bytes, point);
    if (!count)
        return std::unexpected(std::move(count.error()));
    string_.append(bytes, *count);
    return {};
}
void String::prepend(String const& s) {
    string_.insert(0, s.string_);
}
void String::prepend(std::string const& s) {
    string_.insert(0, s);
}
void String::prepend(std::string_view s) {
    string_.insert(0, s);
}
std::expected<void, StarException> String::prepend(std::u32string_view s) {
    auto prefix = create(s);
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));
    prepend(*prefix);
    return {};
}
std::expected<void, StarException> String::prepend(Char point) {
    char bytes[4];
    auto count = utf8_encode_char(bytes, point);
    if (!count)
        return std::unexpected(std::move(count.error()));
    string_.insert(0, bytes, *count);
    return {};
}
std::expected<void, StarException> String::push_back(Char point) {
    return append(point);
}
std::expected<void, StarException> String::push_front(Char point) {
    return prepend(point);
}
std::expected<bool, StarException> String::contains(String const& pattern,
                                                    CaseSensitivity cs) const {
    return StringView(*this).contains(pattern, cs);
}
namespace {
RE2::Options regex_options(bool caseSensitive) {
    RE2::Options options;
    options.set_case_sensitive(caseSensitive);
    return options;
}

StarException regex_error(String const& pattern, RE2 const& regex) {
    return StringException::format("Invalid regex pattern '{}': {}", pattern, regex.error());
}

bool matches_regex(String const& text, RE2 const& regex, bool full) {
    return full ? RE2::FullMatch(text.utf8(), regex) : RE2::PartialMatch(text.utf8(), regex);
}
}  // namespace

CompiledRegex::CompiledRegex(std::unique_ptr<re2::RE2> program) : program_(std::move(program)) {}
CompiledRegex::CompiledRegex(CompiledRegex&&) noexcept = default;
CompiledRegex::~CompiledRegex() = default;

std::expected<CompiledRegex, StarException> CompiledRegex::compile(String const& pattern,
                                                                   bool caseSensitive) {
    auto program = std::make_unique<RE2>(pattern.utf8(), regex_options(caseSensitive));
    if (!program->ok())
        return std::unexpected(regex_error(pattern, *program));
    return CompiledRegex(std::move(program));
}

bool CompiledRegex::matches(String const& text, bool full) const {
    return matches_regex(text, *program_, full);
}

std::expected<bool, StarException> String::regex_match(String const& pattern, bool full,
                                                       bool caseSensitive) const {
    RE2 regex(pattern.utf8(), regex_options(caseSensitive));
    if (!regex.ok())
        return std::unexpected(regex_error(pattern, regex));
    return matches_regex(*this, regex, full);
}
std::expected<int, StarException> String::compare(String const& other, CaseSensitivity cs) const {
    if (cs == CaseSensitive)
        return string_.compare(other.string_);
    return StringView(*this).compare(other, cs);
}
std::expected<bool, StarException> String::equals(String const& other, CaseSensitivity cs) const {
    auto result = compare(other, cs);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return *result == 0;
}
std::expected<bool, StarException> String::equals_ignore_case(String const& other) const {
    return equals(other, CaseInsensitive);
}
std::expected<String, StarException> String::substr(std::size_t position, std::size_t count) const {
    auto bounds = string_byte_bounds(string_, position, count);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (position > bounds->length)
        return std::unexpected(OutOfRangeException(
            Star::format("out of range in String::substr({}, {})", position, count)));
    return String(std::string_view(string_).substr(bounds->start, bounds->stop - bounds->start));
}
std::expected<void, StarException> String::erase(std::size_t pos, std::size_t count) {
    auto bounds = string_byte_bounds(string_, pos, count);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (pos > bounds->length)
        return std::unexpected(OutOfRangeException("Out of range in String::erase"));
    string_.erase(bounds->start, bounds->stop - bounds->start);
    return {};
}
std::expected<String, StarException> String::pad_left(std::size_t target,
                                                      String const& filler) const {
    return padded_string(*this, target, filler, true);
}
std::expected<String, StarException> String::pad_right(std::size_t target,
                                                       String const& filler) const {
    return padded_string(*this, target, filler, false);
}
String& String::operator=(String const& s) = default;
String& String::operator=(String&& s) noexcept = default;
String& String::operator+=(String const& s) {
    append(s);
    return *this;
}
String& String::operator+=(std::string const& s) {
    append(s);
    return *this;
}
std::expected<std::reference_wrapper<String>, StarException>
String::operator+=(std::u32string_view s) {
    if (auto result = append(s); !result)
        return std::unexpected(std::move(result.error()));
    return std::ref(*this);
}
std::expected<std::reference_wrapper<String>, StarException> String::operator+=(Char point) {
    if (auto result = append(point); !result)
        return std::unexpected(std::move(result.error()));
    return std::ref(*this);
}
bool operator==(String const& a, String const& b) {
    return a.string_ == b.string_;
}
bool operator==(String const& a, std::string const& b) {
    return a.string_ == b;
}
bool operator==(std::string const& a, String const& b) {
    return a == b.string_;
}
std::expected<bool, StarException> operator==(String const& a, std::u32string_view b) {
    auto text = String::create(b);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return a == *text;
}
std::expected<bool, StarException> operator==(std::u32string_view a, String const& b) {
    return b == a;
}
std::strong_ordering operator<=>(String const& a, String const& b) {
    return a.string_ <=> b.string_;
}
std::strong_ordering operator<=>(String const& a, std::string const& b) {
    return a.string_ <=> b;
}
std::strong_ordering operator<=>(String const& a, std::string_view b) {
    return std::string_view(a.string_) <=> b;
}
std::strong_ordering operator<=>(std::string const& a, String const& b) {
    return a <=> b.string_;
}
std::strong_ordering operator<=>(std::string_view a, String const& b) {
    return a <=> std::string_view(b.string_);
}
std::expected<std::strong_ordering, StarException> operator<=>(String const& a,
                                                               std::u32string_view b) {
    auto text = String::create(b);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return a <=> *text;
}
std::expected<std::strong_ordering, StarException> operator<=>(std::u32string_view a,
                                                               String const& b) {
    auto text = String::create(a);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return *text <=> b;
}
String operator+(String a, String const& b) {
    a.append(b);
    return a;
}
String operator+(String a, std::string const& b) {
    a.append(b);
    return a;
}
String operator+(String a, std::string_view b) {
    a.append(b);
    return a;
}
String operator+(std::string const& a, String const& b) {
    return String(a + b.string_);
}
String operator+(std::string_view a, String const& b) {
    String result(a);
    result.append(b);
    return result;
}
std::expected<String, StarException> operator+(String a, std::u32string_view b) {
    if (auto result = a.append(b); !result)
        return std::unexpected(std::move(result.error()));
    return a;
}
std::expected<String, StarException> operator+(std::u32string_view a, String const& b) {
    auto text = String::create(a);
    if (!text)
        return text;
    text->append(b);
    return std::move(*text);
}
std::expected<String, StarException> operator+(String a, String::Char point) {
    if (auto result = a.append(point); !result)
        return std::unexpected(std::move(result.error()));
    return a;
}
std::expected<String, StarException> operator+(String::Char point, String const& b) {
    auto text = String::create(point);
    if (!text)
        return text;
    text->append(b);
    return std::move(*text);
}
String operator*(String const& text, unsigned times) {
    auto bytes = text.utf8_size();
    if (!times || !bytes)
        return {};
    std::string result;
    constexpr auto MAX_SIZE = std::numeric_limits<std::size_t>::max();
    result.reserve(bytes > MAX_SIZE / times ? MAX_SIZE : bytes * times);
    append_repeated(result, text.utf8(), times);
    return String(std::move(result));
}
String operator*(unsigned times, String const& text) {
    return text * times;
}
void write_text(TextBuffer& output, String const& text) {
    output.append(text.utf8());
}
StringList::StringList() = default;
StringList::StringList(Base const& list) : Base(list) {}
StringList::StringList(Base&& list) noexcept : Base(std::move(list)) {}
StringList::StringList(StringList const& list) = default;
StringList::StringList(StringList&& list) noexcept : Base(std::move(list)) {}
std::expected<StringList, StarException>
StringList::create(std::span<std::u32string_view const> strings) {
    StringList result;
    result.reserve(strings.size());
    for (auto source : strings) {
        auto text = String::create(source);
        if (!text)
            return std::unexpected(std::move(text.error()));
        result.push_back(std::move(*text));
    }
    return result;
}
StringList::StringList(std::span<std::string_view const> strings) {
    reserve(strings.size());
    for (auto source : strings)
        push_back(String(source));
}
StringList::StringList(std::size_t count, String const& text) : Base(count, text) {}
StringList::StringList(std::initializer_list<String> list) : Base(list) {}
StringList& StringList::operator=(Base const& list) {
    Base::operator=(list);
    return *this;
}
StringList& StringList::operator=(Base&& list) noexcept {
    Base::operator=(std::move(list));
    return *this;
}
StringList& StringList::operator=(StringList const& list) = default;
StringList& StringList::operator=(StringList&& list) noexcept {
    Base::operator=(std::move(list));
    return *this;
}
StringList& StringList::operator=(std::initializer_list<String> list) {
    Base::operator=(list);
    return *this;
}
std::expected<bool, StarException> StringList::contains(String const& text,
                                                        String::CaseSensitivity cs) const {
    if (cs == String::CaseSensitive)
        return std::ranges::find(*this, text) != end();
    for (auto const& item : *this) {
        auto result = text.compare(item, cs);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result == 0)
            return true;
    }
    return false;
}
std::expected<StringList, StarException> StringList::trim_all(String const& pattern) const {
    StringList result;
    result.reserve(size());
    for (auto const& item : *this) {
        auto text = item.trim(pattern);
        if (!text)
            return std::unexpected(std::move(text.error()));
        result.push_back(std::move(*text));
    }
    return result;
}
String StringList::join(String const& separator) const {
    std::size_t bytes = 0;
    for (auto it = begin(); it != end(); ++it) {
        if (it != begin())
            bytes = byte_size_sum(bytes, separator.utf8_size());
        bytes = byte_size_sum(bytes, it->utf8_size());
    }
    String result;
    result.reserve(bytes);
    for (auto it = begin(); it != end(); ++it) {
        if (it != begin())
            result.append(separator);
        result.append(*it);
    }
    return result;
}
StringList StringList::slice(std::optional<int> start, std::optional<int> stop, int step) const {
    return Star::slice(*this, start, stop, step);
}
StringList StringList::sorted() const {
    StringList result = *this;
    result.sort();
    return result;
}
void write_text(TextBuffer& output, StringList const& list) {
    output.push_back('(');
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it != list.begin())
            output.append(", ");
        output.push_back('\'');
        output.append(it->utf8());
        output.push_back('\'');
    }
    output.push_back(')');
}
std::size_t ValueHash<StringList>::operator()(StringList const& list) const {
    std::size_t hash = 0;
    for (auto const& text : list)
        hash_combine(hash, hash_of(text));
    return hash;
}
}  // namespace Star
