export module star.json_codec;

export import star.json_value_codec;
import std;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.map;
import star.set;
import star.string;
import star.weighted_pool;
import star.vector;
import star.rect;
import star.line;
import star.poly;
import star.matrix3;
import star.color;
import star.directives;

namespace Star {
// Use the converter overloads: they retain input ownership across callbacks and
// stop at the first error. A container only needs the direction being used.
template <typename T>
struct JsonCodec<List<T>> {
    static std::expected<List<T>, StarException> decode(Json const& value)
    requires json_decodable<T>
    {
        return json_to_list<T>(value, json_decode<T>);
    }

    static std::expected<Json, StarException> encode(List<T> const& values)
    requires json_encodable<T>
    {
        return json_from_list(values, json_encode<T>);
    }
};

template <typename T>
struct JsonCodec<StringMap<T>> {
    static std::expected<StringMap<T>, StarException> decode(Json const& value)
    requires json_decodable<T>
    {
        return json_to_map_v<StringMap<T>>(value, json_decode<T>);
    }

    static std::expected<Json, StarException> encode(StringMap<T> const& values)
    requires json_encodable<T>
    {
        return json_from_map_v(values, json_encode<T>);
    }
};

template <typename T>
struct JsonCodec<std::optional<T>> {
    static std::expected<std::optional<T>, StarException> decode(Json const& value)
    requires json_decodable<T>
    {
        return json_to_optional<T>(value, json_decode<T>);
    }

    static std::expected<Json, StarException> encode(std::optional<T> const& value)
    requires json_encodable<T>
    {
        return json_from_optional(value, json_encode<T>);
    }
};

template <typename T>
struct JsonCodec<WeightedPool<T>> {
    static std::expected<WeightedPool<T>, StarException> decode(Json const& value)
    requires json_decodable<T>
    {
        return json_to_weighted_pool<T>(value, json_decode<T>);
    }

    static std::expected<Json, StarException> encode(WeightedPool<T> const& pool)
    requires json_encodable<T>
    {
        return json_from_weighted_pool(pool, json_encode<T>);
    }
};

namespace json_codec_detail {
// Existing domain readers retain their shape, numeric and error-order rules.
template <typename T, auto& Read, auto& Write>
struct Domain {
    static std::expected<T, StarException> decode(Json const& value) {
        return Read(value);
    }
    static std::expected<Json, StarException> encode(T const& value) {
        return Write(value);
    }
};

template <typename T, std::size_t N>
Json encode_vector(Vector<T, N> const& value) {
    JsonArray result;
    result.reserve(N);
    for (std::size_t i = 0; i < N; ++i)
        result.emplace_back(value[i]);
    return result;
}

template <typename T>
Json encode_polygon(Polygon<T> const& value) {
    JsonArray result;
    result.reserve(value.sides());
    for (auto const& vertex : value.vertices())
        result.push_back(encode_vector(vertex));
    return result;
}
}  // namespace json_codec_detail

template <>
struct JsonCodec<Vec2D>
    : json_codec_detail::Domain<Vec2D, json_to_vec2d, json_codec_detail::encode_vector<double, 2>> {
};
template <>
struct JsonCodec<Vec2F> : json_codec_detail::Domain<Vec2F, json_to_vec2f, json_from_vec2f> {};
template <>
struct JsonCodec<Vec2I> : json_codec_detail::Domain<Vec2I, json_to_vec2i, json_from_vec2i> {};
template <>
struct JsonCodec<Vec2U> : json_codec_detail::Domain<Vec2U, json_to_vec2u, json_from_vec2u> {};
template <>
struct JsonCodec<Vec2B> : json_codec_detail::Domain<Vec2B, json_to_vec2b, json_from_vec2b> {};
template <>
struct JsonCodec<Vec3D>
    : json_codec_detail::Domain<Vec3D, json_to_vec3d, json_codec_detail::encode_vector<double, 3>> {
};
template <>
struct JsonCodec<Vec3F> : json_codec_detail::Domain<Vec3F, json_to_vec3f, json_from_vec3f> {};
template <>
struct JsonCodec<Vec3I> : json_codec_detail::Domain<Vec3I, json_to_vec3i, json_from_vec3i> {};
template <>
struct JsonCodec<Vec3B>
    : json_codec_detail::Domain<Vec3B, json_to_vec3b,
                                json_codec_detail::encode_vector<std::uint8_t, 3>> {};
template <>
struct JsonCodec<Vec4B>
    : json_codec_detail::Domain<Vec4B, json_to_vec4b,
                                json_codec_detail::encode_vector<std::uint8_t, 4>> {};
template <>
struct JsonCodec<Vec4I>
    : json_codec_detail::Domain<Vec4I, json_to_vec4i, json_codec_detail::encode_vector<int, 4>> {};
template <>
struct JsonCodec<Vec4F>
    : json_codec_detail::Domain<Vec4F, json_to_vec4f, json_codec_detail::encode_vector<float, 4>> {
};

template <>
struct JsonCodec<RectD> : json_codec_detail::Domain<RectD, json_to_rectd, json_from_rectd> {};
template <>
struct JsonCodec<RectF> : json_codec_detail::Domain<RectF, json_to_rectf, json_from_rectf> {};
template <>
struct JsonCodec<RectI> : json_codec_detail::Domain<RectI, json_to_recti, json_from_recti> {};
template <>
struct JsonCodec<RectU> : json_codec_detail::Domain<RectU, json_to_rectu, json_from_rectu> {};
template <>
struct JsonCodec<PolyD>
    : json_codec_detail::Domain<PolyD, json_to_polyd, json_codec_detail::encode_polygon<double>> {};
template <>
struct JsonCodec<PolyF> : json_codec_detail::Domain<PolyF, json_to_polyf, json_from_polyf> {};
template <>
struct JsonCodec<PolyI>
    : json_codec_detail::Domain<PolyI, json_to_polyi, json_codec_detail::encode_polygon<int>> {};
template <>
struct JsonCodec<Line2F> : json_codec_detail::Domain<Line2F, json_to_line2f, json_from_line2f> {};
template <>
struct JsonCodec<Mat3F> : json_codec_detail::Domain<Mat3F, json_to_mat3f, json_from_mat3f> {};
template <>
struct JsonCodec<Color> : json_codec_detail::Domain<Color, json_to_color, json_from_color> {};
template <>
struct JsonCodec<StringList>
    : json_codec_detail::Domain<StringList, json_to_string_list, json_from_string_list> {};
template <>
struct JsonCodec<StringSet>
    : json_codec_detail::Domain<StringSet, json_to_string_set, json_from_string_set> {};
// Unlike ordinary lists, the directives writer omits empty entries.
template <>
struct JsonCodec<List<Directives>>
    : json_codec_detail::Domain<List<Directives>, json_to_directives_list,
                                json_from_directives_list> {};
}  // namespace Star
