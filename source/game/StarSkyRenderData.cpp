import star.format;
import std;
import star.json;
import star.json_extra;
import star.color;
import star.sky_types;
import star.vector;
import star.sky_parameters;
import star.sky_render_data;
import star.data_stream_extra;
import star.list;
import star.static_random;
import star.string;
import star.data_stream;
import star.matrix3;
namespace Star {

std::expected<SkyRenderDefinition::BackOrbiterSettings, StarException> const&
SkyRenderDefinition::back_orbiter_settings() const {
    std::call_once(back_orbiter_init, [this] {
        cached_back_orbiter_settings =
            [this]() -> std::expected<BackOrbiterSettings, StarException> {
            auto planet_scale = settings.query_float("satellite.planetScale");
            if (!planet_scale)
                return std::unexpected(std::move(planet_scale.error()));
            auto moon_scale = settings.query_float("satellite.moonScale");
            if (!moon_scale)
                return std::unexpected(std::move(moon_scale.error()));
            auto area_json = settings.query("satellite.area");
            if (!area_json)
                return std::unexpected(std::move(area_json.error()));
            auto area = json_to_vec2f(*area_json);
            if (!area)
                return std::unexpected(std::move(area.error()));

            std::size_t layer_count =
                parameters.nearby_planet ? parameters.nearby_planet->layers.size() : 0;
            for (auto const& moon : parameters.nearby_moons)
                layer_count += moon.layers.size();
            return BackOrbiterSettings{*planet_scale, *moon_scale, *area, layer_count};
        }();
    });
    return cached_back_orbiter_settings;
}

std::expected<SkyRenderDefinition::SunOrbiterSettings, StarException> const&
SkyRenderDefinition::sun_orbiter_settings() const {
    std::call_once(sun_orbiter_init, [this] {
        cached_sun_orbiter_settings = [this]() -> std::expected<SunOrbiterSettings, StarException> {
            auto dynamic_image = settings.query_bool("sun.dynamicImage.enabled", false);
            if (!dynamic_image)
                return std::unexpected(std::move(dynamic_image.error()));
            auto image = settings.query_string("sun.image");
            if (!image)
                return std::unexpected(std::move(image.error()));
            if (*dynamic_image && !parameters.sun_type.empty()) {
                auto dynamic =
                    settings.query_string("sun.dynamicImage.images." + parameters.sun_type, *image);
                if (!dynamic)
                    return std::unexpected(std::move(dynamic.error()));
                image = std::move(dynamic);
            }
            auto scale = settings.query_float("sun.scale", 1.0f);
            if (!scale)
                return std::unexpected(std::move(scale.error()));
            auto radius = settings.query_float("sun.radius");
            if (!radius)
                return std::unexpected(std::move(radius.error()));
            return SunOrbiterSettings{std::move(*image), *scale, *radius};
        }();
    });
    return cached_sun_orbiter_settings;
}

std::expected<float, StarException> const& SkyRenderDefinition::horizon_scale() const {
    std::call_once(horizon_scale_init,
                   [this] { cached_horizon_scale = settings.query_float("planetHorizon.scale"); });
    return cached_horizon_scale;
}

std::expected<SkyRenderDefinition::OrbitalCloudSettings, StarException> const&
SkyRenderDefinition::orbital_cloud_settings() const {
    std::call_once(orbital_cloud_init, [this] {
        cached_orbital_cloud_settings =
            [this]() -> std::expected<OrbitalCloudSettings, StarException> {
            List<HorizonCloud> clouds;
            if (parameters.horizon_clouds) {
                auto count_json = settings.query("planetHorizon.cloudCount");
                if (!count_json)
                    return std::unexpected(std::move(count_json.error()));
                auto count_range = json_to_vec2i(*count_json);
                if (!count_range)
                    return std::unexpected(std::move(count_range.error()));
                auto radius_json = settings.query("planetHorizon.cloudRadius");
                if (!radius_json)
                    return std::unexpected(std::move(radius_json.error()));
                auto radius_range = json_to_vec2f(*radius_json);
                if (!radius_range)
                    return std::unexpected(std::move(radius_range.error()));
                auto speed_json = settings.query("planetHorizon.cloudSpeed");
                if (!speed_json)
                    return std::unexpected(std::move(speed_json.error()));
                auto speed_range = json_to_vec2f(*speed_json);
                if (!speed_range)
                    return std::unexpected(std::move(speed_range.error()));
                auto clouds_json = settings.query("planetHorizon.clouds");
                if (!clouds_json)
                    return std::unexpected(std::move(clouds_json.error()));
                auto images = json_to_string_list(*clouds_json);
                if (!images)
                    return std::unexpected(std::move(images.error()));

                // These keys and the iteration order are independent of the world seed.
                auto cloud_count = static_random_i32_range((*count_range)[0], (*count_range)[1],
                                                           "HorizonCloudCount");
                if (!cloud_count)
                    return std::unexpected(std::move(cloud_count.error()));
                for (int i = 0; i < *cloud_count; ++i) {
                    auto image = static_random_from(*images, i, "Cloud");
                    if (!image)
                        return std::unexpected(std::move(image.error()));
                    auto angle =
                        static_random_float_range(0, 2 * std::numbers::pi, i, "CloudStartAngle");
                    if (!angle)
                        return std::unexpected(std::move(angle.error()));
                    auto speed = static_random_float_range((*speed_range)[0], (*speed_range)[1], i,
                                                           "CloudSpeed");
                    if (!speed)
                        return std::unexpected(std::move(speed.error()));
                    auto radius = static_random_float_range((*radius_range)[0], (*radius_range)[1],
                                                            i, "CloudRadius");
                    if (!radius)
                        return std::unexpected(std::move(radius.error()));
                    // Validate the first template before reserving from the configured count.
                    if (i == 0)
                        clouds.reserve(static_cast<std::size_t>(*cloud_count));
                    clouds.push_back({*angle, image->get(), *speed, *radius});
                }
            }

            auto y_center = settings.query_float("planetHorizon.yCenter");
            if (!y_center)
                return std::unexpected(std::move(y_center.error()));
            auto const& scale = horizon_scale();
            if (!scale)
                return std::unexpected(scale.error());
            return OrbitalCloudSettings{std::move(clouds), *y_center, *scale};
        }();
    });
    return cached_orbital_cloud_settings;
}

StringList const& SkyRenderData::star_types() const& {
    if (!definition) {
        static StringList const empty;
        return empty;
    }
    return type == SkyType::Warp ? definition->hyper_star_list : definition->star_list;
}

std::expected<List<SkyOrbiter>, StarException>
SkyRenderData::back_orbiters(Vec2F const& view_size) const {
    List<SkyOrbiter> orbiters;
    if (!definition || !definition->settings)
        return orbiters;

    auto const& satellite = definition->back_orbiter_settings();
    if (!satellite)
        return std::unexpected(satellite.error());
    if (satellite->layer_count == 0)
        return orbiters;

    orbiters.reserve(satellite->layer_count);
    auto const center = Vec2F(view_size[0] / 2, 0) - world_offset;
    auto const rotation = Mat3F::rotation(world_rotation, center);
    auto append = [&](SkyBody const& body, float scale) {
        auto const transformed = rotation.transform_point(
            body.position.piecewise_multiply(satellite->area) - world_offset);
        for (auto const& [image, layer_scale] : body.layers)
            orbiters.emplace_back(SkyOrbiterType::Moon, scale * layer_scale, 0.0f, image,
                                  transformed);
    };

    // The parent planet precedes all the satellite layers.
    if (auto const& planet = definition->parameters.nearby_planet)
        append(*planet, satellite->planet_scale);
    for (auto const& moon : definition->parameters.nearby_moons)
        append(moon, satellite->moon_scale);
    return orbiters;
}

std::expected<SkyWorldHorizon, StarException>
SkyRenderData::world_horizon(Vec2F const& view_size) const {
    SkyWorldHorizon horizon;
    if (!definition || !definition->settings || type != SkyType::Orbital)
        return horizon;

    auto const& scale = definition->horizon_scale();
    if (!scale)
        return std::unexpected(scale.error());
    horizon.center = Vec2F(view_size[0] / 2, 0) - world_offset;
    horizon.scale = *scale;
    horizon.rotation = world_rotation;
    horizon.owner = definition;
    return horizon;
}

std::expected<List<SkyOrbiter>, StarException>
SkyRenderData::front_orbiters(Vec2F const& view_size) const {
    List<SkyOrbiter> orbiters;
    if (!definition || !definition->settings)
        return orbiters;

    if (type == SkyType::Atmospheric || type == SkyType::Atmosphereless) {
        auto const& sun = definition->sun_orbiter_settings();
        if (!sun)
            return std::unexpected(sun.error());
        orbiters.emplace_back(SkyOrbiterType::Sun, sun->scale, 0.0f, sun->image,
                              Vec2F::with_angle(orbit_angle, sun->radius) + view_size / 2);
    } else if (type == SkyType::Orbital) {
        auto const& orbital = definition->orbital_cloud_settings();
        if (!orbital)
            return std::unexpected(orbital.error());
        if (orbital->clouds.empty())
            return orbiters;

        orbiters.reserve(orbital->clouds.size());
        auto const center =
            Vec2F(view_size[0] / 2, 0) -
            Vec2F::with_angle(world_rotation - std::numbers::pi / 2, orbital->y_center) -
            world_offset;
        auto const rotation = Mat3F::rotation(world_rotation, center);
        for (auto const& cloud : orbital->clouds) {
            auto const position =
                Vec2F::with_angle(cloud.start_angle + orbit_angle * cloud.speed, cloud.radius) +
                center;
            orbiters.emplace_back(SkyOrbiterType::HorizonCloud, orbital->scale, world_rotation,
                                  cloud.image, rotation.transform_point(position));
        }
    }
    return orbiters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            SkyRenderData& data) {
    SkyRenderData value;
    auto definition = std::make_shared<SkyRenderDefinition>();
    auto first = ds >> definition->settings >> definition->parameters >> value.type >>
                 value.day_level >> value.sky_alpha >> value.day_length >> value.time_of_day >>
                 value.epoch_time >> value.star_offset >> value.star_rotation >>
                 value.world_offset >> value.world_rotation >> value.orbit_angle;
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto frames = ds.read_vlq_s(definition->star_frames);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto last = ds >> definition->star_list >> definition->hyper_star_list >>
                value.environment_light >> value.main_sky_color >> value.top_rect_color >>
                value.bottom_rect_color >> value.flash_color;
    if (!last)
        return std::unexpected(std::move(last.error()));
    value.definition = std::move(definition);
    data = std::move(value);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyRenderData const& data) {
    static SkyRenderDefinition const empty_definition;
    auto const& definition = data.definition ? *data.definition : empty_definition;
    auto first = ds << definition.settings << definition.parameters << data.type << data.day_level
                    << data.sky_alpha << data.day_length << data.time_of_day << data.epoch_time
                    << data.star_offset << data.star_rotation << data.world_offset
                    << data.world_rotation << data.orbit_angle;
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto frames = ds.write_vlq_s(definition.star_frames);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto last = ds << definition.star_list << definition.hyper_star_list << data.environment_light
                   << data.main_sky_color << data.top_rect_color << data.bottom_rect_color
                   << data.flash_color;
    if (!last)
        return std::unexpected(std::move(last.error()));
    return std::ref(ds);
}

}  // namespace Star
