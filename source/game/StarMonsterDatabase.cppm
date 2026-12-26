module;
import std;
import star.map;
import star.format;
import star.json;
import star.id_map;
import star.game_types;
import star.casting;
import star.strong_typedef;
import star.list;
import star.rpc_promise;
import star.vector;
import star.rect;
import star.bi_map;
import star.a_star;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.random;
import star.ttl_cache;
import star.data_stream;
import star.image_processing;
import star.color;
import star.string;
import star.poly;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;

import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;
import star.actor_movement_controller;
import star.damage_types;
import star.drawable;
import star.entity_rendering_types;

import star.net_compatibility;
import star.byte_array;
import star.resource_graph;
namespace Star {

class Root;
class Assets;
struct AssetOrigin;
class LuaRoot;
class Rebuilder;
class RandomSource;
class Monster;
class NetworkedAnimator;

struct MonsterExceptionTag {
    static constexpr std::string_view name() {
        return "MonsterException";
    }
};
using MonsterException = StarError<MonsterExceptionTag, StarException>;

struct MonsterVariant {
    String type;
    std::uint64_t seed{};
    Json uniqueParameters;

    std::optional<String> shortDescription;
    std::optional<String> description;

    Json animatorConfig;
    StringMap<String> animatorPartTags;
    // Is the animator specified Left facing?
    bool reversed;

    // Either is a String which specifies a dropPool, or a map which maps
    // damageSourceKind to the appropriate treasure pool for this monster, with a
    // "default" key as a catch-all.
    Json dropPoolConfig;

    // Every parameter specified in each section of the monster configuration is
    // stored here.  The base parameters, size parameters, variation parameters,
    // and part parameters are all merged together into one final configuration.
    Json parameters;

    // Parameters common to all Monsters

    StringList scripts;
    unsigned initialScriptDelta;
    StringList animationScripts;

    RectF metaBoundBox;
    EntityRenderLayer renderLayer;
    float scale;

    ActorMovementParameters movementSettings;
    float walkMultiplier;
    float runMultiplier;
    float jumpMultiplier;
    float weightMultiplier;
    float healthMultiplier;
    float touchDamageMultiplier;

    Json touchDamageConfig;
    StringMap<Json> animationDamageParts;
    Json statusSettings;
    Vec2F mouthOffset;
    Vec2F feetOffset;

    String powerLevelFunction;
    String healthLevelFunction;

    ClientEntityMode clientEntityMode;
    bool persistent;

    TeamType damageTeamType;
    std::uint8_t damageTeam;

    PolyF selfDamagePoly;

    std::optional<String> portraitIcon;

    float damageReceivedAggressiveDuration;
    float onDamagedOthersAggressiveDuration;
    float onFireAggressiveDuration;

    Vec3B nametagColor;
    std::optional<ColorReplaceMap> colorSwap;
    std::shared_ptr<AssetOrigin const> origin;
    std::shared_ptr<AssetOrigin const> animationOrigin;
};

class MonsterDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    MonsterDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root);

    [[nodiscard]] static std::expected<std::shared_ptr<MonsterDatabase>, StarException>
    create(ResourceInputs<MonsterDatabase> const& inputs, Root& root);

    void cleanup();

    StringList monster_types() const;

    [[nodiscard]] std::expected<MonsterVariant, StarException>
    random_monster(String const& typeName, Json const& uniqueParameters = JsonObject()) const;
    [[nodiscard]] std::expected<MonsterVariant, StarException>
    monster_variant(String const& typeName, std::uint64_t seed,
                    Json const& uniqueParameters = JsonObject()) const;

    [[nodiscard]] std::expected<ByteArray, StarException>
    write_monster_variant(MonsterVariant const& variant, NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<MonsterVariant, StarException>
    read_monster_variant(ByteArray const& data, NetCompatibilityRules rules = {}) const;

    [[nodiscard]] std::expected<Json, StarException>
    write_monster_variant_to_json(MonsterVariant const& variant) const;
    [[nodiscard]] std::expected<MonsterVariant, StarException>
    read_monster_variant_from_json(Json const& variant) const;

    // If level is 0, then the monster will start with the threat level of
    // whatever world they're spawned in.
    [[nodiscard]] std::expected<std::shared_ptr<Monster>, StarException>
    create_monster(MonsterVariant variant, std::optional<float> level = {},
                   Json uniqueParameters = {}) const;
    [[nodiscard]] std::expected<std::shared_ptr<Monster>, StarException>
    disk_load_monster(Json const& diskStore) const;
    [[nodiscard]] std::expected<std::shared_ptr<Monster>, StarException>
    net_load_monster(ByteArray const& netStore, NetCompatibilityRules rules = {}) const;

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    monster_portrait(MonsterVariant const& variant) const;

    [[nodiscard]] std::expected<std::pair<String, String>, StarException>
    skill_info(String const& skillName) const;
    [[nodiscard]] std::expected<Json, StarException>
    skill_config_parameter(String const& skillName, String const& configParameterName) const;

    [[nodiscard]] std::expected<Json, StarException> monster_config(String const& typeName) const;
private:
    friend class Monster;

    [[nodiscard]] std::expected<void, StarException>
    apply_appearance_(MonsterVariant const& variant, NetworkedAnimator& animator) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ColorReplaceMap const>, StarException>
    select_color_swap_(String const& setName, std::uint64_t seed) const;

    [[nodiscard]] std::expected<void, StarException> initialize_(Assets const& assets);

    enum class PartMergeMethod : std::uint8_t { Add, Multiply, Merge, Override, Unrecognized };

    [[nodiscard]] static std::expected<PartMergeMethod, StarException>
    read_part_merge_method_(Json const& methodJson);

    struct MonsterType {
        String typeName;
        std::shared_ptr<AssetOrigin const> origin;
        std::optional<String> shortDescription;
        std::optional<String> description;

        StringList categories;
        StringList partTypes;

        String animationConfigPath;
        std::shared_ptr<AssetOrigin const> animationOrigin;
        String colors;
        bool reversed;

        JsonArray dropPools;

        Json baseParameters;

        // Additional part-specific parameters which will override any part-specific
        // parameters (such as skills, sounds, etc.) defined in individual .monsterpart files
        Json partParameterOverrides;

        // Description of all part parameters, and how they are combined and with
        // what defaults.
        Json partParameterDescription;
        JsonObject partParameterDefaults;
        StringMap<std::optional<PartMergeMethod>> partParameterMethods;
        std::optional<Json> invalidPartParameterDefault;

        void compile_part_parameter_rules();

        Json to_json() const;
    };

    struct MonsterPart {
        String name;
        String path;
        std::shared_ptr<JsonObject const> frames;
        Json partParameters;
    };

    struct MonsterSkill {
        String name;
        String label;
        String image;

        Json config;
        Json parameters;
        Json animationParameters;
    };

    // Merges part configuration by the method specified in the part parameter
    // config.
    [[nodiscard]] static std::expected<Json, StarException>
    merge_part_parameters_(MonsterType const& monsterType, JsonArray const& parameters);

    // Merges final monster variant parameters together according to the
    // hard-coded variant merge rules (handles things like scripts which are
    // combined rather than overwritten)
    [[nodiscard]] static std::expected<JsonObject, StarException>
    merge_final_parameters_(JsonArray const& parameters);

    // Reads common parameters out of parameters map
    [[nodiscard]] static std::expected<void, StarException>
    read_common_parameters_(MonsterVariant& variant);

    std::shared_ptr<Assets const> assets_;
    Root& root_;

    // Each category and part type has a contiguous pool in the original Map<String, ...> key order.
    // A slot's position in that order is part of the seeded generation contract.
    using PartPool = std::vector<MonsterPart>;
    using PartDirectory = StringMap<StringMap<PartPool>>;

    [[nodiscard]] std::expected<MonsterVariant, StarException>
    produce_monster_(String const& typeName, std::uint64_t seed,
                     Json const& uniqueParameters) const;

    // Selects ordered skills and merges their parameters and animation configs into the variant.
    [[nodiscard]] std::expected<void, StarException> choose_skills_(MonsterVariant& variant,
                                                                    RandomSource& random) const;

    StringMap<MonsterType> monsterTypes_;
    PartDirectory partDirectory_;
    StringMap<MonsterSkill> skills_;
    StringMap<List<ColorReplaceMap>> colorSwaps_;

    mutable std::mutex cacheMutex_;

    std::shared_ptr<Rebuilder> rebuilder_;

    // Key here is the type name, seed, and unique parameters JSON.
    mutable HashTtlCache<std::tuple<String, std::uint64_t, Json>, MonsterVariant> monsterCache_;
};

}  // namespace Star

export module star.monster_database;

export namespace Star {
using ::Star::MonsterExceptionTag;
using ::Star::MonsterException;
using ::Star::MonsterVariant;
using ::Star::LuaRoot;
using ::Star::Rebuilder;
using ::Star::RandomSource;
using ::Star::Monster;
using ::Star::MonsterDatabase;
}  // namespace Star
