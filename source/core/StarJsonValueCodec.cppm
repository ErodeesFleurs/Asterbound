export module star.json_value_codec;

import std;
import star.format;
export import star.json;

export namespace Star {
// Writing is independent of the DOM's read capability.
template <typename T>
concept json_encodable = requires(T const& value) {
    { JsonCodec<T>::encode(value) } -> std::same_as<std::expected<Json, StarException>>;
};

template <json_decodable T>
[[nodiscard]] std::expected<T, StarException> json_decode(Json const& value) {
    return value.as<T>();
}

template <json_encodable T>
[[nodiscard]] std::expected<Json, StarException> json_encode(T const& value) {
    return JsonCodec<T>::encode(value);
}
}  // namespace Star
