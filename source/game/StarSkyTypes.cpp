import star.format;
import star.json_extra;
import std;
import star.string;
import star.data_stream;
import star.json;
import star.json_codec;
import star.json_schema;
import star.color;
import star.sky_types;
import star.sky_render_data;
import star.sky_parameters;
import star.data_stream_extra;

import star.vector;
namespace Star {

SkyColoring::SkyColoring() {
    mainColor = Color::PALETTE_CLEAR;

    morningColors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    dayColors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    eveningColors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    nightColors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};

    morningLightColor = Color::PALETTE_CLEAR;
    dayLightColor = Color::PALETTE_CLEAR;
    eveningLightColor = Color::PALETTE_CLEAR;
    nightLightColor = Color::PALETTE_CLEAR;
}

namespace {
using ColorPair = std::pair<Color, Color>;

std::expected<ColorPair, StarException> read_color_pair(Json const& pair) {
    // Legacy arrays may have trailing entries. Check both slots before decoding colors.
    auto first = pair.get(0);
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto second = pair.get(1);
    if (!second)
        return std::unexpected(std::move(second.error()));
    auto firstColor = first->as<Color>();
    if (!firstColor)
        return std::unexpected(std::move(firstColor.error()));
    auto secondColor = second->as<Color>();
    if (!secondColor)
        return std::unexpected(std::move(secondColor.error()));
    return ColorPair{*firstColor, *secondColor};
}

constexpr auto COLOR_CODEC = json_fields::converted(json_decode<Color>, json_from_color);
constexpr auto PAIR_CODEC = json_fields::converted(read_color_pair, [](ColorPair const& pair) -> Json {
    return JsonArray{json_from_color(pair.first), json_from_color(pair.second)};
});

constexpr auto SKY_COLORING_SCHEMA = json_schema(
    json_fields::required("mainColor", &SkyColoring::mainColor, COLOR_CODEC),
    json_fields::required("morningColors", &SkyColoring::morningColors, PAIR_CODEC),
    json_fields::required("dayColors", &SkyColoring::dayColors, PAIR_CODEC),
    json_fields::required("eveningColors", &SkyColoring::eveningColors, PAIR_CODEC),
    json_fields::required("nightColors", &SkyColoring::nightColors, PAIR_CODEC),
    json_fields::required("morningLightColor", &SkyColoring::morningLightColor, COLOR_CODEC),
    json_fields::required("dayLightColor", &SkyColoring::dayLightColor, COLOR_CODEC),
    json_fields::required("eveningLightColor", &SkyColoring::eveningLightColor, COLOR_CODEC),
    json_fields::required("nightLightColor", &SkyColoring::nightLightColor, COLOR_CODEC));
}  // namespace

std::expected<SkyColoring, StarException> SkyColoring::create(Json const& variant) {
    SkyColoring coloring;
    if (auto read = SKY_COLORING_SCHEMA.read_into(variant, coloring); !read)
        return std::unexpected(std::move(read.error()));
    return coloring;
}

Json SkyColoring::to_json() const {
    return SKY_COLORING_SCHEMA.encode_infallible(*this);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyColoring& skyColoring) {
    SkyColoring value;
    if (auto result = ds >> value.mainColor >> value.morningColors >> value.dayColors >>
                      value.eveningColors >> value.nightColors >> value.morningLightColor >>
                      value.dayLightColor >> value.eveningLightColor >> value.nightLightColor;
        !result)
        return result;
    skyColoring = std::move(value);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyColoring const& skyColoring) {
    if (auto result = ds << skyColoring.mainColor << skyColoring.morningColors
                         << skyColoring.dayColors << skyColoring.eveningColors
                         << skyColoring.nightColors << skyColoring.morningLightColor
                         << skyColoring.dayLightColor << skyColoring.eveningLightColor
                         << skyColoring.nightLightColor;
        !result)
        return result;
    return std::ref(ds);
}

SkyOrbiter::SkyOrbiter() : type(), scale(), angle() {}

SkyOrbiter::SkyOrbiter(SkyOrbiterType type, float scale, float angle, String const& image,
                       Vec2F position)
    : type(type),
      scale(scale),
      angle(angle),
      image(image),
      position(position) {}

bool SkyWorldHorizon::empty() const {
    return scale <= 0 || layers().empty();
}

std::span<std::pair<String, String> const> SkyWorldHorizon::layers() const& {
    if (!owner_)
        return {};
    return std::span(owner_->parameters.horizonImages);
}

}  // namespace Star
