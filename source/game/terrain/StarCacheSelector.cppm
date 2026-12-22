module;
import std;
import star.format;
import star.string;
import star.json;

import star.ordered_map;
import star.lru_cache;
import star.vector;

export module star.terrain_cache;
import star.terrain_database;

export namespace Star {

struct CacheSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<CacheSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    CacheSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;

    std::shared_ptr<TerrainSelector const> source;
    mutable HashLruCache<Vec2I, float> cache;
    mutable std::mutex cacheMutex;
};

}  // namespace Star

namespace Star {

std::string_view const CacheSelector::NAME = "cache";

std::expected<std::shared_ptr<CacheSelector>, StarException>
CacheSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                      TerrainDatabase const& database) {
    auto result = std::make_shared<CacheSelector>(ConstructionKey{}, config, parameters);
    auto sourceConfig = json_detail::require_field(config, "source");
    if (!sourceConfig)
        return std::unexpected(std::move(sourceConfig.error()));
    auto sourceType = json_detail::string_field(sourceConfig->get(), "type");
    if (!sourceType)
        return std::unexpected(std::move(sourceType.error()));
    auto seedBias = sourceConfig->get().get<std::uint64_t>("seedBias", 0);
    if (!seedBias)
        return std::unexpected(std::move(seedBias.error()));
    TerrainSelectorParameters sourceParameters = parameters;
    sourceParameters.seed += *seedBias;
    auto source =
        database.create_selector_type(sourceType->get(), sourceConfig->get(), sourceParameters);
    if (!source)
        return std::unexpected(std::move(source.error()));
    result->source = std::move(*source);
    auto cacheSize = config.get<std::uint64_t>("lruCacheSize", 20000);
    if (!cacheSize)
        return std::unexpected(std::move(cacheSize.error()));
    result->cache.set_capacity(*cacheSize);
    return result;
}

std::expected<float, StarException> CacheSelector::get(int x, int y) const {
    Vec2I key(x, y);
    {
        std::lock_guard lock(cacheMutex);
        if (auto cached = cache.find_ref(key))
            return cached->get();
    }

    auto value = source->get(x, y);
    if (!value)
        return std::unexpected(std::move(value.error()));
    {
        // The source value is pure; publish it after computing without holding lock.
        std::lock_guard lock(cacheMutex);
        (void)cache.get(key, [&value](Vec2I const&) { return *value; });
    }
    return *value;
}

}  // namespace Star
