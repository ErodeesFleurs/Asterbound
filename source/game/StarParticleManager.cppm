module;
import star.format;
import star.list;
import star.vector;
import star.rect;
import std;
import star.world_geometry;
import star.particle;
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

    List<Particle> const& particles() const;
    // Fill a reusable owned display list. Births and deaths are discrete fixed-
    // tick events; only surviving particle state is sampled between endpoints.
    void sample_particles(float interpolation, List<Particle>& samples) const;
    void reset_presentation();
private:
    enum class TileInteraction { None, Foreground, Kill };

    struct PresentationHistory {
        Particle::PresentationState previous;
        float timestep;
        std::uint64_t identity;
    };

    struct Step {
        Particle::Motion motion;
        TileInteraction tile;
        bool visible;
    };
    std::vector<Step> steps_;

    struct PreparedParticle {
        std::size_t index;
        std::optional<Particle::Motion> motion;
        TileInteraction interaction = TileInteraction::None;
        std::optional<Particle::PreparedAnimation> animation;
    };

    void append_particle_(Particle&& particle, std::uint64_t identity);
    TileInteraction tile_interaction_(Particle const& particle, Vec2F const& position) const;
    void finish_particle_(Particle& particle, PresentationHistory&& history, TileInteraction tile);

    Root& root_;

    List<Particle> particles_;
    List<Particle> nextParticles_;
    List<PresentationHistory> presentationHistory_;
    List<PresentationHistory> nextPresentationHistory_;
    inline static std::atomic_uint64_t gNextPresentationIdentity{1};

    std::optional<std::size_t> firstUninitializedAnimation_;
    List<PreparedParticle> preparedParticles_;

    WorldGeometry worldGeometry_;
    std::shared_ptr<ClientTileSectorArray> tileSectorArray_;
};

}  // namespace Star

export module star.particle_manager;

export namespace Star {
using ::Star::ParticleManager;
}
