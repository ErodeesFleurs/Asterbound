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
import star.status_types;

import star.entity_splash;

namespace Star {

class Root;

class Rebuilder;
class Player;

struct PlayerExceptionTag {
    static constexpr std::string_view name() {
        return "PlayerException";
    }
};
using PlayerException = StarError<PlayerExceptionTag, StarException>;

class DeploymentConfig {
public:
    [[nodiscard]] static std::expected<DeploymentConfig, StarException> parse(Json raw_config);

    [[nodiscard]] Json const& raw_config() const noexcept {
        return m_raw_config;
    }
    [[nodiscard]] StringList const& scripts() const noexcept {
        return m_scripts;
    }
    [[nodiscard]] unsigned update_delta() const noexcept {
        return m_update_delta;
    }
private:
    DeploymentConfig(Json&& raw_config, StringList&& scripts, unsigned update_delta)
        : m_raw_config(std::move(raw_config)),
          m_scripts(std::move(scripts)),
          m_update_delta(update_delta) {}

    Json m_raw_config;
    StringList m_scripts;
    unsigned m_update_delta;
};

// The player has a large number of shared config states, so this is a shared
// config object to hold them.
struct PlayerConfig {
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    PlayerConfig(ConstructionKey, Humanoid::HumanoidTiming&& timing, DeploymentConfig&& deployment)
        : humanoid_timing(std::move(timing)),
          deployment_config(std::move(deployment)) {}

    [[nodiscard]] static std::expected<std::shared_ptr<PlayerConfig const>, StarException>
    create(Root& root, Json const& json);

    HumanoidIdentity default_identity;
    Humanoid::HumanoidTiming humanoid_timing;

    List<ItemDescriptor> default_items;
    List<ItemDescriptor> default_blueprints;

    RectF meta_bound_box;

    Json movement_parameters;
    ActorMovementParameters zero_g_movement_parameters;
    Json status_controller_settings;

    float footstep_timing;
    Vec2F footstep_sensor;

    Vec2F underwater_sensor;
    float underwater_min_water_level;

    String effects_animator;

    float teleport_in_time;
    float teleport_out_time;

    float deploy_in_time;
    float deploy_out_time;

    String body_material_kind;

    EntitySplashConfig splash_config;

    Json companions_config;

    DeploymentConfig const deployment_config;

    StringMap<String> generic_script_contexts;

    float interact_radius;
    Vec2F walk_into_interact_bias;
    float emote_cooldown;
    Vec2F blink_interval;
    float age_items_every;
    float food_low_threshold;
    List<PersistentStatusEffect> food_low_status_effects;
    List<PersistentStatusEffect> food_empty_status_effects;
    List<PersistentStatusEffect> in_cinematic_status_effects;
};

class PlayerFactory {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<PlayerFactory>, StarException>
    create(Root& root);
    PlayerFactory(ConstructionKey, Root& root, std::shared_ptr<PlayerConfig const> config,
                  std::shared_ptr<Rebuilder> rebuilder);

    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException> create(
        std::optional<std::reference_wrapper<StringMap<String> const>> script_contexts = {}) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    disk_load_player(Json const& disk_store) const;
    [[nodiscard]] std::expected<std::shared_ptr<Player>, StarException>
    net_load_player(ByteArray const& net_store, NetCompatibilityRules rules = {}) const;
private:
    Root& m_root;
    std::shared_ptr<PlayerConfig const> m_config;

    std::shared_ptr<Rebuilder> m_rebuilder;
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
