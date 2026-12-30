module;
import star.xx_hash;
import star.json;
import star.id_map;
import star.image;
import star.list;
import star.bi_map;
import star.game_types;
import star.vector;
import star.map;
import star.color;
import star.string;
import star.data_stream;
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
import std;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;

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
import star.world_geometry;
import star.world_camera;
import star.format;
import star.simulation_boundary;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;

namespace Star {

// Keep last frame's keys available for the whole submission: a new vehicle
// must not steal a still-visible layer's list just because it renders first.
// Reuse nodes absent for a full frame, expiring any unused spares next reset.
template <std::movable T>
class FrameLayers {
public:
    void prepare_frame() {
        spares_.clear();
        for (auto it = layers_.begin(); it != layers_.end();) {
            if (it->second.empty()) {
                spares_.insert(spares_.end(), layers_.extract(it++));
            } else {
                it->second.clear();
                ++it;
            }
        }
    }

    void append(EntityRenderLayer key, T&& value) {
        list_for_(key).push_back(std::move(value));
    }

    void append_range(EntityRenderLayer key, List<T>&& values) {
        if (!values.empty())
            list_for_(key).append_range(std::move(values));
    }

    auto begin() {
        return layers_.begin();
    }
    auto end() {
        return layers_.end();
    }
    auto begin() const {
        return layers_.begin();
    }
    auto end() const {
        return layers_.end();
    }
private:
    List<T>& list_for_(EntityRenderLayer key) {
        auto hint = layers_.lower_bound(key);
        if (hint == layers_.end() || hint->first != key) {
            if (spares_.empty()) {
                hint = layers_.try_emplace(hint, key);
            } else {
                auto node = spares_.extract(spares_.begin());
                node.key() = key;
                hint = layers_.insert(hint, std::move(node));
            }
        }
        return hint->second;
    }

    std::map<EntityRenderLayer, List<T>> layers_;
    std::map<EntityRenderLayer, List<T>> spares_;
};

struct EntityDrawables {
    EntityHighlightEffect highlightEffect;
    FrameLayers<Drawable> layers;
    bool castsWaterSpriteShadow = false;
};

struct EntityDrawableGroup {
    EntityHighlightEffect highlightEffect;
    std::reference_wrapper<List<Drawable> const> drawables;
};

inline void route_entity_drawables(FrameLayers<EntityDrawableGroup>& routes,
                                   List<EntityDrawables> const& entities) {
    routes.prepare_frame();
    for (auto const& entity : entities)
        for (auto const& [key, drawables] : entity.layers)
            if (!drawables.empty())
                routes.append(key, {entity.highlightEffect, std::cref(drawables)});
}

struct ParallaxLayerSample {
    std::reference_wrapper<ParallaxLayer const> layer;
    float alpha;
    Vec2F parallaxOffset;
    Vec2F speed;
    std::uint8_t sourceIndex;
    std::size_t submissionOrder;
};

class ParallaxRenderLayers {
public:
    // Each source owns immutable layer data. Only presentation values are
    // refreshed per frame; ordering is rebuilt when the source tuple changes.
    std::span<ParallaxLayerSample> sample_sources(std::shared_ptr<Parallax const> const& current,
                                                  std::shared_ptr<Parallax const> const& next,
                                                  std::shared_ptr<Parallax const> const& weather) {
        if (sources_[0] != current || sources_[1] != next || sources_[2] != weather) {
            samples_.clear();
            sources_ = {current, next, weather};
            std::size_t layerCount = 0;
            for (auto const& source : sources_)
                if (source)
                    layerCount += source->layers().size();
            samples_.reserve(layerCount);
            static_assert(std::in_range<std::uint8_t>(std::tuple_size_v<decltype(sources_)> - 1));
            for (std::size_t sourceIndex = 0; sourceIndex < sources_.size(); ++sourceIndex) {
                if (auto const& source = sources_[sourceIndex]) {
                    for (auto const& layer : source->layers())
                        samples_.push_back({std::cref(layer), layer.alpha, layer.parallaxOffset,
                                            layer.speed, static_cast<std::uint8_t>(sourceIndex),
                                            samples_.size()});
                }
            }
            // Break equal display keys with submission order so an in-place sort
            // preserves current, next, weather and each source's internal order.
            std::ranges::sort(samples_, [](ParallaxLayerSample const& a,
                                           ParallaxLayerSample const& b) {
                auto key = [](ParallaxLayer const& layer) {
                    return std::tie(layer.zLevel, layer.verticalOrigin);
                };
                auto const aKey = key(a.layer.get());
                auto const bKey = key(b.layer.get());
                return aKey == bKey ? a.submissionOrder < b.submissionOrder : aKey > bKey;
            });
        }
        active_ = true;
        return samples_;
    }

    std::span<ParallaxLayerSample const> samples() const {
        return active_ ? std::span<ParallaxLayerSample const>(samples_)
                       : std::span<ParallaxLayerSample const>();
    }

    void prepare_frame() {
        active_ = false;
    }

    void clear() {
        samples_.clear();
        sources_ = {};
        active_ = false;
    }
private:
    std::array<std::shared_ptr<Parallax const>, 3> sources_;
    List<ParallaxLayerSample> samples_;
    bool active_ = false;
};

struct LightmapRevision {
    std::uint64_t generation;
    std::uint64_t publication;
    bool operator==(LightmapRevision const&) const = default;
};

struct LightmapPreview {
    Vec2I position;
    std::optional<Vec3B> color;
    // The renderer reads the resulting tint from the tile snapshot.
    LiquidId liquid = EMPTY_LIQUID_ID;
    bool operator==(LightmapPreview const&) const = default;
};

// A finite emitter from the same presentation sample as the entity and
// particle drawables. Size and reach are effective footprints in world tiles.
struct SurfaceLightEmitter {
    Vec2F position;
    Vec3F color;
    float range;
    float radius;
    Vec2F beamDirection{};
    float pointBeam = 0.0f;
    float beamAmbience = 0.0f;
};

struct WorldRenderData {
    // The producer overwrites tiles and reuses entity and particle slots before publication.
    void prepare_frame();

    WorldGeometry geometry;

    Vec2I tileMinPosition;
    RenderTileArray tiles;
    Vec2I lightMinPosition;
    Lightmap lightMap;
    // The allocation can be reused even when no base map belongs to this world.
    std::optional<LightmapRevision> lightMapRevision;
    List<LightmapPreview> lightPreviews;
    // Keep this budget in sync with the bounded direct-light shader loop.
    std::array<SurfaceLightEmitter, 4> surfaceLightEmitters{};
    std::size_t surfaceLightEmitterCount = 0;

    List<EntityDrawables> entityDrawables;
    List<ParticleSample> particles;

    List<OverheadBar> overheadBars;

    List<Drawable> backgroundOverlays;
    List<Drawable> foregroundOverlays;

    ParallaxRenderLayers parallaxLayers;

    SkyRenderData skyRenderData;

    bool isFullbright = false;
    float dimLevel = 0.0f;
    Vec3B dimColor;
};

inline void WorldRenderData::prepare_frame() {
    surfaceLightEmitterCount = 0;
    for (auto& entity : entityDrawables) {
        entity.highlightEffect = {};
        entity.layers.prepare_frame();
    }
    // ParticleManager overwrites numeric presentation state in retained slots;
    // destroying them here would discard cached immutable payload every frame.
    overheadBars.clear();
    backgroundOverlays.clear();
    foregroundOverlays.clear();
    parallaxLayers.prepare_frame();
}

struct WorldFrameView {
    WorldCamera::RenderTransform camera{};
    PresentationContext presentation{};
    double renderTime = 0;
    double renderDelta = 0;
};

// One presentation owner, any number of readers. Only the last reader can
// return a buffer; a late reader never stalls the producer or pins the owner.
class WorldFrames {
    struct Recycle {
        std::mutex mutex;
        // Keep a normal back buffer and one late return. A burst of readers
        // must not permanently grow the idle set.
        std::array<std::unique_ptr<WorldRenderData>, 2> spares;
        std::size_t count = 0;
    };
public:
    class Frame {
        friend class WorldFrames;
    public:
        WorldSnapshot world;
        WorldFrameView view;
        std::uint64_t publication = 0;
        WorldRenderData const& data() const& {
            return *data_;
        }

        ~Frame() {
            if (auto pool = recycle_.lock()) {
                std::lock_guard lock(pool->mutex);
                if (pool->count < pool->spares.size())
                    pool->spares[pool->count++] = std::move(data_);
            }
        }
    private:
        std::weak_ptr<Recycle> recycle_;
        std::unique_ptr<WorldRenderData> data_;
    };

    using Snapshot = std::shared_ptr<Frame const>;

    [[nodiscard]] Snapshot snapshot() const {
        std::lock_guard lock(mutex_);
        return current_;
    }

    template <typename Produce>
    [[nodiscard]] std::expected<Snapshot, StarException>
    publish(WorldSnapshot world, WorldFrameView view, Produce&& produce) {
        auto next = std::make_shared<Frame>();
        if (!recycle_)
            recycle_ = std::make_shared<Recycle>();
        next->recycle_ = recycle_;
        {
            std::lock_guard lock(recycle_->mutex);
            if (recycle_->count)
                next->data_ = std::move(recycle_->spares[--recycle_->count]);
        }
        if (!next->data_)
            next->data_ = std::make_unique<WorldRenderData>();
        auto& data = *next->data_;
        // The writer alone changes current_. Seed generation validation with the
        // last displayed revision, not the older one in this recycled buffer.
        auto resident = data.lightMapRevision;
        auto previous = current_ ? current_->data().lightMapRevision : std::nullopt;
        data.lightMapRevision = previous;
        if (auto result = produce(data); !result) {
            // Production may have overwritten pixels without publishing a new
            // revision. Reuse storage, but never trust its contents on retry.
            data.lightMapRevision.reset();
            return std::unexpected(std::move(result.error()));
        }
        if (previous && data.lightMapRevision == previous && resident != previous) {
            data.lightMap = current_->data().lightMap;
            data.lightMinPosition = current_->data().lightMinPosition;
        }

        next->world = world;
        next->view = view;
        next->publication = ++publication_;
        Snapshot retired;
        {
            std::lock_guard lock(mutex_);
            retired = std::exchange(current_, next);
        }
        return next;
    }

    void reset() {
        Snapshot retired;
        {
            std::lock_guard lock(mutex_);
            retired = std::move(current_);
        }
        // Outstanding readers may outlive this world, but not keep its idle
        // storage alive or return a buffer to the next world.
        recycle_.reset();
    }
private:
    std::shared_ptr<Recycle> recycle_;
    mutable std::mutex mutex_;
    Snapshot current_;
    std::uint64_t publication_ = 0;
};

}  // namespace Star

export module star.world_render_data;

export namespace Star {
using ::Star::FrameLayers;
using ::Star::EntityDrawableGroup;
using ::Star::route_entity_drawables;
using ::Star::EntityDrawables;
using ::Star::ParallaxLayerSample;
using ::Star::ParallaxRenderLayers;
using ::Star::LightmapPreview;
using ::Star::LightmapRevision;
using ::Star::SurfaceLightEmitter;
using ::Star::WorldRenderData;
using ::Star::WorldFrameView;
using ::Star::WorldFrames;
}  // namespace Star
