import std;
import star.resource_graph;
import star.json;
import star.string;
import star.format;
import star.map;

import star.particle;
import star.assets;
import star.root;

import star.particle_database;

namespace Star {

namespace {

enum class NullVariance { Reject, UseDefault };

struct ParticleDefinition {
    Particle particle;
    Particle variance;
};

std::expected<ParticleDefinition, StarException>
parse_particle_definition(Root& root, Json const& definition, String const& relativePath,
                          NullVariance nullVariance) {
    if (auto object = definition.object_ptr(); !object)
        return std::unexpected(std::move(object.error()));
    auto particle = Particle::create(root, definition, relativePath);
    if (!particle)
        return std::unexpected(std::move(particle.error()));
    auto varianceConfig = definition.find("variance");
    if (!varianceConfig)
        return std::unexpected(std::move(varianceConfig.error()));
    auto hasVariance = varianceConfig->has_value() && (nullVariance == NullVariance::Reject ||
                                                       !(*varianceConfig)->get().is_null());
    static Json const emptyVariance = JsonObject{};
    auto const& varianceDefinition = hasVariance ? (*varianceConfig)->get() : emptyVariance;
    if (auto object = varianceDefinition.object_ptr(); !object)
        return std::unexpected(std::move(object.error()));
    auto variance = Particle::create(root, varianceDefinition, relativePath);
    if (!variance)
        return std::unexpected(std::move(variance.error()));
    return ParticleDefinition{std::move(*particle), std::move(*variance)};
}

}  // namespace

std::expected<std::shared_ptr<ParticleConfig>, StarException>
ParticleConfig::create(Root& root, Json const& config) {
    auto kind = config.get<String>("kind");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    auto definition = config.query("definition");
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto parsed = parse_particle_definition(root, *definition, "", NullVariance::UseDefault);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return std::make_shared<ParticleConfig>(ConstructionKey{}, root, std::move(*kind),
                                            std::move(parsed->particle),
                                            std::move(parsed->variance));
}

String const& ParticleConfig::kind() const {
    return kind_;
}

Particle ParticleConfig::instance() const {
    auto particle = particle_;
    particle.apply_variance(root_, variance_);
    return particle;
}

std::expected<std::shared_ptr<ParticleDatabase>, StarException>
ParticleDatabase::create(ResourceInputs<ParticleDatabase> const& inputs, Root& root) {
    auto result = std::make_shared<ParticleDatabase>(ConstructionKey{}, root);
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan_extension("particle");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& file : files->get()) {
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto json = assets.json(file.string());
            if (!json)
                return std::unexpected(std::move(json.error()));
            // Keep the legacy base for relative particle paths independent of attribution.
            AssetReferenceScope scope(assets.origin(file.string()));
            auto config = ParticleConfig::create(root, *json);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto key = (*config)->kind().to_lower();
            if (!key)
                return std::unexpected(std::move(key.error()));
            if (!result->configs_.try_emplace(std::move(*key), std::move(*config)).second)
                return std::unexpected(StarException(
                    Star::format("Duplicate particle asset kind Name {}. configfile {}",
                                 (*config)->kind(), file.string())));
            return {};
        }();
        if (!loaded)
            return std::unexpected(assets.with_asset_context(std::move(loaded.error()),
                                                             file.string(), "Loading particle"));
    }
    return result;
}

std::expected<std::shared_ptr<ParticleConfig>, StarException>
ParticleDatabase::config(String const& kind) const {
    auto found = find_config_(kind);
    if (!found)
        return std::unexpected(std::move(found.error()));
    return found->get();
}

std::expected<std::reference_wrapper<std::shared_ptr<ParticleConfig> const>, StarException>
ParticleDatabase::find_config_(String const& kind) const {
    auto key = kind.to_lower();
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (auto config = configs_.find_ref(*key))
        return *config;
    return std::unexpected(
        MapException::format("Unknown particle definition with kind {}.", kind));
}

std::expected<ParticleVariantCreator, StarException>
ParticleDatabase::particle_creator(Json const& kindOrConfig, String const& relativePath) const {
    if (kindOrConfig.is_type(Json::Type::String)) {
        auto name = kindOrConfig.string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto registered = find_config_(**name);
        if (!registered)
            return std::unexpected(std::move(registered.error()));
        return ParticleVariantCreator([config = registered->get()] { return config->instance(); });
    }
    auto definition =
        parse_particle_definition(root_, kindOrConfig, relativePath, NullVariance::Reject);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return make_particle_variant_creator(root_, std::move(definition->particle),
                                         std::move(definition->variance));
}

std::expected<Particle, StarException>
ParticleDatabase::particle(Json const& kindOrConfig, String const& relativePath) const {
    if (kindOrConfig.is_type(Json::Type::String)) {
        auto name = kindOrConfig.string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto registered = find_config_(**name);
        if (!registered)
            return std::unexpected(std::move(registered.error()));
        return registered->get()->instance();
    }
    auto definition =
        parse_particle_definition(root_, kindOrConfig, relativePath, NullVariance::Reject);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    definition->particle.apply_variance(root_, definition->variance);
    return std::move(definition->particle);
}

}  // namespace Star
