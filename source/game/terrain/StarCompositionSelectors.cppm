module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;

import star.math_common;
import star.interpolation;

export module star.terrain_composition;
import star.terrain_database;

export namespace Star {

struct MaxSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<MaxSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    MaxSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;

    List<std::shared_ptr<TerrainSelector const>> sources;
};

struct MinMaxSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<MinMaxSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    MinMaxSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;

    List<std::shared_ptr<TerrainSelector const>> sources;
};

struct MixSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<MixSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters,
           TerrainDatabase const& database);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    MixSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters)
        : TerrainSelector(NAME, config, parameters) {}

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;

    std::shared_ptr<TerrainSelector const> mixSource;
    std::shared_ptr<TerrainSelector const> aSource;
    std::shared_ptr<TerrainSelector const> bSource;
};

}  // namespace Star

namespace Star {

namespace {

std::expected<void, StarException>
build_sources(List<std::shared_ptr<TerrainSelector const>>& output, Json const& config,
              TerrainSelectorParameters const& parameters, TerrainDatabase const& database) {
    auto sources = json_detail::require_field(config, "sources").and_then([](auto field) {
        return field.get().array_ref();
    });
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    output.reserve(sources->get().size());
    for (auto const& sourceConfig : sources->get()) {
        auto sourceType = json_detail::string_field(sourceConfig, "type");
        if (!sourceType)
            return std::unexpected(std::move(sourceType.error()));
        auto seedBias = sourceConfig.get<std::uint64_t>("seedBias", 0);
        if (!seedBias)
            return std::unexpected(std::move(seedBias.error()));
        auto source =
            database.create_selector_type(sourceType->get(), sourceConfig,
                                          parameters.with_seed(parameters.seed + *seedBias));
        if (!source)
            return std::unexpected(std::move(source.error()));
        output.push_back(std::move(*source));
    }
    return {};
}

}  // namespace

std::string_view const MaxSelector::NAME = "max";

std::expected<std::shared_ptr<MaxSelector>, StarException>
MaxSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                    TerrainDatabase const& database) {
    auto result = std::make_shared<MaxSelector>(ConstructionKey{}, config, parameters);
    if (auto built = build_sources(result->sources, config, parameters, database); !built)
        return std::unexpected(std::move(built.error()));
    if (!result->sources.empty()) {
        bool smoothMask = true;
        for (auto const& source : result->sources) {
            if (!source->has_continuous_density())
                return result;
            smoothMask &= source->smoothMask;
        }
        result->density = Density::Smooth;
        result->smoothMask = smoothMask;
    }
    return result;
}

namespace {

std::expected<float, StarException> sample_max(MaxSelector const& selector, auto sample) {
    float value = std::numeric_limits<float>::lowest();
    for (auto const& source : selector.sources) {
        auto next = sample(*source);
        if (!next)
            return std::unexpected(std::move(next.error()));
        value = std::max(value, *next);
    }
    return value;
}

}  // namespace

std::expected<float, StarException> MaxSelector::get(int x, int y) const {
    return sample_max(*this, [=](auto const& field) { return field.get(x, y); });
}

std::expected<float, StarException>
MaxSelector::get_cave(int x, int y, CaveContext& context) const {
    return sample_max(*this, [&](auto const& field) { return field.get_cave(x, y, context); });
}

std::expected<float, StarException> MaxSelector::continuous(float x, float y) const {
    return sample_max(*this, [=](auto const& field) { return field.continuous(x, y); });
}

std::string_view const MinMaxSelector::NAME = "minmax";

std::expected<std::shared_ptr<MinMaxSelector>, StarException>
MinMaxSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                       TerrainDatabase const& database) {
    auto result = std::make_shared<MinMaxSelector>(ConstructionKey{}, config, parameters);
    if (auto built = build_sources(result->sources, config, parameters, database); !built)
        return std::unexpected(std::move(built.error()));
    return result;
}

namespace {

std::expected<float, StarException> sample_minmax(MinMaxSelector const& selector, auto read) {
    float value = 0.0f;
    for (auto const& source : selector.sources) {
        auto sample = read(*source);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        float srcVal = *sample;
        if (value > 0 || srcVal > 0)
            value = std::max(value, srcVal);
        else
            value = std::min(value, srcVal);
    }
    return value;
}

}  // namespace

std::expected<float, StarException> MinMaxSelector::get(int x, int y) const {
    return sample_minmax(*this, [=](auto const& field) { return field.get(x, y); });
}

std::expected<float, StarException>
MinMaxSelector::get_cave(int x, int y, CaveContext& context) const {
    return sample_minmax(*this, [&](auto const& field) { return field.get_cave(x, y, context); });
}

std::string_view const MixSelector::NAME = "mix";

std::expected<std::shared_ptr<MixSelector>, StarException>
MixSelector::create(Json const& config, TerrainSelectorParameters const& parameters,
                    TerrainDatabase const& database) {
    auto result = std::make_shared<MixSelector>(ConstructionKey{}, config, parameters);
    auto readSource = [&](String const& name)
        -> std::expected<std::shared_ptr<TerrainSelector const>, StarException> {
        auto sourceConfig = config.get(name);
        if (!sourceConfig)
            return std::unexpected(std::move(sourceConfig.error()));
        auto type = sourceConfig->get<String>("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        return database.create_selector_type(*type, *sourceConfig, parameters);
    };
    auto mixSource = readSource("mixSource");
    if (!mixSource)
        return std::unexpected(std::move(mixSource.error()));
    result->mixSource = std::move(*mixSource);
    auto aSource = readSource("aSource");
    if (!aSource)
        return std::unexpected(std::move(aSource.error()));
    result->aSource = std::move(*aSource);
    auto bSource = readSource("bSource");
    if (!bSource)
        return std::unexpected(std::move(bSource.error()));
    result->bSource = std::move(*bSource);
    if (result->mixSource->smoothMask && result->aSource->has_continuous_density() &&
        result->bSource->has_continuous_density())
        result->density = Density::Smooth;
    return result;
}

namespace {

std::expected<float, StarException> sample_mix(MixSelector const& selector, auto sample) {
    auto mix = sample(*selector.mixSource);
    if (!mix)
        return std::unexpected(std::move(mix.error()));
    auto f = std::clamp(*mix, -1.0f, 1.0f);
    if (f == -1)
        return sample(*selector.aSource);
    if (f == 1)
        return sample(*selector.bSource);
    auto a = sample(*selector.aSource);
    if (!a)
        return std::unexpected(std::move(a.error()));
    auto b = sample(*selector.bSource);
    if (!b)
        return std::unexpected(std::move(b.error()));
    return lerp(f * 0.5f + 0.5f, *a, *b);
}

}  // namespace

std::expected<float, StarException> MixSelector::get(int x, int y) const {
    return sample_mix(*this, [=](auto const& field) { return field.get(x, y); });
}

std::expected<float, StarException> MixSelector::continuous(float x, float y) const {
    return sample_mix(*this, [=](auto const& field) { return field.continuous(x, y); });
}

}  // namespace Star
