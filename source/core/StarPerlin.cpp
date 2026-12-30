import std;
import star.format;
import star.math_common;
import star.perlin;
import star.random;
import star.simd;

namespace Star {
template <finite_classifiable Float>
Float Perlin<Float>::s_curve_(Float t) {
    return t * t * (3.0 - 2.0 * t);
}

template <finite_classifiable Float>
auto Perlin<Float>::lattice_axis_(Float const& coordinate) -> LatticeAxis {
    Float value = coordinate;
    constexpr Float LOWER = std::numeric_limits<int>::min();
    if (!(value >= LOWER && value < -LOWER)) [[unlikely]] {
        if (!is_finite(value))
            return {-1, 0, 0, 0};
        value = std::fmod(value, Float(SAMPLE_SIZE));
    }
    // Match the packed lanes without a floor libcall. At INT_MIN the
    // conversion is exact, so the correction cannot underflow.
    int cell = static_cast<int>(value);
    cell -= value < static_cast<Float>(cell);
    Float offset = value - cell;
    int lo = cell & (SAMPLE_SIZE - 1);
    return {lo, (lo + 1) & (SAMPLE_SIZE - 1), offset, Float(offset - 1.0)};
}

template <finite_classifiable Float>
std::expected<Float, StarException> Perlin<Float>::get(Float const& x) const {
    return sample_(std::array{x});
}

template <finite_classifiable Float>
std::expected<Float, StarException> Perlin<Float>::get(Float const& x, Float const& y) const {
    return sample_(std::array{x, y});
}

template <finite_classifiable Float>
std::expected<Float, StarException> Perlin<Float>::get(Float const& x, Float const& y,
                                                       Float const& z) const {
    return sample_(std::array{x, y, z});
}

// Terrain arithmetic is part of the seed contract, including on FMA targets.
namespace perlin_detail {
template <typename T>
T blend(T t, T a, T b) {
    return a + t * (b - a);
}

// Match the legacy scalar float kernel: subtract the left dot before adding
// the right y product, and subtract the lower row before adding the upper step.
// Letting fast-math regroup either difference makes terrain depend on batching.
template <typename T>
struct Row {
    T base, step;
};

template <typename T>
Row<T> gradient_row(T sx, T nearX, T farX, T dy, std::array<T, 2> const& g,
                    std::array<T, 2> const& h) {
    T base = nearX * g[0] + dy * g[1];
    return {base, sx * ((farX * h[0] - base) + dy * h[1])};
}

template <typename T>
T blend_rows(T sy, Row<T> lower, Row<T> upper) {
    T value = lower.base + lower.step;
    return value + sy * ((upper.base - value) + upper.step);
}
}  // namespace perlin_detail

template <finite_classifiable Float>
std::expected<std::array<float, 4>, StarException>
Perlin<Float>::get4(std::array<float, 4> const& xs, std::array<float, 4> const& ys) const
requires std::same_as<Float, float>
{
    auto scalar = [&]() -> std::expected<std::array<float, 4>, StarException> {
        std::array<float, 4> result;
        for (unsigned lane = 0; lane < result.size(); ++lane) {
            auto value = get(xs[lane], ys[lane]);
            if (!value)
                return std::unexpected(std::move(value.error()));
            result[lane] = *value;
        }
        return result;
    };
    if (!simd::NATIVE_128 || parameters_.type_ != PerlinType::Perlin)
        return scalar();

    using Four = simd::RawFloat4;
    using simd::Int4;
    struct Axis {
        Int4 lo, hi;
        Four nearOffset, farOffset;
    };
    auto lattice = [](Four point) {
        Int4 cell = __builtin_convertvector(point, Int4);
        // A true lane is -1: correct truncation to floor for negative fractions.
        cell += point < __builtin_convertvector(cell, Four);
        Int4 lo = cell & (SAMPLE_SIZE - 1);
        Four offset = point - __builtin_convertvector(cell, Four);
        return Axis{lo, (lo + 1) & (SAMPLE_SIZE - 1), offset, offset - 1.0f};
    };
    auto curve = [](Four t) {
        // s_curve_ rounds the square in float, then evaluates the cubic in double.
        using Wide = double __attribute__((vector_size(32)));
        Wide value =
            __builtin_convertvector(t * t, Wide) * (3.0 - 2.0 * __builtin_convertvector(t, Wide));
        return __builtin_convertvector(value, Four);
    };

    Four px = std::bit_cast<Four>(xs), py = std::bit_cast<Four>(ys), sum{};
    float scale = 1, factor = parameters_.frequency_;
    for (unsigned octave = 0; octave < parameters_.octaves_; ++octave) {
        {
            px *= factor;
            py *= factor;
            // No out-of-range conversion, even under fast-math. Let lattice_axis_
            // handle wide finite coordinates and report nonfinite inputs as usual.
            constexpr float LIMIT = 0x1p31f;
            Int4 valid = (px >= -LIMIT) & (px < LIMIT) & (py >= -LIMIT) & (py < LIMIT);
            if (__builtin_reduce_or(~valid)) [[unlikely]]
                return scalar();
        }
        auto x = lattice(px), y = lattice(py);
        auto const& t = *tables_;
        auto permute = [&](Int4 index) {
            return Int4{t.p[index[0]], t.p[index[1]], t.p[index[2]], t.p[index[3]]};
        };
        auto gradient = [&](Int4 index) {
            Int4 g = permute(index);
            auto const& a = t.g2[g[0]];
            auto const& b = t.g2[g[1]];
            auto const& c = t.g2[g[2]];
            auto const& d = t.g2[g[3]];
            return std::array{Four{a[0], b[0], c[0], d[0]}, Four{a[1], b[1], c[1], d[1]}};
        };
        Int4 i = permute(x.lo), j = permute(x.hi);
        Four sx = curve(x.nearOffset);
        auto row = [&](Int4 by, Four ry) {
            return perlin_detail::gradient_row(sx, x.nearOffset, x.farOffset, ry, gradient(i + by),
                                               gradient(j + by));
        };
        auto lower = row(y.lo, y.nearOffset), upper = row(y.hi, y.farOffset);
        Four value = perlin_detail::blend_rows(curve(y.nearOffset), lower, upper);
        sum += value / scale;
        scale *= parameters_.alpha_;
        factor = parameters_.beta_;
    }
    return std::bit_cast<std::array<float, 4>>(sum * parameters_.amplitude_ + parameters_.bias_);
}

template <finite_classifiable Float>
template <std::size_t dimension>
requires(dimension >= 1 && dimension <= 3)
std::expected<Float, StarException>
Perlin<Float>::sample_(std::array<Float, dimension> const& point) const {
    switch (parameters_.type_) {
        case PerlinType::Perlin:
            return sample_octaves_<PerlinType::Perlin>(point);
        case PerlinType::Billow:
            return sample_octaves_<PerlinType::Billow>(point);
        case PerlinType::RidgedMulti:
            return sample_octaves_<PerlinType::RidgedMulti>(point);
        default:
            return std::unexpected(PerlinException("::get called on uninitialized Perlin"));
    }
}

template <finite_classifiable Float>
Float Perlin<Float>::noise_(std::array<LatticeAxis, 1> const& axes) const {
    auto const& x = axes[0];
    auto const& t = *tables_;
    Float u = x.nearOffset * t.g1[t.p[x.lo]];
    Float v = x.farOffset * t.g1[t.p[x.hi]];
    return perlin_detail::blend(s_curve_(x.nearOffset), u, v);
}

template <finite_classifiable Float>
Float Perlin<Float>::noise_(std::array<LatticeAxis, 2> const& axes) const {
    auto const& [x, y] = axes;
    auto const& t = *tables_;
    int i = t.p[x.lo], j = t.p[x.hi];
    Float sx = s_curve_(x.nearOffset);
    constexpr bool PACKED = std::same_as<Float, float>;
    auto row = [&](int by, Float ry) {
        auto const& g = t.g2[t.p[i + by]];
        auto const& h = t.g2[t.p[j + by]];
        if constexpr (PACKED) {
            return perlin_detail::gradient_row(sx, x.nearOffset, x.farOffset, ry, g, h);
        } else {
            Float u = x.nearOffset * g[0] + ry * g[1];
            Float v = x.farOffset * h[0] + ry * h[1];
            return perlin_detail::blend(sx, u, v);
        }
    };
    auto lower = row(y.lo, y.nearOffset), upper = row(y.hi, y.farOffset);
    if constexpr (PACKED) {
        return perlin_detail::blend_rows(s_curve_(y.nearOffset), lower, upper);
    } else {
        // Preserve the legacy double kernel's grouping of the final cubic blend.
        Float delta = upper - lower;
        Float t = y.nearOffset;
        return lower + (t * (3.0 - 2.0 * t)) * (t * delta);
    }
}

template <finite_classifiable Float>
Float Perlin<Float>::noise_(std::array<LatticeAxis, 3> const& axes) const {
    auto const& [x, y, z] = axes;
    auto const& t = *tables_;
    int i = t.p[x.lo], j = t.p[x.hi];
    int b00 = t.p[i + y.lo], b10 = t.p[j + y.lo];
    int b01 = t.p[i + y.hi], b11 = t.p[j + y.hi];
    Float sx = s_curve_(x.nearOffset), sy = s_curve_(y.nearOffset);
    auto plane = [&]<bool far>(int bz, Float rz) {
        auto row = [&]<bool first>(int left, int right, Float ry) {
            auto const& g = t.g3[left + bz];
            auto const& h = t.g3[right + bz];
            Float u = x.nearOffset * g[0] + ry * g[1] + rz * g[2];
            if constexpr (std::same_as<Float, float> && far && first) {
                // This corner's legacy float dot difference added y and z separately.
                return u + sx * (((x.farOffset * h[0] - u) + ry * h[1]) + rz * h[2]);
            } else {
                Float v = x.farOffset * h[0] + ry * h[1] + rz * h[2];
                return perlin_detail::blend(sx, u, v);
            }
        };
        return perlin_detail::blend(sy, row.template operator()<true>(b00, b10, y.nearOffset),
                                    row.template operator()<false>(b01, b11, y.farOffset));
    };
    return perlin_detail::blend(s_curve_(z.nearOffset),
                                plane.template operator()<false>(z.lo, z.nearOffset),
                                plane.template operator()<true>(z.hi, z.farOffset));
}

template <finite_classifiable Float>
auto Perlin<Float>::make_tables_(std::uint64_t seed) -> std::unique_ptr<Tables> {
    auto tables = std::make_unique_for_overwrite<Tables>();
    RandomSource random(seed);
    auto component = [&] {
        return static_cast<Float>(
                   static_cast<std::int64_t>(random.uniform_uint(2uz * SAMPLE_SIZE)) -
                   SAMPLE_SIZE) /
               SAMPLE_SIZE;
    };
    auto normalize = []<std::size_t size>(std::array<Float, size>& gradient)
    requires(size == 2 || size == 3)
    {
        Float squared = gradient[0] * gradient[0] + gradient[1] * gradient[1];
        if constexpr (size == 3)
            squared += gradient[2] * gradient[2];
        Float length = std::sqrt(squared);
        if (length == 0) {
            gradient.fill(0);
            gradient[0] = 1;
        } else {
            // Round the reciprocal once per gradient on every target.
            Float inverse = Float(1) / length;
            for (Float& value : gradient)
                value *= inverse;
        }
    };
    for (int i = 0; i < SAMPLE_SIZE; ++i) {
        tables->p[i] = i;
        tables->g1[i] = component();
        for (Float& value : tables->g2[i])
            value = component();
        normalize(tables->g2[i]);
        for (Float& value : tables->g3[i])
            value = component();
        normalize(tables->g3[i]);
    }
    // The full-range draws (not Fisher–Yates) are part of the seed format.
    for (int i = SAMPLE_SIZE - 1; i > 0; --i)
        std::swap(tables->p[i], tables->p[random.uniform_uint(SAMPLE_SIZE - 1)]);
    std::copy_n(tables->p.begin(), SAMPLE_SIZE, tables->p.begin() + SAMPLE_SIZE);
    std::copy_n(tables->g3.begin(), SAMPLE_SIZE, tables->g3.begin() + SAMPLE_SIZE);
    return tables;
}

template <finite_classifiable Float>
template <PerlinType mode, std::size_t dimension>
requires(dimension >= 1 && dimension <= 3)
std::expected<Float, StarException>
Perlin<Float>::sample_octaves_(std::array<Float, dimension> point) const {
    Float sum = 0, scale = 1, weight = 1;
    Float factor = parameters_.frequency_;
    for (unsigned octave = 0; octave < parameters_.octaves_; ++octave) {
        std::array<LatticeAxis, dimension> axes;
        for (std::size_t axis = 0; axis < dimension; ++axis) {
            point[axis] *= factor;
            axes[axis] = lattice_axis_(point[axis]);
            if (axes[axis].lo < 0) [[unlikely]]
                return std::unexpected(PerlinException("Nonfinite Perlin sampling coordinate"));
        }
        Float value = noise_(axes);
        if constexpr (mode == PerlinType::Billow) {
            value = 2.0 * std::fabs(value) - 1.0;
        } else if constexpr (mode == PerlinType::RidgedMulti) {
            value = parameters_.offset_ - std::fabs(value);
            value *= value;
            value *= weight;
            weight = std::clamp<Float>(value * parameters_.gain_, 0.0, 1.0);
        }
        sum += value / scale;
        scale *= parameters_.alpha_;
        factor = parameters_.beta_;
    }
    if constexpr (mode == PerlinType::Billow)
        return (sum + 0.5) * parameters_.amplitude_ + parameters_.bias_;
    else if constexpr (mode == PerlinType::RidgedMulti)
        return ((sum * 1.25) - 1.0) * parameters_.amplitude_ + parameters_.bias_;
    else
        return sum * parameters_.amplitude_ + parameters_.bias_;
}

template class Perlin<float>;
template class Perlin<double>;
}  // namespace Star
