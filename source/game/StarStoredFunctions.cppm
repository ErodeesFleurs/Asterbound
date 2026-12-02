module;
import std;
import star.string;
import star.format;
import star.json;

import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;

namespace Star {
class Assets;

struct StoredFunctionExceptionTag {
    static constexpr std::string_view name() {
        return "StoredFunctionException";
    }
};
using StoredFunctionException = StarError<StoredFunctionExceptionTag, StarException>;

enum class Monotonicity { Flat, Increasing, Decreasing, None };

// Interpolated function from single input to single output read from
// configuration.
class StoredFunction {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    struct SearchResult {
        double target_value;
        double search_tolerance;

        // Whether or not a solution was found within the given tolerance.
        bool found;
        // The resulting input that was found.
        double solution;
        // The value that is gotten from evaluating the function at the solution.
        double value;
    };

    static constexpr double default_search_tolerance = 0.001;

    [[nodiscard]] static std::expected<std::shared_ptr<StoredFunction>, StarException>
    create(ParametricFunction<double, double> data);
    StoredFunction(ConstructionKey, ParametricFunction<double, double> data,
                   Monotonicity monotonicity);

    Monotonicity monotonicity() const;

    [[nodiscard]] std::expected<double, StarException> evaluate(double input) const;

    // Search the sampled domain of a curve whose samples do not change direction.
    // Targets beyond the endpoint values clamp; cubic roots need not be unique.
    [[nodiscard]] std::expected<SearchResult, StarException>
    search(double target_value, double value_tolerance = default_search_tolerance) const;
private:
    Monotonicity m_monotonicity;
    ParametricFunction<double, double> m_function;
};

// Interpolated function from two inputs to an output read from configuration.
class StoredFunction2 {
public:
    explicit StoredFunction2(MultiTable2D table);

    [[nodiscard]] std::expected<double, StarException> evaluate(double x, double y) const;
private:
    MultiTable2D m_table;
};

// Function from a single input to some generic configuration.
class StoredConfigFunction {
public:
    explicit StoredConfigFunction(ParametricTable<int, Json> data);

    [[nodiscard]] std::expected<Json, StarException> get(double input) const;
private:
    ParametricTable<int, Json> m_data;
};

class FunctionDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<FunctionDatabase>, StarException>
    create(Assets const& assets);
    explicit FunctionDatabase(ConstructionKey) {}

    StringList named_functions() const;
    StringList named_functions_2d() const;
    StringList named_config_functions() const;

    [[nodiscard]] std::expected<double, StarException> evaluate(String const& name,
                                                                double input) const;
    [[nodiscard]] std::expected<double, StarException> evaluate_2d(String const& name, double x,
                                                                   double y) const;
    [[nodiscard]] std::expected<std::shared_ptr<StoredFunction>, StarException>
    named_function(String const& name) const;

    // A JSON string resolves a catalog entry; an inline descriptor owns its parsed table.
    [[nodiscard]] std::expected<std::shared_ptr<StoredFunction>, StarException>
    function(Json const& config_or_name) const;
    [[nodiscard]] std::expected<std::shared_ptr<StoredFunction2>, StarException>
    function_2d(Json const& config_or_name) const;
    [[nodiscard]] std::expected<std::shared_ptr<StoredConfigFunction>, StarException>
    config_function(Json const& config_or_name) const;
private:
    [[nodiscard]] static std::expected<ParametricFunction<double, double>, StarException>
    parse_curve(Json const& descriptor);
    [[nodiscard]] static std::expected<ParametricTable<int, Json>, StarException>
    parse_config_table(Json const& descriptor);
    [[nodiscard]] static std::expected<MultiTable2D, StarException>
    parse_grid(Json const& descriptor);

    StringMap<std::shared_ptr<StoredFunction>> m_functions;
    StringMap<std::shared_ptr<StoredFunction2>> m_functions_2d;
    StringMap<std::shared_ptr<StoredConfigFunction>> m_config_functions;
};

}  // namespace Star

export module star.stored_functions;

export namespace Star {
using ::Star::StoredFunctionExceptionTag;
using ::Star::StoredFunctionException;
using ::Star::Monotonicity;
using ::Star::StoredFunction;
using ::Star::StoredFunction2;
using ::Star::StoredConfigFunction;
using ::Star::FunctionDatabase;
}  // namespace Star
