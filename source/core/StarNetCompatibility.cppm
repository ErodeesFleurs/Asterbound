module;
import std;
import star.hash;
import star.version;

namespace Star {

inline constexpr VersionNumber OPEN_PROTOCOL_VERSION = 21;
inline constexpr char STATUS_EFFECT_NAMES_CAPABILITY[] = "asterboundStatusEffectNames";
inline constexpr char SUB_WORLD_RETIREMENT_CAPABILITY[] = "asterboundSubWorldRetirement";
// Inbound framing only; it must not partition the world's replicated entity cache.
inline constexpr char MAIN_WORLD_BATCH_CAPABILITY[] = "asterboundMainWorldBatch";

inline constexpr VersionNumber ANY_VERSION = 0xFFFFFFFF;
inline constexpr VersionNumber LEGACY_VERSION = 0;

class NetCompatibilityRules {
public:
    constexpr NetCompatibilityRules() = default;
    NetCompatibilityRules(std::uint64_t, bool = false) = delete;
    constexpr NetCompatibilityRules(VersionNumber version, bool admin = false)
        : version_(version),
          admin_(admin) {}

    // Clamp only handshake offers. Explicit codec rules (including ANY_VERSION)
    // and versioned recordings must retain their original version.
    static constexpr VersionNumber select_version(VersionNumber offered) {
        return std::min(offered, OPEN_PROTOCOL_VERSION);
    }
    constexpr VersionNumber version() const {
        return version_;
    }
    constexpr bool is_admin() const {
        return admin_;
    }
    constexpr bool is_legacy() const {
        return version_ == LEGACY_VERSION;
    }
    constexpr bool supports_tile_replacement() const {
        return version_ >= 4;
    }
    constexpr bool supports_tile_replacement_damage() const {
        return version_ >= 7;
    }
    constexpr bool supports_effect_animator_back() const {
        return version_ >= 19;
    }
    constexpr bool supports_world_permissions() const {
        return version_ >= 20;
    }
    constexpr bool supports_status_effect_names() const {
        return statusEffectNames_;
    }
    constexpr bool supports_sub_world_retirement() const {
        return subWorldRetirement_;
    }

    constexpr NetCompatibilityRules with_status_effect_names(bool enabled) const {
        auto rules = *this;
        rules.statusEffectNames_ = enabled && !is_legacy();
        return rules;
    }

    constexpr NetCompatibilityRules with_sub_world_retirement(bool enabled) const {
        auto rules = *this;
        rules.subWorldRetirement_ = enabled && version_ >= 16;
        return rules;
    }

    bool operator==(NetCompatibilityRules const&) const = default;
private:
    VersionNumber version_ = OPEN_PROTOCOL_VERSION;
    bool admin_ = false;
    bool subWorldRetirement_ = false;
    bool statusEffectNames_ = false;
};

template <>
struct ValueHash<NetCompatibilityRules> {
    std::size_t operator()(NetCompatibilityRules const& rules) const {
        return (static_cast<std::size_t>(rules.version()) << 3) |
               (static_cast<std::size_t>(rules.is_admin()) << 2) |
               (static_cast<std::size_t>(rules.supports_status_effect_names()) << 1) |
               rules.supports_sub_world_retirement();
    }
};

}  // namespace Star

export module star.net_compatibility;

export namespace Star {
template <>
struct ValueHash<NetCompatibilityRules>;
}

export namespace Star {
using ::Star::OPEN_PROTOCOL_VERSION;
using ::Star::STATUS_EFFECT_NAMES_CAPABILITY;
using ::Star::SUB_WORLD_RETIREMENT_CAPABILITY;
using ::Star::MAIN_WORLD_BATCH_CAPABILITY;
using ::Star::ANY_VERSION;
using ::Star::LEGACY_VERSION;
using ::Star::NetCompatibilityRules;
using ::Star::ValueHash;
}  // namespace Star
