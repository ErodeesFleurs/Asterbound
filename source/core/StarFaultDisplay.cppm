export module star.fault_display;

import std;
import star.format;
import star.text;
import star.unicode;

export namespace Star {

// Both /faults and the Lua snapshot are visible to scripts. Never pass an
// exception dump, a package path or an unvalidated byte sequence to them.
std::string fault_text(std::string_view text, std::size_t limit, bool virtualPath = false) {
    std::string result;
    for (; !text.empty() && limit; --limit) {
        if (text.front() == '^' || text.front() == '\x1b') {
            auto command = Star::text::find_next_command(text.substr(0, 256), 0, true);
            if (command && !command->begin &&
                text.substr(0, command->end).find_first_of("\r\n") == text.npos) {
                text.remove_prefix(command->end);
                continue;
            }
        }
        char32_t ch;
        auto width = utf8_decode_char(text, ch);
        if (!width || (!virtualPath && ch == '/') || ch == '\\' || ch == '\r' || ch == '\n' ||
            ch == 0x2028 || ch == 0x2029)
            break;
        if (ch == '^' || ch < 0x20 || (ch >= 0x7f && ch <= 0x9f) ||
            (ch >= 0x202a && ch <= 0x202e) || (ch >= 0x2066 && ch <= 0x2069))
            result += ' ';
        else
            result.append(text.substr(0, *width));
        text.remove_prefix(*width);
    }
    if (!text.empty() && !result.empty())
        result += "...";
    return result;
}

// Assets::source_diagnostic stores the physical source first. Use only the
// metadata fields on the held provider, never today's winner of a path lookup.
std::string fault_provider(std::string_view provider, std::size_t limit = 26) {
    if (!provider.ends_with('\''))
        return {};
    provider.remove_suffix(1);
    constexpr std::string_view NAME = "', name '";
    constexpr std::string_view FRIENDLY = "', friendlyName '";
    std::string_view name;
    if (auto pos = provider.rfind(NAME); pos != provider.npos) {
        name = provider.substr(pos + NAME.size());
        provider = provider.substr(0, pos);
    }
    if (auto pos = provider.rfind(FRIENDLY); pos != provider.npos) {
        auto label = fault_text(provider.substr(pos + FRIENDLY.size()), limit);
        if (!label.empty())
            return label;
    }
    return fault_text(name, limit);
}

std::string fault_reason(ExceptionSummary const& summary, std::size_t limit) {
    auto reason = std::string_view(summary.reason);
    // The structured script location already carries Lua's chunk:line: prefix.
    if (!summary.locations.empty()) {
        auto end = reason.find(": ");
        if (end != reason.npos && end && reason[end - 1] >= '0' && reason[end - 1] <= '9')
            reason.remove_prefix(end + 2);
    }
    auto message = fault_text(reason, limit);
    if (message.empty())
        return fault_text(summary.category, 40);
    return message;
}

}  // namespace Star
