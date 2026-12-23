#include "gtest/gtest.h"

import std;
import star.item_descriptor;
import star.json;
import star.list;
import star.map;
import star.quest_template_database;
import star.string;
import star.test_check;
import star.vector;

using namespace Star;

namespace {

TEST(RootTest, QuestTemplateItemBoundaries) {
    for (auto const& config :
         {Json(JsonObject{{"id", "borrowed-quest"}}), Json(JsonObject{{"id", "borrowed-quest"},
                                                                      {"rewards", Json()},
                                                                      {"requiredItems", Json()},
                                                                      {"parameters", Json()},
                                                                      {"scriptConfig", Json()},
                                                                      {"requiredShipLevel", Json()},
                                                                      {"updateDelta", Json()}})}) {
        auto quest = QuestTemplate::create(config);
        if (!test_check(quest.has_value(), "accept omitted and nullable fields"))
            return;
        auto const& entry = **quest;
        test_check(entry.rewards.empty() && entry.requiredItems.empty() &&
                       entry.parameterExamples.empty() && entry.moneyRange == Vec2U(0, 0) &&
                       entry.rewardParameters.empty() && entry.prerequisiteQuests.empty() &&
                       entry.scriptConfig == Json(JsonObject{}) && !entry.requiredShipLevel &&
                       entry.updateDelta == 10u,
                   "legacy template defaults");
    }
    auto config = Json::parse_json(R"JSON({
    "id": "borrowed-quest",
    "parameters": {
      "absent": {"type": "item"},
      "null": {"type": "item", "example": null},
      "value": {"type": "item", "example": {"name": "money", "count": 3}}
    },
    "scriptConfig": {"probe": {"source": "shared"}},
    "moneyRange": [3, 8],
    "rewardParameters": ["reward"],
    "prerequisites": ["prerequisite"],
    "requiredShipLevel": 0,
    "updateDelta": 0,
    "rewards": [[], ["money", ["torch", 2, {"colorIndex": 4}]]],
    "requiredItems": [null, {"name": "money", "count": 5}]
  })JSON");
    if (!test_check(config.has_value(), "parse template with examples"))
        return;
    auto quest = QuestTemplate::create(*config);
    if (!test_check(quest.has_value(), "load item-bearing template"))
        return;
    auto const& entry = **quest;
    auto const& examples = entry.parameterExamples;
    auto nullExample = examples.find_ref("null");
    auto valueExample = examples.find_ref("value");
    test_check(!examples.contains("absent") && nullExample && nullExample->get().type == "item" &&
                   nullExample->get().example.is_null(),
               "distinguish omitted and explicit null examples");
    test_check(valueExample && valueExample->get().type == "item" &&
                   valueExample->get().example.get<std::uint64_t>("count") == 3u,
               "retain typed item example");
    test_check(entry.scriptConfig.query("probe.source") == Json("shared"),
               "script config keeps nested fields");
    test_check(entry.moneyRange == Vec2U(3, 8) &&
                   entry.rewardParameters == List<String>{"reward"} &&
                   entry.prerequisiteQuests == List<String>{"prerequisite"} &&
                   entry.requiredShipLevel == 0u && entry.updateDelta == 0u,
               "accept explicit zero and nonempty requirements");
    test_check(entry.rewards.size() == 2 && entry.rewards[0].empty() &&
                   entry.rewards[1].size() == 2 && entry.rewards[1][0].name() == "money" &&
                   entry.rewards[1][1].name() == "torch" && entry.rewards[1][1].count() == 2 &&
                   entry.rewards[1][1].parameters().get<std::int64_t>("colorIndex") == 4,
               "preserve empty option, item order, counts and item parameters");
    test_check(entry.requiredItems.size() == 2 && entry.requiredItems[0].is_null() &&
                   entry.requiredItems[1].count() == 5,
               "retain null and nonempty required items");
    for (auto const& fields :
         {JsonObject{{"rewards", false}}, JsonObject{{"rewards", JsonArray{Json()}}},
          JsonObject{{"rewards", JsonArray{JsonArray{false}}}},
          JsonObject{{"requiredItems", false}}, JsonObject{{"requiredItems", JsonArray{false}}},
          JsonObject{{"parameters", false}}, JsonObject{{"moneyRange", Json()}},
          JsonObject{{"rewardParameters", Json()}}, JsonObject{{"prerequisites", Json()}},
          JsonObject{{"scriptConfig", false}}}) {
        auto invalid = Json(fields).set("id", "borrowed-quest");
        test_check(invalid && !QuestTemplate::create(*invalid),
                   "reject malformed field or explicit null list");
    }

    // Even a parameter without an example must validate before later fields.
    auto invalidType =
        QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                         {"parameters", JsonObject{{"unused", JsonObject{}}}},
                                         {"moneyRange", Json()}});
    test_check(!invalidType && std::string_view(invalidType.error().what())
                                   .contains("No such key in Json::get(\"type\")"),
               "validate the type of a parameter without an example before moneyRange");

    auto maximum = std::numeric_limits<unsigned>::max();
    auto bounded = QuestTemplate::create(JsonObject{{"id", "borrowed-quest"},
                                                    {"requiredShipLevel", maximum},
                                                    {"updateDelta", maximum}});
    test_check(bounded && (*bounded)->requiredShipLevel == maximum &&
                   (*bounded)->updateDelta == maximum,
               "accept largest representable level and delta");
    for (String const& key : {String("requiredShipLevel"), String("updateDelta")}) {
        for (auto const& value : {Json(-1), Json(std::uint64_t(maximum) + 1)}) {
            auto outOfRange =
                QuestTemplate::create(JsonObject{{"id", "borrowed-quest"}, {key, value}});
            test_check(!outOfRange &&
                           std::string_view(outOfRange.error().what()).contains(key.utf8()),
                       "reject rather than wrap out-of-range unsigned fields");
        }
    }
}

}  // namespace
