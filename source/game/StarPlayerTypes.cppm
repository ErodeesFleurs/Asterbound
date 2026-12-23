module;
import star.format;

import std;
import star.string;
import star.data_stream;
import star.json;
import star.bi_map;
import star.item_database;

namespace Star {

enum class PlayerMode { Casual, Survival, Hardcore };
inline constexpr auto PLAYER_MODE_NAMES = sorted_enum_names(
    std::to_array<std::pair<PlayerMode, std::string_view>>({{PlayerMode::Casual, "casual"},
                                                            {PlayerMode::Survival, "survival"},
                                                            {PlayerMode::Hardcore, "hardcore"}}));

enum class PlayerBusyState : std::uint8_t { None = 0, Chatting = 1, Menu = 2 };
inline constexpr auto PLAYER_BUSY_STATE_NAMES =
    sorted_enum_names(std::to_array<std::pair<PlayerBusyState, std::string_view>>(
        {{PlayerBusyState::None, "none"},
         {PlayerBusyState::Chatting, "chatting"},
         {PlayerBusyState::Menu, "menu"}}));

struct PlayerWarpRequest {
    String action;
    std::optional<String> animation;
    bool deploy;
};

class DeathDropPolicy {
public:
    class ItemTypes {
    public:
        bool contains(ItemType type) const {
            auto index = static_cast<std::size_t>(type);
            return index < TYPE_COUNT && types_[index];
        }
    private:
        friend struct PlayerModeConfig;
        static constexpr auto TYPE_COUNT =
            static_cast<std::size_t>(ITEM_TYPE_NAMES.back().first) + 1;
        std::bitset<TYPE_COUNT> types_;
    };

    bool drops_all() const {
        return std::holds_alternative<All>(selection_);
    }
    [[nodiscard]] std::expected<std::optional<ItemTypes>, StarException> selected_types() const;
private:
    friend struct PlayerModeConfig;
    struct All {};
    std::variant<std::monostate, All, ItemTypes, StarException> selection_;
};

struct PlayerModeConfig {
    explicit PlayerModeConfig() = default;
    [[nodiscard]] static std::expected<PlayerModeConfig, StarException> create(Json const& config);

    bool hunger = true;
    bool allowBeamUpUnderground = false;
    float reviveCostPercentile = 0.0f;
    DeathDropPolicy deathDropPolicy;
    bool permadeath = false;
};

struct ShipUpgrades {
    explicit ShipUpgrades() = default;
    [[nodiscard]] static std::expected<ShipUpgrades, StarException> create(Json const& config);
    Json to_json() const;

    // Invalid patches leave all fields untouched; successful patches report whether the value changed.
    [[nodiscard]] std::expected<bool, StarException> apply(Json const& upgrades);

    bool operator==(ShipUpgrades const&) const = default;

    unsigned shipLevel = 0;
    unsigned maxFuel = 0;
    unsigned crewSize = 0;
    float fuelEfficiency = 1.0f;
    float shipSpeed = 0;
    StringSet capabilities;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ShipUpgrades& upgrades);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ShipUpgrades const& upgrades);

}  // namespace Star

export module star.player_types;

export namespace Star {
using ::Star::PlayerMode;
using ::Star::PLAYER_MODE_NAMES;
using ::Star::PlayerBusyState;
using ::Star::PLAYER_BUSY_STATE_NAMES;
using ::Star::PlayerWarpRequest;
using ::Star::DeathDropPolicy;
using ::Star::PlayerModeConfig;
using ::Star::ShipUpgrades;
using ::Star::operator>>;
using ::Star::operator<<;
}  // namespace Star
