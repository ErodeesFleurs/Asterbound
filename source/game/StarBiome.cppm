module;
import std;
import star.format;
import star.string;
import star.json;
import star.material_types;
import star.list;
import star.biome_placement;

import star.spawn_type_database;

namespace Star {

struct TreeVariant;
struct AmbientNoisesDescription;
class Parallax;
class Assets;
class Root;

struct BiomePlaceables {
    [[nodiscard]]
    static std::expected<BiomePlaceables, StarException> create(Assets const& assets,
                                                                Json const& json);

    [[nodiscard]]
    std::expected<Json, StarException> to_json() const;

    // Borrows the first tree in distribution order.
    [[nodiscard]] std::optional<std::reference_wrapper<TreeVariant const>> first_tree() const&;
    std::optional<std::reference_wrapper<TreeVariant const>> first_tree() const&& = delete;

    ModId grassMod = NO_MOD_ID;
    float grassModDensity = 0;
    ModId ceilingGrassMod = NO_MOD_ID;
    float ceilingGrassModDensity = 0;

    List<BiomeItemDistribution> itemDistributions;
};

struct Biome {
    [[nodiscard]]
    static std::expected<Biome, StarException> create(Root& root, Json const& store);

    [[nodiscard]]
    std::expected<Json, StarException> to_json() const;

    [[nodiscard]] MaterialHue hue_for_material(MaterialId material) const noexcept {
        return material == mainBlock ? materialHueShift : MaterialHue{};
    }

    [[nodiscard]] MaterialHue hue_for_mod(ModId mod) const noexcept {
        return mod == surfacePlaceables.grassMod || mod == surfacePlaceables.ceilingGrassMod ||
                       mod == undergroundPlaceables.grassMod ||
                       mod == undergroundPlaceables.ceilingGrassMod
                   ? materialHueShift
                   : MaterialHue{};
    }

    String baseName;
    String description;

    MaterialId mainBlock = EMPTY_MATERIAL_ID;
    List<MaterialId> subBlocks;
    // Pairs the ore type with the commonality multiplier.
    List<std::pair<ModId, float>> ores;

    float hueShift = 0;
    MaterialHue materialHueShift = 0;

    BiomePlaceables surfacePlaceables;
    BiomePlaceables undergroundPlaceables;

    SpawnProfile spawnProfile;

    std::shared_ptr<Parallax> parallax;

    std::shared_ptr<AmbientNoisesDescription const> ambientNoises;
    std::shared_ptr<AmbientNoisesDescription const> musicTrack;
};

}  // namespace Star

export module star.biome;

export namespace Star {
using ::Star::AmbientNoisesDescription;
using ::Star::Parallax;
using ::Star::BiomePlaceables;
using ::Star::Biome;
}  // namespace Star
