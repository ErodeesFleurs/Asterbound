module;
import star.format;

import std;
import star.json;
import star.set;
import star.item_descriptor;

namespace Star {

class PlayerBlueprints {
public:
    PlayerBlueprints() = default;
    [[nodiscard]] static std::expected<PlayerBlueprints, StarException> create(Json const& json);

    Json to_json() const;

    bool is_known(ItemDescriptor const& descriptor) const;
    bool is_new(ItemDescriptor const& descriptor) const;
    void add(ItemDescriptor const& descriptor);
    void mark_as_read(ItemDescriptor const& descriptor);
private:
    HashSet<ItemDescriptor> m_known_blueprints;
    HashSet<ItemDescriptor> m_new_blueprints;
};

}  // namespace Star

export module star.player_blueprints;

export namespace Star {
using ::Star::PlayerBlueprints;
}
