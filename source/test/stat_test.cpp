import std;
import star.json;
import star.list;
import star.string;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.status_types;
import star.status_controller;
import star.game_test;
import star.root;
import star.player;
import star.player_factory;
import star.lua;
import star.lua_converters;
import star.status_controller_lua_bindings;
import star.net_element;
import star.net_element_containers;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_compatibility;
import star.data_stream_devices;
import star.data_stream_extra;

#include "gtest/gtest.h"
import star.stat_collection;
import star.stat_set;

import star.math_common;
using namespace Star;

bool within_amount(float value, float target, float amount) {
  return std::fabs(value - target) <= amount;
}

TEST(StatTest, StatusPropertyMapWireCompatibility) {
  for (std::uint32_t protocol : {1u, 2u}) {
    SCOPED_TRACE(protocol);
    NetCompatibilityRules rules(protocol);
    NetElementVersion version;
    StatusPropertyMap source, replica;
    NetElementHashMap<String, Json> modern;
    source.init_net_version(std::cref(version));
    modern.init_net_version(std::cref(version));
    source.set("property", Json(1));
    modern.set("property", Json(1));

    DataStreamBuffer full, expected_full;
    ASSERT_TRUE(source.net_store(full, rules));
    if (protocol == 1) {
      ASSERT_TRUE(expected_full << source.base_map());
    } else {
      ASSERT_TRUE(modern.net_store(expected_full, rules));
    }
    EXPECT_TRUE(std::ranges::equal(full.span(), expected_full.span()));
    ASSERT_TRUE(full.seek(0));
    ASSERT_TRUE(replica.net_load(full, rules));
    EXPECT_EQ(replica.base_map(), source.base_map());

    auto since = version.increment();
    DataStreamBuffer delta, expected_delta;
    auto unchanged = source.write_net_delta(delta, since, rules);
    ASSERT_TRUE(unchanged);
    EXPECT_FALSE(*unchanged);
    EXPECT_EQ(delta.size(), 0u);
    source.set("property", Json(2));
    modern.set("property", Json(2));
    auto changed = source.write_net_delta(delta, since, rules);
    ASSERT_TRUE(changed);
    ASSERT_TRUE(*changed);
    if (protocol == 1) {
      ASSERT_TRUE(expected_delta << source.base_map());
    } else {
      auto written = modern.write_net_delta(expected_delta, since, rules);
      ASSERT_TRUE(written);
      ASSERT_TRUE(*written);
    }
    EXPECT_TRUE(std::ranges::equal(delta.span(), expected_delta.span()));
    ASSERT_TRUE(delta.seek(0));
    ASSERT_TRUE(replica.read_net_delta(delta, 0.0f, rules));
    EXPECT_EQ(replica.base_map(), source.base_map());
  }
}

TEST(StatTest, Set) {
  StatSet stats;

  ASSERT_TRUE(stats.add_stat("MaxHealth", 100.0f));
  ASSERT_TRUE(stats.add_stat("HealthRegen", 0.0f));
  ASSERT_TRUE(stats.add_stat("MaxEnergy", 100.0f));
  ASSERT_TRUE(stats.add_stat("EnergyRegen", 0.0f));

  EXPECT_EQ(stats.stat_base_value("MaxHealth"), 100.0f);
  EXPECT_EQ(stats.stat_effective_value("MaxHealth"), 100.0f);
  EXPECT_EQ(stats.stat_base_value("MaxEnergy"), 100.0f);
  EXPECT_EQ(stats.stat_effective_value("MaxEnergy"), 100.0f);

  ASSERT_TRUE(stats.add_resource("Health", String("MaxHealth"), String("HealthRegen")));
  ASSERT_TRUE(stats.set_resource_value("Health", 110.0f));
  ASSERT_TRUE(stats.add_resource("Energy", String("MaxEnergy"), 0.0f));
  ASSERT_TRUE(stats.set_resource_value("Energy", 112.0f));
  ASSERT_TRUE(stats.add_resource("Experience"));

  EXPECT_EQ(stats.resource_value("Health"), 100.0f);
  EXPECT_EQ(stats.resource_value("Energy"), 100.0f);
  EXPECT_EQ(stats.resource_value("Experience"), 0.0f);

  ASSERT_TRUE(stats.set_stat_base_value("MaxHealth", 200.0f));
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 200.0f, 0.0001f));

  ASSERT_TRUE(stats.modify_resource_value("Health", -100.0f));
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 100.0f, 0.0001f));

  ASSERT_TRUE(stats.modify_resource_value("Experience", -100.0f));
  EXPECT_EQ(stats.resource_value("Experience"), 0.0f);
  ASSERT_TRUE(stats.modify_resource_value("Experience", 1000.0f));
  EXPECT_TRUE(within_amount(stats.resource_value("Experience"), 1000.0f, 0.0001f));

  ASSERT_TRUE(stats.set_stat_base_value("HealthRegen", 100.0f));
  stats.advance_resources(0.01f);
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 101.0f, 0.0001f));
  stats.advance_resources(2.0f);
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 200.0f, 0.0001f));
  ASSERT_TRUE(stats.set_stat_base_value("HealthRegen", 0.0f));

  auto id_result = stats.add_stat_modifier_group({StatValueModifier{"HealthRegen", -50.0f}});
  ASSERT_TRUE(id_result);
  auto id = *id_result;
  stats.advance_resources(1.0f);
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 150.0f, 0.0001f));
  stats.remove_stat_modifier_group(id);
  stats.advance_resources(1.0f);
  EXPECT_TRUE(within_amount(stats.resource_value("Health"), 150.0f, 0.0001f));

  id_result = stats.add_stat_modifier_group({StatBaseMultiplier{"MaxHealth", 1.1f},
      StatEffectiveMultiplier{"MaxHealth", 1.1f},
      StatEffectiveMultiplier{"MaxHealth", 1.2f},
      StatValueModifier{"MaxHealth", 50.0}});
  ASSERT_TRUE(id_result);
  id = *id_result;
  // 200 (base) + 20 (base perc mod) + 50 (value mod) = 270 ...
  // * 1.1 (eff perc mod) * 1.2 (eff perc mod) = 356.4
  EXPECT_TRUE(within_amount(stats.stat_effective_value("MaxHealth"), 356.4f, 0.0001f));
  stats.remove_stat_modifier_group(id);

  id_result = stats.add_stat_modifier_group({StatBaseMultiplier{"MaxHealth", 1.5f}, StatBaseMultiplier{"MaxHealth", 1.5f}});
  ASSERT_TRUE(id_result);
  id = *id_result;
  // 200 (base) + 100 (base perc mod) + 100 (base perc mod) -- make sure base
  // perc mods do NOT stack
  // with each other
  EXPECT_TRUE(within_amount(stats.stat_effective_value("MaxHealth"), 400.0f, 0.0001f));
  stats.remove_stat_modifier_group(id);

  EXPECT_FALSE(stats.is_effective_stat("TempStat"));
  EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 0.0f, 0.0001f));
  auto next_id = stats.add_stat_modifier_group({StatValueModifier{"TempStat", 20}});
  ASSERT_TRUE(next_id);
  EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 20.0f, 0.0001f));
  EXPECT_TRUE(stats.is_effective_stat("TempStat"));
  stats.remove_stat_modifier_group(*next_id);
  EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 0.0f, 0.0001f));
  EXPECT_FALSE(stats.is_effective_stat("TempStat"));
}

TEST(StatTest, CollectionDefaultsPreserveAbsoluteValuesAndMaximumFractions) {
  auto config = Json::parse(R"({
    "stats": {"maximum": {"baseValue": 100}},
    "resources": {
      "absolute": {"maxStat": "maximum", "initialValue": 30, "initialPercentage": "not read"},
      "clampedAbsolute": {"maxStat": "maximum", "initialValue": 150},
      "fraction": {"maxStat": "maximum", "initialPercentage": 0.25},
      "bounded": {"maxStat": "maximum"},
      "unbounded": {},
      "unboundedAbsolute": {"initialValue": 17},
      "zeroAbsolute": {"maxStat": "maximum", "initialValue": 0, "initialPercentage": 1},
      "zeroFraction": {"maxStat": "maximum", "initialPercentage": 0}
    }
  })");
  ASSERT_TRUE(config);
  auto collection = StatCollection::create(*config);
  ASSERT_TRUE(collection);
  auto& stats = **collection;

  EXPECT_FLOAT_EQ(stats.resource("absolute"), 30.0f);
  EXPECT_FLOAT_EQ(stats.resource("clampedAbsolute"), 100.0f);
  EXPECT_FLOAT_EQ(stats.resource("fraction"), 25.0f);
  EXPECT_FLOAT_EQ(stats.resource("bounded"), 100.0f);
  EXPECT_FLOAT_EQ(stats.resource("unbounded"), 0.0f);
  EXPECT_FLOAT_EQ(stats.resource("unboundedAbsolute"), 17.0f);
  EXPECT_FLOAT_EQ(stats.resource("zeroAbsolute"), 0.0f);
  EXPECT_FLOAT_EQ(stats.resource("zeroFraction"), 0.0f);

  for (auto const& resource : stats.resource_names()) {
    ASSERT_TRUE(stats.set_resource(resource, 7.0f));
    ASSERT_TRUE(stats.set_resource_locked(resource, true));
  }
  ASSERT_TRUE(stats.add_stat_modifier_group({StatBaseMultiplier{"maximum", 2.0f}}));
  ASSERT_TRUE(stats.reset_all_resources());

  // Absolute defaults retain their original unclamped amounts; fractions and
  // the implicit full default use the current maximum, not the initial one.
  EXPECT_FLOAT_EQ(stats.resource("absolute"), 30.0f);
  EXPECT_FLOAT_EQ(stats.resource("clampedAbsolute"), 150.0f);
  EXPECT_FLOAT_EQ(stats.resource("fraction"), 50.0f);
  EXPECT_FLOAT_EQ(stats.resource("bounded"), 200.0f);
  EXPECT_FLOAT_EQ(stats.resource("unbounded"), 0.0f);
  EXPECT_FLOAT_EQ(stats.resource("unboundedAbsolute"), 17.0f);
  EXPECT_FLOAT_EQ(stats.resource("zeroAbsolute"), 0.0f);
  EXPECT_FLOAT_EQ(stats.resource("zeroFraction"), 0.0f);
  for (auto const& resource : stats.resource_names()) {
    auto locked = stats.resource_locked(resource);
    ASSERT_TRUE(locked);
    EXPECT_FALSE(*locked);
  }
}

TEST(StatTest, ResourceWireOrderAndIndependentDeltaReaders) {
  auto config = Json::parse(R"({"stats":{"cap":{"baseValue":100}},"resources":{
    "z":{"initialValue":7}, "a":{"maxStat":"cap","initialValue":50}}})");
  ASSERT_TRUE(config);
  NetCompatibilityRules rules(2u);
  NetElementVersion version;
  auto source = StatCollection::create(*config);
  auto fast = StatCollection::create(*config);
  auto slow = StatCollection::create(*config);
  ASSERT_TRUE(source && fast && slow);
  auto& master = **source;
  master.init_net_version(std::cref(version));
  ASSERT_TRUE(master.set_resource_locked("a", true));

  DataStreamBuffer full, legacy;
  ASSERT_TRUE(master.net_store(full, rules));
  NetElementMap<StatModifierGroupId, List<StatModifier>> groups;
  ASSERT_TRUE(groups.net_store(legacy, rules));
  for (auto [value, locked] : {std::pair{50.0f, true}, std::pair{7.0f, false}}) {
    NetElementFloat amount;
    NetElementBool lock;
    amount.set(value);
    lock.set(locked);
    ASSERT_TRUE(amount.net_store(legacy, rules));
    ASSERT_TRUE(lock.net_store(legacy, rules));
  }
  EXPECT_TRUE(std::ranges::equal(full.span(), legacy.span()));
  for (auto const& peer : {*fast, *slow}) {
    ASSERT_TRUE(full.seek(0));
    ASSERT_TRUE(peer->net_load(full, rules));
    EXPECT_EQ(peer->resource_locked("a"), true);
  }

  auto first = version.increment();
  auto id = master.add_stat_modifier_group();
  ASSERT_TRUE(id);
  DataStreamBuffer empty_group;
  auto sent = master.write_net_delta(empty_group, first, rules);
  ASSERT_TRUE(sent && *sent);
  ASSERT_TRUE(empty_group.seek(0));
  ASSERT_TRUE((*fast)->read_net_delta(empty_group, 0.0f, rules));
  EXPECT_TRUE((*fast)->set_stat_modifier_group(*id, {}));

  auto second = version.increment();
  ASSERT_TRUE(master.set_stat_modifier_group(*id, {StatValueModifier{"cap", 100.0f}}));
  ASSERT_EQ(master.resource("a"), 100.0f);
  ASSERT_TRUE(master.set_resource("a", 50.0f));
  ASSERT_TRUE((*slow)->enable_net_interpolation(0.0f));
  for (auto const& [peer, since] : {std::pair{*fast, second}, std::pair{*slow, first}}) {
    DataStreamBuffer batch;
    auto changed = master.write_net_delta(batch, since, rules);
    ASSERT_TRUE(changed && *changed);
    ASSERT_TRUE(batch.seek(0));
    ASSERT_TRUE(peer->read_net_delta(batch, 0.25f, rules));
    if (peer == *slow) {
      EXPECT_EQ(peer->stat("cap"), 100.0f);
      ASSERT_TRUE(peer->tick_net_interpolation(0.25f));
    }
    EXPECT_EQ(peer->stat("cap"), 200.0f);
    EXPECT_EQ(peer->resource("a"), 50.0f);
    EXPECT_EQ(peer->resource_locked("a"), true);
  }
  DataStreamBuffer idle;
  EXPECT_EQ(master.write_net_delta(idle, version.increment(), rules), false);
}

const GameTestRegistration zero_maximum_player_and_lua(
    "StatPlayerTest", "ZeroMaximumIsNumericThroughPlayerAndLua", [](GameTest& fixture) {
  auto factory = fixture.root().player_factory();
  ASSERT_TRUE(factory) << factory.error().what();
  auto player = (*factory)->create();
  ASSERT_TRUE(player) << player.error().what();
  auto& status = (*player)->status_controller();
  auto engine = LuaEngine::create();
  ASSERT_TRUE(engine);
  auto context = (*engine)->create_context();
  auto callbacks = LuaBindings::makeStatusControllerCallbacks(status);
  ASSERT_TRUE(context && callbacks);
  ASSERT_TRUE(context->set_callbacks("status", *callbacks));

  auto zero = StatModifier{StatEffectiveMultiplier{"maxHealth", 0.0f}};
  ASSERT_TRUE(status.addPersistentEffect("zeroHealthCapTest", zero));
  EXPECT_EQ((*player)->health_percentage(), 0.0f);
  EXPECT_EQ(context->eval<bool>("status.resourceMax('health') == 0 and status.resourcePercentage('health') == 0"), true);
  ASSERT_TRUE(status.clearPersistentEffects("zeroHealthCapTest"));
  ASSERT_TRUE(status.setResourcePercentage("health", 0.5f));
  EXPECT_EQ((*player)->health_percentage(), 0.5f);
  EXPECT_EQ(context->eval<bool>("status.resourcePercentage('health') == 0.5"), true);
});
