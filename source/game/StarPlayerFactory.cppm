module;
import std;
import star.format;
import star.json;
import star.net_compatibility;
import star.byte_array;
import star.string;
import star.vector;
import star.list;
import star.rect;

import star.actor_movement_controller;
import star.item_descriptor;
import star.humanoid;
import star.resource_graph;
import star.status_types;

import star.entity_splash;

namespace Star {

class Root;

class Rebuilder;
class Player;
struct AssetOrigin;

struct PlayerExceptionTag {
    static constexpr std::string_view name() {
        return "PlayerException";
    }
};
using PlayerException = StarError<PlayerExceptionTag, StarException>;

class DeploymentConfig {
public:
    [[nodiscard]] static std::expected<DeploymentConfig, StarException> parse(Json rawConfig);

    [[nodiscard]] Json const& raw_config() const noexcept {
        return rawConfig_;
    }
    [[nodiscard]] StringList const& scripts() const noexcept {
        return scripts_;
    }
    [[nodiscard]] unsigned update_delta() const noexcept {
        return updateDelta_;
    }
private:
    DeploymentConfig(Json&& rawConfig, StringList&& scripts, unsigned updateDelta)
        : rawConfig_(std::move(rawConfig)),
          scripts_(std::move(scripts)),
          updateDelta_(updateDelta) {}

    Json rawConfig_;
    StringList scripts_;
    unsigned updateDelta_;
};

// The player has a large number of shared config states, so this is a shared
// config object to hold them.
struct PlayerConfig {
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    PlayerConfig(ConstructionKey, Humanoid::HumanoidTiming const& timing,
                 DeploymentConfig&& deployment)
        : humanoidTiming(timing),
          deploymentConfig(std::move(deployment)) {}

    [[nodiscard]] static std::expected<std::shared_ptr<PlayerConfig const>, StarException>
    create(Root& root, Json const& json, std::shared_ptr<AssetOrigin const> origin = {});

    std::uint64_t publication;
    std::shared_ptr<AssetOrigin const> origin;
    HumanoidIdentity defaultIdentity;
    Humanoid::HumanoidTiming humanoidTiming;

    List<ItemDescriptor> defaultItems;
    List<ItemDescriptor> defaultBlueprints;

    RectF metaBoundBox;

    Json movementParameters;
    ActorMovementParameters zeroGMovementParameters;
    Json statusControllerSettings;

    float footstepTiming;
    Vec2F footstepSensor;

    Vec2F underwaterSensor;
    float underwaterMinWaterLevel;

    String effectsAnimator;

    float teleportInTime;
    float teleportOutTime;

    float deployInTime;
    float deployOutTime;

    String bodyMaterialKind;

    EntitySplashConfig splashConfig;

    Json companionsConfig;

    DeploymentConfig const deploymentConfig;

    StringMap<String> genericScriptContexts;

    float interactRadius;
    Vec2F walkIntoInteractBias;
    float emoteCooldown;
    Vec2F blinkInterval;
    float ageItemsEvery;
    float foodLowThreshold;
    List<PersistentStatusEffect> foodLowStatusEffects;
    List<PersistentStatusEffect> foodEmptyStatusEffects;
    List<PersistentStatusEffect> inCinematicStatusEffects;

    // Only the action using a field should report its failure.
    std::expected<Vec3B, StarException> nametagColor;
    std::expected<String, StarException> blueprintAlreadyKnown;
    std::expected<String, StarException> blueprintUnlock;
    std::expected<String, StarException> collectableUnlock;
    std::expected<List<EphemeralStatusEffect>, StarException> teleportInStatusEffects;
};

class PlayerFactory {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<PlayerFactory>, StarException>
    create(ResourceInputs<PlayerFactory> const& inputs, Root& root);
    PlayerFactory(ConstructionKey, Root& root, std::shared_ptr<PlayerConfig const> config,
                  std::shared_ptr<Rebuilder> rebuilder);

    std::shared_ptr<PlayerConfig const> config() const {
        return config_;
    }

    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException> create(
        std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts = {}) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    disk_load_player(Json const& diskStore) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    net_load_player(ByteArray const& netStore, NetCompatibilityRules rules = {}) const;
private:
    Root& root_;
    std::shared_ptr<PlayerConfig const> config_;

    std::shared_ptr<Rebuilder> rebuilder_;
};

}  // namespace Star

export module star.player_factory;

export namespace Star {
using ::Star::Rebuilder;
using ::Star::Player;
using ::Star::PlayerConfig;
using ::Star::DeploymentConfig;
using ::Star::PlayerFactory;
using ::Star::PlayerExceptionTag;
using ::Star::PlayerException;
}  // namespace Star
