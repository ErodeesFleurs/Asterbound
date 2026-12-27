export module star.json_schema;

export import star.json_fields;
import std;
import star.bi_map;
import star.format;
import star.json_diagnostic;
import star.json_extra;
import star.map;
import star.string;

namespace Star::json_schema_detail {
struct Native {};

template <typename Read, typename Write>
struct Conversion {
    [[no_unique_address]] Read decode;
    [[no_unique_address]] Write encode;
};

template <typename Codec, typename T>
concept bidirectional = (std::same_as<Codec, Native> && json_decodable<T> && json_encodable<T>) ||
                        requires(Codec const& codec, Json const& source, T const& value) {
                            json_extra_detail::convert<T>(codec.decode, source);
                            json_extra_detail::convert<Json>(codec.encode, value);
                        };

using json_fields::detail::Mode;

enum class Output { Always, Engaged, Never };

template <Mode mode, typename Owner, typename T, typename Codec, typename Default = std::monostate,
          Output output = Output::Always>
struct Member {
    using Object = Owner;
    using Target = std::conditional_t<mode == Mode::Optional, std::optional<T>, T>;

    std::string_view key;
    Target Owner::* member;
    [[no_unique_address]] Codec codec;
    [[no_unique_address]] Default fallback;

    // Reuse the runtime field reader for null policy, pinning and first-error order.
    auto bind(Owner& object) const {
        auto bindWith = [&]<typename Decoder>(Decoder&& decoder) {
            using Binding = json_fields::detail::Field<mode, T, Decoder, std::string_view>;
            if constexpr (!std::same_as<Default, std::monostate>)
                return Binding{key, object.*member, std::forward<Decoder>(decoder), T(fallback)};
            else
                return Binding{key, object.*member, std::forward<Decoder>(decoder), {}};
        };
        if constexpr (std::same_as<Codec, Native>)
            return bindWith(json_fields::detail::UseCodec{});
        else
            return bindWith(codec.decode);
    }

    bool included(Owner const& object) const {
        if constexpr (output == Output::Engaged)
            return (object.*member).has_value();
        return output != Output::Never;
    }

    static constexpr bool INFALLIBLE = [] {
        if constexpr (std::same_as<Codec, Native>)
            return std::same_as<T, Json> || std::same_as<T, String> || std::same_as<T, bool> ||
                   std::same_as<T, int> || std::same_as<T, unsigned> ||
                   std::same_as<T, std::int64_t> || std::same_as<T, std::uint64_t> ||
                   std::same_as<T, float> || std::same_as<T, double>;
        else
            return requires(Codec const& c, T const& v) {
                { std::invoke(c.encode, v) } -> std::same_as<Json>;
            };
    }();

    Json encode_infallible(Owner const& object) const requires INFALLIBLE {
        auto write = [&](T const& value) {
            if constexpr (std::same_as<Codec, Native>)
                return Json(value);
            else
                return std::invoke(codec.encode, value);
        };
        auto const& value = object.*member;
        if constexpr (mode == Mode::Optional)
            return value ? write(*value) : Json();
        else
            return write(value);
    }

    std::expected<Json, StarException> encode(Owner const& object) const {
        auto write = [&](T const& value) {
            if constexpr (std::same_as<Codec, Native>)
                return json_encode(value);
            else
                return json_extra_detail::convert<Json>(codec.encode, value);
        };
        auto const& value = object.*member;
        if constexpr (mode == Mode::Optional) {
            if (!value)
                return Json();
            return write(*value);
        } else {
            return write(value);
        }
    }
};

template <typename T, typename Check, typename... Fields>
class Schema {
public:
    constexpr Schema(Check check, Fields... fields) : check_(check), fields_(fields...) {
        // Construction always runs in the immediate factory, including inherited keys.
        std::array keys{fields.key...};
        for (std::size_t i = 0; i < keys.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (keys[i] == keys[j])
                    std::unreachable();  // Duplicate JSON schema key.
        if ((!fields.member || ...))
            std::unreachable();
    }

    template <typename First, typename... Rest>
    requires std::same_as<Check, std::monostate> && std::derived_from<typename First::Object, T> &&
             (std::same_as<typename First::Object, typename Rest::Object> && ...)
    [[nodiscard]] consteval auto extend(First first, Rest... rest) const {
        return std::apply(
            [&](auto const&... base) {
                return Schema<typename First::Object, Check, Fields..., First, Rest...>(check_,
                                                                                        base...,
                                                                                        first,
                                                                                        rest...);
            },
            fields_);
    }

    template <typename Validator>
    requires std::same_as<Check, std::monostate> &&
             requires(Validator const& check, T const& value) {
                 { std::invoke(check, value) } -> std::same_as<std::expected<void, StarException>>;
             }
    [[nodiscard]] consteval auto validate_on_read(Validator check) const {
        return std::apply(
            [&](auto const&... fields) {
                return Schema<T, Validator, Fields...>(check, fields...);
            },
            fields_);
    }

    // In-place reads intentionally commit the successful prefix. Json::as<T>()
    // instead builds a new object and publishes it only after validation.
    [[nodiscard]] std::expected<void, StarException> read_into(Json const& source,
                                                               T& object) const {
        auto result = std::apply(
            [&](auto const&... fields) {
                return json_fields::read_fields(source, fields.bind(object)...);
            },
            fields_);
        if constexpr (!std::same_as<Check, std::monostate>) {
            if (result)
                return std::invoke(check_, std::as_const(object));
        }
        return result;
    }

    [[nodiscard]] Json encode_infallible(T const& object) const
    requires (Fields::INFALLIBLE && ...)
    {
        JsonObject output;
        output.reserve(sizeof...(Fields));
        auto write = [&](auto const& field) {
            if (field.included(object))
                output.try_emplace(String(field.key), field.encode_infallible(object));
        };
        std::apply([&](auto const&... fields) { (write(fields), ...); }, fields_);
        return Json(std::move(output));
    }

    [[nodiscard]] std::expected<void, StarException> encode_into(JsonObject& output,
                                                                 T const& object) const {
        std::expected<void, StarException> result;
        auto write = [&](auto const& field) {
            if (!field.included(object))
                return true;
            auto value = field.encode(object);
            if (!value) {
                result = std::unexpected(json_diagnostic::at(std::move(value.error()), field.key));
                return false;
            }
            if (!output.try_emplace(String(field.key), std::move(*value)).second) {
                result = std::unexpected(JsonException::format("Duplicate schema key '{}'", field.key));
                return false;
            }
            return true;
        };
        std::apply([&](auto const&... fields) { (void)(write(fields) && ...); }, fields_);
        return result;
    }

    [[nodiscard]] std::expected<Json, StarException> encode(T const& object) const {
        JsonObject output;
        output.reserve(sizeof...(Fields));
        auto result = encode_into(output, object);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return Json(std::move(output));
    }
private:
    [[no_unique_address]] Check check_;
    std::tuple<Fields...> fields_;
};

template <typename T, typename S>
inline constexpr bool SCHEMA_FOR = false;
template <typename T, typename Check, typename... Fields>
inline constexpr bool SCHEMA_FOR<T, Schema<T, Check, Fields...>> = true;
}  // namespace Star::json_schema_detail

export namespace Star::json_fields {
template <typename Read, typename Write>
[[nodiscard]] constexpr auto converted(Read decode, Write encode) {
    return json_schema_detail::Conversion<Read, Write>{decode, encode};
}

template <auto const& names>
[[nodiscard]] constexpr auto enum_codec() {
    return converted([](Json const& source) {
        return source.string_ref().and_then([](auto text) { return enum_value<names>(text.get()); });
    }, enum_name<names>);
}

template <typename Owner, typename T, typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_assignable_v<T>
[[nodiscard]] constexpr auto if_present(std::string_view key, T Owner::* member, Codec codec = {}) {
    return json_schema_detail::Member<detail::Mode::IfPresent, Owner, T, Codec>{key, member, codec, {}};
}

template <typename Owner, typename T, typename Default, typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_assignable_v<T> &&
         std::constructible_from<T, Default const&>
[[nodiscard]] constexpr auto default_if_missing(std::string_view key, T Owner::* member,
                                               Default fallback, Codec codec = {}) {
    return json_schema_detail::Member<detail::Mode::MissingDefault, Owner, T, Codec, Default>{
        key, member, codec, fallback};
}

template <typename Owner, typename T, typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_constructible_v<T>
[[nodiscard]] constexpr auto optional_omit(std::string_view key, std::optional<T> Owner::* member,
                                          Codec codec = {}) {
    return json_schema_detail::Member<detail::Mode::Optional, Owner, T, Codec, std::monostate,
                                      json_schema_detail::Output::Engaged>{key, member, codec, {}};
}

template <typename Owner, typename T>
requires json_decodable<T> && json_encodable<T> && std::is_move_constructible_v<T>
[[nodiscard]] constexpr auto optional_read_only(std::string_view key,
                                               std::optional<T> Owner::* member) {
    return json_schema_detail::Member<detail::Mode::Optional, Owner, T, json_schema_detail::Native,
                                      std::monostate, json_schema_detail::Output::Never>{
        key, member, {}, {}};
}

template <typename Owner, typename T, typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_assignable_v<T>
[[nodiscard]] constexpr auto required(std::string_view key, T Owner::* member, Codec codec = {}) {
    return json_schema_detail::Member<json_schema_detail::Mode::Required, Owner, T, Codec>{key,
                                                                                           member,
                                                                                           codec,
                                                                                           {}};
}

template <typename Owner, typename T, typename Default = std::monostate,
          typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_assignable_v<T> &&
         ((std::same_as<Default, std::monostate> && std::default_initializable<T>) ||
          std::constructible_from<T, Default const&>)
[[nodiscard]] constexpr auto defaulted(std::string_view key, T Owner::* member,
                                       Default fallback = {}, Codec codec = {}) {
    return json_schema_detail::Member<json_schema_detail::Mode::Defaulted, Owner, T, Codec,
                                      Default>{key, member, codec, fallback};
}

template <typename Owner, typename T, typename Codec = json_schema_detail::Native>
requires json_schema_detail::bidirectional<Codec, T> && std::is_move_constructible_v<T>
[[nodiscard]] constexpr auto optional(std::string_view key, std::optional<T> Owner::* member,
                                      Codec codec = {}) {
    return json_schema_detail::Member<json_schema_detail::Mode::Optional, Owner, T, Codec>{key,
                                                                                           member,
                                                                                           codec,
                                                                                           {}};
}
}  // namespace Star::json_fields

export namespace Star {
template <typename First, typename... Rest>
requires(std::same_as<typename First::Object, typename Rest::Object> && ...)
[[nodiscard]] consteval auto json_schema(First first, Rest... rest) {
    return json_schema_detail::Schema<typename First::Object, std::monostate, First,
                                      Rest...>({}, first, rest...);
}
}  // namespace Star

namespace Star {
// Only opt in the exact owner. An inherited schema must not slice a derived object.
template <typename T>
requires json_schema_detail::SCHEMA_FOR<T, decltype(T::schema())>
struct JsonCodec<T> {
    static constexpr auto SCHEMA = T::schema();

    static std::expected<T, StarException> decode(Json const& source)
    requires std::default_initializable<T> && std::move_constructible<T>
    {
        T result{};
        if (auto read = SCHEMA.read_into(source, result); !read)
            return std::unexpected(std::move(read.error()));
        return result;
    }

    static std::expected<Json, StarException> encode(T const& value) {
        return SCHEMA.encode(value);
    }
};
}  // namespace Star
