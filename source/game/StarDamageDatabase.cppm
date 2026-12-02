module;

import std;
import star.string;
import star.map;
import star.json;
import star.format;

namespace Star {

class Assets;

enum class HitType;

using TargetMaterial = String;

struct ElementalType {
    String name;
    String resistance_stat;
    HashMap<HitType, String> damage_number_particles;
};

struct DamageEffect {
    Json sounds;
    Json particles;
};

struct DamageKind {
    String name;
    HashMap<TargetMaterial, HashMap<HitType, DamageEffect>> effects;
    std::reference_wrapper<ElementalType const> elemental_type;
};

class DamageDatabase {
    class ConstructionKey {
        friend class DamageDatabase;
        ConstructionKey() = default;
    public:
        ConstructionKey(ConstructionKey const&) = default;
    };
public:
    explicit DamageDatabase(ConstructionKey) {}
    DamageDatabase(DamageDatabase const&) = delete;
    DamageDatabase(DamageDatabase&&) = delete;
    DamageDatabase& operator=(DamageDatabase const&) = delete;
    DamageDatabase& operator=(DamageDatabase&&) = delete;

    [[nodiscard]] static std::expected<std::shared_ptr<DamageDatabase>, StarException>
    create(Assets const& assets);

    // Results borrow this immutable catalog generation.
    [[nodiscard]] std::expected<std::reference_wrapper<DamageKind const>, StarException>
    damage_kind(String const& name) const&;
    std::expected<std::reference_wrapper<DamageKind const>, StarException>
    damage_kind(String const&) const&& = delete;
    [[nodiscard]] std::expected<std::reference_wrapper<ElementalType const>, StarException>
    elemental_type(String const& name) const&;
    std::expected<std::reference_wrapper<ElementalType const>, StarException>
    elemental_type(String const&) const&& = delete;
private:
    std::expected<void, StarException> load_elemental_types(Assets const& assets,
                                                            String const& path);
    std::expected<void, StarException> register_damage_kind(Assets const& assets,
                                                            String const& path);

    // Fully loaded before any kind binds an element, then never mutated again.
    StringMap<ElementalType> m_elemental_types;
    CaseInsensitiveStringMap<DamageKind> m_damage_kinds;
};

}  // namespace Star

export module star.damage_database;

export namespace Star {
using ::Star::HitType;
using ::Star::TargetMaterial;
using ::Star::DamageEffect;
using ::Star::DamageKind;
using ::Star::ElementalType;
using ::Star::DamageDatabase;
}  // namespace Star
