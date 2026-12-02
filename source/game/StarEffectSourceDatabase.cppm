module;
import star.format;
import std;
import star.string;
import star.list;
import star.json;

import star.vector;

namespace Star {
class Root;

class AudioInstance;
struct Particle;

class EffectSource {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    friend class EffectEmitter;
public:
    EffectSource(ConstructionKey, Root& root, Json definition, bool loops, float duration,
                 float variance, float timer, String spawn_location);
    [[nodiscard]] static std::expected<std::unique_ptr<EffectSource>, StarException>
    create(Root& root, String const& suggested_spawn_location, Json definition);
    ~EffectSource();
    void tick(float dt);
    bool expired() const;
    void stop();
    [[nodiscard]] std::expected<List<String>, StarException> particles();
    bool has_pending_events() const;
    // Acknowledge the current tick's particle/audio stages after collection.
    void finish_event_collection();
    String const& effect_spawn_location() const;
private:
    struct ParticleChoices {
        std::optional<std::reference_wrapper<JsonArray const>> options;
        std::unique_ptr<std::optional<StringList>[]> decoded;
    };
    // A collection owns its stage snapshot; later simulation ticks can queue the next one.
    using Stages = std::array<bool, 3>;
    struct SoundBatch {
        List<std::shared_ptr<AudioInstance>> sounds;
        // Own the selected scalar or array across retries, independent of the stage borrow.
        Json selection;
        std::size_t stage = 0;
        std::size_t entry = 0;
    };
    [[nodiscard]] std::expected<std::reference_wrapper<Json const>, StarException>
    stage_config(std::size_t stage) const;
    [[nodiscard]] std::expected<std::span<String const>, StarException>
    select_particles(std::size_t stage, std::optional<std::size_t>& selection);
    [[nodiscard]] std::expected<void, StarException>
    prepare_sounds(Stages const& stages, SoundBatch& batch, Vec2F offset);
    Stages take_stages();
    void finish_stages(Stages const& stages);
    void stop_main_sounds();

    Root& m_root;
    Json const m_config;
    bool m_loops;
    float m_loop_duration;
    float m_duration_variance;
    String m_effect_spawn_location;

    Stages m_stages{true, false, false};  // start, loop, stop
    float m_timer;
    bool m_expired = false;
    bool m_stop = false;

    List<std::shared_ptr<AudioInstance>> m_main_sounds;
    // Options borrow from the owned definition or the shared empty default.
    std::array<ParticleChoices, 3> m_particle_choices;
};

class EffectSourceDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    struct CanonicalKind {
        String value;
        auto operator<=>(CanonicalKind const&) const = default;
    };
    friend class EffectEmitter;
public:
    explicit EffectSourceDatabase(ConstructionKey, Root& root) : m_root(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<EffectSourceDatabase>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<std::unique_ptr<EffectSource>, StarException>
    create_source(String const& kind, String const& suggested_spawn_location) const;
private:
    [[nodiscard]] static std::expected<CanonicalKind, StarException>
    canonical_kind(String const& kind);
    [[nodiscard]] std::expected<std::unique_ptr<EffectSource>, StarException>
    create_source(CanonicalKind const& key, String const& spelling,
                  String const& suggested_spawn_location) const;

    Root& m_root;
    StringMap<Json> m_source_configs;
};

[[nodiscard]] std::expected<List<Particle>, StarException>
particles_from_definition(Root& root, Json const& config, Vec2F const& position = Vec2F());
[[nodiscard]] std::expected<List<std::shared_ptr<AudioInstance>>, StarException>
sounds_from_definition(Root& root, Json const& config, Vec2F const& position = Vec2F());

}  // namespace Star

export module star.effect_source_database;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::Particle;
using ::Star::EffectSource;
using ::Star::EffectSourceDatabase;
using ::Star::particles_from_definition;
using ::Star::sounds_from_definition;
}  // namespace Star
