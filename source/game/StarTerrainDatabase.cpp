import std;
import star.asset_path;
import star.assets;
import star.format;
import star.json;
import star.math_common;
import star.perlin;
import star.random;
import star.string;

import star.terrain_database;
import star.terrain_basic;
import star.terrain_composition;
import star.terrain_transform;
import star.terrain_perlin;
import star.terrain_island_surface;
import star.terrain_ridge_blocks;
import star.terrain_karst_cave;
import star.terrain_worm_cave;
import star.terrain_cache;

namespace Star {

TerrainSelectorParameters::TerrainSelectorParameters(RandomService& random) {
    seed = random.next_u64();
    worldWidth = 0;
    baseHeight = 0;
    commonality = 1.0f;
}

std::expected<TerrainSelectorParameters, StarException>
TerrainSelectorParameters::create(Json const& v) {
    TerrainSelectorParameters result;
    auto worldWidth = v.get<std::uint64_t>("worldWidth");
    if (!worldWidth)
        return std::unexpected(std::move(worldWidth.error()));
    result.worldWidth = *worldWidth;
    auto baseHeight = v.get<float>("baseHeight");
    if (!baseHeight)
        return std::unexpected(std::move(baseHeight.error()));
    result.baseHeight = *baseHeight;
    auto seed = v.get<std::uint64_t>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    result.seed = *seed;
    auto commonality = v.get<float>("commonality");
    if (!commonality)
        return std::unexpected(std::move(commonality.error()));
    result.commonality = *commonality;
    return result;
}

Json TerrainSelectorParameters::to_json() const {
    return JsonObject{{"worldWidth", worldWidth},
                      {"baseHeight", baseHeight},
                      {"seed", seed},
                      {"commonality", commonality}};
}

TerrainSelectorParameters TerrainSelectorParameters::with_seed(std::uint64_t seed) const {
    TerrainSelectorParameters copy = *this;
    copy.seed = seed;
    return copy;
}

TerrainSelectorParameters TerrainSelectorParameters::with_commonality(float commonality) const {
    TerrainSelectorParameters copy = *this;
    copy.commonality = commonality;
    return copy;
}

TerrainSelector::TerrainSelector(String type, Json config, TerrainSelectorParameters parameters)
    : type(std::move(type)),
      config(std::move(config)),
      parameters(std::move(parameters)) {}

TerrainSelector::~TerrainSelector() = default;

void TerrainSelector::CaveStats::merge(CaveStats const& other) {
    foreground += other.foreground;
    background += other.background;
    shared += other.shared;
    worm += other.worm;
    karst += other.karst;
    sectorHits += other.sectorHits;
    sectorBuilds += other.sectorBuilds;
    noise += other.noise;
    batches += other.batches;
    nodes += other.nodes;
    coarse += other.coarse;
    refined += other.refined;
    exact += other.exact;
}

std::expected<float, StarException> TerrainSelector::continuous(float, float) const {
    return std::unexpected(TerrainException::format("No continuous terrain field for '{}'", type));
}

std::expected<TerrainSelector::DensityPoint, StarException>
TerrainSelector::density_point(int, int, Column&) const {
    return std::unexpected(TerrainException::format("No warped terrain field for '{}'", type));
}

TerrainSelector::NoiseBand TerrainSelector::noise_band(PerlinF const& noise, float const& x,
                                                        float const& y) {
    // Perlin already validates its scalar parameters. Keep unusual transforms,
    // nonlinear kernels and growing octave amplitudes on the original path.
    if (noise.type() != PerlinType::Perlin || !is_finite(x) || !is_finite(y) ||
        std::abs(x) > 8 || std::abs(y) > 8 || std::abs(noise.frequency()) > 1 ||
        std::abs(noise.amplitude()) > 512 || std::abs(noise.bias()) > 4096 ||
        noise.octaves() > 8 ||
        (noise.octaves() > 1 && (noise.alpha() < 1 || noise.alpha() > 4 ||
                                 std::abs(noise.beta()) > 4)))
        return NoiseBand::Unsafe;

    // Screen every active octave in tile space, not just the base frequency.
    // Zero-amplitude axes contribute only bias, even with a high nominal frequency.
    float frequency = std::abs(noise.frequency()) * std::max(std::abs(x), std::abs(y));
    float amplitude = std::abs(noise.amplitude());
    float variation = 0;
    for (unsigned i = 0; i < noise.octaves() && amplitude != 0; ++i) {
        if (frequency > 0.04f)
            return NoiseBand::Rough;
        variation += frequency * amplitude;
        if (i + 1 < noise.octaves()) {
            frequency *= std::abs(noise.beta());
            amplitude /= noise.alpha();
        }
    }
    if (variation > 4)
        return NoiseBand::Rough;
    // A slowly varying but large-amplitude signal can still switch between
    // the two saturated ends of a mix in just one or two tiles.
    return variation <= 0.125f ? NoiseBand::Gentle : NoiseBand::Smooth;
}

std::expected<std::shared_ptr<TerrainDatabase>, StarException>
TerrainDatabase::create(Assets const& assets) {
    auto result = std::make_shared<TerrainDatabase>(ConstructionKey{});
    auto indexFile = [&](String const& path, String const& type,
                         bool composed) -> std::expected<void, StarException> {
        auto config = assets.json(path);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto name = config->get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto selectorType = std::cref(type);
        if (composed) {
            auto configuredType = json_detail::string_field(*config, "type");
            if (!configuredType)
                return std::unexpected(std::move(configuredType.error()));
            selectorType = *configuredType;
        }
        auto [entry, inserted] =
            result->terrainSelectors_.try_emplace(std::move(*name), selectorType.get(),
                                                  std::move(*config));
        if (!inserted)
            return std::unexpected(
                TerrainException::format("Duplicate {}terrain generator name '{}'",
                                         composed ? "composed " : "", entry->first));
        return {};
    };

    // The extension determines the selector type; retain scan and seed order.
    auto scanFiles = [&](String const& type, bool composed) -> std::expected<void, StarException> {
        auto files = assets.scan_extension(type);
        if (!files)
            return std::unexpected(std::move(files.error()));
        auto queued = assets.queue_jsons(files->get());
        if (!queued)
            return std::unexpected(std::move(queued.error()));
        for (auto const& path : files->get()) {
            if (auto indexed = indexFile(path.string(), type, composed); !indexed)
                return std::unexpected(assets.with_asset_context(std::move(indexed.error()),
                                                                 path.string(),
                                                                 "Loading terrain configuration"));
        }
        return {};
    };
    for (std::string_view type :
         {KarstCaveSelector::NAME, WormCaveSelector::NAME, RidgeBlocksSelector::NAME}) {
        auto scanned = scanFiles(type, false);
        if (!scanned)
            return std::unexpected(std::move(scanned.error()));
    }
    auto composed = scanFiles("terrain", true);
    if (!composed)
        return std::unexpected(std::move(composed.error()));
    return result;
}

std::expected<std::shared_ptr<TerrainSelector const>, StarException>
TerrainDatabase::create_named_selector(String const& name,
                                       TerrainSelectorParameters const& parameters) const {
    if (auto config = terrainSelectors_.find_ref(name))
        return create_selector_type(config->get().type, config->get().parameters, parameters);
    return std::unexpected(TerrainException(Star::format("No such terrain selector '{}'", name)));
}

Json TerrainDatabase::store_selector(std::shared_ptr<TerrainSelector const> const& selector) const {
    if (!selector)
        return {};

    return JsonObject{{"type", selector->type},
                      {"config", selector->config},
                      {"parameters", selector->parameters.to_json()}};
}

std::expected<std::shared_ptr<TerrainSelector const>, StarException>
TerrainDatabase::load_selector(Json const& store) const {
    if (store.is_null())
        return std::shared_ptr<TerrainSelector const>{};
    auto type = json_detail::string_field(store, "type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto config = json_detail::require_field(store, "config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto storedParameters = json_detail::require_field(store, "parameters");
    if (!storedParameters)
        return std::unexpected(std::move(storedParameters.error()));
    auto parameters = TerrainSelectorParameters::create(storedParameters->get());
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return create_selector_type(type->get(), config->get(), *parameters);
}

std::expected<std::shared_ptr<TerrainSelector const>, StarException>
TerrainDatabase::create_selector_type(String const& type, Json const& config,
                                      TerrainSelectorParameters const& parameters) const {
    if (type == WormCaveSelector::NAME)
        return WormCaveSelector::create(config, parameters);
    else if (type == KarstCaveSelector::NAME)
        return KarstCaveSelector::create(config, parameters);
    else if (type == ConstantSelector::NAME)
        return ConstantSelector::create(config, parameters);
    else if (type == MaxSelector::NAME)
        return MaxSelector::create(config, parameters, *this);
    else if (type == MinMaxSelector::NAME)
        return MinMaxSelector::create(config, parameters, *this);
    else if (type == IslandSurfaceSelector::NAME)
        return IslandSurfaceSelector::create(config, parameters);
    else if (type == FlatSurfaceSelector::NAME)
        return FlatSurfaceSelector::create(config, parameters);
    else if (type == DisplacementSelector::NAME)
        return DisplacementSelector::create(config, parameters, *this);
    else if (type == RotateSelector::NAME)
        return RotateSelector::create(config, parameters, *this);
    else if (type == MixSelector::NAME)
        return MixSelector::create(config, parameters, *this);
    else if (type == PerlinSelector::NAME)
        return PerlinSelector::create(config, parameters);
    else if (type == RidgeBlocksSelector::NAME)
        return RidgeBlocksSelector::create(config, parameters);
    else if (type == CacheSelector::NAME)
        return CacheSelector::create(config, parameters, *this);
    return std::unexpected(
        TerrainException(Star::format("Unknown terrain selector type '{}'", type)));
}

}  // namespace Star
