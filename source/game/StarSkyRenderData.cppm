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
    SkyRenderDefinition(Json settings_json, SkyParameters sky_parameters, std::size_t frame_count,
                        StringList stars, StringList hyper_stars)
        : settings(std::move(settings_json)),
          parameters(std::move(sky_parameters)),
          star_frames(frame_count),
          star_list(std::move(stars)),
          hyper_star_list(std::move(hyper_stars)) {}

    Json settings;
    SkyParameters parameters;
    std::size_t star_frames = 0;
    StringList star_list;
    StringList hyper_star_list;
private:
    friend struct SkyRenderData;

    struct BackOrbiterSettings {
        float planet_scale;
        float moon_scale;
        Vec2F area;
        std::size_t layer_count;
    };

    struct SunOrbiterSettings {
        String image;
        float scale;
        float radius;
    };

    struct HorizonCloud {
        float start_angle;
        String image;
        float speed;
        float radius;
    };

    struct OrbitalCloudSettings {
        List<HorizonCloud> clouds;
        float y_center;
        float scale;
    };

    std::expected<BackOrbiterSettings, StarException> const& back_orbiter_settings() const;
    std::expected<SunOrbiterSettings, StarException> const& sun_orbiter_settings() const;
    std::expected<float, StarException> const& horizon_scale() const;
    std::expected<OrbitalCloudSettings, StarException> const& orbital_cloud_settings() const;

    mutable std::once_flag back_orbiter_init;
    mutable std::once_flag sun_orbiter_init;
    mutable std::once_flag horizon_scale_init;
    mutable std::once_flag orbital_cloud_init;
    mutable std::expected<BackOrbiterSettings, StarException> cached_back_orbiter_settings;
    mutable std::expected<SunOrbiterSettings, StarException> cached_sun_orbiter_settings;
    mutable std::expected<float, StarException> cached_horizon_scale;
    mutable std::expected<OrbitalCloudSettings, StarException> cached_orbital_cloud_settings;
};

struct SkyRenderData {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, SkyRenderData& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, SkyRenderData const& value);
    std::shared_ptr<SkyRenderDefinition const> definition;

    SkyType type = SkyType::Barren;
    float day_level = 0;
    float sky_alpha = 0;

    float day_length = 0;
    float time_of_day = 0;
    double epoch_time = 0;

    Vec2F star_offset;
    float star_rotation = 0;
    Vec2F world_offset;
    float world_rotation = 0;
    float orbit_angle = 0;

    Color environment_light;
    Color main_sky_color;
    Color top_rect_color;
    Color bottom_rect_color;
    Color flash_color;

    StringList const& star_types() const&;
    StringList const& star_types() const&& = delete;

    // Star and orbiter positions here are in view space, from (0, 0) to view_size.
    [[nodiscard]] std::expected<List<SkyOrbiter>, StarException>
    back_orbiters(Vec2F const& view_size) const;
    [[nodiscard]] std::expected<SkyWorldHorizon, StarException>
    world_horizon(Vec2F const& view_size) const;
    [[nodiscard]] std::expected<List<SkyOrbiter>, StarException>
    front_orbiters(Vec2F const& view_size) const;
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
