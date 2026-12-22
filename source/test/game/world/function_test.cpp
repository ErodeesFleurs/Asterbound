import std;
import star.format;
import star.json;
import star.list;
import star.interpolation;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.stored_functions;
import star.game_test;
import star.root;

import star.math_common;

#include "gtest/gtest.h"

using namespace Star;

namespace {
template <typename T>
concept can_borrow_index = requires(T&& t) { std::forward<T>(t).index(0); };
template <typename T>
concept can_borrow_value = requires(T&& t) { std::forward<T>(t).value(0); };
template <typename T>
concept can_borrow_bin = requires(T&& t) { std::forward<T>(t).get(0); };
template <typename T>
concept can_invert = requires(T& t) { t.invert(); };

using Table = ParametricTable<int>;
static_assert(can_borrow_index<Table const&> && can_borrow_value<Table const&> &&
              can_borrow_bin<Table const&>);
static_assert(!can_borrow_index<Table> && !can_borrow_value<Table> && !can_borrow_bin<Table>);
static_assert(!can_borrow_index<Table const> && !can_borrow_value<Table const> &&
              !can_borrow_bin<Table const>);
static_assert(!can_invert<ParametricTable<int, long>>);
}  // namespace

TEST(ParametricTableTest, StrictPredecessorBins) {
    Table table;
    EXPECT_FALSE(table.get(0));
    EXPECT_EQ(table.insert(20, 2), 0u);
    EXPECT_EQ(table.insert(10, 1), 0u);
    EXPECT_EQ(table.insert(20, 3), 2u);
    EXPECT_EQ(table.insert(30, 4), 3u);
    for (auto [query, expected] :
         {std::pair{9, 1}, {10, 1}, {19, 1}, {20, 1}, {21, 3}, {30, 3}, {31, 4}}) {
        auto bin = table.get(query);
        ASSERT_TRUE(bin);
        EXPECT_EQ(bin->get(), expected);
    }
    EXPECT_FALSE(table.value(table.size()));
    EXPECT_FALSE(table.index(table.size()));
    table.clear();
    EXPECT_TRUE(table.empty());
}

TEST(ParametricTableTest, BulkCreationAndMoveOnlyValues) {
    std::vector<std::pair<int, int>> points{{2, 20}, {1, 10}};
    auto table = Table::create(points);
    ASSERT_TRUE(table);
    EXPECT_EQ(points.front().first, 2);
    EXPECT_EQ(table->index(0)->get(), 1);
    points.emplace_back(1, 30);
    EXPECT_FALSE(Table::create(points));

    std::vector<std::pair<int, std::unique_ptr<int>>> owned;
    owned.emplace_back(2, std::make_unique<int>(20));
    owned.emplace_back(1, std::make_unique<int>(10));
    auto moved = ParametricTable<int, std::unique_ptr<int>>::create(std::move(owned));
    ASSERT_TRUE(moved);
    EXPECT_EQ(*moved->value(0)->get(), 10);
    EXPECT_EQ(*moved->value(1)->get(), 20);
}

TEST(ParametricTableTest, InvertOrLeaveUnchanged) {
    Table table;
    EXPECT_TRUE(table.invert());
    table.insert(1, 10);
    ASSERT_TRUE(table.invert());
    ASSERT_TRUE(table.invert());
    table.insert(2, 20);
    ASSERT_TRUE(table.is_invertible());
    ASSERT_TRUE(table.invert());
    EXPECT_EQ(table.index(0)->get(), 10);
    EXPECT_EQ(table.value(1)->get(), 2);
    ASSERT_TRUE(table.invert());
    table.insert(3, 5);
    EXPECT_FALSE(table.is_invertible());
    EXPECT_FALSE(table.invert());
    EXPECT_EQ(table.index(2)->get(), 3);
    EXPECT_EQ(table.value(2)->get(), 5);
    table.clear();
    table.insert(1, 10);
    table.insert(2, 10);
    EXPECT_FALSE(table.is_invertible());
    EXPECT_FALSE(table.invert());
    EXPECT_EQ(table.index(1)->get(), 2);
}

TEST(ParametricTableTest, CheckedConversionsPreserveModes) {
    ParametricTable<double> duplicates;
    duplicates.insert(1, 2);
    duplicates.insert(1, 3);
    EXPECT_FALSE(Table::convert(duplicates));

    ParametricFunction<double> function;
    function.set_interpolation_mode(InterpolationMode::Cubic);
    function.set_bound_mode(BoundMode::Extrapolate);
    function.insert(1, 2);
    function.insert(2, 4);
    auto converted = ParametricFunction<float>::convert(function);
    ASSERT_TRUE(converted);
    EXPECT_EQ(converted->interpolation_mode(), InterpolationMode::Cubic);
    EXPECT_EQ(converted->bound_mode(), BoundMode::Extrapolate);
    EXPECT_EQ(converted->index(0)->get(), 1);
    EXPECT_EQ(converted->value(1)->get(), 4);

    ParametricTable<double> source;
    source.insert(1.5, 1);
    EXPECT_FALSE(Table::convert(source));
    source.clear();
    source.insert(1, 1e100);
    EXPECT_FALSE(Table::convert(source));
}

TEST(StoredFunctionTest, All) {
    List<std::pair<double, double>> values = {{0.0f, 0.0f},
                                              {1.0f, 1.0f},
                                              {2.0f, 4.0f},
                                              {3.0f, 9.0f},
                                              {4.0f, 16.0f}};
    auto function = ParametricFunction<double, double>::create(values, InterpolationMode::Linear,
                                                               BoundMode::Clamp);
    ASSERT_TRUE(function);
    auto levelingFunction = StoredFunction::create(*function);
    ASSERT_TRUE(levelingFunction);

    auto interpolated = function->interpolate(2.5f);
    ASSERT_TRUE(interpolated);
    EXPECT_LT(std::fabs(*interpolated - 6.5f), 0.001f);

    auto result = (*levelingFunction)->search(16.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 16.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 4.0f), 0.001f);

    result = (*levelingFunction)->search(0.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 0.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 0.0f), 0.001f);

    result = (*levelingFunction)->search(6.5f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 6.5f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 2.5f), 0.001f);

    List<std::pair<double, double>> swordsValues = {{0.0f, 0.0f},
                                                    {1.0f, 10.0f},
                                                    {100.0f, 500.0f},
                                                    {9999.0f, 9999999.0f}};
    auto swordsFunction =
        ParametricFunction<double, double>::create(swordsValues, InterpolationMode::Linear,
                                                   BoundMode::Clamp);
    ASSERT_TRUE(swordsFunction);
    auto swordsLevelingFunction = StoredFunction::create(*swordsFunction);
    ASSERT_TRUE(swordsLevelingFunction);

    result = (*swordsLevelingFunction)->search(0.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 0.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 0.0f), 0.001f);

    result = (*swordsLevelingFunction)->search(10.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 10.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 1.0f), 0.001f);

    result = (*swordsLevelingFunction)->search(500.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 500.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 100.0f), 0.001f);

    result = (*swordsLevelingFunction)->search(501.0f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 501.0f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 100.0f), 0.001f);

    result = (*swordsLevelingFunction)->search(500.01f);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->found);
    EXPECT_LT(std::fabs(result->value - 500.01f), 0.001f);
    EXPECT_LT(std::fabs(result->solution - 100.0f), 0.001f);
}

namespace {

using Curve = ParametricFunction<double, double>;

std::expected<std::shared_ptr<StoredFunction>, StarException>
make_curve(std::initializer_list<std::pair<double, double>> points,
           InterpolationMode mode = InterpolationMode::Linear) {
    return Curve::create(std::vector(points), mode).and_then(StoredFunction::create);
}

#pragma float_control(precise, on, push)
const GameTestRegistration INVALID_SEARCHES(
    "StoredCurveContract", "RejectsInvalidSearchArgumentsAndSamples", [](GameTest&) {
        auto curve = make_curve({{0, 0}, {1, 10}});
        if (!GameTest::check(curve.has_value(), "create a direction-preserving curve"))
            return;
        constexpr double NAN = std::numeric_limits<double>::quiet_NaN();
        constexpr double INFINITY = std::numeric_limits<double>::infinity();
        for (double invalid : {NAN, INFINITY, -INFINITY}) {
            GameTest::check(!(*curve)->search(invalid), "reject nonfinite search target");
            GameTest::check(!(*curve)->search(5, invalid), "reject nonfinite search tolerance");
        }
        GameTest::check(!(*curve)->search(5, -1), "reject negative search tolerance");

        auto reversal = make_curve({{0, 0}, {1, 10}, {2, 0}});
        GameTest::check(reversal && (*reversal)->monotonicity() == Monotonicity::None &&
                            !(*reversal)->search(0),
                        "direction-changing samples fail inverse search even at an endpoint");
        auto nonfinite = make_curve({{0, 0}, {1, INFINITY}, {2, INFINITY}});
        GameTest::check(nonfinite && !(*nonfinite)->search(0),
                        "nonfinite table sample fails inverse search");
        constexpr double LARGEST = std::numeric_limits<double>::max();
        auto overflowingSpan = make_curve({{-LARGEST, 0}, {LARGEST, 10}});
        GameTest::check(overflowingSpan && !(*overflowingSpan)->search(5),
                        "reject a span that overflows the forward index mapping");
    });
#pragma float_control(pop)

const GameTestRegistration FLAT_AND_DECLINING(
    "StoredCurveContract", "SearchesSingletonFlatDecliningAndPlateauCurves", [](GameTest&) {
        auto single = make_curve({{4, 7}}, InterpolationMode::Cubic);
        auto flat = make_curve({{0, 7}, {8, 7}});
        auto plateau = make_curve({{0, 0}, {1, 4}, {3, 4}, {4, 8}});
        auto declining = make_curve({{0, 12}, {6, 0}});
        if (!GameTest::check(single && flat && plateau && declining,
                             "create the four inverse search inputs"))
            return;

        auto only = (*single)->search(7, 0);
        GameTest::check(only && only->found && only->solution == 4 && only->value == 7,
                        "singleton retains its coordinate");
        auto middle = (*flat)->search(7, 0);
        GameTest::check(middle && middle->found && middle->solution == 4 && middle->value == 7,
                        "flat hit selects midpoint");
        auto above = (*flat)->search(8, 0.5);
        GameTest::check(above && !above->found && above->solution == 8 && above->value == 7,
                        "flat miss clips to the last point");
        auto level = (*plateau)->search(4, 0);
        GameTest::check(level && level->found && level->solution >= 1 && level->solution <= 3 &&
                            level->value == 4,
                        "a plateau target does not need a unique input");
        auto exact = (*declining)->search(6, 0);
        GameTest::check(exact && exact->found && exact->solution == 3 && exact->value == 6 &&
                            exact->targetValue == 6 && exact->searchTolerance == 0,
                        "search works with descending values and zero tolerance");
        auto below = (*declining)->search(-0.5, 0.5);
        GameTest::check(below && below->found && below->solution == 6 && below->value == 0,
                        "declining curve selects the endpoint nearest an out-of-range target");
    });

const GameTestRegistration
    CUBIC_SEARCH("StoredCurveContract", "SearchUsesActualCubicInterpolant", [](GameTest&) {
        auto curve = make_curve({{0, 0}, {1, 0}, {2, 1}, {6, 100}}, InterpolationMode::Cubic);
        if (!GameTest::check(curve && (*curve)->monotonicity() == Monotonicity::Increasing,
                             "the sampled values only increase despite interior reversal"))
            return;
        auto overshoot = (*curve)->evaluate(1.5);
        GameTest::check(overshoot && *overshoot < -1,
                        "the actual curve overshoots below the sample interval");
        auto clamped = (*curve)->search(-1, 0);
        GameTest::
            check(clamped && !clamped->found && clamped->solution == 0 && clamped->value == 0,
                  "targets beyond endpoint values still clamp even when the cubic overshoots");
        auto result = (*curve)->search(0.5, 1e-8);
        if (!GameTest::
                check(result && result->found && result->solution > 1.5 && result->solution < 2,
                      "search crosses an overshoot while retaining a bracket for an interior root"))
            return;
        auto actual = (*curve)->evaluate(result->solution);
        GameTest::
            check(actual && *actual == result->value &&
                      std::abs(*actual - result->targetValue) <= result->searchTolerance,
                  "search returns a root of forward Cubic evaluation, not a linear approximation");
    });

const GameTestRegistration SEARCH_RESOLUTION(
    "StoredCurveContract", "SearchHandlesJumpsAndFloatingPointStagnation", [](GameTest&) {
        auto step = make_curve({{0, 0}, {1, 10}}, InterpolationMode::HalfStep);
        constexpr double EPSILON = std::numeric_limits<double>::epsilon();
        auto adjacent = make_curve({{1, 0}, {1 + EPSILON, 10}});
        constexpr double LARGEST = std::numeric_limits<double>::max();
        auto large = make_curve({{LARGEST / 2, 0}, {LARGEST, 10}});
        if (!GameTest::check(step && adjacent && large,
                             "create jump, adjacent-coordinate, and huge-coordinate curves"))
            return;
        auto gap = (*step)->search(8, 1);
        GameTest::check(gap && !gap->found && gap->value == 10,
                        "HalfStep does not report a solution in its jump");
        auto edge = (*step)->search(10, 0);
        GameTest::check(edge && edge->found, "HalfStep can still find an attained value");
        auto stalled = (*adjacent)->search(2, 0);
        GameTest::check(stalled && !stalled->found && stalled->solution == 1 && stalled->value == 0,
                        "adjacent coordinates terminate with the closer value");
        auto midpoint = (*large)->search(5);
        constexpr double MIDDLE_INDEX = LARGEST / 2 + LARGEST / 4;
        GameTest::check(midpoint && midpoint->found && midpoint->solution == MIDDLE_INDEX,
                        "huge same-sign coordinates do not overflow the midpoint");
    });

const GameTestRegistration INLINE_CURVE(
    "StoredCurveContract", "InlineCurvePreservesModesAndOwnsSamples", [](GameTest& fixture) {
        auto database = fixture.root().content().get<FunctionDatabase>();
        if (!GameTest::check(database.has_value(), "load function catalog"))
            return;
        auto curve = (*database)->function(
            JsonArray{"lInEaR", "ExTrApOlAtE", JsonArray{2, 8}, JsonArray{0, 2}});
        if (!GameTest::check(curve.has_value(),
                             "parse and own an unsorted inline curve with case-insensitive modes"))
            return;
        auto interior = (*curve)->evaluate(1);
        auto extrapolated = (*curve)->evaluate(3);
        GameTest::check(interior && *interior == 5 && extrapolated && *extrapolated == 11,
                        "inline curve retains forward interpolation and extrapolation after "
                        "descriptor destruction");
        GameTest::check(!(*database)->function(JsonArray{"Linear", "Clamp"}),
                        "empty inline 1D curve is rejected");
        GameTest::check(!(*database)->function(
                            JsonArray{"Linear", "Clamp", JsonArray{1, 2}, JsonArray{1, 3}}),
                        "duplicate inline 1D keys are rejected independently of 2D axes");
    });

#pragma float_control(precise, on, push)
const GameTestRegistration CONFIG_BINS(
    "StoredCurveContract", "ConfigBinsValidateThenTruncateKeysAndQueries", [](GameTest& fixture) {
        auto database = fixture.root().content().get<FunctionDatabase>();
        if (!GameTest::check(database.has_value(), "load function catalog"))
            return;
        auto config = (*database)->config_function(JsonArray{
            JsonArray{3.9, "three"},
            JsonArray{1.9, "one"},
            JsonArray{2.9, "two"},
        });
        if (!GameTest::check(config.has_value(), "fractional descriptor keys truncate and sort"))
            return;
        for (auto [input, label] : {std::pair{1.0, std::string_view("one")},
                                    {2, "one"},
                                    {2.9, "one"},
                                    {3, "two"},
                                    {4, "three"}}) {
            auto bin = (*config)->get(input);
            GameTest::check(bin && *bin == Json(label),
                            "query uses the strict predecessor of the truncated key");
        }
        auto negative = (*database)->config_function(JsonArray{
            JsonArray{-2, "first"},
            JsonArray{-1, "second"},
            JsonArray{0, "third"},
        });
        if (GameTest::check(negative.has_value(), "parse negative descriptor keys")) {
            auto bin = (*negative)->get(-0.75);
            GameTest::check(bin && *bin == Json("second"),
                            "negative fractional query truncates toward zero, not down");
        }

        constexpr std::int64_t MINIMUM = std::numeric_limits<int>::min();
        constexpr std::int64_t MAXIMUM = std::numeric_limits<int>::max();
        auto limits = (*database)->config_function(JsonArray{
            JsonArray{MINIMUM, "first"},
            JsonArray{0, "middle"},
            JsonArray{MAXIMUM, "last"},
        });
        if (!GameTest::check(limits.has_value(),
                             "both integer descriptor boundary keys are accepted"))
            return;
        auto smallest = (*limits)->get(static_cast<double>(MINIMUM) - 0.75);
        auto largest = (*limits)->get(static_cast<double>(MAXIMUM) + 0.75);
        GameTest::
            check(smallest && *smallest == Json("first") && largest && *largest == Json("middle"),
                  "fractions beyond the endpoints are accepted when the truncated value is an int");
        for (auto invalid : {MINIMUM - 1, MAXIMUM + 1}) {
            GameTest::check(!(*limits)->get(static_cast<double>(invalid)),
                            "queries beyond the truncated integer range are rejected");
            GameTest::check(!(*database)->config_function(
                                JsonArray{JsonArray{invalid, "out of range"}}),
                            "integer descriptor keys outside the int range are rejected");
            GameTest::check(!(*database)->config_function(
                                JsonArray{JsonArray{static_cast<double>(invalid), "out of range"}}),
                            "floating-point descriptor keys outside the int range are rejected");
        }
        constexpr double NAN = std::numeric_limits<double>::quiet_NaN();
        constexpr double INFINITY = std::numeric_limits<double>::infinity();
        for (double invalid : {NAN, INFINITY, -INFINITY}) {
            GameTest::check(!(*limits)->get(invalid), "nonfinite config query is rejected");
            GameTest::check(!(*database)->config_function(
                                JsonArray{JsonArray{invalid, "nonfinite"}}),
                            "nonfinite floating-point descriptor keys are rejected");
        }
    });
#pragma float_control(pop)

const GameTestRegistration INLINE_GRID(
    "StoredCurveContract", "InlineGridPreservesAxesAndSampleLayout", [](GameTest& fixture) {
        auto database = fixture.root().content().get<FunctionDatabase>();
        if (!GameTest::check(database.has_value(), "load function catalog"))
            return;
        auto grid = (*database)->function_2d(JsonArray{"Linear", "Clamp",
                                                       JsonArray{
                                                           JsonArray{Json(), 0.125, 0.375},
                                                           JsonArray{0.25, JsonArray{0.5, 1.25}},
                                                           JsonArray{0.75, JsonArray{2.0, 4.25}},
                                                       }});
        if (!GameTest::check(grid.has_value(),
                             "parse the historical header and row payload into an owning grid"))
            return;
        struct Sample {
            double x;
            double y;
            double expected;
        };
        // Dyadic inputs distinguish transposed cells and axes without depending on compiler excess precision.
        for (auto const& [x, y, expected] : std::array<Sample, 5>{
                 {{-1, -1, 0.5}, {1, -1, 1.25}, {-1, 1, 2.0}, {1, 1, 4.25}, {0.25, 0.5, 2.0}}}) {
            auto actual = (*grid)->evaluate(x, y);
            GameTest::check(actual && *actual == expected,
                            "clamped corners and the bilinear center match the authored surface");
        }
    });

const GameTestRegistration DUPLICATE_AND_EMPTY_AXES(
    "StoredCurveContract", "DuplicateAxesAndEmptyAxesKeepForwardSemantics", [](GameTest& fixture) {
        MultiTable2D table;
        if (GameTest::check(table.set_range(0, {1, 1}) && table.set_range(1, {2}) &&
                                table.set({0, 0}, 3) && table.set({1, 0}, 7),
                            "direct table allows equal neighboring coordinates")) {
            auto value = table.interpolate({1, 2});
            GameTest::check(value && *value == 3,
                            "direct table chooses the lower equal coordinate");
            GameTest::check(table.set_range(1, {}) && !table.interpolate({1, 2}),
                            "direct empty axis fails on interpolation, not setup");
        }

        auto database = fixture.root().content().get<FunctionDatabase>();
        if (!GameTest::check(database.has_value(), "load function catalog"))
            return;
        auto duplicate = (*database)->function_2d(JsonArray{"Linear", "Clamp",
                                                            JsonArray{
                                                                JsonArray{Json(), 1, 1},
                                                                JsonArray{2, JsonArray{3, 7}},
                                                                JsonArray{2, JsonArray{11, 13}},
                                                            }});
        if (GameTest::check(duplicate.has_value(),
                            "inline parser preserves duplicates on both axes")) {
            auto value = (*duplicate)->evaluate(1, 2);
            GameTest::check(value && *value == 3,
                            "inline grid also chooses lower equal coordinates");
        }
        for (auto const& emptyAxis :
             {JsonArray{JsonArray{Json()}, JsonArray{2, JsonArray{}}},
              JsonArray{JsonArray{Json(), 1}}, JsonArray{JsonArray{Json()}}}) {
            auto empty = (*database)->function_2d(JsonArray{"Linear", "Clamp", emptyAxis});
            GameTest::check(empty && !(*empty)->evaluate(1, 2),
                            "inline empty axes parse but fail on the first sample");
        }
        GameTest::check(!(*database)->function_2d(
                            JsonArray{"Linear", "Clamp", JsonArray{JsonArray{}}}),
                        "missing grid header is a descriptor error, not a valid empty axis");
    });

}  // namespace
