module;
import std;
import star.format;
import star.json;
import star.id_map;
import star.game_types;
import star.image;
import star.list;
import star.map;
import star.bi_map;
import star.vector;
import star.matrix3;
import star.color;
import star.string;
import star.data_stream;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.random;
import star.casting;
import star.strong_typedef;
import star.font;
import star.text;
import star.set;

namespace Star {
class Assets;
struct ConfigurationSnapshot;
class ContentSnapshot;
class EnvironmentPainter;
class TilePainter;
class TileDrawer;
class Root;
class ImageMetadataDatabase;
}  // namespace Star
import star.world_geometry;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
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
import star.plant_database;
import star.parallax;
import star.animation;
import star.particle;
import star.weather_types;

import star.damage_types;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.asset_texture_group;
import star.drawable_painter;

import star.world_camera;

namespace Star {

// Will update client rendering window internally
class WorldPainter {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    WorldPainter(ConstructionKey, Root& root);
    // Root outlives this painter. Resource providers follow its asset generation.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldPainter>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<void, StarException>
    render_init(std::shared_ptr<Renderer> renderer);
    // The camera is also borrowed by the title session's Lua bindings.
    void release_render_resources();
    // Reload replaces both the renderer-owned textures and the effect parameters.
    void invalidate_lighting_texture();

    void set_camera_position(WorldGeometry const& worldGeometry, Vec2F const& position);

    WorldCamera& camera();
    // Borrowed preview provider, unavailable until renderInit creates the renderer.
    std::optional<std::reference_wrapper<TileDrawer>> tile_drawer() const;

    void update(float dt);
    [[nodiscard]] std::expected<void, StarException> render(WorldFrames::Frame const& frame,
                                                            ConfigurationSnapshot const& settings);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldRenderData const& renderData,
           std::function<std::expected<bool, StarException>()> lightWaiter);
private:
    [[nodiscard]] std::expected<void, StarException>
    render_(WorldRenderData const& renderData, ConfigurationSnapshot const& settings,
            std::function<std::expected<bool, StarException>()> const& lightWaiter);
    [[nodiscard]] std::expected<void, StarException>
    refresh_resources_(ContentSnapshot const& content);
    [[nodiscard]] std::expected<void, StarException> initialize_(Assets const& assets);
    struct LightPublication {
        std::optional<LightmapRevision> revision;
        List<LightmapPreview> previews;
        std::uint64_t liquidRevision = 0;
        bool neutralBound = false;
    };
    struct LightTextureState {
        std::optional<bool> lightEnabled;
        std::optional<float> multiplier;
        std::optional<Vec2F> scale;
        std::optional<Vec2F> offset;
        std::optional<bool> enhancedLighting;
        std::optional<bool> terrainShadows;
        std::optional<bool> terrainBounce;
        std::optional<bool> materialReflection;
        std::optional<Vec2F> screenSize;
        std::optional<Vec2F> shadowScroll;
        std::optional<bool> spriteOcclusion;
        std::optional<float> daylight;
        std::optional<float> shadowStrength;
        std::optional<Vec2F> shadowDirection;
    };
    struct LightingPass;
    struct WaterParameters {
        std::optional<bool> terrainReceiversEnabled;
        std::optional<float> time;
        std::optional<float> reflectionStrength;
        std::optional<float> refractionStrength;
        std::optional<float> specularStrength;
    };
    template <typename T>
    [[nodiscard]] std::expected<void, StarException>
    set_parameter_(std::string_view name, T const& value, std::optional<T>& previous);
    [[nodiscard]] std::expected<void, StarException> flush_pending_();
    [[nodiscard]] std::expected<void, StarException>
    render_layers_(WorldRenderData const& renderData, LightingPass const& reflection,
                   LightingPass const& water, bool spriteMask, bool surfaceWater);
    [[nodiscard]] std::expected<void, StarException> setup_lighting_(LightingPass const& pass);
    [[nodiscard]] std::expected<void, StarException>
    update_surface_settings_(ConfigurationSnapshot const& snapshot);
    [[nodiscard]] std::expected<void, StarException> select_effect_(String const& name);
    [[nodiscard]] std::expected<void, StarException> setup_world_surface_(LightingPass const& pass,
                                                                          bool spriteMask);
    [[nodiscard]] std::expected<void, StarException>
    setup_receiver_visibility_(LightingPass const& pass, bool spriteMask);
    [[nodiscard]] std::expected<void, StarException>
    render_liquid_surface_(LightingPass const& reflection, LightingPass const& water,
                           Mat3F const& transformation, bool spriteMask);
    struct ShadowCaster {
        Drawable drawable;
        Vec2F position;
    };
    struct TerrainCache {
        bool shadows = false;
        bool bounce = false;
        Vec2F screenMin;
        Vec2U size;
        Vec2U scroll{};  // Logical to physical shadow texels.
        Vec2F shift{};   // Previous to current screen pixels for this frame.
        float scale = 0;
        unsigned worldWidth = 0;
        std::uint64_t assetEpoch = 0;
        unsigned divisor = 0;
        std::array<SurfaceLightEmitter, 4> lights{};
        std::size_t lightCount = 0;
        Vec2U lightSize{};
        std::vector<float> lightPixels;
        std::vector<ShadowCaster> casters;
        std::vector<RectF> casterBounds;
    };
    struct TerrainDamage;
    [[nodiscard]] std::expected<void, StarException>
    update_casters_(WorldRenderData const& frame, TerrainDamage& damage, bool localOnly);
    [[nodiscard]] std::expected<void, StarException> render_surface_sprite_mask_();
    [[nodiscard]] RectF light_changes_(LightingPass const& world, bool reuse);
    [[nodiscard]] TerrainDamage terrain_damage_(LightingPass const& world, bool reuseShadows,
                                                bool reuseBounce);

    struct ParticleDrawState {
        std::size_t index;
        Vec2F position;
        unsigned fontSize;
        std::size_t precedingEmbers;
    };
    struct ParticleLayer {
        std::vector<ParticleDrawState> items;
        std::vector<EmberPose> embers;
    };
    std::array<ParticleLayer, 3> particleLayers_;

    [[nodiscard]] std::expected<void, StarException>
    render_particles_(std::span<ParticleSample const> particles, Particle::Layer layer);
    [[nodiscard]] std::expected<void, StarException>
    render_bars_(std::span<OverheadBar const> bars);

    [[nodiscard]] std::expected<void, StarException>
    draw_entity_layer_(List<Drawable> const& drawables, EntityHighlightEffect highlightEffect);

    // Only frame-owned entity images may be borrowed here, never temporary
    // particle/highlight drawables. The camera scale is fixed for the pass.
    struct ProjectedShape {
        std::reference_wrapper<Drawable::ImagePart const> part;
        Vec2F size;
        RectF offsets;
    };
    std::array<std::optional<ProjectedShape>, 32> entityShapes_;
    [[nodiscard]] std::expected<RectF, StarException> entity_bounds_(Drawable const& drawable,
                                                                     Vec2F position);
    [[nodiscard]] std::expected<void, StarException> preload_(Drawable const& drawable);
    [[nodiscard]] std::expected<void, StarException> draw_drawable_(Drawable const& drawable);
    [[nodiscard]] std::expected<RectF, StarException> projected_bounds_(Drawable const& drawable,
                                                                        Vec2F position) const;
    [[nodiscard]] std::expected<void, StarException>
    draw_projected_drawable_(Drawable const& drawable, Vec2F position);
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_set_(List<Drawable> const& drawables);

    Root& root_;
    WorldCamera clientCamera_;
    // Projection scratch only. Drawing a retained frame never changes the
    // camera used for the next simulation endpoint or for input.
    WorldCamera camera_;

    std::shared_ptr<Renderer> renderer_;

    std::shared_ptr<TextPainter> textPainter_;
    std::shared_ptr<DrawablePainter> drawablePainter_;
    std::shared_ptr<EnvironmentPainter> environmentPainter_;
    std::shared_ptr<TilePainter> tilePainter_;
    std::uint64_t surfaceEffectRevision_ = 0;
    LightPublication lightPublication_;
    LightTextureState worldLight_;
    LightTextureState reflectionLight_;
    LightTextureState waterLight_;
    LightTextureState shadowLight_;
    TerrainCache terrainCache_;
    unsigned shadowDivisor_ = 2;
    WaterParameters waterParameters_;
    std::optional<std::uint64_t> surfaceConfigRevision_;
    bool enhancedLighting_ = false;
    bool terrainShadows_ = false;
    bool terrainBounce_ = false;
    bool materialReflection_ = false;
    bool shadowReady_ = false;
    bool bounceReady_ = false;
    bool waterEffects_ = false;
    bool sunFollowsSky_ = true;
    float waterReflectionStrength_ = 1.0f;
    float waterRefractionStrength_ = 1.0f;
    float waterShadowStrength_ = 0.45f;
    float waterSpecularStrength_ = 0.6f;
    Vec2F waterShadowDirection_{-0.6f, 0.8f};

    std::shared_ptr<Assets const> assets_;
    std::shared_ptr<ImageMetadataDatabase const> imageMetadata_;
    std::uint64_t assetsGeneration_ = 0;
    struct ParticleSettings {
        int fontSize;
        float padding;
    };
    std::optional<ParticleSettings> particleSettings_;
    std::optional<float> lightMapMultiplier_;
    Json highlightConfig_;
    std::optional<float> maxHighlightLevel_;
    Map<EntityHighlightEffectType, std::pair<Directives, Directives>> highlightDirectives_;
    FrameLayers<EntityDrawableGroup> entityDrawableLayers_;

    Vec2F entityBarOffset_;
    Vec2F entityBarSpacing_;
    Vec2F entityBarSize_;
    Vec2F entityBarIconOffset_;

    // Updated every frame
    RectF viewport_;
    float worldScale_;

    Vec2F previousCameraCenter_;
    Vec2F parallaxWorldPosition_;

    RandomSource preloadRandom_{0};
    float preloadTextureChance_;
};

}  // namespace Star

export module star.world_painter;

export namespace Star {
using ::Star::Assets;
using ::Star::WorldPainter;
}  // namespace Star
