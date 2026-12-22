import std;
import star.format;
import star.json;
import star.multi_array_interpolator;
import star.multi_table;
import star.stored_functions;
import star.game_test;
import star.root;

import star.math_common;

#include "gtest/gtest.h"

using namespace Star;

namespace {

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
