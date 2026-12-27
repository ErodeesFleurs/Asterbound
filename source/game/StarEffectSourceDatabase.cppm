module;
import star.format;
import std;
import star.resource_graph;
import star.string;
import star.list;
import star.json;

import star.vector;

namespace Star {
class Root;

struct AssetOrigin;
class AudioInstance;
struct Particle;

class EffectSource {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
    friend class EffectEmitter;
public:
    EffectSource(ConstructionKey, Root& root, Json definition, bool loops, float duration,
                 float variance, float timer, String spawnLocation);
    [[nodiscard]] static std::expected<std::unique_ptr<EffectSource>, StarException>
    create(Root& root, String const& suggestedSpawnLocation, Json definition);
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
    stage_config_(std::size_t stage) const;
    [[nodiscard]] std::expected<std::span<String const>, StarException>
    select_particles_(std::size_t stage, std::optional<std::size_t>& selection, bool emitting);
    [[nodiscard]] std::expected<void, StarException>
    prepare_sounds_(Stages const& stages, SoundBatch& batch, Vec2F offset);
    Stages take_stages_();
    void finish_stages_(Stages const& stages);
    void stop_main_sounds_();

    Root& root_;
    Json const config_;
    std::shared_ptr<AssetOrigin const> referrer_;
    bool loops_;
    float loopDuration_;
    float durationVariance_;
    String effectSpawnLocation_;

    Stages stages_{true, false, false};  // start, loop, stop
    float timer_;
    bool expired_ = false;
    bool stop_ = false;

    List<std::shared_ptr<AudioInstance>> mainSounds_;
    // Options borrow from the owned definition or the shared empty default.
    std::array<ParticleChoices, 3> particleChoices_;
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
    explicit EffectSourceDatabase(ConstructionKey, Root& root) : root_(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<EffectSourceDatabase>, StarException>
    create(ResourceInputs<EffectSourceDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::unique_ptr<EffectSource>, StarException>
    create_source(String const& kind, String const& suggestedSpawnLocation) const;
private:
    [[nodiscard]] static std::expected<CanonicalKind, StarException>
    canonical_kind_(String const& kind);
    [[nodiscard]] std::expected<std::unique_ptr<EffectSource>, StarException>
    create_source_(CanonicalKind const& key, String const& spelling,
                   String const& suggestedSpawnLocation) const;

    struct SourceConfig {
        Json config;
        std::shared_ptr<AssetOrigin const> origin;
    };
    Root& root_;
    StringMap<SourceConfig> sourceConfigs_;
};

enum class EffectEntryPolicy { Strict, SkipInvalid };

[[nodiscard]] std::expected<List<Particle>, StarException>
particles_from_definition(Root& root, Json const& config, Vec2F const& position = Vec2F(),
                          EffectEntryPolicy policy = EffectEntryPolicy::Strict);
[[nodiscard]] std::expected<List<std::shared_ptr<AudioInstance>>, StarException>
sounds_from_definition(Root& root, Json const& config, Vec2F const& position = Vec2F(),
                       EffectEntryPolicy policy = EffectEntryPolicy::Strict);

}  // namespace Star

export module star.effect_source_database;

export namespace Star {
using ::Star::AudioInstance;
using ::Star::Particle;
using ::Star::EffectSource;
using ::Star::EffectSourceDatabase;
using ::Star::EffectEntryPolicy;
using ::Star::particles_from_definition;
using ::Star::sounds_from_definition;
}  // namespace Star
