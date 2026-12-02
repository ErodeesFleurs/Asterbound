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
SkyRenderDefinition::back_orbiter_settings_() const {
    std::call_once(backOrbiterInit_, [this] {
        cachedBackOrbiterSettings_ = [this]() -> std::expected<BackOrbiterSettings, StarException> {
            auto planetScale = settings.query_float("satellite.planetScale");
            if (!planetScale)
                return std::unexpected(std::move(planetScale.error()));
            auto moonScale = settings.query_float("satellite.moonScale");
            if (!moonScale)
                return std::unexpected(std::move(moonScale.error()));
            auto areaJson = settings.query("satellite.area");
            if (!areaJson)
                return std::unexpected(std::move(areaJson.error()));
            auto area = json_to_vec2f(*areaJson);
            if (!area)
                return std::unexpected(std::move(area.error()));

            std::size_t layerCount =
                parameters.nearbyPlanet ? parameters.nearbyPlanet->layers.size() : 0;
            for (auto const& moon : parameters.nearbyMoons)
                layerCount += moon.layers.size();
            return BackOrbiterSettings{*planetScale, *moonScale, *area, layerCount};
        }();
    });
    return cachedBackOrbiterSettings_;
}

std::expected<SkyRenderDefinition::SunOrbiterSettings, StarException> const&
SkyRenderDefinition::sun_orbiter_settings_() const {
    std::call_once(sunOrbiterInit_, [this] {
        cachedSunOrbiterSettings_ = [this]() -> std::expected<SunOrbiterSettings, StarException> {
            auto dynamicImage = settings.query_bool("sun.dynamicImage.enabled", false);
            if (!dynamicImage)
                return std::unexpected(std::move(dynamicImage.error()));
            auto image = settings.query_string("sun.image");
            if (!image)
                return std::unexpected(std::move(image.error()));
            if (*dynamicImage && !parameters.sunType.empty()) {
                auto dynamic =
                    settings.query_string("sun.dynamicImage.images." + parameters.sunType, *image);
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
    return cachedSunOrbiterSettings_;
}

std::expected<float, StarException> const& SkyRenderDefinition::horizon_scale_() const {
    std::call_once(horizonScaleInit_,
                   [this] { cachedHorizonScale_ = settings.query_float("planetHorizon.scale"); });
    return cachedHorizonScale_;
}

std::expected<SkyRenderDefinition::OrbitalCloudSettings, StarException> const&
SkyRenderDefinition::orbital_cloud_settings_() const {
    std::call_once(orbitalCloudInit_, [this] {
        cachedOrbitalCloudSettings_ =
            [this]() -> std::expected<OrbitalCloudSettings, StarException> {
            List<HorizonCloud> clouds;
            if (parameters.horizonClouds) {
                auto countJson = settings.query("planetHorizon.cloudCount");
                if (!countJson)
                    return std::unexpected(std::move(countJson.error()));
                auto countRange = json_to_vec2i(*countJson);
                if (!countRange)
                    return std::unexpected(std::move(countRange.error()));
                auto radiusJson = settings.query("planetHorizon.cloudRadius");
                if (!radiusJson)
                    return std::unexpected(std::move(radiusJson.error()));
                auto radiusRange = json_to_vec2f(*radiusJson);
                if (!radiusRange)
                    return std::unexpected(std::move(radiusRange.error()));
                auto speedJson = settings.query("planetHorizon.cloudSpeed");
                if (!speedJson)
                    return std::unexpected(std::move(speedJson.error()));
                auto speedRange = json_to_vec2f(*speedJson);
                if (!speedRange)
                    return std::unexpected(std::move(speedRange.error()));
                auto cloudsJson = settings.query("planetHorizon.clouds");
                if (!cloudsJson)
                    return std::unexpected(std::move(cloudsJson.error()));
                auto images = json_to_string_list(*cloudsJson);
                if (!images)
                    return std::unexpected(std::move(images.error()));

                // These keys and the iteration order are independent of the world seed.
                auto cloudCount = static_random_i32_range((*countRange)[0], (*countRange)[1],
                                                          "HorizonCloudCount");
                if (!cloudCount)
                    return std::unexpected(std::move(cloudCount.error()));
                for (int i = 0; i < *cloudCount; ++i) {
                    auto image = static_random_from(*images, i, "Cloud");
                    if (!image)
                        return std::unexpected(std::move(image.error()));
                    auto angle =
                        static_random_float_range(0, 2 * std::numbers::pi, i, "CloudStartAngle");
                    if (!angle)
                        return std::unexpected(std::move(angle.error()));
                    auto speed = static_random_float_range((*speedRange)[0], (*speedRange)[1], i,
                                                           "CloudSpeed");
                    if (!speed)
                        return std::unexpected(std::move(speed.error()));
                    auto radius = static_random_float_range((*radiusRange)[0], (*radiusRange)[1], i,
                                                            "CloudRadius");
                    if (!radius)
                        return std::unexpected(std::move(radius.error()));
                    // Validate the first template before reserving from the configured count.
                    if (i == 0)
                        clouds.reserve(static_cast<std::size_t>(*cloudCount));
                    clouds.push_back({*angle, image->get(), *speed, *radius});
                }
            }

            auto yCenter = settings.query_float("planetHorizon.yCenter");
            if (!yCenter)
                return std::unexpected(std::move(yCenter.error()));
            auto const& scale = horizon_scale_();
            if (!scale)
                return std::unexpected(scale.error());
            return OrbitalCloudSettings{std::move(clouds), *yCenter, *scale};
        }();
    });
    return cachedOrbitalCloudSettings_;
}

StringList const& SkyRenderData::star_types() const& {
    if (!definition) {
        static StringList const empty;
        return empty;
    }
    return type == SkyType::Warp ? definition->hyperStarList : definition->starList;
}

std::expected<List<SkyOrbiter>, StarException>
SkyRenderData::back_orbiters(Vec2F const& viewSize) const {
    List<SkyOrbiter> orbiters;
    if (!definition || !definition->settings)
        return orbiters;

    auto const& satellite = definition->back_orbiter_settings_();
    if (!satellite)
        return std::unexpected(satellite.error());
    if (satellite->layerCount == 0)
        return orbiters;

    orbiters.reserve(satellite->layerCount);
    auto const center = Vec2F(viewSize[0] / 2, 0) - worldOffset;
    auto const rotation = Mat3F::rotation(worldRotation, center);
    auto append = [&](SkyBody const& body, float scale) {
        auto const transformed = rotation.transform_point(
            body.position.piecewise_multiply(satellite->area) - worldOffset);
        for (auto const& [image, layerScale] : body.layers)
            orbiters.emplace_back(SkyOrbiterType::Moon, scale * layerScale, 0.0f, image,
                                  transformed);
    };

    // The parent planet precedes all the satellite layers.
    if (auto const& planet = definition->parameters.nearbyPlanet)
        append(*planet, satellite->planetScale);
    for (auto const& moon : definition->parameters.nearbyMoons)
        append(moon, satellite->moonScale);
    return orbiters;
}

std::expected<SkyWorldHorizon, StarException>
SkyRenderData::world_horizon(Vec2F const& viewSize) const {
    SkyWorldHorizon horizon;
    if (!definition || !definition->settings || type != SkyType::Orbital)
        return horizon;

    auto const& scale = definition->horizon_scale_();
    if (!scale)
        return std::unexpected(scale.error());
    horizon.center = Vec2F(viewSize[0] / 2, 0) - worldOffset;
    horizon.scale = *scale;
    horizon.rotation = worldRotation;
    horizon.owner_ = definition;
    return horizon;
}

std::expected<List<SkyOrbiter>, StarException>
SkyRenderData::front_orbiters(Vec2F const& viewSize) const {
    List<SkyOrbiter> orbiters;
    if (!definition || !definition->settings)
        return orbiters;

    if (type == SkyType::Atmospheric || type == SkyType::Atmosphereless) {
        auto const& sun = definition->sun_orbiter_settings_();
        if (!sun)
            return std::unexpected(sun.error());
        orbiters.emplace_back(SkyOrbiterType::Sun, sun->scale, 0.0f, sun->image,
                              Vec2F::with_angle(orbitAngle, sun->radius) + viewSize / 2);
    } else if (type == SkyType::Orbital) {
        auto const& orbital = definition->orbital_cloud_settings_();
        if (!orbital)
            return std::unexpected(orbital.error());
        if (orbital->clouds.empty())
            return orbiters;

        orbiters.reserve(orbital->clouds.size());
        auto const center =
            Vec2F(viewSize[0] / 2, 0) -
            Vec2F::with_angle(worldRotation - std::numbers::pi / 2, orbital->yCenter) - worldOffset;
        auto const rotation = Mat3F::rotation(worldRotation, center);
        for (auto const& cloud : orbital->clouds) {
            auto const position =
                Vec2F::with_angle(cloud.startAngle + orbitAngle * cloud.speed, cloud.radius) +
                center;
            orbiters.emplace_back(SkyOrbiterType::HorizonCloud, orbital->scale, worldRotation,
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
                 value.dayLevel >> value.skyAlpha >> value.dayLength >> value.timeOfDay >>
                 value.epochTime >> value.starOffset >> value.starRotation >> value.worldOffset >>
                 value.worldRotation >> value.orbitAngle;
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto frames = ds.read_vlq_s(definition->starFrames);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto last = ds >> definition->starList >> definition->hyperStarList >> value.environmentLight >>
                value.mainSkyColor >> value.topRectColor >> value.bottomRectColor >>
                value.flashColor;
    if (!last)
        return std::unexpected(std::move(last.error()));
    value.definition = std::move(definition);
    data = std::move(value);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyRenderData const& data) {
    static SkyRenderDefinition const emptyDefinition;
    auto const& definition = data.definition ? *data.definition : emptyDefinition;
    auto first = ds << definition.settings << definition.parameters << data.type << data.dayLevel
                    << data.skyAlpha << data.dayLength << data.timeOfDay << data.epochTime
                    << data.starOffset << data.starRotation << data.worldOffset
                    << data.worldRotation << data.orbitAngle;
    if (!first)
        return std::unexpected(std::move(first.error()));
    auto frames = ds.write_vlq_s(definition.starFrames);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto last = ds << definition.starList << definition.hyperStarList << data.environmentLight
                   << data.mainSkyColor << data.topRectColor << data.bottomRectColor
                   << data.flashColor;
    if (!last)
        return std::unexpected(std::move(last.error()));
    return std::ref(ds);
}

}  // namespace Star
