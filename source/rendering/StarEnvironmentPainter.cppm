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
                       PerlinF&& rayPerlin);

    void update(float dt);

    // Synchronize retained sky textures before any pass and share the frame's timeout.
    [[nodiscard]] std::expected<std::int64_t, StarException> begin_frame();

    [[nodiscard]] std::expected<void, StarException>
    render_stars(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_debris_fields(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_back_orbiters(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_planet_horizon(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    render_front_orbiters(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> render_sky(Vec2F const& screenSize,
                                                                SkyRenderData const& sky);

    [[nodiscard]] std::expected<void, StarException>
    render_parallax_layers(Vec2F worldPosition, WorldCamera const& camera,
                           std::span<ParallaxLayerSample const> layers, SkyRenderData const& sky);

private:
    static float const SUNRISE_TIME;
    static float const SUNSET_TIME;
    static float const SUN_FADE_RATE;
    static float const MAX_FADE;
    static float const RAY_PERLIN_FREQUENCY;
    static float const RAY_PERLIN_AMPLITUDE;
    static int const RAY_COUNT;
    static float const RAY_MIN_WIDTH;
    static float const RAY_WIDTH_VARIANCE;
    static float const RAY_ANGLE_VARIANCE;
    static float const SUN_RADIUS;
    static float const RAY_COLOR_DEPENDENCE_LEVEL;
    static float const RAY_COLOR_DEPENDENCE_SCALE;
    static float const RAY_UNSCALED_ALPHA_VARIANCE;
    static float const RAY_MIN_UNSCALED_ALPHA;
    static Vec3B const RAY_COLOR;

    struct RayStyle {
        Vec3B color;
        float intensity;
        float sunScale;
    };

    [[nodiscard]] std::expected<void, StarException> draw_rays_(float pixelRatio,
                                                                SkyRenderData const& sky,
                                                                Vec2F start, float length,
                                                                double time, float alpha);
    [[nodiscard]] std::expected<void, StarException> draw_ray_(float pixelRatio, Vec2F start,
                                                               float width, float length,
                                                               float angle, double time,
                                                               RayStyle const& style, float alpha);
    void draw_orbiter_quad_(TexturePtr texture, Vec2F position, float scale, float pixelRatio,
                            float angle, float alpha);
    [[nodiscard]] std::expected<void, StarException> draw_orbiter_(float pixelRatio,
                                                                   Vec2F const& screenSize,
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
        std::size_t typeCount;
        float screenBuffer;
        float twinkleMin;
        float twinkleMax;
        Random2dPointGenerator<StarPoint> generator;
        List<TexturePtr> textures;
        bool texturesReady = false;
    };

    struct DebrisOption {
        AssetPath path;
        TexturePtr texture;
    };

    struct DebrisField {
        Random2dPointGenerator<DebrisPoint, double> generator;
        Vec2D offsetVelocity;
        Vec2F angularRange;
        List<DebrisOption> options;
        std::optional<float> screenBuffer;
    };

    struct DebrisCache {
        std::shared_ptr<SkyRenderDefinition const> definition;
        std::optional<SkyTypeMask> allowedTypes;
        JsonArray unparsedFields;
        List<DebrisField> fields;
    };

    [[nodiscard]] std::expected<void, StarException> prepare_star_field_(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    prepare_debris_cache_(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> prepare_debris_fields_(DebrisCache& cache);
    [[nodiscard]] std::expected<void, StarException> load_debris_textures_(DebrisField& field);

    Root& root_;
    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<AssetTextureGroup> textureGroup_;

    double timer_;
    PerlinF rayPerlin_;

    std::optional<StarField> starField_;
    std::optional<DebrisCache> debrisCache_;
};

}  // namespace Star

export module star.environment_painter;

export namespace Star {
using ::Star::WorldCamera;
using ::Star::EnvironmentPainter;
}  // namespace Star
