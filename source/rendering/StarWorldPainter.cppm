module;
import std;
import star.format;
import star.xx_hash;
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
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.font;
import star.text;
import star.listener;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;

namespace Star {
class Assets;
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
import star.worker_pool;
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
public:
    // Root outlives this painter; resource providers are refreshed for each frame.
    [[nodiscard]] static std::expected<std::shared_ptr<WorldPainter>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<void, StarException>
    render_init(std::shared_ptr<Renderer> renderer);
    // Effect reload replaces the renderer-owned texture and its cached contents.
    void invalidate_lighting_texture();

    void set_camera_position(WorldGeometry const& worldGeometry, Vec2F const& position);

    WorldCamera& camera();
    // Borrowed preview provider, unavailable until renderInit creates the renderer.
    std::optional<std::reference_wrapper<TileDrawer>> tile_drawer() const;

    void update(float dt);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldRenderData& renderData,
           std::function<std::expected<bool, StarException>()> lightWaiter);
private:
    explicit WorldPainter(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize_();
    struct LightTextureState {
        std::optional<LightmapRevision> revision;
        List<LightmapPreview> previews;
        bool neutralBound = false;
    };
    [[nodiscard]] std::expected<void, StarException> setup_lighting_(WorldRenderData& renderData,
                                                                     LightTextureState& state);
    [[nodiscard]] std::expected<void, StarException> update_surface_settings_();
    [[nodiscard]] std::expected<void, StarException> select_effect_(String const& name);
    [[nodiscard]] std::expected<void, StarException>
    setup_world_surface_(WorldRenderData& renderData, LightTextureState& light, bool spriteMask);
    [[nodiscard]] std::expected<void, StarException>
    setup_receiver_visibility_(WorldRenderData const& renderData, bool spriteMask);
    [[nodiscard]] std::expected<void, StarException>
    render_liquid_surface_(WorldRenderData& renderData, Mat3F const& transformation, bool spriteMask);
    [[nodiscard]] std::expected<bool, StarException>
    render_surface_sprite_mask_(List<EntityDrawables> const& entities);

    struct ParticleDrawState {
        RectF viewport;
        RectF renderWindow;
        float pixelRatio;
        float textPixelSize;
    };

    [[nodiscard]] std::expected<void, StarException>
    render_particles_(List<Particle> const& particles, Particle::Layer layer,
                      ParticleDrawState const& state);
    [[nodiscard]] std::expected<void, StarException>
    render_bars_(std::span<OverheadBar const> bars);

    [[nodiscard]] std::expected<void, StarException>
    draw_entity_layer_(List<Drawable> const& drawables, EntityHighlightEffect highlightEffect);

    [[nodiscard]] std::expected<void, StarException> draw_drawable_(Drawable const& drawable);
    [[nodiscard]] std::expected<void, StarException>
    draw_projected_drawable_(Drawable const& drawable, Vec2F position, float pixelRatio,
                             RectF const& viewport, bool preloadOffscreen = true);
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_set_(List<Drawable> const& drawables);

    Root& root_;
    WorldCamera camera_;

    std::shared_ptr<Renderer> renderer_;

    std::shared_ptr<TextPainter> textPainter_;
    std::shared_ptr<DrawablePainter> drawablePainter_;
    std::shared_ptr<EnvironmentPainter> environmentPainter_;
    std::shared_ptr<TilePainter> tilePainter_;
    LightTextureState worldLight_;
    LightTextureState reflectionLight_;
    LightTextureState waterLight_;
    std::optional<std::uint64_t> surfaceConfigRevision_;
    bool enhancedLighting_ = false;
    bool waterEffects_ = false;
    float waterReflectionStrength_ = 1.0f;
    float waterRefractionStrength_ = 1.0f;
    float waterShadowStrength_ = 0.45f;
    float waterSpecularStrength_ = 0.6f;
    Vec2F waterShadowDirection_{-0.6f, 0.8f};

    Json highlightConfig_;
    std::optional<float> maxHighlightLevel_;
    Map<EntityHighlightEffectType, std::pair<Directives, Directives>> highlightDirectives_;
    FrameLayers<EntityDrawableGroup> entityDrawableLayers_;

    Vec2F entityBarOffset_;
    Vec2F entityBarSpacing_;
    Vec2F entityBarSize_;
    Vec2F entityBarIconOffset_;

    // Updated every frame

    std::shared_ptr<Assets const> assets_;
    std::shared_ptr<ImageMetadataDatabase const> imageMetadata_;
    RectF worldScreenRect_;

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
