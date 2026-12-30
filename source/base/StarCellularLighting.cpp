import std;
import star.format;
import star.string;
import star.json;
import star.json_schema;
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
import star.simulation_batches;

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

constexpr auto light_float(std::string_view key) {
    return [key](Json const& input) -> std::expected<float, StarException> {
        auto value = input.as<double>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value) || *value < 0 || *value > std::numeric_limits<float>::max())
            return std::unexpected(
                LightmapException::format("{} must be a representable nonnegative lighting value",
                                          key));
        return static_cast<float>(*value);
    };
}

struct LightConfig {
    double passes;
    float spreadAir, spreadObstacle, pointAir, pointObstacle, boost;
    bool additive;
    std::optional<float> pointMaxValue, spreadMaxValue, brightnessLimit;
};

constexpr auto light_field(std::string_view key, auto member) {
    if constexpr (std::same_as<decltype(member), float LightConfig::*>)
        return json_fields::read_required(key, member, light_float(key));
    else
        return json_fields::read_if_present(key, member, light_float(key));
}

std::expected<LightParameters, StarException> parse_light_parameters(Json const& config) {
    using namespace json_fields;
    constexpr auto PASS_COUNT =
        checked_value<double>([](double const& passes) -> std::expected<void, StarException> {
            if (!is_finite(passes) || passes < 0 || passes > std::numeric_limits<unsigned>::max() ||
                std::trunc(passes) != passes)
                return std::unexpected(
                    LightmapException("spreadPasses must be a nonnegative integer in range"));
            return {};
        });
    constexpr auto SCHEMA =
        json_read_schema(read_required("spreadPasses", &LightConfig::passes, PASS_COUNT),
                         light_field("spreadMaxAir", &LightConfig::spreadAir),
                         light_field("spreadMaxObstacle", &LightConfig::spreadObstacle),
                         light_field("pointMaxAir", &LightConfig::pointAir),
                         light_field("pointMaxObstacle", &LightConfig::pointObstacle),
                         light_field("pointObstacleBoost", &LightConfig::boost),
                         read_defaulted("pointAdditive", &LightConfig::additive, false),
                         light_field("pointMaxValue", &LightConfig::pointMaxValue),
                         light_field("spreadMaxValue", &LightConfig::spreadMaxValue));
    LightConfig values{};
    if (auto read = SCHEMA.read_into(config, values); !read)
        return std::unexpected(std::move(read.error()));
    return LightParameters::create(static_cast<std::int64_t>(values.passes), values.spreadAir,
                                   values.spreadObstacle, values.pointAir, values.pointObstacle,
                                   values.boost, values.additive, values.pointMaxValue,
                                   values.spreadMaxValue);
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
    if (auto begun = array.begin(region.width(), region.height()); !begun)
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
    constexpr auto LIMIT =
        json_read_schema(light_field("brightnessLimit", &LightConfig::brightnessLimit));
    LightConfig values{};
    if (auto read = LIMIT.read_into(config, values); !read)
        return read;
    std::visit([&](lighting_array auto& array) { array.set_parameters(*parameters); }, lightArray_);
    brightnessLimit_ = values.brightnessLimit;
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

namespace {
// Source cells are column-major, the RGB image row-major. Keep the same
// conversion for full serial queries and for independently replayed tiles.
template <lighting_array Array>
void write_pixels(Array const& array, Lightmap& output, float limit, Vec2I const& origin,
                  RectI const& bounds) {
    auto channels = output.span();
    auto rowStride = std::size_t(output.width()) * 3;
    for (int x = bounds.x_min(); x < bounds.x_max(); ++x) {
        auto index = std::size_t(x - origin[0]) * 3 + (bounds.y_min() - origin[1]) * rowStride;
        for (int y = bounds.y_min(); y < bounds.y_max(); ++y, index += rowStride) {
            auto light = array.get_light(x, y);
            if constexpr (std::same_as<Array, ScalarCellularLightArray>) {
                light = std::min(light, limit);
                channels[index] = channels[index + 1] = channels[index + 2] = light;
            } else {
                ColoredLightTraits::limit(light, ColoredLightTraits::max_intensity(light), limit);
                channels[index] = light.x();
                channels[index + 1] = light.y();
                channels[index + 2] = light.z();
            }
        }
    }
}

template <typename Value>
auto light_bits(Value const& value) {
    return std::bit_cast<std::array<std::uint32_t, sizeof(Value) / sizeof(float)>>(value);
}

// Compare the complete seeded halo, not a hash or a dirty flag. Ignore Cell
// padding, and reduce independent lanes as integers so the loop can vectorize
// without reassociation of any lighting arithmetic under finite-math builds.
template <typename Array, typename State>
bool same_seeds(std::vector<typename Array::Cell> const& cells, State const& state) {
    std::uint32_t changed = 0;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        auto current = light_bits(cells[i].light);
        auto previous = light_bits(state.seeds[i]);
        for (std::size_t c = 0; c < current.size(); ++c)
            changed |= current[c] ^ previous[c];
        changed |= cells[i].obstacle ^ state.obstacles[i];
    }
    return changed == 0;
}

bool same_point(auto const& a, auto const& b) {
    auto const& left = a.source;
    auto const& right = b.source;
    return light_bits(left.position) == light_bits(right.position) &&
           light_bits(left.value) == light_bits(right.value) &&
           light_bits(left.beam) == light_bits(right.beam) &&
           light_bits(left.beamAngle) == light_bits(right.beamAngle) &&
           light_bits(left.beamAmbience) == light_bits(right.beamAmbience) &&
           left.asSpread == right.asSpread && a.traceObstacles == b.traceObstacles;
}

constexpr int TILE_SIZE = 16;

struct LightingTiles {
    explicit LightingTiles(RectI query)
        : region(query),
          rows((query.height() + TILE_SIZE - 1) / TILE_SIZE),
          count(std::size_t((query.width() + TILE_SIZE - 1) / TILE_SIZE) * rows) {}

    RectI tile(std::size_t index) const {
        int x = region.x_min() + int(index / rows) * TILE_SIZE;
        int y = region.y_min() + int(index % rows) * TILE_SIZE;
        return {x, y, std::min(x + TILE_SIZE, region.x_max()),
                std::min(y + TILE_SIZE, region.y_max())};
    }

    void each(RectI const& bounds, auto&& visit) const {
        int xEnd = (bounds.x_max() - 1 - region.x_min()) / TILE_SIZE;
        int yEnd = (bounds.y_max() - 1 - region.y_min()) / TILE_SIZE;
        for (int x = (bounds.x_min() - region.x_min()) / TILE_SIZE; x <= xEnd; ++x)
            for (int y = (bounds.y_min() - region.y_min()) / TILE_SIZE; y <= yEnd; ++y)
                visit(std::size_t(x) * rows + y);
    }

    // Prefix sums produce exclusive ends. Fill backwards so they become
    // starts, preserving the original order even for coincident sources.
    bool index_sources(auto& sources) const {
        constexpr std::size_t MAX_REFERENCES = 256uz * 1024;
        sources.offsets.assign(count + 1, 0);
        std::size_t refs = 0;
        for (auto const& plan : sources.plans) {
            each(plan.bounds, [&](auto i) {
                ++sources.offsets[i];
                ++refs;
            });
            if (refs > MAX_REFERENCES)
                return false;
        }
        std::partial_sum(sources.offsets.begin(), sources.offsets.end(), sources.offsets.begin());
        sources.indices.resize(refs);
        for (std::size_t i = sources.plans.size(); i > 0; --i)
            each(sources.plans[i - 1].bounds, [&](auto tile) {
                sources.indices[--sources.offsets[tile]] = static_cast<std::uint32_t>(i - 1);
            });
        return true;
    }

    RectI region;
    int rows;
    std::size_t count;
};

RectI clip_point(RectI const& bounds, RectI const& tile) {
    return {std::max(bounds.x_min(), tile.x_min()), std::max(bounds.y_min(), tile.y_min()),
            std::min(bounds.x_max(), tile.x_max()), std::min(bounds.y_max(), tile.y_max())};
}

auto tile_sources(auto const& sources, std::size_t i) {
    return std::span(sources.indices)
        .subspan(sources.offsets[i], sources.offsets[i + 1] - sources.offsets[i]);
}
}  // namespace

std::expected<void, StarException> CellularLightingCalculator::calculate(Lightmap& output) {
    if (!brightnessLimit_)
        return std::unexpected(LightmapException("Lightmap output requires brightnessLimit"));
    RectI query(queryRegion_.min() - calculationRegion_.min(),
                queryRegion_.max() - calculationRegion_.min());
    if (auto resized = output.resize_for_overwrite_(query.width(), query.height()); !resized)
        return resized;
    std::visit(
        [&](lighting_array auto& array) {
            array.calculate(query.x_min(), query.y_min(), query.x_max(), query.y_max());
            write_pixels(array, output, *brightnessLimit_, query.min(), query);
        },
        lightArray_);
    return {};
}

auto CellularLightingCalculator::calculate(Lightmap& output, Cache& cache,
                                           SimulationBatches batches)
    -> std::expected<Work, StarException> {
    if (!brightnessLimit_)
        return std::unexpected(LightmapException("Lightmap output requires brightnessLimit"));
    RectI query(queryRegion_.min() - calculationRegion_.min(),
                queryRegion_.max() - calculationRegion_.min());
    auto const pixels = std::size_t(query.width()) * query.height();
    auto serial = [&]() -> std::expected<Work, StarException> {
        cache = {};
        if (auto result = calculate(output); !result)
            return std::unexpected(std::move(result.error()));
        return Work{.updatedPixels = pixels, .partitions = 1};
    };
    return std::visit(
        [&]<lighting_array Array>(Array& array) -> std::expected<Work, StarException> {
            // Bound auxiliary storage independently of authored ranges, source
            // counts and zoom. Larger requests retain the exact streaming path.
            constexpr std::size_t MAX_CELLS = 256uz * 1024;
            constexpr std::size_t MAX_POINTS = 8192;
            if (!pixels || array.cells_.size() > MAX_CELLS ||
                array.pointLights_.size() > MAX_POINTS)
                return serial();

            using State = Cache::State<Array>;
            if (!std::holds_alternative<State>(cache.state_)) {
                cache.state_.emplace<State>();
                cache.parameters_.reset();
            }
            auto& state = std::get<State>(cache.state_);
            auto& current = state.current;
            auto& previous = state.previous;
            current.plans.clear();
            std::optional<bool> hasObstacles;
            for (auto const& source : array.pointLights_)
                if (auto plan = array.plan_point_(source, query, hasObstacles))
                    current.plans.push_back(*plan);

            LightingTiles tiles(query);
            if (!tiles.index_sources(current))
                return serial();

            Work work;
            // The spread recurrence is ordered in both axes. Only after it has
            // finished can we give disjoint destinations to independent tasks.
            array.set_spread_lighting_points_();
            work.reusedSpread = cache.parameters_ == array.parameters_ &&
                                cache.query_ == queryRegion_ &&
                                cache.region_ == calculationRegion_ &&
                                light_bits(cache.limit_) == light_bits(*brightnessLimit_) &&
                                same_seeds<Array>(array.cells_, state);
            // A rejected batch must never validate a partially written cache.
            cache.parameters_.reset();
            if (!work.reusedSpread) {
                if (auto resized =
                        cache.result_.resize_for_overwrite_(query.width(), query.height());
                    !resized)
                    return std::unexpected(std::move(resized.error()));
                state.seeds.resize(array.cells_.size());
                state.obstacles.resize(array.cells_.size());
                for (std::size_t i = 0; i < array.cells_.size(); ++i) {
                    state.seeds[i] = array.cells_[i].light;
                    state.obstacles[i] = array.cells_[i].obstacle;
                }
                array.calculate_light_spread_(query.x_min(), query.y_min(), query.x_max(),
                                              query.y_max());
                state.spread.resize(pixels);
                std::size_t dest = 0;
                for (int x = query.x_min(); x < query.x_max(); ++x)
                    for (int y = query.y_min(); y < query.y_max(); ++y)
                        state.spread[dest++] = array.get_light(x, y);
            }

            // Compare *local* ordered lists: insertions, removals, moves and
            // reordering only invalidate tiles whose actual inputs changed.
            state.dirty.clear();
            for (std::size_t i = 0; i < tiles.count; ++i) {
                auto sources = tile_sources(current, i);
                if (work.reusedSpread &&
                    std::ranges::equal(sources, tile_sources(previous, i), [&](auto a, auto b) {
                        return same_point(current.plans[a], previous.plans[b]);
                    }))
                    continue;
                state.dirty.push_back(i);
                auto tile = tiles.tile(i);
                work.updatedPixels += std::size_t(tile.width()) * tile.height();
                for (auto source : sources) {
                    auto bounds = clip_point(current.plans[source].bounds, tile);
                    work.pointCandidates += bounds.width() * bounds.height();
                }
            }

            auto replay = [&](std::size_t i) {
                auto tile = tiles.tile(i);
                if (work.reusedSpread) {
                    for (int x = tile.x_min(); x < tile.x_max(); ++x) {
                        auto offset = std::size_t(x - query.x_min()) * query.height() +
                                      (tile.y_min() - query.y_min());
                        for (int y = tile.y_min(); y < tile.y_max(); ++y)
                            array.cell(x, y).light = state.spread[offset++];
                    }
                }
                for (auto source : tile_sources(current, i)) {
                    auto const& plan = current.plans[source];
                    array.apply_point_(plan, clip_point(plan.bounds, tile), state.obstacles);
                }
                write_pixels(array, cache.result_, *brightnessLimit_, query.min(), tile);
            };

            // Charge ray candidates, not viewport size. Interleave neighboring
            // dirty tiles across lanes so clustered lights also share the work.
            constexpr std::size_t GRAIN = 2048;
            auto slots = std::min(state.dirty.size(),
                                  SimulationBatches::partition_count(work.pointCandidates, GRAIN));
            if (batches.parallel(slots, 1)) {
                work.partitions = slots;
                if (auto finished =
                        batches.run(slots, 1,
                                    [&](auto, auto,
                                        std::size_t slot) -> std::expected<void, StarException> {
                                        for (std::size_t i = slot; i < state.dirty.size();
                                             i += slots)
                                            replay(state.dirty[i]);
                                        return {};
                                    });
                    !finished)
                    return std::unexpected(std::move(finished.error()));
            } else {
                work.partitions = !state.dirty.empty();
                for (auto i : state.dirty)
                    replay(i);
            }
            std::swap(current, previous);
            cache.parameters_ = array.parameters_;
            cache.query_ = queryRegion_;
            cache.region_ = calculationRegion_;
            cache.limit_ = *brightnessLimit_;
            // Published buffers rotate independently and can still be displayed.
            output = cache.result_;
            return work;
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
