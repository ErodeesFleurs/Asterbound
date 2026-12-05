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

    StringList const& star_types() const&;
    StringList const& star_types() const&& = delete;

    // Star and orbiter positions here are in view space, from (0, 0) to view_size.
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
