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

    [[nodiscard]] std::expected<void, StarException> renderInit(std::shared_ptr<Renderer> renderer);

    void setCameraPosition(WorldGeometry const& worldGeometry, Vec2F const& position);

    WorldCamera& camera();
    // Borrowed preview provider, unavailable until renderInit creates the renderer.
    std::optional<std::reference_wrapper<TileDrawer>> tileDrawer() const;

    void update(float dt);
    [[nodiscard]] std::expected<void, StarException>
    render(WorldRenderData& render_data,
           std::function<std::expected<bool, StarException>()> light_waiter);
    [[nodiscard]] std::expected<void, StarException> adjustLighting(WorldRenderData& render_data);
private:
    explicit WorldPainter(Root& root);
    [[nodiscard]] std::expected<void, StarException> initialize();

    struct ParticleDrawState {
        RectF viewport;
        RectF render_window;
        float pixel_ratio;
        float text_pixel_size;
    };

    [[nodiscard]] std::expected<void, StarException>
    render_particles(List<Particle> const& particles, Particle::Layer layer,
                     ParticleDrawState const& state);
    [[nodiscard]] std::expected<void, StarException> renderBars(WorldRenderData& render_data);

    [[nodiscard]] std::expected<void, StarException>
    draw_entity_layer(List<Drawable> const& drawables, EntityHighlightEffect highlight_effect);

    [[nodiscard]] std::expected<void, StarException> draw_drawable(Drawable const& drawable);
    [[nodiscard]] std::expected<void, StarException>
    draw_projected_drawable(Drawable const& drawable, Vec2F position, float pixel_ratio,
                            RectF const& viewport);
    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_set(List<Drawable> const& drawables);

    Root& m_root;
    WorldCamera m_camera;

    std::shared_ptr<Renderer> m_renderer;

    std::shared_ptr<TextPainter> m_textPainter;
    std::shared_ptr<DrawablePainter> m_drawablePainter;
    std::shared_ptr<EnvironmentPainter> m_environmentPainter;
    std::shared_ptr<TilePainter> m_tilePainter;

    Json m_highlight_config;
    Map<EntityHighlightEffectType, std::pair<Directives, Directives>> m_highlight_directives;
    FrameLayers<EntityDrawableGroup> m_entity_drawable_layers;

    Vec2F m_entityBarOffset;
    Vec2F m_entityBarSpacing;
    Vec2F m_entityBarSize;
    Vec2F m_entityBarIconOffset;

    // Updated every frame

    std::shared_ptr<Assets const> m_assets;
    std::shared_ptr<ImageMetadataDatabase const> m_image_metadata;
    RectF m_worldScreenRect;

    Vec2F m_previous_camera_center;
    Vec2F m_parallax_world_position;

    RandomSource m_preloadRandom{0};
    float m_preloadTextureChance;
};

}  // namespace Star

export module star.world_painter;

export namespace Star {
using ::Star::Assets;
using ::Star::WorldPainter;
}  // namespace Star
