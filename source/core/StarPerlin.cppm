module;
import std;
import star.format;
import star.json;
import star.string;
import star.string_view;

import star.bi_map;
import star.interpolation;
import star.random;
import star.simd;

import star.math_common;
namespace Star {

struct PerlinExceptionTag {
    static constexpr std::string_view name() {
        return "PerlinException";
    }
};
using PerlinException = StarError<PerlinExceptionTag, StarException>;

enum class PerlinType { Uninitialized, Perlin, Billow, RidgedMulti };
inline constexpr auto PERLIN_TYPE_NAMES = sorted_enum_names(std::array{
    std::pair{PerlinType::Uninitialized, std::string_view("uninitialized")},
    std::pair{PerlinType::Perlin, std::string_view("perlin")},
    std::pair{PerlinType::Billow, std::string_view("billow")},
    std::pair{PerlinType::RidgedMulti, std::string_view("ridgedMulti")},
});
static_assert(valid_enum_names<PERLIN_TYPE_NAMES>());

template <finite_classifiable Float>
class Perlin {
public:
    static constexpr int SAMPLE_SIZE = 512;

    // Parsed independently of the seed so immutable configurations can be reused.
    class Parameters {
        friend class Perlin;
    public:
        Parameters() = default;
    private:
        PerlinType type_ = PerlinType::Uninitialized;
        unsigned octaves_ = 0;
        Float frequency_ = 0;
        Float amplitude_ = 0;
        Float bias_ = 0;
        Float alpha_ = 0;
        Float beta_ = 0;
        Float offset_ = 0;
        Float gain_ = 0;
    };

    Perlin() = default;
    Perlin(Parameters const& parameters, std::uint64_t seed);
    [[nodiscard]] static std::expected<Parameters, StarException>
    parse_parameters(Json const& config);
    [[nodiscard]] static std::expected<Perlin, StarException>
    create(PerlinType type, double const& octaves, double const& frequency, double const& amplitude,
           double const& bias, double const& alpha, double const& beta, std::uint64_t seed);
    [[nodiscard]] static std::expected<Perlin, StarException> create(Json const& config,
                                                                     std::uint64_t seed);
    [[nodiscard]] static std::expected<Perlin, StarException> create(Json const& config);

    [[nodiscard]] static std::expected<Parameters, StarException>
    make_parameters(PerlinType type, double const& octaves, double const& frequency,
                    double const& amplitude, double const& bias, double const& alpha,
                    double const& beta, double const& offset = 1, double const& gain = 2);

    Perlin(Perlin const& other);
    Perlin(Perlin&& other) noexcept;
    Perlin& operator=(Perlin const& other);
    Perlin& operator=(Perlin&& other) noexcept;
    [[nodiscard]] std::expected<Float, StarException> get(Float const& x) const;
    [[nodiscard]] std::expected<Float, StarException> get(Float const& x, Float const& y) const;
    [[nodiscard]] std::expected<Float, StarException> get(Float const& x, Float const& y,
                                                          Float const& z) const;
    [[nodiscard]] std::expected<std::array<float, 4>, StarException>
    get4(std::array<float, 4> const& xs, std::array<float, 4> const& ys) const
    requires std::same_as<Float, float>;

    PerlinType type() const noexcept {
        return parameters_.type_;
    }
    unsigned octaves() const noexcept {
        return parameters_.octaves_;
    }
    Float frequency() const noexcept {
        return parameters_.frequency_;
    }
    Float amplitude() const noexcept {
        return parameters_.amplitude_;
    }
    Float bias() const noexcept {
        return parameters_.bias_;
    }
    Float alpha() const noexcept {
        return parameters_.alpha_;
    }
    Float beta() const noexcept {
        return parameters_.beta_;
    }

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
private:
    struct LatticeAxis {
        int lo, hi;
        Float nearOffset, farOffset;
    };

    static Float s_curve_(Float t);
    static LatticeAxis lattice_axis_(Float const& coordinate);
    Float noise_(std::array<LatticeAxis, 1> const& axes) const;
    Float noise_(std::array<LatticeAxis, 2> const& axes) const;
    Float noise_(std::array<LatticeAxis, 3> const& axes) const;

    // Only permutation and 3D gradients are indexed by the sum of two lattice indices.
    struct Tables {
        std::array<int, 2uz * SAMPLE_SIZE> p;
        std::array<Float, SAMPLE_SIZE> g1;
        std::array<std::array<Float, 2>, SAMPLE_SIZE> g2;
        std::array<std::array<Float, 3>, 2uz * SAMPLE_SIZE> g3;
    };

    static std::unique_ptr<Tables> make_tables_(std::uint64_t seed);

    template <std::size_t dimension>
    requires(dimension >= 1 && dimension <= 3)
    std::expected<Float, StarException> sample_(std::array<Float, dimension> const& point) const;

    template <PerlinType mode, std::size_t dimension>
    requires(dimension >= 1 && dimension <= 3)
    std::expected<Float, StarException> sample_octaves_(std::array<Float, dimension> point) const;

    Parameters parameters_;
    std::uint64_t seed_ = 0;
    std::unique_ptr<Tables> tables_;
};

using PerlinF = Perlin<float>;
using PerlinD = Perlin<double>;

template <finite_classifiable Float>
Float Perlin<Float>::s_curve_(Float t) {
    return t * t * (3.0 - 2.0 * t);
}

// Range-test before floor-to-int conversion, including NaN under fast-math.
#pragma float_control(precise, on, push)

template <finite_classifiable Float>
auto Perlin<Float>::lattice_axis_(Float const& coordinate) -> LatticeAxis {
    Float value = coordinate;
    constexpr Float LOWER = std::numeric_limits<int>::min();
    if (!(value >= LOWER && value < -LOWER)) [[unlikely]] {
        if (!is_finite(value))
            return {-1, 0, 0, 0};
        value = std::fmod(value, Float(SAMPLE_SIZE));
    }
    int cell = static_cast<int>(std::floor(value));
    Float offset = value - cell;
    int lo = cell & (SAMPLE_SIZE - 1);
    return {lo, (lo + 1) & (SAMPLE_SIZE - 1), offset, Float(offset - 1.0)};
}
#pragma float_control(pop)

template <finite_classifiable Float>
Perlin<Float>::Perlin(Parameters const& parameters, std::uint64_t seed)
    : parameters_(parameters),
      seed_(parameters.type_ == PerlinType::Uninitialized ? 0 : seed),
      tables_(parameters.octaves_ ? make_tables_(seed) : nullptr) {}

template <finite_classifiable Float>
auto Perlin<Float>::make_parameters(PerlinType type, double const& octaves, double const& frequency,
                                    double const& amplitude, double const& bias,
                                    double const& alpha, double const& beta, double const& offset,
                                    double const& gain)
    -> std::expected<Parameters, StarException> {
    auto finite = classify_finite(octaves, frequency, amplitude, bias, alpha, beta, offset, gain);
    if (std::ranges::find(finite, false) != finite.end())
        return std::unexpected(PerlinException("Perlin parameters must be finite"));
    // Existing JSON and selector inputs truncate nonnegative fractional octaves.
    if (octaves < 0 || octaves >= static_cast<double>(std::numeric_limits<int>::max()) + 1)
        return std::unexpected(PerlinException("Perlin octave count is out of range"));
    if constexpr (std::same_as<Float, float>) {
        constexpr double LIMIT = std::numeric_limits<Float>::max();
        if (std::abs(frequency) > LIMIT || std::abs(amplitude) > LIMIT || std::abs(bias) > LIMIT ||
            std::abs(alpha) > LIMIT || std::abs(beta) > LIMIT || std::abs(offset) > LIMIT ||
            std::abs(gain) > LIMIT)
            return std::unexpected(PerlinException("Perlin parameter exceeds the scalar range"));
    }
    Parameters result;
    switch (type) {
        case PerlinType::Uninitialized:
            return result;
        case PerlinType::Perlin:
        case PerlinType::Billow:
        case PerlinType::RidgedMulti:
            break;
        default:
            return std::unexpected(PerlinException("Unknown Perlin type"));
    }
    result.type_ = type;
    result.octaves_ = static_cast<unsigned>(octaves);
    result.frequency_ = static_cast<Float>(frequency);
    result.amplitude_ = static_cast<Float>(amplitude);
    result.bias_ = static_cast<Float>(bias);
    result.alpha_ = static_cast<Float>(alpha);
    result.beta_ = static_cast<Float>(beta);
    result.offset_ = static_cast<Float>(offset);
    result.gain_ = static_cast<Float>(gain);
    if (result.octaves_ > 1 && result.alpha_ == 0)
        return std::unexpected(PerlinException("Multiple Perlin octaves require a nonzero alpha"));
    return result;
}

template <finite_classifiable Float>
auto Perlin<Float>::parse_parameters(Json const& config)
    -> std::expected<Parameters, StarException> {
    auto typeName = config.get<String>("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = enum_value<PERLIN_TYPE_NAMES>(StringView(*typeName));
    if (!type)
        return std::unexpected(std::move(type.error()));
    // Older world templates serialized indeterminate noise parameters for this placeholder.
    if (*type == PerlinType::Uninitialized)
        return Parameters{};
    auto octaves = config.get<double>("octaves", 1);
    if (!octaves)
        return std::unexpected(std::move(octaves.error()));
    auto frequency = config.get<double>("frequency", 1);
    if (!frequency)
        return std::unexpected(std::move(frequency.error()));
    auto amplitude = config.get<double>("amplitude", 1);
    if (!amplitude)
        return std::unexpected(std::move(amplitude.error()));
    auto bias = config.get<double>("bias", 0);
    if (!bias)
        return std::unexpected(std::move(bias.error()));
    auto alpha = config.get<double>("alpha", 2);
    if (!alpha)
        return std::unexpected(std::move(alpha.error()));
    auto beta = config.get<double>("beta", 2);
    if (!beta)
        return std::unexpected(std::move(beta.error()));
    auto offset = config.get<double>("offset", 1);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    auto gain = config.get<double>("gain", 2);
    if (!gain)
        return std::unexpected(std::move(gain.error()));
    return make_parameters(*type, *octaves, *frequency, *amplitude, *bias, *alpha, *beta, *offset,
                           *gain);
}

template <finite_classifiable Float>
std::expected<Perlin<Float>, StarException>
Perlin<Float>::create(PerlinType type, double const& octaves, double const& frequency,
                      double const& amplitude, double const& bias, double const& alpha,
                      double const& beta, std::uint64_t seed) {
    auto parameters = make_parameters(type, octaves, frequency, amplitude, bias, alpha, beta, 1, 2);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return std::expected<Perlin, StarException>(std::in_place, *parameters, seed);
}

template <finite_classifiable Float>
std::expected<Perlin<Float>, StarException> Perlin<Float>::create(Json const& config,
                                                                  std::uint64_t seed) {
    auto parameters = parse_parameters(config);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return std::expected<Perlin, StarException>(std::in_place, *parameters, seed);
}

template <finite_classifiable Float>
std::expected<Perlin<Float>, StarException> Perlin<Float>::create(Json const& config) {
    auto seed = config.get<std::uint64_t>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    return create(config, *seed);
}

template <finite_classifiable Float>
Perlin<Float>::Perlin(Perlin const& other)
    : parameters_(other.parameters_),
      seed_(other.seed_),
      tables_(other.tables_ ? std::make_unique<Tables>(*other.tables_) : nullptr) {}

template <finite_classifiable Float>
Perlin<Float>::Perlin(Perlin&& other) noexcept
    : parameters_(std::exchange(other.parameters_, Parameters{})),
      seed_(std::exchange(other.seed_, 0)),
      tables_(std::move(other.tables_)) {}

template <finite_classifiable Float>
Perlin<Float>& Perlin<Float>::operator=(Perlin const& other) {
    if (this != &other) {
        if (!other.tables_)
            tables_.reset();
        else if (tables_)
            *tables_ = *other.tables_;
        else
            tables_ = std::make_unique<Tables>(*other.tables_);
        parameters_ = other.parameters_;
        seed_ = other.seed_;
    }
    return *this;
}

template <finite_classifiable Float>
Perlin<Float>& Perlin<Float>::operator=(Perlin&& other) noexcept {
    if (this != &other) {
        parameters_ = std::exchange(other.parameters_, Parameters{});
        seed_ = std::exchange(other.seed_, 0);
        tables_ = std::move(other.tables_);
    }
    return *this;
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

namespace perlin_detail {
// FMA targets retain their original scalar terrain kernel for all lanes.
#if defined(__ARM_FEATURE_FMA) || defined(__FMA__)
inline constexpr bool PACKED_2D = false;
#else
inline constexpr bool PACKED_2D = simd::NATIVE_128;
#endif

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
#pragma clang fp reassociate(off) contract(off)
    T base = nearX * g[0] + dy * g[1];
    return {base, sx * ((farX * h[0] - base) + dy * h[1])};
}

template <typename T>
T blend_rows(T sy, Row<T> lower, Row<T> upper) {
#pragma clang fp reassociate(off) contract(off)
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
    if (!perlin_detail::PACKED_2D || parameters_.type_ != PerlinType::Perlin)
        return scalar();

    using Four = simd::RawFloat4;
    using simd::Int4;
    struct Axis {
        Int4 lo, hi;
        Four nearOffset, farOffset;
    };
    auto lattice = [](Four point) {
#pragma float_control(precise, on)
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
#pragma float_control(precise, on)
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
        {
            // Packed division must not turn into a reciprocal estimate.
#pragma float_control(precise, on)
            sum += value / scale;
        }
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
std::expected<Json, StarException> Perlin<Float>::to_json() const {
    auto type = enum_name<PERLIN_TYPE_NAMES>(parameters_.type_);
    if (!type)
        return std::unexpected(std::move(type.error()));
    return JsonObject{{"seed", seed_},
                      {"octaves", parameters_.octaves_},
                      {"frequency", parameters_.frequency_},
                      {"amplitude", parameters_.amplitude_},
                      {"bias", parameters_.bias_},
                      {"alpha", parameters_.alpha_},
                      {"beta", parameters_.beta_},
                      {"offset", parameters_.offset_},
                      {"gain", parameters_.gain_},
                      {"type", String(*type)}};
}

template <finite_classifiable Float>
Float Perlin<Float>::noise_(std::array<LatticeAxis, 1> const& axes) const {
    auto const& x = axes[0];
    auto const& t = *tables_;
    Float u = x.nearOffset * t.g1[t.p[x.lo]];
    Float v = x.farOffset * t.g1[t.p[x.hi]];
    return lerp(s_curve_(x.nearOffset), u, v);
}

template <finite_classifiable Float>
Float Perlin<Float>::noise_(std::array<LatticeAxis, 2> const& axes) const {
    auto const& [x, y] = axes;
    auto const& t = *tables_;
    int i = t.p[x.lo], j = t.p[x.hi];
    Float sx = s_curve_(x.nearOffset);
    constexpr bool packed = std::same_as<Float, float> && perlin_detail::PACKED_2D;
    auto row = [&](int by, Float ry) {
        auto const& g = t.g2[t.p[i + by]];
        auto const& h = t.g2[t.p[j + by]];
        if constexpr (packed) {
            return perlin_detail::gradient_row(sx, x.nearOffset, x.farOffset, ry, g, h);
        } else {
            Float u = x.nearOffset * g[0] + ry * g[1];
            Float v = x.farOffset * h[0] + ry * h[1];
            return lerp(sx, u, v);
        }
    };
    auto lower = row(y.lo, y.nearOffset), upper = row(y.hi, y.farOffset);
    if constexpr (packed) {
        return perlin_detail::blend_rows(s_curve_(y.nearOffset), lower, upper);
    } else if constexpr (std::same_as<Float, double>) {
        // Preserve the legacy double kernel's grouping of the final cubic blend.
        Float delta = upper - lower;
        {
#pragma clang fp reassociate(off)
            Float t = y.nearOffset;
            return lower + (t * (3.0 - 2.0 * t)) * (t * delta);
        }
    } else {
        return lerp(s_curve_(y.nearOffset), lower, upper);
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
#pragma clang fp reassociate(off)
                return u + sx * (((x.farOffset * h[0] - u) + ry * h[1]) + rz * h[2]);
            } else {
                Float v = x.farOffset * h[0] + ry * h[1] + rz * h[2];
                return lerp(sx, u, v);
            }
        };
        return lerp(sy, row.template operator()<true>(b00, b10, y.nearOffset),
                    row.template operator()<false>(b01, b11, y.farOffset));
    };
    return lerp(s_curve_(z.nearOffset), plane.template operator()<false>(z.lo, z.nearOffset),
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
            for (Float& value : gradient)
                value /= length;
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
            {
                // This product may be nonfinite; never give it fast-math assumptions.
#pragma float_control(precise, on)
                point[axis] *= factor;
            }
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

}  // namespace Star

export module star.perlin;

export namespace Star {
using ::Star::PerlinExceptionTag;
using ::Star::PerlinException;
using ::Star::PerlinType;
using ::Star::PERLIN_TYPE_NAMES;
using ::Star::Perlin;
using ::Star::PerlinF;
using ::Star::PerlinD;
}  // namespace Star
