module;
import star.format;
import star.asset_path;
import star.color;
import star.list;
import star.vector;
import star.rect;
import std;
import star.world_geometry;
import star.particle;
import star.simulation_batches;
import star.world_tiles;
namespace Star {

class Root;

class ParticleManager {
public:
    ParticleManager(Root& root, WorldGeometry const& worldGeometry,
                    std::shared_ptr<ClientTileSectorArray> const& tileSectorArray);
    ParticleManager(ParticleManager const&) = delete;
    ParticleManager& operator=(ParticleManager const&) = delete;

    void add(Particle particle);
    // Consumes elements but retains the caller's allocation for the next tick.
    void add_particles(List<Particle>&& particles);

    std::size_t count() const;
    void clear();

    [[nodiscard]] std::expected<void, StarException> update(float dt, RectF const& cullRegion,
                                                            float wind);

    // Explicit, owned reconstruction for inspecting one logical particle.
    Particle particle(std::size_t index) const;
    // Fill a reusable owned display list. Births and deaths are discrete fixed-
    // tick events; only surviving particle state is sampled between endpoints.
    void sample_particles(float interpolation, List<ParticleSample>& samples) const;
    // The frame owner may lend numeric rows to workers. Only consume the list
    // on success: payload updates follow the join, in original draw order.
    [[nodiscard]] std::expected<void, StarException>
    sample_particles(float interpolation, List<ParticleSample>& samples,
                     SimulationBatches const& batches) const;
    void reset_presentation();
private:
    friend struct ParticleBenchmarkAccess;

    enum class TileInteraction : std::uint8_t { None, Foreground, Kill };

    struct Flags {
        Particle::Type type;
        bool destructionSet;
        bool collidesForeground;
        bool collidesLiquid;
        bool underwaterOnly;
        bool ignoreWind;
        bool trail;
        // No contacts, births, playback, light or destruction effects. Stable
        // for the row's lifetime, including any time below zero.
        bool visualOnly;
    };

    struct Payload {
        Particle::Payload display;
        AssetPath destructionImage;
    };

    struct PresentationHistory {
        Particle::PresentationState previous;
        float timestep;
        std::uint64_t identity;
    };

    // Only the live prefix is authoritative. The destination retains its high
    // water mark so compaction writes directly into reusable numeric slots.
    struct Columns {
        std::vector<Vec2F> position, velocity, finalVelocity, approach;
        std::vector<float> lifetime, rotation, angularVelocity, size, fade;
        std::vector<Color> color, light;
        std::vector<Particle::Destruction> destruction;
        std::vector<Flags> flags;
        std::vector<std::size_t> payload;
        std::vector<PresentationHistory> history;

        void ensure(std::size_t count);
        Particle::PresentationState state(std::size_t i) const;
        void sample_pose(std::size_t i, ParticleSample& output, WorldGeometry const& geometry,
                         float alpha) const;
    };

    struct Step {
        Particle::Motion motion;
        TileInteraction tile;
        bool keep;
        bool trail;
    };

    struct PreparedParticle {
        std::size_t index;
        Particle::PreparedAnimation animation;
    };

    void append_particle_(Particle&& particle, std::uint64_t identity);
    std::size_t acquire_payload_();
    TileInteraction tile_interaction_(Flags flags, Vec2F const& position) const;
    Particle::PresentationState previous_state_(std::size_t i) const;
    [[nodiscard]] std::expected<void, StarException> update_(float dt, RectF const& cullRegion,
                                                             float wind,
                                                             SimulationBatches const& batches,
                                                             std::size_t grain);
    void commit_(float dt, std::size_t outputCount, std::size_t trailCount);

    Root& root_;
    std::size_t count_ = 0;
    Columns current_, next_;
    // Reordering the dense rows never moves an animation, directive or string.
    std::vector<std::optional<Payload>> payloads_;
    std::vector<std::size_t> freePayloads_;
    std::vector<Step> steps_;
    inline static std::atomic_uint64_t gNextPresentationIdentity{1};

    std::optional<std::size_t> firstUninitializedAnimation_;
    std::vector<PreparedParticle> preparedParticles_;

    WorldGeometry worldGeometry_;
    std::shared_ptr<ClientTileSectorArray> tileSectorArray_;
};

}  // namespace Star

export module star.particle_manager;

export namespace Star {
using ::Star::ParticleManager;
}
