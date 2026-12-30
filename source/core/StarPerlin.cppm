module;
import std;
import star.format;
import star.json;
import star.string;
import star.string_view;

import star.bi_map;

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
