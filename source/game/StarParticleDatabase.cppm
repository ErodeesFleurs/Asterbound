module;
import std;
import star.resource_graph;
import star.format;
import star.string;
import star.json;

import star.particle;

namespace Star {

class Root;

class ParticleConfig {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ParticleConfig(ConstructionKey, Root& root, String&& kind, Particle&& particle,
                   Particle&& variance)
        : root_(root),
          kind_(std::move(kind)),
          particle_(std::move(particle)),
          variance_(std::move(variance)) {}
    [[nodiscard]] static std::expected<std::shared_ptr<ParticleConfig>, StarException>
    create(Root& root, Json const& config);

    String const& kind() const;
    Particle instance() const;
private:
    Root& root_;
    String kind_;
    Particle particle_;
    Particle variance_;
};

class ParticleDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    ParticleDatabase(ConstructionKey, Root& root) : root_(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<ParticleDatabase>, StarException>
    create(ResourceInputs<ParticleDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<ParticleConfig>, StarException>
    config(String const& kind) const;

    // Builds a reusable factory from a registered kind or an inline definition with optional variance.
    [[nodiscard]] std::expected<ParticleVariantCreator, StarException>
    particle_creator(Json const& kindOrConfig, String const& relativePath = "") const;

    // Creates one particle with the same variance as the factory, without building a callable.
    [[nodiscard]] std::expected<Particle, StarException>
    particle(Json const& kindOrConfig, String const& relativePath = "") const;
private:
    [[nodiscard]] std::expected<std::reference_wrapper<std::shared_ptr<ParticleConfig> const>,
                                StarException>
    find_config_(String const& kind) const;

    Root& root_;
    StringMap<std::shared_ptr<ParticleConfig>> configs_;
};

}  // namespace Star

export module star.particle_database;

export namespace Star {
using ::Star::Particle;
using ::Star::ParticleVariantCreator;
using ::Star::ParticleConfig;
using ::Star::ParticleDatabase;
}  // namespace Star
