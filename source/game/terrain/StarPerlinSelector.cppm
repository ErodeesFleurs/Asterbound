module;
import std;
import star.format;
import star.json;
import star.json_schema;
import star.string;
import star.string_view;

import star.bi_map;
import star.random;
import star.perlin;

export module star.terrain_perlin;
import star.terrain_database;

export namespace Star {

struct PerlinSelector : TerrainSelector {
    static std::string_view const NAME;

    [[nodiscard]] static std::expected<std::shared_ptr<PerlinSelector>, StarException>
    create(Json const& config, TerrainSelectorParameters const& parameters);
private:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    PerlinSelector(ConstructionKey, Json const& config, TerrainSelectorParameters const& parameters,
                   PerlinF value, float x, float y)
        : TerrainSelector(NAME, config, parameters),
          function(std::move(value)),
          xInfluence(x),
          yInfluence(y) {
        auto band = noise_band(function, xInfluence, yInfluence);
        if (band == NoiseBand::Smooth || band == NoiseBand::Gentle)
            density = Density::Smooth;
        smoothMask = band == NoiseBand::Gentle;
        if (band != NoiseBand::Unsafe && function.amplitude() != 0 && function.octaves()) {
            // For cubic Perlin, unit gradients and |fade'| <= 1.5, |fade''| <= 6
            // bound either pure second derivative by 24. Linear interpolation
            // error is <= h²/8 times that bound; add both axes and all octaves.
            float fx = function.frequency() * x, fy = function.frequency() * y;
            float amplitude = std::abs(function.amplitude());
            float curvature = 0, rounding = 0;
            for (unsigned i = 0; i < function.octaves(); ++i) {
                if (std::max(std::abs(fx), std::abs(fy)) > 0.05f)
                    return;
                curvature += 3 * amplitude * (fx * fx + fy * fy);
                rounding += 0.02f * amplitude;
                if (i + 1 < function.octaves()) {
                    amplitude /= function.alpha();
                    fx *= function.beta();
                    fy *= function.beta();
                }
            }
            caveMargins_ = {16 * curvature + rounding, 4 * curvature + rounding};
        }
    }

    [[nodiscard]] std::expected<float, StarException> get(int x, int y) const override;
    [[nodiscard]] std::expected<float, StarException> continuous(float x, float y) const override;
    [[nodiscard]] std::expected<float, StarException>
    get_cave(int x, int y, CaveContext& context) const override;

    PerlinF function;

    float xInfluence;
    float yInfluence;
private:
    std::array<float, 2> caveMargins_{};
};

}  // namespace Star

namespace Star {

std::string_view const PerlinSelector::NAME = "perlin";

std::expected<std::shared_ptr<PerlinSelector>, StarException>
PerlinSelector::create(Json const& config, TerrainSelectorParameters const& parameters) {
    RandomSource random(parameters.seed);
    auto functionName = config.get<String>("function");
    if (!functionName)
        return std::unexpected(std::move(functionName.error()));
    auto type = enum_value<PERLIN_TYPE_NAMES>(StringView(*functionName));
    if (!type)
        return std::unexpected(std::move(type.error()));
    using namespace json_fields;
    struct Noise {
        double octaves, freq, amp, bias, alpha, beta;
    } noise;
    constexpr auto SPEC =
        json_read_schema(read_required("octaves", &Noise::octaves),
                         read_required("freq", &Noise::freq), read_required("amp", &Noise::amp),
                         read_defaulted("bias", &Noise::bias, 0.0),
                         read_defaulted("alpha", &Noise::alpha, 2.0),
                         read_defaulted("beta", &Noise::beta, 2.0));
    if (auto fields = SPEC.read_into(config, noise); !fields)
        return std::unexpected(std::move(fields.error()));
    auto function = PerlinF::create(*type, noise.octaves, noise.freq, noise.amp, noise.bias,
                                    noise.alpha, noise.beta, random.next_u64());
    if (!function)
        return std::unexpected(std::move(function.error()));
    struct Influence {
        float x, y;
    } influence;
    constexpr auto AXES = json_read_schema(read_defaulted("xInfluence", &Influence::x, 1.0f),
                                           read_defaulted("yInfluence", &Influence::y, 1.0f));
    if (auto fields = AXES.read_into(config, influence); !fields)
        return std::unexpected(std::move(fields.error()));
    return std::make_shared<PerlinSelector>(ConstructionKey{}, config, parameters,
                                            std::move(*function), influence.x, influence.y);
}

std::expected<float, StarException> PerlinSelector::get(int x, int y) const {
    return PerlinSelector::continuous(static_cast<float>(x), static_cast<float>(y));
}

std::expected<float, StarException> PerlinSelector::continuous(float x, float y) const {
    return function.get(x * xInfluence, y * yInfluence);
}

std::expected<float, StarException>
PerlinSelector::get_cave(int x, int y, CaveContext& context) const {
    auto exact = [&] {
        if (context.stats) {
            ++context.stats->get().exact;
            ++context.stats->get().noise;
        }
        return get(x, y);
    };
    // Bound coordinate rounding across the octave chain. Never approximate a
    // field that will be summed with another field or compared to a nonzero level.
    if (!context.signOnly || caveMargins_[0] == 0 || x < -16384 || x >= 16384 || y < -16384 ||
        y >= 16384) {
        if (!context.batch || function.type() != PerlinType::Perlin)
            return exact();
        int bottom = y & ~3;
        auto& column = context.column(*this, x, bottom);
        if (!column.owner) {
            std::array<float, 4> xs, ys;
            xs.fill(static_cast<float>(x) * xInfluence);
            for (int i = 0; i < 4; ++i)
                ys[i] = static_cast<float>(bottom + i) * yInfluence;
            auto values = function.get4(xs, ys);
            if (!values)
                return exact();
            column.owner = *this;
            column.x = x;
            column.y = bottom;
            column.values = *values;
            if (context.stats) {
                context.stats->get().noise += 4;
                ++context.stats->get().batches;
            }
        }
        if (context.stats)
            ++context.stats->get().exact;
        return column.values[y - bottom];
    }

    int left = x & ~3, bottom = y & ~3;
    auto& grid = [&]() -> CaveContext::Grid& {
        for (auto& entry : context.grids)
            if (entry.owner && &entry.owner->get() == this && entry.x == left &&
                entry.y == bottom)
                return entry;
        // A tall vertical scan can evict an entire column before the next
        // x arrives. Carry the common edge in either traversal direction.
        auto& entry = context.grids[context.nextGrid++ % context.grids.size()];
        entry.ready = 0;
        for (auto const& adjacent : context.grids) {
            if (!adjacent.ready || adjacent.x != left || &adjacent.owner->get() != this ||
                std::abs(adjacent.y - bottom) != 4)
                continue;
            int src = adjacent.y < bottom ? 6 : 0;
            int dst = 6 - src;
            for (int i = 0; i < 3; ++i) {
                if (adjacent.ready & (1u << (src + i))) {
                    entry.values[dst + i] = adjacent.values[src + i];
                    entry.ready |= 1u << (dst + i);
                }
            }
        }
        entry.owner = *this;
        entry.x = left;
        entry.y = bottom;
        return entry;
    }();

    if (!grid.ready) {
        float const x0 = static_cast<float>(left) * xInfluence;
        float const x1 = static_cast<float>(left + 4) * xInfluence;
        float const y0 = static_cast<float>(bottom) * yInfluence;
        float const y1 = static_cast<float>(bottom + 4) * yInfluence;
        auto corners = function.get4({x0, x1, x0, x1}, {y0, y0, y1, y1});
        if (!corners)
            return exact();
        for (unsigned i = 0; i < 4; ++i) {
            unsigned slot = (i % 2) * 2 + (i / 2) * 6;
            grid.values[slot] = (*corners)[i];
            grid.ready |= 1u << slot;
        }
        if (context.stats) {
            context.stats->get().nodes += 4;
            context.stats->get().noise += 4;
            ++context.stats->get().batches;
        }
    }
    auto node = [&](int u, int v) -> std::optional<float> {
        auto slot = u / 2 + 3 * (v / 2);
        unsigned bit = 1u << slot;
        if (!(grid.ready & bit)) {
            auto value = get(left + u, bottom + v);
            if (!value)
                return {};
            grid.values[slot] = *value;
            grid.ready |= bit;
            if (context.stats) {
                ++context.stats->get().nodes;
                ++context.stats->get().noise;
            }
        }
        return grid.values[slot];
    };

    int dx = x - left, dy = y - bottom;
    for (int level = 0; level != 2; ++level) {
        int step = 4 >> level;
        int u = dx & -step, v = dy & -step;
        auto a = node(u, v);
        auto b = node(u + step, v);
        auto c = node(u, v + step);
        auto d = node(u + step, v + step);
        if (!a || !b || !c || !d)
            return exact();
        float const spacing = static_cast<float>(step);
        float const tx = static_cast<float>(dx - u) / spacing;
        float const ty = static_cast<float>(dy - v) / spacing;
        float lo = *a + tx * (*b - *a), hi = *c + tx * (*d - *c);
        float estimate = lo + ty * (hi - lo);
        if (std::abs(estimate) > caveMargins_[level]) {
            if (context.stats)
                ++(level ? context.stats->get().refined : context.stats->get().coarse);
            return estimate;
        }
    }
    // A thin channel can pass between like-signed corners. Resolve the actual
    // tile when neither spacing separates its density from the zero contour.
    if (((dx | dy) & 1) == 0) {
        if (context.stats)
            ++context.stats->get().exact;
        return grid.values[dx / 2 + 3 * (dy / 2)];
    }
    return exact();
}

}  // namespace Star
