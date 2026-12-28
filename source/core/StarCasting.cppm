module;
import std;
import star.format;
import star.type_identity;

namespace Star {

struct PointerConvertExceptionTag {
    static constexpr std::string_view name() {
        return "PointerConvertException";
    }
};
using PointerConvertException = StarError<PointerConvertExceptionTag, StarException>;

template <typename T>
concept cast_target = std::is_void_v<T> || std::is_object_v<T>;

template <typename T>
concept cast_source = std::is_object_v<T> || std::is_void_v<T>;

template <cast_target Target, cast_source Source>
using CastResultT = std::conditional_t<std::is_const_v<Source>, std::add_const_t<Target>, Target>;

template <typename Target, typename Source>
concept capability_castable =
    cast_target<Target> && cast_source<Source> &&
    (!std::is_const_v<Source> || std::is_const_v<Target>) &&
    (std::is_convertible_v<std::add_pointer_t<Source>, std::add_pointer_t<Target>> ||
     (std::is_class_v<Target> && capability_queryable<Source>));

template <typename Target, typename Source>
concept reference_castable =
    cast_target<Target> && cast_source<Source> && !std::is_void_v<Target> &&
    capability_castable<CastResultT<Target, Source>, Source>;

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
auto as_ref(Source& value) noexcept
    -> std::optional<std::reference_wrapper<CastResultT<Target, Source>>> {
    using Result = CastResultT<Target, Source>;
    if constexpr (std::is_convertible_v<std::add_pointer_t<Source>, std::add_pointer_t<Result>>) {
        return std::reference_wrapper<Result>(static_cast<Result&>(value));
    } else {
        if (auto adjusted = query_type<std::remove_cv_t<Target>>(value))
            return std::reference_wrapper<Result>(const_cast<Result&>(adjusted->get()));
        return std::nullopt;
    }
}

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
void as_ref(Source const&&) = delete;

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
auto as_ref(std::optional<std::reference_wrapper<Source>> value) noexcept
    -> std::optional<std::reference_wrapper<CastResultT<Target, Source>>> {
    return value ? as_ref<Target>(value->get()) : std::nullopt;
}

template <cast_target Target, typename Owner>
auto alias_cast(Owner&& owner) noexcept {
    using Source = typename std::remove_cvref_t<Owner>::element_type;
    using Result = CastResultT<Target, Source>;
    using Alias = std::shared_ptr<Result>;
    if (owner) {
        if constexpr (std::is_convertible_v<std::add_pointer_t<Source>,
                                            std::add_pointer_t<Result>>) {
            return Alias(std::forward<Owner>(owner), owner.get());
        } else if (auto adjusted = as_ref<Target>(*owner.get())) {
            return Alias(std::forward<Owner>(owner), std::addressof(adjusted->get()));
        }
    }
    return Alias{};
}

template <cast_target Target, cast_source Source>
requires capability_castable<CastResultT<Target, Source>,
                             typename std::shared_ptr<Source>::element_type>
std::shared_ptr<CastResultT<Target, Source>> as(std::shared_ptr<Source> const& owner) noexcept {
    return alias_cast<Target>(owner);
}

template <cast_target Target, cast_source Source>
requires capability_castable<CastResultT<Target, Source>,
                             typename std::shared_ptr<Source>::element_type>
std::shared_ptr<CastResultT<Target, Source>> as(std::shared_ptr<Source>&& owner) noexcept {
    return alias_cast<Target>(std::move(owner));
}

template <cast_target Target, cast_source Source>
requires capability_castable<CastResultT<Target, Source>,
                             typename std::shared_ptr<Source>::element_type>
bool is(std::shared_ptr<Source> const& owner) noexcept {
    using Element = typename std::shared_ptr<Source>::element_type;
    using Result = CastResultT<Target, Source>;
    if constexpr (std::is_convertible_v<std::add_pointer_t<Element>, std::add_pointer_t<Result>>)
        return static_cast<bool>(owner);
    else
        return owner && as_ref<Target>(*owner.get()).has_value();
}

// Checked transfers must preserve the owner on failure, including null aliases.
// An arbitrary ADL as() can consume on failure, so only opt in known transfers.
template <typename Owner>
struct OwnerCast;

template <typename Source>
struct OwnerCast<std::shared_ptr<Source>> {
    template <cast_target Target, typename Ptr>
    static auto try_cast(Ptr& value) noexcept
        -> decltype(Star::as<Target>(std::forward<Ptr>(value))) {
        return Star::as<Target>(std::forward<Ptr>(value));
    }
};

template <typename Target, typename Ptr>
concept cast_input = cast_target<Target> && requires(Ptr& value) {
    OwnerCast<std::remove_cvref_t<Ptr>>::template try_cast<Target, Ptr>(value);
};

template <cast_target Target, typename Ptr>
requires cast_input<Target, Ptr>
[[nodiscard]] auto convert(Ptr&& value) -> std::expected<
    decltype(OwnerCast<std::remove_cvref_t<Ptr>>::template try_cast<Target, Ptr>(value)),
    StarException> {
    if (!value)
        return std::unexpected(
            PointerConvertException::format("Could not convert from nullptr to {}",
                                            type_name<Target>()));
    if (auto result = OwnerCast<std::remove_cvref_t<Ptr>>::template try_cast<Target, Ptr>(value))
        return result;
    if constexpr (requires { value->dynamic_type_name(); }) {
        return std::unexpected(PointerConvertException::format("Could not convert from {} to {}",
                                                               value->dynamic_type_name(),
                                                               type_name<Target>()));
    } else {
        using Source = typename std::pointer_traits<std::remove_cvref_t<Ptr>>::element_type;
        return std::unexpected(PointerConvertException::format("Could not convert from {} to {}",
                                                               type_name<Source>(),
                                                               type_name<Target>()));
    }
}

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
[[nodiscard]] auto convert_ref(Source& value)
    -> std::expected<std::reference_wrapper<CastResultT<Target, Source>>, StarException> {
    if (auto result = as_ref<Target>(value))
        return *result;
    using Result = CastResultT<Target, Source>;
    if constexpr (requires { value.dynamic_type_name(); })
        return std::unexpected(PointerConvertException::format("Could not convert from {} to {}",
                                                               value.dynamic_type_name(),
                                                               type_name<Result>()));
    else
        return std::unexpected(PointerConvertException::format("Could not convert from {} to {}",
                                                               type_name<Source>(),
                                                               type_name<Result>()));
}

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
void convert_ref(Source const&&) = delete;

template <cast_target Target, cast_source Source>
requires reference_castable<Target, Source>
[[nodiscard]] auto convert_ref(std::optional<std::reference_wrapper<Source>> value)
    -> std::expected<std::reference_wrapper<CastResultT<Target, Source>>, StarException> {
    if (value)
        return convert_ref<Target>(value->get());
    return std::unexpected(PointerConvertException::format("Could not convert from nullptr to {}",
                                                           type_name<Target>()));
}
}  // namespace Star

export module star.casting;

export namespace Star {
using ::Star::as;
using ::Star::as_ref;
using ::Star::capability_castable;
using ::Star::cast_input;
using ::Star::CastResultT;
using ::Star::cast_source;
using ::Star::cast_target;
using ::Star::convert;
using ::Star::convert_ref;
using ::Star::is;
using ::Star::OwnerCast;
using ::Star::PointerConvertException;
using ::Star::PointerConvertExceptionTag;
using ::Star::reference_castable;
}  // namespace Star
