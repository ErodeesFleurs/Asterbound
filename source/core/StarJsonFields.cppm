export module star.json_fields;

export import star.json_codec;
import std;
import star.format;
import star.json;
import star.json_diagnostic;
import star.json_extra;
import star.string;

export namespace Star::json_fields::detail {
enum class Mode { Required, Defaulted, Optional, IfPresent, MissingDefault };
struct UseCodec {};

template <typename T, typename Converter>
concept field_decoder =
    (std::same_as<Converter, UseCodec> && json_decodable<T>) || json_converter<T, Converter&, Json>;

template <Mode mode, typename T, typename Converter, typename Key = String,
          typename Factory = std::monostate>
struct Field {
    using Target = std::conditional_t<mode == Mode::Optional, std::optional<T>, T>;

    // Runtime descriptors own their names. Schema names have static storage.
    Key key;
    Target& target;
    [[no_unique_address]] Converter converter;
    static constexpr bool HAS_DEFAULT = mode == Mode::Defaulted || mode == Mode::MissingDefault;
    static constexpr bool LAZY = !std::same_as<Factory, std::monostate>;
    [[no_unique_address]] std::conditional_t<LAZY, Factory,
                                            std::conditional_t<HAS_DEFAULT, T, std::monostate>> fallback;

    std::expected<void, StarException> assign(Json const& value) {
        auto decoded = [&] {
            if constexpr (std::same_as<Converter, UseCodec>)
                return json_decode<T>(value);
            else
                return json_extra_detail::convert<T>(converter, value);
        }();
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        if constexpr (mode == Mode::Optional)
            target.emplace(std::move(*decoded));
        else
            target = std::move(*decoded);
        return {};
    }

    std::expected<void, StarException> read(Json const& source) {
        auto result = read_value(source);
        if (!result)
            return std::unexpected(json_diagnostic::child<T>(std::move(result.error()), source,
                                                             json_detail::KeyView(key)));
        return {};
    }

    std::expected<void, StarException> read_value(Json const& source) {
        if constexpr (mode == Mode::Required) {
            auto field = json_detail::require_field(source, key);
            if (!field)
                return std::unexpected(std::move(field.error()));
            return assign(field->get());
        } else {
            auto field = source.find(key);
            if (!field)
                return std::unexpected(std::move(field.error()));
            if (*field && (mode == Mode::IfPresent || mode == Mode::MissingDefault ||
                           !(*field)->get().is_null()))
                return assign((*field)->get());
            if constexpr (mode == Mode::Optional)
                target.reset();
            else if constexpr (LAZY)
                target = std::invoke(fallback);
            else if constexpr (HAS_DEFAULT)
                target = std::move(fallback);
            return {};
        }
    }
};
}  // namespace Star::json_fields::detail

export namespace Star::json_fields {
// Descriptors borrow their destination and lvalue converters. No lookup or
// conversion runs until read_fields reaches the descriptor.
template <typename T, typename Converter = detail::UseCodec>
requires detail::field_decoder<T, Converter> && std::is_move_assignable_v<T>
[[nodiscard]] auto required(String key, T& target, Converter&& converter = {}) {
    return detail::Field<detail::Mode::Required, T, Converter>{std::move(key),
                                                               target,
                                                               std::forward<Converter>(converter),
                                                               {}};
}

// Missing and null both select the fallback, as for typed keyed getters.
template <typename T, typename Converter = detail::UseCodec>
requires detail::field_decoder<T, Converter> && std::is_move_assignable_v<T>
[[nodiscard]] auto defaulted(String key, T& target, std::type_identity_t<T> fallback,
                             Converter&& converter = {}) {
    return detail::Field<detail::Mode::Defaulted, T, Converter>{std::move(key), target,
                                                                std::forward<Converter>(converter),
                                                                std::move(fallback)};
}

// Missing and null both clear the optional. Decode an engaged value before replacing it.
template <typename T, typename Converter = detail::UseCodec>
requires detail::field_decoder<T, Converter> && std::is_move_constructible_v<T>
[[nodiscard]] auto optional(String key, std::optional<T>& target, Converter&& converter = {}) {
    return detail::Field<detail::Mode::Optional, T, Converter>{std::move(key),
                                                               target,
                                                               std::forward<Converter>(converter),
                                                               {}};
}

// Only a missing key leaves the destination untouched. Null is a real input.
template <typename T, typename Converter = detail::UseCodec>
requires detail::field_decoder<T, Converter> && std::is_move_assignable_v<T>
[[nodiscard]] auto if_present(String key, T& target, Converter&& converter = {}) {
    return detail::Field<detail::Mode::IfPresent, T, Converter>{std::move(key),
                                                                target,
                                                                std::forward<Converter>(converter),
                                                                {}};
}

// Pin one immutable snapshot: a converter or destination can replace the caller's
// root. Commit in declaration order, leaving the successful prefix on failure.
template <detail::Mode... modes, typename... T, typename... Converter, typename... Key>
requires(sizeof...(T) > 0)
[[nodiscard]] std::expected<void, StarException>
read_fields(Json source, detail::Field<modes, T, Converter, Key>... fields) {
    std::expected<void, StarException> result;
    auto read = [&](auto& field) {
        result = field.read(source);
        return result.has_value();
    };
    (void)(read(fields) && ...);
    return result;
}
}  // namespace Star::json_fields
