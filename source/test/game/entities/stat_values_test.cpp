#include "gtest/gtest.h"

import std;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.execution;
import star.id_map;
import star.json;
import star.list;
import star.net_compatibility;
import star.net_element;
import star.net_element_basic_fields;
import star.net_element_containers;
import star.net_element_float_fields;
import star.performance;
import star.simulation_batches;
import star.stat_collection;
import star.stat_set;
import star.status_controller;
import star.status_types;
import star.string;
import star.strong_typedef;
import star.test_check;

using namespace Star;

namespace {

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

        DataStreamBuffer full, expectedFull;
        ASSERT_TRUE(source.net_store(full, rules));
        if (protocol == 1) {
            ASSERT_TRUE(expectedFull << source.base_map());
        } else {
            ASSERT_TRUE(modern.net_store(expectedFull, rules));
        }
        EXPECT_TRUE(std::ranges::equal(full.span(), expectedFull.span()));
        ASSERT_TRUE(full.seek(0));
        ASSERT_TRUE(replica.net_load(full, rules));
        EXPECT_EQ(replica.base_map(), source.base_map());

        auto since = version.increment();
        DataStreamBuffer delta, expectedDelta;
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
            ASSERT_TRUE(expectedDelta << source.base_map());
        } else {
            auto written = modern.write_net_delta(expectedDelta, since, rules);
            ASSERT_TRUE(written);
            ASSERT_TRUE(*written);
        }
        EXPECT_TRUE(std::ranges::equal(delta.span(), expectedDelta.span()));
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

    auto idResult = stats.add_stat_modifier_group({StatValueModifier{"HealthRegen", -50.0f}});
    ASSERT_TRUE(idResult);
    auto id = *idResult;
    stats.advance_resources(1.0f);
    EXPECT_TRUE(within_amount(stats.resource_value("Health"), 150.0f, 0.0001f));
    stats.remove_stat_modifier_group(id);
    stats.advance_resources(1.0f);
    EXPECT_TRUE(within_amount(stats.resource_value("Health"), 150.0f, 0.0001f));

    idResult = stats.add_stat_modifier_group(
        {StatBaseMultiplier{"MaxHealth", 1.1f}, StatEffectiveMultiplier{"MaxHealth", 1.1f},
         StatEffectiveMultiplier{"MaxHealth", 1.2f}, StatValueModifier{"MaxHealth", 50.0}});
    ASSERT_TRUE(idResult);
    id = *idResult;
    // 200 (base) + 20 (base perc mod) + 50 (value mod) = 270 ...
    // * 1.1 (eff perc mod) * 1.2 (eff perc mod) = 356.4
    EXPECT_TRUE(within_amount(stats.stat_effective_value("MaxHealth"), 356.4f, 0.0001f));
    stats.remove_stat_modifier_group(id);

    idResult = stats.add_stat_modifier_group(
        {StatBaseMultiplier{"MaxHealth", 1.5f}, StatBaseMultiplier{"MaxHealth", 1.5f}});
    ASSERT_TRUE(idResult);
    id = *idResult;
    // 200 (base) + 100 (base perc mod) + 100 (base perc mod) -- make sure base
    // perc mods do NOT stack
    // with each other
    EXPECT_TRUE(within_amount(stats.stat_effective_value("MaxHealth"), 400.0f, 0.0001f));
    stats.remove_stat_modifier_group(id);

    EXPECT_FALSE(stats.is_effective_stat("TempStat"));
    EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 0.0f, 0.0001f));
    auto nextId = stats.add_stat_modifier_group({StatValueModifier{"TempStat", 20}});
    ASSERT_TRUE(nextId);
    EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 20.0f, 0.0001f));
    EXPECT_TRUE(stats.is_effective_stat("TempStat"));
    stats.remove_stat_modifier_group(*nextId);
    EXPECT_TRUE(within_amount(stats.stat_effective_value("TempStat"), 0.0f, 0.0001f));
    EXPECT_FALSE(stats.is_effective_stat("TempStat"));
}

TEST(StatTest, ModifierEditsMatchOrderedRebuildAndScaleOnlyFinalCaps) {
    StatSet stats;
    ASSERT_TRUE(stats.add_stat("speed", 12.f));
    ASSERT_TRUE(stats.add_resource("charge", String("cap"), String("rate")));
    float charge = 0.f;
    float cap = 0.f;

    // Independent full fold over the public source lists after each edit.
    auto compare = [&] {
        std::map<String, float> bases;
        for (auto const& name : stats.base_stat_names())
            bases[name] = *stats.stat_base_value(name);
        auto expected = bases;
        for (auto const& [id, group] : stats.all_stat_modifier_groups()) {
            for (auto const& modifier : group) {
                if (std::holds_alternative<StatValueModifier>(modifier)) {
                    auto const& add = std::get<StatValueModifier>(modifier);
                    expected[add.statName] += add.value;
                } else if (std::holds_alternative<StatBaseMultiplier>(modifier)) {
                    auto const& mul = std::get<StatBaseMultiplier>(modifier);
                    expected[mul.statName] += (mul.baseMultiplier - 1.f) * bases[mul.statName];
                } else if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                    // Materialize multiplier-only stats before the second pass.
                    // Otherwise fast-math can fold a newly inserted 0 * x to +0.
                    expected.try_emplace(std::get<StatEffectiveMultiplier>(modifier).statName, 0.f);
                }
            }
        }
        for (auto const& [id, group] : stats.all_stat_modifier_groups()) {
            for (auto const& modifier : group) {
                if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                    auto const& mul = std::get<StatEffectiveMultiplier>(modifier);
                    expected.find(mul.statName)->second *= mul.effectiveMultiplier;
                }
            }
        }
        auto names = stats.effective_stat_names();
        ASSERT_EQ(names.size(), expected.size());
        for (auto const& [name, value] : expected) {
            EXPECT_NE(std::ranges::find(names, name), names.end());
            EXPECT_TRUE(stats.is_effective_stat(name));
            EXPECT_EQ(std::bit_cast<std::uint32_t>(stats.stat_effective_value(name)),
                      std::bit_cast<std::uint32_t>(value))
                << name.utf8();
        }
        float next = std::max(0.f, expected["cap"]);
        if (cap > 0.f && next > 0.f)
            charge *= next / cap;
        cap = next;
        charge = std::clamp(charge, 0.f, cap);
        EXPECT_EQ(stats.resource_max_value("charge"), cap);
        EXPECT_EQ(stats.resource_value("charge"), charge);
        EXPECT_EQ(stats.resource_percentage("charge"), cap == 0.f ? 0.f : charge / cap);
        stats.advance_resources(0.25f);
        charge = std::clamp(charge + expected["rate"] * 0.25f, 0.f, cap);
        EXPECT_EQ(stats.resource_value("charge"), charge);
    };

    ASSERT_TRUE(stats.add_stat_modifier_group(30, {StatEffectiveMultiplier{"speed", 1.125f},
                                                   StatValueModifier{"round", 1.f},
                                                   StatValueModifier{"speed", 2.f},
                                                   StatEffectiveMultiplier{"zero", -1.f}}));
    ASSERT_TRUE(stats.add_stat_modifier_group(10, {StatValueModifier{"round", 0x1p24f},
                                                   StatBaseMultiplier{"speed", 1.5f},
                                                   StatEffectiveMultiplier{"speed", 1.2f},
                                                   StatValueModifier{"rate", 4.f}}));
    ASSERT_TRUE(stats.add_stat_modifier_group(20, {StatValueModifier{"round", -0x1p24f},
                                                   StatValueModifier{"cap", 100.f},
                                                   StatBaseMultiplier{"speed", 1.25f},
                                                   StatValueModifier{"speed", 3.f}}));
    ASSERT_NO_FATAL_FAILURE(compare());
    EXPECT_EQ(stats.stat_effective_value("round"), 1.f);
    ASSERT_TRUE(stats.set_stat_base_value("speed", 17.f));
    ASSERT_NO_FATAL_FAILURE(compare());
    ASSERT_TRUE(stats.remove_stat("speed"));
    ASSERT_NO_FATAL_FAILURE(compare());
    ASSERT_TRUE(stats.add_stat("speed", 31.f));
    ASSERT_NO_FATAL_FAILURE(compare());

    ASSERT_EQ(stats.set_stat_modifier_group(20, {StatValueModifier{"cap", 50.f},
                                                 StatValueModifier{"cap", 25.f}, std::monostate{},
                                                 StatEffectiveMultiplier{"rate", -0.25f}}),
              true);
    ASSERT_NO_FATAL_FAILURE(compare());
    ASSERT_TRUE(stats.add_stat_modifier_group(50, {StatEffectiveMultiplier{"sign", 0.f}}));
    auto replacement = stats.all_stat_modifier_groups();
    ASSERT_TRUE(replacement.remove(50));
    ASSERT_TRUE(
        replacement.try_emplace(50, List<StatModifier>{StatEffectiveMultiplier{"sign", -0.f}}));
    ASSERT_TRUE(replacement.remove(20));
    ASSERT_TRUE(replacement.remove(30));
    ASSERT_TRUE(
        replacement.try_emplace(40, List<StatModifier>{StatValueModifier{"cap", 150.f},
                                                       StatBaseMultiplier{"missing", 2.f},
                                                       StatEffectiveMultiplier{"speed", 0.375f}}));
    ASSERT_TRUE(replacement.try_emplace(30, List<StatModifier>{StatValueModifier{"rate", 3.f}}));
    stats.set_all_stat_modifier_groups(std::move(replacement));
    ASSERT_NO_FATAL_FAILURE(compare());
    EXPECT_FALSE(stats.is_effective_stat("zero"));
    ASSERT_TRUE(stats.remove_stat_modifier_group(10));
    ASSERT_NO_FATAL_FAILURE(compare());
    auto added = stats.add_stat_modifier_group(
        {StatValueModifier{"speed", 5.f}, StatEffectiveMultiplier{"cap", 0.5f}});
    ASSERT_TRUE(added);
    ASSERT_NO_FATAL_FAILURE(compare());
    stats.clear_stat_modifiers();
    ASSERT_NO_FATAL_FAILURE(compare());
    EXPECT_FALSE(stats.is_effective_stat("cap"));
}

TEST(StatBoundaryTest, SharedModifierFoldPreservesOrderedBitsAndRejectsPartialEdits) {
    ExecutionRuntime runtime("stat fold", 2);
    SimulationBatches batches(runtime);
    auto config = Json::parse(R"({"stats":{"speed":{"baseValue":3}},
        "resources":{"health":{"maxStat":"cap","deltaStat":"rate"}}})");
    ASSERT_TRUE(config);
    auto serial = StatCollection::create(*config);
    auto pooled = StatCollection::create(*config);
    ASSERT_TRUE(serial && pooled);
    auto& reference = **serial;
    auto& master = **pooled;

    List<StatModifier> wide{StatValueModifier{"cap", 10.f}, StatValueModifier{"old", 1.f},
                            StatValueModifier{"invulnerable", 1.f}, StatValueModifier{"rate", 4.f}};
    // Uneven ranges. The low bit of each cancellation depends on list order;
    // both effective multipliers must run after the ordinary additions.
    for (unsigned i = 0; i < 257; ++i) {
        String name(std::to_string(i));
        wide.emplace_back(StatValueModifier{name, 0x1p24f});
        wide.emplace_back(StatEffectiveMultiplier{name, 1.125f});
        wide.emplace_back(StatValueModifier{name, 1.f});
        wide.emplace_back(StatBaseMultiplier{name, 0.5f});
        wide.emplace_back(StatValueModifier{name, -0x1p24f});
        wide.emplace_back(StatEffectiveMultiplier{name, -0.75f});
        wide.emplace_back(StatValueModifier{name, float(i)});
        wide.emplace_back(StatValueModifier{name, 0.125f});
    }
    wide.emplace_back(StatBaseMultiplier{"speed", 1.5f});
    wide.emplace_back(StatEffectiveMultiplier{"sign", -1.f});
    auto expectedId = reference.add_stat_modifier_group(wide);
    ASSERT_TRUE(expectedId);
    WorldBudget::Turn turn(runtime.world_budget(), true, {});
    ASSERT_TRUE(turn);
    auto saved = std::exchange(performance::gMetricTotals, performance::MetricTotals{});
    auto id = master.add_stat_modifier_group(wide, batches);
    auto work = std::exchange(performance::gMetricTotals, std::move(saved));
    ASSERT_TRUE(id);
    if (performance::ENABLED)
        EXPECT_GT(work->values[std::size_t(performance::Metric::BatchHelpers)], 0);
    for (auto& collection : {std::ref(reference), std::ref(master)}) {
        ASSERT_TRUE(collection.get().set_resource("health", 7.f));
        ASSERT_TRUE(collection.get().add_stat_modifier_group(
            {StatValueModifier{"speed", 1.f}, StatEffectiveMultiplier{"speed", 0.5f}}));
    }
    auto compare = [&] {
        auto names = reference.stat_names();
        auto actual = master.stat_names();
        std::ranges::sort(names);
        std::ranges::sort(actual);
        ASSERT_EQ(actual, names);
        for (auto const& name : names) {
            EXPECT_EQ(std::bit_cast<std::uint32_t>(master.stat(name)),
                      std::bit_cast<std::uint32_t>(reference.stat(name)))
                << name.utf8();
        }
        EXPECT_EQ(master.resource("health"), reference.resource("health"));
        EXPECT_EQ(master.invulnerable(), reference.invulnerable());
    };
    ASSERT_NO_FATAL_FAILURE(compare());
    EXPECT_EQ(master.stat("256"), -216.10546875f);

    auto replacement = wide;
    replacement[0] = StatValueModifier{"cap", 3.f};
    replacement[1] = StatValueModifier{"new", 9.f};
    replacement[2] = std::monostate{};
    replacement[3] = StatValueModifier{"rate", -1.f};
    replacement.emplace_back(StatValueModifier{"speed", 5.f});
    ASSERT_TRUE(reference.set_stat_modifier_group(*expectedId, replacement));
    ASSERT_TRUE(master.set_stat_modifier_group(*id, replacement, batches));
    ASSERT_NO_FATAL_FAILURE(compare());
    EXPECT_EQ(master.stat("speed"), 5.25f);
    EXPECT_FALSE(master.invulnerable());
    EXPECT_EQ(std::bit_cast<std::uint32_t>(master.resource("health")),
              std::bit_cast<std::uint32_t>(0x1.0ccccep1f));

    // A dead domain must reject a real fork, but not a one-row edit.
    ASSERT_TRUE(runtime.finish());
    auto revision = master.modifier_revision();
    EXPECT_FALSE(master.set_stat_modifier_group(*id, wide, batches));
    EXPECT_FALSE(master.add_stat_modifier_group(wide, batches));
    EXPECT_EQ(master.modifier_revision(), revision);
    ASSERT_NO_FATAL_FAILURE(compare());
    master.tick_master(0.5f);
    reference.tick_master(0.5f);
    ASSERT_NO_FATAL_FAILURE(compare());
    // Revisit every name after rollback: a stale queued bit or duplicate
    // operand in the index would survive a read of the old published values.
    ASSERT_TRUE(master.set_stat_modifier_group(*id, wide));
    ASSERT_TRUE(reference.set_stat_modifier_group(*expectedId, wide));
    ASSERT_NO_FATAL_FAILURE(compare());
    DataStreamBuffer committed, expected;
    ASSERT_TRUE(master.net_store(committed, NetCompatibilityRules(2u)));
    ASSERT_TRUE(reference.net_store(expected, NetCompatibilityRules(2u)));
    EXPECT_TRUE(std::ranges::equal(committed.span(), expected.span()));
    ASSERT_TRUE(master.set_stat_modifier_group(*id, {StatValueModifier{"cap", 5.f}}, batches));
    EXPECT_EQ(master.stat("old"), 0.f);
    EXPECT_EQ(master.stat("speed"), 2.f);
}

TEST(StatTest, ResourceDependenciesFollowSwappedRowsAndMissingStats) {
    StatSet stats;
    ASSERT_TRUE(stats.add_resource("discard", String("shared"), String("shared")));
    ASSERT_TRUE(stats.add_resource("other", String("shared"), String("drain")));
    ASSERT_TRUE(stats.add_resource("moved", String("shared"), String("shared")));
    stats.advance_resources(1.f);
    ASSERT_TRUE(stats.add_stat("shared", 12.f));
    ASSERT_TRUE(stats.set_resource_value("other", 6.f));
    ASSERT_TRUE(stats.remove_resource("discard"));
    ASSERT_TRUE(stats.add_resource("reuse", 40.f, 2.f));
    stats.advance_resources(0.25f);
    EXPECT_EQ(stats.resource_value("moved"), 3.f);
    ASSERT_TRUE(stats.add_stat("drain", -2.f));
    ASSERT_TRUE(stats.set_stat_base_value("shared", 20.f));
    EXPECT_EQ(stats.resource_value("moved"), 5.f);
    EXPECT_EQ(stats.resource_value("other"), 10.f);
    stats.advance_resources(0.25f);
    EXPECT_EQ(stats.resource_value("moved"), 10.f);
    EXPECT_EQ(stats.resource_value("other"), 9.5f);
    EXPECT_EQ(stats.resource_value("reuse"), 1.f);
    ASSERT_TRUE(stats.remove_stat("shared"));
    ASSERT_TRUE(stats.remove_stat("drain"));
    EXPECT_EQ(stats.resource_value("moved"), 0.f);
    EXPECT_EQ(stats.resource_value("other"), 0.f);
    ASSERT_TRUE(stats.add_stat("shared", 16.f));
    ASSERT_TRUE(stats.set_resource_value("other", 8.f));
    stats.advance_resources(0.5f);
    EXPECT_EQ(stats.resource_value("moved"), 8.f);
    EXPECT_EQ(stats.resource_value("other"), 8.f);
    EXPECT_EQ(stats.resource_max_value("reuse"), 40.f);
    EXPECT_EQ(stats.resource_value("reuse"), 2.f);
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

TEST(StatTest, SleepingResourcesWakeAcrossWordBoundariesAndSwapRemoval) {
    StatSet stats;
    for (int i = 0; i < 64; ++i)
        ASSERT_TRUE(stats.add_resource(String(std::to_string(i)), 10.f, 1.f));
    ASSERT_TRUE(stats.add_resource("drain", 20.f, -2.f));
    stats.advance_resources(10.f);
    ASSERT_TRUE(stats.set_resource_value("drain", 12.f));
    ASSERT_TRUE(stats.set_resource_value("63", 1.f));
    stats.advance_resources(1.f);
    EXPECT_EQ(stats.resource_value("63"), 2.f);
    EXPECT_EQ(stats.resource_value("drain"), 10.f);
    ASSERT_TRUE(stats.remove_resource("0"));
    stats.advance_resources(1.f);
    EXPECT_EQ(stats.resource_value("drain"), 8.f);
    EXPECT_EQ(stats.resource_value("63"), 3.f);
    stats.advance_resources(-1.f);
    EXPECT_EQ(stats.resource_value("1"), 9.f);
    EXPECT_EQ(stats.resource_value("drain"), 10.f);
    stats.advance_resources(1.f);
    EXPECT_EQ(stats.resource_value("1"), 10.f);
    EXPECT_EQ(stats.resource_value("drain"), 8.f);
}

TEST(StatTest, DenseAndSparseRegenerationMatchSeparateBalancesAcrossWakeups) {
    StatSet packed;
    std::array<StatSet, 71> separate;
    for (std::size_t i = 0; i < separate.size(); ++i) {
        String name(std::to_string(i));
        auto rate = float(int(i % 7) - 3) * 0.75f;
        for (auto& set : {std::ref(packed), std::ref(separate[i])}) {
            auto& stats = set.get();
            StatSet::ResourceStat cap;
            if (i % 5)
                cap = 15.f;
            ASSERT_TRUE(stats.add_resource(name, cap, rate));
            ASSERT_TRUE(stats.set_resource_value(name, float(i % 4)));
            ASSERT_TRUE(stats.set_resource_locked(name, i % 2));
        }
    }
    for (float dt : {0.1f, 13.f, 0.f, 1.f, -0.125f, 0.25f, 0.007f}) {
        if (dt == 1.f) {
            for (std::size_t i = 60; i < 70; ++i) {
                String name(std::to_string(i));
                ASSERT_TRUE(packed.set_resource_value(name, 7.f));
                ASSERT_TRUE(separate[i].set_resource_value(name, 7.f));
            }
        }
        packed.advance_resources(dt);
        for (std::size_t i = 0; i < separate.size(); ++i) {
            separate[i].advance_resources(dt);
            String name(std::to_string(i));
            EXPECT_EQ(std::bit_cast<std::uint32_t>(packed.resource_value(name)),
                      std::bit_cast<std::uint32_t>(separate[i].resource_value(name)))
                << i;
        }
    }
}

TEST(StatTest, ActorRowsFollowNamedWritesRegenerationAndLockOnlyDeltas) {
    using Key = StatCollection::ActorResource;
    auto config = Json::parse(R"({"resources":{"food":{"initialValue":3},
        "custom":{"initialValue":99},"health":{"maxValue":20,"initialValue":10},
        "energy":{"initialValue":2,"deltaValue":4}}})");
    ASSERT_TRUE(config);
    auto source = StatCollection::create(*config);
    auto peer = StatCollection::create(*config);
    ASSERT_TRUE(source && peer);
    NetElementVersion version;
    NetCompatibilityRules rules(2u);
    auto& master = **source;
    master.init_net_version(std::cref(version));
    DataStreamBuffer full;
    ASSERT_TRUE(master.net_store(full, rules));
    ASSERT_TRUE(full.seek(0));
    ASSERT_TRUE((*peer)->net_load(full, rules));
    EXPECT_EQ((*peer)->actor_resource(Key::Food), 3.f);
    auto send = [&](std::uint64_t since) {
        DataStreamBuffer delta;
        auto sent = master.write_net_delta(delta, since, rules);
        ASSERT_TRUE(sent && *sent);
        ASSERT_TRUE(delta.seek(0));
        ASSERT_TRUE((*peer)->read_net_delta(delta, 0.f, rules));
    };
    auto since = version.increment();
    ASSERT_TRUE(master.set_resource_locked("energy", true));
    ASSERT_NO_FATAL_FAILURE(send(since));
    EXPECT_EQ((*peer)->resource_locked("energy"), true);
    since = version.increment();
    ASSERT_TRUE(master.modify_resource("health", -4.f));
    EXPECT_EQ(master.actor_resource(Key::Health), 6.f);
    ASSERT_NO_FATAL_FAILURE(send(since));
    EXPECT_EQ((*peer)->actor_resource(Key::Health), 6.f);
    since = version.increment();
    master.tick_master(0.5f);
    ASSERT_NO_FATAL_FAILURE(send(since));
    EXPECT_EQ((*peer)->actor_resource(Key::Energy), 4.f);
    EXPECT_EQ((*peer)->resource("custom"), 99.f);
    auto empty = StatCollection::create(JsonObject{});
    ASSERT_TRUE(empty);
    EXPECT_EQ((*empty)->actor_resource(Key::Health), 0.f);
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
    DataStreamBuffer emptyGroup;
    auto sent = master.write_net_delta(emptyGroup, first, rules);
    ASSERT_TRUE(sent && *sent);
    ASSERT_TRUE(emptyGroup.seek(0));
    ASSERT_TRUE((*fast)->read_net_delta(emptyGroup, 0.0f, rules));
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

TEST(StatBoundaryTest, NegativeResourceCapsAreBoundedAtZero) {
    StatSet stats;
    if (!test_check(stats.add_resource("literal", -8.0f, 4.0f) && stats.add_stat("cap", 100.0f) &&
                        stats.add_resource("bounded", String("cap")) &&
                        stats.add_resource("unbounded"),
                    "create literal, stat-backed and unbounded resources"))
        return;

    test_check(stats.resource_max_value("literal") == 0.0f &&
                   stats.resource_value("literal") == 0.0f &&
                   stats.resource_percentage("literal") == 0.0f,
               "a negative literal cap has a present numeric zero maximum and percentage");
    test_check(stats.set_resource_value("literal", 20.0f) == 0.0f &&
                   stats.set_resource_percentage("literal", 0.5f) == 0.0f,
               "absolute and percentage writes cannot fill a zero-cap resource");
    stats.advance_resources(1.0f);
    test_check(stats.resource_value("literal") == 0.0f,
               "positive regeneration cannot fill a zero-cap resource");

    if (!test_check(stats.set_resource_value("bounded", 25.0f) == 25.0f &&
                        stats.set_resource_value("unbounded", -1.0f) == 0.0f &&
                        stats.set_resource_value("unbounded", 125.0f) == 125.0f,
                    "seed a partial bounded resource and a resource with only a lower bound"))
        return;
    auto group = stats.add_stat_modifier_group({StatEffectiveMultiplier{"cap", -1.0f}});
    if (!test_check(bool(group), "apply a modifier that makes the effective cap stat negative"))
        return;
    test_check(stats.stat_base_value("cap") == 100.0f &&
                   stats.stat_effective_value("cap") == -100.0f,
               "normalization applies only when the stat is used as a resource cap");
    test_check(stats.resource_max_value("bounded") == 0.0f &&
                   stats.resource_value("bounded") == 0.0f &&
                   stats.resource_percentage("bounded") == 0.0f,
               "the previously positive cap and balance become zero immediately");
    test_check(stats.resource_max_value("unbounded") == std::nullopt &&
                   stats.resource_percentage("unbounded") == std::nullopt &&
                   stats.resource_value("unbounded") == 125.0f,
               "no cap is still distinct from a zero cap");

    if (!test_check(stats.remove_stat_modifier_group(*group), "remove the negative cap modifier"))
        return;
    test_check(stats.resource_max_value("bounded") == 100.0f &&
                   stats.resource_value("bounded") == 0.0f,
               "restoring a positive cap does not restore the balance lost at zero");
    test_check(stats.set_resource_percentage("bounded", 0.25f) == 25.0f,
               "percentage writes use the restored positive cap");
}

TEST(StatBoundaryTest, ResourceScalingHandlesExtremeAndRoundedRatios) {
    // All caps and expected nonzero balances are normal floats. Their ratios
    // need not be: the first two caps differ by a factor of 2^200.
    constexpr float SMALL_CAP = 0x1p-100f;
    constexpr float LARGE_CAP = 0x1p100f;
    constexpr float SUBNORMAL_RATIO_CAP = 0x1.8p-49f;
    StatSet stats;
    if (!test_check(stats.add_stat("cap", SMALL_CAP) &&
                        stats.add_resource("partial", String("cap")) &&
                        stats.add_resource("empty", String("cap")) &&
                        stats.set_resource_value("partial", SMALL_CAP / 4.0f) == SMALL_CAP / 4.0f,
                    "seed an empty and a quarter-full resource at the small cap"))
        return;

    auto hasBalance = [&](String const& name, float expected) {
        return std::bit_cast<std::uint32_t>(stats.resource_value(name)) ==
               std::bit_cast<std::uint32_t>(expected);
    };
    if (!test_check(bool(stats.set_stat_base_value("cap", LARGE_CAP)),
                    "increase the cap past the float ratio range"))
        return;
    test_check(hasBalance("partial", LARGE_CAP / 4.0f),
               "an overflowing ratio must not fill the resource");
    test_check(hasBalance("empty", 0.0f),
               "zero stays zero even when the float ratio would overflow");

    if (!test_check(bool(stats.set_stat_base_value("cap", SUBNORMAL_RATIO_CAP)),
                    "reduce the cap by a subnormal ratio"))
        return;
    test_check(hasBalance("partial", SUBNORMAL_RATIO_CAP / 4.0f),
               "a subnormal ratio must not round away part of the balance");

    if (!test_check(stats.set_stat_base_value("cap", LARGE_CAP) &&
                        stats.set_resource_value("partial", LARGE_CAP / 4.0f) == LARGE_CAP / 4.0f &&
                        stats.set_stat_base_value("cap", SMALL_CAP),
                    "reduce the cap by a ratio that rounds to zero"))
        return;
    test_check(hasBalance("partial", SMALL_CAP / 4.0f),
               "an underflowing ratio must preserve the representable balance");
    test_check(hasBalance("empty", 0.0f),
               "zero stays zero even when the float ratio would underflow");

    if (!test_check(stats.set_stat_base_value("cap", 10.0f) &&
                        stats.set_resource_value("partial", 7.0f) == 7.0f &&
                        stats.set_stat_base_value("cap", 3.0f),
                    "exercise an ordinary ratio with rounding-sensitive inputs"))
        return;
    // Float 3/10 followed by float multiplication differs by one ULP from
    // doing the entire calculation in double or dividing the balance first.
    test_check(hasBalance("partial", 0x1.0ccccep1f),
               "preserve the historical ratio-first float rounding");
}

TEST(StatBoundaryTest, EqualGroupSubmissionsLeaveListsAndStatsUnchanged) {
    StatSet stats;
    if (!test_check(bool(stats.add_stat("cap", 10.0f)), "create a base stat"))
        return;
    auto group = stats.add_stat_modifier_group();
    auto emptyGroup = stats.add_stat_modifier_group();
    if (!test_check(group && emptyGroup, "allocate two empty group IDs"))
        return;
    List<StatModifier> const modifiers{std::monostate{}, StatValueModifier{"cap", 4.0f}};
    if (!test_check(stats.set_stat_modifier_group(*group, modifiers) == true &&
                        stats.stat_effective_value("cap") == 14.0f,
                    "install a mixed list from a const lvalue"))
        return;

    test_check(stats.set_stat_modifier_group(*group, modifiers) == false,
               "resubmitting an equal lvalue is not a change");
    auto equalRvalue = modifiers;
    test_check(stats.set_stat_modifier_group(*group, std::move(equalRvalue)) == false &&
                   equalRvalue == modifiers,
               "an equal rvalue is neither installed nor consumed");
    test_check(stats.stat_modifier_group(*group) == modifiers &&
                   stats.stat_effective_value("cap") == 14.0f,
               "repeat submissions leave the stored list and effective stat unchanged");

    List<StatModifier> const noEffect{std::monostate{}};
    if (!test_check(stats.set_stat_modifier_group(*group, {std::monostate{}}) == true &&
                        stats.stat_modifier_group(*group) == noEffect &&
                        stats.stat_effective_value("cap") == 10.0f,
                    "replacing the group with monostate removes the old effect but keeps "
                    "the entry"))
        return;
    test_check(stats.set_stat_modifier_group(*group, noEffect) == false &&
                   stats.set_stat_modifier_group(*emptyGroup, {}) == false,
               "equal monostate-only and empty lists are both unchanged");
    test_check(stats.remove_stat_modifier_group(*emptyGroup) &&
                   !stats.remove_stat_modifier_group(*emptyGroup) &&
                   stats.stat_modifier_group(*group) == noEffect,
               "an empty ID can be deleted exactly once without changing a different group");
    test_check(stats.remove_stat_modifier_group(*group) &&
                   !stats.remove_stat_modifier_group(*group) &&
                   stats.stat_effective_value("cap") == 10.0f,
               "the stored monostate-only list can also be deleted exactly once");
}

TEST(StatBoundaryTest, EmptyAndNonemptyGroupDeletionsReachIndependentReaders) {
    auto config = Json::parse(R"({"stats":{"cap":{"baseValue":100}},
    "resources":{"amount":{"maxStat":"cap","initialValue":25}}})");
    if (!test_check(bool(config), "parse the replicated resource config"))
        return;
    auto source = StatCollection::create(*config);
    auto fast = StatCollection::create(*config);
    auto slow = StatCollection::create(*config);
    if (!test_check(source && fast && slow, "create a master and two replicas"))
        return;

    NetCompatibilityRules rules(2u);
    NetElementVersion version;
    auto& master = **source;
    master.init_net_version(std::cref(version));
    List<StatModifier> const modifiers{StatValueModifier{"cap", 100.0f}};
    auto empty = master.add_stat_modifier_group();
    auto populated = master.add_stat_modifier_group(modifiers);
    DataStreamBuffer full;
    if (!test_check(empty && populated && master.net_store(full, rules),
                    "publish both group IDs in the full state"))
        return;
    for (auto const& peer : {*fast, *slow}) {
        if (!test_check(full.seek(0) && peer->net_load(full, rules) &&
                            peer->set_stat_modifier_group(*empty, {}) &&
                            peer->stat("cap") == 200.0f && peer->resource("amount") == 50.0f,
                        "replica starts with the empty ID and the effect of the nonempty "
                        "group"))
            return;
    }

    auto fromEmptyDeletion = version.increment();
    DataStreamBuffer idle;
    test_check(master.set_stat_modifier_group(*populated, modifiers) &&
                   master.set_stat_modifier_group(*populated, List<StatModifier>{modifiers}) &&
                   master.write_net_delta(idle, fromEmptyDeletion, rules) == false &&
                   idle.size() == 0u,
               "repeated equal lvalue and rvalue submissions produce no delta");

    auto deliver = [&](StatCollection& peer, std::uint64_t since) {
        DataStreamBuffer delta;
        return master.write_net_delta(delta, since, rules) == true && delta.seek(0) &&
               peer.read_net_delta(delta, 0.0f, rules);
    };
    master.remove_stat_modifier_group(*empty);
    if (!test_check(deliver(**fast, fromEmptyDeletion),
                    "empty group deletion produces a delta on its own"))
        return;
    test_check(!(*fast)->set_stat_modifier_group(*empty, {}) && (*fast)->stat("cap") == 200.0f &&
                   (*fast)->resource("amount") == 50.0f,
               "the empty ID is absent but the other group and balance survive");

    auto fromPopulatedDeletion = version.increment();
    master.remove_stat_modifier_group(*populated);
    test_check(master.stat("cap") == 100.0f && master.resource("amount") == 25.0f,
               "removing the nonempty group immediately recomputes the master cap and balance");
    for (auto const& [peer, since] :
         {std::pair{*fast, fromPopulatedDeletion}, std::pair{*slow, fromEmptyDeletion}}) {
        if (!test_check(deliver(*peer, since), "deliver deletions from the replica's own version"))
            return;
        test_check(!peer->set_stat_modifier_group(*empty, {}) &&
                       !peer->set_stat_modifier_group(*populated, {}) &&
                       peer->stat("cap") == 100.0f && peer->resource("amount") == 25.0f,
                   "both IDs are gone and the reverted cap and balance are visible");
    }
}

}  // namespace
