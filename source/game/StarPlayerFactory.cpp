import std;
import star.byte_array;
import star.format;
import star.json;
import star.json_codec;
import star.rect;
import star.vector;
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
import star.resource_graph;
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

std::expected<DeploymentConfig, StarException> DeploymentConfig::parse(Json rawConfig) {
    auto scriptPaths = rawConfig.find("scripts");
    if (!scriptPaths)
        return std::unexpected(
            std::move(scriptPaths.error()).with_context("Reading deploymentConfig.scripts"));
    StringList scripts;
    if (*scriptPaths) {
        auto parsed = json_decode<StringList>((**scriptPaths).get());
        if (!parsed)
            return std::unexpected(
                std::move(parsed.error()).with_context("Reading deploymentConfig.scripts"));
        scripts = std::move(*parsed);
    }

    auto delta = rawConfig.get<double>("scriptDelta", 10);
    if (!delta)
        return std::unexpected(
            std::move(delta.error()).with_context("Reading deploymentConfig.scriptDelta"));
    if (!is_finite(*delta) || *delta < 0 || *delta > std::numeric_limits<unsigned>::max() ||
        std::trunc(*delta) != *delta)
        return std::unexpected(
            JsonException::format("deploymentConfig.scriptDelta must be an integer from 0 to {}",
                                  std::numeric_limits<unsigned>::max()));

    return DeploymentConfig(std::move(rawConfig), std::move(scripts),
                            static_cast<unsigned>(*delta));
}

std::expected<std::shared_ptr<PlayerConfig const>, StarException>
PlayerConfig::create(Root& root, Json const& json, std::shared_ptr<AssetOrigin const> origin) {
    if (auto object = json.object_ptr(); !object)
        return std::unexpected(std::move(object.error()));

    auto timingConfig = json.get("humanoidTiming", {});
    if (!timingConfig)
        return std::unexpected(std::move(timingConfig.error()));
    auto timing = Humanoid::HumanoidTiming::create(root, *timingConfig);
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    auto deploymentRaw = json.get("deploymentConfig");
    if (!deploymentRaw)
        return std::unexpected(std::move(deploymentRaw.error()));
    auto deployment = DeploymentConfig::parse(std::move(*deploymentRaw));
    if (!deployment)
        return std::unexpected(std::move(deployment.error()));
    auto config = std::make_shared<PlayerConfig>(ConstructionKey{}, std::move(*timing),
                                                 std::move(*deployment));
    config->publication = root.content().publication();
    config->origin = std::move(origin);
    auto identityConfig = json.get("defaultHumanoidIdentity", {});
    if (!identityConfig)
        return std::unexpected(std::move(identityConfig.error()));
    auto identity = HumanoidIdentity::create(*identityConfig);
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    config->defaultIdentity = std::move(*identity);
    if (auto items = read_default_descriptors(json, "defaultItems", config->defaultItems); !items)
        return std::unexpected(std::move(items.error()));
    auto blueprintConfig = json.find("defaultBlueprints");
    if (!blueprintConfig)
        return std::unexpected(std::move(blueprintConfig.error()));
    if (*blueprintConfig) {
        auto blueprints =
            read_default_descriptors((*blueprintConfig)->get(), "tier1", config->defaultBlueprints);
        if (!blueprints)
            return std::unexpected(std::move(blueprints.error()));
    }
    auto bounds = json.get<RectF>("metaBoundBox");
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    config->metaBoundBox = *bounds;
    auto movementParameters = json.get("movementParameters");
    if (!movementParameters)
        return std::unexpected(std::move(movementParameters.error()));
    config->movementParameters = std::move(*movementParameters);
    auto zeroGConfig = json.get("zeroGMovementParameters");
    if (!zeroGConfig)
        return std::unexpected(std::move(zeroGConfig.error()));
    for (auto const& field :
         {std::pair{std::string_view{"statusControllerSettings"},
                    std::ref(config->statusControllerSettings)},
          std::pair{std::string_view{"companionsConfig"}, std::ref(config->companionsConfig)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = std::move(*value);
    }
    for (auto const& field :
         {std::pair{std::string_view{"footstepTiming"}, std::ref(config->footstepTiming)},
          std::pair{std::string_view{"underwaterMinWaterLevel"},
                    std::ref(config->underwaterMinWaterLevel)},
          std::pair{std::string_view{"teleportInTime"}, std::ref(config->teleportInTime)},
          std::pair{std::string_view{"teleportOutTime"}, std::ref(config->teleportOutTime)},
          std::pair{std::string_view{"deployInTime"}, std::ref(config->deployInTime)},
          std::pair{std::string_view{"deployOutTime"}, std::ref(config->deployOutTime)}}) {
        auto value = json.get<float>(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = *value;
    }
    for (auto const& field :
         {std::pair{std::string_view{"footstepSensor"}, std::ref(config->footstepSensor)},
          std::pair{std::string_view{"underwaterSensor"}, std::ref(config->underwaterSensor)}}) {
        auto value = json.get(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto vector = value->as<Vec2F>();
        if (!vector)
            return std::unexpected(std::move(vector.error()));
        field.second.get() = *vector;
    }
    auto splashConfig = json.get("splashConfig");
    if (!splashConfig)
        return std::unexpected(std::move(splashConfig.error()));
    auto splash = EntitySplashConfig::create(root, *splashConfig);
    if (!splash)
        return std::unexpected(std::move(splash.error()));
    config->splashConfig = std::move(*splash);
    for (auto const& field :
         {std::pair{std::string_view{"effectsAnimator"}, std::ref(config->effectsAnimator)},
          std::pair{std::string_view{"bodyMaterialKind"}, std::ref(config->bodyMaterialKind)}}) {
        auto value = json.get<String>(field.first);
        if (!value)
            return std::unexpected(std::move(value.error()));
        field.second.get() = std::move(*value);
    }
    auto contextConfig = json.get("genericScriptContexts");
    if (!contextConfig)
        return std::unexpected(std::move(contextConfig.error()));
    if (!contextConfig->is_null()) {
        auto contexts = contextConfig->object_ptr();
        if (!contexts)
            return std::unexpected(std::move(contexts.error()));
        for (auto const& entry : **contexts) {
            auto name = entry.second.as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            config->genericScriptContexts[entry.first] = std::move(*name);
        }
    }

    auto zeroGParameters = ActorMovementParameters::create(*zeroGConfig);
    if (!zeroGParameters)
        return std::unexpected(
            std::move(zeroGParameters.error()).with_context("Reading zeroGMovementParameters"));
    config->zeroGMovementParameters = std::move(*zeroGParameters);

    for (auto const& [key, field] :
         {std::pair{std::string_view{"interactRadius"}, std::ref(config->interactRadius)},
          std::pair{std::string_view{"emoteCooldown"}, std::ref(config->emoteCooldown)},
          std::pair{std::string_view{"ageItemsEvery"}, std::ref(config->ageItemsEvery)},
          std::pair{std::string_view{"foodLowThreshold"}, std::ref(config->foodLowThreshold)}}) {
        auto value = json.get<float>(key);
        if (!value)
            return std::unexpected(
                std::move(value.error()).with_context(Star::format("Reading {}", key)));
        field.get() = *value;
    }
    for (auto const& [key, field] :
         {std::pair{std::string_view{"walkIntoInteractBias"},
                    std::ref(config->walkIntoInteractBias)},
          std::pair{std::string_view{"blinkInterval"}, std::ref(config->blinkInterval)}}) {
        auto value = json.get(key).and_then(json_decode<Vec2F>);
        if (!value)
            return std::unexpected(
                std::move(value.error()).with_context(Star::format("Reading {}", key)));
        field.get() = *value;
    }
    for (auto const& [key, field] : {std::pair{std::string_view{"foodLowStatusEffects"},
                                               std::ref(config->foodLowStatusEffects)},
                                     std::pair{std::string_view{"foodEmptyStatusEffects"},
                                               std::ref(config->foodEmptyStatusEffects)},
                                     std::pair{std::string_view{"inCinematicStatusEffects"},
                                               std::ref(config->inCinematicStatusEffects)}}) {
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

    auto read = [&](String const& key, auto decode) -> decltype(decode(json)) {
        auto value = json_detail::require_field(json, key);
        if (!value)
            return std::unexpected(
                AssetException(Star::format("Could not read JSON value /player.config:{}", key),
                               value.error()));
        return decode(value->get()).transform_error([&](StarException error) {
            return std::move(error).with_context(Star::format("Reading /player.config:{}", key));
        });
    };
    auto message = [](Json const& value) { return value.as<String>(); };
    config->nametagColor = read("nametagColor", json_decode<Vec3B>);
    config->blueprintAlreadyKnown = read("blueprintAlreadyKnown", message);
    config->blueprintUnlock = read("blueprintUnlock", message);
    config->collectableUnlock = read("collectableUnlock", message);
    config->teleportInStatusEffects = read("teleportInStatusEffects", [](Json const& value) {
        return json_to_list<EphemeralStatusEffect>(value, json_to_ephemeral_status_effect);
    });
    return config;
}

PlayerFactory::PlayerFactory(ConstructionKey, Root& root,
                             std::shared_ptr<PlayerConfig const> config,
                             std::shared_ptr<Rebuilder> rebuilder)
    : root_(root),
      config_(std::move(config)),
      rebuilder_(std::move(rebuilder)) {}

std::expected<std::shared_ptr<PlayerFactory>, StarException>
PlayerFactory::create(ResourceInputs<PlayerFactory> const& inputs, Root& root) {
    auto const& assets = inputs.get<Assets>();
    auto rebuilder = Rebuilder::create(assets, root, "player");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    String const configPath = "/player.config";
    auto config = assets.json(configPath).and_then([&](Json const& json) {
        return PlayerConfig::create(root, json, assets.origin(configPath));
    });
    if (!config)
        return std::unexpected(assets.with_asset_context(std::move(config.error()), configPath,
                                                         "Loading player configuration"));
    return std::make_shared<PlayerFactory>(ConstructionKey{}, root, std::move(*config),
                                           std::move(*rebuilder));
}

std::expected<std::shared_ptr<Player>, StarException> PlayerFactory::create(
    std::optional<std::reference_wrapper<StringMap<String> const>> scriptContexts) const {
    return Player::create(root_, config_, scriptContexts);
}

std::expected<std::shared_ptr<Player>, StarException>
PlayerFactory::disk_load_player(Json const& diskStore) const {
    return rebuilder_
        ->load_with_repair(diskStore,
                           [&root = root_, &config = config_](Json const& store)
                               -> std::expected<std::shared_ptr<Player>, StarException> {
                               return Player::create(root, config, store);
                           });
}

std::expected<std::shared_ptr<Player>, StarException>
PlayerFactory::net_load_player(ByteArray const& netStore, NetCompatibilityRules rules) const {
    return Player::create(root_, config_, netStore, rules);
}

}  // namespace Star
