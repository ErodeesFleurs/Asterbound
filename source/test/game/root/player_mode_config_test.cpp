#include "gtest/gtest.h"

import std;
import star.item_database;
import star.json;
import star.player_types;
import star.string;
import star.test_check;

using namespace Star;

namespace {

TEST(PlayerModeConfig, DeathDropPolicyPreservesJsonRules) {
    auto makeMode = [](Json value) {
        return PlayerModeConfig::create(JsonObject{{"deathDropItemTypes", std::move(value)}});
    };
    for (Json const& value : {Json{}, Json(JsonObject{}),
                              Json(JsonObject{{"hunger", Json{}},
                                              {"allowBeamUpUnderground", Json{}},
                                              {"reviveCostPercentile", Json{}},
                                              {"permadeath", Json{}}})}) {
        auto defaults = PlayerModeConfig::create(value);
        if (!test_check(bool(defaults),
                        "null or missing mode values retain legacy defaults"))
            return;
        test_check(defaults->hunger && !defaults->allowBeamUpUnderground &&
                       defaults->reviveCostPercentile == 0 && !defaults->permadeath &&
                       !defaults->deathDropPolicy.drops_all() &&
                       defaults->deathDropPolicy.selected_types() == std::nullopt,
                   "defaults do not drop inventory");
    }

    auto all = makeMode("all");
    test_check(all && all->deathDropPolicy.drops_all(),
               "only the exact scalar all drops everything");
    for (String const& spelling :
         {String("ALL"), String("material"), String("unexpected-scalar")}) {
        auto none = makeMode(spelling);
        test_check(none && !none->deathDropPolicy.drops_all() &&
                       none->deathDropPolicy.selected_types() == std::nullopt,
                   "other scalars select no drops without validating an item type name");
    }
    test_check(!makeMode(Json{}) && !makeMode(7) &&
                   !makeMode(JsonArray{"unknown-before-wrong-shape", 7}),
               "explicit null, non-string scalars and non-string list entries fail at "
               "configuration load");

    auto empty = makeMode(JsonArray{});
    auto mixed = makeMode(JsonArray{"MATerial", "material", "GENERIC", "generic"});
    auto unknown = makeMode(JsonArray{"material", "all", "later-unknown"});
    if (!test_check(empty && mixed && unknown,
                    "all correctly shaped lists load regardless of ItemType names"))
        return;
    auto noMatches = empty->deathDropPolicy.selected_types();
    test_check(noMatches && *noMatches && !(**noMatches).contains(ItemType::MaterialItem),
               "empty list stays a selection with no matching types");
    auto types = mixed->deathDropPolicy.selected_types();
    test_check(types && *types && (**types).contains(ItemType::MaterialItem) &&
                   (**types).contains(ItemType::Generic) &&
                   !(**types).contains(ItemType::ActiveItem),
               "mixed case and duplicates select exactly the named types");
    auto deferred = unknown->deathDropPolicy.selected_types();
    test_check(!deferred && std::string_view(deferred.error().what()).find("Key 'all'") !=
                                std::string_view::npos,
               "selection reports the first invalid array item, including all used as an "
               "ItemType");
}

}  // namespace
