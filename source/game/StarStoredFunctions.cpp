import star.json;
import star.interpolation;
import star.parametric_function;
import star.multi_array;
import star.multi_array_interpolator;
import star.multi_table;
import star.math_common;
import star.map;
import star.list;
import std;
import star.string;
import star.format;

import star.asset_source;
import star.assets;

import star.stored_functions;

namespace Star {

StoredFunction::StoredFunction(ConstructionKey, ParametricFunction<double, double> data,
                               Monotonicity monotonicity)
    : monotonicity_(monotonicity),
      function_(std::move(data)) {}

#pragma float_control(precise, on, push)
std::expected<std::shared_ptr<StoredFunction>, StarException>
StoredFunction::create(ParametricFunction<double, double> data) {
    if (data.empty())
        return std::unexpected(StoredFunctionException(
            "StoredFunction constructor called on function with no data points"));
    auto monotonicity = Monotonicity::Flat;
    double previous = data.value(0)->get();
    for (std::size_t i = 1; i < data.size(); ++i) {
        double current = data.value(i)->get();
        auto direction = previous < current   ? Monotonicity::Increasing
                         : current < previous ? Monotonicity::Decreasing
                                              : Monotonicity::Flat;
        if (direction != Monotonicity::Flat) {
            if (monotonicity != Monotonicity::Flat && monotonicity != direction) {
                monotonicity = Monotonicity::None;
                break;
            }
            monotonicity = direction;
        }
        previous = current;
    }
    return std::make_shared<StoredFunction>(ConstructionKey{}, std::move(data), monotonicity);
}
#pragma float_control(pop)

Monotonicity StoredFunction::monotonicity() const {
    return monotonicity_;
}

std::expected<double, StarException> StoredFunction::evaluate(double input) const {
    return function_.interpolate(input);
}

#pragma float_control(precise, on, push)
std::expected<StoredFunction::SearchResult, StarException>
StoredFunction::search(double targetValue, double valueTolerance) const {
    if (function_.empty())
        return std::unexpected(StoredFunctionException("Cannot search an empty StoredFunction"));
    if (!is_finite(targetValue) || !is_finite(valueTolerance) || valueTolerance < 0)
        return std::unexpected(StoredFunctionException(
            "StoredFunction search requires a finite target and finite, nonnegative tolerance"));
    if (monotonicity_ == Monotonicity::None)
        return std::unexpected(StoredFunctionException(
            "StoredFunction search requires samples that do not change direction"));

    double first = function_.index(0)->get();
    if (!is_finite(first) || !is_finite(function_.value(0)->get()))
        return std::unexpected(StoredFunctionException(
            "StoredFunction search requires finite coordinates and samples"));
    double last = first;
    for (std::size_t i = 1; i < function_.size(); ++i) {
        double input = function_.index(i)->get();
        if (!is_finite(input) || !is_finite(function_.value(i)->get()))
            return std::unexpected(StoredFunctionException(
                "StoredFunction search requires finite coordinates and samples"));
        // Forward interpolation divides by the span to map into index space.
        double span = input - last;
        if (span <= 0 || !is_finite(span))
            return std::unexpected(
                StoredFunctionException("StoredFunction search requires strictly increasing "
                                        "coordinates with finite adjacent spans"));
        last = input;
    }

    // Keep the overflow-avoiding arithmetic under this function's precise
    // floating-point rules, including when the standard library BMI is optimized.
    auto midpoint = [](double left, double right) {
        constexpr double HALF_MAX = std::numeric_limits<double>::max() * 0.5;
        return std::abs(left) > HALF_MAX || std::abs(right) > HALF_MAX ? left * 0.5 + right * 0.5
                                                                       : (left + right) * 0.5;
    };
    auto distance = [targetValue](double value) { return std::abs(value - targetValue); };
    auto probe = [&](double input) -> std::expected<SearchResult, StarException> {
        auto value = evaluate(input);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value))
            return std::unexpected(StoredFunctionException(
                "StoredFunction evaluated to a nonfinite value during search"));
        return SearchResult{targetValue, valueTolerance, distance(*value) <= valueTolerance, input,
                            *value};
    };

    auto low = probe(first);
    if (!low || first == last)
        return low;
    auto high = probe(last);
    if (!high)
        return high;
    if (low->value > high->value)
        std::swap(*low, *high);
    if (targetValue < low->value)
        return low;
    if (targetValue > high->value)
        return high;

    if (monotonicity_ == Monotonicity::Flat) {
        auto middle = probe(midpoint(first, last));
        if (!middle || middle->found)
            return middle;
    }
    if (low->found)
        return low;
    if (high->found)
        return high;

    // Retain a sign bracket, not an ordering assumption about interior values.
    // The cubic interpolant can turn between even direction-preserving samples.
    for (;;) {
        double input = midpoint(low->solution, high->solution);
        if (input == low->solution || input == high->solution)
            return distance(low->value) <= distance(high->value) ? *low : *high;
        auto middle = probe(input);
        if (!middle || middle->found)
            return middle;
        if (middle->value < targetValue)
            *low = *middle;
        else
            *high = *middle;
    }
}
#pragma float_control(pop)

StoredFunction2::StoredFunction2(MultiTable2D table) : table_(std::move(table)) {}

std::expected<double, StarException> StoredFunction2::evaluate(double x, double y) const {
    return table_.interpolate({x, y});
}

StoredConfigFunction::StoredConfigFunction(ParametricTable<int, Json> data)
    : data_(std::move(data)) {}

#pragma float_control(precise, on, push)
namespace {

[[nodiscard]] std::expected<int, StarException> config_index(double input) {
    if (!is_finite(input))
        return std::unexpected(StoredFunctionException("StoredConfigFunction key must be finite"));
    double key = std::trunc(input);
    // The signed power-of-two endpoints are exact even if INT_MAX rounds up.
    constexpr double LOWER = std::numeric_limits<int>::min();
    if (key < LOWER || key >= -LOWER)
        return std::unexpected(
            StoredFunctionException("StoredConfigFunction key is outside the integer range"));
    return static_cast<int>(key);
}

}  // namespace

std::expected<Json, StarException> StoredConfigFunction::get(double input) const {
    auto key = config_index(input);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto result = data_.get(*key);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->get();
}
#pragma float_control(pop)

std::expected<std::shared_ptr<FunctionDatabase>, StarException>
FunctionDatabase::create(Assets const& assets) {
    auto functions = assets.scan_extension("functions");
    if (!functions)
        return std::unexpected(std::move(functions.error()));
    auto functions2d = assets.scan_extension("2functions");
    if (!functions2d)
        return std::unexpected(std::move(functions2d.error()));
    auto configFunctions = assets.scan_extension("configfunctions");
    if (!configFunctions)
        return std::unexpected(std::move(configFunctions.error()));

    // Queue every category before any registration can stop on a bad entry.
    for (auto files : {*functions, *functions2d, *configFunctions}) {
        if (auto queued = assets.queue_jsons(files.get()); !queued)
            return std::unexpected(std::move(queued.error()));
    }

    auto registerFiles =
        [&assets]<typename Map, typename Factory>(CaseInsensitiveStringSet const& files,
                                                  Map& catalog, std::string_view kind,
                                                  Factory makeFunction)
        -> std::expected<void, StarException>
    requires requires(Json const& descriptor) {
        {
            makeFunction(descriptor)
        } -> std::same_as<std::expected<typename Map::mapped_type, StarException>>;
    }
    {
        for (auto const& assetFile : files) {
            auto const& file = assetFile.string();
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto entries = config->iterate_object();
            if (!entries)
                return std::unexpected(
                    assets.with_asset_context(std::move(entries.error()), file,
                                              "Reading stored function catalog"));
            for (auto const& [name, descriptor] : *entries) {
                // Claim the name before parsing, without a second probe on success.
                // The catalog is unpublished and is discarded if parsing fails.
                auto [position, inserted] = catalog.try_emplace(name);
                if (!inserted)
                    return std::unexpected(
                        assets.with_asset_context(StarException::format("{} '{}' defined twice",
                                                                        kind, name),
                                                  file, "Registering stored function"));
                auto function = makeFunction(descriptor);
                if (!function)
                    return std::unexpected(
                        assets.with_asset_context(std::move(function.error()), file,
                                                  Star::format("Registering {} '{}'", kind, name)));
                position->second = std::move(*function);
            }
        }
        return {};
    };

    auto result = std::make_shared<FunctionDatabase>(ConstructionKey{});
    if (auto registered =
            registerFiles(functions->get(), result->functions_, "Named Function",
                          [](Json const& descriptor) {
                              return parse_curve_(descriptor).and_then(StoredFunction::create);
                          });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerFiles(functions2d->get(), result->functions2d_, "Named 2-ary Function",
                          [](Json const& descriptor) {
                              return parse_grid_(descriptor).transform([](MultiTable2D&& data) {
                                  return std::make_shared<StoredFunction2>(std::move(data));
                              });
                          });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            registerFiles(configFunctions->get(), result->configFunctions_, "Named config function",
                          [](Json const& descriptor) {
                              return parse_config_table_(descriptor)
                                  .transform([](ParametricTable<int, Json>&& data) {
                                      return std::make_shared<StoredConfigFunction>(
                                          std::move(data));
                                  });
                          });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return result;
}

StringList FunctionDatabase::named_functions() const {
    return functions_.keys();
}

StringList FunctionDatabase::named_functions_2d() const {
    return functions2d_.keys();
}

StringList FunctionDatabase::named_config_functions() const {
    return configFunctions_.keys();
}

std::expected<double, StarException> FunctionDatabase::evaluate(String const& name,
                                                                double input) const {
    auto function = functions_.get(name);
    if (!function)
        return std::unexpected(std::move(function.error()));
    return function->get()->evaluate(input);
}

std::expected<double, StarException> FunctionDatabase::evaluate_2d(String const& name, double x,
                                                                   double y) const {
    auto function = functions2d_.get(name);
    if (!function)
        return std::unexpected(std::move(function.error()));
    return function->get()->evaluate(x, y);
}

std::expected<std::shared_ptr<StoredFunction>, StarException>
FunctionDatabase::named_function(String const& name) const {
    auto function = functions_.get(name);
    if (!function)
        return std::unexpected(std::move(function.error()));
    return function->get();
}

std::expected<std::shared_ptr<StoredFunction>, StarException>
FunctionDatabase::function(Json const& configOrName) const {
    if (configOrName.is_type(Json::Type::String)) {
        auto name = configOrName.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return named_function(name->get());
    }
    return parse_curve_(configOrName).and_then(StoredFunction::create);
}

std::expected<std::shared_ptr<StoredFunction2>, StarException>
FunctionDatabase::function_2d(Json const& configOrName) const {
    if (configOrName.is_type(Json::Type::String)) {
        auto name = configOrName.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = functions2d_.get(name->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        return value->get();
    }
    return parse_grid_(configOrName).transform([](MultiTable2D&& data) {
        return std::make_shared<StoredFunction2>(std::move(data));
    });
}

std::expected<std::shared_ptr<StoredConfigFunction>, StarException>
FunctionDatabase::config_function(Json const& configOrName) const {
    if (configOrName.is_type(Json::Type::String)) {
        auto name = configOrName.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = configFunctions_.get(name->get());
        if (!value)
            return std::unexpected(std::move(value.error()));
        return value->get();
    }
    return parse_config_table_(configOrName).transform([](ParametricTable<int, Json>&& data) {
        return std::make_shared<StoredConfigFunction>(std::move(data));
    });
}

namespace {

struct CurveHeader {
    String const& interpolationName;
    String const& boundName;
    std::span<Json const> payload;
};

std::expected<CurveHeader, StarException> curve_header(Json const& descriptor) {
    auto array = descriptor.array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    auto entries = std::span<Json const>(array->get());
    if (entries.empty())
        return std::unexpected(StoredFunctionException("Missing interpolation mode"));
    auto interpolation = entries[0].string_ref();
    if (!interpolation)
        return std::unexpected(std::move(interpolation.error()));
    if (entries.size() < 2)
        return std::unexpected(StoredFunctionException("Missing bound mode"));
    auto bound = entries[1].string_ref();
    if (!bound)
        return std::unexpected(std::move(bound.error()));
    return CurveHeader{interpolation->get(), bound->get(), entries.subspan(2)};
}

template <typename Mode>
concept curve_mode = std::same_as<Mode, InterpolationMode> || std::same_as<Mode, BoundMode>;

template <curve_mode Mode, std::size_t size>
std::expected<Mode, StarException>
read_mode(String const& name, std::array<std::pair<String, Mode>, size> const& choices,
          std::string_view kind) {
    for (auto const& [label, mode] : choices) {
        auto matches = name.equals_ignore_case(label);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (*matches)
            return mode;
    }
    return std::unexpected(StoredFunctionException::format("Unrecognized {} '{}'", kind, name));
}

struct CurveModes {
    InterpolationMode interpolation;
    BoundMode bound;
};

std::expected<CurveModes, StarException> curve_modes(CurveHeader const& header) {
    static const std::array<std::pair<String, InterpolationMode>, 3> interpolations{
        {{"HalfStep", InterpolationMode::HalfStep},
         {"Linear", InterpolationMode::Linear},
         {"Cubic", InterpolationMode::Cubic}}};
    static const std::array<std::pair<String, BoundMode>, 3> bounds{
        {{"Clamp", BoundMode::Clamp},
         {"Extrapolate", BoundMode::Extrapolate},
         {"Wrap", BoundMode::Wrap}}};
    auto interpolation = read_mode(header.interpolationName, interpolations, "InterpolationMode");
    if (!interpolation)
        return std::unexpected(std::move(interpolation.error()));
    auto bound = read_mode(header.boundName, bounds, "BoundMode");
    if (!bound)
        return std::unexpected(std::move(bound.error()));
    return CurveModes{*interpolation, *bound};
}

std::expected<std::reference_wrapper<JsonArray const>, StarException>
point_pair(Json const& entry) {
    auto pair = entry.array_ref();
    if (!pair)
        return pair;
    if (pair->get().size() != 2)
        return std::unexpected(StoredFunctionException("Each point must be a list of size 2"));
    return pair;
}

std::expected<int, StarException> config_threshold(Json const& key) {
    if (key.is_type(Json::Type::Float))
        return key.as<double>().and_then(config_index);
    auto index = key.as<std::int64_t>();
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (!std::in_range<int>(*index))
        return std::unexpected(
            StoredFunctionException::format("Config function threshold {} does not fit int",
                                            *index));
    return static_cast<int>(*index);
}

}  // namespace

std::expected<ParametricFunction<double, double>, StarException>
FunctionDatabase::parse_curve_(Json const& descriptor) {
    auto parsed = [&]() -> std::expected<ParametricFunction<double, double>, StarException> {
        auto header = curve_header(descriptor);
        if (!header)
            return std::unexpected(std::move(header.error()));
        List<std::pair<double, double>> points;
        points.reserve(header->payload.size());
        for (auto const& entry : header->payload) {
            auto pair = point_pair(entry);
            if (!pair)
                return std::unexpected(std::move(pair.error()));
            auto index = pair->get()[0].as<double>();
            if (!index)
                return std::unexpected(std::move(index.error()));
            auto value = pair->get()[1].as<double>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            points.emplace_back(*index, *value);
        }
        auto modes = curve_modes(*header);
        if (!modes)
            return std::unexpected(std::move(modes.error()));
        return ParametricFunction<double, double>::create(std::move(points), modes->interpolation,
                                                          modes->bound);
    }();
    if (!parsed)
        return std::unexpected(
            StoredFunctionException("Error parsing StoredFunction descriptor", parsed.error()));
    return parsed;
}

std::expected<ParametricTable<int, Json>, StarException>
FunctionDatabase::parse_config_table_(Json const& descriptor) {
    auto parsed = [&]() -> std::expected<ParametricTable<int, Json>, StarException> {
        auto entries = descriptor.array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        List<std::pair<int, Json>> points;
        points.reserve(entries->get().size());
        for (auto const& entry : entries->get()) {
            auto pair = point_pair(entry);
            if (!pair)
                return std::unexpected(std::move(pair.error()));
            auto index = config_threshold(pair->get()[0]);
            if (!index)
                return std::unexpected(std::move(index.error()));
            points.emplace_back(*index, pair->get()[1]);
        }
        return ParametricTable<int, Json>::create(std::move(points));
    }();
    if (!parsed)
        return std::unexpected(
            StoredFunctionException("Error parsing StoredConfigFunction descriptor",
                                    parsed.error()));
    return parsed;
}

std::expected<MultiTable2D, StarException> FunctionDatabase::parse_grid_(Json const& descriptor) {
    auto parsed = [&]() -> std::expected<MultiTable2D, StarException> {
        auto header = curve_header(descriptor);
        if (!header)
            return std::unexpected(std::move(header.error()));
        if (header->payload.empty())
            return std::unexpected(StoredFunctionException("Missing Function2 grid"));
        auto grid = header->payload.front().array_ref();
        if (!grid)
            return std::unexpected(std::move(grid.error()));
        if (grid->get().empty())
            return std::unexpected(
                StoredFunctionException("Function2 grid must contain an axis row"));
        auto axisRow = grid->get().front().array_ref();
        if (!axisRow)
            return std::unexpected(std::move(axisRow.error()));
        if (axisRow->get().empty())
            return std::unexpected(
                StoredFunctionException("Function2 axis row must contain a header"));
        auto width = axisRow->get().size() - 1;
        auto height = grid->get().size() - 1;
        MultiTable2D::RangeArray ranges;
        ranges[0].reserve(width);
        for (std::size_t x = 0; x < width; ++x) {
            auto value = axisRow->get()[x + 1].as<float>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            ranges[0].push_back(*value);
        }
        MultiArray2D points;
        if (auto sized = points.set_size({width, height}); !sized)
            return std::unexpected(std::move(sized.error()));
        ranges[1].reserve(height);
        for (std::size_t y = 0; y < height; ++y) {
            auto row = grid->get()[y + 1].array_ref();
            if (!row)
                return std::unexpected(std::move(row.error()));
            if (row->get().size() < 2)
                return std::unexpected(
                    StoredFunctionException("Function2 row must contain an axis and samples"));
            auto axis = row->get()[0].as<float>();
            if (!axis)
                return std::unexpected(std::move(axis.error()));
            ranges[1].push_back(*axis);
            auto cells = row->get()[1].array_ref();
            if (!cells)
                return std::unexpected(std::move(cells.error()));
            if (cells->get().size() != width)
                return std::unexpected(
                    StarException("Number of sample points doesn't match axis size."));
            for (std::size_t x = 0; x < width; ++x) {
                auto value = cells->get()[x].as<float>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                points(x, y) = *value;
            }
        }
        auto modes = curve_modes(*header);
        if (!modes)
            return std::unexpected(std::move(modes.error()));
        MultiTable2D table;
        if (auto assigned = table.assign(std::move(ranges), std::move(points)); !assigned)
            return std::unexpected(std::move(assigned.error()));
        table.set_interpolation_mode(modes->interpolation);
        table.set_bound_mode(modes->bound);
        return table;
    }();
    if (!parsed)
        return std::unexpected(
            StoredFunctionException("Error parsing function2 descriptor", parsed.error()));
    return parsed;
}

}  // namespace Star
