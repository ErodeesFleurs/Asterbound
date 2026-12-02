import std;
import star.byte_array;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.math_common;
import star.net_compatibility;
import star.string;

import star.actor_movement_controller;
import star.assets;
import star.entity_splash;
import star.humanoid;
import star.item_descriptor;
import star.player;
import star.player_factory;
import star.rebuilder;
import star.root;
import star.status_types;

namespace Star {
namespace {

std::expected<void, StarException> read_default_descriptors(Json const& json, String const& key,
                                                            List<ItemDescriptor>& descriptors) {
    auto field = json.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return {};

    auto entries = (*field)->get().array_ptr();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    descriptors.reserve((*entries)->size());
    for (auto const& entry : **entries) {
        auto descriptor = ItemDescriptor::create(entry);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        descriptors.push_back(std::move(*descriptor));
    }
    return {};
}

}  // namespace

std::expected<DeploymentConfig, StarException> DeploymentConfig::parse(Json raw_config) {
    auto script_paths = raw_config.find("scripts");
    if (!script_paths)
        return std::unexpected(
            std::move(script_paths.error()).with_context("Reading deploymentConfig.scripts"));
    StringList scripts;
    if (*script_paths) {
        auto parsed = json_to_string_list((**script_paths).get());
        if (!parsed)
            return std::unexpected(
                std::move(parsed.error()).with_context("Reading deploymentConfig.scripts"));
        scripts = std::move(*parsed);
    }

    auto delta = raw_config.get_double("scriptDelta", 10);
    if (!delta)
        return std::unexpected(
            std::move(delta.error()).with_context("Reading deploymentConfig.scriptDelta"));
    if (!is_finite(*delta) || *delta < 0 || *delta > std::numeric_limits<unsigned>::max() ||
        std::trunc(*delta) != *delta)
        return std::unexpected(
            JsonException::format("deploymentConfig.scriptDelta must be an integer from 0 to {}",
                                  std::numeric_limits<unsigned>::max()));

    return DeploymentConfig(std::move(raw_config), std::move(scripts),
                            static_cast<unsigned>(*delta));
}

std::expected<std::shared_ptr<PlayerConfig const>, StarException>
PlayerConfig::create(Root& root, Json const& json) {
    if (auto object = json.object_ptr(); !object)
        return std::unexpected(std::move(object.error()));

    auto timing_config = json.get("humanoidTiming", {});
    if (!timing_config)
        return std::unexpected(std::move(timing_config.error()));
    auto timing = Humanoid::HumanoidTiming::create(root, *timing_config);
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    auto deployment_raw = json.get("deploymentConfig");
    if (!deployment_raw)
        return std::unexpected(std::move(deployment_raw.error()));
    auto deployment = DeploymentConfig::parse(std::move(*deployment_raw));
    if (!deployment)
        return std::unexpected(std::move(deployment.error()));
    auto config = std::make_shared<PlayerConfig>(ConstructionKey{}, std::move(*timing),
                                                 std::move(*deployment));
    auto identity_config = json.get("defaultHumanoidIdentity", {});
    if (!identity_config)
        return std::unexpected(std::move(identity_config.error()));
    auto identity = HumanoidIdentity::create(*identity_config);
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    config->default_identity = std::move(*identity);
    if (auto items = read_default_descriptors(json, "defaultItems", config->default_items); !items)
        return std::unexpected(std::move(items.error()));
    auto blueprint_config = json.find("defaultBlueprints");
    if (!blueprint_config)
        return std::unexpected(std::move(blueprint_config.error()));
    if (*blueprint_config) {
        auto blueprints = read_default_descriptors((*blueprint_config)->get(), "tier1",
                                                   config->default_blueprints);
        if (!blueprints)
            return std::unexpected(std::move(blueprints.error()));
    }
    auto bounds_config = json.get("metaBoundBox");
    if (!bounds_config)
        return std::unexpected(std::move(bounds_config.error()));
    auto bounds = json_to_rectf(*bounds_config);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    config->meta_bound_box = *bounds;
    auto movement_parameters = json.get("movementParameters");
    if (!movement_parameters)
        return std::unexpected(std::move(movement_parameters.error()));
    config->movement_parameters = std::move(*movement_parameters);
    auto zero_g_config = json.get("zeroGMovementParameters");
    if (!zero_g_config)
        return std::unexpected(std::move(zero_g_config.error()));
    for (auto const& field :
         {std::pair{std::string_view{"statusControllerSettings"},
                    std::ref(config->status_controller_settings)},
          std::pair{std::string_view{"companionsConfig"}, std::ref(config->companions_config)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = std::move(*value);
    }
    for (auto const& field :
         {std::pair{std::string_view{"footstepTiming"}, std::ref(config->footstep_timing)},
          std::pair{std::string_view{"underwaterMinWaterLevel"},
                    std::ref(config->underwater_min_water_level)},
          std::pair{std::string_view{"teleportInTime"}, std::ref(config->teleport_in_time)},
          std::pair{std::string_view{"teleportOutTime"}, std::ref(config->teleport_out_time)},
          std::pair{std::string_view{"deployInTime"}, std::ref(config->deploy_in_time)},
          std::pair{std::string_view{"deployOutTime"}, std::ref(config->deploy_out_time)}}) {
        auto value = json.get_float(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = *value;
    }
    for (auto const& field :
         {std::pair{std::string_view{"footstepSensor"}, std::ref(config->footstep_sensor)},
          std::pair{std::string_view{"underwaterSensor"}, std::ref(config->underwater_sensor)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto vector = json_to_vec2f(*value);
        if (!vector)
            return std::unexpected(std::move(vector.error()));
        field.second.get() = *vector;
    }
    auto splash_config = json.get("splashConfig");
    if (!splash_config)
        return std::unexpected(std::move(splash_config.error()));
    auto splash = EntitySplashConfig::create(root, *splash_config);
    if (!splash)
        return std::unexpected(std::move(splash.error()));
    config->splash_config = std::move(*splash);
    for (auto const& field :
         {std::pair{std::string_view{"effectsAnimator"}, std::ref(config->effects_animator)},
          std::pair{std::string_view{"bodyMaterialKind"}, std::ref(config->body_material_kind)}}) {
        auto value = json.get_string(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = std::move(*value);
    }
    auto context_config = json.get("genericScriptContexts");
    if (!context_config)
        return std::unexpected(std::move(context_config.error()));
    if (!context_config->is_null()) {
        auto contexts = context_config->object_ptr();
        if (!contexts)
            return std::unexpected(std::move(contexts.error()));
        for (auto const& entry : **contexts) {
            auto name = entry.second.to_string();
            if (!name)
                return std::unexpected(std::move(name.error()));
            config->generic_script_contexts[entry.first] = std::move(*name);
        }
    }

    auto zero_g_parameters = ActorMovementParameters::create(*zero_g_config);
    if (!zero_g_parameters)
        return std::unexpected(
            std::move(zero_g_parameters.error()).with_context("Reading zeroGMovementParameters"));
    config->zero_g_movement_parameters = std::move(*zero_g_parameters);

    for (auto const& [key, field] :
         {std::pair{std::string_view{"interactRadius"}, std::ref(config->interact_radius)},
          std::pair{std::string_view{"emoteCooldown"}, std::ref(config->emote_cooldown)},
          std::pair{std::string_view{"ageItemsEvery"}, std::ref(config->age_items_every)},
          std::pair{std::string_view{"foodLowThreshold"}, std::ref(config->food_low_threshold)}}) {
        auto value = json.get_float(key);
        if (!value)
            return std::unexpected(
                std::move(value.error()).with_context(Star::format("Reading {}", key)));
        field.get() = *value;
    }
    for (auto const& [key, field] :
         {std::pair{std::string_view{"walkIntoInteractBias"},
                    std::ref(config->walk_into_interact_bias)},
          std::pair{std::string_view{"blinkInterval"}, std::ref(config->blink_interval)}}) {
        auto value = json.get(key).and_then(json_to_vec2f);
        if (!value)
            return std::unexpected(
                std::move(value.error()).with_context(Star::format("Reading {}", key)));
        field.get() = *value;
    }
    for (auto const& [key, field] : {std::pair{std::string_view{"foodLowStatusEffects"},
                                               std::ref(config->food_low_status_effects)},
                                     std::pair{std::string_view{"foodEmptyStatusEffects"},
                                               std::ref(config->food_empty_status_effects)},
                                     std::pair{std::string_view{"inCinematicStatusEffects"},
                                               std::ref(config->in_cinematic_status_effects)}}) {
        auto entries = json.get(key).and_then([](Json const& value) { return value.array_ptr(); });
        if (!entries)
            return std::unexpected(
                std::move(entries.error()).with_context(Star::format("Reading {}", key)));
        auto& effects = field.get();
        effects.reserve((*entries)->size());
        for (auto const& entry : **entries) {
            auto effect = json_to_persistent_status_effect(entry);
            if (!effect)
                return std::unexpected(
                    std::move(effect.error()).with_context(Star::format("Reading {}", key)));
            effects.push_back(std::move(*effect));
        }
    }
    return config;
}

PlayerFactory::PlayerFactory(ConstructionKey, Root& root,
                             std::shared_ptr<PlayerConfig const> config,
                             std::shared_ptr<Rebuilder> rebuilder)
    : m_root(root),
      m_config(std::move(config)),
      m_rebuilder(std::move(rebuilder)) {}

std::expected<std::shared_ptr<PlayerFactory>, StarException> PlayerFactory::create(Root& root) {
    auto rebuilder = Rebuilder::create(root, "player");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    String const config_path = "/player.config";
    auto config = (*assets)->json(config_path).and_then([&](Json const& json) {
        return PlayerConfig::create(root, json);
    });
    if (!config)
        return std::unexpected((*assets)->with_asset_context(std::move(config.error()), config_path,
                                                             "Loading player configuration"));
    return std::make_shared<PlayerFactory>(ConstructionKey{}, root, std::move(*config),
                                           std::move(*rebuilder));
}

std::expected<std::shared_ptr<Player>, StarException> PlayerFactory::create(
    std::optional<std::reference_wrapper<StringMap<String> const>> script_contexts) const {
    return Player::create(m_root, m_config, script_contexts);
}

std::expected<std::shared_ptr<Player>, StarException>
PlayerFactory::disk_load_player(Json const& disk_store) const {
    return m_rebuilder
        ->load_with_repair(disk_store,
                           [&root = m_root, &config = m_config](Json const& store)
                               -> std::expected<std::shared_ptr<Player>, StarException> {
                               return Player::create(root, config, store);
                           });
}

std::expected<std::shared_ptr<Player>, StarException>
PlayerFactory::net_load_player(ByteArray const& net_store, NetCompatibilityRules rules) const {
    return Player::create(m_root, m_config, net_store, rules);
}

}  // namespace Star
