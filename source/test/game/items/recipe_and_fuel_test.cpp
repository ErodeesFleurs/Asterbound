#include "gtest/gtest.h"

import std;
import star.container_entity;
import star.format;
import star.hash;
import star.item_database;
import star.item_descriptor;
import star.item_recipe;
import star.json;
import star.map;
import star.set;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(ItemTest, RecipeCurrencyHashIgnoresBucketLayout) {
    auto output = ItemDescriptor::create("dirtmaterial");
    if (!test_check(bool(output), "construct recipe output"))
        return;
    ItemRecipe forward{};
    forward.output = *output;
    forward.matchInputParameters = true;
    forward.currencyInputs["money"] = 4;
    forward.currencyInputs["essence"] = 7;
    ItemRecipe reverse{};
    reverse.output = *output;
    reverse.matchInputParameters = true;
    reverse.currencyInputs.reserve(128);
    reverse.currencyInputs["essence"] = 7;
    reverse.currencyInputs["money"] = 4;
    for (unsigned i = 1; i <= 32; ++i) {
        forward.currencyInputs[String(Star::format("token{}", i))] = i;
        auto j = 33 - i;
        reverse.currencyInputs[String(Star::format("token{}", j))] = j;
    }
    test_check(forward == reverse, "currency layout is not part of recipe identity");
    test_check(ValueHash<ItemRecipe>{}(forward) == ValueHash<ItemRecipe>{}(reverse),
               "equal recipes have identical hashes");
    HashSet<ItemRecipe> recipes{forward};
    test_check(recipes.contains(reverse), "recipe set can look up the equivalent recipe");
    test_check(!recipes.add(reverse) && recipes.size() == 1,
               "recipe set deduplicates the equivalent recipe");
    auto serialized = reverse.to_json();
    if (!test_check(bool(serialized), "serialize recipe"))
        return;
    test_check(serialized->get<bool>("matchInputParameters") == true,
               "keep the recipe option's JSON key");
    test_check(serialized->get("currencyInputs").and_then([](Json const& value) {
        return value.get<std::uint64_t>("money");
    }) == 4u,
               "keep the currency map's JSON key and value");
}

TEST(ContainerFuelTest, WholeItemsSaturateWithoutWrapping) {
    constexpr auto MAX = std::numeric_limits<std::uint64_t>::max();
    auto check = [](FuelContribution fuel, std::uint64_t consumed, std::uint64_t added) {
        EXPECT_EQ(fuel.consumed, consumed);
        EXPECT_EQ(fuel.added, added);
    };
    check(fuel_contribution(0, MAX, MAX), 0, 0);
    check(fuel_contribution(MAX, 0, MAX), 0, 0);
    check(fuel_contribution(MAX, MAX, 0), 0, 0);
    check(fuel_contribution(MAX, 1, MAX), MAX, MAX);
    check(fuel_contribution(MAX, MAX, MAX), 1, MAX);
    check(fuel_contribution(MAX, 2, MAX), MAX / 2 + 1, MAX);
    check(fuel_contribution(MAX, 2, MAX / 2), MAX / 2, MAX - 1);
    check(fuel_contribution(12, 4, 6), 3, 12);
}

TEST(ContainerFuelTest, RejectsNegativesWithoutNarrowingPositiveValues) {
    EXPECT_FALSE(fuel_value(-1));
    EXPECT_FALSE(fuel_value(-0.25));
    EXPECT_FALSE(fuel_value("1"));
    EXPECT_FALSE(fuel_value(0x1p64));
    EXPECT_TRUE(fuel_value(1.75) == 1u);
    EXPECT_TRUE(fuel_value(0x1p63) == (std::uint64_t{1} << 63));
    EXPECT_TRUE(fuel_value(9007199254740993LL) == 9007199254740993ULL);
}

TEST(ItemTest, ParameterizedRecipeStock) {
    constexpr unsigned VARIANTS = 1024;
    RecipeStock stock;
    std::vector<ItemDescriptor> inputs;
    inputs.reserve(VARIANTS);
    for (unsigned grade = 1; grade <= VARIANTS; ++grade) {
        auto input = ItemDescriptor::create("gradedore", grade, JsonObject{{"grade", grade}});
        if (!test_check(input.has_value(), "create graded ingredient"))
            return;
        inputs.push_back(std::move(*input));
        stock.add(inputs.back());
        stock.add(inputs.back());
    }
    for (auto const& input : inputs) {
        if (!test_check(ItemDatabase::get_count_of_item(stock, input, true) ==
                            2 * input.count(),
                        "exact ingredient stock retains each grade's own count"))
            return;
    }
    test_check(ItemDatabase::get_count_of_item(stock, inputs.front(), false) ==
                   VARIANTS * (VARIANTS + 1),
               "name-only ingredient stock sums all grades");
}

}  // namespace
