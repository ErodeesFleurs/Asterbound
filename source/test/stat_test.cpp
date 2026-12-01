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

const GameTestRegistration resource_caps(
    "StatBoundaryTest", "NegativeResourceCapsAreBoundedAtZero", [](GameTest& fixture) {
  StatSet stats;
  if (!fixture.check(stats.add_resource("literal", -8.0f, 4.0f)
          && stats.add_stat("cap", 100.0f)
          && stats.add_resource("bounded", String("cap"))
          && stats.add_resource("unbounded"),
          "create literal, stat-backed and unbounded resources"))
    return;

  fixture.check(stats.resource_max_value("literal") == 0.0f && stats.resource_value("literal") == 0.0f
          && stats.resource_percentage("literal") == 0.0f,
      "a negative literal cap has a present numeric zero maximum and percentage");
  fixture.check(stats.set_resource_value("literal", 20.0f) == 0.0f
          && stats.set_resource_percentage("literal", 0.5f) == 0.0f,
      "absolute and percentage writes cannot fill a zero-cap resource");
  stats.advance_resources(1.0f);
  fixture.check(stats.resource_value("literal") == 0.0f, "positive regeneration cannot fill a zero-cap resource");

  if (!fixture.check(stats.set_resource_value("bounded", 25.0f) == 25.0f
          && stats.set_resource_value("unbounded", -1.0f) == 0.0f
          && stats.set_resource_value("unbounded", 125.0f) == 125.0f,
          "seed a partial bounded resource and a resource with only a lower bound"))
    return;
  auto group = stats.add_stat_modifier_group({StatEffectiveMultiplier{"cap", -1.0f}});
  if (!fixture.check(bool(group), "apply a modifier that makes the effective cap stat negative"))
    return;
  fixture.check(stats.stat_base_value("cap") == 100.0f && stats.stat_effective_value("cap") == -100.0f,
      "normalization applies only when the stat is used as a resource cap");
  fixture.check(stats.resource_max_value("bounded") == 0.0f && stats.resource_value("bounded") == 0.0f
          && stats.resource_percentage("bounded") == 0.0f,
      "the previously positive cap and balance become zero immediately");
  fixture.check(stats.resource_max_value("unbounded") == std::nullopt
          && stats.resource_percentage("unbounded") == std::nullopt
          && stats.resource_value("unbounded") == 125.0f,
      "no cap is still distinct from a zero cap");

  if (!fixture.check(stats.remove_stat_modifier_group(*group), "remove the negative cap modifier"))
    return;
  fixture.check(stats.resource_max_value("bounded") == 100.0f && stats.resource_value("bounded") == 0.0f,
      "restoring a positive cap does not restore the balance lost at zero");
  fixture.check(stats.set_resource_percentage("bounded", 0.25f) == 25.0f,
      "percentage writes use the restored positive cap");
});

const GameTestRegistration resource_scaling(
    "StatBoundaryTest", "ResourceScalingHandlesExtremeAndRoundedRatios", [](GameTest& fixture) {
  // All caps and expected nonzero balances are normal floats. Their ratios
  // need not be: the first two caps differ by a factor of 2^200.
  constexpr float small_cap = 0x1p-100f;
  constexpr float large_cap = 0x1p100f;
  constexpr float subnormal_ratio_cap = 0x1.8p-49f;
  StatSet stats;
  if (!fixture.check(stats.add_stat("cap", small_cap)
          && stats.add_resource("partial", String("cap"))
          && stats.add_resource("empty", String("cap"))
          && stats.set_resource_value("partial", small_cap / 4.0f) == small_cap / 4.0f,
          "seed an empty and a quarter-full resource at the small cap"))
    return;

  auto has_balance = [&](String const& name, float expected) {
    return std::bit_cast<std::uint32_t>(stats.resource_value(name)) == std::bit_cast<std::uint32_t>(expected);
  };
  if (!fixture.check(bool(stats.set_stat_base_value("cap", large_cap)), "increase the cap past the float ratio range"))
    return;
  fixture.check(has_balance("partial", large_cap / 4.0f), "an overflowing ratio must not fill the resource");
  fixture.check(has_balance("empty", 0.0f), "zero stays zero even when the float ratio would overflow");

  if (!fixture.check(bool(stats.set_stat_base_value("cap", subnormal_ratio_cap)), "reduce the cap by a subnormal ratio"))
    return;
  fixture.check(has_balance("partial", subnormal_ratio_cap / 4.0f),
      "a subnormal ratio must not round away part of the balance");

  if (!fixture.check(stats.set_stat_base_value("cap", large_cap)
          && stats.set_resource_value("partial", large_cap / 4.0f) == large_cap / 4.0f
          && stats.set_stat_base_value("cap", small_cap), "reduce the cap by a ratio that rounds to zero"))
    return;
  fixture.check(has_balance("partial", small_cap / 4.0f), "an underflowing ratio must preserve the representable balance");
  fixture.check(has_balance("empty", 0.0f), "zero stays zero even when the float ratio would underflow");

  if (!fixture.check(stats.set_stat_base_value("cap", 10.0f)
          && stats.set_resource_value("partial", 7.0f) == 7.0f
          && stats.set_stat_base_value("cap", 3.0f), "exercise an ordinary ratio with rounding-sensitive inputs"))
    return;
  // Float 3/10 followed by float multiplication differs by one ULP from
  // doing the entire calculation in double or dividing the balance first.
  fixture.check(has_balance("partial", 0x1.0ccccep1f), "preserve the historical ratio-first float rounding");
});

const GameTestRegistration group_submissions(
    "StatBoundaryTest", "EqualGroupSubmissionsLeaveListsAndStatsUnchanged", [](GameTest& fixture) {
  StatSet stats;
  if (!fixture.check(bool(stats.add_stat("cap", 10.0f)), "create a base stat"))
    return;
  auto group = stats.add_stat_modifier_group();
  auto empty_group = stats.add_stat_modifier_group();
  if (!fixture.check(group && empty_group, "allocate two empty group IDs"))
    return;
  List<StatModifier> const modifiers{std::monostate{}, StatValueModifier{"cap", 4.0f}};
  if (!fixture.check(stats.set_stat_modifier_group(*group, modifiers) == true
          && stats.stat_effective_value("cap") == 14.0f, "install a mixed list from a const lvalue"))
    return;

  fixture.check(stats.set_stat_modifier_group(*group, modifiers) == false, "resubmitting an equal lvalue is not a change");
  auto equal_rvalue = modifiers;
  fixture.check(stats.set_stat_modifier_group(*group, std::move(equal_rvalue)) == false && equal_rvalue == modifiers,
      "an equal rvalue is neither installed nor consumed");
  fixture.check(stats.stat_modifier_group(*group) == modifiers && stats.stat_effective_value("cap") == 14.0f,
      "repeat submissions leave the stored list and effective stat unchanged");

  List<StatModifier> const no_effect{std::monostate{}};
  if (!fixture.check(stats.set_stat_modifier_group(*group, {std::monostate{}}) == true
          && stats.stat_modifier_group(*group) == no_effect && stats.stat_effective_value("cap") == 10.0f,
          "replacing the group with monostate removes the old effect but keeps the entry"))
    return;
  fixture.check(stats.set_stat_modifier_group(*group, no_effect) == false
          && stats.set_stat_modifier_group(*empty_group, {}) == false,
      "equal monostate-only and empty lists are both unchanged");
  fixture.check(stats.remove_stat_modifier_group(*empty_group) && !stats.remove_stat_modifier_group(*empty_group)
          && stats.stat_modifier_group(*group) == no_effect,
      "an empty ID can be deleted exactly once without changing a different group");
  fixture.check(stats.remove_stat_modifier_group(*group) && !stats.remove_stat_modifier_group(*group)
          && stats.stat_effective_value("cap") == 10.0f,
      "the stored monostate-only list can also be deleted exactly once");
});

const GameTestRegistration group_deletions(
    "StatBoundaryTest", "EmptyAndNonemptyGroupDeletionsReachIndependentReaders", [](GameTest& fixture) {
  auto config = Json::parse(R"({"stats":{"cap":{"baseValue":100}},
    "resources":{"amount":{"maxStat":"cap","initialValue":25}}})");
  if (!fixture.check(bool(config), "parse the replicated resource config"))
    return;
  auto source = StatCollection::create(*config);
  auto fast = StatCollection::create(*config);
  auto slow = StatCollection::create(*config);
  if (!fixture.check(source && fast && slow, "create a master and two replicas"))
    return;

  NetCompatibilityRules rules(2u);
  NetElementVersion version;
  auto& master = **source;
  master.init_net_version(std::cref(version));
  List<StatModifier> const modifiers{StatValueModifier{"cap", 100.0f}};
  auto empty = master.add_stat_modifier_group();
  auto populated = master.add_stat_modifier_group(modifiers);
  DataStreamBuffer full;
  if (!fixture.check(empty && populated && master.net_store(full, rules), "publish both group IDs in the full state"))
    return;
  for (auto const& peer : {*fast, *slow}) {
    if (!fixture.check(full.seek(0) && peer->net_load(full, rules)
            && peer->set_stat_modifier_group(*empty, {})
            && peer->stat("cap") == 200.0f && peer->resource("amount") == 50.0f,
            "replica starts with the empty ID and the effect of the nonempty group"))
      return;
  }

  auto from_empty_deletion = version.increment();
  DataStreamBuffer idle;
  fixture.check(master.set_stat_modifier_group(*populated, modifiers)
          && master.set_stat_modifier_group(*populated, List<StatModifier>{modifiers})
          && master.write_net_delta(idle, from_empty_deletion, rules) == false && idle.size() == 0u,
      "repeated equal lvalue and rvalue submissions produce no delta");

  auto deliver = [&](StatCollection& peer, std::uint64_t since) {
    DataStreamBuffer delta;
    return master.write_net_delta(delta, since, rules) == true
        && delta.seek(0) && peer.read_net_delta(delta, 0.0f, rules);
  };
  master.remove_stat_modifier_group(*empty);
  if (!fixture.check(deliver(**fast, from_empty_deletion), "empty group deletion produces a delta on its own"))
    return;
  fixture.check(!(*fast)->set_stat_modifier_group(*empty, {})
          && (*fast)->stat("cap") == 200.0f && (*fast)->resource("amount") == 50.0f,
      "the empty ID is absent but the other group and balance survive");

  auto from_populated_deletion = version.increment();
  master.remove_stat_modifier_group(*populated);
  fixture.check(master.stat("cap") == 100.0f && master.resource("amount") == 25.0f,
      "removing the nonempty group immediately recomputes the master cap and balance");
  for (auto const& [peer, since] : {std::pair{*fast, from_populated_deletion}, std::pair{*slow, from_empty_deletion}}) {
    if (!fixture.check(deliver(*peer, since), "deliver deletions from the replica's own version"))
      return;
    fixture.check(!peer->set_stat_modifier_group(*empty, {}) && !peer->set_stat_modifier_group(*populated, {})
            && peer->stat("cap") == 100.0f && peer->resource("amount") == 25.0f,
        "both IDs are gone and the reverted cap and balance are visible");
  }
});

const GameTestRegistration negative_maximum_player_and_lua(
    "StatPlayerTest", "NegativeEffectiveMaximumIsZeroThroughPlayerAndLua", [](GameTest& fixture) {
  auto factory = fixture.root().player_factory();
  if (!fixture.check(bool(factory), factory ? "load player factory" : factory.error().what()))
    return;
  auto player = (*factory)->create();
  if (!fixture.check(bool(player), player ? "create player" : player.error().what()))
    return;
  auto& status = (*player)->status_controller();
  auto engine = LuaEngine::create();
  if (!fixture.check(bool(engine), "create Lua engine"))
    return;
  auto context = (*engine)->create_context();
  auto callbacks = LuaBindings::makeStatusControllerCallbacks(status);
  if (!fixture.check(context && callbacks && context->set_callbacks("status", *callbacks), "bind real player status callbacks"))
    return;
  if (!fixture.check(bool(status.setResourcePercentage("health", 0.25f)), "seed a partially full health resource"))
    return;
  auto negative = StatModifier{StatEffectiveMultiplier{"maxHealth", -1.0f}};
  if (!fixture.check(bool(status.addPersistentEffect("negativeHealthCapTest", negative)), "apply a negative maxHealth multiplier"))
    return;

  fixture.check((*player)->max_health() == 0.0f && (*player)->health_percentage() == 0.0f,
      "Player reports a present zero maximum and percentage");
  fixture.check(context->eval<bool>(R"(
    status.stat('maxHealth') < 0 and status.resourceMax('health') == 0
      and status.resource('health') == 0 and status.resourcePercentage('health') == 0
  )") == true, "Lua sees the negative stat but numeric zero resource bounds and percentage");

  if (!fixture.check(bool(status.clearPersistentEffects("negativeHealthCapTest")), "remove the negative health cap modifier"))
    return;
  auto restored_maximum = (*player)->max_health();
  fixture.check(restored_maximum && *restored_maximum > 0.0f && (*player)->health_percentage() == 0.0f,
      "the positive cap returns without restoring the old balance");
  fixture.check(context->eval<bool>(R"(
    status.setResourcePercentage('health', 0.5)
    return status.resourcePercentage('health') == 0.5
  )") == true && (*player)->health_percentage() == 0.5f,
      "a Lua percentage write fills the player resource normally after recovery");
});
