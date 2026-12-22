export module star.json_value_codec;

import std;
import star.format;
import star.json;
import star.json_diagnostic;
import star.string;
import star.list;
import star.map;

export namespace Star {
// Specialize for an owning value type. Reading and writing are independent capabilities.
template <typename T>
struct JsonCodec;

template <typename T>
concept json_decodable = requires(Json const& value) {
    { JsonCodec<T>::decode(value) } -> std::same_as<std::expected<T, StarException>>;
};

template <typename T>
concept json_encodable = requires(T const& value) {
    { JsonCodec<T>::encode(value) } -> std::same_as<std::expected<Json, StarException>>;
};

template <json_decodable T>
[[nodiscard]] std::expected<T, StarException> json_decode(Json const& value) {
    auto result = JsonCodec<T>::decode(value);
    if (!result)
        return std::unexpected(json_diagnostic::leaf(std::move(result.error()), value,
                                                     json_diagnostic::expected_type<T>()));
    return result;
}

template <json_encodable T>
[[nodiscard]] std::expected<Json, StarException> json_encode(T const& value) {
    return JsonCodec<T>::encode(value);
}
}  // namespace Star

namespace Star::json_codec_detail {
template <typename T, auto Read>
struct Native {
    static std::expected<T, StarException> decode(Json const& value) {
        return (value.*Read)();
    }

    static std::expected<Json, StarException> encode(T const& value) {
        return Json(value);
    }
};
}  // namespace Star::json_codec_detail

namespace Star {
template <>
struct JsonCodec<Json> {
    static std::expected<Json, StarException> decode(Json const& value) {
        return value;
    }
    static std::expected<Json, StarException> encode(Json const& value) {
        return value;
    }
};

template <>
struct JsonCodec<bool> : json_codec_detail::Native<bool, &Json::to_bool> {};
template <>
struct JsonCodec<float> : json_codec_detail::Native<float, &Json::to_float> {};
template <>
struct JsonCodec<double> : json_codec_detail::Native<double, &Json::to_double> {};
// Preserve Json's integer coercions, including narrowing for int/unsigned collections.
// The null <-> npos convention is specific to json_to_size, not to uint64_t.
template <>
struct JsonCodec<std::int64_t> : json_codec_detail::Native<std::int64_t, &Json::to_int> {};
template <>
struct JsonCodec<std::uint64_t> : json_codec_detail::Native<std::uint64_t, &Json::to_uint> {};
template <>
struct JsonCodec<int> : json_codec_detail::Native<int, &Json::to_int> {};
template <>
struct JsonCodec<unsigned> : json_codec_detail::Native<unsigned, &Json::to_uint> {};
template <>
struct JsonCodec<String> : json_codec_detail::Native<String, &Json::to_string> {};
template <>
struct JsonCodec<JsonArray> : json_codec_detail::Native<JsonArray, &Json::to_array> {};
template <>
struct JsonCodec<JsonObject> : json_codec_detail::Native<JsonObject, &Json::to_object> {};
}  // namespace Star
