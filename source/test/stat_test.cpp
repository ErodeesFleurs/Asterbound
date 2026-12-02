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
import star.lua_game_converters;
import star.status_controller_lua_bindings;
import star.net_element;
import star.net_element_containers;
import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_compatibility;
import star.data_stream_devices;
import star.data_stream_extra;
import star.algorithm;
import star.file;
import star.npc;
import star.npc_database;
import star.vector;
import star.world_server;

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

    id_result = stats.add_stat_modifier_group(
        {StatBaseMultiplier{"MaxHealth", 1.1f}, StatEffectiveMultiplier{"MaxHealth", 1.1f},
         StatEffectiveMultiplier{"MaxHealth", 1.2f}, StatValueModifier{"MaxHealth", 50.0}});
    ASSERT_TRUE(id_result);
    id = *id_result;
    // 200 (base) + 20 (base perc mod) + 50 (value mod) = 270 ...
    // * 1.1 (eff perc mod) * 1.2 (eff perc mod) = 356.4
    EXPECT_TRUE(within_amount(stats.stat_effective_value("MaxHealth"), 356.4f, 0.0001f));
    stats.remove_stat_modifier_group(id);

    id_result = stats.add_stat_modifier_group(
        {StatBaseMultiplier{"MaxHealth", 1.5f}, StatBaseMultiplier{"MaxHealth", 1.5f}});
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
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        ASSERT_TRUE(context && callbacks);
        ASSERT_TRUE(context->set_callbacks("status", *callbacks));

        auto zero = StatModifier{StatEffectiveMultiplier{"maxHealth", 0.0f}};
        ASSERT_TRUE(status.add_persistent_effect("zeroHealthCapTest", zero));
        EXPECT_EQ((*player)->health_percentage(), 0.0f);
        EXPECT_EQ(context->eval<bool>("status.resourceMax('health') == 0 and "
                                      "status.resourcePercentage('health') == 0"),
                  true);
        ASSERT_TRUE(status.clear_persistent_effects("zeroHealthCapTest"));
        ASSERT_TRUE(status.set_resource_percentage("health", 0.5f));
        EXPECT_EQ((*player)->health_percentage(), 0.5f);
        EXPECT_EQ(context->eval<bool>("status.resourcePercentage('health') == 0.5"), true);
    });

const GameTestRegistration resource_caps(
    "StatBoundaryTest", "NegativeResourceCapsAreBoundedAtZero", [](GameTest& fixture) {
        StatSet stats;
        if (!fixture.check(stats.add_resource("literal", -8.0f, 4.0f) &&
                               stats.add_stat("cap", 100.0f) &&
                               stats.add_resource("bounded", String("cap")) &&
                               stats.add_resource("unbounded"),
                           "create literal, stat-backed and unbounded resources"))
            return;

        fixture.check(stats.resource_max_value("literal") == 0.0f &&
                          stats.resource_value("literal") == 0.0f &&
                          stats.resource_percentage("literal") == 0.0f,
                      "a negative literal cap has a present numeric zero maximum and percentage");
        fixture.check(stats.set_resource_value("literal", 20.0f) == 0.0f &&
                          stats.set_resource_percentage("literal", 0.5f) == 0.0f,
                      "absolute and percentage writes cannot fill a zero-cap resource");
        stats.advance_resources(1.0f);
        fixture.check(stats.resource_value("literal") == 0.0f,
                      "positive regeneration cannot fill a zero-cap resource");

        if (!fixture
                 .check(stats.set_resource_value("bounded", 25.0f) == 25.0f &&
                            stats.set_resource_value("unbounded", -1.0f) == 0.0f &&
                            stats.set_resource_value("unbounded", 125.0f) == 125.0f,
                        "seed a partial bounded resource and a resource with only a lower bound"))
            return;
        auto group = stats.add_stat_modifier_group({StatEffectiveMultiplier{"cap", -1.0f}});
        if (!fixture.check(bool(group),
                           "apply a modifier that makes the effective cap stat negative"))
            return;
        fixture.check(stats.stat_base_value("cap") == 100.0f &&
                          stats.stat_effective_value("cap") == -100.0f,
                      "normalization applies only when the stat is used as a resource cap");
        fixture.check(stats.resource_max_value("bounded") == 0.0f &&
                          stats.resource_value("bounded") == 0.0f &&
                          stats.resource_percentage("bounded") == 0.0f,
                      "the previously positive cap and balance become zero immediately");
        fixture.check(stats.resource_max_value("unbounded") == std::nullopt &&
                          stats.resource_percentage("unbounded") == std::nullopt &&
                          stats.resource_value("unbounded") == 125.0f,
                      "no cap is still distinct from a zero cap");

        if (!fixture.check(stats.remove_stat_modifier_group(*group),
                           "remove the negative cap modifier"))
            return;
        fixture.check(stats.resource_max_value("bounded") == 100.0f &&
                          stats.resource_value("bounded") == 0.0f,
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
        if (!fixture.check(stats.add_stat("cap", small_cap) &&
                               stats.add_resource("partial", String("cap")) &&
                               stats.add_resource("empty", String("cap")) &&
                               stats.set_resource_value("partial", small_cap / 4.0f) ==
                                   small_cap / 4.0f,
                           "seed an empty and a quarter-full resource at the small cap"))
            return;

        auto has_balance = [&](String const& name, float expected) {
            return std::bit_cast<std::uint32_t>(stats.resource_value(name)) ==
                   std::bit_cast<std::uint32_t>(expected);
        };
        if (!fixture.check(bool(stats.set_stat_base_value("cap", large_cap)),
                           "increase the cap past the float ratio range"))
            return;
        fixture.check(has_balance("partial", large_cap / 4.0f),
                      "an overflowing ratio must not fill the resource");
        fixture.check(has_balance("empty", 0.0f),
                      "zero stays zero even when the float ratio would overflow");

        if (!fixture.check(bool(stats.set_stat_base_value("cap", subnormal_ratio_cap)),
                           "reduce the cap by a subnormal ratio"))
            return;
        fixture.check(has_balance("partial", subnormal_ratio_cap / 4.0f),
                      "a subnormal ratio must not round away part of the balance");

        if (!fixture.check(stats.set_stat_base_value("cap", large_cap) &&
                               stats.set_resource_value("partial", large_cap / 4.0f) ==
                                   large_cap / 4.0f &&
                               stats.set_stat_base_value("cap", small_cap),
                           "reduce the cap by a ratio that rounds to zero"))
            return;
        fixture.check(has_balance("partial", small_cap / 4.0f),
                      "an underflowing ratio must preserve the representable balance");
        fixture.check(has_balance("empty", 0.0f),
                      "zero stays zero even when the float ratio would underflow");

        if (!fixture.check(stats.set_stat_base_value("cap", 10.0f) &&
                               stats.set_resource_value("partial", 7.0f) == 7.0f &&
                               stats.set_stat_base_value("cap", 3.0f),
                           "exercise an ordinary ratio with rounding-sensitive inputs"))
            return;
        // Float 3/10 followed by float multiplication differs by one ULP from
        // doing the entire calculation in double or dividing the balance first.
        fixture.check(has_balance("partial", 0x1.0ccccep1f),
                      "preserve the historical ratio-first float rounding");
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
        if (!fixture.check(stats.set_stat_modifier_group(*group, modifiers) == true &&
                               stats.stat_effective_value("cap") == 14.0f,
                           "install a mixed list from a const lvalue"))
            return;

        fixture.check(stats.set_stat_modifier_group(*group, modifiers) == false,
                      "resubmitting an equal lvalue is not a change");
        auto equal_rvalue = modifiers;
        fixture.check(stats.set_stat_modifier_group(*group, std::move(equal_rvalue)) == false &&
                          equal_rvalue == modifiers,
                      "an equal rvalue is neither installed nor consumed");
        fixture.check(stats.stat_modifier_group(*group) == modifiers &&
                          stats.stat_effective_value("cap") == 14.0f,
                      "repeat submissions leave the stored list and effective stat unchanged");

        List<StatModifier> const no_effect{std::monostate{}};
        if (!fixture.check(stats.set_stat_modifier_group(*group, {std::monostate{}}) == true &&
                               stats.stat_modifier_group(*group) == no_effect &&
                               stats.stat_effective_value("cap") == 10.0f,
                           "replacing the group with monostate removes the old effect but keeps "
                           "the entry"))
            return;
        fixture.check(stats.set_stat_modifier_group(*group, no_effect) == false &&
                          stats.set_stat_modifier_group(*empty_group, {}) == false,
                      "equal monostate-only and empty lists are both unchanged");
        fixture.check(stats.remove_stat_modifier_group(*empty_group) &&
                          !stats.remove_stat_modifier_group(*empty_group) &&
                          stats.stat_modifier_group(*group) == no_effect,
                      "an empty ID can be deleted exactly once without changing a different group");
        fixture.check(stats.remove_stat_modifier_group(*group) &&
                          !stats.remove_stat_modifier_group(*group) &&
                          stats.stat_effective_value("cap") == 10.0f,
                      "the stored monostate-only list can also be deleted exactly once");
    });

const GameTestRegistration group_deletions(
    "StatBoundaryTest", "EmptyAndNonemptyGroupDeletionsReachIndependentReaders",
    [](GameTest& fixture) {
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
        if (!fixture.check(empty && populated && master.net_store(full, rules),
                           "publish both group IDs in the full state"))
            return;
        for (auto const& peer : {*fast, *slow}) {
            if (!fixture.check(full.seek(0) && peer->net_load(full, rules) &&
                                   peer->set_stat_modifier_group(*empty, {}) &&
                                   peer->stat("cap") == 200.0f && peer->resource("amount") == 50.0f,
                               "replica starts with the empty ID and the effect of the nonempty "
                               "group"))
                return;
        }

        auto from_empty_deletion = version.increment();
        DataStreamBuffer idle;
        fixture.check(master.set_stat_modifier_group(*populated, modifiers) &&
                          master.set_stat_modifier_group(*populated,
                                                         List<StatModifier>{modifiers}) &&
                          master.write_net_delta(idle, from_empty_deletion, rules) == false &&
                          idle.size() == 0u,
                      "repeated equal lvalue and rvalue submissions produce no delta");

        auto deliver = [&](StatCollection& peer, std::uint64_t since) {
            DataStreamBuffer delta;
            return master.write_net_delta(delta, since, rules) == true && delta.seek(0) &&
                   peer.read_net_delta(delta, 0.0f, rules);
        };
        master.remove_stat_modifier_group(*empty);
        if (!fixture.check(deliver(**fast, from_empty_deletion),
                           "empty group deletion produces a delta on its own"))
            return;
        fixture.check(!(*fast)->set_stat_modifier_group(*empty, {}) &&
                          (*fast)->stat("cap") == 200.0f && (*fast)->resource("amount") == 50.0f,
                      "the empty ID is absent but the other group and balance survive");

        auto from_populated_deletion = version.increment();
        master.remove_stat_modifier_group(*populated);
        fixture
            .check(master.stat("cap") == 100.0f && master.resource("amount") == 25.0f,
                   "removing the nonempty group immediately recomputes the master cap and balance");
        for (auto const& [peer, since] :
             {std::pair{*fast, from_populated_deletion}, std::pair{*slow, from_empty_deletion}}) {
            if (!fixture.check(deliver(*peer, since),
                               "deliver deletions from the replica's own version"))
                return;
            fixture.check(!peer->set_stat_modifier_group(*empty, {}) &&
                              !peer->set_stat_modifier_group(*populated, {}) &&
                              peer->stat("cap") == 100.0f && peer->resource("amount") == 25.0f,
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
        auto callbacks = lua_bindings::make_status_controller_callbacks(status);
        if (!fixture.check(context && callbacks && context->set_callbacks("status", *callbacks),
                           "bind real player status callbacks"))
            return;
        if (!fixture.check(bool(status.set_resource_percentage("health", 0.25f)),
                           "seed a partially full health resource"))
            return;
        auto negative = StatModifier{StatEffectiveMultiplier{"maxHealth", -1.0f}};
        if (!fixture.check(bool(status.add_persistent_effect("negativeHealthCapTest", negative)),
                           "apply a negative maxHealth multiplier"))
            return;

        fixture.check((*player)->max_health() == 0.0f && (*player)->health_percentage() == 0.0f,
                      "Player reports a present zero maximum and percentage");
        fixture.check(context->eval<bool>(R"(
    status.stat('maxHealth') < 0 and status.resourceMax('health') == 0
      and status.resource('health') == 0 and status.resourcePercentage('health') == 0
  )") == true,
                      "Lua sees the negative stat but numeric zero resource bounds and percentage");

        if (!fixture.check(bool(status.clear_persistent_effects("negativeHealthCapTest")),
                           "remove the negative health cap modifier"))
            return;
        auto restored_maximum = (*player)->max_health();
        fixture.check(restored_maximum && *restored_maximum > 0.0f &&
                          (*player)->health_percentage() == 0.0f,
                      "the positive cap returns without restoring the old balance");
        fixture.check(context->eval<bool>(R"(
    status.setResourcePercentage('health', 0.5)
    return status.resourcePercentage('health') == 0.5
  )") == true && (*player)->health_percentage() == 0.5f,
                      "a Lua percentage write fills the player resource normally after recovery");
    });

const GameTestRegistration status_disk_predecode(
    "StatusControllerTest", "MalformedLateDiskFieldsLeaveControllerAndLuaUnchanged",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create an isolated status disk fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove the isolated fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(
                File::create_directory(overlay) &&
                    File::write_file(
                        String(
                            R"({"name":"status-disk-script","defaultDuration":5,"scripts":["status-disk.lua"]})"),
                        File::relative_to(overlay, "status-disk-script.statuseffect")) &&
                    File::write_file(String(R"({"name":"status-disk-passive"})"),
                                     File::relative_to(overlay,
                                                       "status-disk-passive.statuseffect")) &&
                    File::write_file(String(R"LUA(
    local visits = 0
    function init()
      if status.statusProperty("marker") == "loaded" then
        status.setStatusProperty("appliedInOrder", status.stat("diskPower") == 8
          and status.resource("amount") == 4 and status.resourceLocked("amount"))
      end
      message.setHandler("statusDiskVisit", function()
        visits = visits + 1
        return visits
      end)
    end
    function onExpire()
      status.setStatusProperty("expired", true)
    end
    function uninit()
      status.setStatusProperty("uninitialized", true)
    end
  )LUA"),
                                     File::relative_to(overlay, "status-disk.lua")),
                "write real passive and scripted status effects"))
            return;

        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = String("status-disk.config");
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), root ? "create the isolated Root" : root.error().what()))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!fixture.check(bool(storage), "open temporary world backing"))
            return;
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), *storage);
        if (!fixture.check(bool(world),
                           world ? "create a world for the Lua effect" : world.error().what()))
            return;
        auto close =
            make_scope_exit([&] { fixture.check(bool((*world)->close()), "close the world"); });
        auto npcs = (*root)->npc_database();
        if (!fixture.check(bool(npcs), npcs ? "load the NPC database" : npcs.error().what()))
            return;
        auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
        if (!fixture.check(bool(variant),
                           variant ? "generate an NPC host" : variant.error().what()))
            return;
        auto npc = (*npcs)->create_npc(std::move(*variant));
        if (!fixture.check(bool(npc), npc ? "create an NPC host" : npc.error().what()))
            return;
        (*npc)->set_position(Vec2F(100, 100));
        if (!fixture.check(bool((*world)->add_entity(*npc)),
                           "initialize the master NPC in the world"))
            return;

        auto config = Json::parse(R"({
    "minimumLiquidStatusEffectPercentage":1,
    "appliesEnvironmentStatusEffects":false,"appliesWeatherStatusEffects":false,
    "stats":{"diskPower":{}},
    "resources":{"amount":{"initialValue":4},"untouched":{"initialValue":2}}
  })");
        auto created = config.and_then(
            [&](Json const& value) { return StatusController::create(**root, value); });
        if (!fixture.check(bool(created),
                           created ? "create the status controller" : created.error().what()))
            return;
        auto& status = **created;
        auto stop = make_scope_exit(
            [&] { fixture.check(bool(status.uninit()), "uninitialize the status controller"); });
        if (!fixture.check(status.init(**npc, (*npc)->movement_controller()) &&
                               status.add_persistent_effect("oldEquipment",
                                                            StatModifier{
                                                                StatValueModifier{"diskPower",
                                                                                  2}}) &&
                               status.add_ephemeral_effect({"status-disk-script", 9}) &&
                               status.set_resource_locked("amount", true),
                           "seed persistent effects, Lua state, resources and locks"))
            return;
        status.set_status_property("marker", "old");
        auto visit_is = [&](int expected) {
            auto reply = status.receive_message("statusDiskVisit", true);
            return reply && *reply && std::holds_alternative<Json>(**reply) &&
                   std::get<Json>(**reply) == Json(expected);
        };
        auto before = status.disk_store();
        if (!fixture.check(before && visit_is(1),
                           "capture live controller state and prime the Lua closure"))
            return;

        auto valid = Json::parse(R"({
    "statusProperties":{"marker":"loaded"},
    "persistentEffectCategories":{"newEquipment":["status-disk-passive",{"stat":"diskPower","amount":8}]},
    "ephemeralEffects":["status-disk-script"],
    "resourceValues":{"amount":14,"removed":{"ignored":true}},
    "resourcesLocked":{"amount":false,"removed":[42]}
  })");
        if (!fixture.check(bool(valid), "parse the replacement save"))
            return;
        auto bad_amount = valid->set("resourceValues", JsonObject{{"amount", JsonArray{}}});
        auto bad_lock = valid->set("resourcesLocked", JsonObject{{"amount", JsonObject{}}});
        if (!fixture.check(bad_amount && bad_lock,
                           "prepare separate malformed value and lock fixtures"))
            return;
        fixture.check(!status.disk_load(*bad_amount) && status.disk_store() == *before &&
                          visit_is(2),
                      "a late malformed resource leaves the disk snapshot and original Lua closure "
                      "untouched");
        fixture.check(!status.disk_load(*bad_lock) && status.disk_store() == *before && visit_is(3),
                      "a late malformed lock does not apply valid earlier values or expire and "
                      "recreate the effect");

        auto loaded = status.disk_load(*valid);
        if (!fixture.check(bool(loaded),
                           loaded ? "apply the next valid save" : loaded.error().what()))
            return;
        auto after = status.disk_store();
        fixture.check(after && after->query("statusProperties.marker") == Json("loaded") &&
                          after->query("statusProperties.appliedInOrder") == Json(true) &&
                          after->query("persistentEffectCategories", Json()) ==
                              Json(JsonObject{
                                  {"newEquipment",
                                   JsonArray{JsonObject{{"stat", "diskPower"}, {"amount", 8}},
                                             "status-disk-passive"}}}) &&
                          after->query("ephemeralEffects[0].duration") == Json(5) && visit_is(1),
                      "valid load replaces properties and effects, preserving application order, "
                      "save order and default duration");
        fixture.check(status.resource("amount") == 14.0f &&
                          status.resource_locked("amount") == false &&
                          status.resource("untouched") == 2.0f,
                      "known values and locks apply while invalid removed resources are ignored "
                      "and omitted ones stay unchanged");
    });

const GameTestRegistration ephemeral_lua_duration(
    "StatusTypesTest", "LuaDurationUsesLegacySpellingOnlyForNil", [](GameTest& fixture) {
        auto engine = LuaEngine::create();
        if (!fixture.check(bool(engine), "create a Lua engine"))
            return;
        auto context = (*engine)->create_context();
        if (!fixture.check(bool(context), "create a Lua context"))
            return;

        const std::pair<std::string_view, std::optional<float>> accepted[] = {
            {"return 'probe'", std::nullopt},
            {"return {effect = 'probe'}", std::nullopt},
            {"return {effect = 'probe', duration = nil}", std::nullopt},
            {"return {effect = 'probe', duration = 0}", 0.0f},
            {"return {effect = 'probe', duratino = 5}", 5.0f},
            {"return {effect = 'probe', duration = nil, duratino = 0}", 0.0f},
            {"return {effect = 'probe', duration = 2.5, duratino = 5}", 2.5f},
            {"return {effect = 'probe', duration = 0, duratino = {}}", 0.0f},
        };
        for (auto const& [script, duration] : accepted) {
            auto converted = context->eval<EphemeralStatusEffect>(String(script));
            fixture.check(converted && converted->uniqueEffect == "probe" &&
                              converted->duration == duration,
                          script);
        }

        for (std::string_view script : {
                 "return {effect = 'probe', duration = {}}",
                 "return {effect = 'probe', duration = false, duratino = 5}",
                 "return {effect = 'probe', duration = {}, duratino = 5}",
                 "return {effect = 'probe', duratino = {}}",
                 "return {effect = {}, duration = 5}",
                 "return {duration = 5}",
             }) {
            auto value = context->eval<LuaValue>(String(script));
            if (!fixture.check(bool(value), script))
                continue;
            auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*value);
            fixture.check(converted && !*converted, script);
        }

        if (fixture.check(context->set_path("effect", EphemeralStatusEffect{"probe", 0.0f}) &&
                              context->set_path("default_effect",
                                                EphemeralStatusEffect{"probe", std::nullopt}),
                          "export both explicit and default durations to Lua")) {
            fixture.check(context->eval<bool>(R"(
      return effect.effect == 'probe' and effect.duration == 0 and effect.duratino == nil
        and default_effect.effect == 'probe' and default_effect.duration == nil and default_effect.duratino == nil
    )") == true,
                          "Lua export uses only canonical field names and distinguishes zero from "
                          "nil");
        }
    });

const GameTestRegistration ephemeral_lua_field_access(
    "StatusTypesTest", "LuaDurationLooksUpEachEligibleFieldOnceAndPropagatesErrors",
    [](GameTest& fixture) {
        auto engine = LuaEngine::create();
        if (!fixture.check(bool(engine), "create a Lua engine"))
            return;
        auto context = (*engine)->create_context();
        if (!fixture.check(context && context->load(R"(
    function proxy(canonical, legacy)
      duration_reads, legacy_reads = 0, 0
      return setmetatable({effect = 'probe'}, {__index = function(_, field)
        if field == 'duration' then
          duration_reads = duration_reads + 1
          return canonical
        elseif field == 'duratino' then
          legacy_reads = legacy_reads + 1
          return legacy
        end
      end})
    end

    function failing_field(field)
      local effect = {effect = 'probe', duratino = 5}
      effect[field] = nil
      return setmetatable(effect, {__index = function(_, key)
        if key == field then error('field read failed: ' .. key) end
      end})
    end
  )"),
                           "create real Lua metatable field lookups"))
            return;

        auto fallback = context->eval<EphemeralStatusEffect>("return proxy(nil, 5)");
        fixture.check(fallback && fallback->duration == 5.0f &&
                          context->eval<bool>("return duration_reads == 1 and legacy_reads == 1") ==
                              true,
                      "a nil canonical lookup reads the legacy key, exactly once per key");
        auto canonical = context->eval<EphemeralStatusEffect>("return proxy(0, 5)");
        fixture.check(canonical && canonical->duration == 0.0f &&
                          context->eval<bool>("return duration_reads == 1 and legacy_reads == 0") ==
                              true,
                      "a canonical zero reads once and does not touch the legacy key");
        auto wrong_type = context->eval<LuaValue>("return proxy({}, 5)");
        if (fixture.check(bool(wrong_type),
                          "create a proxy with a wrongly typed canonical duration")) {
            auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*wrong_type);
            fixture.check(converted && !*converted &&
                              context->eval<bool>(
                                  "return duration_reads == 1 and legacy_reads == 0") == true,
                          "a canonical type mismatch reads once and does not touch the legacy key");
        }

        for (String const& field : {String("effect"), String("duration"), String("duratino")}) {
            auto value = context->invoke_path<LuaValue>("failing_field", field);
            if (!fixture.check(bool(value), "create a table whose selected field raises on access"))
                continue;
            auto converted = (*engine)->lua_maybe_to<EphemeralStatusEffect>(*value);
            auto marker = std::string("field read failed: ");
            marker.append(field.utf8());
            fixture.check(!converted && converted.error().is<LuaException>() &&
                              std::string_view(converted.error().what()).contains(marker),
                          marker);
        }
    });

const GameTestRegistration persistent_status_json(
    "StatusTypesTest", "PersistentJsonPreservesModifierPrecedenceAndMonostates",
    [](GameTest& fixture) {
        struct ModifierCase {
            std::string_view source;
            StatModifier expected;
            Json canonical;
        };
        const ModifierCase accepted[] = {
            {R"({"stat":"cap","baseMultiplier":0,"amount":4,"effectiveMultiplier":2})",
             StatBaseMultiplier{"cap", 0.0f},
             JsonObject{{"stat", "cap"}, {"baseMultiplier", 0.0f}}},
            {R"({"stat":"cap","baseMultiplier":0.5,"amount":[],"effectiveMultiplier":false})",
             StatBaseMultiplier{"cap", 0.5f},
             JsonObject{{"stat", "cap"}, {"baseMultiplier", 0.5f}}},
            {R"({"stat":"cap","baseMultiplier":null,"amount":0,"effectiveMultiplier":{}})",
             StatValueModifier{"cap", 0.0f}, JsonObject{{"stat", "cap"}, {"amount", 0.0f}}},
            {R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":1.25})",
             StatEffectiveMultiplier{"cap", 1.25f},
             JsonObject{{"stat", "cap"}, {"effectiveMultiplier", 1.25f}}},
        };
        for (auto const& [source, expected, canonical] : accepted) {
            auto json = Json::parse(String(source));
            if (!fixture.check(bool(json), source))
                continue;
            auto effect = PersistentStatusEffect{expected};
            fixture.check(json_to_stat_modifier(*json) == expected &&
                              json_to_persistent_status_effect(*json) == effect,
                          source);
            fixture.check(json_from_stat_modifier(expected) == canonical &&
                              json_from_persistent_status_effect(effect) == canonical,
                          "export just the selected modifier key");
        }

        for (
            std::string_view source : {
                R"({"stat":"cap","baseMultiplier":{},"amount":4,"effectiveMultiplier":2})",
                R"({"stat":"cap","baseMultiplier":null,"amount":[],"effectiveMultiplier":2})",
                R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":false})",
                R"({"stat":"cap","baseMultiplier":null,"amount":null,"effectiveMultiplier":null})",
            }) {
            auto json = Json::parse(String(source));
            fixture.check(json && !json_to_stat_modifier(*json) &&
                              !json_to_persistent_status_effect(*json),
                          source);
        }

        auto missing_stat = json_to_stat_modifier(JsonObject{{"baseMultiplier", JsonArray{}}});
        fixture.check(!missing_stat &&
                          std::string_view(missing_stat.error().what()).contains("\"stat\""),
                      "a bad multiplier must not mask the missing stat name");
        auto unique = PersistentStatusEffect{UniqueStatusEffect("probe")};
        fixture.check(json_to_persistent_status_effect(Json("probe")) == unique &&
                          json_from_persistent_status_effect(unique) == Json("probe"),
                      "a unique persistent effect uses the JSON string representation");
        fixture.check(json_from_persistent_status_effect(PersistentStatusEffect{}) == Json() &&
                          !json_to_persistent_status_effect(Json()),
                      "the outer monostate encodes as null, which is not accepted as input");
        fixture.check(!json_from_stat_modifier(StatModifier{}) &&
                          !json_from_persistent_status_effect(
                              PersistentStatusEffect{StatModifier{}}),
                      "the nested modifier monostate cannot be exported as JSON");
    });

const GameTestRegistration ephemeral_status_json(
    "StatusTypesTest", "EphemeralJsonUsesCanonicalDurationAndPreservesNull", [](GameTest& fixture) {
        const EphemeralStatusEffect default_effect{"probe", std::nullopt};
        const EphemeralStatusEffect zero_effect{"probe", 0.0f};
        fixture.check(json_to_ephemeral_status_effect(Json("probe")) == default_effect &&
                          json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"}}) ==
                              default_effect &&
                          json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"},
                                                                     {"duration", Json()},
                                                                     {"duratino", 5}}) ==
                              default_effect,
                      "ephemeral JSON string, missing duration and null all use the default "
                      "without a legacy spelling fallback");
        fixture.check(json_to_ephemeral_status_effect(
                          JsonObject{{"effect", "probe"}, {"duration", 0}, {"duratino", 5}}) ==
                          zero_effect,
                      "canonical zero stays present");
        fixture.check(!json_to_ephemeral_status_effect(Json()) &&
                          !json_to_ephemeral_status_effect(JsonObject{{"duration", 5}}) &&
                          !json_to_ephemeral_status_effect(JsonObject{{"effect", "probe"},
                                                                      {"duration", JsonArray{}},
                                                                      {"duratino", 5}}),
                      "reject null input, missing effect name and wrong canonical duration type");
        fixture.check(json_from_ephemeral_status_effect(default_effect) ==
                              Json(JsonObject{{"effect", "probe"}, {"duration", Json()}}) &&
                          json_from_ephemeral_status_effect(zero_effect) ==
                              Json(JsonObject{{"effect", "probe"}, {"duration", 0.0f}}),
                      "JSON output explicitly distinguishes null and zero for duration");
    });

const GameTestRegistration status_effect_wire(
    "StatusTypesTest", "LegacyBytesPreserveNestedVariantTagsAndOptionalFloats",
    [](GameTest& fixture) {
        using namespace std::string_view_literals;
        // Outer tags, nested tags, VLQ string lengths, and big-endian binary32 payloads.
        constexpr auto old_bytes = "\x00"
                                   "\x01\x00"
                                   "\x01\x01\x03"
                                   "cap"
                                   "\xc0\x60\x00\x00"
                                   "\x01\x02\x03"
                                   "cap"
                                   "\x3f\x20\x00\x00"
                                   "\x01\x03\x03"
                                   "cap"
                                   "\x3f\xa0\x00\x00"
                                   "\x02\x05"
                                   "probe"
                                   "\x05"
                                   "probe"
                                   "\x00"
                                   "\x05"
                                   "probe"
                                   "\x01\x00\x00\x00\x00"
                                   "\x05"
                                   "probe"
                                   "\x01\x40\x30\x00\x00"sv;
        const PersistentStatusEffect persistent[] = {
            std::monostate{},
            StatModifier{},
            StatModifier{StatValueModifier{"cap", -3.5f}},
            StatModifier{StatBaseMultiplier{"cap", 0.625f}},
            StatModifier{StatEffectiveMultiplier{"cap", 1.25f}},
            UniqueStatusEffect("probe"),
        };
        const EphemeralStatusEffect ephemeral[] = {
            {"probe", std::nullopt},
            {"probe", 0.0f},
            {"probe", 2.75f},
        };

        DataStreamExternalBuffer legacy{std::span<char const>(old_bytes)};
        DataStreamBuffer encoded;
        for (auto const& effect : persistent) {
            PersistentStatusEffect decoded = UniqueStatusEffect("old");
            if (!fixture.check((legacy >> decoded) && decoded == effect,
                               "decode the exact persistent variant and payload") ||
                !fixture.check(bool(encoded << effect), "encode the persistent effect"))
                return;
        }
        for (auto const& effect : ephemeral) {
            EphemeralStatusEffect decoded{"old", -1.0f};
            if (!fixture.check((legacy >> decoded) && decoded == effect,
                               "decode the exact effect name and optional duration") ||
                !fixture.check(bool(encoded << effect), "encode the ephemeral effect"))
                return;
        }
        fixture.check(legacy.at_end() == true && std::ranges::equal(encoded.span(), old_bytes),
                      "the decoder consumes all independent legacy bytes and the encoder "
                      "reproduces them");
    });
