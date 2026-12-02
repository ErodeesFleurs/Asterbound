module;

import std;
import star.string;
import star.map;
import star.format;
import star.json;

import star.tech_database;

namespace Star {

class Root;

struct PlayerTechExceptionTag {
    static constexpr std::string_view name() {
        return "PlayerTechException";
    }
};
using PlayerTechException = StarError<PlayerTechExceptionTag, StarException>;

// Set of player techs, techs can be either unavailable, available but not
// enabled, enabled but not equipped, or equipped.
class PlayerTech {
public:
    [[nodiscard]] static std::expected<PlayerTech, StarException> create(Root& root,
                                                                         Json const& json);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    void make_available(String const& tech_name);
    void make_unavailable(String const& tech_name);
    [[nodiscard]] std::expected<void, StarException> enable(String const& tech_name);
    [[nodiscard]] std::expected<void, StarException> equip(Root& root, String const& tech_name);
    void unequip(String const& tech_name);

    StringSet const& available_techs() const&;
    StringSet const& available_techs() const&& = delete;
    StringSet const& enabled_techs() const&;
    StringSet const& enabled_techs() const&& = delete;
    std::optional<std::reference_wrapper<String const>> equipped_tech(TechType type) const&;
    std::optional<std::reference_wrapper<String const>>
    equipped_tech(TechType type) const&& = delete;
    HashMap<TechType, String> const& equipped_techs() const&;
    HashMap<TechType, String> const& equipped_techs() const&& = delete;
private:
    StringSet m_available_techs;
    StringSet m_enabled_techs;
    HashMap<TechType, String> m_equipped_techs;
};

}  // namespace Star

export module star.player_tech;

export namespace Star {
using ::Star::PlayerTech;
using ::Star::PlayerTechExceptionTag;
using ::Star::PlayerTechException;
}  // namespace Star
