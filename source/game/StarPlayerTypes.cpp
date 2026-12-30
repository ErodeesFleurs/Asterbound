import star.format;
import std;
import star.string;
import star.json;
import star.json_extra;
import star.json_schema;
import star.bi_map;
import star.item_database;
import star.player_types;
import star.data_stream;
import star.data_stream_extra;

import star.algorithm;
namespace Star {

std::expected<std::optional<DeathDropPolicy::ItemTypes>, StarException>
DeathDropPolicy::selected_types() const {
    if (std::holds_alternative<ItemTypes>(selection_))
        return std::optional{std::get<ItemTypes>(selection_)};
    if (std::holds_alternative<StarException>(selection_))
        return std::unexpected(std::get<StarException>(selection_));
    return std::nullopt;
}

std::expected<PlayerModeConfig, StarException> PlayerModeConfig::create(Json const& config) {
    if (config.is_null())
        return PlayerModeConfig{};
    PlayerModeConfig result;
    using namespace json_fields;
    constexpr auto MODE =
        json_read_schema(read_defaulted("hunger", &PlayerModeConfig::hunger, true),
                         read_defaulted("allowBeamUpUnderground",
                                        &PlayerModeConfig::allowBeamUpUnderground, false),
                         read_defaulted("reviveCostPercentile",
                                        &PlayerModeConfig::reviveCostPercentile, 0.0f));
    if (auto parsed = MODE.read_into(config, result); !parsed)
        return std::unexpected(std::move(parsed.error()));
    auto dropTypes = config.find("deathDropItemTypes");
    if (!dropTypes)
        return std::unexpected(std::move(dropTypes.error()));
    if (*dropTypes) {
        auto const& value = (*dropTypes)->get();
        if (value.is_type(Json::Type::Array)) {
            auto entries = value.iterate_array();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            DeathDropPolicy::ItemTypes types;
            std::optional<StarException> typeError;
            for (auto const& entry : *entries) {
                auto name = entry.string_ptr();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                // Array shape errors belong to configuration loading. A rejected
                // ItemType name is reported only when death drops are enabled.
                if (!typeError) {
                    auto type = enum_value<ITEM_TYPE_NAMES>(**name);
                    if (type)
                        types.types_.set(static_cast<std::size_t>(*type));
                    else
                        typeError.emplace(std::move(type.error()));
                }
            }
            if (typeError)
                result.deathDropPolicy.selection_ = std::move(*typeError);
            else
                result.deathDropPolicy.selection_ = types;
        } else {
            auto name = value.string_ptr();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (**name == "all")
                result.deathDropPolicy.selection_ = DeathDropPolicy::All{};
        }
    }
    auto permadeath = config.get<bool>("permadeath", false);
    if (!permadeath)
        return std::unexpected(std::move(permadeath.error()));
    result.permadeath = *permadeath;
    return result;
}

static std::expected<unsigned, StarException> ship_unsigned(Json const& value, std::string_view key) {
    auto integer = value.exact_int();
    if (!integer || !std::in_range<unsigned>(*integer))
        return std::unexpected(
            JsonException::format("{} must be a nonnegative integer representable as unsigned",
                                  key));
    return static_cast<unsigned>(*integer);
}

static std::expected<std::optional<unsigned>, StarException> opt_ship_unsigned(Json const& config,
                                                                               std::string_view key) {
    auto entry = config.find(key);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (!*entry || (*entry)->get().is_null())
        return std::nullopt;

    return ship_unsigned((*entry)->get(), key);
}

static std::expected<bool, StarException> add_ship_capabilities(StringSet& target,
                                                                Json const& value) {
    auto capabilities = value.array_ptr();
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

namespace {
constexpr auto SHIP_UPGRADES = [] {
    using namespace json_fields;
    constexpr auto NUMBER = [](std::string_view key, unsigned ShipUpgrades::* member) {
        return defaulted(key, member, 0u,
                         converted([key](Json const& value) { return ship_unsigned(value, key); },
                                   [](unsigned value) { return Json(value); }));
    };
    constexpr auto CAPABILITIES = converted(
        [](Json const& value) -> std::expected<StringSet, StarException> {
            StringSet result;
            if (auto added = add_ship_capabilities(result, value); !added)
                return std::unexpected(std::move(added.error()));
            return result;
        },
        [](StringSet const& values) {
            JsonArray output;
            output.reserve(values.size());
            for (auto const& value : values)
                output.push_back(value);
            return Json(std::move(output));
        });
    return json_schema(NUMBER("shipLevel", &ShipUpgrades::shipLevel),
                       NUMBER("maxFuel", &ShipUpgrades::maxFuel),
                       NUMBER("crewSize", &ShipUpgrades::crewSize),
                       defaulted("fuelEfficiency", &ShipUpgrades::fuelEfficiency, 1.0f),
                       defaulted("shipSpeed", &ShipUpgrades::shipSpeed, 0.0f),
                       if_present("capabilities", &ShipUpgrades::capabilities, CAPABILITIES));
}();
}  // namespace

std::expected<ShipUpgrades, StarException> ShipUpgrades::create(Json const& config) {
    ShipUpgrades result;
    if (!config.is_null()) {
        if (auto read = SHIP_UPGRADES.read_into(config, result); !read)
            return std::unexpected(std::move(read.error()));
    }
    return result;
}

Json ShipUpgrades::to_json() const {
    return SHIP_UPGRADES.encode_infallible(*this);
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
    auto efficiency = upgrades.opt<float>("fuelEfficiency");
    if (!efficiency)
        return std::unexpected(std::move(efficiency.error()));
    auto speed = upgrades.opt<float>("shipSpeed");
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    auto entry = upgrades.find("capabilities");
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    bool added = false;
    if (*entry) {
        auto change = add_ship_capabilities(capabilities, (*entry)->get());
        if (!change)
            return change;
        added = *change;
    }

    auto nextLevel = std::max(shipLevel, level->value_or(shipLevel));
    auto nextFuel = fuel->value_or(maxFuel);
    auto nextCrew = std::max(crewSize, crew->value_or(crewSize));
    bool changed = added || nextLevel != shipLevel || nextFuel != maxFuel ||
                   nextCrew != crewSize || (*efficiency && **efficiency != fuelEfficiency) ||
                   (*speed && **speed != shipSpeed);
    if (changed) {
        shipLevel = nextLevel;
        maxFuel = nextFuel;
        crewSize = nextCrew;
        fuelEfficiency = efficiency->value_or(fuelEfficiency);
        shipSpeed = speed->value_or(shipSpeed);
    }
    return changed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ShipUpgrades& upgrades) {
    ShipUpgrades decoded;
    auto result = ds >> decoded.shipLevel >> decoded.maxFuel >> decoded.crewSize >>
                  decoded.fuelEfficiency >> decoded.shipSpeed >> decoded.capabilities;
    if (result)
        upgrades = std::move(decoded);
    return result;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ShipUpgrades const& upgrades) {
    return ds << upgrades.shipLevel << upgrades.maxFuel << upgrades.crewSize
              << upgrades.fuelEfficiency << upgrades.shipSpeed << upgrades.capabilities;
}

}  // namespace Star
