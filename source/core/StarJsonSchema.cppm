export module star.json_schema;

export import star.json_fields;
import std;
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

enum class Mode { Required, Defaulted, Optional };

template <Mode mode, typename Owner, typename T, typename Codec, typename Default = std::monostate>
struct Member {
    using Object = Owner;
    using Target = std::conditional_t<mode == Mode::Optional, std::optional<T>, T>;

    std::string_view key;
    Target Owner::* member;
    [[no_unique_address]] Codec codec;
    [[no_unique_address]] Default fallback;

    // Reuse the runtime field reader for null policy, pinning and first-error order.
    auto bind(Owner& object) const {
        auto bindWith = [&](auto const&... decoder) {
            if constexpr (mode == Mode::Required)
                return json_fields::required(String(key), object.*member, decoder...);
            else if constexpr (mode == Mode::Optional)
                return json_fields::optional(String(key), object.*member, decoder...);
            else if constexpr (std::same_as<Default, std::monostate>)
                return json_fields::defaulted(String(key), object.*member, T{}, decoder...);
            else
                return json_fields::defaulted(String(key), object.*member, T(fallback), decoder...);
        };
        if constexpr (std::same_as<Codec, Native>)
            return bindWith();
        else
            return bindWith(codec.decode);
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

    [[nodiscard]] std::expected<Json, StarException> encode(T const& object) const {
        JsonObject output;
        output.reserve(sizeof...(Fields));
        std::expected<void, StarException> result;
        auto write = [&](auto const& field) {
            auto value = field.encode(object);
            if (!value) {
                result = std::unexpected(json_diagnostic::at(std::move(value.error()), field.key));
                return false;
            }
            output.try_emplace(String(field.key), std::move(*value));
            return true;
        };
        std::apply([&](auto const&... fields) { (void)(write(fields) && ...); }, fields_);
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
