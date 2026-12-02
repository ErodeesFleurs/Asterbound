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
inline constexpr auto player_mode_names = sorted_enum_names(
    std::to_array<std::pair<PlayerMode, std::string_view>>({{PlayerMode::Casual, "casual"},
                                                            {PlayerMode::Survival, "survival"},
                                                            {PlayerMode::Hardcore, "hardcore"}}));

enum class PlayerBusyState { None, Chatting, Menu };
inline constexpr auto player_busy_state_names =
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
            return index < type_count && m_types[index];
        }
    private:
        friend struct PlayerModeConfig;
        static constexpr auto type_count =
            static_cast<std::size_t>(item_type_names.back().first) + 1;
        std::bitset<type_count> m_types;
    };

    bool drops_all() const {
        return std::holds_alternative<All>(m_selection);
    }
    [[nodiscard]] std::expected<std::optional<ItemTypes>, StarException> selected_types() const;
private:
    friend struct PlayerModeConfig;
    struct All {};
    std::variant<std::monostate, All, ItemTypes, StarException> m_selection;
};

struct PlayerModeConfig {
    explicit PlayerModeConfig() = default;
    [[nodiscard]] static std::expected<PlayerModeConfig, StarException> create(Json const& config);

    bool hunger = true;
    bool allow_beam_up_underground = false;
    float revive_cost_percentile = 0.0f;
    DeathDropPolicy death_drop_policy;
    bool permadeath = false;
};

struct ShipUpgrades {
    explicit ShipUpgrades() = default;
    [[nodiscard]] static std::expected<ShipUpgrades, StarException> create(Json const& config);
    Json to_json() const;

    // Invalid patches leave all fields untouched; successful patches report whether the value changed.
    [[nodiscard]] std::expected<bool, StarException> apply(Json const& upgrades);

    bool operator==(ShipUpgrades const&) const = default;

    unsigned ship_level = 0;
    unsigned max_fuel = 0;
    unsigned crew_size = 0;
    float fuel_efficiency = 1.0f;
    float ship_speed = 0;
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
using ::Star::player_mode_names;
using ::Star::PlayerBusyState;
using ::Star::player_busy_state_names;
using ::Star::PlayerWarpRequest;
using ::Star::DeathDropPolicy;
using ::Star::PlayerModeConfig;
using ::Star::ShipUpgrades;
using ::Star::operator>>;
using ::Star::operator<<;
}  // namespace Star
