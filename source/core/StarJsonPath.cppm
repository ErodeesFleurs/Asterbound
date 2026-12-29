module;
import std;
import star.string;
import star.unicode;
import star.format;
import star.json;
import star.json_extra;
import star.formatted_json;

import star.lexical_cast;

namespace Star { namespace json_path {
enum class TypeHint { Array, Object };

using PathParser =
    std::function<std::expected<TypeHint, StarException>(String&, String const&, Utf8Cursor&)>;

struct ParsingExceptionTag {
    static constexpr std::string_view name() {
        return "ParsingException";
    }
};
using ParsingException = StarError<ParsingExceptionTag, JsonException>;
struct TraversalExceptionTag {
    static constexpr std::string_view name() {
        return "TraversalException";
    }
};
using TraversalException = StarError<TraversalExceptionTag, JsonException>;

// Parses RFC 6901 JSON Pointers, e.g. /foo/bar/4/baz
std::expected<TypeHint, StarException> parse_pointer(String& buffer, String const& path,
                                                     Utf8Cursor& cursor);

// Parses JavaScript-like paths, e.g. foo.bar[4].baz
std::expected<TypeHint, StarException> parse_query_path(String& buffer, String const& path,
                                                        Utf8Cursor& cursor);

template <typename JsonLike>
concept json_path_readable =
    std::copy_constructible<JsonLike> && std::assignable_from<JsonLike&, JsonLike> &&
    requires(JsonLike const& value, String const& key, std::size_t index) {
        { value.type() } -> std::same_as<Json::Type>;
        { value.size() } -> std::same_as<std::expected<std::size_t, StarException>>;
        { value.contains(key) } -> std::same_as<std::expected<bool, StarException>>;
        { value.get(key) } -> std::same_as<std::expected<JsonLike, StarException>>;
        { value.get(index) } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename JsonLike>
concept json_path_rebuildable =
    json_path_readable<JsonLike> &&
    requires(JsonLike const& value, String key, std::size_t index, JsonLike replacement) {
        {
            value.set(std::move(key), std::move(replacement))
        } -> std::same_as<std::expected<JsonLike, StarException>>;
        {
            value.set(index, std::move(replacement))
        } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename JsonLike>
concept json_path_settable =
    json_path_rebuildable<JsonLike> && requires(JsonLike const& value, String const& key,
                                                std::size_t index, JsonLike const& replacement) {
        { value.set(key, replacement) } -> std::same_as<std::expected<JsonLike, StarException>>;
        { value.set(index, replacement) } -> std::same_as<std::expected<JsonLike, StarException>>;
        { value.append(replacement) } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename JsonLike>
concept json_path_removable =
    json_path_rebuildable<JsonLike> && std::default_initializable<JsonLike> &&
    requires(JsonLike const& value, String const& key, std::size_t index) {
        { value.erase(key) } -> std::same_as<std::expected<JsonLike, StarException>>;
        { value.erase(index) } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename JsonLike>
concept json_path_addable =
    json_path_settable<JsonLike> &&
    requires(JsonLike const& value, std::size_t index, JsonLike const& replacement) {
        {
            value.insert(index, replacement)
        } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename Parser>
concept json_path_parser =
    requires(Parser& parser, String& buffer, String const& path, Utf8Cursor& cursor) {
        {
            std::invoke(parser, buffer, path, cursor)
        } -> std::same_as<std::expected<TypeHint, StarException>>;
    };

template <typename Operation, typename JsonLike>
concept json_parent_operation =
    requires(Operation& operation, JsonLike const& value, std::optional<String> const& key) {
        {
            std::invoke(operation, value, key)
        } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename Operation, typename JsonLike>
concept json_root_operation = requires(Operation& operation, JsonLike const& value) {
    { std::invoke(operation, value) } -> std::same_as<std::expected<JsonLike, StarException>>;
};

template <typename Operation, typename JsonLike>
concept json_object_operation =
    requires(Operation& operation, JsonLike const& value, String const& key) {
        {
            std::invoke(operation, value, key)
        } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename Operation, typename JsonLike>
concept json_array_operation =
    requires(Operation& operation, JsonLike const& value, std::optional<std::size_t> index) {
        {
            std::invoke(operation, value, std::move(index))
        } -> std::same_as<std::expected<JsonLike, StarException>>;
    };

template <typename Operation>
concept json_update_operation = requires(Operation& operation, Json const& value) {
    {
        std::invoke(operation, value)
    } -> std::same_as<std::expected<std::optional<Json>, StarException>>;
};

namespace detail {
template <typename Callable>
concept nullable_callable =
    !std::is_function_v<std::remove_reference_t<Callable>> && requires(Callable const& callable) {
        { static_cast<bool>(callable) } -> std::same_as<bool>;
    };

template <typename... Arguments, typename Callable>
requires std::invocable<Callable&, Arguments...>
bool callable_available(Callable& callable) {
    if constexpr (nullable_callable<Callable>)
        return static_cast<bool>(callable);
    else
        return true;
}

struct PointerParser {
    std::expected<TypeHint, StarException> operator()(String& buffer, String const& path,
                                                      Utf8Cursor& cursor) const {
        return parse_pointer(buffer, path, cursor);
    }
};

struct QueryParser {
    std::expected<TypeHint, StarException> operator()(String& buffer, String const& path,
                                                      Utf8Cursor& cursor) const {
        return parse_query_path(buffer, path, cursor);
    }
};

template <typename JsonLike, typename Key>
std::expected<bool, StarException> advance_path(std::reference_wrapper<JsonLike const>& current,
                                                Key const& key) {
    auto child = current.get().find(key);
    if (!child)
        return std::unexpected(std::move(child.error()));
    if (!*child)
        return false;
    current = **child;
    return true;
}

template <json_path_readable JsonLike, typename Key>
std::expected<bool, StarException> advance_path(JsonLike& current, Key& key) {
    if constexpr (std::same_as<Key, std::size_t>) {
        auto size = current.size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (key >= *size)
            return false;
    } else {
        auto contains = current.contains(key);
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        if (!*contains)
            return false;
    }
    auto child = current.get(key);
    if (!child)
        return std::unexpected(std::move(child.error()));
    current = std::move(*child);
    return true;
}

template <bool optionalMisses, typename Value>
using PathResult =
    std::expected<std::conditional_t<optionalMisses, std::optional<Value>, Value>, StarException>;

// Keep only the last successful spelling per thread, never a document, borrow
// or resolved index. The same digits may address an object or an array.
struct QueryPlan {
    struct Key {
        std::uint8_t offset;
        std::uint8_t size;
    };
    std::array<char, 128> spelling;
    std::array<Key, 16> keys;
    std::uint8_t length;
    std::uint8_t count;
};

inline QueryPlan& recent_query() {
    static thread_local constinit QueryPlan plan{};
    return plan;
}

std::expected<TypeHint, StarException> parse_query_view(std::string_view& key, String const& path,
                                                        Utf8Cursor& cursor, std::string_view text);

template <typename Visit>
std::expected<bool, StarException> walk_query(String const& path, Visit& visit) {
    std::string_view text = path.utf8();
    if (text.empty())
        return true;
    auto& plan = recent_query();
    if (text == std::string_view(plan.spelling.data(), plan.length)) {
        for (auto key : std::span(plan.keys).first(plan.count)) {
            auto result = visit(text.substr(key.offset, key.size));
            if (!result || !*result)
                return result;
        }
        return true;
    }

    // Record offsets during normal lazy traversal. Do not parse ahead or
    // publish partial paths when a lookup stops before a malformed suffix.
    decltype(plan.keys) keys;
    std::size_t count = 0;
    Utf8Cursor cursor(text);
    while (!cursor.at_end()) {
        auto begin = cursor.offset();
        std::string_view key;
        auto parsed = parse_query_view(key, path, cursor, text);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        auto result = visit(key);
        if (!result || !*result)
            return result;
        if (count < keys.size()) {
            // Query keys are literal UTF-8 slices; brackets and dots are syntax.
            begin += *parsed == TypeHint::Array;
            keys[count] = {static_cast<std::uint8_t>(begin), static_cast<std::uint8_t>(key.size())};
        }
        ++count;
    }
    if (text.size() <= plan.spelling.size() && count <= keys.size()) {
        std::ranges::copy(text, plan.spelling.begin());
        std::copy_n(keys.begin(), count, plan.keys.begin());
        plan.length = static_cast<std::uint8_t>(text.size());
        plan.count = static_cast<std::uint8_t>(count);
    }
    return true;
}

template <bool optionalMisses, typename JsonLike, typename Current, json_path_parser Parser>
PathResult<optionalMisses, Current> read_path(Current current, Parser& parser, String const& path) {
    if (!callable_available<String&, String const&, Utf8Cursor&>(parser))
        return std::unexpected(ParsingException("Cannot invoke an empty Json path parser"));
    auto miss = []<typename... Args>(std::format_string<Args...> format,
                                     Args const&... args) -> std::expected<bool, StarException> {
        if constexpr (optionalMisses)
            return false;
        else
            return std::unexpected(TraversalException::format(format, args...));
    };
    auto visit = [&](auto const& buffer) -> std::expected<bool, StarException> {
        auto& value = [&]() -> auto& {
            if constexpr (std::same_as<Current, JsonLike>)
                return current;
            else
                return current.get();
        }();
        if (value.type() == Json::Type::Array) {
            if (buffer == "-")
                return miss("Tried to get key '{}' in non-object type in pathGet(\"{}\")", buffer,
                            path);
            auto index = maybe_lexical_cast<std::size_t>(buffer);
            if (!index)
                return miss("Cannot parse '{}' as index in pathGet(\"{}\")", buffer, path);
            auto advanced = advance_path(current, *index);
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            if (!*advanced)
                return miss("Index {} out of range in pathGet(\"{}\")", buffer, path);
        } else if (value.type() == Json::Type::Object) {
            auto advanced = advance_path(current, buffer);
            if (!advanced)
                return std::unexpected(std::move(advanced.error()));
            if (!*advanced)
                return miss("No such key '{}' in pathGet(\"{}\")", buffer, path);
        } else {
            return miss("Tried to get key '{}' in non-object type in pathGet(\"{}\")", buffer,
                        path);
        }
        return true;
    };
    auto walk = [&]() -> std::expected<bool, StarException> {
        // Only the built-in Json traversal has no callbacks between keys.
        if constexpr (std::same_as<JsonLike, Json>) {
            if constexpr (std::same_as<std::remove_cvref_t<Parser>, QueryParser>)
                return walk_query(path, visit);
            else if constexpr (std::same_as<std::decay_t<Parser>, decltype(&parse_query_path)>) {
                if (parser == &parse_query_path)
                    return walk_query(path, visit);
            }
        }
        String buffer;
        buffer.reserve(path.utf8_size());
        Utf8Cursor cursor(path.utf8());
        while (!cursor.at_end()) {
            auto parsed = std::invoke(parser, buffer, path, cursor);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            auto result = visit(buffer);
            if (!result || !*result)
                return result;
        }
        return true;
    };
    auto result = walk();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if constexpr (optionalMisses) {
        if (!*result)
            return std::nullopt;
        return std::optional<Current>(std::move(current));
    } else {
        return current;
    }
}

template <bool optionalMisses, json_path_readable JsonLike, json_path_parser Parser>
PathResult<optionalMisses, JsonLike> copy_path_value(JsonLike const& base, Parser& parser,
                                                     String const& path) {
    auto value = read_path<optionalMisses, JsonLike>(std::cref(base), parser, path);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if constexpr (!optionalMisses) {
        return value->get();
    } else {
        if (!*value)
            return std::nullopt;
        return std::optional<JsonLike>(std::in_place, (*value)->get());
    }
}

template <bool optionalMisses, json_path_readable JsonLike, json_path_parser Parser>
PathResult<optionalMisses, JsonLike> read_path_value(JsonLike const& base, Parser& parser,
                                                     String const& path) {
    using ParserType = std::remove_cvref_t<Parser>;
    constexpr bool BUILTIN_TAG =
        std::same_as<ParserType, PointerParser> || std::same_as<ParserType, QueryParser>;
    constexpr bool NATIVE = std::same_as<JsonLike, Json> || std::same_as<JsonLike, FormattedJson>;
    if constexpr (NATIVE && BUILTIN_TAG) {
        return copy_path_value<optionalMisses>(base, parser, path);
    } else {
        if constexpr (NATIVE && std::same_as<std::decay_t<Parser>, decltype(&parse_pointer)>) {
            if (parser == &parse_pointer || parser == &parse_query_path)
                return copy_path_value<optionalMisses>(base, parser, path);
        }
        // A custom parser may replace the caller's root between lookups.
        if constexpr (std::same_as<JsonLike, Json>) {
            Json const snapshot = base;
            return copy_path_value<optionalMisses>(snapshot, parser, path);
        } else {
            return read_path<optionalMisses, JsonLike>(base, parser, path);
        }
    }
}
}  // namespace detail

// Lexical borrows into a retained immutable document. Present null is not a miss.
template <json_path_parser Parser>
std::expected<std::reference_wrapper<Json const>, StarException>
path_get_ref(Json const& base, Parser&& parser, String const& path) {
    return detail::read_path<false, Json>(std::cref(base), parser, path);
}

template <json_path_parser Parser>
std::expected<std::reference_wrapper<Json const>, StarException>
path_get_ref(Json const&& base, Parser&& parser, String const& path) = delete;

template <json_path_parser Parser>
std::expected<std::optional<std::reference_wrapper<Json const>>, StarException>
path_find_ref(Json const& base, Parser&& parser, String const& path) {
    return detail::read_path<true, Json>(std::cref(base), parser, path);
}

template <json_path_parser Parser>
std::expected<std::optional<std::reference_wrapper<Json const>>, StarException>
path_find_ref(Json const&& base, Parser&& parser, String const& path) = delete;

// Retrieves the portion of the Json document referred to by the given path.
template <json_path_readable JsonLike, json_path_parser Parser>
std::expected<JsonLike, StarException> path_get(JsonLike const& base, Parser&& parser,
                                                String const& path) {
    return detail::read_path_value<false>(base, parser, path);
}

// Optional misses are normal results, not diagnostics to construct and discard.
template <json_path_readable JsonLike, json_path_parser Parser>
std::expected<std::optional<JsonLike>, StarException>
path_find(JsonLike const& base, Parser&& parser, String const& path) {
    return detail::read_path_value<true>(base, parser, path);
}

namespace detail {
struct SetChild {
    template <typename JsonLike, typename Key>
    auto operator()(JsonLike const& parent, Key&& key, JsonLike&& child) const {
        return parent.set(std::forward<Key>(key), std::forward<JsonLike>(child));
    }
};

template <json_path_rebuildable JsonLike, json_path_parser Parser, typename Operation,
          typename Rebuild>
requires json_parent_operation<Operation, JsonLike>
std::expected<JsonLike, StarException>
apply_path(String& buffer, JsonLike const& value, Parser& parser, String const& path,
           Utf8Cursor cursor, Operation& operation, Rebuild& rebuild) {
    if (cursor.at_end())
        return std::invoke(operation, value, std::optional<String>{});
    auto parsed = std::invoke(parser, buffer, path, cursor);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    if (value.type() == Json::Type::Array) {
        if (cursor.at_end())
            return std::invoke(operation, value, std::optional<String>(std::move(buffer)));
        auto index = maybe_lexical_cast<std::size_t>(buffer);
        if (!index)
            return std::unexpected(
                TraversalException::format("Cannot parse '{}' as index in pathApply(\"{}\")",
                                           buffer, path));
        if constexpr (std::same_as<JsonLike, Json>) {
            auto child = value.find(*index);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (!*child)
                return std::unexpected(
                    TraversalException::format("Index {} out of range in pathApply(\"{}\")", buffer,
                                               path));
            auto changed =
                apply_path(buffer, (**child).get(), parser, path, cursor, operation, rebuild);
            if (!changed)
                return std::unexpected(std::move(changed.error()));
            return std::invoke(rebuild, value, *index, std::move(*changed));
        } else {
            auto size = value.size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (*index >= *size)
                return std::unexpected(
                    TraversalException::format("Index {} out of range in pathApply(\"{}\")", buffer,
                                               path));
            auto child = value.get(*index);
            if (!child)
                return std::unexpected(std::move(child.error()));
            auto changed = apply_path(buffer, *child, parser, path, cursor, operation, rebuild);
            if (!changed)
                return std::unexpected(std::move(changed.error()));
            return std::invoke(rebuild, value, *index, std::move(*changed));
        }
    } else if (value.type() == Json::Type::Object) {
        if (cursor.at_end())
            return std::invoke(operation, value, std::optional<String>(std::move(buffer)));
        if constexpr (std::same_as<JsonLike, Json>) {
            auto child = value.find(buffer);
            if (!child)
                return std::unexpected(std::move(child.error()));
            if (!*child)
                return std::unexpected(
                    TraversalException::format("No such key '{}' in pathApply(\"{}\")", buffer,
                                               path));
            String key = std::exchange(buffer, String{});
            auto changed =
                apply_path(buffer, (**child).get(), parser, path, cursor, operation, rebuild);
            if (!changed)
                return std::unexpected(std::move(changed.error()));
            return std::invoke(rebuild, value, std::move(key), std::move(*changed));
        } else {
            auto contains = value.contains(buffer);
            if (!contains)
                return std::unexpected(std::move(contains.error()));
            if (!*contains)
                return std::unexpected(
                    TraversalException::format("No such key '{}' in pathApply(\"{}\")", buffer,
                                               path));
            auto child = value.get(buffer);
            if (!child)
                return std::unexpected(std::move(child.error()));
            String key = std::exchange(buffer, String{});
            auto changed = apply_path(buffer, *child, parser, path, cursor, operation, rebuild);
            if (!changed)
                return std::unexpected(std::move(changed.error()));
            return std::invoke(rebuild, value, std::move(key), std::move(*changed));
        }
    }
    return std::unexpected(
        TraversalException::format("Tried to get key '{}' in non-object type in pathApply(\"{}\")",
                                   buffer, path));
}

template <json_path_readable JsonLike, typename RootOperation, typename ObjectOperation,
          typename ArrayOperation>
requires json_root_operation<RootOperation, JsonLike> &&
         json_object_operation<ObjectOperation, JsonLike> &&
         json_array_operation<ArrayOperation, JsonLike>
auto combine_operations(String const& path, RootOperation& rootOperation,
                        ObjectOperation& objectOperation, ArrayOperation& arrayOperation) {
    return [&](JsonLike const& parent,
               std::optional<String> const& key) -> std::expected<JsonLike, StarException> {
        if (!key) {
            if (!callable_available<JsonLike const&>(rootOperation))
                return std::unexpected(
                    TraversalException("Cannot invoke an empty Json path operation"));
            return std::invoke(rootOperation, parent);
        }
        if (parent.type() == Json::Type::Array) {
            if (!callable_available<JsonLike const&, std::optional<std::size_t>>(arrayOperation))
                return std::unexpected(
                    TraversalException("Cannot invoke an empty Json array operation"));
            if (*key == "-")
                return std::invoke(arrayOperation, parent, std::optional<std::size_t>{});
            auto index = maybe_lexical_cast<std::size_t>(*key);
            if (!index)
                return std::unexpected(
                    TraversalException::format("Cannot parse '{}' as index in Json path \"{}\"",
                                               *key, path));
            auto size = parent.size();
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (*index > *size)
                return std::unexpected(
                    TraversalException::format("Index {} out of range in Json path \"{}\"", *key,
                                               path));
            if (*index == *size)
                index = {};
            return std::invoke(arrayOperation, parent, std::move(index));
        } else if (parent.type() == Json::Type::Object) {
            if (!callable_available<JsonLike const&, String const&>(objectOperation))
                return std::unexpected(
                    TraversalException("Cannot invoke an empty Json object operation"));
            return std::invoke(objectOperation, parent, *key);
        }
        return std::unexpected(
            TraversalException::
                format("Tried to set key '{}' in non-object type in pathSet(\"{}\")", *key, path));
    };
}
}  // namespace detail

// Applies an operation to the parent and final key; root paths have no key.
// Concrete callbacks are borrowed only for this synchronous traversal.
template <json_path_rebuildable JsonLike, json_path_parser Parser, typename Operation>
requires json_parent_operation<Operation, JsonLike>
std::expected<JsonLike, StarException> path_apply(JsonLike const& base, Parser&& parser,
                                                  String const& path, Operation&& operation) {
    if (!detail::callable_available<String&, String const&, Utf8Cursor&>(parser))
        return std::unexpected(ParsingException("Cannot invoke an empty Json path parser"));
    if (!detail::callable_available<JsonLike const&, std::optional<String> const&>(operation))
        return std::unexpected(TraversalException("Cannot invoke an empty Json path operation"));
    String buffer;
    buffer.reserve(path.utf8_size());
    detail::SetChild rebuild;
    return detail::apply_path(buffer, base, parser, path, Utf8Cursor(path.utf8()), operation,
                              rebuild);
}

template <json_path_rebuildable JsonLike, json_path_parser Parser, typename RootOperation,
          typename ObjectOperation, typename ArrayOperation>
requires json_root_operation<RootOperation, JsonLike> &&
         json_object_operation<ObjectOperation, JsonLike> &&
         json_array_operation<ArrayOperation, JsonLike>
std::expected<JsonLike, StarException>
path_apply(JsonLike const& base, Parser&& parser, String const& path, RootOperation&& rootOperation,
           ObjectOperation&& objectOperation, ArrayOperation&& arrayOperation) {
    auto combinedOperation =
        detail::combine_operations<JsonLike>(path, rootOperation, objectOperation, arrayOperation);
    return path_apply(base, parser, path, combinedOperation);
}

// Let a transient editor reconnect only detached children, using exactly the
// same lazy parsing, bounds checks and terminal operations as immutable edits.
template <typename RootOperation, typename ObjectOperation, typename ArrayOperation,
          typename Rebuild>
requires json_root_operation<RootOperation, Json> && json_object_operation<ObjectOperation, Json> &&
         json_array_operation<ArrayOperation, Json>
std::expected<Json, StarException>
path_apply(Json const& base, String const& pointer, RootOperation&& rootOperation,
           ObjectOperation&& objectOperation, ArrayOperation&& arrayOperation, Rebuild&& rebuild) {
    auto operation =
        detail::combine_operations<Json>(pointer, rootOperation, objectOperation, arrayOperation);
    String buffer;
    buffer.reserve(pointer.utf8_size());
    return detail::apply_path(buffer, base, parse_pointer, pointer, Utf8Cursor(pointer.utf8()),
                              operation, rebuild);
}

template <json_path_settable JsonLike, json_path_parser Parser>
std::expected<JsonLike, StarException> path_set(JsonLike const& base, Parser&& parser,
                                                String const& path, JsonLike const& value) {
    auto rootOperation = [&value](JsonLike const&) -> std::expected<JsonLike, StarException> {
        return value;
    };
    auto objectOperation = [&value](JsonLike const& object, String const& key) {
        return object.set(key, value);
    };
    auto arrayOperation = [&value](JsonLike const& array, std::optional<std::size_t> index) {
        return index ? array.set(*index, value) : array.append(value);
    };
    return path_apply(base, parser, path,
                      detail::combine_operations<JsonLike>(path, rootOperation, objectOperation,
                                                           arrayOperation));
}

template <json_path_removable JsonLike, json_path_parser Parser>
std::expected<JsonLike, StarException> path_remove(JsonLike const& base, Parser&& parser,
                                                   String const& path) {
    auto rootOperation = [](JsonLike const&) -> std::expected<JsonLike, StarException> {
        return JsonLike{};
    };
    auto objectOperation = [](JsonLike const& object,
                              String const& key) -> std::expected<JsonLike, StarException> {
        auto contains = object.contains(key);
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        if (!*contains)
            return std::unexpected(
                TraversalException::format("Could not find \"{}\" to remove", key));
        return object.erase(key);
    };
    auto arrayOperation =
        [](JsonLike const& array,
           std::optional<std::size_t> index) -> std::expected<JsonLike, StarException> {
        if (index)
            return array.erase(*index);
        return std::unexpected(TraversalException("Could not remove element after end of array"));
    };
    return path_apply(base, parser, path,
                      detail::combine_operations<JsonLike>(path, rootOperation, objectOperation,
                                                           arrayOperation));
}

template <json_path_addable JsonLike, json_path_parser Parser>
std::expected<JsonLike, StarException> path_add(JsonLike const& base, Parser&& parser,
                                                String const& path, JsonLike const& value) {
    auto rootOperation =
        [&value](JsonLike const& document) -> std::expected<JsonLike, StarException> {
        if (document.type() == Json::Type::Null)
            return value;
        return std::unexpected(
            JsonException("Cannot add a value to the entire document, it is not empty."));
    };
    auto objectOperation = [&value](JsonLike const& object, String const& key) {
        return object.set(key, value);
    };
    auto arrayOperation = [&value](JsonLike const& array, std::optional<std::size_t> index) {
        return index ? array.insert(*index, value) : array.append(value);
    };
    return path_apply(base, parser, path,
                      detail::combine_operations<JsonLike>(path, rootOperation, objectOperation,
                                                           arrayOperation));
}

namespace detail {
template <json_path_parser Parser, json_update_operation Operation>
std::expected<std::optional<Json>, StarException>
update_path(String& buffer, Json const& value, Parser& parser, String const& path,
            Utf8Cursor cursor, Operation& operation) {
    if (cursor.at_end())
        return std::invoke(operation, value);
    auto parsed = std::invoke(parser, buffer, path, cursor);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    if (value.type() == Json::Type::Array) {
        if (buffer == "-")
            return std::unexpected(
                TraversalException::
                    format("Tried to get key '{}' in non-object type in pathGet(\"{}\")", buffer,
                           path));
        auto index = maybe_lexical_cast<std::size_t>(buffer);
        if (!index)
            return std::unexpected(
                TraversalException::format("Cannot parse '{}' as index in pathGet(\"{}\")", buffer,
                                           path));
        auto child = value.find(*index);
        if (!child)
            return std::unexpected(std::move(child.error()));
        if (!*child)
            return std::unexpected(
                TraversalException::format("Index {} out of range in pathGet(\"{}\")", buffer,
                                           path));
        auto changed = update_path(buffer, (**child).get(), parser, path, cursor, operation);
        if (!changed || !*changed)
            return changed;
        auto rebuilt = value.set(*index, std::move(**changed));
        if (!rebuilt)
            return std::unexpected(std::move(rebuilt.error()));
        return std::optional<Json>(std::move(*rebuilt));
    } else if (value.type() == Json::Type::Object) {
        auto object = value.object_ref();
        if (!object)
            return std::unexpected(std::move(object.error()));
        auto child = object->get().find(buffer);
        if (child == object->get().end())
            return std::unexpected(
                TraversalException::format("No such key '{}' in pathGet(\"{}\")", buffer, path));
        auto changed = update_path(buffer, child->second, parser, path, cursor, operation);
        if (!changed || !*changed)
            return changed;
        auto rebuilt = value.set(child->first, std::move(**changed));
        if (!rebuilt)
            return std::unexpected(std::move(rebuilt.error()));
        return std::optional<Json>(std::move(*rebuilt));
    }
    return std::unexpected(
        TraversalException::format("Tried to get key '{}' in non-object type in pathGet(\"{}\")",
                                   buffer, path));
}

template <typename Visitor>
concept parser_visitor =
    std::invocable<Visitor, PointerParser const&> && std::invocable<Visitor, QueryParser const&> &&
    std::invocable<Visitor, PathParser const&> &&
    std::same_as<std::invoke_result_t<Visitor, PointerParser const&>,
                 std::invoke_result_t<Visitor, QueryParser const&>> &&
    std::same_as<std::invoke_result_t<Visitor, PointerParser const&>,
                 std::invoke_result_t<Visitor, PathParser const&>>;
}  // namespace detail

// Borrows the parser, path and callback for one strict synchronous update.
template <json_path_parser Parser, json_update_operation Operation>
std::expected<std::optional<Json>, StarException>
path_update(Json const& base, Parser&& parser, String const& path, Operation&& operation) {
    if (!detail::callable_available<String&, String const&, Utf8Cursor&>(parser))
        return std::unexpected(ParsingException("Cannot invoke an empty Json path parser"));
    if (!detail::callable_available<Json const&>(operation))
        return std::unexpected(TraversalException("Cannot invoke an empty Json path operation"));
    String buffer;
    buffer.reserve(path.utf8_size());
    // A parser or leaf callback may replace the caller's root while descendants are borrowed.
    Json const snapshot = base;
    return detail::update_path(buffer, snapshot, parser, path, Utf8Cursor(path.utf8()), operation);
}

class Path {
public:
    Path(PathParser parser, String const& path) : parser_(std::move(parser)), path_(path) {}

    template <json_path_readable JsonLike>
    std::expected<JsonLike, StarException> get(JsonLike const& base) const {
        return with_parser_([&](auto const& parser) { return path_get(base, parser, path_); });
    }

    template <json_path_rebuildable JsonLike, typename Operation>
    requires json_parent_operation<Operation, JsonLike>
    std::expected<JsonLike, StarException> apply(JsonLike const& base,
                                                 Operation&& operation) const {
        return with_parser_(
            [&](auto const& parser) { return path_apply(base, parser, path_, operation); });
    }

    template <json_path_rebuildable JsonLike, typename RootOperation, typename ObjectOperation,
              typename ArrayOperation>
    requires json_root_operation<RootOperation, JsonLike> &&
             json_object_operation<ObjectOperation, JsonLike> &&
             json_array_operation<ArrayOperation, JsonLike>
    std::expected<JsonLike, StarException>
    apply(JsonLike const& base, RootOperation&& rootOperation, ObjectOperation&& objectOperation,
          ArrayOperation&& arrayOperation) const {
        return with_parser_([&](auto const& parser) {
            return path_apply(base, parser, path_, rootOperation, objectOperation, arrayOperation);
        });
    }

    // Resolves a strict target with path_get_ref diagnostics and lazy parsing.
    // nullopt propagates without rebuilding; a replacement rebuilds each ancestor once.
    template <json_update_operation Operation>
    std::expected<std::optional<Json>, StarException> update(Json const& base,
                                                             Operation&& operation) const {
        return with_parser_(
            [&](auto const& parser) { return path_update(base, parser, path_, operation); });
    }

    template <json_path_settable JsonLike>
    std::expected<JsonLike, StarException> set(JsonLike const& base, JsonLike const& value) const {
        return with_parser_(
            [&](auto const& parser) { return path_set(base, parser, path_, value); });
    }

    template <json_path_removable JsonLike>
    std::expected<JsonLike, StarException> remove(JsonLike const& base) const {
        return with_parser_([&](auto const& parser) { return path_remove(base, parser, path_); });
    }

    template <json_path_addable JsonLike>
    std::expected<JsonLike, StarException> add(JsonLike const& base, JsonLike const& value) const {
        return with_parser_(
            [&](auto const& parser) { return path_add(base, parser, path_, value); });
    }

    String const& path() const {
        return path_;
    }
protected:
    Path(detail::PointerParser parser, String const& path) : parser_(parser), path_(path) {}
    Path(detail::QueryParser parser, String const& path) : parser_(parser), path_(path) {}
private:
    template <detail::parser_visitor Visitor>
    decltype(auto) with_parser_(Visitor&& visitor) const {
        return std::visit(std::forward<Visitor>(visitor), parser_);
    }

    std::variant<detail::PointerParser, detail::QueryParser, PathParser> parser_;
    String path_;
};

class Pointer : public Path {
public:
    Pointer(String const& path) : Path(detail::PointerParser{}, path) {}
};

class QueryPath : public Path {
public:
    QueryPath(String const& path) : Path(detail::QueryParser{}, path) {}
};
}}  // namespace Star::json_path

export module star.json_path;

export namespace Star::json_path {
using ::Star::json_path::json_array_operation;
using ::Star::json_path::json_object_operation;
using ::Star::json_path::json_parent_operation;
using ::Star::json_path::json_path_addable;
using ::Star::json_path::json_path_parser;
using ::Star::json_path::json_path_readable;
using ::Star::json_path::json_path_rebuildable;
using ::Star::json_path::json_path_removable;
using ::Star::json_path::json_path_settable;
using ::Star::json_path::json_root_operation;
using ::Star::json_path::json_update_operation;
using ::Star::json_path::parse_pointer;
using ::Star::json_path::parse_query_path;
using ::Star::json_path::ParsingException;
using ::Star::json_path::ParsingExceptionTag;
using ::Star::json_path::Path;
using ::Star::json_path::path_add;
using ::Star::json_path::path_apply;
using ::Star::json_path::path_find;
using ::Star::json_path::path_find_ref;
using ::Star::json_path::path_get;
using ::Star::json_path::path_get_ref;
using ::Star::json_path::path_remove;
using ::Star::json_path::path_set;
using ::Star::json_path::path_update;
using ::Star::json_path::PathParser;
using ::Star::json_path::Pointer;
using ::Star::json_path::QueryPath;
using ::Star::json_path::TraversalException;
using ::Star::json_path::TraversalExceptionTag;
using ::Star::json_path::TypeHint;
}  // namespace Star::json_path
