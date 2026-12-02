import star.format;
import std;
import star.string;
import star.json;
import star.json_extra;
import star.bi_map;
import star.item_database;
import star.player_types;
import star.data_stream;
import star.data_stream_extra;

import star.algorithm;
namespace Star {

std::expected<std::optional<DeathDropPolicy::ItemTypes>, StarException>
DeathDropPolicy::selected_types() const {
    if (std::holds_alternative<ItemTypes>(m_selection))
        return std::optional{std::get<ItemTypes>(m_selection)};
    if (std::holds_alternative<StarException>(m_selection))
        return std::unexpected(std::get<StarException>(m_selection));
    return std::nullopt;
}

std::expected<PlayerModeConfig, StarException> PlayerModeConfig::create(Json const& config) {
    if (config.is_null())
        return PlayerModeConfig{};
    PlayerModeConfig result;
    auto hunger = config.get_bool("hunger", true);
    if (!hunger)
        return std::unexpected(std::move(hunger.error()));
    result.hunger = *hunger;
    auto beam = config.get_bool("allowBeamUpUnderground", false);
    if (!beam)
        return std::unexpected(std::move(beam.error()));
    result.allow_beam_up_underground = *beam;
    auto cost = config.get_float("reviveCostPercentile", 0.0f);
    if (!cost)
        return std::unexpected(std::move(cost.error()));
    result.revive_cost_percentile = *cost;
    auto drop_types = config.find("deathDropItemTypes");
    if (!drop_types)
        return std::unexpected(std::move(drop_types.error()));
    if (*drop_types) {
        auto const& value = (*drop_types)->get();
        if (value.is_type(Json::Type::Array)) {
            auto entries = value.iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            DeathDropPolicy::ItemTypes types;
            std::optional<StarException> type_error;
            for (auto const& entry : *entries) {
                auto name = entry.string_ptr();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                // Array shape errors belong to configuration loading. A rejected
                // ItemType name is reported only when death drops are enabled.
                if (!type_error) {
                    auto type = enum_value<item_type_names>(**name);
                    if (type)
                        types.m_types.set(static_cast<std::size_t>(*type));
                    else
                        type_error.emplace(std::move(type.error()));
                }
            }
            if (type_error)
                result.death_drop_policy.m_selection = std::move(*type_error);
            else
                result.death_drop_policy.m_selection = types;
        } else {
            auto name = value.string_ptr();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (**name == "all")
                result.death_drop_policy.m_selection = DeathDropPolicy::All{};
        }
    }
    auto permadeath = config.get_bool("permadeath", false);
    if (!permadeath)
        return std::unexpected(std::move(permadeath.error()));
    result.permadeath = *permadeath;
    return result;
}

static std::expected<std::optional<unsigned>, StarException> opt_ship_unsigned(Json const& config,
                                                                               String const& key) {
    auto entry = config.find(key);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (!*entry || (*entry)->get().is_null())
        return std::nullopt;

    auto integer = (*entry)->get().exact_int();
    if (!integer || !std::in_range<unsigned>(*integer))
        return std::unexpected(
            JsonException::format("{} must be a nonnegative integer representable as unsigned",
                                  key));
    return static_cast<unsigned>(*integer);
}

static std::expected<bool, StarException> add_ship_capabilities(StringSet& target,
                                                                Json const& config) {
    auto entry = config.find("capabilities");
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (!*entry)
        return false;

    auto capabilities = (*entry)->get().array_ptr();
    if (!capabilities)
        return std::unexpected(std::move(capabilities.error()));

    // Validate the entire array before mutating the target. The second pass
    // borrows each key; flat-set insertion only copies a key if it is new.
    for (auto const& capability : **capabilities) {
        if (!capability.is_type(Json::Type::String))
            return std::unexpected(capability.string_ptr().error());
    }
    bool changed = false;
    for (auto const& capability : **capabilities)
        changed |= target.insert(**capability.string_ptr()).second;
    return changed;
}

std::expected<ShipUpgrades, StarException> ShipUpgrades::create(Json const& config) {
    if (config.is_null())
        return ShipUpgrades();
    ShipUpgrades result;
    auto level = opt_ship_unsigned(config, "shipLevel");
    if (!level)
        return std::unexpected(std::move(level.error()));
    result.ship_level = level->value_or(result.ship_level);
    auto fuel = opt_ship_unsigned(config, "maxFuel");
    if (!fuel)
        return std::unexpected(std::move(fuel.error()));
    result.max_fuel = fuel->value_or(result.max_fuel);
    auto crew = opt_ship_unsigned(config, "crewSize");
    if (!crew)
        return std::unexpected(std::move(crew.error()));
    result.crew_size = crew->value_or(result.crew_size);
    auto efficiency = config.get_float("fuelEfficiency", 1.0f);
    if (!efficiency)
        return std::unexpected(std::move(efficiency.error()));
    result.fuel_efficiency = *efficiency;
    auto speed = config.get_float("shipSpeed", 0.0f);
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    result.ship_speed = *speed;
    if (auto added = add_ship_capabilities(result.capabilities, config); !added)
        return std::unexpected(std::move(added.error()));
    return result;
}

Json ShipUpgrades::to_json() const {
    JsonArray capabilities_json;
    capabilities_json.reserve(capabilities.size());
    for (auto const& capability : capabilities)
        capabilities_json.push_back(capability);
    return JsonObject{{"shipLevel", ship_level}, {"maxFuel", max_fuel},
                      {"crewSize", crew_size},   {"fuelEfficiency", fuel_efficiency},
                      {"shipSpeed", ship_speed}, {"capabilities", std::move(capabilities_json)}};
}

std::expected<bool, StarException> ShipUpgrades::apply(Json const& upgrades) {
    auto level = opt_ship_unsigned(upgrades, "shipLevel");
    if (!level)
        return std::unexpected(std::move(level.error()));
    auto fuel = opt_ship_unsigned(upgrades, "maxFuel");
    if (!fuel)
        return std::unexpected(std::move(fuel.error()));
    auto crew = opt_ship_unsigned(upgrades, "crewSize");
    if (!crew)
        return std::unexpected(std::move(crew.error()));
    auto efficiency = upgrades.opt_float("fuelEfficiency");
    if (!efficiency)
        return std::unexpected(std::move(efficiency.error()));
    auto speed = upgrades.opt_float("shipSpeed");
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    auto added = add_ship_capabilities(capabilities, upgrades);
    if (!added)
        return std::unexpected(std::move(added.error()));

    auto next_level = std::max(ship_level, level->value_or(ship_level));
    auto next_fuel = fuel->value_or(max_fuel);
    auto next_crew = std::max(crew_size, crew->value_or(crew_size));
    bool changed = *added || next_level != ship_level || next_fuel != max_fuel ||
                   next_crew != crew_size || (*efficiency && **efficiency != fuel_efficiency) ||
                   (*speed && **speed != ship_speed);
    if (changed) {
        ship_level = next_level;
        max_fuel = next_fuel;
        crew_size = next_crew;
        fuel_efficiency = efficiency->value_or(fuel_efficiency);
        ship_speed = speed->value_or(ship_speed);
    }
    return changed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ShipUpgrades& upgrades) {
    ShipUpgrades decoded;
    auto result = ds >> decoded.ship_level >> decoded.max_fuel >> decoded.crew_size >>
                  decoded.fuel_efficiency >> decoded.ship_speed >> decoded.capabilities;
    if (result)
        upgrades = std::move(decoded);
    return result;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ShipUpgrades const& upgrades) {
    return ds << upgrades.ship_level << upgrades.max_fuel << upgrades.crew_size
              << upgrades.fuel_efficiency << upgrades.ship_speed << upgrades.capabilities;
}

}  // namespace Star
