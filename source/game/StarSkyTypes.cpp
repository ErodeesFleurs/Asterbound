import star.format;
import star.json_extra;
import std;
import star.string;
import star.data_stream;
import star.json;
import star.color;
import star.bi_map;
import star.sky_types;
import star.sky_render_data;
import star.sky_parameters;
import star.data_stream_extra;

import star.vector;
namespace Star {

extern std::expected<EnumMap<SkyType>, StarException> const sky_type_names =
    EnumMap<SkyType>::create({{SkyType::Barren, "barren"},
                              {SkyType::Atmospheric, "atmospheric"},
                              {SkyType::Atmosphereless, "atmosphereless"},
                              {SkyType::Orbital, "orbital"},
                              {SkyType::Warp, "warp"},
                              {SkyType::Space, "space"}});

extern std::expected<EnumMap<FlyingType>, StarException> const flying_type_names =
    EnumMap<FlyingType>::create({{FlyingType::None, "none"},
                                 {FlyingType::Disembarking, "disembarking"},
                                 {FlyingType::Warp, "warp"},
                                 {FlyingType::Arriving, "arriving"}});

extern std::expected<EnumMap<WarpPhase>, StarException> const warp_phase_names =
    EnumMap<WarpPhase>::create({{WarpPhase::SlowingDown, "slowingdown"},
                                {WarpPhase::Maintain, "maintain"},
                                {WarpPhase::SpeedingUp, "speedingup"}});

SkyColoring::SkyColoring() {
    main_color = Color::PALETTE_CLEAR;

    morning_colors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    day_colors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    evening_colors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};
    night_colors = {Color::PALETTE_CLEAR, Color::PALETTE_CLEAR};

    morning_light_color = Color::PALETTE_CLEAR;
    day_light_color = Color::PALETTE_CLEAR;
    evening_light_color = Color::PALETTE_CLEAR;
    night_light_color = Color::PALETTE_CLEAR;
}

std::expected<SkyColoring, StarException> SkyColoring::create(Json const& variant) {
    SkyColoring coloring;
    auto get_color = [&](String const& key) -> std::expected<Color, StarException> {
        auto value = variant.get(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return json_to_color(*value);
    };
    auto get_color_pair =
        [&](String const& key) -> std::expected<std::pair<Color, Color>, StarException> {
        auto pair = variant.get(key);
        if (!pair)
            return std::unexpected(std::move(pair.error()));
        auto first = pair->get(0);
        if (!first)
            return std::unexpected(std::move(first.error()));
        auto second = pair->get(1);
        if (!second)
            return std::unexpected(std::move(second.error()));
        auto first_color = json_to_color(*first);
        if (!first_color)
            return std::unexpected(std::move(first_color.error()));
        auto second_color = json_to_color(*second);
        if (!second_color)
            return std::unexpected(std::move(second_color.error()));
        return std::pair{*first_color, *second_color};
    };
    auto main_color = get_color("mainColor");
    if (!main_color)
        return std::unexpected(std::move(main_color.error()));
    coloring.main_color = *main_color;
    auto morning_colors = get_color_pair("morningColors");
    if (!morning_colors)
        return std::unexpected(std::move(morning_colors.error()));
    coloring.morning_colors = *morning_colors;
    auto day_colors = get_color_pair("dayColors");
    if (!day_colors)
        return std::unexpected(std::move(day_colors.error()));
    coloring.day_colors = *day_colors;
    auto evening_colors = get_color_pair("eveningColors");
    if (!evening_colors)
        return std::unexpected(std::move(evening_colors.error()));
    coloring.evening_colors = *evening_colors;
    auto night_colors = get_color_pair("nightColors");
    if (!night_colors)
        return std::unexpected(std::move(night_colors.error()));
    coloring.night_colors = *night_colors;
    auto morning_light_color = get_color("morningLightColor");
    if (!morning_light_color)
        return std::unexpected(std::move(morning_light_color.error()));
    coloring.morning_light_color = *morning_light_color;
    auto day_light_color = get_color("dayLightColor");
    if (!day_light_color)
        return std::unexpected(std::move(day_light_color.error()));
    coloring.day_light_color = *day_light_color;
    auto evening_light_color = get_color("eveningLightColor");
    if (!evening_light_color)
        return std::unexpected(std::move(evening_light_color.error()));
    coloring.evening_light_color = *evening_light_color;
    auto night_light_color = get_color("nightLightColor");
    if (!night_light_color)
        return std::unexpected(std::move(night_light_color.error()));
    coloring.night_light_color = *night_light_color;
    return coloring;
}

Json SkyColoring::to_json() const {
    auto make_color_pair = [](std::pair<Color, Color> const& p) {
        return JsonArray{json_from_color(p.first), json_from_color(p.second)};
    };

    return JsonObject{{"mainColor", json_from_color(main_color)},
                      {"morningColors", make_color_pair(morning_colors)},
                      {"dayColors", make_color_pair(day_colors)},
                      {"eveningColors", make_color_pair(evening_colors)},
                      {"nightColors", make_color_pair(night_colors)},
                      {"morningLightColor", json_from_color(morning_light_color)},
                      {"dayLightColor", json_from_color(day_light_color)},
                      {"eveningLightColor", json_from_color(evening_light_color)},
                      {"nightLightColor", json_from_color(night_light_color)}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyColoring& sky_coloring) {
    SkyColoring value;
    auto result = ds >> value.main_color >> value.morning_colors >> value.day_colors >>
                  value.evening_colors >> value.night_colors >> value.morning_light_color >>
                  value.day_light_color >> value.evening_light_color >> value.night_light_color;
    if (!result)
        return std::unexpected(std::move(result.error()));
    sky_coloring = std::move(value);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyColoring const& sky_coloring) {
    auto result = ds << sky_coloring.main_color << sky_coloring.morning_colors
                     << sky_coloring.day_colors << sky_coloring.evening_colors
                     << sky_coloring.night_colors << sky_coloring.morning_light_color
                     << sky_coloring.day_light_color << sky_coloring.evening_light_color
                     << sky_coloring.night_light_color;
    if (!result)
        return std::unexpected(std::move(result.error()));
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
    if (!owner)
        return {};
    return std::span(owner->parameters.horizon_images);
}

}  // namespace Star
