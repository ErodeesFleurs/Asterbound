module;
import std;
import star.json;
import star.format;

import star.audio;
import star.thread;
import star.list;
import star.map;
import star.set;
import star.vector;
import star.bi_map;
import star.mixer;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.drawable;
import star.game_types;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.drawable;
import star.game_types;
import star.world_geometry;

import star.light_source;

namespace Star {

class TileDrawer;

// The two logical endpoints of one display interval. Identity and explicit
// discontinuities are supplied by the owning world.
struct PresentationPosition {
    Vec2F previous;
    Vec2F current;

    void reset(Vec2F position) {
        previous = current = position;
    }
    void advance(Vec2F position) {
        previous = current;
        current = position;
    }
    bool finish(Vec2F position, WorldGeometry const& geometry, float maximumContinuousDistance) {
        if (geometry.diff(position, previous).magnitude_squared() >
            maximumContinuousDistance * maximumContinuousDistance) {
            reset(position);
            return false;
        }
        current = position;
        return true;
    }
    Vec2F sample(WorldGeometry const& geometry, float interpolation) const {
        return current +
               geometry.diff(previous, current) * (1.0f - std::clamp(interpolation, 0.0f, 1.0f));
    }
};

// Synchronous output sink. Tick-owned event collection submits particles and
// sounds; display sampling submits geometry and lights. Positions supplied to
// the sink are already in world space.
class RenderCallback {
public:
    virtual ~RenderCallback();

    virtual std::optional<std::reference_wrapper<TileDrawer>> tile_drawer() const;
    virtual PresentationContext presentation() const {
        return PresentationContext();
    }
    virtual float timestep() const {
        return 0.0f;
    }

    [[nodiscard]] virtual std::expected<void, StarException>
    add_drawable(Drawable drawable, EntityRenderLayer render_layer) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    add_light_source(LightSource light_source) = 0;
    // A failed submission must leave the particle intact for a retry.
    [[nodiscard]] virtual std::expected<void, StarException> add_particle(Particle&& particle) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    add_audio(std::shared_ptr<AudioInstance> audio) = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    add_tile_preview(PreviewTile preview) = 0;
    [[nodiscard]] virtual std::expected<void, StarException> add_overhead_bar(OverheadBar bar) = 0;

    // Convenience non-virtuals

    [[nodiscard]] std::expected<void, StarException> add_drawables(List<Drawable> drawables,
                                                                   EntityRenderLayer render_layer,
                                                                   Vec2F translate = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    add_light_sources(std::span<LightSource const> light_sources, Vec2F translate = Vec2F());
    [[nodiscard]] std::expected<void, StarException> add_particles(List<Particle> particles,
                                                                   Vec2F translate = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    add_audios(List<std::shared_ptr<AudioInstance>> audios, Vec2F translate = Vec2F());
    [[nodiscard]] std::expected<void, StarException> add_tile_previews(List<PreviewTile> previews);
    [[nodiscard]] std::expected<void, StarException>
    add_overhead_bars(std::span<OverheadBar const> bars, Vec2F translate = Vec2F());
};

// Consume hidden entity events on the same tick as visible entities without
// replaying an accumulated audio/particle burst when they become visible.
class NullRenderCallback : public RenderCallback {
public:
    explicit NullRenderCallback(
        std::optional<std::reference_wrapper<List<std::shared_ptr<AudioInstance>>>> deferred_loops =
            std::nullopt)
        : m_deferred_loops(deferred_loops) {}
    std::expected<void, StarException> add_drawable(Drawable, EntityRenderLayer) override {
        return {};
    }
    std::expected<void, StarException> add_light_source(LightSource) override {
        return {};
    }
    std::expected<void, StarException> add_particle(Particle&&) override {
        return {};
    }
    std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance> audio) override {
        if (m_deferred_loops && audio->loops() != 0)
            m_deferred_loops->get().push_back(std::move(audio));
        return {};
    }
    std::expected<void, StarException> add_tile_preview(PreviewTile) override {
        return {};
    }
    std::expected<void, StarException> add_overhead_bar(OverheadBar) override {
        return {};
    }
private:
    std::optional<std::reference_wrapper<List<std::shared_ptr<AudioInstance>>>> m_deferred_loops;
};

}  // namespace Star

export module star.entity_rendering;

export namespace Star {
using ::Star::RenderCallback;
using ::Star::PresentationPosition;
using ::Star::NullRenderCallback;
}  // namespace Star
