module;
import std;
import star.format;
import star.json;
import star.list;
import star.directives;
import star.vector;
import star.string;
import star.asset_path;
import star.perlin;
import star.random_point;
import star.poly;
import star.parallax;
import star.sky_types;
import star.sky_render_data;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;

namespace Star {

class WorldCamera;
class Root;
class ContentRuntime;
class RandomService;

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

    enum class BackOrbiters { BehindHorizon, InFrontOfSky };
    [[nodiscard]] std::expected<void, StarException>
    render_environment(Vec2F screenSize, float fieldRatio, float orbiterRatio,
                       SkyRenderData const& sky, BackOrbiters order);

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
    static constexpr float SUNRISE_TIME = 0.072f;
    static constexpr float SUNSET_TIME = 0.42f;
    static constexpr float SUN_FADE_RATE = 0.07f;
    static constexpr float MAX_FADE = 0.3f;
    static constexpr float RAY_PERLIN_FREQUENCY = 0.005f;
    static constexpr float RAY_PERLIN_AMPLITUDE = 2;
    static constexpr std::size_t RAY_COUNT = 60;
    static constexpr float RAY_MIN_WIDTH = 0.8f;
    static constexpr float RAY_WIDTH_VARIANCE = 5.0265f;
    static constexpr float RAY_ANGLE_VARIANCE = 6.2832f;
    static constexpr float SUN_RADIUS = 50;
    static constexpr float RAY_COLOR_DEPENDENCE_LEVEL = 3.0f;
    static constexpr float RAY_COLOR_DEPENDENCE_SCALE = 0.00625f;
    static constexpr float RAY_UNSCALED_ALPHA_VARIANCE = 2.0943f;
    static constexpr float RAY_MIN_UNSCALED_ALPHA = 1;
    static constexpr Vec3B RAY_COLOR{255, 255, 200};

    struct RayGeometry {
        Vec2F firstDirection;
        Vec2F secondDirection;
        float firstPhase;
        float secondPhase;
    };

    struct RayStyle {
        std::shared_ptr<SkyRenderDefinition const> definition;
        Vec3B color;
        float sunScale;
    };

    [[nodiscard]] std::expected<void, StarException> append_ray_();
    [[nodiscard]] std::expected<void, StarException> prepare_ray_style_(SkyRenderData const& sky);

    [[nodiscard]] std::expected<void, StarException> draw_rays_(float pixelRatio,
                                                                SkyRenderData const& sky,
                                                                Vec2F start, float length,
                                                                double time, float alpha);
    void draw_orbiter_quad_(TexturePtr texture, Vec2F position, float scale, float pixelRatio,
                            float angle, float alpha);
    [[nodiscard]] std::expected<void, StarException>
    draw_orbiters_(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky,
                   SkyRenderData::OrbiterLayer layer);
    [[nodiscard]] std::expected<void, StarException>
    draw_orbiter_(float pixelRatio, Vec2F const& screenSize, SkyRenderData const& sky,
                  SkyRenderData::OrbiterView const& orbiter);

    using StarPoint =
        std::pair<std::size_t, float>;  // Texture row offset, initial frame plus twinkle.
    using DebrisPoint = std::pair<std::size_t, float>;  // Texture option index, angular velocity.
    using SkyTypeMask =
        std::bitset<1u << std::numeric_limits<std::underlying_type_t<SkyType>>::digits>;

    struct StarTexture {
        TexturePtr texture;
        Vec2F size;
    };

    struct StarField {
        std::shared_ptr<SkyRenderDefinition const> definition;
        bool hyper;
        std::size_t typeCount;
        std::size_t frameCount;
        double animationRate;
        float screenBuffer;
        float twinkleMin;
        float twinkleMax;
        Random2dPointGenerator<StarPoint> generator;
        List<StarTexture> textures;
        bool texturesReady = false;
        Vec2F maxHalfSize{};
        PolyF area{};
        Random2dPointGenerator<StarPoint>::PointSet points{};
    };

    struct DebrisOption {
        AssetPath path;
        TexturePtr texture;
        float radius = 0;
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
        PolyD area{};
        Random2dPointGenerator<DebrisPoint, double>::PointSet points{};
    };

    void refresh_fields_();
    [[nodiscard]] std::expected<void, StarException> prepare_star_field_(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException>
    prepare_debris_cache_(SkyRenderData const& sky);
    [[nodiscard]] std::expected<void, StarException> prepare_debris_fields_(DebrisCache& cache);
    [[nodiscard]] std::expected<void, StarException> load_debris_textures_(DebrisField& field);

    struct ParallaxPaths {
        struct Source {
            String name;
            AssetPath path;
        };

        AssetPath const& sizing_path(ParallaxLayer const& layer);
        void select_frame(unsigned nextFrame);

        List<Source> sources;
        Directives directives;
        std::optional<AssetPath> frameZero;
        unsigned frame = 0;
    };

    ContentRuntime& content_;
    RandomService& random_;
    std::shared_ptr<Renderer> renderer_;
    std::shared_ptr<AssetTextureGroup> textureGroup_;

    static constexpr double RAY_TIMER_PERIOD = std::numbers::pi * 100000.0;
    double previousTimer_ = 0;
    double timer_ = 0;
    PerlinF rayPerlin_;
    SmallList<RayGeometry, RAY_COUNT> rays_;
    std::optional<RayStyle> rayStyle_;

    std::uint64_t fieldRevision_ = 0;
    std::optional<StarField> starField_;
    std::optional<DebrisCache> debrisCache_;
    List<ParallaxPaths> parallaxPaths_;
};

}  // namespace Star

export module star.environment_painter;

export namespace Star {
using ::Star::WorldCamera;
using ::Star::EnvironmentPainter;
}  // namespace Star
