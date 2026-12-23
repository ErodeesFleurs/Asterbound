module;

import std;
import star.string;
import star.map;
import star.format;
import star.json;
import star.status_types;

namespace Star {

class Assets;
struct AssetOrigin;

struct StatusEffectDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "StatusEffectDatabaseException";
    }
};
using StatusEffectDatabaseException = StarError<StatusEffectDatabaseExceptionTag, StarException>;

// Named, unique, unstackable scripted effects.
struct UniqueStatusEffectConfig {
    String name;
    std::optional<String> blockingStat;
    Json effectConfig;
    float defaultDuration;
    StringList scripts;
    unsigned scriptDelta;
    bool includeBack = false;
    std::optional<String> animationConfig;

    String label;
    String description;
    std::optional<String> icon;
    std::shared_ptr<AssetOrigin const> origin;

    JsonObject to_json() const;
};

class StatusEffectDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit StatusEffectDatabase(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<StatusEffectDatabase>, StarException>
    create(Assets const& assets);

    // Definitions are immutable and borrowed for this database generation.
    [[nodiscard]] std::optional<std::reference_wrapper<UniqueStatusEffectConfig const>>
    find_unique_effect(UniqueStatusEffect const& effect) const&;
    [[nodiscard]] std::expected<std::reference_wrapper<UniqueStatusEffectConfig const>,
                                StarException>
    unique_effect_config(UniqueStatusEffect const& effect) const&;
private:
    [[nodiscard]] std::expected<void, StarException> register_file_(Assets const& assets,
                                                                    String const& path);
    HashMap<UniqueStatusEffect, UniqueStatusEffectConfig> uniqueEffects_;
};

}  // namespace Star

export module star.status_effect_database;

export namespace Star {
using ::Star::StatusEffectDatabaseExceptionTag;
using ::Star::StatusEffectDatabaseException;
using ::Star::StatusEffectDatabase;
using ::Star::UniqueStatusEffectConfig;
}  // namespace Star
