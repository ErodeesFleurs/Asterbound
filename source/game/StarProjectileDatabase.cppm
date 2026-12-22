module;
import std;
import star.byte_array;
import star.color;
import star.format;
import star.json;
import star.list;
import star.net_compatibility;
import star.poly;
import star.rect;
import star.string;
import star.vector;

import star.entity;
import star.entity_rendering_types;
import star.damage_types;
import star.force_regions;
import star.game_types;
import star.light_source;
import star.movement_controller;
import star.physics_entity;
import star.resource_graph;
import star.status_types;

namespace Star {

class Assets;
struct AssetOrigin;
class Root;
class Projectile;

struct ProjectileDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "ProjectileDatabaseException";
    }
};
using ProjectileDatabaseException = StarError<ProjectileDatabaseExceptionTag, StarException>;

struct ProjectileAnimationTiming {
    float cycle;
    float timePerFrame;
    float windupDuration;
    float winddownDuration;
};

struct ProjectilePhysicsTemplates {
    // Both lists are in asset key order for the enabled elements on the wire.
    std::vector<std::pair<PhysicsForceRegion, bool>> forces;
    std::vector<std::pair<PhysicsMovingCollision, bool>> collisions;
};

struct ProjectileConfig {
    [[nodiscard]] std::expected<ProjectileAnimationTiming, StarException>
    animation_timing(double rawCycle) const;
    [[nodiscard]] std::expected<MovementParameters, StarException>
    merge_movement_parameters(Json const& overrides) const;

    Json config;

    String typeName;
    std::shared_ptr<AssetOrigin const> origin;
    String directory;
    String description;
    RectF boundBox{-5, -5, 5, 5};

    // Preserve the raw merge input for instances that override movement settings.
    // A bad default must not hide an asset, or prevent a valid override from repairing it.
    Json movementSettings;
    std::expected<MovementParameters, StarException> defaultMovement;
    std::expected<float, StarException> gravityMultiplier = 1.0f;

    float timeToLive = 5.0f;
    float initialSpeed = 50.0f;
    float acceleration = 0.0f;
    float power = 1.0f;
    PolyF damagePoly;
    bool piercing = false;
    bool falldown = false;
    bool rayCheckToSource = false;
    float knockback = 0.0f;
    bool knockbackDirectional = false;

    // Negative value means infinite bounces.
    int bounces = 0;

    // Happens each time the projectile collides with a solid material.
    JsonArray actionOnCollide;

    // Happens when the projectile dies in any fashion.
    JsonArray actionOnReap;

    // Happens when the projectile dies after having collided.
    JsonArray actionOnHit;

    // Happens when the projectile dies without having collided.
    JsonArray actionOnTimeout;

    // Time, repeat flag, and action config.
    List<std::tuple<float, bool, Json>> periodicActions;

    String image;
    unsigned frameNumber = 1;
    float animationCycle = 1.0f;
    bool animationLoops = true;
    unsigned windupFrames = 0;
    bool intangibleWindup = false;
    unsigned winddownFrames = 0;
    bool intangibleWinddown = false;
    bool flippable = false;
    bool orientationLocked = false;

    bool fullbright = false;
    EntityRenderLayer renderLayer{};

    Color lightColor;
    Vec2F lightPosition;
    LightType lightType = LightType::Spread;

    String persistentAudio;
    String damageKindImage;
    String damageKind;
    std::expected<DamageType, StarException> damageType = DamageType::Damage;
    Json damageTeam;
    std::optional<String> damageRepeatGroup;
    std::optional<float> damageRepeatTimeout;
    List<EphemeralStatusEffect> statusEffects;

    StringSet emitters;
    bool hydrophobic = false;
    bool onlyHitTerrain = false;
    ClientEntityMode clientEntityMode = ClientEntityMode::ClientMasterAllowed;
    bool masterOnly = false;

    StringList scripts;
    List<PersistentStatusEffect> persistentStatusEffects;
    PolyF statusEffectArea;
    std::expected<ProjectilePhysicsTemplates, StarException> physicsTemplates;
};

class ProjectileDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<ProjectileDatabase>, StarException>
    create(ResourceInputs<ProjectileDatabase> const& inputs, Root& root);

    StringList all_projectile_types() const;
    bool is_projectile(String const& typeName) const;

    [[nodiscard]] std::expected<Json, StarException> projectile_config(String const& type) const;
    [[nodiscard]] std::expected<String, StarException> damage_kind_image(String const& type) const;
    [[nodiscard]] std::expected<float, StarException> gravity_multiplier(String const& type) const;

    [[nodiscard]] std::expected<std::shared_ptr<Projectile>, StarException>
    create_projectile(String const& type, Json const& parameters = JsonObject()) const;
    [[nodiscard]] std::expected<std::shared_ptr<Projectile>, StarException>
    net_load_projectile(ByteArray const& netStore, NetCompatibilityRules rules = {}) const;
private:
    explicit ProjectileDatabase(Root& root) : root_(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<const ProjectileConfig>, StarException>
    read_config_(Assets const& assets, String const& path,
                 std::expected<MovementParameters, StarException> const& defaults);

    [[nodiscard]] std::expected<
        std::reference_wrapper<std::shared_ptr<const ProjectileConfig> const>, StarException>
    find_config_(String const& type) const;

    Root& root_;

    StringMap<std::shared_ptr<const ProjectileConfig>> configs_;
};

}  // namespace Star

export module star.projectile_database;

export namespace Star {
using ::Star::ProjectileDatabaseExceptionTag;
using ::Star::ProjectileDatabaseException;
using ::Star::ProjectileAnimationTiming;
using ::Star::ProjectilePhysicsTemplates;
using ::Star::ProjectileConfig;
using ::Star::Projectile;
using ::Star::ProjectileDatabase;
}  // namespace Star
