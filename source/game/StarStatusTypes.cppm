module;

import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.data_stream;
import star.id_map;

namespace Star {

struct StatusExceptionTag {
    static constexpr std::string_view name() {
        return "StatusException";
    }
};
using StatusException = StarError<StatusExceptionTag, StarException>;

// Multipliers act exactly the way you'd expect: 0.0 is a 100% reduction of the
// base stat, while 2.0 is a 100% increase. Since these are *base* multipliers
// they do not interact with each other, thus stacking a 0.0 and a 2.0 leaves
// the stat unmodified
struct StatBaseMultiplier {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, StatBaseMultiplier& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, StatBaseMultiplier const& value);
    String stat_name;
    float base_multiplier;

    bool operator==(StatBaseMultiplier const&) const = default;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatBaseMultiplier& base_multiplier);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatBaseMultiplier const& base_multiplier);

struct StatValueModifier {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, StatValueModifier& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, StatValueModifier const& value);
    String stat_name;
    float value;

    bool operator==(StatValueModifier const&) const = default;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatValueModifier& value_modifier);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatValueModifier const& value_modifier);

// Unlike base multipliers, these all stack multiplicatively with the final
// stat value (including all base and value modifiers) such that an effective
// multiplier of 0.0 will ALWAYS reduce the stat to 0 regardless of other
// effects
struct StatEffectiveMultiplier {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, StatEffectiveMultiplier& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, StatEffectiveMultiplier const& value);
    String stat_name;
    float effective_multiplier;

    bool operator==(StatEffectiveMultiplier const&) const = default;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, StatEffectiveMultiplier& effective_multiplier);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, StatEffectiveMultiplier const& effective_multiplier);

using StatModifier =
    std::variant<std::monostate, StatValueModifier, StatBaseMultiplier, StatEffectiveMultiplier>;

[[nodiscard]] std::expected<StatModifier, StarException> json_to_stat_modifier(Json const& config);
[[nodiscard]] std::expected<Json, StarException>
json_from_stat_modifier(StatModifier const& modifier);

using StatModifierGroupId = std::uint32_t;
using StatModifierGroupMap = IdMap<StatModifierGroupId, List<StatModifier>>;

// Unique stat effects are identified uniquely by name.
using UniqueStatusEffect = String;

// Second element here is *percentage* of duration remaining, based on the
// highest duration that the effect has had
using ActiveUniqueStatusEffectSummary = List<std::pair<UniqueStatusEffect, std::optional<float>>>;

// Persistent status effects can either be a modifier effect or unique effect
using PersistentStatusEffect = std::variant<std::monostate, StatModifier, UniqueStatusEffect>;

// Reads either a name of a unique stat effect or a stat modifier object
[[nodiscard]] std::expected<PersistentStatusEffect, StarException>
json_to_persistent_status_effect(Json const& config);
[[nodiscard]] std::expected<Json, StarException>
json_from_persistent_status_effect(PersistentStatusEffect const& effect);

// Ephemeral effects are always unique effects and either use the default
// duration in their config or optionally the default
struct EphemeralStatusEffect {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, EphemeralStatusEffect& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, EphemeralStatusEffect const& value);
    UniqueStatusEffect unique_effect;
    std::optional<float> duration;

    bool operator==(EphemeralStatusEffect const&) const = default;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, EphemeralStatusEffect& ephemeral_status_effect);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, EphemeralStatusEffect const& ephemeral_status_effect);

// Reads either a name of a unique stat effect or an object containing the
// type name and optionally the duration.
[[nodiscard]] std::expected<EphemeralStatusEffect, StarException>
json_to_ephemeral_status_effect(Json const& config);
Json json_from_ephemeral_status_effect(EphemeralStatusEffect const& effect);

}  // namespace Star

export module star.status_types;

export namespace Star {
using ::Star::StatusExceptionTag;
using ::Star::StatusException;
using ::Star::StatBaseMultiplier;
using ::Star::StatValueModifier;
using ::Star::StatEffectiveMultiplier;
using ::Star::StatModifier;
using ::Star::json_to_stat_modifier;
using ::Star::json_from_stat_modifier;
using ::Star::StatModifierGroupId;
using ::Star::StatModifierGroupMap;
using ::Star::UniqueStatusEffect;
using ::Star::ActiveUniqueStatusEffectSummary;
using ::Star::PersistentStatusEffect;
using ::Star::json_to_persistent_status_effect;
using ::Star::json_from_persistent_status_effect;
using ::Star::EphemeralStatusEffect;
using ::Star::json_to_ephemeral_status_effect;
using ::Star::json_from_ephemeral_status_effect;
}  // namespace Star
