module;
import star.format;
import std;
import star.string;
import star.list;
import star.data_stream;
import star.json;

import star.color;
import star.sky_types;
import star.vector;
import star.matrix3;
import star.sky_parameters;

namespace Star {

// Published with the Sky configuration and retained by presentation snapshots.
// Derived renderer settings are initialized only by the paths that need them.
struct SkyRenderDefinition {
    SkyRenderDefinition() = default;
    SkyRenderDefinition(Json settingsJson, SkyParameters skyParameters, std::size_t frameCount,
                        StringList stars, StringList hyperStars)
        : settings(std::move(settingsJson)),
          parameters(std::move(skyParameters)),
          starFrames(frameCount),
          starList(std::move(stars)),
          hyperStarList(std::move(hyperStars)) {}

    Json settings;
    SkyParameters parameters;
    std::size_t starFrames = 0;
    StringList starList;
    StringList hyperStarList;
private:
    friend struct SkyRenderData;

    struct BackOrbiterSettings {
        float planetScale;
        float moonScale;
        Vec2F area;
        std::size_t layerCount;
    };

    struct SunOrbiterSettings {
        String image;
        float scale;
        float radius;
    };

    struct HorizonCloud {
        float startAngle;
        String image;
        float speed;
        float radius;
    };

    struct OrbitalCloudSettings {
        List<HorizonCloud> clouds;
        float yCenter;
        float scale;
    };

    std::expected<BackOrbiterSettings, StarException> const& back_orbiter_settings_() const;
    std::expected<SunOrbiterSettings, StarException> const& sun_orbiter_settings_() const;
    std::expected<float, StarException> const& horizon_scale_() const;
    std::expected<OrbitalCloudSettings, StarException> const& orbital_cloud_settings_() const;

    mutable std::once_flag backOrbiterInit_;
    mutable std::once_flag sunOrbiterInit_;
    mutable std::once_flag horizonScaleInit_;
    mutable std::once_flag orbitalCloudInit_;
    mutable std::expected<BackOrbiterSettings, StarException> cachedBackOrbiterSettings_;
    mutable std::expected<SunOrbiterSettings, StarException> cachedSunOrbiterSettings_;
    mutable std::expected<float, StarException> cachedHorizonScale_;
    mutable std::expected<OrbitalCloudSettings, StarException> cachedOrbitalCloudSettings_;
};

struct SkyRenderData {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyRenderData& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyRenderData const& value);
    std::shared_ptr<SkyRenderDefinition const> definition;

    SkyType type = SkyType::Barren;
    float dayLevel = 0;
    float skyAlpha = 0;

    float dayLength = 0;
    float timeOfDay = 0;
    double epochTime = 0;

    Vec2F starOffset;
    float starRotation = 0;
    Vec2F worldOffset;
    float worldRotation = 0;
    float orbitAngle = 0;

    Color environmentLight;
    Color mainSkyColor;
    Color topRectColor;
    Color bottomRectColor;
    Color flashColor;

    // Local clock fraction for dependent effects. Standalone and wire snapshots
    // are already complete samples and never borrow a painter's previous tick.
    float presentationAlpha = 1.0f;

    StringList const& star_types() const&;
    StringList const& star_types() const&& = delete;

    // Star and orbiter positions here are in view space, from (0, 0) to view_size.
    enum class OrbiterLayer { Back, Front };

    struct OrbiterView {
        SkyOrbiterType type;
        float scale;
        float angle;
        String const& image;
        Vec2F position;
    };

    // The image is borrowed from the current definition for the duration of the callback.
    template <typename Visitor>
    [[nodiscard]] std::expected<void, StarException>
    visit_orbiters(OrbiterLayer layer, Vec2F const& viewSize, Visitor&& visit) const {
        if (!definition || !definition->settings)
            return {};

        auto reserve = [&](std::size_t count) {
            if constexpr (requires { visit.reserve(count); })
                visit.reserve(count);
        };
        if (layer == OrbiterLayer::Back) {
            auto const& satellite = definition->back_orbiter_settings_();
            if (!satellite)
                return std::unexpected(satellite.error());
            if (!satellite->layerCount)
                return {};

            reserve(satellite->layerCount);
            std::optional<Mat3F> rotation;
            if (worldRotation != 0)
                rotation = Mat3F::rotation(worldRotation, Vec2F(viewSize[0] / 2, 0) - worldOffset);
            auto bodyLayers = [&](SkyBody const& body,
                                  float scale) -> std::expected<void, StarException> {
                auto position = body.position.piecewise_multiply(satellite->area) - worldOffset;
                if (rotation)
                    position = rotation->transform_point(position);
                for (auto const& [image, layerScale] : body.layers) {
                    if (auto result = visit(OrbiterView{SkyOrbiterType::Moon, scale * layerScale,
                                                        0.0f, image, position});
                        !result)
                        return result;
                }
                return {};
            };

            // The parent planet precedes all the satellite layers.
            if (auto const& planet = definition->parameters.nearbyPlanet) {
                if (auto result = bodyLayers(*planet, satellite->planetScale); !result)
                    return result;
            }
            for (auto const& moon : definition->parameters.nearbyMoons) {
                if (auto result = bodyLayers(moon, satellite->moonScale); !result)
                    return result;
            }
        } else if (type == SkyType::Atmospheric || type == SkyType::Atmosphereless) {
            auto const& sun = definition->sun_orbiter_settings_();
            if (!sun)
                return std::unexpected(sun.error());
            return visit(OrbiterView{SkyOrbiterType::Sun, sun->scale, 0.0f, sun->image,
                                     Vec2F::with_angle(orbitAngle, sun->radius) + viewSize / 2});
        } else if (type == SkyType::Orbital) {
            auto const& orbital = definition->orbital_cloud_settings_();
            if (!orbital)
                return std::unexpected(orbital.error());
            if (orbital->clouds.empty())
                return {};

            reserve(orbital->clouds.size());
            auto const center =
                Vec2F(viewSize[0] / 2, 0) -
                Vec2F::with_angle(static_cast<float>(worldRotation - std::numbers::pi / 2),
                                  orbital->yCenter) -
                worldOffset;
            std::optional<Mat3F> rotation;
            if (worldRotation != 0)
                rotation = Mat3F::rotation(worldRotation, center);
            for (auto const& cloud : orbital->clouds) {
                // Fractional-speed clouds do not complete a revolution at the
                // day boundary. Reduce the sampled epoch by their own period.
                float phase = orbitAngle * cloud.speed;
                if (definition->parameters.dayLength && dayLength > 0 &&
                    std::trunc(cloud.speed) != cloud.speed) {
                    double const period = double(dayLength) / cloud.speed;
                    phase = static_cast<float>(std::fmod(epochTime, period) / period *
                                               (2 * std::numbers::pi));
                }
                auto position = Vec2F::with_angle(cloud.startAngle + phase, cloud.radius) + center;
                if (rotation)
                    position = rotation->transform_point(position);
                if (auto result = visit(OrbiterView{SkyOrbiterType::HorizonCloud, orbital->scale,
                                                    worldRotation, cloud.image, position});
                    !result)
                    return result;
            }
        }
        return {};
    }

    [[nodiscard]] std::expected<List<SkyOrbiter>, StarException>
    back_orbiters(Vec2F const& viewSize) const;
    [[nodiscard]] std::expected<SkyWorldHorizon, StarException>
    world_horizon(Vec2F const& viewSize) const;
    [[nodiscard]] std::expected<List<SkyOrbiter>, StarException>
    front_orbiters(Vec2F const& viewSize) const;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, SkyRenderData& data);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, SkyRenderData const& data);
}  // namespace Star

export module star.sky_render_data;

export namespace Star {
using ::Star::SkyRenderDefinition;
using ::Star::SkyRenderData;
}  // namespace Star
