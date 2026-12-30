module;
import std;
import star.format;
import star.json;
import star.json_schema;
import star.string;
import star.json_extra;

import star.ordered_map;
import star.lru_cache;
import star.bi_map;
import star.random;
import star.perlin;
import star.game_types;
import star.math_common;

export module star.terrain_island_surface;
import star.terrain_database;

import star.static_random;
export namespace Star {

struct IslandColumn {
    float topLevel;
    float bottomLevel;
};

struct IslandSurfaceSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<IslandSurfaceSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    IslandSurfaceSelector(ConstructionKey, Json const& config,
                          TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_in_column(int x, int y, Column& column) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;

    [[nodiscard]] std::expected<IslandColumn, StarException> generate_column(int x) const;

    mutable HashLruCache<int, IslandColumn> columnCache;
    mutable std::mutex columnCacheMutex;

    PerlinF islandHeight;
    PerlinF islandDepth;
    PerlinF islandDecision;

    float islandTaperPoint;
    float islandElevation;

    float layerBaseHeight;
    int worldWidth;
};

}  // namespace Star

namespace Star {

std::string_view const IslandSurfaceSelector::NAME = "islandSurface";

std::expected<std::shared_ptr<IslandSurfaceSelector>, StarException>
IslandSurfaceSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    auto result = std::make_shared<IslandSurfaceSelector>(ConstructionKey{}, config, parameters);
    result->layerBaseHeight = parameters.baseHeight;
    if (!parameters.worldWidth || !std::in_range<int>(parameters.worldWidth))
        return std::unexpected(TerrainException("Invalid island surface world width"));
    result->worldWidth = static_cast<int>(parameters.worldWidth);
    using namespace json_fields;
    constexpr auto SPEC =
        json_read_schema(read_required("islandElevation", &IslandSurfaceSelector::islandElevation),
                         read_required("islandTaperPoint",
                                       &IslandSurfaceSelector::islandTaperPoint));
    if (auto fields = SPEC.read_into(config, *result); !fields)
        return std::unexpected(std::move(fields.error()));
    auto readFunction = [&](String const& name) -> std::expected<PerlinF, StarException> {
        auto functionConfig = config.get<JsonObject>(name);
        if (!functionConfig)
            return std::unexpected(std::move(functionConfig.error()));
        return PerlinF::create(*functionConfig,
                               static_random_u64(parameters.seed, parameters.baseHeight, name));
    };
    auto height = readFunction("islandHeight");
    if (!height)
        return std::unexpected(std::move(height.error()));
    result->islandHeight = std::move(*height);
    auto depth = readFunction("islandDepth");
    if (!depth)
        return std::unexpected(std::move(depth.error()));
    result->islandDepth = std::move(*depth);
    auto decision = readFunction("islandDecision");
    if (!decision)
        return std::unexpected(std::move(decision.error()));
    result->islandDecision = std::move(*decision);
    return result;
}

std::expected<IslandColumn, StarException> IslandSurfaceSelector::generate_column(int x) const {
    auto const [noiseX, noiseY] = wrapped_noise_point(x, worldWidth);

    IslandColumn newCol;
    auto decision = islandDecision.get(noiseX, noiseY);
    if (!decision)
        return std::unexpected(std::move(decision.error()));
    float thisIslandDecision = *decision;
    if (thisIslandDecision > 0) {
        float taperFactor =
            thisIslandDecision < islandTaperPoint
                ? static_cast<float>(
                      std::sin((0.5 * std::numbers::pi * thisIslandDecision) / islandTaperPoint))
                : 1.0f;
        auto height = islandHeight.get(noiseX, noiseY);
        if (!height)
            return std::unexpected(std::move(height.error()));
        newCol.topLevel = islandElevation + layerBaseHeight + taperFactor * *height;
        auto depth = islandDepth.get(noiseX, noiseY);
        if (!depth)
            return std::unexpected(std::move(depth.error()));
        newCol.bottomLevel = islandElevation + layerBaseHeight - taperFactor * *depth;
    } else {
        newCol.topLevel = layerBaseHeight;
        newCol.bottomLevel = layerBaseHeight;
    }

    return newCol;
}

std::expected<float, StarException> IslandSurfaceSelector::get(int x, int y) const {
    Column column;
    return get_in_column(x, y, column);
}

std::expected<float, StarException>
IslandSurfaceSelector::get_cave(int x, int y, CaveContext& context) const {
    for (auto& entry : context.islands)
        if (entry.owner && &entry.owner->get() == this && entry.x == x)
            return get_in_column(x, y, entry.column);
    auto& entry = context.islands[context.nextIsland++ % context.islands.size()];
    entry = {std::cref(*this), x, {}};
    return get_in_column(x, y, entry.column);
}

std::expected<float, StarException>
IslandSurfaceSelector::get_in_column(int x, int y, Column& column) const {
    if (!column.islandLevels) {
        std::lock_guard lock(columnCacheMutex);
        if (auto cached = columnCache.find_ref(x))
            column.islandLevels.emplace(cached->get().topLevel, cached->get().bottomLevel);
    }
    if (!column.islandLevels) {
        auto levels = generate_column(x);
        if (!levels)
            return std::unexpected(std::move(levels.error()));
        column.islandLevels.emplace(levels->topLevel, levels->bottomLevel);
        std::lock_guard lock(columnCacheMutex);
        (void)columnCache.get(x, [&levels](int) { return *levels; });
    }
    auto [top, bottom] = *column.islandLevels;
    return (top - bottom) / 2 - std::abs((top + bottom) / 2 - static_cast<float>(y));
}

}  // namespace Star
