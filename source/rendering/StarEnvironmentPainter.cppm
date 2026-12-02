module;
import std;
import star.format;
import star.json;
import star.id_map;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.vector;
import star.bi_map;
import star.image;
import star.game_types;
import star.string;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.listener;
import star.perlin;
import star.random_point;
import star.set;
import star.worker_pool;

import star.sector_array_2d;

import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.collision_block;
import star.liquid_types;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.animation;
import star.particle;
import star.weather_types;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;

namespace Star {

class WorldCamera;
class Root;

class EnvironmentPainter {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<EnvironmentPainter>, StarException>
    create(Root& root, std::shared_ptr<Renderer> renderer);
    EnvironmentPainter(ConstructionKey, Root& root, std::shared_ptr<Renderer> renderer,
                       PerlinF&& ray_perlin);

    void update(float dt);

    [[nodiscard]] std::expected<void, StarException>
    render_stars(float pixel_ratio, Vec2F const& screen_size, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_debris_fields(float pixel_ratio, Vec2F const& screen_size, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_back_orbiters(float pixel_ratio, Vec2F const& screen_size, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_planet_horizon(float pixel_ratio, Vec2F const& screen_size, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_front_orbiters(float pixel_ratio, Vec2F const& screen_size, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> render_sky(Vec2F const& screen_size,
                                                                SkyRenderData const& sky);

    [[nodiscard]] std::expected<void, StarException>
    render_parallax_layers(Vec2F world_position, WorldCamera const& camera,
                           std::span<ParallaxLayerSample const> layers, SkyRenderData const& sky);

    void cleanup(std::int64_t texture_timeout);
private:
    static float const sunrise_time;
    static float const sunset_time;
    static float const sun_fade_rate;
    static float const max_fade;
    static float const ray_perlin_frequency;
    static float const ray_perlin_amplitude;
    static int const ray_count;
    static float const ray_min_width;
    static float const ray_width_variance;
    static float const ray_angle_variance;
    static float const sun_radius;
    static float const ray_color_dependence_level;
    static float const ray_color_dependence_scale;
    static float const ray_unscaled_alpha_variance;
    static float const ray_min_unscaled_alpha;
    static Vec3B const ray_color;

    struct RayStyle {
        Vec3B color;
        float intensity;
        float sun_scale;
    };

    [[nodiscard]] std::expected<void, StarException> draw_rays(float pixel_ratio,
                                                               SkyRenderData const& sky,
                                                               Vec2F start, float length,
                                                               double time, float alpha);
    [[nodiscard]] std::expected<void, StarException> draw_ray(float pixel_ratio, Vec2F start,
                                                              float width, float length,
                                                              float angle, double time,
                                                              RayStyle const& style, float alpha);
    void draw_orbiter_quad(TexturePtr texture, Vec2F position, float scale, float pixel_ratio,
                           float angle, float alpha);
    [[nodiscard]] std::expected<void, StarException> draw_orbiter(float pixel_ratio,
                                                                  Vec2F const& screen_size,
                                                                  SkyRenderData const& sky,
                                                                  SkyOrbiter const& orbiter);

    using StarPoint =
        std::pair<std::size_t, float>;  // Texture row offset, initial frame plus twinkle.
    using DebrisPoint = std::pair<std::size_t, float>;  // Texture option index, angular velocity.
    using SkyTypeMask =
        std::bitset<1u << std::numeric_limits<std::underlying_type_t<SkyType>>::digits>;

    struct StarField {
        std::shared_ptr<SkyRenderDefinition const> definition;
        bool hyper;
        std::size_t type_count;
        float screen_buffer;
        float twinkle_min;
        float twinkle_max;
        Random2dPointGenerator<StarPoint> generator;
        List<TexturePtr> textures;
        bool textures_ready = false;
    };

    struct DebrisOption {
        AssetPath path;
        TexturePtr texture;
    };

    struct DebrisField {
        Random2dPointGenerator<DebrisPoint, double> generator;
        Vec2D offset_velocity;
        Vec2F angular_range;
        List<DebrisOption> options;
        std::optional<float> screen_buffer;
    };

    struct DebrisCache {
        std::shared_ptr<SkyRenderDefinition const> definition;
        std::optional<SkyTypeMask> allowed_types;
        JsonArray unparsed_fields;
        List<DebrisField> fields;
    };

    [[nodiscard]] std::expected<void, StarException> prepare_star_field(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> prepare_debris_cache(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> prepare_debris_fields(DebrisCache& cache);
    [[nodiscard]] std::expected<void, StarException> load_debris_textures(DebrisField& field);

    Root& m_root;
    std::shared_ptr<Renderer> m_renderer;
    std::shared_ptr<AssetTextureGroup> m_texture_group;

    double m_timer;
    PerlinF m_ray_perlin;

    std::optional<StarField> m_star_field;
    std::optional<DebrisCache> m_debris_cache;
};

}  // namespace Star

export module star.environment_painter;

export namespace Star {
using ::Star::WorldCamera;
using ::Star::EnvironmentPainter;
}  // namespace Star
