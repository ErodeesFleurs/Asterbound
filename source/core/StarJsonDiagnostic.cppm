export module star.json_diagnostic;

import std;
import star.format;
import star.json;
import star.string;
import star.type_identity;

namespace Star::json_diagnostic {
namespace detail {
using Detail = ExceptionSummary::JsonDetail;

std::string preview(Json const& value) {
    switch (value.type()) {
        case Json::Type::String:
            {
                auto bytes = std::string_view(value.string_ref()->get().utf8());
                // Bound the input to the escaper, not just its output. Never render a subtree.
                constexpr std::size_t LIMIT = 96;
                if (bytes.size() <= LIMIT)
                    return Star::format("{:?}", bytes);
                std::size_t end = LIMIT;
                while (end && (static_cast<unsigned char>(bytes[end]) & 0xc0) == 0x80)
                    --end;
                return Star::format("{:?}...", bytes.substr(0, end));
            }
        case Json::Type::Array:
        case Json::Type::Object:
            {
                auto size = *value.size();
                auto label = value.is_type(Json::Type::Array) ? "array" : "object";
                auto unit = value.is_type(Json::Type::Array) ? "element" : "member";
                return Star::format("{} ({} {}{})", label, size, unit, size == 1 ? "" : "s");
            }
        case Json::Type::Null:
            return "null";
        case Json::Type::Bool:
            return *value.to_bool() ? "true" : "false";
        case Json::Type::Int:
            return Star::format("{}", *value.to_int());
        case Json::Type::Float:
            return Star::format("{}", *value.to_double());
    }
    std::unreachable();
}

StarException attach(StarException error, Detail detail) {
    auto summary = *error.diagnostic_summary();
    summary.json = std::make_shared<Detail const>(std::move(detail));
    return std::move(error).with_summary(std::move(summary));
}

StarException prepend(StarException error, std::variant<std::string, std::size_t> part) {
    if (!error.diagnostic_summary()->asset.empty())
        return error;
    auto const& nested = error.diagnostic_summary()->json;
    Detail detail = nested ? *nested : Detail{};
    detail.first =
        std::make_shared<Detail::Segment const>(std::move(part), std::move(detail.first));
    return attach(std::move(error), std::move(detail));
}
}  // namespace detail

export template <typename T>
consteval std::string_view expected_type() {
    if constexpr (std::same_as<T, String>)
        return "string";
    else if constexpr (std::same_as<T, JsonArray>)
        return "array";
    else if constexpr (std::same_as<T, JsonObject>)
        return "object";
    else if constexpr (std::same_as<T, Json>)
        return "JSON value";
    else if constexpr (std::same_as<T, std::int64_t>)
        return "int";
    else if constexpr (std::same_as<T, std::uint64_t>)
        return "unsigned int";
    else
        return Star::type_name<T>();
}

// The innermost decoder owns the expected type and value. Outer layers only
// prepend path components; no Json references or source buffers escape.
export StarException leaf(StarException error, Json const& value, std::string_view expected) {
    if (error.diagnostic_summary()->json || !error.diagnostic_summary()->asset.empty())
        return error;
    return detail::attach(std::move(error), {{},
                                             std::string(expected),
                                             value.type_name().utf8(),
                                             detail::preview(value),
                                             {}});
}

export StarException at(StarException error, std::size_t index) {
    return detail::prepend(std::move(error), index);
}

export StarException at(StarException error, std::string_view key) {
    return detail::prepend(std::move(error), std::string(key));
}

export template <typename T, typename Key>
StarException element(StarException error, Key const& key, Json const& value) {
    return at(leaf(std::move(error), value, expected_type<T>()), key);
}

// Lookup failures distinguish a missing member from a present null and from a
// non-container. Only revisit a key when the failing decoder supplied no leaf.
export template <typename T, typename Key>
StarException child(StarException error, Json const& source, Key const& key) {
    constexpr bool object = std::same_as<Key, String>;
    if (!error.diagnostic_summary()->asset.empty())
        return error;
    if (!error.diagnostic_summary()->json) {
        if (!source.is_type(object ? Json::Type::Object : Json::Type::Array))
            return leaf(std::move(error), source, object ? "object" : "array");
        auto entry = *source.find(key);
        if (entry)
            error = leaf(std::move(error), entry->get(), expected_type<T>());
        else
            error = detail::attach(std::move(error),
                                   {{}, std::string(expected_type<T>()), "missing", {}, {}});
    }
    if constexpr (object)
        return at(std::move(error), key.utf8());
    else
        return at(std::move(error), key);
}
}  // namespace Star::json_diagnostic
