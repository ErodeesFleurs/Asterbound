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
    result.m_available_techs = std::move(*available);
    result.m_enabled_techs = std::move(*enabled);
    auto equipped =
        json.get("equippedTechs").and_then([](Json const& value) { return value.object_ptr(); });
    if (equipped && (*equipped)->empty())
        return result;

    auto database = root.tech_database();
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
            auto type = enum_value<tech_type_names>(slot);
            if (!type)
                return std::unexpected(std::move(type.error()));
            result.m_equipped_techs[*type] = **name;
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
    for (auto const& [type, name] : m_equipped_techs) {
        auto slot = enum_name<tech_type_names>(type);
        if (!slot)
            return std::unexpected(std::move(slot.error()));
        equipped[String(*slot)] = name;
    }
    return JsonObject{{"availableTechs", json_from_string_set(m_available_techs)},
                      {"enabledTechs", json_from_string_set(m_enabled_techs)},
                      {"equippedTechs", std::move(equipped)}};
}

void PlayerTech::make_available(String const& tech_name) {
    m_available_techs.add(tech_name);
}

void PlayerTech::make_unavailable(String const& tech_name) {
    auto enabled = m_enabled_techs.find(tech_name);
    auto available = m_available_techs.find(tech_name);
    unequip(tech_name);
    if (enabled != m_enabled_techs.end())
        m_enabled_techs.erase(enabled);
    if (available != m_available_techs.end())
        m_available_techs.erase(available);
}

std::expected<void, StarException> PlayerTech::enable(String const& tech_name) {
    if (!m_available_techs.contains(tech_name))
        return std::unexpected(
            PlayerTechException::format("Enabling tech module '{}' when not available", tech_name));
    m_enabled_techs.add(tech_name);
    return {};
}

std::expected<void, StarException> PlayerTech::equip(Root& root, String const& tech_name) {
    if (!m_enabled_techs.contains(tech_name))
        return std::unexpected(
            PlayerTechException::format("Equipping tech module '{}' when not enabled", tech_name));
    auto database = root.tech_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto tech = (*database)->require_tech(tech_name);
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    m_equipped_techs[tech->get().type] = tech->get().name;
    return {};
}

void PlayerTech::unequip(String const& tech_name) {
    // A legacy save can equip one name in several slots, and the caller can
    // borrow that name from this map. Finish inspecting it before erasing.
    std::array<TechType, tech_type_names.size()> slots;
    std::size_t count = 0;
    for (auto const& [type, name] : m_equipped_techs) {
        if (name == tech_name)
            slots[count++] = type;
    }
    for (auto type : std::span(slots).first(count))
        m_equipped_techs.erase(type);
}

StringSet const& PlayerTech::available_techs() const& {
    return m_available_techs;
}

StringSet const& PlayerTech::enabled_techs() const& {
    return m_enabled_techs;
}

std::optional<std::reference_wrapper<String const>>
PlayerTech::equipped_tech(TechType type) const& {
    return m_equipped_techs.find_ref(type);
}

HashMap<TechType, String> const& PlayerTech::equipped_techs() const& {
    return m_equipped_techs;
}

}  // namespace Star
