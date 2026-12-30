export module star.json_schema;

export import star.json_fields;
import std;
import star.bi_map;
import star.array;
import star.list;
import star.format;
import star.json_diagnostic;
import star.json_extra;
import star.map;
import star.math_common;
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

    auto read(Json const& source, Owner& object) const {
        auto decoder = [&]() -> decltype(auto) {
            if constexpr (std::same_as<Codec, Native>)
                return json_fields::detail::UseCodec{};
            else
                return (codec.decode);
        };
        using Decoder = decltype(decoder());
        if constexpr (!std::same_as<Default, std::monostate>) {
            auto make = [&] { return T(fallback); };
            using Binding = json_fields::detail::Field<mode, T, Decoder, std::string_view,
                                                        decltype(make)>;
            return Binding{key, object.*member, decoder(), make}.read(source);
        } else {
            using Binding = json_fields::detail::Field<mode, T, Decoder, std::string_view>;
            return Binding{key, object.*member, decoder(), {}}.read(source);
        }
    }

    bool included(Owner const& object) const {
        if constexpr (output == Output::Engaged)
            return (object.*member).has_value();
        return output != Output::Never;
    }

    static constexpr bool INFALLIBLE = [] {
        if constexpr (std::same_as<Codec, Native>)
            return requires(T const& value) {
                { JsonCodec<T>::ENCODE_INFALLIBLE(value) } -> std::same_as<Json>;
            } || std::same_as<T, Json> || std::same_as<T, String> || std::same_as<T, bool> ||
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
            if constexpr (!std::same_as<Codec, Native>)
                return std::invoke(codec.encode, value);
            else if constexpr (requires { JsonCodec<T>::ENCODE_INFALLIBLE(value); })
                return JsonCodec<T>::ENCODE_INFALLIBLE(value);
            else
                return Json(value);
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

template <typename... Fields>
constexpr void check_keys(Fields const&... fields) {
    std::array keys{fields.key...};
    for (std::size_t i = 0; i < keys.size(); ++i)
        for (std::size_t j = 0; j < i; ++j)
            if (keys[i] == keys[j])
                std::unreachable();  // Duplicate JSON schema key.
}

// Index repeated descriptor types without instantiating tuple constructors and
// std::apply's invocation machinery for every schema and operation.
template <std::size_t i, typename Field>
struct Slot {
    Field field;
};

template <typename Indices, typename... Fields>
struct Descriptors;

template <std::size_t... i, typename... Fields>
struct Descriptors<std::index_sequence<i...>, Fields...> : Slot<i, Fields>... {
    constexpr explicit Descriptors(Fields... fields) : Slot<i, Fields>{fields}... {}

    constexpr decltype(auto) apply(auto function) const {
        return function(Slot<i, Fields>::field...);
    }
};

template <typename... Fields>
using FieldList = Descriptors<std::index_sequence_for<Fields...>, Fields...>;

template <typename T, typename Check, typename... Fields>
class Schema {
public:
    constexpr Schema(Check check, Fields... fields) : check_(check), fields_(fields...) {
        // Construction always runs in the immediate factory, including inherited keys.
        check_keys(fields...);
        if ((!fields.member || ...))
            std::unreachable();
    }

    template <typename First, typename... Rest>
    requires std::same_as<Check, std::monostate> && std::derived_from<typename First::Object, T> &&
             (std::same_as<typename First::Object, typename Rest::Object> && ...)
    [[nodiscard]] consteval auto extend(First first, Rest... rest) const {
        return fields_.apply([&](auto const&... base) {
            return Schema<typename First::Object, Check, Fields..., First, Rest...>(
                check_, base..., first, rest...);
        });
    }

    template <typename Validator>
    requires std::same_as<Check, std::monostate> &&
             requires(Validator const& check, T const& value) {
                 { std::invoke(check, value) } -> std::same_as<std::expected<void, StarException>>;
             }
    [[nodiscard]] consteval auto validate_on_read(Validator check) const {
        return fields_.apply([&](auto const&... fields) {
            return Schema<T, Validator, Fields...>(check, fields...);
        });
    }

    // In-place reads intentionally commit the successful prefix. Json::as<T>()
    // instead builds a new object and publishes it only after validation.
    [[nodiscard]] std::expected<void, StarException> read_into(Json const& source,
                                                               T& object) const {
        std::expected<void, StarException> result;
        {
            Json snapshot = source;
            fields_.apply([&](auto const&... field) {
                (void)((result = field.read(snapshot, object)) && ...);
            });
        }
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
        fields_.apply([&](auto const&... fields) { (write(fields), ...); });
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
        fields_.apply([&](auto const&... fields) { (void)(write(fields) && ...); });
        return result;
    }

    [[nodiscard]] std::expected<Json, StarException> encode(T const& object) const {
        if constexpr ((Fields::INFALLIBLE && ...)) {
            // Fresh object, unique keys checked at construction.
            return encode_infallible(object);
        } else {
            JsonObject output;
            output.reserve(sizeof...(Fields));
            auto result = encode_into(output, object);
            if (!result)
                return std::unexpected(std::move(result.error()));
            return Json(std::move(output));
        }
    }

    constexpr void for_each_field(auto&& visit) const {
        fields_.apply([&](auto const&... field) { (static_cast<void>(visit(field)), ...); });
    }

private:
    [[no_unique_address]] Check check_;
    FieldList<Fields...> fields_;
};

template <typename T, typename S>
inline constexpr bool SCHEMA_FOR = false;
template <typename T, typename Check, typename... Fields>
inline constexpr bool SCHEMA_FOR<T, Schema<T, Check, Fields...>> = true;

template <typename Owner, typename... Steps>
struct Path {
    using Object = Owner;
    std::tuple<Steps...> steps;

    constexpr decltype(auto) get(Owner& owner) const {
        return std::apply([&](auto... step) -> decltype(auto) { return (owner .* ... .* step); },
                          steps);
    }
};

template <typename Owner, typename T>
constexpr auto path(T Owner::* member) {
    if (!member)
        std::unreachable();
    return Path<Owner, decltype(member)>{{member}};
}

template <typename Owner, typename... Steps>
constexpr auto path(Path<Owner, Steps...> value) {
    return value;
}

template <Mode mode, typename Access, typename Decoder, typename Default = std::monostate>
struct Input {
    using Object = typename Access::Object;
    std::string_view key;
    Access access;
    [[no_unique_address]] Decoder decoder;
    [[no_unique_address]] Default fallback;

    template <typename Context>
    auto read(Json const& source, Object& owner, Context& context) const {
        auto& target = access.get(owner);
        using Target = std::remove_cvref_t<decltype(target)>;
        using T = typename decltype([] {
            if constexpr (mode == Mode::Optional)
                return std::type_identity<typename Target::value_type>{};
            else
                return std::type_identity<Target>{};
        }())::type;
        auto decode = [&] {
            if constexpr (std::same_as<Decoder, Native>)
                return json_fields::detail::UseCodec{};
            else if constexpr (std::invocable<Decoder const&, Json const&, Context&>)
                return [&](Json const& input) { return std::invoke(decoder, input, context); };
            else
                return decoder;
        }();
        if constexpr (mode == Mode::Defaulted || mode == Mode::MissingDefault) {
            auto make = [&]() -> T {
                if constexpr (std::same_as<Default, std::monostate>)
                    return T{};
                else if constexpr (std::invocable<Default const&, Object const&, Context&>)
                    return std::invoke(fallback, std::as_const(owner), context);
                else if constexpr (std::invocable<Default const&, Object const&>)
                    return std::invoke(fallback, std::as_const(owner));
                else
                    return T(fallback);
            };
            using Binding = json_fields::detail::Field<mode, T, decltype(decode),
                                                        std::string_view, decltype(make)>;
            return Binding{key, target, decode, make}.read(source);
        } else {
            using Binding = json_fields::detail::Field<mode, T, decltype(decode), std::string_view>;
            return Binding{key, target, decode, {}}.read(source);
        }
    }
};

template <typename T, typename... Fields>
class ReadSchema {
public:
    consteval ReadSchema(Fields... fields) : fields_(fields...) {
        check_keys(fields...);
    }

    template <typename Context>
    [[nodiscard]] std::expected<void, StarException> read_into(Json const& source, T& object,
                                                               Context& context) const {
        Json snapshot = source;
        std::expected<void, StarException> result;
        fields_.apply([&](auto const&... field) {
            (void)((result = field.read(snapshot, object, context)) && ...);
        });
        return result;
    }

    [[nodiscard]] auto read_into(Json const& source, T& object) const {
        std::monostate context;
        return read_into(source, object, context);
    }

    constexpr void for_each_field(auto&& visit) const {
        fields_.apply([&](auto const&... field) { (static_cast<void>(visit(field)), ...); });
    }

private:
    FieldList<Fields...> fields_;
};
}  // namespace Star::json_schema_detail

export namespace Star::json_fields {
template <typename Owner, typename T, typename... Steps>
[[nodiscard]] consteval auto member_path(T Owner::* first, Steps... rest) {
    if (!first || (!rest || ...))
        std::unreachable();
    return json_schema_detail::Path<Owner, decltype(first), Steps...>{{first, rest...}};
}

template <typename Member, typename Decoder = json_schema_detail::Native>
[[nodiscard]] constexpr auto read_required(std::string_view key, Member member, Decoder decode = {}) {
    auto access = json_schema_detail::path(member);
    return json_schema_detail::Input<detail::Mode::Required, decltype(access), Decoder>{
        key, access, decode, {}};
}

template <typename Member, typename Decoder = json_schema_detail::Native>
[[nodiscard]] constexpr auto read_optional(std::string_view key, Member member, Decoder decode = {}) {
    auto access = json_schema_detail::path(member);
    return json_schema_detail::Input<detail::Mode::Optional, decltype(access), Decoder>{
        key, access, decode, {}};
}

template <typename Member, typename Decoder = json_schema_detail::Native>
[[nodiscard]] constexpr auto read_if_present(std::string_view key, Member member, Decoder decode = {}) {
    auto access = json_schema_detail::path(member);
    return json_schema_detail::Input<detail::Mode::IfPresent, decltype(access), Decoder>{
        key, access, decode, {}};
}

template <typename Member, typename Default = std::monostate,
          typename Decoder = json_schema_detail::Native>
[[nodiscard]] constexpr auto read_defaulted(std::string_view key, Member member,
                                           Default fallback = {}, Decoder decode = {}) {
    auto access = json_schema_detail::path(member);
    return json_schema_detail::Input<detail::Mode::Defaulted, decltype(access), Decoder, Default>{
        key, access, decode, fallback};
}

template <typename Member, typename Default = std::monostate,
          typename Decoder = json_schema_detail::Native>
[[nodiscard]] constexpr auto read_default_if_missing(std::string_view key, Member member,
                                                    Default fallback = {}, Decoder decode = {}) {
    auto access = json_schema_detail::path(member);
    return json_schema_detail::Input<detail::Mode::MissingDefault, decltype(access), Decoder, Default>{
        key, access, decode, fallback};
}

template <typename T, typename Check>
[[nodiscard]] constexpr auto checked_value(Check check) {
    return [check](Json const& source) -> std::expected<T, StarException> {
        auto value = json_decode<T>(source);
        if (value) {
            if (auto valid = std::invoke(check, std::as_const(*value)); !valid)
                return std::unexpected(std::move(valid.error()));
        }
        return value;
    };
}

template <typename T>
struct BoundedValue {
    T low;
    T high;

    std::expected<T, StarException> operator()(Json const& source) const {
        auto decoded = json_decode<T>(source);
        if (!decoded)
            return decoded;
        auto const& value = *decoded;
        if constexpr (finite_classifiable<T>)
            if (!is_finite(value))
                return std::unexpected(JsonException("Expected a finite number"));
        if (value < low || value > high)
            return std::unexpected(JsonException::format("Expected a value in [{}, {}]", low, high));
        return decoded;
    }
};

template <typename T>
[[nodiscard]] constexpr auto bounded_value(T low, T high) {
    return BoundedValue<T>{low, high};
}

template <typename Read, typename Write>
[[nodiscard]] constexpr auto converted(Read decode, Write encode) {
    return json_schema_detail::Conversion<Read, Write>{decode, encode};
}

template <auto const& names>
struct EnumReader {
    static constexpr auto& CHOICES = names;

    auto operator()(Json const& source) const {
        return source.string_ref().and_then([](auto text) { return enum_value<names>(text.get()); });
    }
};

template <auto const& names>
[[nodiscard]] constexpr auto enum_codec() {
    return converted(EnumReader<names>{}, enum_name<names>);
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
requires (std::same_as<typename First::Object, typename Rest::Object> && ...)
[[nodiscard]] consteval auto json_read_schema(First first, Rest... rest) {
    return json_schema_detail::ReadSchema<typename First::Object, First, Rest...>(first, rest...);
}

template <typename First, typename... Rest>
requires(std::same_as<typename First::Object, typename Rest::Object> && ...)
[[nodiscard]] consteval auto json_schema(First first, Rest... rest) {
    return json_schema_detail::Schema<typename First::Object, std::monostate, First,
                                      Rest...>({}, first, rest...);
}
}  // namespace Star

export namespace Star::json_metadata {
using Mode = json_fields::detail::Mode;
using Output = json_schema_detail::Output;

enum class Kind { Any, Boolean, Integer, Number, String, Enum, Array, Dictionary, Object, Custom };
enum class DefaultKind { None, ValueInitialized, Literal, Computed };

template <typename T>
struct Type {
    using Value = T;
    static constexpr Kind KIND = [] {
        if constexpr (std::same_as<T, Json>)
            return Kind::Any;
        else if constexpr (std::same_as<T, bool>)
            return Kind::Boolean;
        else if constexpr (std::integral<T>)
            return Kind::Integer;
        else if constexpr (std::floating_point<T>)
            return Kind::Number;
        else if constexpr (std::same_as<T, String>)
            return Kind::String;
        else if constexpr (std::is_enum_v<T>)
            return Kind::Enum;
        else if constexpr (requires { T::schema(); }) {
            if constexpr (json_schema_detail::SCHEMA_FOR<T, decltype(T::schema())>)
                return Kind::Object;
        }
        return Kind::Custom;
    }();
    static constexpr bool NULLABLE = std::same_as<T, Json>;
};

template <typename T>
struct Type<std::optional<T>> : Type<T> {
    static constexpr bool NULLABLE = true;
};

template <typename T>
struct Type<List<T>> {
    using Value = List<T>;
    using Element = Type<T>;
    static constexpr Kind KIND = Kind::Array;
    static constexpr bool NULLABLE = false;
};

template <>
struct Type<StringList> : Type<List<String>> {};

template <typename T, std::size_t n>
struct Type<Array<T, n>> : Type<List<T>> {
    using Value = Array<T, n>;
    static constexpr std::size_t extent = n;
};

template <typename T>
struct Type<StringMap<T>> {
    using Value = StringMap<T>;
    using Element = Type<T>;
    static constexpr Kind KIND = Kind::Dictionary;
    static constexpr bool NULLABLE = false;
};

// Descriptive only: converter contracts are not inferred from their C++ result.
struct Notes {
    std::string_view key;
    std::string_view description{};
    std::string_view since{};
    std::string_view deprecatedSince{};
    std::string_view converter{};
    std::string_view pattern{};
    std::optional<std::size_t> minLength{};
    std::optional<std::size_t> maxLength{};
    std::optional<double> minimum{};
    std::optional<double> maximum{};
};

template <typename T, Mode mode, Output output, typename Decoder, typename Default>
struct Field {
    using Target = Type<T>;
    static constexpr Mode INPUT = mode;
    static constexpr Output EMISSION = output;
    static constexpr bool REQUIRED = mode == Mode::Required;
    static constexpr bool CUSTOM = !std::same_as<Decoder, json_schema_detail::Native>;
    static constexpr DefaultKind DEFAULT_KIND = [] {
        if constexpr (mode != Mode::Defaulted && mode != Mode::MissingDefault)
            return DefaultKind::None;
        else if constexpr (std::same_as<Default, std::monostate>)
            return DefaultKind::ValueInitialized;
        else if constexpr (std::constructible_from<T, Default const&>)
            return DefaultKind::Literal;
        else
            return DefaultKind::Computed;
    }();
    std::string_view key;
    Decoder decoder;
    Default fallback;
    Notes notes;
};

template <Mode m, typename Owner, typename T, typename C, typename D, Output o>
constexpr auto inspect(json_schema_detail::Member<m, Owner, T, C, D, o> const& member,
                       Notes notes) {
    using Target = typename json_schema_detail::Member<m, Owner, T, C, D, o>::Target;
    if constexpr (std::same_as<C, json_schema_detail::Native>)
        return Field<Target, m, o, C, D>{member.key, member.codec, member.fallback, notes};
    else
        return Field<Target, m, o, decltype(member.codec.decode), D>{member.key,
                                                                     member.codec.decode,
                                                                     member.fallback, notes};
}

template <Mode m, typename Access, typename C, typename D>
constexpr auto inspect(json_schema_detail::Input<m, Access, C, D> const& member, Notes notes) {
    using T = std::remove_cvref_t<decltype(member.access.get(
        std::declval<typename Access::Object&>()))>;
    return Field<T, m, Output::Never, C, D>{member.key, member.decoder, member.fallback, notes};
}

// Sidecar annotations never enlarge the runtime descriptors.
template <typename Schema, std::size_t n>
struct Description {
    Schema schema;
    std::array<Notes, n> annotations;

    constexpr void visit(auto&& visitor) const {
        schema.for_each_field([&](auto const& member) {
            Notes notes{member.key};
            for (auto const& entry : annotations)
                if (entry.key == member.key)
                    notes = entry;
            visitor(inspect(member, notes));
        });
    }
};

template <typename Schema, typename... Entries>
requires (std::same_as<Entries, Notes> && ...)
consteval auto describe(Schema schema, Entries... entries) {
    std::array<Notes, sizeof...(entries)> annotations{entries...};
    for (std::size_t i = 0; i < annotations.size(); ++i) {
        auto const& entry = annotations[i];
        bool known = false;
        schema.for_each_field([&](auto const& member) { known |= entry.key == member.key; });
        if (!known || (entry.minLength && entry.maxLength && *entry.minLength > *entry.maxLength) ||
            (entry.minimum && entry.maximum && *entry.minimum > *entry.maximum))
            std::unreachable();
        for (std::size_t j = 0; j < i; ++j)
            if (annotations[j].key == entry.key)
                std::unreachable();
    }
    return Description<Schema, sizeof...(entries)>{schema, annotations};
}
}  // namespace Star::json_metadata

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
