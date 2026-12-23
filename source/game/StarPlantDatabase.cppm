module;
import std;
import star.string;
import star.list;
import star.format;
import star.json;

import star.resource_graph;
import star.tile_damage;

namespace Star {

class Assets;
struct AssetOrigin;
class Root;
class Plant;

struct PlantDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "PlantDatabaseException";
    }
};
using PlantDatabaseException = StarError<PlantDatabaseExceptionTag, StarException>;

// Shared by plants generated from a variant, never part of its stored representation.
// Trees already carry both names in their sapling data.
struct PlantDefinition {
    enum class Kind { Tree, Grass, Bush };
    Kind kind;
    std::shared_ptr<AssetOrigin const> origin;
    String name;
    String modName;
};

// Configuration for a specific tree variant
struct TreeVariant {
    [[nodiscard]] static std::expected<TreeVariant, StarException> create(Assets const& assets,
                                                                          Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    String stemName;
    String foliageName;

    String stemDirectory;
    Json stemSettings;
    float stemHueShift = 0;

    String foliageDirectory;
    Json foliageSettings;
    float foliageHueShift = 0;

    Json descriptions{};
    bool ceiling = false;
    bool ephemeral = false;
    Json stemDropConfig{};
    Json foliageDropConfig{};

    TileDamageParameters tileDamageParameters{};
    std::shared_ptr<PlantDefinition const> definition{};
};

// Configuration for a specific grass variant
struct GrassVariant {
    [[nodiscard]] static std::expected<GrassVariant, StarException> create(Assets const& assets,
                                                                           Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    String name;

    String directory;
    StringList images;
    float hueShift = 0;

    Json descriptions{};
    bool ceiling = false;
    bool ephemeral = false;
    TileDamageParameters tileDamageParameters{};
    std::shared_ptr<PlantDefinition const> definition =
        std::make_shared<PlantDefinition const>(PlantDefinition::Kind::Grass, nullptr, name,
                                                String{});
};

// Configuration for a specific bush variant
struct BushVariant {
    struct BushShape {
        String image;
        StringList mods;
    };

    [[nodiscard]] static std::expected<BushVariant, StarException> create(Assets const& assets,
                                                                          Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    String bushName;
    String modName;

    String directory;
    List<BushShape> shapes;

    float baseHueShift = 0;
    float modHueShift = 0;

    Json descriptions{};
    bool ceiling = false;
    bool ephemeral = false;
    TileDamageParameters tileDamageParameters{};
    std::shared_ptr<PlantDefinition const> definition =
        std::make_shared<PlantDefinition const>(PlantDefinition::Kind::Bush, nullptr, bushName,
                                                modName);
};

class PlantDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<PlantDatabase>, StarException>
    create(ResourceInputs<PlantDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<StringList, StarException>
    tree_stem_names(bool ceiling = false) const;
    StringList tree_foliage_names() const;
    // Each stem / foliage set has its own patterns of shapes that must match up.
    [[nodiscard]] std::expected<String, StarException>
    tree_stem_shape(String const& stemName) const;
    [[nodiscard]] std::expected<String, StarException>
    tree_foliage_shape(String const& foliageName) const;
    std::optional<String> tree_stem_directory(String const& stemName) const;
    std::optional<String> tree_foliage_directory(String const& foliageName) const;
    // Pass a compatible stem and foliage (as identified by their shape queries).
    [[nodiscard]] std::expected<TreeVariant, StarException>
    build_tree_variant(String const& stemName, float stemHueShift, String const& foliageName,
                       float foliageHueShift) const;
    [[nodiscard]] std::expected<TreeVariant, StarException>
    build_tree_variant(String const& stemName, float stemHueShift) const;

    [[nodiscard]] std::expected<StringList, StarException> grass_names(bool ceiling = false) const;
    [[nodiscard]] std::expected<GrassVariant, StarException>
    build_grass_variant(String const& name, float hueShift) const;

    [[nodiscard]] std::expected<StringList, StarException> bush_names(bool ceiling = false) const;
    [[nodiscard]] std::expected<StringList, StarException> bush_mods(String const& bushName) const;
    [[nodiscard]] std::expected<BushVariant, StarException>
    build_bush_variant(String const& bushName, float baseHueShift, String const& modName,
                       float modHueShift) const;

    [[nodiscard]] std::expected<std::shared_ptr<Plant>, StarException>
    create_plant(TreeVariant const& variant, std::uint64_t seed) const;
    [[nodiscard]] std::expected<std::shared_ptr<Plant>, StarException>
    create_plant(GrassVariant const& variant, std::uint64_t seed) const;
    [[nodiscard]] std::expected<std::shared_ptr<Plant>, StarException>
    create_plant(BushVariant const& variant, std::uint64_t seed) const;

    [[nodiscard]] std::expected<Json, StarException>
    tree_foliage_config(String const& foliageName) const;
    [[nodiscard]] std::expected<Json, StarException> tree_stem_config(String const& stemName) const;
private:
    PlantDatabase(ResourceInputs<PlantDatabase> const& inputs, Root& root)
        : root_(root),
          assets_(inputs.owner<Assets>()) {}
    struct Config {
        String directory;
        Json settings;
        std::shared_ptr<PlantDefinition const> definition;
        Json to_json() const;
    };
    using ConfigMap = StringMap<Config>;
    struct FoliageSelection {
        String const& name;
        Config const& config;
        float hueShift;
    };

    [[nodiscard]] std::expected<TreeVariant, StarException>
    resolve_tree_variant_(String const& stemName, Config const& stemConfig, float stemHueShift,
                          std::optional<FoliageSelection> foliage) const;

    Root& root_;
    std::shared_ptr<Assets const> assets_;

    ConfigMap treeStemConfigs_;
    ConfigMap treeFoliageConfigs_;
    ConfigMap grassConfigs_;
    ConfigMap bushConfigs_;
};

}  // namespace Star

export module star.plant_database;

export namespace Star {
using ::Star::PlantDatabaseExceptionTag;
using ::Star::PlantDatabaseException;
using ::Star::PlantDefinition;
using ::Star::TreeVariant;
using ::Star::GrassVariant;
using ::Star::BushVariant;
using ::Star::Plant;
using ::Star::PlantDatabase;
}  // namespace Star
