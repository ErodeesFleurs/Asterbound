import star.json_extra;
import star.json_codec;
import star.json_diagnostic;
import std;
import star.memory;
import star.string;
import star.list;
import star.json;
import star.format;
import star.random;
import star.color;
import star.set;
import star.weighted_pool;
import star.directives;
import star.vector;
import star.matrix3;
import star.line;
import star.rect;
import star.poly;

namespace Star {

std::expected<std::size_t, StarException> json_to_size(Json const& v) {
    if (v.is_null())
        return npos;
    if (!v.can_convert(Json::Type::Int))
        return std::unexpected(JsonException("Json not an int in jsonToSize"));
    return v.to_uint();
}

Json json_from_size(std::size_t s) {
    return s == npos ? Json() : Json(s);
}

namespace {
template <typename Component, std::size_t dimension>
requires(std::integral<Component> || std::floating_point<Component>)
std::expected<Vector<Component, dimension>, StarException>
json_vector(Json const& source, std::string_view diagnostic) {
    auto components = source.array_ref();
    if (!components || components->get().size() != dimension)
        return std::unexpected(JsonException(std::string(diagnostic)));
    Vector<Component, dimension> result;
    for (std::size_t i = 0; i < dimension; ++i) {
        auto const& component = components->get()[i];
        auto number = [&] {
            if constexpr (std::floating_point<Component>)
                return component.to_double();
            else
                return component.to_int();  // Unsigned vectors also narrow from signed integers.
        }();
        if (!number)
            return std::unexpected(
                json_diagnostic::element<Component>(std::move(number.error()), i, component));
        result[i] = static_cast<Component>(*number);
    }
    return result;
}
}  // namespace

std::expected<Vec2D, StarException> json_to_vec2d(Json const& v) {
    return json_vector<double, 2>(v, "Json not an array of size 2 in jsonToVec2D");
}
std::expected<Vec2F, StarException> json_to_vec2f(Json const& v) {
    return json_vector<float, 2>(v, "Json not an array of size 2 in jsonToVec2F");
}
std::expected<Vec2I, StarException> json_to_vec2i(Json const& v) {
    return json_vector<int, 2>(v, "Json not an array of size 2 in jsonToVec2I");
}
std::expected<Vec2U, StarException> json_to_vec2u(Json const& v) {
    return json_vector<unsigned, 2>(v, "Json not an array of size 2 in jsonToVec2I");
}
std::expected<Vec2B, StarException> json_to_vec2b(Json const& v) {
    return json_vector<std::uint8_t, 2>(v, "Json not an array of size 2 in jsonToVec2B");
}
std::expected<Vec3D, StarException> json_to_vec3d(Json const& v) {
    return json_vector<double, 3>(v, "Json not an array of size size 3 in jsonToVec3D");
}
std::expected<Vec3F, StarException> json_to_vec3f(Json const& v) {
    return json_vector<float, 3>(v, "Json not an array of size 3 in jsonToVec3D");
}
std::expected<Vec3I, StarException> json_to_vec3i(Json const& v) {
    return json_vector<int, 3>(v, "Json not an array of size 3 in jsonToVec3I");
}
std::expected<Vec3B, StarException> json_to_vec3b(Json const& v) {
    return json_vector<std::uint8_t, 3>(v, "Json not an array of size 3 in jsonToVec3B");
}
std::expected<Vec4B, StarException> json_to_vec4b(Json const& v) {
    return json_vector<std::uint8_t, 4>(v, "Json not an array of size 4 in jsonToVec4B");
}
std::expected<Vec4I, StarException> json_to_vec4i(Json const& v) {
    return json_vector<int, 4>(v, "Json not an array of size 4 in jsonToVec4B");
}
std::expected<Vec4F, StarException> json_to_vec4f(Json const& v) {
    return json_vector<float, 4>(v, "Json not an array of size 4 in jsonToVec4B");
}

Json json_from_vec2f(Vec2F const& v) {
    return JsonArray{v[0], v[1]};
}
Json json_from_vec2i(Vec2I const& v) {
    return JsonArray{v[0], v[1]};
}
Json json_from_vec2u(Vec2U const& v) {
    return JsonArray{v[0], v[1]};
}
Json json_from_vec2b(Vec2B const& v) {
    return JsonArray{v[0], v[1]};
}
Json json_from_vec3f(Vec3F const& v) {
    return JsonArray{v[0], v[1], v[2]};
}
Json json_from_vec3i(Vec3I const& v) {
    return JsonArray{v[0], v[1], v[2]};
}

namespace {
template <typename Rect, typename Vec, typename Getter, typename Converter>
std::expected<Rect, StarException> json_rect(Json const& v, Getter getter, Converter& converter,
                                             std::string_view name) {
    if (v.type() != Json::Type::Array)
        return std::unexpected(JsonException(Star::format("Json not an array in {}", name)));
    auto const& components = v.array_ref()->get();
    auto size = components.size();
    if (size != 4 && size != 2)
        return std::unexpected(
            JsonException(Star::format("Json not an array of proper size in {}", name)));
    if (size == 4) {
        Vec lowerLeft, upperRight;
        for (std::size_t i = 0; i < 4; ++i) {
            auto value = getter(components[i], i);
            if (!value)
                return std::unexpected(
                    json_diagnostic::element<
                        typename decltype(value)::value_type>(std::move(value.error()), i,
                                                              components[i]));
            (i < 2 ? lowerLeft : upperRight)[i % 2] = *value;
        }
        return Rect(lowerLeft, upperRight);
    }
    auto inner = [&]() -> std::expected<Rect, StarException> {
        auto lowerLeft = converter(components[0]);
        if (!lowerLeft)
            return std::unexpected(
                json_diagnostic::element<Vec>(std::move(lowerLeft.error()), 0, components[0]));
        auto upperRight = converter(components[1]);
        if (!upperRight)
            return std::unexpected(
                json_diagnostic::element<Vec>(std::move(upperRight.error()), 1, components[1]));
        return Rect(*lowerLeft, *upperRight);
    }();
    if (!inner && inner.error().template is<JsonException>()) {
        auto summary = *inner.error().diagnostic_summary();
        auto context = Star::format("Inner position not well formed in {}", name);
        summary.reason = Star::format("{}: {}", context, summary.reason);
        return std::unexpected(std::move(inner.error())
                                   .with_context(std::move(context))
                                   .with_summary(std::move(summary)));
    }
    return inner;
}
}  // namespace

std::expected<RectD, StarException> json_to_rectd(Json const& v) {
    return json_rect<RectD, Vec2D>(
        v, [](Json const& j, std::size_t) { return j.to_double(); }, json_to_vec2d, "jsonToRectD");
}
std::expected<RectF, StarException> json_to_rectf(Json const& v) {
    auto result = json_to_rectd(v);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return RectF(*result);
}
std::expected<RectI, StarException> json_to_recti(Json const& v) {
    return json_rect<RectI, Vec2I>(
        v, [](Json const& j, std::size_t) { return j.to_int(); }, json_to_vec2i, "jsonToRectI");
}
std::expected<RectU, StarException> json_to_rectu(Json const& v) {
    // The first component historically uses signed conversion, the others unsigned.
    return json_rect<RectU, Vec2U>(
        v,
        [](Json const& j, std::size_t i) -> std::expected<std::uint64_t, StarException> {
            if (i != 0)
                return j.to_uint();
            auto value = j.to_int();
            if (!value)
                return std::unexpected(std::move(value.error()));
            return static_cast<std::uint64_t>(*value);
        },
        json_to_vec2u, "jsonToRectU");
}
Json json_from_rectd(RectD const& r) {
    return JsonArray{r.x_min(), r.y_min(), r.x_max(), r.y_max()};
}
Json json_from_rectf(RectF const& r) {
    return JsonArray{r.x_min(), r.y_min(), r.x_max(), r.y_max()};
}
Json json_from_recti(RectI const& r) {
    return JsonArray{r.x_min(), r.y_min(), r.x_max(), r.y_max()};
}
Json json_from_rectu(RectU const& r) {
    return JsonArray{r.x_min(), r.y_min(), r.x_max(), r.y_max()};
}

std::expected<Color, StarException> json_to_color(Json const& v) {
    if (v.type() == Json::Type::Array) {
        auto size = v.size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (*size != 3 && *size != 4)
            return std::unexpected(
                JsonException("Json not an array of size 3 or 4 in jsonToColor"));
        Vec4B channels(0, 0, 0, 255);
        for (std::size_t i = 0; i < *size; ++i) {
            auto channel = v.get_int(i);
            if (!channel)
                return std::unexpected(json_diagnostic::at(std::move(channel.error()), i));
            channels[i] = *channel;
        }
        return Color::rgba(channels[0], channels[1], channels[2], channels[3]);
    }
    if (v.type() == Json::Type::String) {
        auto text = v.string_ref();
        if (!text)
            return std::unexpected(std::move(text.error()));
        return Color::create(text->get());
    }
    return std::unexpected(
        JsonException(Star::format("Json of type {} cannot be converted to color", v.type_name())));
}
Json json_from_color(Color const& color) {
    JsonArray result{color.red(), color.green(), color.blue()};
    auto alpha = color.alpha();
    if (alpha < 255)
        result.push_back(alpha);
    return result;
}

namespace {
template <typename Coordinate, typename Converter>
requires requires(Converter& convert, Json const& vertex) {
    {
        convert(vertex)
    } -> std::same_as<std::expected<typename Polygon<Coordinate>::Vertex, StarException>>;
}
std::expected<Polygon<Coordinate>, StarException> json_polygon(Json const& source,
                                                               Converter& convert) {
    auto vertices = source.array_ref();
    if (!vertices)
        return std::unexpected(std::move(vertices.error()));
    Polygon<Coordinate> polygon;
    polygon.vertices().reserve(vertices->get().size());
    for (auto const& vertex : vertices->get()) {
        auto converted = convert(vertex);
        if (!converted)
            return std::unexpected(
                json_diagnostic::element<
                    typename Polygon<Coordinate>::Vertex>(std::move(converted.error()),
                                                          polygon.vertices().size(), vertex));
        polygon.add(*converted);
    }
    return fix_inside_out_poly(std::move(polygon));
}
}  // namespace

std::expected<PolyD, StarException> json_to_polyd(Json const& source) {
    return json_polygon<double>(source, json_to_vec2d);
}
std::expected<PolyF, StarException> json_to_polyf(Json const& source) {
    return json_polygon<float>(source, json_to_vec2f);
}
std::expected<PolyI, StarException> json_to_polyi(Json const& source) {
    return json_polygon<int>(source, json_to_vec2i);
}
Json json_from_polyf(PolyF const& poly) {
    JsonArray result;
    result.reserve(poly.sides());
    for (auto const& vertex : poly.vertices())
        result.push_back(JsonArray{vertex[0], vertex[1]});
    return result;
}

namespace {
// Match strict indexed get without taking ownership of the selected value.
std::expected<std::reference_wrapper<Json const>, StarException>
json_array_item(Json const& source, std::size_t index) {
    auto item = source.find(index);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (!*item)
        return std::unexpected(JsonException::format("Json::get({}) out of range", index));
    return **item;
}
}  // namespace

std::expected<Line2F, StarException> json_to_line2f(Json const& v) {
    auto lower = json_array_item(v, 0);
    if (!lower)
        return std::unexpected(json_diagnostic::child<Vec2F>(std::move(lower.error()), v, 0u));
    // Both lookups precede either endpoint conversion.
    auto upper = json_array_item(v, 1);
    if (!upper)
        return std::unexpected(json_diagnostic::child<Vec2F>(std::move(upper.error()), v, 1u));
    auto min = json_decode<Vec2F>(lower->get());
    if (!min)
        return std::unexpected(json_diagnostic::at(std::move(min.error()), 0u));
    auto max = json_decode<Vec2F>(upper->get());
    if (!max)
        return std::unexpected(json_diagnostic::at(std::move(max.error()), 1u));
    return Line2F(*min, *max);
}
Json json_from_line2f(Line2F const& line) {
    return JsonArray{json_from_vec2f(line.min()), json_from_vec2f(line.max())};
}
std::expected<Mat3F, StarException> json_to_mat3f(Json const& v) {
    std::array<Vec3F, 3> rows;
    for (std::size_t i = 0; i < 3; ++i) {
        auto item = json_array_item(v, i);
        if (!item)
            return std::unexpected(json_diagnostic::child<Vec3F>(std::move(item.error()), v, i));
        auto row = json_decode<Vec3F>(item->get());
        if (!row)
            return std::unexpected(json_diagnostic::at(std::move(row.error()), i));
        rows[i] = *row;
    }
    return Mat3F(rows[0], rows[1], rows[2]);
}
Json json_from_mat3f(Mat3F const& v) {
    return JsonArray{json_from_vec3f(v[0]), json_from_vec3f(v[1]), json_from_vec3f(v[2])};
}

std::expected<StringList, StarException> json_to_string_list(Json const& v) {
    return json_decode<List<String>>(v);
}
std::expected<List<float>, StarException> json_to_float_list(Json const& v) {
    return json_decode<List<float>>(v);
}
std::expected<List<int>, StarException> json_to_int_list(Json const& v) {
    return json_decode<List<int>>(v);
}
std::expected<List<Vec2I>, StarException> json_to_vec2i_list(Json const& v) {
    return json_decode<List<Vec2I>>(v);
}
std::expected<List<Vec2U>, StarException> json_to_vec2u_list(Json const& v) {
    return json_decode<List<Vec2U>>(v);
}
std::expected<List<Vec2F>, StarException> json_to_vec2f_list(Json const& v) {
    return json_decode<List<Vec2F>>(v);
}
std::expected<List<Vec4B>, StarException> json_to_vec4b_list(Json const& v) {
    return json_decode<List<Vec4B>>(v);
}
std::expected<List<Color>, StarException> json_to_color_list(Json const& v) {
    return json_decode<List<Color>>(v);
}
std::expected<StringSet, StarException> json_to_string_set(Json const& v) {
    return json_to_set<StringSet>(v, json_decode<String>);
}
std::expected<List<Directives>, StarException> json_to_directives_list(Json const& v) {
    return json_to_list<Directives>(v,
                                    [](Json const& j) -> std::expected<Directives, StarException> {
                                        auto text = j.string_ref();
                                        if (!text)
                                            return std::unexpected(std::move(text.error()));
                                        return Directives(text->get());
                                    });
}
Json json_from_string_list(List<String> const& v) {
    JsonArray result;
    result.reserve(v.size());
    for (auto const& entry : v)
        result.push_back(entry);
    return result;
}
Json json_from_string_set(StringSet const& v) {
    JsonArray result;
    result.reserve(v.size());
    for (auto const& entry : v)
        result.push_back(entry);
    return result;
}
Json json_from_directives_list(List<Directives> const& v) {
    JsonArray result;
    for (auto const& entry : v)
        if (entry)
            if (auto text = entry.maybe_string())
                result.push_back(text->get());
    return result;
}

std::expected<Json, StarException>
weighted_choice_from_json(RandomService& random, Json const& source, Json const& defaultValue) {
    if (source.is_null())
        return defaultValue;
    if (source.type() != Json::Type::Array)
        return std::unexpected(StarException("Json of array type expected."));
    auto const& entries = source.array_ref()->get();
    if (entries.empty())
        return defaultValue;

    // A numeric prefix is a weight; the following payload can itself be numeric.
    auto readWeight = [&](std::size_t& index) -> float {
        auto const& entry = entries[index];
        auto type = entry.type();
        if (type != Json::Type::Int && type != Json::Type::Float)
            return 1.0f;
        ++index;
        return *entry.to_float();
    };
    float sum = 0;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        float weight = readWeight(i);
        if (i == entries.size())
            return std::unexpected(StarException("Weighted companion cube cannot cry."));
        sum += weight;
    }

    float choice = random.uniform_float() * sum;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        float weight = readWeight(i);
        if (weight >= choice)
            return entries[i];
        choice -= weight;
    }
    return entries.back();
}

std::expected<Json, StarException> binned_choice_from_json(Json const& bins, float target,
                                                           Json const& def) {
    auto array = bins.array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    auto const& entries = array->get();
    std::vector<std::pair<float, std::size_t>> ordered;
    ordered.reserve(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto minimum = entries[i].get_float(0);
        if (!minimum)
            return std::unexpected(std::move(minimum.error()));
        ordered.emplace_back(*minimum, i);
    }
    // Match the existing descending sort without introducing an index tie-break.
    std::sort(ordered.begin(), ordered.end(),
              [](auto const& a, auto const& b) { return a.first > b.first; });
    for (auto const& [minimum, index] : ordered)
        if (minimum <= target)
            return entries[index].get(1);
    return def;
}

template <>
std::expected<WeightedPool<int>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<int>>(source);
}
template <>
std::expected<WeightedPool<unsigned>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<unsigned>>(source);
}
template <>
std::expected<WeightedPool<float>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<float>>(source);
}
template <>
std::expected<WeightedPool<double>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<double>>(source);
}
template <>
std::expected<WeightedPool<String>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<String>>(source);
}
template <>
std::expected<WeightedPool<JsonArray>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<JsonArray>>(source);
}
template <>
std::expected<WeightedPool<JsonObject>, StarException> json_to_weighted_pool(Json const& source) {
    return json_decode<WeightedPool<JsonObject>>(source);
}

}  // namespace Star
