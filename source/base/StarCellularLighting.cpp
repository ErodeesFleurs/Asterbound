import std;
import star.format;
import star.string;
import star.json;
import star.rect;
import star.image;
import star.color;
import star.interpolation;
import star.list;
import star.vector;
import star.cellular_light_array;
import star.thread;
import star.math_common;
import star.cellular_lighting;

import star.algorithm;
namespace Star {

Lightmap::Lightmap() : width_(0), height_(0) {}

Lightmap::Lightmap(unsigned width, unsigned height) : Lightmap() {
    auto resized = resize_for_overwrite_(width, height);
    if (!resized) {
        Star::fatal_error(resized.error().what(), false);
        std::terminate();
    }
    std::ranges::fill(span(), 0.0f);
}

Lightmap::Lightmap(Lightmap const& other) : Lightmap() {
    operator=(other);
}

Lightmap::Lightmap(Lightmap&& other) noexcept : Lightmap() {
    operator=(std::move(other));
}

Lightmap& Lightmap::operator=(Lightmap const& other) {
    if (this == &other)
        return *this;
    auto channels = other.span();
    if (channels.size() > capacity_) {
        data_ = std::make_unique_for_overwrite<float[]>(channels.size());
        capacity_ = channels.size();
    }
    width_ = other.width_;
    height_ = other.height_;
    std::ranges::copy(channels, span().begin());
    return *this;
}

Lightmap& Lightmap::operator=(Lightmap&& other) noexcept {
    if (this == &other)
        return *this;
    width_ = std::exchange(other.width_, 0);
    height_ = std::exchange(other.height_, 0);
    data_ = std::move(other.data_);
    capacity_ = std::exchange(other.capacity_, 0);
    return *this;
}

void Lightmap::swap(Lightmap& other) noexcept {
    data_.swap(other.data_);
    std::swap(capacity_, other.capacity_);
    std::swap(width_, other.width_);
    std::swap(height_, other.height_);
}

std::expected<void, StarException> Lightmap::resize_for_overwrite_(unsigned width,
                                                                   unsigned height) {
    auto bytes = Image::size_bytes({width, height}, PixelFormat::RGB_F);
    if (!bytes)
        return std::unexpected(LightmapException(bytes.error().what()));
    auto length = *bytes / sizeof(float);
    if (length > capacity_) {
        data_ = std::make_unique_for_overwrite<float[]>(length);
        capacity_ = length;
    }
    width_ = width;
    height_ = height;
    return {};
}

Lightmap::operator ImageView() const& {
    ImageView view;
    auto pixels = span();
    view.data = {reinterpret_cast<std::uint8_t const*>(pixels.data()), pixels.size_bytes()};
    view.size = size();
    view.format = PixelFormat::RGB_F;
    return view;
}

namespace {
template <typename Array>
concept lighting_array =
    std::same_as<Array, ScalarCellularLightArray> || std::same_as<Array, ColoredCellularLightArray>;

Vec2F lightmap_position(Vec2F const& world, Vec2I const& origin) {
    // Subtract before narrowing: the integer tile origin may not fit binary32.
    return {static_cast<float>(double(world[0]) - origin[0]),
            static_cast<float>(double(world[1]) - origin[1])};
}

std::expected<float, StarException> light_float(Json const& config, String const& key) {
    auto value = config.get_double(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!is_finite(*value) || *value < 0 || *value > std::numeric_limits<float>::max())
        return std::unexpected(
            LightmapException::format("{} must be a representable nonnegative lighting value",
                                      key));
    return static_cast<float>(*value);
}

std::expected<LightParameters, StarException> parse_light_parameters(Json const& config) {
    auto passes = config.get_double("spreadPasses");
    if (!passes)
        return std::unexpected(std::move(passes.error()));
    if (!is_finite(*passes) || *passes < 0 || *passes > std::numeric_limits<unsigned>::max() ||
        std::trunc(*passes) != *passes)
        return std::unexpected(
            LightmapException("spreadPasses must be a nonnegative integer in range"));
    auto spreadAir = light_float(config, "spreadMaxAir");
    if (!spreadAir)
        return std::unexpected(std::move(spreadAir.error()));
    auto spreadObstacle = light_float(config, "spreadMaxObstacle");
    if (!spreadObstacle)
        return std::unexpected(std::move(spreadObstacle.error()));
    auto pointAir = light_float(config, "pointMaxAir");
    if (!pointAir)
        return std::unexpected(std::move(pointAir.error()));
    auto pointObstacle = light_float(config, "pointMaxObstacle");
    if (!pointObstacle)
        return std::unexpected(std::move(pointObstacle.error()));
    auto boost = light_float(config, "pointObstacleBoost");
    if (!boost)
        return std::unexpected(std::move(boost.error()));
    auto additive = config.get_bool("pointAdditive", false);
    if (!additive)
        return std::unexpected(std::move(additive.error()));
    return LightParameters::create(static_cast<std::int64_t>(*passes), *spreadAir, *spreadObstacle,
                                   *pointAir, *pointObstacle, *boost, *additive);
}

std::expected<RectI, StarException> begin_region(lighting_array auto& array, RectI const& query) {
    auto border = static_cast<std::int64_t>(array.border_cells());
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto lo = std::int64_t(query.min()[axis]) - border;
        auto hi = std::int64_t(query.max()[axis]) + border;
        if (query.max()[axis] < query.min()[axis] || !std::in_range<int>(lo) ||
            !std::in_range<int>(hi) || !std::in_range<int>(hi - lo))
            return std::unexpected(
                LightmapException("Lighting region or padded extent is out of range"));
    }
    auto region = query.padded(static_cast<int>(border));
    auto begun = array.begin(region.width(), region.height());
    if (!begun)
        return std::unexpected(std::move(begun.error()));
    return region;
}
}  // namespace

CellularLightingCalculator::CellularLightingCalculator() = default;

CellularLightingCalculator::CellularLightingCalculator(bool monochrome)
    : lightArray_(monochrome ? LightArray(std::in_place_type<ScalarCellularLightArray>)
                             : LightArray(std::in_place_type<ColoredCellularLightArray>)) {}

std::expected<void, StarException> CellularLightingCalculator::begin(RectI const& queryRegion,
                                                                     bool monochrome,
                                                                     Json const& assetConfig,
                                                                     bool newLighting) {
    if (configuration_ && configuration_->monochrome == monochrome &&
        configuration_->pointAdditive == newLighting && configuration_->assetConfig == assetConfig)
        return begin(queryRegion);

    auto config = assetConfig.set("pointAdditive", newLighting);
    if (!config)
        return std::unexpected(std::move(config.error()));

    // Stage a changed configuration separately so a rejected region leaves the live frame usable.
    CellularLightingCalculator next(monochrome);
    if (auto configured = next.set_parameters(*config); !configured)
        return configured;
    if (auto begun = next.begin(queryRegion); !begun)
        return begun;
    next.configuration_ = CachedConfiguration{monochrome, assetConfig, newLighting};
    *this = std::move(next);
    return {};
}

std::expected<void, StarException> CellularLightingCalculator::set_parameters(Json const& config) {
    auto parameters = parse_light_parameters(config);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto hasLimit = config.contains("brightnessLimit");
    if (!hasLimit)
        return std::unexpected(std::move(hasLimit.error()));
    std::optional<float> limit;
    if (*hasLimit) {
        auto value = light_float(config, "brightnessLimit");
        if (!value)
            return std::unexpected(std::move(value.error()));
        limit = *value;
    }
    std::visit([&](lighting_array auto& array) { array.set_parameters(*parameters); }, lightArray_);
    brightnessLimit_ = limit;
    configuration_.reset();
    return {};
}

std::expected<void, StarException> CellularLightingCalculator::begin(RectI const& queryRegion) {
    auto region =
        std::visit([&](lighting_array auto& array) { return begin_region(array, queryRegion); },
                   lightArray_);
    if (!region)
        return std::unexpected(std::move(region.error()));
    queryRegion_ = queryRegion;
    calculationRegion_ = *region;
    return {};
}

RectI CellularLightingCalculator::calculation_region() const {
    return calculationRegion_;
}

void CellularLightingCalculator::add_spread_light_local(Vec2F const& localPosition,
                                                        Vec3F const& light) {
    if (std::holds_alternative<ScalarCellularLightArray>(lightArray_))
        std::get<ScalarCellularLightArray>(lightArray_)
            .add_spread_light({.position = localPosition, .value = light.max()});
    else
        std::get<ColoredCellularLightArray>(lightArray_)
            .add_spread_light({.position = localPosition, .value = light});
}

void CellularLightingCalculator::add_point_light_local(Vec2F const& localPosition,
                                                       Vec3F const& light, float beam,
                                                       float beamAngle, float beamAmbience,
                                                       bool asSpread) {
    auto add = [&]<lighting_array Array>(Array& array, typename Array::LightValue const& value) {
        array.add_point_light({.position = localPosition,
                               .value = value,
                               .beam = beam,
                               .beamAngle = beamAngle,
                               .beamAmbience = beamAmbience,
                               .asSpread = asSpread});
    };
    if (auto* mono = std::get_if<ScalarCellularLightArray>(&lightArray_)) {
        if (std::ranges::all_of(classify_finite(light[0], light[1], light[2]), std::identity{}))
            add(*mono, light.max());
    } else {
        add(std::get<ColoredCellularLightArray>(lightArray_), light);
    }
}
void CellularLightingCalculator::add_spread_light(Vec2F const& position, Vec3F const& light) {
    add_spread_light_local(lightmap_position(position, calculationRegion_.min()), light);
}

void CellularLightingCalculator::add_point_light(Vec2F const& position, Vec3F const& light,
                                                 float beam, float beamAngle, float beamAmbience,
                                                 bool asSpread) {
    add_point_light_local(lightmap_position(position, calculationRegion_.min()), light, beam,
                          beamAngle, beamAmbience, asSpread);
}

void CellularLightingCalculator::calculate(Image& output) {
    Vec2S arrayMin = Vec2S(queryRegion_.min() - calculationRegion_.min());
    Vec2S arrayMax = Vec2S(queryRegion_.max() - calculationRegion_.min());

    std::visit(
        [&]<lighting_array Array>(Array& array) {
            array.calculate(arrayMin[0], arrayMin[1], arrayMax[0], arrayMax[1]);
            output.reset(arrayMax[0] - arrayMin[0], arrayMax[1] - arrayMin[1], PixelFormat::RGB24);
            for (std::size_t x = arrayMin[0]; x < arrayMax[0]; ++x) {
                for (std::size_t y = arrayMin[1]; y < arrayMax[1]; ++y) {
                    auto light = array.get_light(x, y);
                    if constexpr (std::same_as<Array, ScalarCellularLightArray>)
                        output.set24(x - arrayMin[0], y - arrayMin[1],
                                     Color::gray_f(light).to_rgb());
                    else
                        output.set24(x - arrayMin[0], y - arrayMin[1],
                                     Color::rgb_float_to_bytes(light));
                }
            }
        },
        lightArray_);
}

std::expected<void, StarException> CellularLightingCalculator::calculate(Lightmap& output) {
    Vec2S arrayMin = Vec2S(queryRegion_.min() - calculationRegion_.min());
    Vec2S arrayMax = Vec2S(queryRegion_.max() - calculationRegion_.min());

    return std::visit(
        [&]<lighting_array Array>(Array& array) -> std::expected<void, StarException> {
            if (!brightnessLimit_)
                return std::unexpected(
                    LightmapException("Lightmap output requires brightnessLimit"));
            array.calculate(arrayMin[0], arrayMin[1], arrayMax[0], arrayMax[1]);
            auto resized =
                output.resize_for_overwrite_(arrayMax[0] - arrayMin[0], arrayMax[1] - arrayMin[1]);
            if (!resized)
                return resized;

            auto channels = output.span();
            auto rowStride = std::size_t(output.width()) * 3;
            for (std::size_t x = arrayMin[0]; x < arrayMax[0]; ++x) {
                auto index = (x - arrayMin[0]) * 3;
                for (std::size_t y = arrayMin[1]; y < arrayMax[1]; ++y, index += rowStride) {
                    auto light = array.get_light(x, y);
                    if constexpr (std::same_as<Array, ScalarCellularLightArray>) {
                        light = std::min(light, *brightnessLimit_);
                        channels[index] = channels[index + 1] = channels[index + 2] = light;
                    } else {
                        float intensity = ColoredLightTraits::max_intensity(light);
                        if (intensity > *brightnessLimit_) {
                            double scale = static_cast<double>(*brightnessLimit_) / intensity;
                            for (auto& channel : light)
                                channel = static_cast<float>(channel * scale);
                        }
                        channels[index] = light.x();
                        channels[index + 1] = light.y();
                        channels[index + 2] = light.z();
                    }
                }
            }
            return {};
        },
        lightArray_);
}

std::expected<void, StarException>
CellularLightIntensityCalculator::set_parameters(Json const& config) {
    auto parameters = parse_light_parameters(config);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    lightArray_.set_parameters(*parameters);
    return {};
}

std::expected<void, StarException>
CellularLightIntensityCalculator::begin(Vec2F const& queryPosition) {
    auto finite = classify_finite(queryPosition[0], queryPosition[1]);
    if (!finite[0] || !finite[1])
        return std::unexpected(LightmapException("Lighting query position is out of range"));

    Vec2I lower;
    Vec2F weights;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        // Compute the tile corner and fractional weight before narrowing.
        double corner = static_cast<double>(queryPosition[axis]) - 0.5;
        if (corner < std::numeric_limits<int>::min() ||
            corner > std::numeric_limits<int>::max() - 2)
            return std::unexpected(LightmapException("Lighting query position is out of range"));
        lower[axis] = static_cast<int>(std::floor(corner));
        weights[axis] = static_cast<float>(corner - lower[axis]);
    }
    auto query = RectI::with_size(lower, Vec2I(2, 2));
    auto region = begin_region(lightArray_, query);
    if (!region)
        return std::unexpected(std::move(region.error()));
    queryWeights_ = weights;
    queryRegion_ = query;
    calculationRegion_ = *region;
    return {};
}

RectI CellularLightIntensityCalculator::calculation_region() const {
    return calculationRegion_;
}

void CellularLightIntensityCalculator::set_cell(Vec2I const& position, Cell const& cell) {
    set_cell_column(position, std::span<Cell const>{&cell, 1});
}

void CellularLightIntensityCalculator::set_cell_column(Vec2I const& position,
                                                       std::span<Cell const> cells) {
    std::size_t baseIndex =
        std::size_t(position[0] - calculationRegion_.x_min()) * calculationRegion_.height() +
        (position[1] - calculationRegion_.y_min());
    for (std::size_t i = 0; i < cells.size(); ++i)
        lightArray_.cell_at_index(baseIndex + i) = cells[i];
}

void CellularLightIntensityCalculator::add_spread_light(Vec2F const& position, float light) {
    auto arrayPosition = lightmap_position(position, calculationRegion_.min());
    lightArray_.add_spread_light({.position = arrayPosition, .value = light});
}

void CellularLightIntensityCalculator::add_point_light(Vec2F const& position, float light,
                                                       float beam, float beamAngle,
                                                       float beamAmbience) {
    auto arrayPosition = lightmap_position(position, calculationRegion_.min());
    lightArray_.add_point_light({.position = arrayPosition,
                                 .value = light,
                                 .beam = beam,
                                 .beamAngle = beamAngle,
                                 .beamAmbience = beamAmbience,
                                 .asSpread = false});
}

float CellularLightIntensityCalculator::calculate() {
    Vec2S arrayMin = Vec2S(queryRegion_.min() - calculationRegion_.min());
    Vec2S arrayMax = Vec2S(queryRegion_.max() - calculationRegion_.min());

    lightArray_.calculate(arrayMin[0], arrayMin[1], arrayMax[0], arrayMax[1]);

    // Do 2d lerp to find lighting intensity

    float ll = lightArray_.get_light(arrayMin[0], arrayMin[1]);
    float lr = lightArray_.get_light(arrayMin[0] + 1, arrayMin[1]);
    float ul = lightArray_.get_light(arrayMin[0], arrayMin[1] + 1);
    float ur = lightArray_.get_light(arrayMin[0] + 1, arrayMin[1] + 1);

    return lerp(queryWeights_[1], lerp(queryWeights_[0], ll, lr), lerp(queryWeights_[0], ul, ur));
}

}  // namespace Star
