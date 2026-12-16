import star.json;
import star.json_extra;
import star.bi_map;
import star.format;
import star.logging;
import std;
import star.string;
import star.map;

import star.root;
import star.tech_database;
import star.player_tech;

namespace Star {

std::expected<PlayerTech, StarException> PlayerTech::create(Root& root, Json const& json) {
    auto available = json.get("availableTechs").and_then(json_to_string_set);
    if (!available)
        return std::unexpected(std::move(available.error()));
    auto enabled = json.get("enabledTechs").and_then(json_to_string_set);
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));

    PlayerTech result;
    result.availableTechs_ = std::move(*available);
    result.enabledTechs_ = std::move(*enabled);
    auto equipped =
        json.get("equippedTechs").and_then([](Json const& value) { return value.object_ptr(); });
    if (equipped && (*equipped)->empty())
        return result;

    auto database = root.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    // Keep the catalogue error ahead of a malformed equipped section.
    if (!equipped)
        return std::unexpected(std::move(equipped.error()));
    for (auto const& [slot, value] : **equipped) {
        auto name = value.string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        if ((*database)->find_tech(**name)) {
            auto type = enum_value<TECH_TYPE_NAMES>(slot);
            if (!type)
                return std::unexpected(std::move(type.error()));
            result.equippedTechs_[*type] = **name;
        } else if (auto logged = root.logger().warn("Unequipping unknown tech '{}' from slot '{}'",
                                                    **name, slot);
                   !logged) {
            return std::unexpected(std::move(logged.error()));
        }
    }
    return result;
}

std::expected<Json, StarException> PlayerTech::to_json() const {
    JsonObject equipped;
    for (auto const& [type, name] : equippedTechs_) {
        auto slot = enum_name<TECH_TYPE_NAMES>(type);
        if (!slot)
            return std::unexpected(std::move(slot.error()));
        equipped[String(*slot)] = name;
    }
    return JsonObject{{"availableTechs", json_from_string_set(availableTechs_)},
                      {"enabledTechs", json_from_string_set(enabledTechs_)},
                      {"equippedTechs", std::move(equipped)}};
}

void PlayerTech::make_available(String const& techName) {
    availableTechs_.add(techName);
}

void PlayerTech::make_unavailable(String const& techName) {
    auto enabled = enabledTechs_.find(techName);
    auto available = availableTechs_.find(techName);
    unequip(techName);
    if (enabled != enabledTechs_.end())
        enabledTechs_.erase(enabled);
    if (available != availableTechs_.end())
        availableTechs_.erase(available);
}

std::expected<void, StarException> PlayerTech::enable(String const& techName) {
    if (!availableTechs_.contains(techName))
        return std::unexpected(
            PlayerTechException::format("Enabling tech module '{}' when not available", techName));
    enabledTechs_.add(techName);
    return {};
}

std::expected<void, StarException> PlayerTech::equip(Root& root, String const& techName) {
    if (!enabledTechs_.contains(techName))
        return std::unexpected(
            PlayerTechException::format("Equipping tech module '{}' when not enabled", techName));
    auto database = root.content().get<TechDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto tech = (*database)->require_tech(techName);
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    // The input may be borrowed from another equipped slot. Copy before insertion.
    equippedTechs_.insert_or_assign(tech->get().type, String(techName));
    return {};
}

void PlayerTech::unequip(String const& techName) {
    // A legacy save can equip one name in several slots, and the caller can
    // borrow that name from this map. Finish inspecting it before erasing.
    std::array<TechType, TECH_TYPE_NAMES.size()> slots;
    std::size_t count = 0;
    for (auto const& [type, name] : equippedTechs_) {
        if (name == techName)
            slots[count++] = type;
    }
    for (auto type : std::span(slots).first(count))
        equippedTechs_.erase(type);
}

StringSet const& PlayerTech::available_techs() const& {
    return availableTechs_;
}

StringSet const& PlayerTech::enabled_techs() const& {
    return enabledTechs_;
}

std::optional<std::reference_wrapper<String const>>
PlayerTech::equipped_tech(TechType type) const& {
    return equippedTechs_.find_ref(type);
}

HashMap<TechType, String> const& PlayerTech::equipped_techs() const& {
    return equippedTechs_;
}

}  // namespace Star
