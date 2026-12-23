module;
import std;
import star.format;
import star.json;
import star.string;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.audio;
import star.thread;
import star.list;
import star.map;
import star.set;
import star.vector;
import star.data_stream;
import star.game_types;
import star.strong_typedef;
import star.id_map;
import star.color;
import star.bi_map;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;

import star.drawable;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.status_types;
import star.animation;
import star.particle;
import star.item_descriptor;

import star.entity_splash;

import star.net_compatibility;
import star.byte_array;
import star.resource_graph;
namespace Star {

class Root;
class Assets;
struct AssetOrigin;
class Rebuilder;
class ItemDatabase;
class Item;
class Npc;

struct NpcExceptionTag {
    static constexpr std::string_view name() {
        return "NpcException";
    }
};
using NpcException = StarError<NpcExceptionTag, StarException>;

struct NpcVariant {
    String species;
    String typeName;
    float level{};
    std::uint64_t seed{};

    Json overrides;

    StringList scripts;
    unsigned initialScriptDelta;
    Json scriptConfig;

    std::optional<String> description;

    HumanoidIdentity humanoidIdentity;
    Json humanoidConfig;
    bool uniqueHumanoidConfig;
    JsonObject humanoidParameters;

    Json movementParameters;
    Json statusControllerSettings;
    List<PersistentStatusEffect> innateStatusEffects;
    Json touchDamageConfig;

    StringMap<ItemDescriptor> items;

    StringList dropPools;
    bool disableWornArmor;

    bool persistent;
    bool keepAlive;

    TeamType damageTeamType;
    std::uint8_t damageTeam;

    Vec3B nametagColor;

    EntitySplashConfig splashConfig;
    std::shared_ptr<AssetOrigin const> origin;
};

class NpcDatabase {
    class ConstructionKey {
        friend class NpcDatabase;
        ConstructionKey() = default;
    };
public:
    explicit NpcDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<NpcDatabase>, StarException>
    create(ResourceInputs<NpcDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<NpcVariant, StarException> generate_npc_variant(
        String const& species, String const& typeName, float level,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;
    [[nodiscard]] std::expected<NpcVariant, StarException> generate_npc_variant(
        String const& species, String const& typeName, float level, std::uint64_t seed,
        Json const& overrides,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;

    [[nodiscard]] std::expected<ByteArray, StarException>
    write_npc_variant(NpcVariant const& variant, NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<NpcVariant, StarException>
    read_npc_variant(ByteArray const& data, NetCompatibilityRules rules = {}) const;

    [[nodiscard]] std::expected<Json, StarException>
    write_npc_variant_to_json(NpcVariant const& variant) const;
    [[nodiscard]] std::expected<NpcVariant, StarException>
    read_npc_variant_from_json(Json const& data) const;

    [[nodiscard]] std::expected<std::shared_ptr<Npc>, StarException>
    create_npc(NpcVariant variant) const;
    [[nodiscard]] std::expected<std::shared_ptr<Npc>, StarException>
    disk_load_npc(Json const& diskStore) const;
    [[nodiscard]] std::expected<std::shared_ptr<Npc>, StarException>
    net_load_npc(ByteArray const& netStore, NetCompatibilityRules rules = {}) const;

    [[nodiscard]] std::expected<List<Drawable>, StarException> npc_portrait(
        NpcVariant const& npcVariant, PortraitMode mode,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;

    [[nodiscard]] std::expected<Json, StarException>
    build_config(String const& typeName, Json const& overrides = Json()) const;
private:
    [[nodiscard]] std::expected<void, StarException> initialize_(Assets const& assets);

    struct TypeConfig {
        Json config;
        std::expected<String, StarException> baseType;
        std::shared_ptr<AssetOrigin const> origin;
    };

    [[nodiscard]] std::expected<Json, StarException>
    build_config_(String const& typeName, Json const& overrides,
                  std::optional<std::reference_wrapper<NpcVariant>> variant) const;

    std::shared_ptr<Assets const> assets_;
    Root& root_;

    std::shared_ptr<Rebuilder> rebuilder_;

    StringMap<TypeConfig> npcTypes_;
};

}  // namespace Star

export module star.npc_database;

export namespace Star {
using ::Star::NpcExceptionTag;
using ::Star::NpcException;
using ::Star::NpcVariant;
using ::Star::Rebuilder;
using ::Star::Item;
using ::Star::Npc;
using ::Star::NpcDatabase;
}  // namespace Star
