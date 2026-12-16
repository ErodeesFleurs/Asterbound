import star.json;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.data_stream_extra;
import star.data_stream_devices;
import star.game_timers;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;

import star.drawable;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.versioning_database;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.item_bag;
import star.currency_item;
import star.player_inventory;
import star.inventory_types;
import star.armors;
import star.status_types;
import star.net_element_top;
import star.net_compatibility;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.player_log;
import star.statistics;
import star.collection_database;
import star.entity;
import star.player;
import star.player_blueprints;
import star.player_factory;
import star.augment_item;
import star.object_database;
import star.instrument_item;
import star.damage;
import star.damage_types;
import star.light_source;

import star.beam_item;
import star.active_item;
import star.force_regions;
import star.poly;
import star.actor_movement_controller;
import star.client_context;
import star.casting;
import star.codex_item;
import star.blueprint_item;
import star.entity_rendering;
import star.fireable_item;
import star.activatable_item;
import star.type_identity;
import star.game_types;
import star.particle;
import star.line;
import star.player_codexes;
import star.tools;
import star.tool_user;
import star.uuid;
import star.vector;
import star.item_drop;
import star.image_metadata_database;
import star.rect;
import star.world_server;
import star.world;
import star.world_client;
import star.universe_client;
import star.liquid_types;
import star.lua;
import star.lua_root;
import star.net_packets;
import star.player_lua_bindings;
import star.warping;
import star.world_client_state;
import star.world_tiles;
import star.collision_block;
import star.entity_rendering_types;
import star.item_lua_bindings;
import star.container_entity;
import star.container_object;
import star.object;
import star.object_item;
import star.material_database;
import star.material_types;
import star.tile_entity;
import star.rpc_promise;
import star.player_universe_map;
import star.system_world;
import star.treasure;
import star.static_random;
using namespace Star;

namespace {

const GameTestRegistration ARMOR_EFFECT_ARRAYS(
    "ArmorEffects", "PreservesOverridesAugmentOrderAndCosmeticIsolation", [](GameTest& fixture) {
        String const icon = "/interface/inventory/portrait.png";
        Json const config = JsonObject{{"itemName", "fixture-armor-effects"},
                                       {"rarity", "common"},
                                       {"shortdescription", "Effects"},
                                       {"inventoryIcon", icon},
                                       {"maleFrames", icon},
                                       {"femaleFrames", icon},
                                       {"mask", ""},
                                       {"statusEffects", JsonArray{"base"}},
                                       {"cosmeticStatusEffects", JsonArray{"cosmetic"}}};
        auto armor =
            HeadArmor::create(fixture.root(), config, "/",
                              JsonObject{{"statusEffects", JsonArray{"override", "override"}},
                                         {"currentAugment",
                                          JsonObject{
                                              {"effects", JsonArray{JsonObject{{"stat", "power"},
                                                                               {"amount", 2}},
                                                                    "augment"}}}}});
        if (!fixture.check(bool(armor), "construct armor with parameter overrides and an augment"))
            return;
        auto effects = (*armor)->status_effects();
        List<PersistentStatusEffect> const expected{String("override"), String("override"),
                                                    StatModifier{StatValueModifier{"power", 2}},
                                                    String("augment")};
        fixture.check(effects && *effects == expected,
                      "overrides replace the base list; augment entries follow in source order");
        fixture.check((*armor)->cosmetic_status_effects() ==
                          List<PersistentStatusEffect>{String("cosmetic")},
                      "cosmetic effects remain separate");
        for (Json const& augment : {Json(JsonObject{}), Json(JsonObject{{"effects", Json{}}})}) {
            auto plain = HeadArmor::create(fixture.root(), config, "/",
                                           JsonObject{{"currentAugment", augment}});
            if (!fixture.check(bool(plain), "missing or null augment effects are permitted"))
                return;
            auto base = (*plain)->status_effects();
            fixture.check(base && *base == List<PersistentStatusEffect>{String("base")},
                          "empty augment preserves base effects");
        }
        auto malformed = HeadArmor::create(fixture.root(), config, "/",
                                           JsonObject{{"currentAugment",
                                                       JsonObject{{"effects", "not an array"}}}});
        fixture.check(!malformed && malformed.error().is<JsonException>(),
                      "wrong augment effects type remains a JSON error");
    });

const GameTestRegistration
    TOOL_HAND_EFFECTS("ToolUserTest", "HandEffectsKeepOrderAndDuplicates", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto tools = ToolUser::create(root);
        ASSERT_TRUE(tools);
        Json config = JsonObject{{"itemName", "handinstrument"},
                                 {"rarity", "common"},
                                 {"image", "/interface/inventory/portrait.png"},
                                 {"activeImage", "/interface/inventory/portrait.png"},
                                 {"activeAngle", 0},
                                 {"kind", "piano"}};
        auto primary = InstrumentItem::create(root, config, "/",
                                              JsonObject{{"inactiveStatusEffects",
                                                          JsonArray{"main", "shared"}}});
        auto alt = InstrumentItem::create(root, config, "/",
                                          JsonObject{{"inactiveStatusEffects",
                                                      JsonArray{"shared", "alt"}}});
        ASSERT_TRUE(primary && alt);
        ASSERT_TRUE((*tools)->set_items(*primary, *alt));
        auto effects = (*tools)->status_effects();
        ASSERT_TRUE(effects);
        List<PersistentStatusEffect> expected{String("main"), String("shared"), String("shared"),
                                              String("alt")};
        EXPECT_EQ(*effects, expected);
        (*tools)->suppress_items(true);
        auto suppressed = (*tools)->status_effects();
        ASSERT_TRUE(suppressed);
        EXPECT_TRUE(suppressed->empty());
    });

TEST(ItemDescriptorTest, UsesCustomGoogleTestPrinter) {
    auto descriptor = ItemDescriptor::create("fixture", 3);
    ASSERT_TRUE(descriptor);
    EXPECT_EQ(testing::PrintToString(*descriptor), "[fixture, 3, {}]");
}

TEST(GameTimerTest, SignedCountdownAndSingleExpiration) {
    GameTimer zero;
    EXPECT_TRUE(zero.ready());
    EXPECT_TRUE(zero.wrap_tick(0.0f));
    EXPECT_TRUE(zero.wrap_tick(9.0f));
    EXPECT_EQ(zero.remaining_fraction(), 0.0f);

    GameTimer timer(-4.0f);
    EXPECT_EQ(timer.remaining_fraction(), 1.0f);
    EXPECT_FALSE(timer.tick(1.0f));
    EXPECT_EQ(timer.remaining_fraction(), 0.75f);
    timer.invert();
    EXPECT_EQ(timer.remaining, -1.0f);
    EXPECT_FALSE(timer.tick(-0.5f));
    EXPECT_EQ(timer.remaining, -1.5f);
    EXPECT_TRUE(timer.wrap_tick(10.0f));
    EXPECT_EQ(timer.remaining, timer.duration);
    EXPECT_FALSE(timer.wrap_tick(0.0f));
    timer.set_done();
    EXPECT_TRUE(timer.ready());
    timer.reset();
    EXPECT_TRUE(timer.tick(4.0f));
    EXPECT_TRUE(timer.ready());
}

TEST(GameTimerTest, LegacyFloatsAndTruncatedRead) {
    constexpr std::array<char, 8> WIRE{0x40, 0, 0, 0, 0x3f, 0, 0, 0};  // duration 2, remaining 0.5
    GameTimer timer(-8.0f);
    timer.tick(1.0f);
    for (std::size_t n = 0; n < WIRE.size(); ++n) {
        SCOPED_TRACE(n);
        auto read = DataStreamBuffer::deserialize(timer, std::span(WIRE).first(n));
        ASSERT_FALSE(read);
        EXPECT_TRUE(read.error().is<EofException>());
        EXPECT_EQ(timer.duration, -8.0f);
        EXPECT_EQ(timer.remaining, -7.0f);
    }
    ASSERT_TRUE(DataStreamBuffer::deserialize(timer, WIRE));
    EXPECT_EQ(timer.duration, 2.0f);
    EXPECT_EQ(timer.remaining, 0.5f);
    DataStreamBuffer encoded;
    ASSERT_TRUE(encoded.write(timer));
    EXPECT_TRUE(std::ranges::equal(encoded.span(), WIRE));
}

TEST(EpochTimerTest, LegacySaveAndBackwardClockRebase) {
    Json coldSave = JsonObject{{"lastEpochTime", Json()}, {"elapsedTime", 0.0}};
    EXPECT_EQ(EpochTimer{}.to_json(), coldSave);
    auto timer = EpochTimer::from_json(coldSave);
    ASSERT_TRUE(timer);
    timer->update(100);
    timer->update(90);
    EXPECT_EQ(timer->elapsed_time(), 0);
    timer->update(95);
    EXPECT_EQ(timer->elapsed_time(), 5);
    timer->set_elapsed_time(-2);
    timer->update(96);
    Json warmSave = JsonObject{{"lastEpochTime", 96.0}, {"elapsedTime", -1.0}};
    EXPECT_EQ(timer->to_json(), warmSave);
    auto resumed = EpochTimer::from_json(warmSave);
    ASSERT_TRUE(resumed);
    resumed->update(100);
    EXPECT_EQ(resumed->elapsed_time(), 3);
    EXPECT_FALSE(EpochTimer::from_json(JsonObject{{"elapsedTime", 1}}));
    EXPECT_FALSE(EpochTimer::from_json(JsonObject{{"lastEpochTime", Json()}}));
    EXPECT_FALSE(EpochTimer::from_json(JsonObject{{"lastEpochTime", "bad"}, {"elapsedTime", 1}}));
}

TEST(EpochTimerTest, LegacyOptionalAndTruncatedRead) {
    // An optional epoch (absent or 2.0) followed by 3.0 elapsed, in network order.
    constexpr std::array<char, 9> ABSENT{0, 0x40, 8, 0, 0, 0, 0, 0, 0};
    constexpr std::array<char, 17> PRESENT{1, 0x40, 0, 0, 0, 0, 0, 0, 0, 0x40, 8, 0, 0, 0, 0, 0, 0};
    for (std::span<char const> bytes :
         {std::span<char const>(ABSENT), std::span<char const>(PRESENT)}) {
        EpochTimer timer;
        timer.update(90);
        timer.set_elapsed_time(-2);
        auto previous = timer.to_json();
        for (std::size_t n = 0; n < bytes.size(); ++n) {
            SCOPED_TRACE(n);
            auto read = DataStreamBuffer::deserialize(timer, bytes.first(n));
            ASSERT_FALSE(read);
            EXPECT_TRUE(read.error().is<EofException>());
            EXPECT_EQ(timer.to_json(), previous);
        }
        ASSERT_TRUE(DataStreamBuffer::deserialize(timer, bytes));
        EXPECT_EQ(timer.elapsed_time(), 3);
        DataStreamBuffer encoded;
        ASSERT_TRUE(encoded.write(timer));
        EXPECT_TRUE(std::ranges::equal(encoded.span(), bytes));
        timer.update(5);
        EXPECT_EQ(timer.elapsed_time(), bytes[0] ? 6 : 3);
    }
}

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
inventory_test_item(ItemDatabase const& database, String const& name, std::uint64_t count = 1,
                    Json parameters = Json()) {
    auto descriptor = ItemDescriptor::create(name, count, std::move(parameters));
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    return database.item(*descriptor);
}

class MutableItem final : public Item {
public:
    explicit MutableItem(Root& root) : Item(root) {}

    using Item::initialize;
    using Item::set_icon_drawables;
    using Item::set_instance_value;
    using Item::set_secondary_icon_drawables;

    std::expected<std::shared_ptr<Item>, StarException> clone() const override {
        return std::make_shared<MutableItem>(*this);
    }
};

}  // namespace

const GameTestRegistration
    RANKED_RECIPES("ItemTest", "SparseContainerChoosesHighestScoringRecipe", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private recipe directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "clean recipe directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create recipe overlay"))
            return;
        auto put = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        if (!fixture.check(
                bool(put(
                    "bad.currency",
                    R"({"itemName":"invalidrecipecurrency","rarity":"common","currency":"money","value":"invalid"})")),
                "write currency fixture"))
            return;
        auto recipeFile = [&](String const& path, String const& group, int count,
                              String const& output) {
            Json recipe =
                JsonObject{{"input", JsonArray{JsonArray{"perfectlygenericitem", count}}},
                           {"groups", JsonArray{group}},
                           {"output", JsonArray{output, 1, JsonObject{{"probe", group}}}}};
            return recipe.repr().and_then(
                [&](String const& contents) { return put(path, contents); });
        };
        if (!fixture.check(recipeFile("a.recipe", "forwardprobe", 2, "dirtmaterial") &&
                               recipeFile("b.recipe", "forwardprobe", 5, "perfectlygenericitem") &&
                               recipeFile("c.recipe", "reverseprobe", 5, "perfectlygenericitem") &&
                               recipeFile("d.recipe", "reverseprobe", 2, "dirtmaterial") &&
                               recipeFile("e.recipe", "tieprobe", 5, "dirtmaterial") &&
                               recipeFile("f.recipe", "tieprobe", 5, "perfectlygenericitem") &&
                               put("null.recipe", R"({"input":[],"output":null})"),
                           "write ranking fixtures"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "create private root"))
            return;
        auto database = (*root)->content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "bad recipe does not prevent catalog construction"))
            return;
        auto material = inventory_test_item(**database, "perfectlygenericitem", 5);
        if (!fixture.check(material && *material, "instantiate material"))
            return;
        List<std::shared_ptr<Item>> bag{{}, *material, {}};
        for (String const& group :
             {String("forwardprobe"), String("reverseprobe"), String("tieprobe")}) {
            auto chosen = (*database)->get_precise_recipe_for_materials(group, bag, {});
            fixture.check(chosen.output.name().utf8() ==
                              (group == "tieprobe" ? "dirtmaterial" : "perfectlygenericitem"),
                          group.utf8());
        }
        auto first = inventory_test_item(**database, "perfectlygenericitem", 3);
        auto second = inventory_test_item(**database, "perfectlygenericitem", 3);
        if (!fixture.check(first && *first && second && *second && *first != *second,
                           "create distinct material stacks"))
            return;
        auto alias = (*database)->get_precise_recipe_for_materials("forwardprobe",
                                                                   std::array{*first, *first}, {});
        auto distinct =
            (*database)->get_precise_recipe_for_materials("forwardprobe",
                                                          std::array{*first, *second}, {});
        fixture.check(alias.output.name() == "dirtmaterial",
                      "the same input stack cannot be counted twice");
        fixture.check(distinct.output.name() == "perfectlygenericitem",
                      "distinct stacks can meet the larger requirement");
        auto invalid = (*database)->parse_recipe(
            JsonObject{{"input", JsonArray{"invalidrecipecurrency"}}, {"output", "dirtmaterial"}});
        fixture.check(!invalid && invalid.error().is<RecipeException>(),
                      "fallback is not a currency");
    });

const GameTestRegistration RECIPE_CURRENCY_HASH(
    "ItemTest", "RecipeCurrencyHashIgnoresBucketLayout", [](GameTest& fixture) {
        auto output = ItemDescriptor::create("dirtmaterial");
        if (!fixture.check(bool(output), "construct recipe output"))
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
        fixture.check(forward == reverse, "currency layout is not part of recipe identity");
        fixture.check(ValueHash<ItemRecipe>{}(forward) == ValueHash<ItemRecipe>{}(reverse),
                      "equal recipes have identical hashes");
        HashSet<ItemRecipe> recipes{forward};
        fixture.check(recipes.contains(reverse), "recipe set can look up the equivalent recipe");
        fixture.check(!recipes.add(reverse) && recipes.size() == 1,
                      "recipe set deduplicates the equivalent recipe");
        auto serialized = reverse.to_json();
        if (!fixture.check(bool(serialized), "serialize recipe"))
            return;
        fixture.check(serialized->get_bool("matchInputParameters") == true,
                      "keep the recipe option's JSON key");
        fixture.check(serialized->get("currencyInputs").and_then([](Json const& value) {
            return value.get_uint("money");
        }) == 4u,
                      "keep the currency map's JSON key and value");
    });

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

const GameTestRegistration CONTAINER_FUEL_BURN(
    "ItemTest", "FuelBurnValidatesBeforeConsumingOrderedStacks", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto objects = root.content().get<ObjectDatabase>();
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(objects && database);
        auto object =
            (*objects)->create_object("woodenchest", JsonObject{{"slotCount", 12},
                                                                {"scripts", JsonArray{}},
                                                                {"initialItems", Json()},
                                                                {"treasurePools", Json()}});
        ASSERT_TRUE(object);
        auto container = as<ContainerObject>(*object);
        ASSERT_TRUE(container);
        ASSERT_TRUE(container->set_tile_position({32, 32}));
        ASSERT_TRUE(container->init(**world, 1, EntityMode::Master));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(container->uninit()); });

        auto stack = [&](Json amount, std::uint64_t count) {
            return inventory_test_item(**database, "plantfibre", count,
                                       JsonObject{{"fuelAmount", amount}});
        };
        auto put = [&](std::size_t slot, std::shared_ptr<Item> const& item) {
            auto placed = container->put_items(slot, item);
            return placed && container->item_bag()->item_slots()[slot] == item;
        };
        auto fuel = [&] { return (*world)->get_property("ship.fuel").and_then(fuel_value); };
        auto first = stack(3, 2);
        auto inert = stack(0, 5);
        auto last = stack(7, 3);
        auto invalid = stack(-1, 1);
        ASSERT_TRUE(first && *first && inert && *inert && last && *last && invalid && *invalid);
        ASSERT_TRUE(put(0, *first) && put(1, *inert) && put(2, *first) && put(3, *last) &&
                    put(4, *invalid));
        ASSERT_TRUE((*world)->set_property("ship.fuel", 2));
        ASSERT_TRUE((*world)->set_property("ship.maxFuel", 30));
        auto rejected = container->burn_container_contents();
        EXPECT_TRUE(!rejected && rejected.error().is<JsonException>());
        EXPECT_TRUE(fuel() == 2u);
        EXPECT_EQ((*first)->count(), 2u);
        EXPECT_EQ((*last)->count(), 3u);

        // Stop before the invalid suffix. The aliased first stack adds only six fuel.
        ASSERT_TRUE((*world)->set_property("ship.maxFuel", 17));
        ASSERT_TRUE(container->burn_container_contents());
        EXPECT_TRUE(fuel() == 17u);
        EXPECT_EQ((*first)->count(), 0u);
        EXPECT_EQ((*inert)->count(), 5u);
        EXPECT_EQ((*last)->count(), 1u);
        EXPECT_EQ((*invalid)->count(), 1u);
        ASSERT_TRUE((*world)->set_property("ship.maxFuel", 0));
        ASSERT_TRUE(container->burn_container_contents());
        EXPECT_TRUE(fuel() == 0u);
        EXPECT_EQ((*last)->count(), 1u);

        ASSERT_TRUE(container->clear_container());
        auto large = stack(0x1p63, 3);
        ASSERT_TRUE(large && *large && put(0, *large));
        ASSERT_TRUE((*world)->set_property("ship.maxFuel", 0x1.8p63));
        ASSERT_TRUE(container->burn_container_contents());
        EXPECT_TRUE(fuel() == (std::uint64_t{3} << 62));
        EXPECT_EQ((*large)->count(), 1u);

        ASSERT_TRUE(container->clear_container());
        auto unit = stack(1, 1);
        ASSERT_TRUE(unit && *unit && put(0, *unit));
        ASSERT_TRUE((*world)->set_property("ship.fuel", 0x1p63));
        EXPECT_FALSE(container->burn_container_contents());
        EXPECT_TRUE(fuel() == (std::uint64_t{1} << 63));
        EXPECT_EQ((*unit)->count(), 1u);

        // Distinct equal stacks remain independent when the identity index grows.
        std::array<std::shared_ptr<Item>, 10> others;
        for (std::size_t i = 0; i < others.size(); ++i) {
            auto other = stack(1, 1);
            ASSERT_TRUE(other && *other && put(i + 1, *other));
            others[i] = *other;
        }
        ASSERT_TRUE(put(11, *unit));
        ASSERT_TRUE((*world)->set_property("ship.fuel", 0));
        ASSERT_TRUE(container->burn_container_contents());
        EXPECT_TRUE(fuel() == 11u);
        EXPECT_EQ((*unit)->count(), 0u);
        for (auto const& other : others)
            EXPECT_EQ(other->count(), 0u);
    });

const GameTestRegistration SCRIPTED_CONTAINER_RECIPES(
    "ItemTest", "ScriptedContainerRecipesAreAtomicAndMatchExactInputs", [](GameTest& fixture) {
        auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation)
        requires requires {
            bool(result);
            { result.error().what() } -> std::convertible_to<std::string_view>;
        }
        { return fixture.check(bool(result), result ? operation : result.error().what()); };
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        if (!succeeded(storage, "create private world storage"))
            return;
        auto world = WorldServer::create(root, {128, 128}, std::move(*storage));
        if (!succeeded(world, "create world"))
            return;
        auto close = make_scope_exit([&] { succeeded((*world)->close(), "close world"); });
        auto objects = root.content().get<ObjectDatabase>();
        auto database = root.content().get<ItemDatabase>();
        auto assets = root.assets();
        if (!succeeded(objects, "load object database") ||
            !succeeded(database, "load item database") || !succeeded(assets, "load assets"))
            return;
        auto object =
            (*objects)->create_object("woodenchest", JsonObject{{"slotCount", 5},
                                                                {"scripts", JsonArray{}},
                                                                {"recipeGroup", Json()},
                                                                {"initialItems", Json()},
                                                                {"treasurePools", Json()}});
        if (!succeeded(object, "construct vanilla container"))
            return;
        auto container = as<ContainerObject>(*object);
        if (!fixture.check(bool(container), "wooden chest is a native container") ||
            !succeeded(container->set_tile_position({32, 32}), "position container") ||
            !succeeded(container->init(**world, 1, EntityMode::Master), "initialize container"))
            return;
        auto uninit =
            make_scope_exit([&] { succeeded(container->uninit(), "uninitialize container"); });
        auto put = [&](std::size_t slot, String const& name, std::uint64_t count,
                       String const& grade) {
            auto item = inventory_test_item(**database, name, count, JsonObject{{"grade", grade}});
            if (!succeeded(item, "instantiate test material") ||
                !fixture.check(bool(*item), "material is nonempty"))
                return false;
            if (!fixture.check((*item)->parameters() == JsonObject{{"grade", grade}},
                               Star::format("fixture retains only the requested grade for {}",
                                            name)))
                return false;
            auto placed = container->put_items(slot, *item);
            if (!succeeded(placed, "put material in container slot"))
                return false;
            auto leftover = placed->result();
            return succeeded(leftover, "read placement result") &&
                   fixture.check(*leftover && !**leftover, "material fits in its assigned slot");
        };
        if (!fixture.check(container->item_bag()->size() == 5,
                           "container has four input slots and one output slot") ||
            !put(0, "plantfibre", 5, "wrong") || !put(1, "plantfibre", 1, "right") ||
            !put(2, "plantfibre", 2, "right") || !put(3, "dirtmaterial", 2, "soil") ||
            !put(4, "dirtmaterial", 7, "soil"))
            return;

        auto snapshot = [&] {
            return container->item_bag()->items().transformed(item_safe_descriptor);
        };
        auto const originalSlots = container->item_bag()->items();
        auto const original = snapshot();
        auto unchanged = [&](std::string_view message) {
            return fixture.check(container->item_bag()->items() == originalSlots &&
                                     snapshot() == original,
                                 message);
        };
        auto setScript = [&](String const& code) {
            return succeeded(container->eval_script(code), "define Lua craftingRecipe");
        };
        std::uint64_t step = 0;
        auto tick = [&](float dt) {
            return succeeded(container->update(dt, ++step), "update native container");
        };
        auto reject = [&](String const& code, std::string_view message) {
            if (!setScript(code) || !succeeded(container->start_crafting(), "start recipe") ||
                !tick(0.0f))
                return false;
            return fixture.check(!container->is_crafting(), message) &&
                   unchanged("rejected recipe preserves all slot identities and counts");
        };
        auto rejectParseError = [&](String const& code, std::string_view message) {
            if (!setScript(code))
                return false;
            auto started = container->start_crafting();
            return fixture.check(!started && started.error().is<RecipeException>(), message) &&
                   fixture.check(!container->is_crafting(),
                                 "parse failure does not start crafting") &&
                   unchanged("parse failure preserves all slot identities and counts");
        };

        if (!reject(R"(
        function craftingRecipe()
          return {input = {{"plantfibre", 3, {grade = "right"}}, {"dirtmaterial", 3, {grade = "soil"}}},
            output = {"dirtmaterial", 2, {grade = "soil"}}, duration = 0, matchInputParameters = true}
        end
      )",
                    "a missing second ingredient cannot be taken from the output slot") ||
            !reject(R"(
        function craftingRecipe()
          return {input = {{"plantfibre", 3, {grade = "right"}}},
            output = {"dirtmaterial", 2, {grade = "soil"}}, duration = 0, matchInputParameters = true,
            currencyInputs = {money = 1}}
        end
      )",
                    "a container cannot pay a currency requirement") ||
            !rejectParseError(R"(
        function craftingRecipe()
          return {input = {{"perfectlygenericitem", 1}}, output = {"dirtmaterial", 0}, duration = 0}
        end
      )",
                              "a script recipe with zero-count output is rejected") ||
            !rejectParseError(R"(
        function craftingRecipe()
          return {input = {{"perfectlygenericitem", 1}}, output = {"dirtmaterial", 1},
            duration = 0, currencyInputs = {money = "invalid"}}
        end
      )",
                              "a script recipe with malformed currency is rejected"))
            return;

        auto duration = (*assets)
                            ->json("/items/defaultParameters.config:defaultCraftDuration")
                            .and_then([](Json const& value) { return value.to_float(); });
        if (!succeeded(duration, "read default recipe duration") ||
            !fixture.check(*duration > 0, "default duration is positive") || !setScript(R"(
        function craftingRecipe(materials)
          if #materials ~= 4 then return nil end
          return {input = {{"plantfibre", 2, {grade = "right"}}, {"plantfibre", 1, {grade = "right"}},
              {"dirtmaterial", 1, {grade = "soil"}}},
            output = {"dirtmaterial", 2, {grade = "soil"}}, matchInputParameters = true}
        end
      )") || !succeeded(container->start_crafting(), "start exact recipe using default duration") ||
            !tick(*duration / 2) ||
            !fixture.check(container->is_crafting() && container->crafting_progress() == 0.5f,
                           "default duration advances crafting halfway") ||
            !unchanged("no ingredient or output changes before completion") || !tick(*duration / 2))
            return;
        if (!fixture.check(snapshot() == List<ItemDescriptor>{original[0],
                                                              {},
                                                              {},
                                                              original[3].with_count(1),
                                                              original[4].with_count(9)},
                           "combine exact requirements across input stacks, preserve the earlier "
                           "variant and add output only to its slot"))
            return;

        if (!succeeded(container->stop_crafting(), "stop repeated crafting") || !setScript(R"(
        function craftingRecipe()
          return {input = {{"dirtmaterial", 1, {grade = "soil"}}},
            output = {"dirtmaterial", 1, {grade = "soil"}}, duration = 0, matchInputParameters = true}
        end
      )") || !succeeded(container->start_crafting(), "start recipe with explicit zero duration") ||
            !tick(0.0f))
            return;
        fixture.check(snapshot() ==
                          List<ItemDescriptor>{original[0], {}, {}, {}, original[4].with_count(10)},
                      "an explicit zero duration completes without elapsed time");
    });

const GameTestRegistration ITEM_DISK_LOAD(
    "ItemTest", "TypedDiskLoadDistinguishesFailureUnchangedAndClear", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load catalog"))
            return;
        auto original = inventory_test_item(**database, "perfectlygenericitem", 3);
        if (!fixture.check(original && *original, "load original stack"))
            return;
        auto slot = *original;
        fixture.check(!(*database)->disk_load(JsonObject{{"invalid", true}}, slot),
                      "malformed save returns an error");
        if (!fixture.check(slot == *original && slot->count() == 3,
                           "failed load preserves item and count"))
            return;
        auto stored = (*database)->disk_store(slot);
        if (!fixture.check(bool(stored), "serialize stack"))
            return;
        fixture.check((*database)->disk_load(*stored, slot) == false && slot == *original,
                      "unchanged save retains identity");
        fixture.check((*database)->disk_load(Json(), slot) == true && !slot,
                      "null save clears occupied slot");
        fixture.check((*database)->disk_load(Json(), slot) == false,
                      "null save leaves empty slot unchanged");
    });

const GameTestRegistration
    ITEM_DESCRIPTOR_CONSTRUCTION("ItemTest", "ItemDescriptorConstruction", [](GameTest&) {
        struct ConstructionCase {
            char const* label;
            std::expected<ItemDescriptor, StarException> descriptor;
            String name;
            std::uint64_t count;
            Json parameters;
        };
        Json const emptyParameters = JsonObject();
        Json const customParameters = JsonObject{{"testParameter", "testValue"}};
        ConstructionCase const
            cases[]{{"default construction", ItemDescriptor(), "", 0, emptyParameters},
                    {"null JSON", ItemDescriptor::create(Json()), "", 0, emptyParameters},
                    {"name-only JSON", ItemDescriptor::create(Json("perfectlygenericitem")),
                     "perfectlygenericitem", 1, emptyParameters},
                    {"array: omitted count and parameters",
                     ItemDescriptor::create(JsonArray{"perfectlygenericitem"}),
                     "perfectlygenericitem", 1, emptyParameters},
                    {"array: omitted parameters",
                     ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3}),
                     "perfectlygenericitem", 3, emptyParameters},
                    {"array: empty parameters",
                     ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3, emptyParameters}),
                     "perfectlygenericitem", 3, emptyParameters},
                    {"array: custom parameters",
                     ItemDescriptor::create(JsonArray{"perfectlygenericitem", 3, customParameters}),
                     "perfectlygenericitem", 3, customParameters},
                    {"object name: omitted count and parameters",
                     ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"}}),
                     "perfectlygenericitem", 1, emptyParameters},
                    {"object item: omitted count and parameters",
                     ItemDescriptor::create(JsonObject{{"item", "perfectlygenericitem"}}),
                     "perfectlygenericitem", 1, emptyParameters},
                    {"object name: omitted parameters",
                     ItemDescriptor::create(
                         JsonObject{{"name", "perfectlygenericitem"}, {"count", 3}}),
                     "perfectlygenericitem", 3, emptyParameters},
                    {"object name: empty parameters",
                     ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"},
                                                       {"count", 3},
                                                       {"parameters", emptyParameters}}),
                     "perfectlygenericitem", 3, emptyParameters},
                    {"object name: custom parameters",
                     ItemDescriptor::create(JsonObject{{"name", "perfectlygenericitem"},
                                                       {"count", 3},
                                                       {"parameters", customParameters}}),
                     "perfectlygenericitem", 3, customParameters},
                    {"direct: omitted parameters",
                     ItemDescriptor::create("perfectlygenericitem", 3), "perfectlygenericitem", 3,
                     emptyParameters},
                    {"direct: empty parameters",
                     ItemDescriptor::create("perfectlygenericitem", 3, emptyParameters),
                     "perfectlygenericitem", 3, emptyParameters},
                    {"direct: custom parameters",
                     ItemDescriptor::create("perfectlygenericitem", 3, customParameters),
                     "perfectlygenericitem", 3, customParameters}};
        for (auto const& test : cases) {
            SCOPED_TRACE(test.label);
            ASSERT_TRUE(test.descriptor);
            EXPECT_EQ(test.descriptor->name(), test.name);
            EXPECT_EQ(test.descriptor->count(), test.count);
            EXPECT_EQ(test.descriptor->parameters(), test.parameters);
        }
    });

const GameTestRegistration ITEM_FALLBACK_DIAGNOSTICS(
    "ItemTest", "FallbackKeepsDescriptorWhileLogsSeparateSummaryAndSavedState",
    [](GameTest& fixture) {
        class DiagnosticSink final : public LogSink {
        public:
            std::vector<std::pair<LogLevel, std::string>> records;
            std::expected<void, StarException> log(std::string_view text, LogLevel level) override {
                records.emplace_back(level, text);
                return {};
            }
        };
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.logLevel = LogLevel::Error;
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root);
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto sink = std::make_shared<DiagnosticSink>();
        sink->set_level(LogLevel::Error);
        (*root)->logger().add_sink(sink);
        auto descriptor =
            ItemDescriptor::create("missing-item-diagnostics-probe", 37,
                                   JsonObject{
                                       {"scriptStorage",
                                        JsonObject{{"savedState", "private-saved-state-marker"}}}});
        ASSERT_TRUE(descriptor);
        auto storedDescriptor = descriptor->to_json().erase("count");
        ASSERT_TRUE(storedDescriptor);
        for (auto level : {LogLevel::Error, LogLevel::Debug}) {
            sink->set_level(level);
            sink->records.clear();
            auto item = (*database)->item(*descriptor);
            ASSERT_TRUE(item);
            ASSERT_TRUE(*item);
            EXPECT_EQ((*item)->name(), "perfectlygenericitem");
            EXPECT_EQ((*item)->count(), 37u);
            EXPECT_EQ((*item)->descriptor().parameters().get("genericItemStorage"),
                      *storedDescriptor);
            bool sawError = false;
            bool sawSavedState = false;
            for (auto const& [recordLevel, text] : sink->records) {
                if (recordLevel == LogLevel::Error) {
                    sawError = true;
                    EXPECT_NE(text.find("missing-item-diagnostics-probe"), std::string::npos);
                    EXPECT_NE(text.find("37"), std::string::npos);
                    EXPECT_EQ(text.find("private-saved-state-marker"), std::string::npos);
                    EXPECT_EQ(text.find("Caused by:"), std::string::npos);
                    EXPECT_EQ(text.find("Details:"), std::string::npos);
                }
                if (text.find("private-saved-state-marker") != std::string::npos) {
                    sawSavedState = true;
                    EXPECT_EQ(recordLevel, LogLevel::Debug);
                }
            }
            EXPECT_TRUE(sawError);
            EXPECT_EQ(sawSavedState, level == LogLevel::Debug);
        }
    });

const GameTestRegistration ITEM_COMPARISON("ItemTest", "ItemComparison", [](GameTest& fixture) {
    auto database = fixture.root().content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    auto& itemDatabase = **database;
    auto plainItem = inventory_test_item(itemDatabase, "perfectlygenericitem");
    ASSERT_TRUE(plainItem);
    auto testItem = std::move(*plainItem);
    ASSERT_TRUE(testItem);
    auto parameterizedItem = inventory_test_item(itemDatabase, "perfectlygenericitem", 1,
                                                 JsonObject{{"testParameter", "testValue"}});
    ASSERT_TRUE(parameterizedItem);
    auto testItemParams = std::move(*parameterizedItem);
    ASSERT_TRUE(testItemParams);

    auto plainDescriptor = ItemDescriptor::create("perfectlygenericitem", 1);
    ASSERT_TRUE(plainDescriptor);
    auto parameterizedDescriptor =
        ItemDescriptor::create("perfectlygenericitem", 1,
                               JsonObject{{"testParameter", "testValue"}});
    ASSERT_TRUE(parameterizedDescriptor);

    // Creating an item can add parameters to it: the perfectly generic item is an
    // object item, and objects that retain their placement parameters start with
    // an empty 'scriptStorage' entry so that they stack correctly.  Exact
    // comparisons therefore work on the parameters the created items carry.
    ItemDescriptor testItemExact = testItem->descriptor().singular();
    ItemDescriptor testItemParamsExact = testItemParams->descriptor().singular();
    EXPECT_EQ(testItemExact.parameters(), JsonObject({{"scriptStorage", JsonObject()}}));
    EXPECT_EQ(testItemParamsExact.parameters(),
              JsonObject({{"testParameter", "testValue"}, {"scriptStorage", JsonObject()}}));

    // Parsing formats are checked independently above; matching needs only one
    // representative of each distinct parameter set.
    enum class ParameterClass { Empty, Custom, Storage, CustomStorage };
    struct DescriptorCase {
        char const* label;
        ItemDescriptor descriptor;
        ParameterClass parameters;
    };
    struct ItemCase {
        char const* label;
        Item const* item;
        ParameterClass parameters;
    };
    DescriptorCase const descriptors[]{{"empty parameters", std::move(*plainDescriptor),
                                        ParameterClass::Empty},
                                       {"custom parameters", std::move(*parameterizedDescriptor),
                                        ParameterClass::Custom},
                                       {"scriptStorage", std::move(testItemExact),
                                        ParameterClass::Storage},
                                       {"custom parameters and scriptStorage",
                                        std::move(testItemParamsExact),
                                        ParameterClass::CustomStorage}};
    ItemCase const items[]{{"plain item with scriptStorage", testItem.get(),
                            ParameterClass::Storage},
                           {"custom item with scriptStorage", testItemParams.get(),
                            ParameterClass::CustomStorage}};

    for (bool exactMatch : {false, true}) {
        SCOPED_TRACE(exactMatch ? "exact matching" : "non-exact matching");
        for (auto const& left : descriptors) {
            SCOPED_TRACE(left.label);
            for (auto const& right : descriptors) {
                SCOPED_TRACE(right.label);
                EXPECT_EQ(left.descriptor.matches(right.descriptor, exactMatch),
                          !exactMatch || left.parameters == right.parameters);
            }
            for (auto const& item : items) {
                SCOPED_TRACE(item.label);
                bool expectedMatch = !exactMatch || left.parameters == item.parameters;
                EXPECT_EQ(left.descriptor.matches(*item.item, exactMatch), expectedMatch);
                EXPECT_EQ(item.item->matches(left.descriptor, exactMatch), expectedMatch);
            }
        }
        for (auto const& left : items) {
            SCOPED_TRACE(left.label);
            for (auto const& right : items) {
                SCOPED_TRACE(right.label);
                EXPECT_EQ(left.item->matches(*right.item, exactMatch),
                          !exactMatch || left.parameters == right.parameters);
            }
        }
    }
});

const GameTestRegistration ITEM_STACKING_PRESERVES_COUNTS_AND_NULL_SEMANTICS(
    "ItemTest", "ItemStackingPreservesCountsAndNullSemantics", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto targetResult =
            inventory_test_item(**database, "perfectlygenericitem", 4, JsonObject{{"maxStack", 5}});
        auto sourceResult =
            inventory_test_item(**database, "perfectlygenericitem", 3, JsonObject{{"maxStack", 5}});
        auto differentResult =
            inventory_test_item(**database, "perfectlygenericitem", 3,
                                JsonObject{{"maxStack", 5}, {"testParameter", "different"}});
        ASSERT_TRUE(targetResult);
        ASSERT_TRUE(sourceResult);
        ASSERT_TRUE(differentResult);
        auto target = std::move(*targetResult);
        auto source = std::move(*sourceResult);
        auto different = std::move(*differentResult);
        ASSERT_TRUE(target);
        ASSERT_TRUE(source);
        ASSERT_TRUE(different);
        ASSERT_EQ(target->max_stack(), 5u);

        EXPECT_FALSE(target->stackable_with(std::nullopt));
        EXPECT_EQ(target->could_stack(std::nullopt), 0u);
        EXPECT_FALSE(target->stack_with(std::nullopt));
        EXPECT_TRUE(Item::items_equal(std::nullopt, std::nullopt));
        EXPECT_FALSE(Item::items_equal(std::cref(*target), std::nullopt));
        EXPECT_FALSE(Item::items_equal(std::nullopt, std::cref(*target)));
        EXPECT_TRUE(Item::items_equal(std::cref(*target), std::cref(*source)));
        EXPECT_TRUE(target->matches(*different));
        EXPECT_FALSE(target->matches(*different, true));
        EXPECT_FALSE(target->stackable_with(std::cref(*different)));
        EXPECT_EQ(target->could_stack(std::cref(*different)), 0u);
        EXPECT_FALSE(target->stack_with(std::ref(*different)));
        EXPECT_EQ(different->count(), 3u);
        EXPECT_EQ(target->count(), 4u);

        EXPECT_EQ(target->could_stack(std::cref(*source)), 1u);
        EXPECT_TRUE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 5u);
        EXPECT_EQ(source->count(), 2u);
        EXPECT_EQ(target->could_stack(std::cref(*source)), 0u);
        EXPECT_FALSE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(source->count(), 2u);

        ASSERT_TRUE(target->consume(3));
        EXPECT_EQ(target->could_stack(std::cref(*source)), 2u);
        EXPECT_TRUE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 4u);
        EXPECT_TRUE(source->empty());
        EXPECT_FALSE(target->stack_with(std::ref(*source)));
        EXPECT_EQ(target->count(), 4u);

        // The source may alias the destination: consuming and adding must balance.
        target->set_count(2);
        EXPECT_TRUE(target->stack_with(std::ref(*target)));
        EXPECT_EQ(target->count(), 2u);
    });

const GameTestRegistration
    ITEM_TAKE_OVERFILL("ItemTest", "TakingOverfilledItemConservesCount", [](GameTest& fixture) {
        auto source = GenericItem::create(fixture.root(),
                                          JsonObject{{"itemName", "takeprobe"},
                                                     {"rarity", "common"},
                                                     {"maxStack", 5}},
                                          "/", JsonObject{{"marker", 17}});
        ASSERT_TRUE(source) << source.error().what();
        ASSERT_EQ((*source)->set_count(12, true), 0u);
        auto const original = (*source)->descriptor();

        auto zero = (*source)->take(0);
        ASSERT_TRUE(zero) << zero.error().what();
        EXPECT_FALSE(*zero);
        EXPECT_EQ((*source)->descriptor(), original);

        auto first = (*source)->take(8);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(*first);
        EXPECT_EQ((*first)->count(), 5u);
        EXPECT_EQ((*source)->count(), 7u);
        EXPECT_TRUE((*first)->matches(original, true));
        EXPECT_TRUE((*source)->matches(original, true));

        auto second = (*source)->take();
        ASSERT_TRUE(second) << second.error().what();
        ASSERT_TRUE(*second);
        EXPECT_EQ((*second)->count(), 5u);
        EXPECT_EQ((*source)->count(), 2u);

        auto last = (*source)->take();
        ASSERT_TRUE(last) << last.error().what();
        ASSERT_TRUE(*last);
        EXPECT_EQ((*last)->count(), 2u);
        EXPECT_TRUE((*source)->empty());
        EXPECT_EQ((*first)->count() + (*second)->count() + (*last)->count(), original.count());
    });

const GameTestRegistration ITEM_DROP_TAKE_OVERFILL(
    "ItemTest", "OverfilledDropStaysTakeableUntilDrained", [](GameTest& fixture) {
        for (bool takeBy : {false, true}) {
            auto item = GenericItem::create(fixture.root(),
                                            JsonObject{{"itemName", "dropprobe"},
                                                       {"rarity", "common"},
                                                       {"maxStack", 5}},
                                            "/", JsonObject{});
            if (!fixture.check(item && *item, "create pickup item"))
                return;
            auto drop = ItemDrop::create(fixture.root(), std::move(*item));
            if (!fixture.check(drop && *drop, "create overfilled drop"))
                return;
            auto source = (*drop)->item();
            if (!fixture.check(source->set_count(12, true) == 0, "seed overfilled drop"))
                return;

            auto take = [&] { return takeBy ? (*drop)->take_by(101) : (*drop)->take(); };
            std::uint64_t remaining = source->count();
            for (std::uint64_t expected : {5u, 5u, 2u}) {
                fixture.check((*drop)->can_take() == true,
                              "partially drained drop remains available");
                auto pickedUp = take();
                if (!fixture.check(pickedUp && *pickedUp && (*pickedUp)->count() == expected,
                                   "take one legal stack"))
                    return;
                remaining -= expected;
                fixture.check(source->count() == remaining, "pickup conserves remaining count");
                fixture.check((*drop)->persistent() == (!takeBy || remaining != 0),
                              "only an animated final pickup clears persistence");
            }
            fixture.check((*drop)->can_take() == false, "drained drop is unavailable");
            auto empty = take();
            fixture.check(empty && !*empty, "taking an empty drop transfers nothing");
        }
    });

const GameTestRegistration ITEM_DROP_MERGE(
    "ItemTest", "MergeTransfersOneWholeStackAcrossSeamAndReplicatesCount", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private drop root directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private drop root directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create drop fixture assets"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"([
    {"op":"replace","path":"/combineChance","value":2},
    {"op":"replace","path":"/combineRadius","value":12}
  ])"),
                                                 File::relative_to(overlay,
                                                                   "itemdrop.config.patch"))),
                           "fix merge chance and radius"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"(
    function freeze()
      itemDrop.setIntangibleTime(10)
    end
    function canTake()
      calls = (calls or 0) + 1
      if once and calls ~= 1 then return false end
      if reenter then
        if world.takeItemDrop(entity.id()) ~= nil or calls ~= 1 then return false end
      end
      if freezeTarget then world.callScriptedEntity(freezeTarget, "freeze") end
      if freezeSelf then freeze() end
      return true
    end
  )"),
                                                 File::relative_to(overlay,
                                                                   "drop-merge-probe.lua"))),
                           "write stateful pickup permission script"))
            return;

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "create private drop root"))
            return;
        auto database = (*root)->content().get<ItemDatabase>();
        auto storage = File::ephemeral_file((*root)->random());
        if (!fixture.check(database && storage, "open drop catalog and world storage"))
            return;
        auto created = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(bool(created), "create drop test world"))
            return;
        auto world = std::move(*created);
        auto close =
            make_scope_exit([&] { fixture.check(bool(world->close()), "close drop test world"); });
        world->set_spawning_enabled(false);
        if (!fixture.check(bool(world->generate_region(RectI(-32, 984, 32, 1112))),
                           "generate open seam region"))
            return;

        auto makeDrop = [&](Vec2F position, std::uint64_t count) -> std::shared_ptr<ItemDrop> {
            auto item =
                inventory_test_item(**database, "perfectlygenericitem", count,
                                    JsonObject{{"maxStack", 5},
                                               {"itemDrop",
                                                JsonObject{{"scripts",
                                                            JsonArray{"/drop-merge-probe.lua"}}}}});
            if (!fixture.check(item && *item && (*item)->count() == count,
                               "instantiate drop fixture stack"))
                return {};
            auto drop = ItemDrop::create(**root, std::move(*item));
            if (!fixture.check(drop && *drop, "create world drop"))
                return {};
            (*drop)->set_position(position);
            auto added = world->add_entity(*drop);
            if (!fixture.check(bool(added), added ? "add world drop" : added.error().what()))
                return {};
            return std::move(*drop);
        };
        auto script = [&](ItemDrop& drop, String const& code) {
            auto result = drop.eval_script(code);
            return fixture.check(result && *result && std::holds_alternative<bool>(**result) &&
                                     std::get<bool>(**result),
                                 result ? std::string_view(code.utf8()) : result.error().what());
        };
        float constexpr DT = 1.0f / 60.0f;

        auto receiver = makeDrop(Vec2F(2044, 1000), 2);
        auto near = makeDrop(Vec2F(5, 1000), 1);
        auto farther = makeDrop(Vec2F(7, 1000), 2);
        if (!receiver || !near || !farther)
            return;
        if (!script(*near, "once = true; reenter = true; return true") ||
            !script(*farther, "once = true; reenter = true; return true"))
            return;
        auto const mergeBounds = RectF::with_center(receiver->position(), Vec2F::filled(24));
        auto first = world->find_entity(mergeBounds, [&](std::shared_ptr<Entity> const& entity) {
            return entity == near || entity == farther;
        });
        if (!fixture.check(first && *first, "observe first candidate in wrapped spatial query"))
            return;
        auto& source = *first == near ? *near : *farther;
        auto& other = *first == near ? *farther : *near;
        auto const total = receiver->item()->count() + source.item()->count();
        float const centerX = *first == near ? 0.5f : 1.5f;

        auto store = receiver->net_store();
        auto baseline = receiver->write_net_state();
        if (!fixture.check(store && baseline, "write pre-merge receiver state"))
            return;
        auto replica = ItemDrop::create(**root, std::move(*store));
        if (!fixture.check(replica && *replica && (*replica)->init(*world, 100, EntityMode::Slave),
                           "initialize receiver replica"))
            return;
        auto uninit = make_scope_exit(
            [&] { fixture.check(bool((*replica)->uninit()), "uninitialize receiver replica"); });
        if (!fixture.check((*replica)->read_net_state(baseline->first) &&
                               (*replica)->update(DT, 0) && (*replica)->item()->count() == 2,
                           "read original replica count"))
            return;
        if (!fixture.check(bool(receiver->update(DT, 0)), "run one deterministic merge tick"))
            return;
        fixture.check(receiver->item()->count() == total && source.item()->empty() &&
                          !other.item()->empty(),
                      "first accepted candidate transfers completely; next candidate is untouched");
        fixture.check(source.should_destroy() == true, "drained source is ready for removal");
        fixture.check(std::abs(receiver->position()[0] - centerX) < 0.01f,
                      "receiver moves to wrapped midpoint");
        script(source, "return calls == 1");
        script(other, "return calls == nil");
        auto delta = receiver->write_net_state(baseline->second);
        fixture.check(delta && (*replica)->read_net_state(delta->first) &&
                          (*replica)->update(DT, 1) && (*replica)->item()->count() == total,
                      "receiver count replicates in the incremental state");

        auto full = makeDrop(Vec2F(2, 1040), 3);
        auto overfilled = makeDrop(Vec2F(8, 1040), 4);
        auto empty = makeDrop(Vec2F(4, 1040), 1);
        if (!full || !overfilled || !empty)
            return;
        auto const fullPosition = full->position();
        if (!fixture.check(overfilled->item()->set_count(12, true) == 0 &&
                               empty->item()->consume(1),
                           "seed overfilled and empty sources"))
            return;
        fixture.check(full->update(DT, 0) && full->item()->count() == 3 &&
                          overfilled->item()->count() == 12 && empty->item()->empty() &&
                          full->position() == fullPosition,
                      "zero or nonfitting transfer leaves counts and receiver position unchanged");

        auto frozen = makeDrop(Vec2F(2, 1080), 1);
        auto changingSource = makeDrop(Vec2F(8, 1080), 1);
        if (!frozen || !changingSource ||
            !script(*changingSource,
                    Star::format("freezeTarget = {}; return true", frozen->entity_id())))
            return;
        fixture.check(frozen->update(DT, 0) && !frozen->pickup_available() &&
                          frozen->item()->count() == 1 && changingSource->item()->count() == 1,
                      "source permission can revoke receiver eligibility before transfer");

        auto pickup = makeDrop(Vec2F(8, 1000), 1);
        auto blocked = makeDrop(Vec2F(8, 1003), 1);
        if (!pickup || !blocked || !script(*pickup, "once = true; reenter = true; return true") ||
            !script(*blocked, "freezeSelf = true; return true"))
            return;
        auto const clientId = MIN_CLIENT_CONNECTION_ID;
        auto added = world->add_client(clientId, SpawnTargetPosition(Vec2F(8, 1000)), true);
        if (!fixture.check(added && *added, "attach pickup requester"))
            return;
        auto handled =
            world->handle_incoming_packets(clientId,
                                           {std::make_shared<WorldStartAcknowledgePacket>(),
                                            std::make_shared<RequestDropPacket>(
                                                pickup->entity_id()),
                                            std::make_shared<RequestDropPacket>(
                                                blocked->entity_id())});
        if (!fixture.check(bool(handled), "process both pickup requests"))
            return;
        auto packets = world->get_outgoing_packets(clientId);
        fixture
            .check(packets &&
                       std::ranges::count_if(*packets,
                                             [](std::shared_ptr<Packet> const& packet) {
                                                 auto payout = as<GiveItemPacket>(packet);
                                                 return payout && payout->item.count() == 1;
                                             }) == 1 &&
                       pickup->item()->empty() && blocked->item()->count() == 1 &&
                       !blocked->pickup_available(),
                   "one authorized take pays out; script-induced intangibility blocks the other");
        script(*pickup, "return calls == 1");
        script(*blocked, "return calls == 1");
    });

const GameTestRegistration ITEM_BASE_TAGS(
    "ItemTest", "TagsReadBaseConfigAndValidateTheEntireArray", [](GameTest& fixture) {
        Json const config = JsonObject{{"itemName", "tagprobe"}, {"rarity", "common"}};
        Json const parameters = JsonObject{{"itemTags", JsonArray{"instance"}}};
        auto validConfig = config.set("itemTags", JsonArray{"base", "base", "other"});
        ASSERT_TRUE(validConfig) << validConfig.error().what();
        auto valid = GenericItem::create(fixture.root(), *validConfig, "/", parameters);
        ASSERT_TRUE(valid) << valid.error().what();
        EXPECT_EQ((*valid)->has_item_tag("base"), true);
        EXPECT_EQ((*valid)->has_item_tag("other"), true);
        EXPECT_EQ((*valid)->has_item_tag("instance"), false);
        auto tags = (*valid)->item_tags();
        ASSERT_TRUE(tags) << tags.error().what();
        EXPECT_EQ(tags->size(), 2u);
        EXPECT_TRUE(tags->contains("base"));
        EXPECT_TRUE(tags->contains("other"));

        auto absent = GenericItem::create(fixture.root(), config, "/", parameters);
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_EQ((*absent)->has_item_tag("instance"), false);

        auto malformedConfig = config.set("itemTags", JsonArray{"base", Json(17)});
        ASSERT_TRUE(malformedConfig) << malformedConfig.error().what();
        auto malformed = GenericItem::create(fixture.root(), *malformedConfig, "/", parameters);
        ASSERT_TRUE(malformed) << malformed.error().what();
        auto hasTag = (*malformed)->has_item_tag("base");
        auto malformedTags = (*malformed)->item_tags();
        ASSERT_FALSE(hasTag);
        ASSERT_FALSE(malformedTags);
        EXPECT_TRUE(hasTag.error().is<JsonException>());
        EXPECT_TRUE(malformedTags.error().is<JsonException>());
    });

const GameTestRegistration ITEM_PARAMETER_UPDATES(
    "ItemTest", "InstanceValueUpdatesPreserveMissingNullAndObjectMerge", [](GameTest& fixture) {
        MutableItem item(fixture.root());
        Json const base = JsonObject{{"baseOnly", 1}, {"shared", 2}};
        Json const instance = JsonObject{{"shared", 3}, {"instanceOnly", 4}};
        Json const merged = JsonObject{{"baseOnly", 1}, {"shared", 3}, {"instanceOnly", 4}};
        Json const config =
            JsonObject{{"itemName", "parameterprobe"}, {"rarity", "common"}, {"probe", base}};
        ASSERT_TRUE(item.initialize(config, "/"));

        auto const initialStorage = item.parameters().object_ptr();
        ASSERT_TRUE(initialStorage);
        ASSERT_TRUE(item.set_instance_value("probe", Json()));
        EXPECT_EQ(item.parameters().object_ptr(), *initialStorage);
        EXPECT_EQ(item.parameters().contains("probe"), false);
        EXPECT_EQ(item.instance_value("probe"), base);

        ASSERT_TRUE(item.set_instance_value("probe", instance));
        auto const saved = item.descriptor();
        EXPECT_EQ(saved.parameters().get("probe"), instance);
        EXPECT_EQ(item.instance_value("probe"), merged);
        auto const savedStorage = saved.parameters().object_ptr();
        ASSERT_TRUE(savedStorage);
        ASSERT_TRUE(item.set_instance_value("probe", instance));
        EXPECT_EQ(item.parameters().object_ptr(), *savedStorage);
        EXPECT_EQ(item.descriptor(), saved);

        ASSERT_TRUE(item.set_instance_value("probe", Json()));
        EXPECT_EQ(item.parameters().contains("probe"), true);
        EXPECT_EQ(item.parameters().get("probe"), Json());
        EXPECT_EQ(item.instance_value("probe"), base);
        EXPECT_EQ(item.config(), config);
    });

const GameTestRegistration ITEM_ICON_NORMALIZATION(
    "ItemTest", "AuthoredAndUpdatedIconsShareNormalization", [](GameTest& fixture) {
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata) << metadata.error().what();
        Json const layer =
            JsonObject{{"poly", JsonArray{JsonArray{0, 0}, JsonArray{32, 0}, JsonArray{0, 24}}},
                       {"position", JsonArray{9, -13}}};
        Json const config = JsonObject{{"itemName", "iconprobe"},
                                       {"rarity", "common"},
                                       {"inventoryIcon", JsonArray{layer}},
                                       {"secondaryIcon", JsonArray{layer}}};
        MutableItem item(fixture.root());
        ASSERT_TRUE(item.initialize(config, "/"));
        auto authored = item.icon_drawables();
        ASSERT_TRUE(authored);
        ASSERT_EQ(authored->size(), 1u);
        auto secondary = item.secondary_drawables();
        ASSERT_TRUE(secondary);
        ASSERT_TRUE(*secondary);
        EXPECT_EQ(**secondary, *authored);
        auto bounds = Drawable::bound_box_all(**metadata, *authored, true);
        ASSERT_TRUE(bounds) << bounds.error().what();
        EXPECT_NEAR(bounds->center()[0], 0.0f, 0.0001f);
        EXPECT_NEAR(bounds->center()[1], 0.0f, 0.0001f);
        EXPECT_NEAR(std::max(bounds->width(), bounds->height()), 16.0f, 0.0001f);

        auto raw = Drawable::create(**metadata, layer);
        ASSERT_TRUE(raw) << raw.error().what();
        ASSERT_TRUE(item.set_icon_drawables({*raw}));
        EXPECT_EQ(item.icon_drawables(), *authored);
        ASSERT_TRUE(item.set_secondary_icon_drawables(List<Drawable>{*raw}));
        auto updatedSecondary = item.secondary_drawables();
        ASSERT_TRUE(updatedSecondary);
        ASSERT_TRUE(*updatedSecondary);
        EXPECT_EQ(**updatedSecondary, *authored);
        ASSERT_TRUE(item.set_secondary_icon_drawables(List<Drawable>{}));
        EXPECT_TRUE(item.has_secondary_drawables());
        secondary = item.secondary_drawables();
        ASSERT_TRUE(secondary);
        ASSERT_TRUE(*secondary);
        EXPECT_TRUE((*secondary)->empty());
        EXPECT_TRUE(item.display_icon(true).layers.empty());
        ASSERT_TRUE(item.set_secondary_icon_drawables(std::nullopt));
        EXPECT_FALSE(item.has_secondary_drawables());
        EXPECT_TRUE(std::ranges::equal(item.display_icon(true).layers, *authored));
    });

const GameTestRegistration BAG_STACK_QUERIES_AND_TRANSFERS_PRESERVE_BEHAVIOR(
    "ItemTest", "BagStackQueriesAndTransfersPreserveBehavior", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto targetResult =
            inventory_test_item(**database, "perfectlygenericitem", 4, JsonObject{{"maxStack", 5}});
        auto blockerResult =
            inventory_test_item(**database, "perfectlygenericitem", 5,
                                JsonObject{{"maxStack", 5}, {"testParameter", "different"}});
        auto sourceResult =
            inventory_test_item(**database, "perfectlygenericitem", 3, JsonObject{{"maxStack", 5}});
        ASSERT_TRUE(targetResult);
        ASSERT_TRUE(blockerResult);
        ASSERT_TRUE(sourceResult);
        auto target = std::move(*targetResult);
        auto blocker = std::move(*blockerResult);
        auto source = std::move(*sourceResult);
        ASSERT_TRUE(target);
        ASSERT_TRUE(blocker);
        ASSERT_TRUE(source);
        ItemBag bag(fixture.root(), 2);
        ASSERT_TRUE(bag.set_item(0, target));
        ASSERT_TRUE(bag.set_item(1, blocker));

        EXPECT_EQ(bag.items_can_fit(std::nullopt), 0u);
        EXPECT_EQ(bag.items_can_stack(std::nullopt), 0u);
        auto nullFit = bag.items_fit_where(std::nullopt);
        EXPECT_EQ(nullFit.leftover, 0u);
        EXPECT_TRUE(nullFit.slots.empty());
        auto fit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(fit.leftover, 2u);
        EXPECT_EQ(fit.slots, List<std::size_t>({0}));
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 1u);
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 1u);
        auto limitedFit = bag.items_fit_where(std::cref(*source), 2);
        EXPECT_EQ(limitedFit.leftover, 1u);
        EXPECT_EQ(limitedFit.slots, List<std::size_t>({0}));
        auto zeroFit = bag.items_fit_where(std::cref(*source), 0);
        EXPECT_EQ(zeroFit.leftover, 0u);
        EXPECT_TRUE(zeroFit.slots.empty());
        EXPECT_EQ(target->count(), 4u);
        EXPECT_EQ(source->count(), 3u);
        EXPECT_EQ(blocker->count(), 5u);

        auto stacked = bag.stack_items(source);
        ASSERT_TRUE(stacked);
        EXPECT_EQ(*stacked, source);
        EXPECT_EQ(source->count(), 2u);
        EXPECT_EQ(target->count(), 5u);
        auto put = bag.put_items(0, source);
        ASSERT_TRUE(put);
        EXPECT_EQ(*put, source);
        EXPECT_EQ(source->count(), 2u);
        auto swapped = bag.swap_items(0, source);
        ASSERT_TRUE(swapped);
        EXPECT_EQ(*swapped, target);
        auto current = std::as_const(bag).at(0);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, source);
        auto removed = bag.swap_items(0, {});
        ASSERT_TRUE(removed);
        EXPECT_EQ(*removed, source);
        auto added = bag.add_items(target);
        ASSERT_TRUE(added);
        EXPECT_FALSE(*added);
        current = std::as_const(bag).at(0);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, target);

        // An externally exhausted stack is an empty slot, without query-time release.
        ASSERT_TRUE(blocker->consume(5));
        fit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({1}));
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 2u);
        // A retained empty stack contributes capacity to the existing stacking query.
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 2u);
        blocker->set_count(1);
        current = std::as_const(bag).at(1);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, blocker);
        blocker->set_count(0);
        added = bag.add_items(source);
        ASSERT_TRUE(added);
        EXPECT_FALSE(*added);
        current = std::as_const(bag).at(1);
        ASSERT_TRUE(current);
        EXPECT_EQ(*current, source);
        source->set_count(0);
        EXPECT_EQ(bag.items_can_fit(std::cref(*source)), 0u);
        EXPECT_EQ(bag.items_can_stack(std::cref(*source)), 0u);
        auto emptyFit = bag.items_fit_where(std::cref(*source));
        EXPECT_EQ(emptyFit.leftover, 0u);
        EXPECT_TRUE(emptyFit.slots.empty());
    });

const GameTestRegistration CONSTRUCT_ITEMS("ItemTest", "ConstructItems", [](GameTest& fixture) {
    auto itemDatabase = fixture.root().content().get<ItemDatabase>();
    ASSERT_TRUE(itemDatabase);
    for (auto const& itemName : (*itemDatabase)->all_items()) {
        auto item = inventory_test_item(**itemDatabase, itemName);
        ASSERT_TRUE(item);
    }
});

const GameTestRegistration
    BAG_WIRE_SNAPSHOT("ItemTest", "BagWireSnapshotCommitsOnlyCompletePrefix",
                      [](GameTest& fixture) {
                          auto database = fixture.root().content().get<ItemDatabase>();
                          ASSERT_TRUE(database);
                          auto item = inventory_test_item(**database, "perfectlygenericitem", 3);
                          ASSERT_TRUE(item && *item);
                          ItemBag source(fixture.root(), 512);
                          ASSERT_TRUE(source.set_item(1, *item));
                          DataStreamBuffer wire;
                          ASSERT_TRUE(source.write(wire));
                          ItemBag destination(fixture.root(), 1);
                          ASSERT_TRUE(destination.set_item(0, *item));
                          for (std::size_t n = 0; n < wire.span().size(); ++n) {
                              DataStreamReader reader(wire.span().first(n));
                              EXPECT_FALSE(destination.read(reader));
                              ASSERT_EQ(destination.size(), 1u);
                              EXPECT_EQ(std::as_const(destination).at(0), *item);
                          }
                          DataStreamBuffer invalid;
                          ASSERT_TRUE(invalid.write_vlq_u(1));
                          ASSERT_TRUE(invalid.write_vlq_u(2));
                          DataStreamReader bad(invalid.span());
                          EXPECT_FALSE(destination.read(bad));
                          EXPECT_EQ(std::as_const(destination).at(0), *item);
                          DataStreamReader complete(wire.span());
                          ASSERT_TRUE(destination.read(complete));
                          EXPECT_EQ(destination.size(), 512u);
                          auto original = source.to_json();
                          ASSERT_TRUE(original);
                          EXPECT_EQ(destination.to_json(), *original);
                      });

const GameTestRegistration CONST_BAG_OBSERVES_EMPTY_STACKS_WITHOUT_RELEASING_THEM(
    "ItemTest", "ConstBagObservesEmptyStacksWithoutReleasingThem", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto makeEmptyBag = [&]() -> std::expected<ItemBag, StarException> {
            ItemBag bag(fixture.root(), 2);
            for (std::size_t slot = 0; slot != 2; ++slot) {
                auto item = inventory_test_item(**itemDatabase, "perfectlygenericitem");
                if (!item)
                    return std::unexpected(std::move(item.error()));
                auto set = bag.set_item(slot, std::move(*item));
                if (!set)
                    return std::unexpected(std::move(set.error()));
            }
            return bag;
        };

        auto indexedResult = makeEmptyBag();
        ASSERT_TRUE(indexedResult);
        ItemBag const indexedBag = std::move(*indexedResult);
        auto firstResult = indexedBag.at(0);
        ASSERT_TRUE(firstResult);
        auto first = std::move(*firstResult);
        ASSERT_TRUE(first);
        auto secondResult = indexedBag.at(1);
        ASSERT_TRUE(secondResult);
        auto second = std::move(*secondResult);
        ASSERT_TRUE(second);
        first->set_count(0);
        second->set_count(0);
        auto firstOwners = first.use_count();
        EXPECT_EQ(indexedBag.at(0), nullptr);
        EXPECT_EQ(first.use_count(), firstOwners);
        first->set_count(1);
        EXPECT_EQ(indexedBag.at(0), first);
        first->set_count(0);
        EXPECT_EQ(indexedBag.size(), 2u);
        EXPECT_TRUE(indexedBag.cleanup());
        EXPECT_EQ(indexedBag.at(1), nullptr);
        EXPECT_FALSE(indexedBag.cleanup());

        auto listedResult = makeEmptyBag();
        ASSERT_TRUE(listedResult);
        ItemBag const listedBag = std::move(*listedResult);
        auto emptyResult = listedBag.at(0);
        ASSERT_TRUE(emptyResult);
        auto emptyItem = std::move(*emptyResult);
        ASSERT_TRUE(emptyItem);
        auto liveResult = listedBag.at(1);
        ASSERT_TRUE(liveResult);
        auto liveItem = std::move(*liveResult);
        ASSERT_TRUE(liveItem);
        emptyItem->set_count(0);
        auto const& slots = listedBag.items();
        ASSERT_EQ(slots.size(), 2u);
        EXPECT_FALSE(slots[0]);
        EXPECT_EQ(slots[1], liveItem);
        EXPECT_FALSE(listedBag.cleanup());
    });

const GameTestRegistration BAG_PLACEMENT_SKIPS_OVERFILLED_TARGETS(
    "ItemTest", "BagPlacementSkipsOverfilledTargets", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto makeStack = [&](std::uint64_t count) {
            return inventory_test_item(**database, "perfectlygenericitem", count,
                                       JsonObject{{"maxStack", 5}});
        };
        auto overfilled = makeStack(1);
        auto firstTarget = makeStack(3);
        auto secondTarget = makeStack(3);
        auto source = makeStack(3);
        auto remainder = makeStack(1);
        ASSERT_TRUE(overfilled && *overfilled);
        ASSERT_TRUE(firstTarget && *firstTarget);
        ASSERT_TRUE(secondTarget && *secondTarget);
        ASSERT_TRUE(source && *source);
        ASSERT_TRUE(remainder && *remainder);
        ASSERT_EQ((*overfilled)->set_count(12, true), 0u);

        ItemBag bag(fixture.root(), 5);
        ASSERT_TRUE(bag.set_item(0, *overfilled));
        ASSERT_TRUE(bag.set_item(2, *firstTarget));
        ASSERT_TRUE(bag.set_item(4, *secondTarget));
        auto fit = bag.items_fit_where(std::cref(**source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2, 4}));
        fit = bag.items_fit_where(std::cref(**source), 1);
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2}));
        EXPECT_EQ(bag.items_can_fit(std::cref(**source)), 3u);
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)),
                  3u);  // room is 2 + 2, but only 3 can transfer
        ASSERT_EQ(bag.stack_items(*source), nullptr);
        EXPECT_TRUE((*source)->empty());
        EXPECT_EQ((*firstTarget)->count(), 5u);
        EXPECT_EQ((*secondTarget)->count(), 4u);
        EXPECT_EQ(std::as_const(bag).at(1), nullptr);

        ASSERT_EQ((*secondTarget)->set_count(5), 0u);
        fit = bag.items_fit_where(std::cref(**remainder));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({1}));
        EXPECT_EQ(bag.items_can_stack(std::cref(**remainder)), 0u);
        ASSERT_EQ(bag.add_items(*remainder), nullptr);
        EXPECT_EQ(std::as_const(bag).at(1), *remainder);
        EXPECT_EQ((*overfilled)->count(), 12u);
    });

const GameTestRegistration BAG_PLACEMENT_DISTINGUISHES_RETAINED_ZERO(
    "ItemTest", "BagPlacementDistinguishesRetainedZero", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        Json const parameters = JsonObject{{"maxStack", 5}};
        auto target = inventory_test_item(**database, "perfectlygenericitem", 4, parameters);
        auto retained = inventory_test_item(**database, "perfectlygenericitem", 1);
        auto source = inventory_test_item(**database, "perfectlygenericitem", 3, parameters);
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1);
        ASSERT_TRUE(target && *target);
        ASSERT_TRUE(retained && *retained);
        ASSERT_TRUE(source && *source);
        ASSERT_TRUE(blocker && *blocker);

        ItemBag bag(fixture.root(), 3);
        ASSERT_TRUE(bag.set_item(1, *retained));
        ASSERT_TRUE(bag.set_item(2, *target));
        (*retained)->set_count(0);
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)), 1u);
        EXPECT_EQ(bag.items_fit_where(std::cref(**source)).slots, List<std::size_t>({2, 0}));
        ASSERT_TRUE(bag.set_item(0, *blocker));
        auto fit = bag.items_fit_where(std::cref(**source));
        EXPECT_EQ(fit.leftover, 0u);
        EXPECT_EQ(fit.slots, List<std::size_t>({2, 1}));
        EXPECT_EQ(bag.items_can_stack(std::cref(**source)), 3u);
        EXPECT_EQ(bag.stack_items(*source), *source);
        EXPECT_EQ((*source)->count(), 2u);
        EXPECT_EQ((*target)->count(), 5u);
        EXPECT_EQ(std::as_const(bag).at(1), nullptr);
        ASSERT_EQ((*retained)->set_count(1), 0u);
        EXPECT_EQ(std::as_const(bag).at(1), *retained);
        (*retained)->set_count(0);
        ASSERT_EQ((*target)->set_count(4), 0u);
        ASSERT_EQ(bag.add_items(*source), nullptr);
        EXPECT_EQ(std::as_const(bag).at(1), *source);
        EXPECT_EQ((*source)->count(), 1u);
        EXPECT_EQ((*target)->count(), 5u);
    });

const GameTestRegistration BAG_CONDENSE_PREFERS_HIGH_TARGETS_AND_LOW_DONORS(
    "ItemTest", "BagCondensePrefersHighTargetsAndLowDonors", [](GameTest& fixture) {
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        ItemBag bag(fixture.root(), 8);
        std::array<std::shared_ptr<Item>, 8> slots;
        constexpr std::array COUNTS{1u, 2u, 4u, 0u, 4u, 4u, 1u, 1u};
        for (std::size_t i = 0; i < COUNTS.size(); ++i) {
            if (COUNTS[i] == 0)
                continue;
            auto parameters = i == 1 ? JsonObject{{"maxStack", 5}, {"testParameter", "different"}}
                                     : JsonObject{{"maxStack", 5}};
            auto item = inventory_test_item(**database, "perfectlygenericitem", COUNTS[i],
                                            std::move(parameters));
            ASSERT_TRUE(item && *item);
            slots[i] = std::move(*item);
            ASSERT_TRUE(bag.set_item(i, slots[i]));
        }
        slots[6]->set_count(0);
        ASSERT_EQ(slots[7]->set_count(12, true), 0u);

        ASSERT_TRUE(bag.condense_stacks());
        EXPECT_FALSE(
            bag.cleanup());  // both previously empty and newly depleted stacks were released
        constexpr std::array CONDENSED{0u, 2u, 3u, 0u, 5u, 5u, 0u, 12u};
        for (std::size_t i = 0; i < CONDENSED.size(); ++i) {
            SCOPED_TRACE(i);
            EXPECT_EQ(std::as_const(bag).at(i), CONDENSED[i] ? slots[i] : nullptr);
            if (slots[i])
                EXPECT_EQ(slots[i]->count(), CONDENSED[i]);
        }
    });

namespace {

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
inventory_test_head_armor(Root& root) {
    auto itemDatabase = root.content().get<ItemDatabase>();
    if (!itemDatabase)
        return std::unexpected(std::move(itemDatabase.error()));
    for (auto const& name : (*itemDatabase)->all_items()) {
        auto type = (*itemDatabase)->item_type(name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type == ItemType::HeadArmor)
            return inventory_test_item(**itemDatabase, name);
    }
    return std::unexpected(ItemException("Inventory tests require a head armor item"));
}

[[nodiscard]] std::expected<BagSlot, StarException>
inventory_test_bag_slot(Root& root, PlayerInventory const& inventory,
                        std::shared_ptr<Item> const& item) {
    // The perfectly generic item is an ObjectItem, not a main-bag generic item.
    // Use the real configured filters rather than forcing it into a fixed bag.
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config:inventory");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto bags = config->get("itemBags");
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    auto object = bags->to_object();
    if (!object)
        return std::unexpected(std::move(object.error()));
    for (auto const& name : object->keys()) {
        auto bag = inventory.bag_contents(name);
        if (bag && bag->size() != 0) {
            auto allowed = inventory.item_allowed_in_bag(item, name);
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            if (*allowed)
                return BagSlot(name, 0);
        }
    }
    return std::unexpected(
        ItemException("Inventory tests require a bag accepting the fixture item"));
}

auto pickup_inventory(Root& root, std::size_t aSize, std::size_t bSize) {
    Json config =
        JsonObject{{"customBarGroups", 1},
                   {"customBarIndexes", 2},
                   {"itemBags", JsonObject{{"a", JsonObject{{"size", aSize}, {"priority", 1}}},
                                           {"b", JsonObject{{"size", bSize}, {"priority", 0}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(config), Json(JsonObject{}));
}

}  // namespace

const GameTestRegistration INVENTORY_FULL_BAGS_ACCEPT_SWAP_MATERIAL(
    "ItemTest", "PickupAcceptsHeldSwapMaterialWithFullBags", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        auto assets = root.assets();
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(factory && assets && database, "load player and inventory resources"))
            return;
        auto directory = File::temporary_directory(root.random());
        if (!fixture.check(bool(directory), "create isolated statistics directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove pickup statistics"); });
        auto statistics = Statistics::create(root, *directory);
        auto player = (*factory)->create();
        if (!fixture.check(player && statistics, "create pickup player and statistics"))
            return;
        (*player)->set_statistics(*statistics);
        if (!fixture.check(bool((*player)->finalize_creation()), "finalize pickup player"))
            return;
        auto inventory = (*player)->inventory();
        auto bags =
            (*assets)->json("/player.config:inventory.itemBags").and_then([](Json const& config) {
                return config.iterate_object();
            });
        if (!fixture.check(bool(bags), "read configured player bags"))
            return;

        Json const filters = JsonObject{{"default", JsonObject{}}};
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1,
                                           JsonObject{{"inventoryFilters", filters}});
        Json const parameters = JsonObject{{"maxStack", 5}, {"inventoryFilters", filters}};
        auto held = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto incoming = inventory_test_item(**database, "dirtmaterial", 4, parameters);
        if (!fixture.check(blocker && *blocker && held && *held && incoming && *incoming,
                           "create pickup stacks"))
            return;
        for (auto const& [name, config] : *bags) {
            auto bag = inventory->bag_contents(name);
            if (!fixture.check(bool(bag), "find configured bag"))
                return;
            for (std::size_t i = 0; i < bag->size(); ++i) {
                if (!fixture.check(inventory->set_item(BagSlot{name, static_cast<std::uint8_t>(i)},
                                                       *blocker) == true,
                                   "fill every bag slot"))
                    return;
            }
        }
        if (!fixture.check(inventory->set_item(SwapSlot(), *held) == true,
                           "hold material in the swap slot"))
            return;
        fixture.check((*player)->items_can_hold(*incoming) == 2u && (*held)->count() == 3 &&
                          (*incoming)->count() == 4,
                      "forecast counts the held room without mutating either stack");
        auto leftover = (*player)->pickup_items(*incoming, true);
        fixture.check(leftover == *incoming && (*incoming)->count() == 2 && (*held)->count() == 5,
                      "real pickup adds exactly the forecast amount to the held stack");
    });

const GameTestRegistration INVENTORY_PICKUP_ALIASED_BAG_MATERIAL(
    "ItemTest", "InventoryPickupCountsAliasedMaterialStacksOnce", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 2, 2);
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(inventory && database, "create two bags"))
            return;
        Json const parameters =
            JsonObject{{"maxStack", 5},
                       {"inventoryFilters", JsonObject{{"default", JsonObject{}}}}};
        auto held = inventory_test_item(**database, "dirtmaterial", 4, parameters);
        auto other = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto incoming = inventory_test_item(**database, "dirtmaterial", 5, parameters);
        if (!fixture.check(held && *held && other && *other && incoming && *incoming,
                           "create matching material stacks"))
            return;
        auto& view = **inventory;
        BagSlot const primary{"a", 0};
        if (!fixture
                 .check(view.set_item(primary, *held) == true &&
                            view.set_item(BagSlot{"b", 0}, *held) == true &&
                            view.set_item(BagSlot{"a", 1}, *other) == true &&
                            view.set_item(BagSlot{"b", 1}, *other) == true &&
                            view.set_custom_bar_primary_slot(0, primary) &&
                            view.select_action_bar_location(CustomBarIndex{0}),
                        "alias both material targets across full bags and hold the first target"))
            return;
        fixture.check(view.items_can_fit(*incoming) == 3u && (*incoming)->count() == 5 &&
                          (*held)->count() == 4 && (*other)->count() == 3,
                      "count the held stack and the other bag stack once each");
        fixture.check(view.add_items(*incoming) == *incoming && (*incoming)->count() == 2 &&
                          (*held)->count() == 5 && (*other)->count() == 5,
                      "actual transfer agrees with the alias-aware forecast");

        (*held)->set_count(4);
        fixture.check(view.items_can_fit(*held) == 0u && view.add_items(*held) == *held &&
                          (*held)->count() == 4,
                      "the source itself is not an eligible destination");
        (*other)->set_count(3);
        fixture.check(view.items_can_fit(*held) == 2u && view.add_items(*held) == *held &&
                          (*held)->count() == 2 && (*other)->count() == 5,
                      "aliasing the source still permits transfers into other stacks");

        view.set_essential_item(EssentialItem::WireTool, *held);
        if (!fixture.check(bool(view.select_action_bar_location(EssentialItem::WireTool)),
                           "hold an essential item sharing the bag stack"))
            return;
        (*held)->set_count(0);
        (*incoming)->set_count(6, true);
        fixture.check(view.items_can_fit(*incoming) == 5u &&
                          view.add_items(*incoming) == *incoming && (*held)->count() == 5 &&
                          (*incoming)->count() == 1,
                      "a retained vacancy filled through its held alias is no longer vacant");
    });

const GameTestRegistration INVENTORY_BAG_INSERTION_LINKS_ONLY_VACANCIES(
    "ItemTest", "InventoryPickupLinksOnlyNewlyOccupiedSlot", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 2, 1);
        auto database = root.content().get<ItemDatabase>();
        auto configuration = root.configuration();
        if (!fixture.check(inventory && database && configuration, "load inventory resources"))
            return;
        String const setting = "inventory.pickupToActionBar";
        auto previous = (*configuration)->get_path(setting);
        if (!fixture.check(previous && (*configuration)->set_path(setting, true),
                           "enable pickup auto-link"))
            return;
        auto restore = make_scope_exit([&] {
            fixture.check(bool((*configuration)->set_path(setting, *previous)),
                          "restore pickup auto-link");
        });
        Json const parameters =
            JsonObject{{"maxStack", 5},
                       {"inventoryFilters",
                        JsonObject{{"default", JsonObject{}},
                                   {"b",
                                    JsonObject{{"categoryWhitelist", "invalid later filter"}}}}}};
        auto target = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        auto first = inventory_test_item(**database, "dirtmaterial", 1, parameters);
        auto next = inventory_test_item(**database, "dirtmaterial", 3, parameters);
        if (!fixture.check(target && *target && first && *first && next && *next,
                           "create pickup material"))
            return;
        auto& view = **inventory;
        BagSlot const vacant{"a", 0};
        BagSlot const occupied{"a", 1};
        if (!fixture.check(view.set_item(occupied, *target) == true,
                           "place stack after the first vacancy"))
            return;
        auto linkedTo = [&](std::optional<InventorySlot> const& slot) {
            auto link = view.custom_bar_primary_slot(0);
            return link && *link == slot;
        };
        fixture.check(view.items_can_fit(*first) == 1u && view.add_to_bags(*first) == nullptr &&
                          (*target)->count() == 4 && linkedTo({}),
                      "stack-only insertion does not auto-link or evaluate a later bag");
        fixture.check(view.items_can_fit(*next) == 3u && view.add_to_bags(*next) == nullptr &&
                          (*target)->count() == 5 && (*next)->count() == 2 &&
                          view.items_at(vacant) == *next && linkedTo(vacant),
                      "stack first, then occupy and auto-link the first vacancy");
        fixture.check(view.items_at(BagSlot{"b", 0}) == nullptr,
                      "placement follows bag map order, not priority");
    });

const GameTestRegistration INVENTORY_FILTER_LIVE_OVERRIDES(
    "ItemTest", "InventoryFiltersUseLiveOverridesAndOrderedValidation", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 1, 1);
        auto item = std::make_shared<MutableItem>(root);
        Json config =
            JsonObject{{"itemName", "dirtmaterial"},
                       {"category", "testCategory"},
                       {"rarity", "common"},
                       {"inventoryFilters",
                        JsonObject{{"default", JsonObject{{"typeWhitelist", JsonArray{}}}}}}};
        if (!fixture.check(inventory && item->initialize(std::move(config), "/"),
                           "create a live filter fixture"))
            return;
        auto& view = **inventory;
        auto changeFilter = [&](Json filter) {
            return fixture.check(bool(item->set_instance_value("inventoryFilters",
                                                               JsonObject{
                                                                   {"a", std::move(filter)}})),
                                 "replace the live named filter");
        };
        fixture.check(view.item_allowed_in_bag(item, "a") == false,
                      "fall back to the item's configured default filter");
        if (!changeFilter(JsonObject{{"categoryWhitelist", JsonArray{"testCategory"}}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == true &&
                          view.item_allowed_in_bag(item, "b") == false,
                      "the live named filter overrides the default only for its bag");
        if (!changeFilter(
                JsonObject{{"typeWhitelist", JsonArray{}}, {"tagWhitelist", "malformed"}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == false,
                      "earlier denial short-circuits a malformed later rule");
        if (!changeFilter(JsonObject{{"tagWhitelist", JsonArray{"unknown", 5}},
                                     {"categoryWhitelist", JsonArray{}}}))
            return;
        fixture.check(!view.item_allowed_in_bag(item, "a"),
                      "validate tag entries before later categories");
        if (!changeFilter(JsonObject{{"categoryWhitelist", JsonArray{"testCategory", 5}}}))
            return;
        fixture.check(!view.item_allowed_in_bag(item, "a"),
                      "validate category entries after an earlier match within the list");
        if (!changeFilter(JsonObject{{"categoryWhitelist", Json()}}))
            return;
        fixture.check(view.item_allowed_in_bag(item, "a") == true,
                      "a null category rule is absent");
    });

const GameTestRegistration INVENTORY_CLEAR_SWAP_VALIDATES_RETURN_FILTER(
    "ItemTest", "InventoryClearSwapHonorsRememberedBagFilter", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = pickup_inventory(root, 1, 1);
        auto item = std::make_shared<MutableItem>(root);
        Json const denied = JsonObject{{"a", JsonObject{{"typeWhitelist", JsonArray{}}}},
                                       {"default", JsonObject{}}};
        Json config = JsonObject{{"itemName", "dirtmaterial"},
                                 {"rarity", "common"},
                                 {"inventoryFilters", denied}};
        if (!fixture.check(inventory && item->initialize(std::move(config), "/"),
                           "create the swap fixture"))
            return;
        item->set_count(3);
        auto& view = **inventory;
        BagSlot const rejected{"a", 0};
        BagSlot const accepted{"b", 0};
        if (!fixture.check(view.set_item(SwapSlot(), item) == true &&
                               view.set_custom_bar_primary_slot(0, SwapSlot()) &&
                               view.shift_swap(rejected) && view.items_at(rejected) == nullptr,
                           "remember a rejected swap destination"))
            return;
        Json malformed = JsonObject{{"a", JsonObject{{"typeWhitelist", "invalid"}}}};
        if (!fixture.check(bool(item->set_instance_value("inventoryFilters", malformed)),
                           "malform the remembered bag filter"))
            return;
        fixture.check(!view.clear_swap() && view.swap_slot_item() == item &&
                          view.items_at(accepted) == nullptr,
                      "propagate a malformed remembered filter without inserting anywhere");
        if (!fixture.check(item->set_instance_value("inventoryFilters", denied) &&
                               view.shift_swap(rejected),
                           "remember the rejected slot again after restoring its filter"))
            return;
        if (!fixture.check(view.clear_swap() == true, "clear into the first allowed bag instead"))
            return;
        auto stored = view.items_at(accepted);
        auto link = view.custom_bar_primary_slot(0);
        fixture.check(view.items_at(rejected) == nullptr && stored && *stored &&
                          (*stored)->count() == 3 && !view.swap_slot_item() && link &&
                          *link == InventorySlot(accepted),
                      "rejected slot stays empty and the action-bar link follows the moved stack");
    });

const GameTestRegistration FILTERED_LUA_CONSUMPTION(
    "ItemTest", "FilteredLuaConsumptionTargetsLiveStacks", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), "create player"))
            return;
        auto inventory = (*player)->inventory();

        auto lua = LuaRoot::create(root);
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create Lua context"))
            return;
        auto callbacks = lua_bindings::make_player_callbacks(root, **player);
        if (!fixture.check(bool(callbacks), "create real player callbacks"))
            return;
        if (!fixture.check(bool(context->set_callbacks("player", *callbacks)),
                           "register player callbacks"))
            return;

        // Bag filters resolve the stack's name through the catalog, even for a custom instance.
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load catalog for bag filters"))
            return;
        auto base = (*database)->item_config("plantfibre", JsonObject{});
        if (!fixture.check(bool(base), "load vanilla crafting material"))
            return;
        auto tagged = base->config.set("itemTags", JsonArray{"asterbound-filtered-consume-tag"});
        if (!fixture.check(bool(tagged), "prepare tagged material variant"))
            return;
        auto stack =
            [&](bool matched, String marker,
                std::uint64_t count) -> std::expected<std::shared_ptr<GenericItem>, StarException> {
            auto item = GenericItem::create(root, matched ? *tagged : base->config, base->directory,
                                            JsonObject{{"selected", matched},
                                                       {"marker", std::move(marker)}});
            if (item && (*item)->set_count(count))
                return std::unexpected(
                    ItemException("Filtered consumption fixture count did not fit"));
            return item;
        };

        for (
            auto const& script : std::array{
                String(R"(return player.consumeItemWithParameter("selected", true, 5) == nil)"),
                String(
                    R"(return player.consumeTaggedItem("asterbound-filtered-consume-tag", 5) == nil)")}) {
            auto unmatched = stack(false, "unmatched", 8);
            auto first = stack(true, "shared", 3);
            auto tail = stack(true, "tail", 4);
            if (!fixture.check(unmatched && first && tail,
                               "create same-name stacks with distinct parameters"))
                return;
            auto unmatchedSlot = inventory_test_bag_slot(root, *inventory, *unmatched);
            if (!fixture.check(bool(unmatchedSlot), unmatchedSlot ? "find a material bag"
                                                                  : unmatchedSlot.error().what()))
                return;
            auto firstSlot = *unmatchedSlot;
            ++firstSlot.index;
            if (!fixture.check(inventory->slot_valid(firstSlot), "bag has a second slot"))
                return;
            if (!fixture.check(inventory->set_item(*unmatchedSlot, *unmatched) == true &&
                                   inventory->set_item(firstSlot, *first) == true &&
                                   inventory->set_item(SwapSlot(), *first) == true &&
                                   inventory->set_item(TrashSlot(), *tail) == true,
                               "install real stacks and a shared swap alias"))
                return;

            auto consumed = context->eval<bool>(script);
            if (!fixture.check(consumed && *consumed, consumed ? std::string_view(script.utf8())
                                                               : consumed.error().what()))
                return;
            fixture.check((*unmatched)->count() == 8,
                          "same-name nonmatching stack was not consumed");
            fixture.check((*first)->count() == 0,
                          "matched stack was consumed exactly once across both aliases");
            fixture.check((*tail)->count() == 2,
                          "only the two remaining items were taken from the last matching stack");
            auto bagAlias = inventory->items_at(firstSlot);
            auto swapAlias = inventory->items_at(SwapSlot());
            fixture.check(bagAlias && !*bagAlias && swapAlias && !*swapAlias,
                          "both exhausted aliases are empty");
        }
    });

const GameTestRegistration UNIVERSE_MAP_LUA_BINDINGS(
    "PlayerUniverseMapTest", "LuaBindingsPreserveShapeOrderAndTargetIdentity",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        if (!fixture.check(bool(factory), "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), "create player"))
            return;
        auto lua = LuaRoot::create(root);
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create Lua context"))
            return;
        auto callbacks = lua_bindings::make_player_callbacks(root, **player);
        if (!fixture.check(bool(callbacks), "create production player callbacks"))
            return;
        if (!fixture.check(bool(context->set_callbacks("player", *callbacks)),
                           "register player callbacks"))
            return;

        auto disconnected = context->eval<bool>(R"(
    local ok, error = pcall(player.teleportBookmarks)
    return #player.orbitBookmarks() == 0 and not ok
        and string.find(error, "Cannot get universe map of null server uuid", 1, true) ~= nil
  )");
        fixture.check(disconnected == true, disconnected ? "preserve disconnected read behavior"
                                                         : disconnected.error().what());

        auto map = (*player)->universe_map();
        map->set_server_uuid(Uuid::nil());
        Json const location = JsonArray{17, -33, 29};
        Json const system = JsonObject{{"location", location}};
        Json const planet = JsonObject{{"location", location}, {"planet", 1}, {"satellite", 0}};
        Json const sibling = JsonObject{{"location", location}, {"planet", 2}, {"satellite", 0}};
        String const objectHex = "00112233445566778899aabbccddeeff";
        auto bookmark = [](Json target, String name) -> Json {
            return JsonObject{{"target", std::move(target)},
                              {"targetName", "Destination"},
                              {"bookmarkName", std::move(name)},
                              {"icon", "default"}};
        };
        Json const worldBookmark = bookmark(planet, "Shared name");
        Json const objectBookmark = bookmark(objectHex, "Shared name");
        Json const renamedWorld = bookmark(planet, "Different name");
        if (!fixture.check(context->invoke_path<bool>("player.addOrbitBookmark", system,
                                                      objectBookmark) == true &&
                               context->invoke_path<bool>("player.addOrbitBookmark", system,
                                                          worldBookmark) == true,
                           "add both target variants even when their names match"))
            return;
        fixture.check(context->invoke_path<bool>("player.addOrbitBookmark", system, renamedWorld) ==
                          false,
                      "a different name does not create another entry for the same orbit target");
        fixture.check(context->invoke_path<bool>("player.worldHasOrbitBookmark", planet) == true &&
                          context->invoke_path<bool>("player.worldHasOrbitBookmark", sibling) ==
                              false,
                      "world bookmark membership is exact");
        auto systemBookmarks = context->invoke_path<Json>("player.systemBookmarks", system);
        fixture.check(systemBookmarks == Json(JsonArray{worldBookmark, objectBookmark}),
                      systemBookmarks ? "system bookmarks preserve canonical JSON and target order"
                                      : systemBookmarks.error().what());
        auto orbitBookmarks = context->invoke_path<Json>("player.orbitBookmarks");
        fixture.check(orbitBookmarks == Json(JsonArray{JsonArray{location, worldBookmark},
                                                       JsonArray{location, objectBookmark}}),
                      orbitBookmarks
                          ? "global orbit bookmarks preserve the [location, bookmark] pairs"
                          : orbitBookmarks.error().what());
        fixture.check(context->invoke_path<bool>("player.removeOrbitBookmark", system,
                                                 renamedWorld) == true &&
                          context->invoke_path<bool>("player.worldHasOrbitBookmark", planet) ==
                              false,
                      "orbit removal uses target identity rather than the supplied name");

        Json const firstTarget = JsonArray{"InstanceWorld:bookmarktest:-:-", "first"};
        Json const lastTarget = JsonArray{"InstanceWorld:bookmarktest:-:-", "last"};
        Json const first = bookmark(firstTarget, "Shared name");
        Json const last = bookmark(lastTarget, "Shared name");
        Json const renamedFirst = bookmark(firstTarget, "Different name");
        if (!fixture.check(context->invoke_path<bool>("player.addTeleportBookmark", last) == true &&
                               context->invoke_path<bool>("player.addTeleportBookmark", first) ==
                                   true,
                           "add teleport bookmarks with distinct targets in the same world"))
            return;
        fixture.check(context->invoke_path<bool>("player.addTeleportBookmark", renamedFirst) ==
                          false,
                      "a different name does not overwrite a teleport bookmark");
        auto teleportBookmarks = context->invoke_path<Json>("player.teleportBookmarks");
        fixture.check(teleportBookmarks == Json(JsonArray{first, last}),
                      teleportBookmarks
                          ? "teleport bookmarks preserve canonical JSON and target order"
                          : teleportBookmarks.error().what());
        fixture.check(context->invoke_path<bool>("player.removeTeleportBookmark", renamedFirst) ==
                              true &&
                          context->invoke_path<Json>("player.teleportBookmarks") ==
                              Json(JsonArray{last}),
                      "teleport removal leaves the other target in the same world untouched");

        auto coordinate = CelestialCoordinate::create(planet);
        auto uuid = Uuid::from_hex(objectHex.utf8());
        String const stationaryHex = "00112233445566778899aabbccddeeee";
        auto stationaryUuid = Uuid::from_hex(stationaryHex.utf8());
        if (!fixture.check(coordinate && uuid && stationaryUuid,
                           "decode mapped-object fixture keys"))
            return;
        if (!fixture.check(map->add_mapped_coordinate(*coordinate) &&
                               map->add_mapped_object(*coordinate, *uuid, "station",
                                                      CelestialOrbit{*coordinate,
                                                                     -1,
                                                                     1.25,
                                                                     {2.5f, 3.5f}},
                                                      std::make_shared<JsonObject const>(
                                                          JsonObject{{"icon", "custom"}})) &&
                               map->add_mapped_object(*coordinate, *stationaryUuid, "gate"),
                           "record a planet and two mapped objects"))
            return;
        fixture.check(context->invoke_path<bool>("player.isMapped", planet) == true &&
                          context->invoke_path<bool>("player.isMapped", sibling) == false,
                      "Lua exposes the mapped planet without marking its sibling");
        auto objects = context->invoke_path<Json>("player.mappedObjects", system);
        Json const expectedObjects =
            JsonObject{{objectHex,
                        JsonObject{{"typeName", "station"},
                                   {"orbit", JsonObject{{"target", planet},
                                                        {"direction", -1},
                                                        {"enterTime", 1.25},
                                                        {"enterPosition", JsonArray{2.5, 3.5}}}},
                                   {"parameters", JsonObject{{"icon", "custom"}}}}},
                       {stationaryHex, JsonObject{{"typeName", "gate"},
                                                  {"orbit", Json{}},
                                                  {"parameters", JsonObject{}}}}};
        fixture.check(objects == expectedObjects, objects ? "mapped objects preserve UUID keys and "
                                                            "the legacy orbit and parameter fields"
                                                          : objects.error().what());
    });

const GameTestRegistration OBJECT_PLACEMENT_TRANSACTION(
    "ItemTest", "ObjectPlacementCommitsOnceOrRestoresStackAndTiles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(
            File::write_file(String(R"({
    "objectName":"placementtransactionprobe",
    "hasObjectItem":false,
    "orientations":[{
      "image":"/assetmissing.png",
      "spaces":[[0,0]],
      "materialSpaces":[[[0,0],"dirt"]]
    }]
  })"),
                             File::relative_to(overlay, "placementtransactionprobe.object")));
        ASSERT_TRUE(File::write_file(String(R"(
    function attemptedFire()
      root.setConfiguration("placementAttempts", root.getConfiguration("placementAttempts") + 1)
    end
    function fireTriggered()
      root.setConfiguration("placementTriggers", root.getConfiguration("placementTriggers") + 1)
    end
  )"),
                                     File::relative_to(overlay, "placementtransactionprobe.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(**root, {2048, 2048}, std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_tile_protection_enabled(false);
        ASSERT_TRUE((*world)->generate_region(RectI(1008, 1008, 1040, 1040)));

        auto factory = (*root)->content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->finalize_creation());
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid);
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        (*player)->set_client_context(*context);
        Entity& owner = **player;
        ASSERT_TRUE(owner.init(**world, 100, EntityMode::Master));
        auto uninitOwner = make_scope_exit([&] { EXPECT_TRUE(owner.uninit()); });
        ASSERT_TRUE((*player)->move_to(Vec2F(1024, 1024)));

        auto materials = (*root)->content().get<MaterialDatabase>();
        auto objects = (*root)->content().get<ObjectDatabase>();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(materials && objects && configuration);
        ASSERT_TRUE((*configuration)->set("placementAttempts", 0));
        ASSERT_TRUE((*configuration)->set("placementTriggers", 0));
        auto fireCount = [&](String const& key) {
            return (*configuration)->get(key).and_then([](Json const& value) {
                return value.to_int();
            });
        };
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        ASSERT_EQ((*materials)->is_soil(*dirt), true);
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));

        Vec2I const target(1025, 1024), upper(1025, 1025), neighborPos(1026, 1024),
            support(1026, 1023);
        auto targetTile = (*world)->modify_server_tile(target);
        auto upperTile = (*world)->modify_server_tile(upper);
        auto supportTile = (*world)->modify_server_tile(support);
        ASSERT_TRUE(targetTile && *targetTile && upperTile && *upperTile && supportTile &&
                    *supportTile);
        auto& targetBefore = (**targetTile).get();
        auto& upperBefore = (**upperTile).get();
        auto& supportBefore = (**supportTile).get();
        Vec2I const previousRoot = target + Vec2I(-1, 0);
        targetBefore.foreground = *dirt;
        targetBefore.rootSource = previousRoot;
        targetBefore.update_object_collision(CollisionKind::None);
        targetBefore.update_collision(CollisionKind::None);
        upperBefore.foreground = EMPTY_MATERIAL_ID;
        upperBefore.rootSource.reset();
        upperBefore.update_object_collision(CollisionKind::None);
        upperBefore.update_collision(CollisionKind::None);
        supportBefore.foreground = *dirt;

        String const objectName = "placementtransactionprobe";
        auto neighbor =
            (*objects)->create_for_placement(**world, objectName, neighborPos, Direction::Right,
                                             JsonObject{
                                                 {"customOrientations",
                                                  JsonArray{
                                                      JsonObject{{"spaces",
                                                                  JsonArray{JsonArray{0, 0}}},
                                                                 {"materialSpaces", Json()},
                                                                 {"anchors", JsonArray{"bottom"}},
                                                                 {"requireSoilAnchors", true}}}}});
        ASSERT_TRUE(neighbor && *neighbor);
        ASSERT_TRUE((*world)->add_entity(*neighbor));
        auto const initialIds = (*world)->entity_ids();
        // The candidate has no anchors. This unknown material only fails when
        // addEntity checks the neighbor, after indexing the candidate and its tiles.
        supportBefore.foreground = missing;
        auto restoreSupport = make_scope_exit([&] { supportBefore.foreground = *dirt; });

        auto item =
            ObjectItem::create(**root,
                               JsonObject{{"itemName", objectName},
                                          {"objectName", objectName},
                                          {"rarity", "common"},
                                          {"scripts", JsonArray{"/placementtransactionprobe.lua"}}},
                               "/",
                               JsonObject{{"uniqueId", "placement-commit-id"},
                                          {"customOrientations",
                                           JsonArray{
                                               JsonObject{{"spaces", JsonArray{JsonArray{0, 0},
                                                                               JsonArray{0, 1}}},
                                                          {"materialSpaces",
                                                           JsonArray{JsonArray{JsonArray{0, 0},
                                                                               "dirt"},
                                                                     JsonArray{JsonArray{0, 1},
                                                                               "dirt"}}}}}}});
        ASSERT_TRUE(item) << item.error().what();
        ASSERT_EQ((*item)->set_count(2), 0u);
        ASSERT_TRUE((*item)->init(**player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE((*item)->uninit()); });
        (*player)->aim(Vec2F(target) + Vec2F(0.5f, 0.5f));
        // Only the item's custom orientation includes the upper tile.
        upperBefore.update_collision(CollisionKind::Block);
        ASSERT_EQ((*item)->can_place(false), false);
        upperBefore.update_collision(CollisionKind::None);
        ASSERT_EQ((*item)->can_place(false), true);
        ASSERT_EQ((*item)->place_in_world(FireMode::Primary, false), false);
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        ASSERT_TRUE((*item)->FireableItem::update(1.0f / 60.0f, FireMode::Primary, false, {}));
        EXPECT_TRUE(std::ranges::is_permutation((*world)->entity_ids(), initialIds));
        EXPECT_EQ(targetBefore.foreground, *dirt);
        EXPECT_EQ(targetBefore.rootSource, previousRoot);
        EXPECT_EQ(targetBefore.get_collision(), CollisionKind::None);
        EXPECT_EQ(upperBefore.foreground, EMPTY_MATERIAL_ID);
        EXPECT_FALSE(upperBefore.rootSource);
        EXPECT_EQ(upperBefore.get_collision(), CollisionKind::None);
        EXPECT_EQ((*item)->count(), 2u);
        EXPECT_TRUE((*item)->ready());
        EXPECT_EQ(fireCount("placementAttempts"), 0);
        EXPECT_EQ(fireCount("placementTriggers"), 0);

        supportBefore.foreground = *dirt;
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        ASSERT_TRUE((*item)->fire(FireMode::Primary, false, true));
        EXPECT_EQ((*item)->count(), 1u);
        EXPECT_FALSE((*item)->ready());
        EXPECT_EQ(fireCount("placementAttempts"), 1);
        ASSERT_TRUE((*item)->FireableItem::update(1.0f / 60.0f, FireMode::Primary, false, {}));
        EXPECT_EQ(fireCount("placementTriggers"), 1);
        ASSERT_EQ((*world)->entity_ids().size(), initialIds.size() + 1);
        auto placed = (*world)->find_entity_at_tile(target,
                                                    [](std::shared_ptr<TileEntity> const&)
                                                        -> std::expected<bool, StarException> {
                                                        return true;
                                                    });
        ASSERT_TRUE(placed && *placed);
        EXPECT_EQ((*placed)->unique_id(), String("placement-commit-id"));
        EXPECT_EQ(targetBefore.rootSource, target);
        EXPECT_EQ(targetBefore.get_collision(), CollisionKind::Block);
        EXPECT_EQ(upperBefore.foreground, *dirt);
        EXPECT_EQ(upperBefore.rootSource, target);
    });

const GameTestRegistration LIQUID_COLLECTION_OVERFLOW(
    "ItemTest", "LiquidCollectionPreflightsOverflowWithoutUpdatingTiles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private root directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private root directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(File::relative_to(overlay, "items"))),
                           "create liquid fixture assets"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"({
    "liquidId":247, "name":"asterbound-collect-overflow", "tickDelta":1, "color":[1,2,3,255],
    "itemDrop":{"name":"perfectlygenericitem","count":-1,"parameters":{"fromFixture":true}}
  })"),
                                                 File::relative_to(overlay,
                                                                   "collect-overflow.liquid"))),
                           "write liquid with full-width payout"))
            return;
        if (!fixture
                 .check(bool(File::write_file(String(R"([
    {"op":"replace","path":"/liquidItems/bucketSize","value":1}
  ])"),
                                              File::relative_to(overlay,
                                                                "items/"
                                                                "defaultParameters.config.patch"))),
                        "use a precise one-unit bucket"))
            return;
        // Advance the real packet loop without incidental cellular simulation.
        if (!fixture.check(bool(File::write_file(String(R"([
    {"op":"replace","path":"/fidelitySettings/medium/liquidUpdate","value":[1000000,1]}
  ])"),
                                                 File::relative_to(overlay,
                                                                   "worldserver.config.patch"))),
                           "isolate collection from the liquid tick"))
            return;

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), root ? "create private liquid root" : root.error().what()))
            return;
        auto storage = File::ephemeral_file((*root)->random());
        if (!fixture.check(bool(storage), "create ephemeral world storage"))
            return;
        constexpr Vec2U WORLD_SIZE(2048, 2048);
        auto created = WorldServer::create(**root, WORLD_SIZE, std::move(*storage));
        if (!fixture.check(bool(created), created ? "create world" : created.error().what()))
            return;
        auto world = *created;
        auto close =
            make_scope_exit([&] { fixture.check(bool(world->close()), "close ephemeral world"); });
        world->set_spawning_enabled(false);
        world->set_tile_protection_enabled(false);
        if (!fixture.check(bool(world->generate_region(RectI(1008, 1008, 1040, 1040))),
                           "load test region"))
            return;

        constexpr LiquidId LIQUID_ID = 247;
        std::array const positions{Vec2I(1024, 1024), Vec2I(1025, 1024), Vec2I(1026, 1024),
                                   Vec2I(1027, 1024)};
        std::array const levels{0.375f, 0.75f, 0.75f, 0.25f};
        for (std::size_t i = 0; i < levels.size(); ++i)
            if (!fixture.check(bool(world->set_liquid(positions[i], LIQUID_ID, levels[i], 0.875f)),
                               "seed liquid and pressure"))
                return;

        constexpr auto CLIENT_ID = MIN_CLIENT_CONNECTION_ID;
        NetCompatibilityRules const rules(OPEN_PROTOCOL_VERSION);
        auto state = WorldClientState::create(**root);
        if (!fixture.check(bool(state), "create fixture client state"))
            return;
        (*state)->set_net_compatibility_rules(rules);
        (*state)->set_window(RectI(1008, 1008, 1040, 1040));
        auto delta = (*state)->write_delta();
        if (!fixture.check(bool(delta), "create client visibility delta"))
            return;
        auto added = world->add_client(CLIENT_ID, SpawnTargetPosition(Vec2F(1024, 1024)), true,
                                       false, rules);
        if (!fixture.check(added && *added, "attach fixture client"))
            return;
        if (!fixture.check(bool(world->handle_incoming_packets(CLIENT_ID,
                                                               {std::make_shared<
                                                                    WorldStartAcknowledgePacket>(),
                                                                std::make_shared<
                                                                    WorldClientStateUpdatePacket>(
                                                                    *delta)})),
                           "acknowledge world and monitor the test region"))
            return;
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "publish initial world snapshot") ||
            !fixture.check(bool(world->get_outgoing_packets(CLIENT_ID)), "flush initial packets"))
            return;

        auto overflow =
            world->handle_incoming_packets(CLIENT_ID,
                                           {std::make_shared<
                                               CollectLiquidPacket>(List<Vec2I>(positions.begin(),
                                                                                positions.end()),
                                                                    LIQUID_ID)});
        if (!fixture.check(!overflow && overflow.error().is<WorldServerException>(),
                           "two accumulated buckets overflow the payout"))
            return;
        for (std::size_t i = 0; i < levels.size(); ++i) {
            auto tile = world->get_server_tile(positions[i]);
            fixture.check(tile && tile->get().liquid.liquid == LIQUID_ID &&
                              tile->get().liquid.level == levels[i] &&
                              tile->get().liquid.pressure == 0.875f,
                          "overflow leaves each tile and its pressure untouched");
        }
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "flush possible collection updates"))
            return;
        auto packets = world->get_outgoing_packets(CLIENT_ID);
        if (!fixture.check(bool(packets), "read outgoing packets after rejected collection"))
            return;
        fixture.check(std::ranges::none_of(*packets,
                                           [](std::shared_ptr<Packet> const& packet) {
                                               return as<TileLiquidUpdatePacket>(packet) ||
                                                      as<GiveItemPacket>(packet);
                                           }),
                      "overflow emits neither a liquid update nor a payout");

        auto const wrappedFirst = positions[0] + Vec2I(static_cast<int>(WORLD_SIZE[0]), 0);
        // Count the repeated pending tile, then observe it empty through a wrapped
        // spelling. Treating that spelling as a fresh tile would add a second bucket.
        auto collected = world->collect_liquid({positions[0], positions[0], positions[1],
                                                wrappedFirst, positions[3]},
                                               LIQUID_ID);
        if (!fixture.check(collected &&
                               collected->count() == std::numeric_limits<std::uint64_t>::max() &&
                               collected->name() == "perfectlygenericitem" &&
                               collected->parameters() == JsonObject{{"fromFixture", true}},
                           "one bucket with a wrapped duplicate pays the full descriptor"))
            return;
        fixture.check(world->liquid_level(positions[0]).liquid == EMPTY_LIQUID_ID &&
                          world->liquid_level(positions[1]).level == 0.5f &&
                          world->liquid_level(positions[3]).level == 0.25f,
                      "pending drains and remainder follow the supplied input order");
        if (!fixture.check(bool(world->update(1.0f / 60.0f)), "flush successful liquid updates"))
            return;
        packets = world->get_outgoing_packets(CLIENT_ID);
        fixture.check(packets &&
                          std::ranges::any_of(*packets,
                                              [&](std::shared_ptr<Packet> const& packet) {
                                                  auto update = as<TileLiquidUpdatePacket>(packet);
                                                  return update && update->position == positions[0];
                                              }),
                      "successful collection announces the drained tile to the same client");
    });

const GameTestRegistration
    CRAFTING_BATCH_ACCOUNTING("ItemTest", "CraftingBatchAccounting", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto directory = File::temporary_directory(root.random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto statistics = Statistics::create(root, *directory);
        ASSERT_TRUE(statistics);
        auto db = root.content().get<ItemDatabase>();
        ASSERT_TRUE(db);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto made = (*factory)->create();
        ASSERT_TRUE(made);
        auto& player = **made;
        player.set_statistics(*statistics);
        ASSERT_TRUE(player.finalize_creation());
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        ASSERT_FALSE(player.is_admin());
        auto& inventory = *player.inventory();
        auto plain = inventory_test_item(**db, "perfectlygenericitem", 4);
        auto marked =
            inventory_test_item(**db, "perfectlygenericitem", 7, JsonObject{{"grade", 1}});
        auto result = ItemDescriptor::create("perfectlygenericitem", 3,
                                             JsonObject{{"product", true}, {"maxStack", 2}});
        ASSERT_TRUE(plain && marked && result);
        auto product = (*db)->item(result->singular());
        ASSERT_TRUE(product && *product);
        auto productId = (*product)->descriptor();
        auto slot = inventory_test_bag_slot(root, inventory, *marked);
        ASSERT_TRUE(slot);
        ASSERT_EQ(inventory.set_item(*slot, *marked), true);
        ASSERT_EQ(inventory.set_item(SwapSlot{}, *plain), true);
        auto plainId = (*plain)->descriptor().singular();
        auto markedId = (*marked)->descriptor().singular();
        auto zero = inventory.take_items(markedId.with_count(0), false, true);
        ASSERT_TRUE(zero);
        EXPECT_EQ(zero->count(), 0u);
        EXPECT_EQ(inventory.has_count_of_item(markedId.with_count(3), true), 7u);
        ItemRecipe recipe{};
        recipe.output = *result;
        recipe.inputs = {plainId, plainId};
        recipe.matchInputParameters = true;
        recipe.currencyInputs["money"] = 2;
        auto startingMoney = inventory.currency("money");
        ASSERT_TRUE(inventory.consume_currency("money", startingMoney));
        ASSERT_TRUE(inventory.add_currency("money", 6));
        auto stock = inventory.available_items();
        ASSERT_TRUE(stock);
        auto limit = [&] {
            return ItemDatabase::max_craftable_in_bag(*stock, inventory.available_currencies(),
                                                      recipe);
        };
        auto emptyParameters = ItemDescriptor::create(plainId.name());
        ASSERT_TRUE(emptyParameters);
        EXPECT_EQ(ItemDatabase::get_count_of_item(*stock, *emptyParameters, true), 0u);
        EXPECT_EQ(ItemDatabase::get_count_of_item(*stock, *emptyParameters, false), 11u);
        EXPECT_EQ(limit(), 2u);
        auto exactRecipe = recipe;
        recipe.matchInputParameters = false;
        EXPECT_NE(exactRecipe, recipe);
        recipe.inputs[1] = markedId;
        EXPECT_EQ(limit(), 3u);
        recipe.matchInputParameters = true;
        recipe.inputs[1] = plainId;
        auto invalidOutput = recipe;
        invalidOutput.output = recipe.output.with_count(0);
        fixture.check((*db)->craft_recipe(player, invalidOutput, 1) == false,
                      "zero output rejected");
        fixture.check(inventory.currency("money") == 6 &&
                          inventory.has_count_of_item(plainId, true) == 4,
                      "zero output leaves money and ingredients untouched");
        EXPECT_EQ((*db)->craft_recipe(player, recipe, 3), false);
        EXPECT_EQ(inventory.currency("money"), 6u);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 4u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 0u);
        recipe.currencyInputs["money"] = 4;
        EXPECT_EQ((*db)->craft_recipe(player, recipe, 2), false);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 4u);
        recipe.currencyInputs["money"] = 2;
        auto crafted = (*db)->craft_recipe(player, recipe, 2);
        ASSERT_TRUE(crafted) << crafted.error().what();
        ASSERT_TRUE(*crafted);
        EXPECT_EQ(inventory.has_count_of_item(plainId, true), 0u);
        EXPECT_EQ(inventory.has_count_of_item(markedId, true), 7u);
        EXPECT_EQ(inventory.currency("money"), 2u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 6u);

        recipe.matchInputParameters = false;
        recipe.inputs = {plainId, markedId};
        ASSERT_EQ((*db)->craft_recipe(player, recipe, 1), true);
        EXPECT_EQ(inventory.has_count_of_item(markedId, true), 5u);
        EXPECT_EQ(inventory.currency("money"), 0u);
        EXPECT_EQ(inventory.has_count_of_item(productId, true), 9u);

        constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
        recipe.matchInputParameters = true;
        recipe.currencyInputs.clear();
        stock->byParameters[plainId] = MAXIMUM;
        recipe.inputs = {plainId.with_count(MAXIMUM), plainId};
        EXPECT_EQ(limit(), 0u);
        EXPECT_FALSE(
            ItemDatabase::can_make_recipe(recipe, *stock, inventory.available_currencies()));
        recipe.inputs.clear();
        recipe.currencyInputs.clear();
        EXPECT_EQ(limit(), MAXIMUM / 3);
        EXPECT_EQ((*db)->craft_recipe(player, recipe, MAXIMUM), false);
    });

const GameTestRegistration CONST_INVENTORY_OBSERVES_EXTERNALLY_CONSUMED_ITEMS_WITHOUT_MUTATION(
    "ItemTest", "ConstInventoryObservesExternallyConsumedItemsWithoutMutation",
    [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto createdInventory = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(createdInventory);
        auto& inventory = **createdInventory;
        auto const& view = std::as_const(inventory);
        auto bagItemResult = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(bagItemResult);
        auto bagItem = std::move(*bagItemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), view, bagItem);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        auto head = inventory_test_head_armor(fixture.root());
        ASSERT_TRUE(head);
        auto swap = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(swap);
        auto trash = inventory_test_item(**itemDatabase, "perfectlygenericitem");
        ASSERT_TRUE(trash);
        List<std::pair<InventorySlot, std::shared_ptr<Item>>> items{{EquipmentSlot::Head,
                                                                     std::move(*head)},
                                                                    {bagSlot, bagItem},
                                                                    {SwapSlot(), std::move(*swap)},
                                                                    {TrashSlot(),
                                                                     std::move(*trash)}};
        for (auto const& entry : items)
            ASSERT_EQ(inventory.set_item(entry.first, entry.second), true);
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(0, InventorySlot(bagSlot)));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex(0)));

        std::vector<InventorySlot> visitedSlots;
        ASSERT_TRUE(view.for_each_item(
            [&](InventorySlot const& position,
                std::shared_ptr<Item> const&) -> std::expected<void, StarException> {
                visitedSlots.push_back(position);
                return {};
            }));
        ASSERT_EQ(visitedSlots.size(), items.size());
        for (std::size_t i = 0; i < items.size(); ++i)
            EXPECT_EQ(visitedSlots[i], items[i].first);
        EXPECT_EQ(view.primary_held_item(), items[2].second);
        EXPECT_EQ(view.secondary_held_item(), nullptr);

        List<long> owners;
        for (auto const& entry : items) {
            ASSERT_TRUE(entry.second->consume(1));
            owners.push_back(entry.second.use_count());
            EXPECT_EQ(view.items_at(entry.first), nullptr);
        }

        EXPECT_FALSE(view.head_armor());
        EXPECT_FALSE(view.equipment(EquipmentSlot::Head));
        auto bag = view.bag_contents(bagSlot.bagName);
        ASSERT_TRUE(bag);
        EXPECT_EQ(bag->at(bagSlot.index), nullptr);
        EXPECT_FALSE(view.swap_slot_item());
        EXPECT_EQ(view.primary_held_item(), nullptr);
        EXPECT_EQ(view.secondary_held_item(), nullptr);
        auto primaryHeldSlot = view.primary_held_slot();
        ASSERT_TRUE(primaryHeldSlot);
        EXPECT_EQ(*primaryHeldSlot, std::optional<InventorySlot>(InventorySlot(bagSlot)));
        auto all = view.all_items();
        ASSERT_TRUE(all);
        EXPECT_TRUE(all->empty());
        auto summary = view.item_summary();
        ASSERT_TRUE(summary);
        EXPECT_TRUE(summary->empty());
        auto available = view.available_items();
        ASSERT_TRUE(available);
        EXPECT_TRUE(available->byName.empty());
        EXPECT_TRUE(available->byParameters.empty());
        std::size_t visited = 0;
        ASSERT_TRUE(view.for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const&)
                                           -> std::expected<void, StarException> {
            ++visited;
            return {};
        }));
        EXPECT_EQ(visited, 0u);

        // Restoring a shared alias makes the same slots visible again: no getter
        // released the inventory's ownership of the exhausted items.
        for (std::size_t i = 0; i < items.size(); ++i) {
            auto const& entry = items[i];
            EXPECT_EQ(entry.second.use_count(), owners[i]);
            entry.second->set_count(1);
            EXPECT_EQ(view.items_at(entry.first), entry.second);
        }
        {
            auto restoredItems = view.all_items();
            ASSERT_TRUE(restoredItems);
            EXPECT_EQ(restoredItems->size(), items.size());
        }

        for (auto const& entry : items)
            ASSERT_TRUE(entry.second->consume(1));
        ASSERT_TRUE(inventory.cleanup());
        for (std::size_t i = 0; i < items.size(); ++i)
            EXPECT_EQ(items[i].second.use_count(), owners[i] - 1);
        auto customBarPrimarySlot = view.custom_bar_primary_slot(0);
        ASSERT_TRUE(customBarPrimarySlot);
        EXPECT_FALSE(*customBarPrimarySlot);
    });

const GameTestRegistration INVENTORY_MUTATION_NORMALIZES_EMPTY_SLOTS(
    "ItemTest", "InventoryMutationNormalizesEmptySlots", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto createdInventory = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(createdInventory);
        auto& inventory = **createdInventory;
        auto makeItems = [&](std::uint64_t count) {
            return inventory_test_item(**itemDatabase, "perfectlygenericitem", count);
        };

        auto itemResult = makeItems(2);
        ASSERT_TRUE(itemResult);
        auto items = std::move(*itemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), inventory, items);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        ASSERT_EQ(inventory.set_item(bagSlot, items), true);
        EXPECT_EQ(inventory.consume_slot(bagSlot, 2), true);
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);
        EXPECT_EQ(items.use_count(), 1);
        EXPECT_EQ(inventory.consume_slot(bagSlot), false);
        EXPECT_EQ(inventory.consume_slot(bagSlot, 0), true);

        auto consumedResult = makeItems(1);
        ASSERT_TRUE(consumedResult);
        auto externallyConsumed = std::move(*consumedResult);
        ASSERT_EQ(inventory.set_item(bagSlot, externallyConsumed), true);
        ASSERT_TRUE(externallyConsumed->consume(1));
        {
            auto addition = makeItems(3);
            ASSERT_TRUE(addition);
            EXPECT_EQ(inventory.stack_with(bagSlot, std::move(*addition)), nullptr);
            auto current = inventory.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 3u);
        }
        EXPECT_EQ(externallyConsumed.use_count(), 1);
        {
            auto addition = makeItems(2);
            ASSERT_TRUE(addition);
            EXPECT_EQ(inventory.stack_with(bagSlot, std::move(*addition)), nullptr);
            auto current = inventory.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 5u);
        }
        auto fiveItems = ItemDescriptor::create("perfectlygenericitem", 5);
        ASSERT_TRUE(fiveItems);
        EXPECT_TRUE(inventory.consume_items(*fiveItems));
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);

        auto armorResult = inventory_test_head_armor(fixture.root());
        ASSERT_TRUE(armorResult);
        auto armor = std::move(*armorResult);
        ASSERT_TRUE(armor);
        auto armorDescriptor = armor->descriptor();
        ASSERT_EQ(inventory.set_item(EquipmentSlot::Head, armor), true);
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), nullptr);
        EXPECT_EQ(inventory.items_at(TrashSlot()), armor);
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), armor);
        {
            auto trash = makeItems(1);
            ASSERT_TRUE(trash);
            ASSERT_EQ(inventory.set_item(TrashSlot(), std::move(*trash)), true);
        }
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), false);
        EXPECT_EQ(inventory.items_at(EquipmentSlot::Head), armor);

        {
            auto swap = makeItems(1);
            ASSERT_TRUE(swap);
            ASSERT_EQ(inventory.set_item(SwapSlot(), std::move(*swap)), true);
        }
        ASSERT_EQ(inventory.consume_slot(SwapSlot()), true);
        EXPECT_FALSE(inventory.swap_slot_item());
        ASSERT_TRUE(inventory.shift_swap(EquipmentSlot::Head));
        EXPECT_EQ(inventory.swap_slot_item(), armor);
        EXPECT_FALSE(inventory.head_armor());
        EXPECT_EQ(inventory.clear_swap(), true);
        auto equippedResult = inventory.items_at(EquipmentSlot::Head);
        ASSERT_TRUE(equippedResult);
        auto equippedArmor = std::move(*equippedResult);
        ASSERT_TRUE(equippedArmor);
        EXPECT_EQ(equippedArmor->descriptor(), armorDescriptor);
        EXPECT_TRUE(armor->empty());

        ASSERT_TRUE(inventory.consume_items(armorDescriptor));
        EXPECT_FALSE(inventory.head_armor());
        EXPECT_TRUE(equippedArmor->empty());
        EXPECT_EQ(equippedArmor.use_count(), 1);
        EXPECT_EQ(armor.use_count(), 1);
        auto oneItem = ItemDescriptor::create("perfectlygenericitem", 1);
        ASSERT_TRUE(oneItem);
        ASSERT_TRUE(inventory.consume_items(*oneItem));
        EXPECT_EQ(inventory.items_at(TrashSlot()), nullptr);
        auto takenResult = makeItems(1);
        ASSERT_TRUE(takenResult);
        auto takenEmpty = std::move(*takenResult);
        ASSERT_EQ(inventory.set_item(TrashSlot(), takenEmpty), true);
        ASSERT_TRUE(takenEmpty->consume(1));
        EXPECT_EQ(inventory.take_slot(TrashSlot()), nullptr);
        EXPECT_EQ(takenEmpty.use_count(), 1);

        auto emptyResult = makeItems(1);
        ASSERT_TRUE(emptyResult);
        auto empty = std::move(*emptyResult);
        ASSERT_TRUE(empty->consume(1));
        EXPECT_EQ(inventory.set_item(EquipmentSlot::Head, empty), true);
        EXPECT_EQ(inventory.set_item(bagSlot, empty), true);
        EXPECT_EQ(inventory.set_item(TrashSlot(), empty), true);
        ASSERT_TRUE(inventory.set_swap_slot_item(empty));
        EXPECT_EQ(empty.use_count(), 1);
        auto all = inventory.all_items();
        ASSERT_TRUE(all);
        EXPECT_TRUE(all->empty());
        EXPECT_EQ(inventory.exchange_items(EquipmentSlot::Head, TrashSlot()), true);

        auto failItem = makeItems(1);
        ASSERT_TRUE(failItem);
        ASSERT_EQ(inventory.set_item(bagSlot, *failItem), true);
        auto failed = inventory.for_each_item(
            [&](InventorySlot const& position,
                std::shared_ptr<Item>& current) -> std::expected<void, StarException> {
                EXPECT_EQ(position, InventorySlot(bagSlot));
                EXPECT_TRUE(current->consume(1));
                return std::unexpected(ItemException("stop traversal"));
            });
        EXPECT_FALSE(failed);
        EXPECT_EQ(failItem->use_count(), 1);
        (*failItem)->set_count(1);
        EXPECT_EQ(inventory.items_at(bagSlot), nullptr);

        auto missingRead = std::as_const(inventory).items_at(BagSlot("missingInventoryTestBag", 0));
        ASSERT_FALSE(missingRead);
        EXPECT_TRUE(missingRead.error().is<ItemException>());
        auto missingTake = inventory.take_slot(BagSlot("missingInventoryTestBag", 0));
        ASSERT_FALSE(missingTake);
        EXPECT_TRUE(missingTake.error().is<ItemException>());
        auto bag = inventory.bag_contents(bagSlot.bagName);
        ASSERT_TRUE(bag);
        auto bagSize = bag->size();
        ASSERT_LE(bagSize, std::numeric_limits<std::uint8_t>::max());
        BagSlot pastEnd(bagSlot.bagName, static_cast<std::uint8_t>(bagSize));
        auto pastEndRead = std::as_const(inventory).items_at(pastEnd);
        ASSERT_FALSE(pastEndRead);
        EXPECT_TRUE(pastEndRead.error().is<OutOfRangeException>());
        auto pastEndTake = inventory.take_slot(pastEnd);
        ASSERT_FALSE(pastEndTake);
        EXPECT_TRUE(pastEndTake.error().is<OutOfRangeException>());
    });

namespace {

auto layout_inventory(Root& root, Json groups, Json indexes, String bagName, Json bagSize) {
    Json config =
        JsonObject{{"customBarGroups", std::move(groups)},
                   {"customBarIndexes", std::move(indexes)},
                   {"itemBags",
                    JsonObject{{std::move(bagName), JsonObject{{"size", std::move(bagSize)}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(config), Json(JsonObject{}));
}

}  // namespace

const GameTestRegistration INVENTORY_CURRENCY_LIMITS(
    "ItemTest", "InventoryCurrencyEntryPointsRespectLimits", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto made = layout_inventory(root, 1, 1, "bag", 1);
        auto assets = root.assets();
        if (!fixture.check(made && assets, "create wallet fixture"))
            return;
        auto config = (*assets)->json("/currencies.config:money");
        if (!fixture.check(bool(config), "read configured currency limit"))
            return;
        constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
        auto limit = config->get_uint("playerMax", MAXIMUM);
        auto coin = CurrencyItem::create(root,
                                         JsonObject{{"itemName", "walletprobe"},
                                                    {"rarity", "common"},
                                                    {"currency", "money"},
                                                    {"value", 2}},
                                         "/");
        if (!fixture.check(limit && *limit > 0 && coin, "create real currency stack"))
            return;
        (*coin)->set_count(MAXIMUM / 2 + 1, true);  // An unchecked product is exactly zero.
        auto& inventory = **made;
        auto set = inventory.set_item(BagSlot{"bag", 0}, *coin);
        if (!fixture.check(set && *set && inventory.currency("money") == *limit,
                           "direct slot grant saturates"))
            return;
        inventory.consume_currency("money", *limit);
        auto added = inventory.add_items(*coin);
        if (!fixture.check(added && !*added && inventory.currency("money") == *limit,
                           "pickup uses same limit"))
            return;
        inventory.consume_currency("money", *limit);
        auto cursor = inventory.set_swap_slot_item(*coin);
        if (!fixture.check(cursor && !inventory.swap_slot_item() &&
                               inventory.currency("money") == *limit,
                           "cursor grant uses same limit and leaves no coin"))
            return;
        fixture.check(!inventory.add_currency("missing_wallet_probe", 1) &&
                          !inventory.consume_currency("missing_wallet_probe", 1) &&
                          inventory.consume_currency("missing_wallet_probe", 0) &&
                          !inventory.available_currencies().contains("missing_wallet_probe"),
                      "unknown wallet was not published");
    });

const GameTestRegistration INVENTORY_SORT_LINKS(
    "ItemTest", "InventorySortKeepsLiveLinksAndClearsVacancies", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto made = layout_inventory(root, 1, 2, "bag", 3);
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(made && database, "create sort fixture"))
            return;
        Json parameters = JsonObject{{"inventoryFilters", JsonObject{{"default", JsonObject{}}}}};
        auto gone = inventory_test_item(**database, "perfectlygenericitem", 1, parameters);
        auto live = inventory_test_item(**database, "perfectlygenericitem", 3, parameters);
        if (!fixture.check(gone && live, "create sortable stacks"))
            return;
        auto& inventory = **made;
        BagSlot first{"bag", 0}, last{"bag", 2};
        if (!fixture.check(inventory.set_item(first, *gone) == true &&
                               inventory.set_item(last, *live) == true &&
                               inventory.set_custom_bar_primary_slot(0, first) &&
                               inventory.set_custom_bar_primary_slot(1, last),
                           "install independently linked stacks"))
            return;
        (*gone)->set_count(0);
        if (!fixture.check(bool(inventory.sort_bag("bag")), "sort with an exhausted retained slot"))
            return;
        auto cleared = inventory.custom_bar_primary_slot(0);
        auto moved = inventory.custom_bar_primary_slot(1);
        fixture.check(cleared && !*cleared && moved && *moved == InventorySlot(first) &&
                          inventory.items_at(first) == *live,
                      "empty link stays empty, live link follows its original item");
    });

const GameTestRegistration
    INVENTORY_LAYOUT("ItemTest", "InventoryLayoutCountsAndLostSaveLinks", [](GameTest& fixture) {
        auto& root = fixture.root();
        for (std::string_view name : {"equipment", "swap", "trash"})
            EXPECT_FALSE(layout_inventory(root, 1, 1, String(name), 1));
        for (Json invalid : {Json(-1), Json(257), Json(0.5), Json("1")}) {
            EXPECT_FALSE(layout_inventory(root, invalid, 1, "bag", 1));
            EXPECT_FALSE(layout_inventory(root, 1, invalid, "bag", 1));
            EXPECT_FALSE(layout_inventory(root, 1, 1, "bag", invalid));
        }
        EXPECT_FALSE(layout_inventory(root, 0, 1, "bag", 1));
        EXPECT_FALSE(layout_inventory(root, 1, 0, "bag", 1));
        auto manyGroups = layout_inventory(root, 256, 1, "bag", 0);
        ASSERT_TRUE(manyGroups);
        EXPECT_EQ((*manyGroups)->custom_bar_groups(), 256u);
        EXPECT_TRUE((*manyGroups)->set_custom_bar_group(255));
        EXPECT_FALSE((*manyGroups)->set_custom_bar_group(256));
        EXPECT_EQ((*manyGroups)->custom_bar_group(), 255u);

        auto original = layout_inventory(root, 2, 256, "bag", 256);
        ASSERT_TRUE(original);
        auto& inventory = **original;
        EXPECT_EQ(inventory.custom_bar_indexes(), 256u);
        ASSERT_TRUE(inventory.set_custom_bar_group(1));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex{255}));
        EXPECT_FALSE(inventory.set_custom_bar_primary_slot(256, {}));
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto item = inventory_test_item(**database, "perfectlygenericitem", 3,
                                        JsonObject{{"inventoryFilters",
                                                    JsonObject{{"default", JsonObject{}}}}});
        ASSERT_TRUE(item);
        auto blocker = inventory_test_item(**database, "perfectlygenericitem", 1,
                                           JsonObject{{"inventoryFilters",
                                                       JsonObject{{"default", JsonObject{}}}},
                                                      {"marker", "keep"}});
        ASSERT_TRUE(blocker);
        ASSERT_EQ(inventory.set_item(BagSlot{"bag", 0}, *blocker), true);
        ASSERT_EQ(inventory.set_item(BagSlot{"bag", 255}, *item), true);
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(255, BagSlot{"bag", 255}));
        ASSERT_EQ(inventory.primary_held_item(), *item);
        ASSERT_TRUE(inventory.set_custom_bar_group(0));
        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(0, BagSlot{"bag", 255}));
        ASSERT_TRUE(inventory.set_custom_bar_group(1));
        inventory.set_essential_item(EssentialItem::WireTool, *item);
        auto save = inventory.store();
        ASSERT_TRUE(save);
        EXPECT_EQ(save->get_uint("customBarGroup"), 1u);
        EXPECT_EQ(save->get_uint("selectedActionBar"), 255u);
        EXPECT_EQ(save->contains("wireTool"), true);
        EXPECT_EQ(save->contains("wiretool"), false);

        auto smaller = layout_inventory(root, 1, 1, "bag", 1);
        ASSERT_TRUE(smaller);
        auto& recovered = **smaller;
        ASSERT_TRUE(recovered.load(*save));
        EXPECT_EQ(recovered.custom_bar_group(), 0u);
        EXPECT_EQ(recovered.selected_action_bar_location(), SelectedActionBarLocation{});
        auto cleared = recovered.custom_bar_primary_slot(0);
        ASSERT_TRUE(cleared);
        EXPECT_FALSE(*cleared);
        auto retained = recovered.items_at(BagSlot{"bag", 0});
        ASSERT_TRUE(retained && *retained);
        EXPECT_EQ((*retained)->descriptor(), (*blocker)->descriptor());
        auto overflow = recovered.pull_overflow();
        ASSERT_EQ(overflow.size(), 1u);
        EXPECT_EQ(overflow.front()->count(), 3u);
        ASSERT_TRUE(recovered.select_action_bar_location(EssentialItem::WireTool));
        auto held = recovered.primary_held_item();
        ASSERT_TRUE(held && *held);
        EXPECT_EQ((*held)->descriptor(), (*item)->descriptor());
        EXPECT_EQ(recovered.secondary_held_item(), nullptr);
        EXPECT_FALSE(recovered.select_action_bar_location(CustomBarIndex{1}));
        EXPECT_EQ(recovered.selected_action_bar_location(),
                  SelectedActionBarLocation(EssentialItem::WireTool));

        for (Json invalid : {Json(-1), Json(256), Json(0.25)}) {
            for (std::string_view key : {"customBarGroup", "selectedActionBar"}) {
                auto broken = save->set(String(key), invalid);
                ASSERT_TRUE(broken);
                EXPECT_FALSE(recovered.load(*broken));
            }
            auto broken =
                save->set("customBar", JsonArray{JsonArray{JsonArray{
                                           JsonObject{{"type", "bag"}, {"location", invalid}}}}});
            ASSERT_TRUE(broken);
            EXPECT_FALSE(recovered.load(*broken));
        }
    });

const GameTestRegistration INVENTORY_NET_LAYOUT(
    "ItemTest", "InventoryNetworkLayoutAndLegacyOrdinals", [](GameTest& fixture) {
        // No bag elements, one custom link. Version 9 inserts twelve equipment elements
        // ahead of swap/trash/currencies/group. Field numbers in deltas are one-based.
        for (std::uint32_t version : {8u, 9u}) {
            NetCompatibilityRules rules(version);
            auto created = layout_inventory(fixture.root(), 1, 1, "bag", 0);
            ASSERT_TRUE(created);
            auto& inventory = **created;
            auto baseline = inventory.write_net_state(0, rules);
            ASSERT_TRUE(baseline);
            auto head = inventory_test_head_armor(fixture.root());
            ASSERT_TRUE(head);
            ASSERT_EQ(inventory.set_item(EquipmentSlot::HeadCosmetic, *head), true);
            ASSERT_EQ(inventory.set_item(EquipmentSlot::Cosmetic12, *head), true);
            auto delta = inventory.write_net_state(baseline->second, rules);
            ASSERT_TRUE(delta);
            DataStreamBuffer wire(std::move(delta->first));
            wire.set_stream_compatibility_version(rules);
            ASSERT_EQ(wire.read<bool>(), false);
            ASSERT_EQ(wire.read_vlq_u(), 5u);
            EXPECT_EQ(wire.read<ItemDescriptor>(), (*head)->descriptor());
            if (version >= 9) {
                ASSERT_EQ(wire.read_vlq_u(), 20u);
                EXPECT_EQ(wire.read<ItemDescriptor>(), (*head)->descriptor());
            }
            EXPECT_EQ(wire.read_vlq_u(), 0u);

            std::uint64_t groupField = version >= 9 ? 24 : 12;
            // Each invalid packet is followed by a valid full snapshot to restore the
            // wire fields. Rejected values must never be published or alias index 0.
            for (unsigned invalid = 0; invalid < 5; ++invalid) {
                DataStreamBuffer packet;
                ASSERT_TRUE(packet.write(false));
                if (invalid < 2) {
                    ASSERT_TRUE(packet.write_vlq_u(groupField));
                    ASSERT_TRUE(packet.write_vlq_u(invalid == 0 ? 1 : 256));
                } else if (invalid == 2) {
                    ASSERT_TRUE(packet.write_vlq_u(groupField + 1));
                    ASSERT_TRUE(packet.write(CustomBarLink{BagSlot{"bag", 0}, {}}));
                } else {
                    ASSERT_TRUE(packet.write_vlq_u(groupField + 2));
                    auto selected =
                        invalid == 3 ? SelectedActionBarLocation(CustomBarIndex{1})
                                     : SelectedActionBarLocation(static_cast<EssentialItem>(255));
                    ASSERT_TRUE(packet.write(selected));
                }
                ASSERT_TRUE(packet.write_vlq_u(0));
                auto rejected = inventory.read_net_state(packet.take_data(), 0.0f, rules);
                EXPECT_FALSE(rejected);
                EXPECT_EQ(inventory.custom_bar_group(), 0u);
                EXPECT_EQ(inventory.selected_action_bar_location(), SelectedActionBarLocation{});
                auto link = inventory.custom_bar_primary_slot(0);
                ASSERT_TRUE(link);
                EXPECT_FALSE(*link);
                ASSERT_TRUE(inventory.read_net_state(baseline->first, 0.0f, rules));
            }
        }
    });

const GameTestRegistration INVENTORY_DELTA_VISIBILITY(
    "ItemTest", "CachedReplicaInventoryDeltaRespectsRecipient", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->finalize_creation());
        Entity& entity = **player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Slave));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);

        for (bool adminFirst : {false, true}) {
            auto source = NetElementTop<PlayerInventory>::create(root);
            ASSERT_TRUE(source);
            (*source)->set_player(std::ref(**player));
            NetCompatibilityRules privileged(OPEN_PROTOCOL_VERSION, true);
            auto initial = (*source)->write_net_state(0, privileged);
            ASSERT_TRUE(initial);
            auto item = inventory_test_item(**database, "perfectlygenericitem", 2);
            ASSERT_TRUE(item);
            ASSERT_EQ((*source)->set_item(SwapSlot(), std::move(*item)), true);

            // One entity and one starting cursor: only recipient policy may differ.
            HashMap<NetCompatibilityRules, ByteArray> deltas;
            for (bool admin : {adminFirst, !adminFirst}) {
                NetCompatibilityRules rules(OPEN_PROTOCOL_VERSION, admin);
                if (!deltas.contains(rules)) {
                    auto delta = (*source)->write_net_state(initial->second, rules);
                    ASSERT_TRUE(delta);
                    deltas[rules] = std::move(delta->first);
                }
                auto observer = NetElementTop<PlayerInventory>::create(root);
                ASSERT_TRUE(observer);
                ASSERT_TRUE((*observer)->read_net_state(initial->first, 0.0f, rules));
                ASSERT_TRUE((*observer)->read_net_state(deltas[rules], 0.0f, rules));
                auto received = (*observer)->swap_slot_item();
                EXPECT_EQ(received ? received->count() : 0u, admin ? 2u : 0u);
            }
        }
    });

const GameTestRegistration INVENTORY_MUTABLE_TRAVERSAL_AND_NETWORK_NORMALIZE_CONSUMPTION(
    "ItemTest", "InventoryMutableTraversalAndNetworkNormalizeConsumption", [](GameTest& fixture) {
        auto itemDatabase = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(itemDatabase);
        auto masterResult = NetElementTop<PlayerInventory>::create(fixture.root());
        ASSERT_TRUE(masterResult);
        auto& master = **masterResult;
        auto slaveResult = NetElementTop<PlayerInventory>::create(fixture.root());
        ASSERT_TRUE(slaveResult);
        auto& slave = **slaveResult;
        auto itemResult = inventory_test_item(**itemDatabase, "perfectlygenericitem", 2);
        ASSERT_TRUE(itemResult);
        auto item = std::move(*itemResult);
        auto slotResult = inventory_test_bag_slot(fixture.root(), master, item);
        ASSERT_TRUE(slotResult);
        auto bagSlot = *slotResult;
        ASSERT_EQ(master.set_item(bagSlot, item), true);
        {
            auto trash = inventory_test_item(**itemDatabase, "perfectlygenericitem");
            ASSERT_TRUE(trash);
            ASSERT_EQ(master.set_item(TrashSlot(), std::move(*trash)), true);
        }
        ASSERT_TRUE(master.set_custom_bar_primary_slot(0, InventorySlot(bagSlot)));

        auto initial = master.write_net_state();
        ASSERT_TRUE(initial);
        ASSERT_TRUE(slave.read_net_state(initial->first));
        {
            auto current = slave.items_at(bagSlot);
            ASSERT_TRUE(current);
            ASSERT_TRUE(*current);
            EXPECT_EQ((*current)->count(), 2u);
            auto trash = slave.items_at(TrashSlot());
            ASSERT_TRUE(trash);
            EXPECT_TRUE(*trash);
        }

        std::size_t visited = 0;
        ASSERT_TRUE(master.for_each_item([&](InventorySlot const&, std::shared_ptr<Item>& current)
                                             -> std::expected<void, StarException> {
            ++visited;
            EXPECT_TRUE(current->consume(current->count()));
            return {};
        }));
        EXPECT_EQ(visited, 2u);
        EXPECT_EQ(item.use_count(), 1);
        auto masterItems = master.all_items();
        ASSERT_TRUE(masterItems);
        EXPECT_TRUE(masterItems->empty());
        auto delta = master.write_net_state(initial->second);
        ASSERT_TRUE(delta);
        ASSERT_TRUE(slave.read_net_state(delta->first));
        auto slaveItems = slave.all_items();
        ASSERT_TRUE(slaveItems);
        EXPECT_TRUE(slaveItems->empty());
        auto slaveCustomBarPrimarySlot = slave.custom_bar_primary_slot(0);
        ASSERT_TRUE(slaveCustomBarPrimarySlot);
        EXPECT_FALSE(*slaveCustomBarPrimarySlot);

        {
            auto swap = inventory_test_item(**itemDatabase, "perfectlygenericitem");
            ASSERT_TRUE(swap);
            ASSERT_EQ(master.set_item(SwapSlot(), std::move(*swap)), true);
        }
        auto liveSwap = master.write_net_state(delta->second);
        ASSERT_TRUE(liveSwap);
        ASSERT_TRUE(slave.read_net_state(liveSwap->first));
        EXPECT_TRUE(slave.swap_slot_item());
        auto swapAlias = master.swap_slot_item();
        ASSERT_TRUE(swapAlias);
        ASSERT_TRUE(swapAlias->consume(1));
        auto emptySwap = master.write_net_state(liveSwap->second);
        ASSERT_TRUE(emptySwap);
        ASSERT_TRUE(slave.read_net_state(emptySwap->first));
        EXPECT_FALSE(slave.swap_slot_item());
        EXPECT_EQ(swapAlias.use_count(), 1);

        auto restoredResult = PlayerInventory::create(fixture.root());
        ASSERT_TRUE(restoredResult);
        auto& restored = **restoredResult;
        auto stored = master.store();
        ASSERT_TRUE(stored);
        ASSERT_TRUE(restored.load(*stored));
        auto restoredItems = restored.all_items();
        ASSERT_TRUE(restoredItems);
        EXPECT_TRUE(restoredItems->empty());
    });

namespace {

class ReadyCatalogErrorSink : public LogSink {
public:
    ReadyCatalogErrorSink() {
        set_level(LogLevel::Error);
    }
    [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                         LogLevel) override {
        ADD_FAILURE() << "Ready-catalog fixture logged an error: " << message;
        return {};
    }
};

}  // namespace

const GameTestRegistration NESTED_READY_CATALOG(
    "ItemTest", "BuildersAndRebuildersKeepReadyCatalogAcrossNestedServices", [](GameTest& fixture) {
        auto temporaryDirectory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(temporaryDirectory);
        auto directory = std::move(*temporaryDirectory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(directory)); });
        auto overlay = File::relative_to(directory, "assets");
        auto writeAsset = [&](String const& path,
                              String const& contents) -> std::expected<void, StarException> {
            auto absolute = path.starts_with("/");
            if (!absolute)
                return std::unexpected(std::move(absolute.error()));
            String relative = path;
            if (*absolute) {
                auto suffix = path.substr(1);
                if (!suffix)
                    return std::unexpected(std::move(suffix.error()));
                relative = std::move(*suffix);
            }
            auto destination = File::relative_to(overlay, relative);
            auto makeDirectory = File::create_directories(File::dir_name(destination));
            if (!makeDirectory)
                return std::unexpected(std::move(makeDirectory.error()));
            return File::write_file(contents, destination);
        };

        // Reuse the actual fixture's legal species/NPC assets, including their real
        // creation/build scripts. The wrappers add observable nested item consumers.
        auto assetResult = fixture.root().assets();
        ASSERT_TRUE(assetResult);
        auto const& baseAssets = *assetResult;
        String humanPath;
        Json humanConfig;
        auto speciesPaths = baseAssets->scan_extension("species");
        ASSERT_TRUE(speciesPaths);
        for (auto const& assetPath : speciesPaths->get()) {
            auto const& path = assetPath.string();
            auto config = baseAssets->json(path);
            ASSERT_TRUE(config);
            auto kind = config->get_string("kind");
            ASSERT_TRUE(kind);
            if (*kind == "human") {
                humanPath = path;
                humanConfig = std::move(*config);
                break;
            }
        }
        ASSERT_FALSE(humanPath.empty());
        Json npcConfig;
        auto npcPaths = baseAssets->scan_extension("npctype");
        ASSERT_TRUE(npcPaths);
        for (auto const& assetPath : npcPaths->get()) {
            auto const& path = assetPath.string();
            auto config = baseAssets->json(path);
            ASSERT_TRUE(config);
            auto type = config->get_string("type");
            ASSERT_TRUE(type);
            if (*type == "villager") {
                npcConfig = std::move(*config);
                break;
            }
        }
        ASSERT_FALSE(npcConfig.is_null());
        auto creationScripts = humanConfig.get_array("createScripts", {});
        ASSERT_TRUE(creationScripts);
        if (creationScripts->empty())
            creationScripts->push_back("/humanoid/asterbound/create.lua");
        creationScripts->push_back("/readycatalog/create.lua");
        auto buildScripts = humanConfig.get_array("buildScripts", {});
        ASSERT_TRUE(buildScripts);
        if (buildScripts->empty())
            buildScripts->push_back("/humanoid/asterbound/build.lua");
        buildScripts->push_back("/readycatalog/humanoid.lua");
        auto humanWithCreation = humanConfig.set("createScripts", *creationScripts);
        ASSERT_TRUE(humanWithCreation);
        auto humanWithBuild = humanWithCreation->set("buildScripts", *buildScripts);
        ASSERT_TRUE(humanWithBuild);
        humanConfig = std::move(*humanWithBuild);
        auto humanContents = humanConfig.repr();
        ASSERT_TRUE(humanContents);
        ASSERT_TRUE(writeAsset(humanPath, *humanContents));
        auto npcType = npcConfig.set("type", "readycatalognpc");
        ASSERT_TRUE(npcType);
        auto npcHumanoid = npcType->set("humanoidConfig", "/humanoid.config");
        ASSERT_TRUE(npcHumanoid);
        auto npcItems = Json::parse(R"({"override":[[0,[{}]]]})");
        ASSERT_TRUE(npcItems);
        auto npcWithItems = npcHumanoid->set("items", *npcItems);
        ASSERT_TRUE(npcWithItems);
        npcConfig = std::move(*npcWithItems);
        auto npcContents = npcConfig.repr();
        ASSERT_TRUE(npcContents);
        ASSERT_TRUE(writeAsset("/readycatalog/probe.npctype", *npcContents));
        ASSERT_TRUE(writeAsset("/readycatalog/create.lua", R"(
local originalCreate = create
function create(...)
  local identity, parameters, armor = originalCreate(...)
  local descriptor = root.createItem("readycatalogleaf")
  assert(descriptor.name == "readycatalogleaf")
  parameters.readyCreateMarker = root.itemConfig("readycatalogleaf").config.shortdescription
  return identity, parameters, armor
end
)"));
        ASSERT_TRUE(writeAsset("/readycatalog/humanoid.lua", R"(
local originalBuild = build
function build(...)
  local config = originalBuild(...)
  local descriptor = root.createItem("readycatalogleaf")
  assert(descriptor.name == "readycatalogleaf")
  root.setConfiguration("readySpeciesBuild", root.itemConfig("readycatalogleaf").config.shortdescription)
  return config
end
)"));

        ASSERT_TRUE(writeAsset("/_metadata", R"({
    "name":"ready_catalog_fixture",
    "errorHandlers":{"item":["/readycatalog/rebuild.lua"]}
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/leaf.item", R"({
    "itemName":"readycatalogleaf","rarity":"common",
    "shortdescription":"LeafOwner","description":"Ready catalog leaf"
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/built.item", R"({
    "itemName":"readycatalogbuilt","rarity":"common",
    "shortdescription":"Unbuilt","builder":"/readycatalog/build.lua"
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/broken.item", R"({
    "itemName":"readycatalogbroken","rarity":"common",
    "shortdescription":"Unrebuilt","builder":"/readycatalog/broken.lua"
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/broken.lua", R"(
function build()
  error("intentional ready-catalog rebuild")
end
)"));
        ASSERT_TRUE(writeAsset("/readycatalog/probe.treasurepools", R"({
    "readycatalogpool":[[0,{"fill":[{"item":"readycatalogleaf"}],"poolRounds":0}]]
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/probe.collection", R"({
    "name":"readycatalogcollection","type":"item",
    "collectables":{"leaf":{"item":"readycatalogleaf","icon":"/assetmissing.png"}}
  })"));
        auto versioningConfig = baseAssets->json("/versioning.config");
        ASSERT_TRUE(versioningConfig);
        auto updatedVersioning = versioningConfig->set("ReadyCatalog", 1);
        ASSERT_TRUE(updatedVersioning);
        auto versioningContents = updatedVersioning->repr();
        ASSERT_TRUE(versioningContents);
        ASSERT_TRUE(writeAsset("/versioning.config", *versioningContents));
        ASSERT_TRUE(writeAsset("/versioning/ReadyCatalog_0_1.lua", R"(
function update(data)
  return {
    name = root.createItem("readycatalogleaf").name,
    marker = root.itemConfig("readycatalogleaf").config.shortdescription
  }
end
)"));

        String checkNestedServices = R"(
local function checkNestedServices()
  local leaf = root.itemConfig("readycatalogleaf").config.shortdescription
  assert(leaf == "LeafOwner")
  assert(root.createItem("readycatalogleaf").name == "readycatalogleaf")
  local treasure = root.createTreasure("readycatalogpool", 1, 123)
  assert(#treasure == 1 and treasure[1].name == "readycatalogleaf")
  local upgraded = root.loadVersionedJson(
    {id="ReadyCatalog",version=0,content={}}, "ReadyCatalog")
  assert(upgraded.name == "readycatalogleaf" and upgraded.marker == leaf)
  assert(root.collection("readycatalogcollection").name == "readycatalogcollection")
  local collectables = root.collectables("readycatalogcollection")
  assert(#collectables == 1 and collectables[1].title == leaf)
  local variant = root.npcVariant("human", "readycatalognpc", 1, 456)
  assert(variant.humanoidParameters.readyCreateMarker == leaf)
  local portrait = root.npcPortrait("head", "human", "readycatalognpc", 1, 456)
  assert(#portrait > 0)
  assert(root.getConfiguration("readySpeciesBuild") == leaf)
  return leaf
end
)";
        ASSERT_TRUE(writeAsset("/readycatalog/build.lua", checkNestedServices + R"(
function build(directory, config, parameters)
  config.shortdescription = "NestedReady_" .. checkNestedServices()
  parameters.nestedCatalog = "builder"
  return config, parameters
end
)"));
        ASSERT_TRUE(writeAsset("/readycatalog/rebuild.lua", checkNestedServices + R"(
function error(descriptor, message)
  if descriptor.name ~= "readycatalogbroken" then return descriptor end
  assert(string.find(message, "intentional ready%-catalog rebuild"))
  return root.createItem({
    name = "readycatalogleaf",
    count = descriptor.count,
    parameters = {
      shortdescription = "RebuiltReady_" .. checkNestedServices(),
      nestedCatalog = "rebuilder"
    }
  })
end
)"));
        ASSERT_TRUE(writeAsset("/readycatalog/built.recipe", R"({
    "input":[],"output":{"name":"readycatalogbuilt","count":1},
    "groups":[],"collectables":{}
  })"));
        ASSERT_TRUE(writeAsset("/readycatalog/broken.recipe", R"({
    "input":[],"output":{"name":"readycatalogbroken","count":1},
    "groups":[],"collectables":{}
  })"));

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto createdRoot = Root::create(settings);
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        root.logger().add_sink(std::make_shared<ReadyCatalogErrorSink>());

        // These strings are recorded by the INITIAL recipe scan while the Root has
        // not published ItemDatabase. A later db.item() alone could hide a fallback.
        auto databaseResult = root.content().get<ItemDatabase>();
        ASSERT_TRUE(databaseResult);
        auto const& database = *databaseResult;
        auto builtRecipes = database->recipes_for_output_item("readycatalogbuilt");
        ASSERT_EQ(builtRecipes.size(), 1u);
        EXPECT_EQ(builtRecipes.begin()->guiFilterString.contains("nestedready_leafowner"), true);
        auto rebuiltRecipes = database->recipes_for_output_item("readycatalogbroken");
        ASSERT_EQ(rebuiltRecipes.size(), 1u);
        EXPECT_EQ(rebuiltRecipes.begin()->guiFilterString.contains("rebuiltready_leafowner"), true);
        auto builtResult = inventory_test_item(*database, "readycatalogbuilt");
        ASSERT_TRUE(builtResult);
        auto const& built = *builtResult;
        ASSERT_TRUE(built);
        EXPECT_EQ(built->name(), "readycatalogbuilt");
        EXPECT_EQ(built->friendly_name(), "NestedReady_LeafOwner");
        EXPECT_EQ(built->parameters().get_string("nestedCatalog"), "builder");
        auto rebuiltResult = inventory_test_item(*database, "readycatalogbroken", 3);
        ASSERT_TRUE(rebuiltResult);
        auto const& rebuilt = *rebuiltResult;
        ASSERT_TRUE(rebuilt);
        EXPECT_EQ(rebuilt->name(), "readycatalogleaf");
        EXPECT_EQ(rebuilt->count(), 3u);
        EXPECT_EQ(rebuilt->friendly_name(), "RebuiltReady_LeafOwner");
        EXPECT_EQ(rebuilt->parameters().get_string("nestedCatalog"), "rebuilder");
        auto collections = root.content().get<CollectionDatabase>();
        ASSERT_TRUE(collections);
        auto leaf = (*collections)->collectable("readycatalogcollection", "leaf");
        ASSERT_TRUE(leaf);
        EXPECT_EQ(leaf->title, "LeafOwner");
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        auto marker = (*configuration)->get("readySpeciesBuild");
        ASSERT_TRUE(marker);
        EXPECT_EQ(marker->to_string(), "LeafOwner");
    });

namespace {

void with_treasure_assets(GameTest& fixture, std::initializer_list<std::pair<String, String>> files,
                          auto const& run) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory) << directory.error().what();
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    for (auto const& [name, contents] : files)
        ASSERT_TRUE(File::write_file(contents, File::relative_to(overlay, name))) << name.utf8();

    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile.reset();
    settings.logDirectory.reset();
    settings.logFile.reset();
    settings.includeUGC = false;
    auto root = Root::create(std::move(settings));
    ASSERT_TRUE(root) << root.error().what();
    run(**root, overlay);
}

Json treasure_descriptor_json(String const& name, std::uint64_t count,
                              Json parameters = JsonObject{}) {
    return JsonObject{{"name", name}, {"count", count}, {"parameters", std::move(parameters)}};
}

Json treasure_descriptors(List<std::shared_ptr<Item>> const& items) {
    JsonArray descriptors;
    for (auto const& item : items)
        descriptors.push_back(item ? item->descriptor().to_json() : Json());
    return descriptors;
}

constexpr char TREASURE_PLAIN_ITEM[] = R"({
  "itemName":"treasureplainprobe","rarity":"common","maxStack":20
})";

const GameTestRegistration TREASURE_PARSED_NAMES_AND_ROUNDS(
    "TreasureDatabaseTest", "ParsedNamesAndPoolRoundsPreserveLegacyTypes", [](GameTest& fixture) {
        with_treasure_assets(fixture,
                             {{"treasure-plain.item", TREASURE_PLAIN_ITEM},
                              {"treasure-contract.treasurepools", R"({
  "treasureDefault":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}]}]],
  "treasureScalarFraction":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":2.75}]],
  "treasureArrayFraction":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":[[1,2.75]]}]],
  "treasureScalarRounding":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":1.99999999}]],
  "treasureArrayTruncation":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":[[1,1.99999999]]}]],
  "treasureScalarNegative":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":-2.75}]],
  "treasureArrayNegative":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":[[1,-2.75]]}]],
  "treasureScalarZero":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":0}]],
  "treasureArrayZero":[[0,{"pool":[{"weight":1,"item":"treasureplainprobe"}],"poolRounds":[[1,0]]}]],
  "treasureScalarBoundaries":[[0,{"poolRounds":2147483647}],[1,{"poolRounds":-2147483648.75}]],
  "treasureArrayBoundaries":[[0,{"poolRounds":[[1,2147483647.75],[1,-2147483648.75]]}]],
  "treasureZeroCount":[[0,{"fill":[{"item":["treasureplainprobe",0]}]}]]
})"}},
                             [](Root& root, String const& overlay) {
                                 auto database = root.content().construct<TreasureDatabase>();
                                 ASSERT_TRUE(database) << database.error().what();
                                 std::pair<String, std::size_t> const cases[] =
                                     {{"treasureDefault", 1},         {"treasureScalarFraction", 2},
                                      {"treasureArrayFraction", 2},   {"treasureScalarRounding", 2},
                                      {"treasureArrayTruncation", 1}, {"treasureScalarNegative", 0},
                                      {"treasureArrayNegative", 0},   {"treasureScalarZero", 0},
                                      {"treasureArrayZero", 0}};
                                 for (auto const& [name, expectedRounds] : cases) {
                                     SCOPED_TRACE(name.utf8());
                                     auto generated = (*database)->create_treasure(name, 1, 123);
                                     ASSERT_TRUE(generated) << generated.error().what();
                                     EXPECT_EQ(generated->size(), expectedRounds);
                                 }
                                 auto zeroCount =
                                     (*database)->create_treasure("treasureZeroCount", 1, 123);
                                 ASSERT_TRUE(zeroCount) << zeroCount.error().what();
                                 EXPECT_EQ(treasure_descriptors(*zeroCount),
                                           Json(JsonArray{
                                               treasure_descriptor_json("treasureplainprobe", 0)}));

                                 // Rewrite the same indexed asset between cases so each malformed entry is read
                                 // by the real parser and diagnosed independently.
                                 auto path =
                                     File::relative_to(overlay, "treasure-contract.treasurepools");
                                 for (String const& entries :
                                      StringList{R"("fill":[{"item":null}])",
                                                 R"("fill":[{"item":{"name":""}}])",
                                                 R"("pool":[{"weight":1,"item":null}])",
                                                 R"("pool":[{"weight":1,"item":""}])"}) {
                                     SCOPED_TRACE(entries.utf8());
                                     String text =
                                         R"({"treasureInvalidName":[[0,{)" + entries + "}]]}";
                                     ASSERT_TRUE(File::write_file(text, path));
                                     ASSERT_TRUE(
                                         root.reload_changed({"/treasure-contract.treasurepools"}));
                                     auto invalid = root.content().construct<TreasureDatabase>();
                                     ASSERT_FALSE(invalid);
                                     std::string_view const error = invalid.error().what();
                                     EXPECT_TRUE(error.contains("treasureInvalidName")) << error;
                                     EXPECT_TRUE(error.contains("/treasure-contract.treasurepools"))
                                         << error;
                                 }
                                 for (String const& rounds :
                                      StringList{"null", "true", R"("2")", "2147483648",
                                                 "-2147483649", "1e39", "[[1,2147483648]]",
                                                 "[[1,-2147483649]]", "[[1,1e20]]", R"([[1,"2"]])",
                                                 "[[1]]"}) {
                                     SCOPED_TRACE(rounds.utf8());
                                     String text =
                                         R"({"treasureInvalidRounds":[[0,{"poolRounds":)" + rounds +
                                         "}]]}";
                                     ASSERT_TRUE(File::write_file(text, path));
                                     ASSERT_TRUE(
                                         root.reload_changed({"/treasure-contract.treasurepools"}));
                                     EXPECT_FALSE(root.content().construct<TreasureDatabase>());
                                 }
                             });
    });

const GameTestRegistration TREASURE_FIXED_SEED(
    "TreasureDatabaseTest", "FixedSeedGenerationPreservesLevelOrderAndDedupStages",
    [](GameTest& fixture) {
        with_treasure_assets(fixture,
                             {{"treasure-plain.item", TREASURE_PLAIN_ITEM},
                              {"treasure-contract.item", R"({
  "itemName":"treasurebuilderprobe","rarity":"common","maxStack":20,
  "builder":"/treasure-contract.lua"
})"},
                              {"treasure-contract.lua", R"(
function build(directory, config, parameters, level, seed)
  local calls = root.getConfiguration("treasureBuilderCalls")
  calls[#calls + 1] = {tag = parameters.tag or "unmarked", seed = seed % 65536, level = level}
  root.setConfiguration("treasureBuilderCalls", calls)
  return config, {kind = parameters.kind}
end
)"},
                              {"treasure-contract.treasurepools", R"({
  "treasureOrdered":[
    [0,{
      "allowDuplication":false,
      "levelVariance":[0.25,0.75],
      "fill":[
        {"item":["treasurebuilderprobe",2,{"kind":"same","tag":"fill-first"}]},
        {"item":["treasurebuilderprobe",7,{"kind":"same","tag":"fill-duplicate"}]},
        {"pool":"treasureFillChild"}
      ],
      "pool":[
        {"weight":2,"item":["treasurebuilderprobe",11,{"kind":"same"}]},
        {"weight":3,"item":["treasurebuilderprobe",9,{"kind":"tail","tag":"tail"}]},
        {"weight":4,"item":["treasurebuilderprobe",5,{"kind":"same","tag":"weighted"}]},
        {"weight":1,"pool":"treasureWeightedChild"}
      ],
      "poolRounds":7
    }],
    [2,{"fill":[{"item":["treasureplainprobe",4]}]}]
  ],
  "treasureFillChild":[[0,{"fill":[
    {"item":["treasurebuilderprobe",6,{"kind":"same","tag":"fill-child-duplicate"}]},
    {"item":["treasurebuilderprobe",3,{"kind":"fill-child","tag":"fill-child"}]}
  ]}]],
  "treasureWeightedChild":[[0,{"fill":[
    {"item":["treasurebuilderprobe",8,{"kind":"same","tag":"weighted-child-duplicate"}]},
    {"item":["treasurebuilderprobe",4,{"kind":"weighted-child","tag":"weighted-child"}]}
  ]}]]
})"}},
                             [](Root& root, String const&) {
                                 constexpr std::uint64_t SEED = 123;
                                 constexpr float LEVEL = 2;
                                 auto configuration = root.configuration();
                                 ASSERT_TRUE(configuration) << configuration.error().what();
                                 ASSERT_TRUE(
                                     (*configuration)->set("treasureBuilderCalls", JsonArray{}));
                                 auto database = root.content().get<TreasureDatabase>();
                                 ASSERT_TRUE(database) << database.error().what();

                                 // At exactly the second entry's start level the preceding entry still wins.
                                 auto generated =
                                     (*database)->create_treasure("treasureOrdered", LEVEL, SEED);
                                 ASSERT_TRUE(generated) << generated.error().what();
                                 auto built = [](String const& kind, std::uint64_t count) {
                                     return treasure_descriptor_json("treasurebuilderprobe", count,
                                                                     JsonObject{{"kind", kind}});
                                 };
                                 EXPECT_EQ(treasure_descriptors(*generated),
                                           Json(JsonArray{built("same", 2), built("fill-child", 3),
                                                          built("same", 5),
                                                          built("weighted-child", 4),
                                                          built("tail", 9)}));

                                 auto above =
                                     (*database)->create_treasure("treasureOrdered",
                                                                  std::nextafter(LEVEL, 3.0f),
                                                                  SEED);
                                 ASSERT_TRUE(above) << above.error().what();
                                 EXPECT_EQ(treasure_descriptors(*above),
                                           Json(JsonArray{
                                               treasure_descriptor_json("treasureplainprobe", 4)}));

                                 // Fill and child results dedup after builders run. Direct weighted entries
                                 // dedup before build: round 0's configured form matches the first fill result,
                                 // and rounds 2, 4, 5 also skip without consuming an item seed.
                                 auto fillLevel = [&](int mix) {
                                     return LEVEL + 0.25f +
                                            static_random_float(SEED, mix, "FillLevelVariance") *
                                                0.5f;
                                 };
                                 auto poolLevel = [&](int round) {
                                     return LEVEL + 0.25f +
                                            static_random_float(static_random_u64(SEED, round,
                                                                                  "TreasureLevelSee"
                                                                                  "dMixer"),
                                                                "PoolLevelVariance") *
                                                0.5f;
                                 };
                                 auto weightedChildSeed =
                                     static_random_u64(SEED, 3, "TreasureSeedRecursion");
                                 struct Call {
                                     String tag;
                                     std::uint64_t seed;
                                     float level;
                                 };
                                 Call const expected[] =
                                     {{"fill-first", SEED + 2, fillLevel(1)},
                                      {"fill-duplicate", SEED + 4, fillLevel(3)},
                                      {"fill-child-duplicate", SEED + 7, LEVEL},
                                      {"fill-child", SEED + 9, LEVEL},
                                      {"weighted", SEED + 6, poolLevel(1)},
                                      {"weighted-child-duplicate", weightedChildSeed + 2, LEVEL},
                                      {"weighted-child", weightedChildSeed + 4, LEVEL},
                                      {"tail", SEED + 7, poolLevel(6)}};
                                 auto calls = (*configuration)
                                                  ->get("treasureBuilderCalls")
                                                  .and_then([](Json const& value) {
                                                      return value.to_array();
                                                  });
                                 ASSERT_TRUE(calls) << calls.error().what();
                                 ASSERT_EQ(calls->size(), std::size(expected));
                                 for (std::size_t i = 0; i < calls->size(); ++i) {
                                     SCOPED_TRACE(i);
                                     auto const& call = (*calls)[i];
                                     EXPECT_EQ(call.get_string("tag"), expected[i].tag);
                                     EXPECT_EQ(call.get_uint("seed"), expected[i].seed % 65536);
                                     auto level = call.get_float("level");
                                     ASSERT_TRUE(level) << level.error().what();
                                     EXPECT_NEAR(*level, expected[i].level, 1e-6f);
                                 }
                             });
    });

const GameTestRegistration TREASURE_BAG_AND_CYCLES(
    "TreasureDatabaseTest", "PoolReuseCyclesAndBagOverflowPreserveSideEffects",
    [](GameTest& fixture) {
        with_treasure_assets(fixture,
                             {{"treasure-bag.item", R"({
  "itemName":"treasurebagstack","rarity":"common","maxStack":5
})"},
                              {"treasure-contract.treasurepools", R"({
  "treasureSiblings":[[0,{"fill":[{"pool":"treasureBagChild"},{"pool":"treasureBagChild"}]}]],
  "treasureBagChild":[[0,{"fill":[
    {"item":["treasurebagstack",3]},
    {"item":["treasurebagstack",2,{"mark":"other"}]}
  ]}]],
  "treasureCycleStart":[[0,{"fill":[{"item":["treasurebagstack",3]},{"pool":"treasureCycleNext"}]}]],
  "treasureCycleNext":[[0,{"pool":[{"weight":1,"pool":"treasureCycleStart"}]}]]
})"}},
                             [](Root& root, String const&) {
                                 constexpr std::uint64_t SEED = 123;
                                 auto treasure = root.content().get<TreasureDatabase>();
                                 ASSERT_TRUE(treasure) << treasure.error().what();
                                 auto plain = [](std::uint64_t count) {
                                     return treasure_descriptor_json("treasurebagstack", count);
                                 };
                                 auto other =
                                     treasure_descriptor_json("treasurebagstack", 2,
                                                              JsonObject{{"mark", "other"}});
                                 auto siblings =
                                     (*treasure)->create_treasure("treasureSiblings", 1, SEED);
                                 ASSERT_TRUE(siblings) << siblings.error().what();
                                 EXPECT_EQ(treasure_descriptors(*siblings),
                                           Json(JsonArray{plain(3), other, plain(3), other}));

                                 auto catalog = root.content().get<ItemDatabase>();
                                 ASSERT_TRUE(catalog) << catalog.error().what();
                                 auto existing =
                                     inventory_test_item(**catalog, "treasurebagstack", 4);
                                 ASSERT_TRUE(existing && *existing);
                                 auto bag = std::make_shared<ItemBag>(root, 1);
                                 ASSERT_TRUE(bag->set_item(0, *existing));
                                 auto failure =
                                     (*treasure)->fill_with_treasure(bag, "treasureCycleStart", 1,
                                                                     SEED);
                                 ASSERT_FALSE(failure);
                                 EXPECT_TRUE(failure.error().is<TreasureException>());
                                 std::string_view const error = failure.error().what();
                                 EXPECT_TRUE(error.contains("Loop detected")) << error;
                                 EXPECT_TRUE(
                                     error.contains("already contains 'treasureCycleStart'"))
                                     << error;
                                 EXPECT_EQ(bag->item_slots().front(), *existing);
                                 EXPECT_EQ((*existing)->descriptor().to_json(), plain(4));

                                 auto overflow =
                                     (*treasure)->fill_with_treasure(bag, "treasureBagChild", 1,
                                                                     SEED);
                                 ASSERT_TRUE(overflow) << overflow.error().what();
                                 EXPECT_EQ(bag->item_slots().front(), *existing);
                                 EXPECT_EQ((*existing)->descriptor().to_json(), plain(5));
                                 EXPECT_EQ(treasure_descriptors(*overflow),
                                           Json(JsonArray{plain(2), other}));
                             });
    });

}  // namespace

const GameTestRegistration BEAM_PRESENTATION_BOUNDARY(
    "ItemTest", "BeamTransitionsBelongToTicksNotDisplaySampling", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_spawning_enabled(false);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto made = (*factory)->create();
        ASSERT_TRUE(made);
        auto& player = **made;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        ASSERT_TRUE(player.refresh_humanoid());
        Vec2F const origin(1024, 1024);
        ASSERT_TRUE(player.move_to(origin));
        auto tools = ToolUser::create(root);
        ASSERT_TRUE(tools);
        ASSERT_TRUE((*tools)->init(player));
        auto uninitTools = make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto paint = (*database)->item_config("painttool", JsonObject{});
        ASSERT_TRUE(paint);
        // Keep the genuine asset and item implementation; make the cubic overshoot
        // its endpoint, and remove display noise so its geometry is observable.
        auto config = paint->config.set_all(JsonObject{{"nearControlPointElasticity", 1},
                                                       {"farControlPointElasticity", 1},
                                                       {"nearControlPointDistance", 3},
                                                       {"targetSegmentRun", 1},
                                                       {"minBeamLines", 1},
                                                       {"maxBeamLines", 1},
                                                       {"maxBeamJitter", 0},
                                                       {"minBeamTrans", 0},
                                                       {"maxBeamTrans", 1},
                                                       {"beamTransDev", 0}});
        ASSERT_TRUE(config);
        auto item = PaintingBeamTool::create(root, *config, paint->directory, paint->parameters);
        ASSERT_TRUE(item);
        BeamItem& beam = **item;
        auto pointAt = [](Vec2F const& start, Vec2F const& end, float t) {
            float u = 1 - t;
            // Independent Bernstein form for controls {start, 3*(end-start), end, end}.
            return start * (u * u * u) + (end - start) * (9 * u * u * t) +
                   end * ((3 * u + t) * t * t);
        };

        struct Events : NullRenderCallback {
            std::vector<std::tuple<Vec2F, Vec2F, Color>> particles;
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (particle.type == Particle::Type::Ember && particle.timeToLive == 0.25f)
                    particles.emplace_back(particle.position, particle.velocity, particle.color);
                return {};
            }
        };
        NullRenderCallback discard;
        std::vector<std::tuple<Vec2F, Vec2F, Color>> baseline;
        std::uint64_t baselineRandom = 0;
        constexpr float DT = 1.f / 60;
        for (unsigned displayCalls : {0u, 1u, 7u}) {
            SCOPED_TRACE(displayCalls);
            ASSERT_TRUE((*tools)->set_items({}, {}));
            ASSERT_TRUE((*tools)->set_items(*item, {}));
            constexpr float RANGE = 25;
            beam.set_range(RANGE);
            player.aim(origin + Vec2F(5, 0));
            // Equipping deliberately triggers the real item's cooldown. Advance
            // fixed ticks through it before requiring a visible painting beam.
            unsigned equipTicks = (unsigned)std::ceil((*item)->cooldown_time() / DT) + 1;
            for (unsigned i = 0; i != equipTicks; ++i)
                ASSERT_TRUE((*tools)->tick(DT, false, {}));
            auto warm = beam.non_rotated_drawables();
            ASSERT_TRUE(warm);
            ASSERT_FALSE(warm->empty());
            auto first = std::find_if(warm->begin(), warm->end(),
                                      [](Drawable const& d) { return d.is_line(); });
            ASSERT_NE(first, warm->end());
            auto const start = first->line_part().line.min();
            auto const end = center_of_tile(origin + Vec2F(5, 0)) - player.position();
            float length = 0;
            Vec2F previous = start;
            for (int i = 1; i <= 512; ++i) {
                auto point = pointAt(start, end, static_cast<float>(i) / 512);
                length += (point - previous).magnitude();
                previous = point;
            }
            auto opacity = beam.get_appropriate_opacity();
            ASSERT_TRUE(opacity);
            EXPECT_NEAR(*opacity, 1 - length / RANGE, .002f);
            // Three stripes per segment, no jitter. The first display vertex is
            // uniformly spaced in parameter even though the cubic doubles back.
            auto const stripes = std::distance(first, warm->end());
            ASSERT_EQ(stripes % 3, 0);
            ASSERT_GT(stripes, 3);
            auto const vertex = pointAt(start, end, 1.f / static_cast<float>(stripes / 3 + 1));
            EXPECT_LT((first->line_part().line.max() - vertex).magnitude(), .001f);
            ASSERT_TRUE(player.collect_render_events(discard));

            // This private Root has no UniverseServer/background simulation threads.
            constexpr std::uint64_t SEED = 0x4245414d5449434b;
            root.random().seed(SEED);
            RandomSource untouched(SEED);
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_FALSE(sampled->empty());
            }
            EXPECT_EQ(root.random().next_u64(), untouched.next_u64());

            // Changing input is not itself a beam tick. Display sampling must neither
            // observe the future transition nor enqueue its leftovers.
            player.aim(origin + Vec2F(20, 0));
            auto const farEnd = center_of_tile(origin + Vec2F(20, 0)) - player.position();
            ASSERT_LT(farEnd.magnitude(), RANGE);
            auto hand =
                player.hand_position(ToolHand::Primary,
                                     (beam.fire_position() - beam.hand_position()) / TILE_PIXELS);
            ASSERT_TRUE(hand);
            ASSERT_LT((farEnd - *hand).magnitude(), RANGE);  // the chord alone would stay in range
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_FALSE(sampled->empty());
            }
            Events events;
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_TRUE(events.particles.empty());
            EXPECT_EQ(root.random().next_u64(), untouched.next_u64());

            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_TRUE(sampled->empty());
            }
            ASSERT_TRUE(player.collect_render_events(events));
            ASSERT_GT(events.particles.size(), 4u);
            // At targetSegmentRun=1 the broken beam deposits approximately two
            // particles per tile of arc. Chords may shorten across the turnaround.
            auto previousParticle = player.position() + *hand;
            float furthestX = previousParticle[0];
            for (auto const& particle : events.particles) {
                auto const& point = std::get<0>(particle);
                EXPECT_LE((point - previousParticle).magnitude(), .53f);
                furthestX = std::max(furthestX, point[0]);
                previousParticle = point;
            }
            EXPECT_NEAR((std::get<0>(events.particles.front()) - (player.position() + *hand))
                            .magnitude(),
                        .5f, .03f);
            EXPECT_GT(furthestX, player.position()[0] + farEnd[0] + 4);
            EXPECT_NEAR((previousParticle - (player.position() + farEnd)).magnitude(), 1.f, .05f);
            auto count = events.particles.size();
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_EQ(events.particles.size(), count);
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_EQ(events.particles.size(), count);
            auto nextRandom = root.random().next_u64();
            if (displayCalls == 0) {
                baseline = events.particles;
                baselineRandom = nextRandom;
            } else {
                EXPECT_EQ(events.particles, baseline);
                EXPECT_EQ(nextRandom, baselineRandom);
            }

            // A hidden tick clears the prior visible range state, not a deferred
            // transition waiting for a later display/reveal.
            player.aim(origin + Vec2F(2, 0));
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            (*tools)->suppress_items(true);
            player.aim(origin + Vec2F(20, 0));
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            (*tools)->suppress_items(false);
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            Events revealed;
            ASSERT_TRUE(player.collect_render_events(revealed));
            EXPECT_TRUE(revealed.particles.empty());
        }
    });

namespace {
void with_scripted_item_owner(GameTest& fixture, String const& script,
                              std::invocable<Root&, Player&> auto&& test) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directories(overlay));
    ASSERT_TRUE(File::write_file(script, File::relative_to(overlay, "active-item-test.lua")));
    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(*directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.logLevel = LogLevel::Error;
    settings.includeUGC = false;
    auto createdRoot = Root::create(std::move(settings));
    ASSERT_TRUE(createdRoot);
    auto& root = **createdRoot;
    auto storage = File::ephemeral_file(root.random());
    ASSERT_TRUE(storage);
    auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
    ASSERT_TRUE(world) << world.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
    (*world)->set_spawning_enabled(false);
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto made = (*factory)->create();
    ASSERT_TRUE(made);
    auto& player = **made;
    ASSERT_TRUE(player.finalize_creation());
    auto uuid = player.uuid();
    ASSERT_TRUE(uuid);
    auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
    ASSERT_TRUE(context);
    player.set_client_context(*context);
    Entity& entity = player;
    ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
    auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
    ASSERT_TRUE(player.refresh_humanoid());
    ASSERT_TRUE(player.move_to(Vec2F(1024, 1024)));
    test(root, player);
}
}  // namespace

const GameTestRegistration TOOL_HAND_GEOMETRY(
    "ToolUserTest", "DamageAndShieldGeometryFollowEquippedHands", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  local hand = activeItem.hand()
  local x = hand == "primary" and 0 or 8
  activeItem.setDamageSources({{damage=3, line={{x,0},{x,2}}, damageSourceKind=hand}})
  activeItem.setShieldPolys({{{x,0},{x+2,0},{x+2,2},{x,2}}})
end
)",
                                 [](Root& root, Player& player) {
                                     auto tools = ToolUser::create(root);
                                     ASSERT_TRUE(tools);
                                     EXPECT_FALSE((*tools)->beam_gun_radius());
                                     ASSERT_TRUE((*tools)->init(player));
                                     auto cleanup =
                                         make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
                                     EXPECT_TRUE((*tools)->beam_gun_radius());

                                     Json config = JsonObject{{"itemName", "handgeometry"},
                                                              {"rarity", "common"},
                                                              {"animation", JsonObject{}},
                                                              {"scripts",
                                                               JsonArray{"/active-item-test.lua"}}};
                                     auto primary =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     auto alt = ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(primary && alt);
                                     ASSERT_TRUE((*tools)->set_items(*primary, *alt));
                                     auto sources = (*tools)->damage_sources();
                                     ASSERT_TRUE(sources);
                                     ASSERT_EQ(sources->size(), 2u);
                                     EXPECT_EQ((*sources)[0].damageSourceKind, "primary");
                                     EXPECT_EQ((*sources)[1].damageSourceKind, "alt");

                                     auto checkHit = [&](float x, bool expected) {
                                         auto origin = player.position() + Vec2F(x, 0);
                                         DamageSource source;
                                         source.damageArea =
                                             Line2F(origin + Vec2F(0, -1), origin + Vec2F(0, 3));
                                         auto hit = (*tools)->query_shield_hit(source);
                                         ASSERT_TRUE(hit) << hit.error().what();
                                         EXPECT_EQ(*hit, expected);
                                     };
                                     checkHit(1, true);
                                     checkHit(9, true);
                                     checkHit(5, false);
                                     ASSERT_TRUE((*tools)->set_items({}, *alt));
                                     checkHit(1, false);
                                     checkHit(9, true);
                                     (*tools)->suppress_items(true);
                                     checkHit(9, false);
                                     ASSERT_TRUE((*tools)->uninit());
                                     cleanup.release();
                                     EXPECT_FALSE((*tools)->beam_gun_radius());
                                 });
    });

const GameTestRegistration ACTIVE_ITEM_SHIELD_DEBUG(
    "ItemTest", "ActiveItemShieldDebugRequiresObservedClient", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  activeItem.setShieldPolys({{{0,0},{2,0},{0,3}}})
end
)",
                                 [](Root& root, Player& player) {
                                     Json const config =
                                         JsonObject{{"itemName", "shielddebug"},
                                                    {"rarity", "common"},
                                                    {"animation", JsonObject{}},
                                                    {"scripts",
                                                     JsonArray{"/active-item-test.lua"}}};
                                     auto master =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(master);
                                     ASSERT_TRUE((*master)->init(player, ToolHand::Primary));
                                     auto releaseMaster =
                                         make_scope_exit([&] { EXPECT_TRUE((*master)->uninit()); });

                                     auto& logger = root.spatial_logger();
                                     auto wasObserved = logger.observed();
                                     auto restoreLogger =
                                         make_scope_exit([&] { logger.set_observed(wasObserved); });
                                     logger.get_lines("world", true);
                                     logger.set_observed(true);
                                     ASSERT_TRUE((*master)->update(0, FireMode::None, false, {}));
                                     EXPECT_TRUE(logger.get_lines("world", true).empty());

                                     // Join the existing server with a headless client and transfer the item's
                                     // real network state to a replica held by a client-world player.
                                     auto world = player.world();
                                     ASSERT_TRUE(world);
                                     auto server = as_ref<WorldServer>(world->get());
                                     ASSERT_TRUE(server);
                                     auto universe =
                                         UniverseClient::create(root, {}, {},
                                                                root.to_storage_path("client"));
                                     ASSERT_TRUE(universe) << universe.error().what();
                                     auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID,
                                                                       **universe);
                                     ASSERT_TRUE(client) << client.error().what();
                                     auto closeClient =
                                         make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
                                     auto accepted =
                                         server->get().add_client(MIN_CLIENT_CONNECTION_ID,
                                                                  SpawnTargetPosition(
                                                                      Vec2F(31, 42)),
                                                                  true);
                                     ASSERT_TRUE(accepted && *accepted);
                                     auto start = server->get().get_outgoing_packets(
                                         MIN_CLIENT_CONNECTION_ID);
                                     ASSERT_TRUE(start);
                                     ASSERT_TRUE((*client)->handle_incoming_packets(*start));

                                     auto factory = root.content().get<PlayerFactory>();
                                     ASSERT_TRUE(factory);
                                     auto owner = (*factory)->create();
                                     ASSERT_TRUE(owner);
                                     ASSERT_TRUE((*owner)->finalize_creation());
                                     Entity& entity = **owner;
                                     ASSERT_TRUE(entity.init(**client, 101, EntityMode::Slave));
                                     auto releaseOwner =
                                         make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
                                     ASSERT_TRUE((*owner)->move_to(Vec2F(31, 42)));
                                     auto replica =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(replica);
                                     ASSERT_TRUE((*replica)->init(**owner, ToolHand::Primary));
                                     auto releaseReplica = make_scope_exit(
                                         [&] { EXPECT_TRUE((*replica)->uninit()); });
                                     DataStreamBuffer wire;
                                     ASSERT_TRUE((*master)->net_store(wire));
                                     ASSERT_TRUE(wire.seek(0));
                                     ASSERT_TRUE((*replica)->net_load(wire, {}));

                                     PolyF expected{{0, 0}, {2, 0}, {0, 3}};
                                     expected.translate((*owner)->position());
                                     for (bool observed : {false, true, false, true}) {
                                         logger.set_observed(observed);
                                         auto updated =
                                             (*replica)->update(0, FireMode::None, false, {});
                                         ASSERT_TRUE(updated) << updated.error().what();
                                         auto lines = logger.get_lines("world", true);
                                         ASSERT_EQ(lines.size(), observed ? expected.sides() : 0u);
                                         for (std::size_t i = 0; i < lines.size(); ++i) {
                                             auto side = expected.side(i);
                                             EXPECT_EQ(lines[i].begin, side.min());
                                             EXPECT_EQ(lines[i].end, side.max());
                                             EXPECT_EQ(lines[i].color, Vec4B(255, 255, 0, 255));
                                         }
                                     }
                                 });
    });

const GameTestRegistration
    ITEM_FORCE_GEOMETRY("ItemTest", "ActiveItemForceRegions", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  local radial = {type="RadialForceRegion", center={2,3}, innerRadius=1, outerRadius=4,
                  targetRadialVelocity=9, controlForce=2}
  local area = {{1,2},{5,2},{1,6}}
  activeItem.setArmAngle(0.7)
  activeItem.setForceRegions({radial})
  activeItem.setItemForceRegions({
    {type="DirectionalForceRegion", polyRegion=area, xTargetVelocity=7, controlForce=2},
    radial,
    {type="GradientForceRegion", polyRegion=area, gradient={{2,3},{4,5}}, baseTargetVelocity=8, baseControlForce=3}
  })
  message.setHandler("clearLocal", function() activeItem.setItemForceRegions(nil) return true end)
end
)",
                                 [](Root& root, Player& player) {
                                     Json config = JsonObject{{"itemName", "forcetest"},
                                                              {"rarity", "common"},
                                                              {"animation", JsonObject{}},
                                                              {"scripts",
                                                               JsonArray{"/active-item-test.lua"}}};
                                     auto item =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(item);
                                     auto empty = (*item)->force_regions();
                                     ASSERT_TRUE(empty);
                                     EXPECT_TRUE(empty->empty());
                                     ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                     auto cleanup = make_scope_exit([&] {
                                         if ((*item)->initialized())
                                             EXPECT_TRUE((*item)->uninit());
                                     });
                                     auto& movement = player.movement_controller();
                                     for (Direction facing : {Direction::Right, Direction::Left}) {
                                         auto state = movement.store_state();
                                         ASSERT_TRUE(state);
                                         auto directed =
                                             state->set("facingDirection", facing == Direction::Left
                                                                               ? Json("left")
                                                                               : Json("right"));
                                         ASSERT_TRUE(directed);
                                         ASSERT_TRUE(movement.load_state(*directed));
                                         ASSERT_EQ(player.facing_direction(), facing);
                                         auto offset =
                                             player.hand_offset(ToolHand::Primary, facing);
                                         ASSERT_TRUE(offset);
                                         auto arm = player.arm_position(ToolHand::Primary, facing,
                                                                        0.7f, *offset);
                                         ASSERT_TRUE(arm);
                                         Vec2F origin = player.position() + *arm;
                                         auto expectedPoint = [&](Vec2F point) {
                                             point = point.rotate(0.7f);
                                             if (facing == Direction::Left)
                                                 point[0] = -point[0];
                                             return origin + point;
                                         };
                                         auto expectedArea = PolyF{{1, 2}, {5, 2}, {1, 6}};
                                         expectedArea.rotate(0.7f);
                                         if (facing == Direction::Left)
                                             expectedArea.flip_horizontal();
                                         expectedArea.translate(origin);
                                         auto regions = (*item)->force_regions();
                                         ASSERT_TRUE(regions) << regions.error().what();
                                         ASSERT_EQ(regions->size(), 4u);
                                         ASSERT_TRUE(std::holds_alternative<RadialForceRegion>(
                                             (*regions)[0]));
                                         EXPECT_EQ(std::get<RadialForceRegion>((*regions)[0])
                                                       .center,
                                                   Vec2F(2, 3));
                                         ASSERT_TRUE(std::holds_alternative<DirectionalForceRegion>(
                                             (*regions)[1]));
                                         auto const& directional =
                                             std::get<DirectionalForceRegion>((*regions)[1]);
                                         EXPECT_EQ(directional.region, expectedArea);
                                         EXPECT_EQ(directional.xTargetVelocity, 7.f);
                                         ASSERT_TRUE(std::holds_alternative<RadialForceRegion>(
                                             (*regions)[2]));
                                         EXPECT_EQ(std::get<RadialForceRegion>((*regions)[2])
                                                       .center,
                                                   expectedPoint({2, 3}));
                                         ASSERT_TRUE(std::holds_alternative<GradientForceRegion>(
                                             (*regions)[3]));
                                         auto const& gradient =
                                             std::get<GradientForceRegion>((*regions)[3]);
                                         EXPECT_EQ(gradient.region, expectedArea);
                                         EXPECT_EQ(gradient.gradient.min(), expectedPoint({2, 3}));
                                         EXPECT_EQ(gradient.gradient.max(), expectedPoint({4, 5}));
                                     }
                                     auto cleared =
                                         (*item)->receive_message("clearLocal", true, {});
                                     ASSERT_TRUE(cleared);
                                     ASSERT_TRUE(*cleared);
                                     ASSERT_TRUE((*item)->uninit());
                                     // World-space data remains available without a hand or owner.
                                     auto detached = (*item)->force_regions();
                                     ASSERT_TRUE(detached) << detached.error().what();
                                     ASSERT_EQ(detached->size(), 1u);
                                     EXPECT_EQ(std::get<RadialForceRegion>(detached->front())
                                                   .center,
                                               Vec2F(2, 3));
                                 });
    });

const GameTestRegistration ACTIVE_ITEM_SCRIPT_RECOVERY(
    "ItemTest", "ActiveItemScriptErrorsStayLocalAndAllowCleanReequip", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
local function visit(hook)
  activeItem.setInstanceValue("lastHook", hook)
  storage.lastHook = hook
  if root.getConfiguration("recoveryItemFailure") == hook then
    error("active-item-recovery:" .. hook)
  end
end
function init()
  message.setHandler("recoveryProbe", function()
    visit("message")
    return true
  end)
  visit("init")
end
function activate() visit("activate") end
function update() visit("update") end
function uninit() visit("uninit") end
)",
                                 [](Root& root, Player& player) {
                                     class RecoveryLogSink final : public LogSink {
                                     public:
                                         std::vector<std::string> records;
                                         std::expected<void, StarException>
                                         log(std::string_view message, LogLevel) override {
                                             records.emplace_back(message);
                                             return {};
                                         }
                                     };
                                     auto sink = std::make_shared<RecoveryLogSink>();
                                     sink->set_level(LogLevel::Error);
                                     root.logger().add_sink(sink);
                                     Json config =
                                         JsonObject{{"itemName", "activeitemrecovery"},
                                                    {"rarity", "common"},
                                                    {"animation", JsonObject{}},
                                                    {"scripts", JsonArray{"/active-item-test.lua"}},
                                                    {"retainScriptStorageInItem", true}};
                                     constexpr float DT = 1.f / 60;
                                     for (String failure :
                                          {String("init"), String("activate"), String("update"),
                                           String("message"), String("uninit")}) {
                                         SCOPED_TRACE(failure.utf8());
                                         auto configuration = root.configuration();
                                         ASSERT_TRUE(configuration);
                                         ASSERT_TRUE(
                                             (*configuration)->set("recoveryItemFailure", failure));
                                         auto item =
                                             ActiveItem::create(root, config, "/", JsonObject{});
                                         ASSERT_TRUE(item);
                                         ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                         auto uninitItem = make_scope_exit([&] {
                                             if ((*item)->initialized())
                                                 EXPECT_TRUE((*item)->uninit());
                                         });
                                         if (failure == "message") {
                                             auto response =
                                                 (*item)->receive_message("recoveryProbe", true,
                                                                          {});
                                             ASSERT_TRUE(response);
                                             EXPECT_FALSE(*response);
                                         }
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         String expectedHook =
                                             failure == "uninit" ? "update" : failure;
                                         EXPECT_EQ((*item)
                                                       ->instance_value("lastHook")
                                                       .and_then([](Json const& value) {
                                                           return value.to_string();
                                                       }),
                                                   expectedHook);
                                         // Storage retention is host work after activate/update. A failed script
                                         // must not prevent it, and the second tick must not re-enter that script.
                                         auto retained = (*item)->instance_value("scriptStorage");
                                         ASSERT_TRUE(retained);
                                         EXPECT_EQ(retained->get_string("lastHook"), expectedHook);
                                         ASSERT_TRUE((*item)->uninit());
                                         EXPECT_FALSE((*item)->initialized());
                                         EXPECT_EQ((*item)
                                                       ->instance_value("lastHook")
                                                       .and_then([](Json const& value) {
                                                           return value.to_string();
                                                       }),
                                                   failure);
                                         std::string marker =
                                             "active-item-recovery:" + failure.utf8();
                                         EXPECT_EQ(std::ranges::
                                                       count_if(sink->records,
                                                                [&](std::string const& record) {
                                                                    return record.find(marker) !=
                                                                           std::string::npos;
                                                                }),
                                                   1);
                                         sink->records.clear();

                                         // Reusing the same item proves uninit removed every callback group even
                                         // after a failed hook; duplicate registration remains a real error.
                                         ASSERT_TRUE(
                                             (*configuration)->set("recoveryItemFailure", "none"));
                                         ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         auto response =
                                             (*item)->receive_message("recoveryProbe", true, {});
                                         ASSERT_TRUE(response);
                                         EXPECT_TRUE(*response);
                                         ASSERT_TRUE((*item)->uninit());
                                         EXPECT_FALSE((*item)->initialized());
                                     }

                                     auto invalid =
                                         ActiveItem::create(root, config, "/",
                                                            JsonObject{{"scriptDelta", "invalid"}});
                                     ASSERT_TRUE(invalid);
                                     EXPECT_FALSE((*invalid)->init(player, ToolHand::Primary));
                                     EXPECT_TRUE((*invalid)->uninit());
                                     EXPECT_FALSE((*invalid)->initialized());
                                 });
    });

namespace {
enum class DispatchHook { Update, Fire, End, Activate };

struct DispatchEvent {
    char item;
    DispatchHook hook;
    FireMode mode = FireMode::None;
    bool edge = false;

    bool operator==(DispatchEvent const&) const = default;
};

class ToolDispatchItem final : public Item, public FireableItem, public ActivatableItem {
    using Result = std::expected<void, StarException>;
public:
    ToolDispatchItem(Root& root, char id, std::vector<DispatchEvent>& events)
        : Item(root),
          id_(id),
          events_(events) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ToolDispatchItem, Item, FireableItem, ActivatableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ToolDispatchItem>();
    }
    std::expected<std::shared_ptr<Item>, StarException> clone() const override {
        return std::make_shared<ToolDispatchItem>(*this);
    }

    Result configure(bool twoHanded) {
        auto item = initialize(JsonObject{{"itemName", "dispatchprobe"},
                                          {"rarity", "common"},
                                          {"inventoryIcon", "/interface/inventory/portrait.png"},
                                          {"maxStack", 4},
                                          {"twoHanded", twoHanded}},
                               "/");
        if (!item)
            return item;
        set_count(4);
        return initialize_fireable(JsonObject{{"fireTime", 0},
                                              {"edgeTrigger", true},
                                              {"fireOnRelease", true},
                                              {"scripts", JsonArray{"/active-item-test.lua"}}});
    }

    Result update(float dt, FireMode fireMode, bool shifting,
                  HashSet<MoveControlType> const& moves) override {
        EXPECT_TRUE(shifting);
        if (auto recorded = record_(DispatchHook::Update, fireMode); !recorded)
            return recorded;
        return FireableItem::update(dt, fireMode, shifting, moves);
    }
    Result fire(FireMode fireMode, bool shifting, bool edge) override {
        EXPECT_TRUE(shifting);
        if (auto fired = FireableItem::fire(fireMode, shifting, edge); !fired)
            return fired;
        return record_(DispatchHook::Fire, fireMode, edge);
    }
    Result end_fire(FireMode fireMode, bool shifting) override {
        EXPECT_TRUE(shifting);
        if (auto ended = FireableItem::end_fire(fireMode, shifting); !ended)
            return ended;
        return record_(DispatchHook::End, fireMode);
    }
    std::expected<bool, StarException> active() const override {
        return active_;
    }
    void set_active(bool active) override {
        active_ = active;
    }
    bool usable() const override {
        return !empty();
    }
    Result activate() override {
        active_ = true;
        return record_(DispatchHook::Activate);
    }

    std::optional<DispatchHook> failOn;
    std::function<Result(DispatchHook)> onHook;
private:
    Result record_(DispatchHook hook, FireMode fireMode = FireMode::None, bool edge = false) {
        events_.get().emplace_back(id_, hook, fireMode, edge);
        if (failOn == hook)
            return std::unexpected(ItemException("dispatch callback failed"));
        if (onHook)
            return onHook(hook);
        return {};
    }

    char id_;
    std::reference_wrapper<std::vector<DispatchEvent>> events_;
    bool active_ = false;
};
}  // namespace

const GameTestRegistration TOOL_USER_FIRING_DISPATCH(
    "ToolUserTest", "FiringDispatchPreservesCallbacksAndEdges", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function fireTriggered()
  assert(item.consume(1))
end
)",
                                 [](Root& root, Player& player) {
                                     using enum DispatchHook;
                                     using enum FireMode;
                                     std::vector<DispatchEvent> events;
                                     auto primary =
                                         std::make_shared<ToolDispatchItem>(root, 'p', events);
                                     auto alt =
                                         std::make_shared<ToolDispatchItem>(root, 'a', events);
                                     auto twoHanded =
                                         std::make_shared<ToolDispatchItem>(root, 't', events);
                                     auto replacement =
                                         std::make_shared<ToolDispatchItem>(root, 'r', events);
                                     ASSERT_TRUE(primary->configure(false));
                                     ASSERT_TRUE(alt->configure(false));
                                     ASSERT_TRUE(twoHanded->configure(true));
                                     ASSERT_TRUE(replacement->configure(false));

                                     auto created = ToolUser::create(root);
                                     ASSERT_TRUE(created);
                                     auto& tools = **created;
                                     ASSERT_TRUE(tools.init(player));
                                     auto uninit =
                                         make_scope_exit([&] { EXPECT_TRUE(tools.uninit()); });
                                     auto expectTick =
                                         [&](std::initializer_list<DispatchEvent> expected,
                                             bool fails = false) {
                                             auto ticked = tools.tick(1.f / 60, true, {});
                                             if (fails) {
                                                 ASSERT_FALSE(ticked);
                                                 EXPECT_TRUE(ticked.error().is<ItemException>());
                                             } else {
                                                 ASSERT_TRUE(ticked) << ticked.error().what();
                                             }
                                             EXPECT_EQ(events,
                                                       std::vector<DispatchEvent>(expected));
                                             events.clear();
                                         };

                                     ASSERT_TRUE(tools.set_items(primary, alt));
                                     tools.begin_primary_fire();
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt, true},
                                                 {'a', Activate}});
                                     tools.end_primary_fire();
                                     expectTick({{'p', Update, None},
                                                 {'a', Update, Primary},
                                                 {'p', End, Primary},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.begin_primary_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.end_primary_fire();
                                     tools.end_alt_fire();
                                     expectTick({{'p', Update, None},
                                                 {'a', Update, None},
                                                 {'p', End, Primary}});
                                     EXPECT_EQ(primary->count(), 2u);
                                     EXPECT_EQ(alt->count(), 4u);

                                     ASSERT_TRUE(tools.set_items(twoHanded, alt));
                                     tools.begin_primary_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.begin_alt_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.end_primary_fire();
                                     expectTick(
                                         {{'t', Update, Alt}, {'t', Fire, Alt}, {'t', Activate}});
                                     tools.end_alt_fire();
                                     expectTick({{'t', Update, None}, {'t', End, Primary}});
                                     EXPECT_EQ(twoHanded->count(), 3u);

                                     tools.begin_primary_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.begin_alt_fire();
                                     tools.cancel_firing();
                                     expectTick({{'t', Update, None}});

                                     ASSERT_TRUE(tools.set_items(primary, alt));
                                     tools.begin_primary_fire();
                                     tools.begin_alt_fire();
                                     alt->failOn = Update;
                                     expectTick({{'p', Update, Primary}, {'a', Update, Primary}},
                                                true);
                                     alt->failOn.reset();
                                     primary->failOn = Fire;
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true}},
                                                true);
                                     primary->failOn.reset();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.end_alt_fire();
                                     alt->failOn = End;
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'a', End, Alt}},
                                                true);
                                     alt->failOn.reset();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate}});
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt, true},
                                                 {'a', Activate}});
                                     tools.end_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'a', End, Alt},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate}});

                                     // Replacement cancels held input, but activation still runs for the new item.
                                     // The old item must survive both the replacement and the activation callbacks.
                                     std::weak_ptr<ToolDispatchItem> oldPrimary = primary;
                                     primary->onHook = [&tools, replacement, alt,
                                                        oldPrimary](DispatchHook hook)
                                         -> std::expected<void, StarException> {
                                         if (hook != Fire)
                                             return {};
                                         auto equipped = tools.set_items(replacement, alt);
                                         EXPECT_FALSE(oldPrimary.expired());
                                         return equipped;
                                     };
                                     replacement->onHook = [oldPrimary](DispatchHook hook)
                                         -> std::expected<void, StarException> {
                                         if (hook == Activate)
                                             EXPECT_FALSE(oldPrimary.expired());
                                         return {};
                                     };
                                     primary.reset();
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'r', Activate}});
                                     EXPECT_TRUE(oldPrimary.expired());
                                 });
    });

const GameTestRegistration COLLECTION_RESOLUTION(
    "CollectionTest", "UnlockRetryLazySourceAndBuilderDirectory", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(File::relative_to(overlay, "probes")));
        auto put = [&](String const& name, String const& contents) {
            return File::write_file(contents, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(put("probes/entries.collection",
                        R"({"name":"probeitems","type":"item","title":"Items","collectables":{
    "tool":{"item":"collectabletesttool"},"blank":{"item":"collectabletesttool","icon":""},"layers":{"item":"collectabletestlayers"},"broken":{"item":123}}})"));
        auto baseAssets = fixture.root().assets();
        ASSERT_TRUE(baseAssets);
        auto png = (*baseAssets)->bytes("/assetmissing.png");
        ASSERT_TRUE(png);
        ASSERT_TRUE(File::write_file(**png, File::relative_to(overlay, "probes/picture.png")));
        ASSERT_TRUE(put(
            "probes/layers.item",
            R"({"itemName":"collectabletestlayers","shortdescription":"Layers","rarity":"Common","inventoryIcon":[]})"));
        ASSERT_TRUE(put("probes/a.collection",
                        R"({"name":"duplicateprobe","title":"A","collectables":{"a":{}}})"));
        ASSERT_TRUE(put("probes/b.collection",
                        R"({"name":"duplicateprobe","title":"B","collectables":{"b":{}}})"));
        ASSERT_TRUE(put(
            "probes/tool.item",
            R"({"itemName":"collectabletesttool","shortdescription":"Tool","rarity":"Common","inventoryIcon":"picture.png","builder":"/probes/build.lua"})"));
        ASSERT_TRUE(put("probes/build.lua", R"(function build(d,c,p)
    root.setConfiguration("collectableFixtureCalls", (root.getConfiguration("collectableFixtureCalls") or 0) + 1)
    return c,p end)"));
        ASSERT_TRUE(put("player.config.patch",
                        R"([{"op":"replace","path":"/collectableUnlock","value":false}])"));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto created = Root::create(std::move(settings));
        ASSERT_TRUE(created);
        auto& root = **created;
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto db = root.content().get<CollectionDatabase>();
        ASSERT_TRUE(db);
        auto config = root.configuration();
        ASSERT_TRUE(config);
        ASSERT_TRUE((*config)->set("collectableFixtureCalls", 0));
        auto tool = (*db)->collectable("probeitems", "tool");
        ASSERT_TRUE(tool) << tool.error().what();
        EXPECT_EQ(tool->icon, String("/probes/picture.png"));
        EXPECT_EQ((*config)->get("collectableFixtureCalls"), Json(1));
        auto blank = (*db)->collectable("probeitems", "blank");
        ASSERT_TRUE(blank);
        EXPECT_TRUE(blank->icon.empty());
        auto layers = (*db)->collectable("probeitems", "layers");
        ASSERT_TRUE(layers) << layers.error().what();
        EXPECT_TRUE(layers->icon.empty());
        auto duplicateGroup = (*db)->collection("duplicateprobe");
        ASSERT_TRUE(duplicateGroup);
        auto surviving = (*db)->collectables("duplicateprobe");
        ASSERT_TRUE(surviving);
        ASSERT_EQ(surviving->size(), 1u);
        EXPECT_EQ((*surviving)[0].name, duplicateGroup->title == "A" ? String("a") : String("b"));
        ASSERT_TRUE((*db)->contains("probeitems", "broken"));
        for (unsigned i = 0; i != 2; ++i) {
            auto bad = (*db)->collectable("probeitems", "broken");
            ASSERT_FALSE(bad);
            EXPECT_NE(std::string_view(bad.error().what()).find("/probes/entries.collection"),
                      std::string_view::npos);
        }
        (*player)->pull_queued_messages();
        EXPECT_FALSE((*player)->add_collectable("probeitems", "missing"));
        EXPECT_FALSE((*player)->add_collectable("probeitems", "tool"));
        EXPECT_FALSE((*player)->log().has_collectable("probeitems", "tool"));
        EXPECT_TRUE((*player)->pull_queued_messages().empty());
        ASSERT_TRUE(put(
            "player.config.patch",
            R"([{"op":"replace","path":"/collectableUnlock","value":"<collectable> in <collection>"}])"));
        ASSERT_TRUE(root.hot_reload());
        auto added = (*player)->add_collectable("probeitems", "tool");
        ASSERT_TRUE(added) << added.error().what();
        EXPECT_TRUE(*added);
        auto duplicate = (*player)->add_collectable("probeitems", "tool");
        ASSERT_TRUE(duplicate);
        EXPECT_FALSE(*duplicate);
        EXPECT_EQ((*player)->pull_queued_messages(), List<String>({"Tool in Items"}));
    });

const GameTestRegistration CODEX_ITEM_MESSAGES(
    "ItemTest", "CodexItemPreservesLearningStateOnHintFailure", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
      "id":"codexhintfixture","title":"Codex hint fixture","icon":"/assetmissing.png","contentPages":[]
    })"),
                                     File::relative_to(overlay, "hint.codex")));
        auto patchPath = File::relative_to(overlay, "codex.config.patch");
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":false},
      {"op":"replace","path":"/messages/alreadyKnown","value":false}
    ])"),
                                     patchPath));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto createdPlayer = (*factory)->create();
        ASSERT_TRUE(createdPlayer);
        auto& player = **createdPlayer;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto item = inventory_test_item(**database, "codexhintfixture-codex");
        ASSERT_TRUE(item && *item);
        auto book = as_ref<CodexItem>(**item);
        ASSERT_TRUE(book);
        ASSERT_TRUE(book->get().init(player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE(book->get().uninit()); });
        auto books = player.codexes();
        String const id = "codexhintfixture";
        ASSERT_FALSE(books->contains(id));
        player.pull_queued_messages();
        auto initial = books->revision();
        EXPECT_FALSE(book->get().fire_triggered());
        EXPECT_FALSE(books->contains(id));
        EXPECT_EQ(books->revision(), initial);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        auto assets = root.assets();
        ASSERT_TRUE(assets);
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":"Learned fixture"},
      {"op":"replace","path":"/messages/alreadyKnown","value":false}
    ])"),
                                     patchPath));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(book->get().fire_triggered());
        EXPECT_TRUE(books->contains(id));
        EXPECT_FALSE(books->is_read(id));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned fixture"}));
        ASSERT_TRUE(books->set_read(id, true));
        auto readRevision = books->revision();
        EXPECT_FALSE(book->get().fire_triggered());
        EXPECT_TRUE(books->is_read(id));
        EXPECT_EQ(books->revision(), readRevision);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/messages/learned","value":"Learned fixture"},
      {"op":"replace","path":"/messages/alreadyKnown","value":"Known fixture"}
    ])"),
                                     patchPath));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(book->get().fire_triggered());
        EXPECT_FALSE(books->is_read(id));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known fixture"}));
        auto missingItem =
            inventory_test_item(**database, "codexhintfixture-codex", 1,
                                JsonObject{{"codexId", "missing-codex-hint-fixture"}});
        ASSERT_TRUE(missingItem && *missingItem);
        auto missing = as_ref<CodexItem>(**missingItem);
        ASSERT_TRUE(missing);
        ASSERT_TRUE(missing->get().init(player, ToolHand::Alt));
        auto uninitMissing = make_scope_exit([&] { EXPECT_TRUE(missing->get().uninit()); });
        auto beforeMissing = books->revision();
        ASSERT_TRUE(missing->get().fire_triggered());
        EXPECT_FALSE(books->contains("missing-codex-hint-fixture"));
        EXPECT_EQ(books->revision(), beforeMissing);
        EXPECT_TRUE(player.pull_queued_messages().empty());
    });

const GameTestRegistration BLUEPRINT_LEARNING(
    "ItemTest", "BlueprintLearningConstructsOnlyWhenNeededAndPreservesFailureState",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        auto patchPath = File::relative_to(overlay, "player.config.patch");
        String const validMessages = R"([
      {"op":"replace","path":"/blueprintUnlock","value":"Learned: <ItemName>"},
      {"op":"replace","path":"/blueprintAlreadyKnown","value":"Known: <ItemName>"}
    ])";
        ASSERT_TRUE(File::write_file(validMessages, patchPath));
        ASSERT_TRUE(File::write_file(String(R"({
      "itemName":"blueprintlearningfixture","rarity":"common","maxStack":2
    })"),
                                     File::relative_to(overlay, "learning.blueprint")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto factory = (*root)->content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        auto blueprints = player.blueprints();
        EXPECT_TRUE(player.pull_queued_messages().empty());
        auto descriptor =
            ItemDescriptor::create("perfectlygenericitem", 1,
                                   JsonObject{{"shortdescription", "Blueprint Fixture"},
                                              {"blueprintFixture", true}});
        ASSERT_TRUE(descriptor);
        ASSERT_FALSE(player.blueprint_known(*descriptor));
        auto learned = player.add_blueprint(*descriptor);
        ASSERT_TRUE(learned) << learned.error().what();
        EXPECT_TRUE(*learned);
        EXPECT_TRUE(player.blueprint_known(*descriptor));
        EXPECT_TRUE(blueprints->is_new(*descriptor));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned: Blueprint Fixture"}));

        blueprints->mark_as_read(*descriptor);
        auto knownState = blueprints->to_json();
        auto repeated = player.add_blueprint(*descriptor);
        ASSERT_TRUE(repeated) << repeated.error().what();
        EXPECT_FALSE(*repeated);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), knownState);
        auto shown = player.add_blueprint(*descriptor, true);
        ASSERT_TRUE(shown) << shown.error().what();
        EXPECT_FALSE(*shown);
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known: Blueprint Fixture"}));
        EXPECT_EQ(blueprints->to_json(), knownState);

        // A registered item with invalid instance parameters cannot be constructed,
        // including its perfectlygenericitem fallback. Failed new unlocks must not
        // publish either known or unread blueprint state.
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        ASSERT_TRUE((*database)->has_item("perfectlygenericitem"));
        auto broken = ItemDescriptor::create("perfectlygenericitem", 1,
                                             JsonObject{{"maxStack", "not an integer"},
                                                        {"blueprintFixture", "broken"}});
        ASSERT_TRUE(broken);
        for (bool showFailure : {false, true}) {
            auto before = blueprints->to_json();
            ASSERT_FALSE(player.blueprint_known(*broken));
            auto failed = player.add_blueprint(*broken, showFailure);
            ASSERT_FALSE(failed);
            EXPECT_EQ(blueprints->to_json(), before);
            EXPECT_TRUE(player.pull_queued_messages().empty());
        }

        // A stored blueprint may outlive its item's ability to instantiate. The
        // intentional behavior change is that silently relearning it now succeeds
        // with false rather than surfacing an irrelevant item-factory error.
        blueprints->add(*broken);
        blueprints->mark_as_read(*broken);
        auto brokenKnownState = blueprints->to_json();
        auto silentBroken = player.add_blueprint(*broken);
        ASSERT_TRUE(silentBroken) << silentBroken.error().what();
        EXPECT_FALSE(*silentBroken);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        auto shownBroken = player.add_blueprint(*broken, true);
        EXPECT_FALSE(shownBroken);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        // Invalid notification values are real asset errors, not a counter around
        // json(). The silent known path must not read either notification resource.
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/blueprintUnlock","value":false},
      {"op":"replace","path":"/blueprintAlreadyKnown","value":false}
    ])"),
                                     patchPath));
        ASSERT_TRUE((*root)->hot_reload());
        auto silent = player.add_blueprint(*descriptor);
        ASSERT_TRUE(silent) << silent.error().what();
        EXPECT_FALSE(*silent);
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_FALSE(player.add_blueprint(*descriptor, true));
        EXPECT_TRUE(player.pull_queued_messages().empty());
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        auto nullBlueprint = player.add_blueprint(ItemDescriptor(), true);
        ASSERT_TRUE(nullBlueprint);
        EXPECT_FALSE(*nullBlueprint);
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        // A working item reaches notification formatting; only a successful
        // unlock may consume a blueprint from the real stack.
        auto retryDescriptor =
            ItemDescriptor::create("perfectlygenericitem", 1,
                                   JsonObject{{"shortdescription", "Retry Fixture"},
                                              {"blueprintFixture", "retry"}});
        ASSERT_TRUE(retryDescriptor);
        auto recipeItem = (*database)->item(*retryDescriptor);
        ASSERT_TRUE(recipeItem && *recipeItem);
        EXPECT_EQ((*recipeItem)->friendly_name(), "Retry Fixture");
        auto blueprintItem =
            inventory_test_item(**database, "blueprintlearningfixture", 2,
                                JsonObject{{"recipe", retryDescriptor->to_json()}});
        ASSERT_TRUE(blueprintItem && *blueprintItem);
        auto blueprint = as_ref<BlueprintItem>(**blueprintItem);
        ASSERT_TRUE(blueprint);
        auto& stack = blueprint->get();
        ASSERT_TRUE(stack.init(player, ToolHand::Primary));
        auto uninitItem = make_scope_exit([&] { EXPECT_TRUE(stack.uninit()); });
        ASSERT_EQ(stack.count(), 2u);
        ASSERT_FALSE(player.blueprint_known(*retryDescriptor));
        ASSERT_FALSE(blueprints->is_new(*retryDescriptor));
        auto failedFire = stack.fire_triggered();
        ASSERT_FALSE(failedFire);
        EXPECT_TRUE(failedFire.error().is<JsonException>());
        EXPECT_EQ(stack.count(), 2u);
        EXPECT_FALSE(player.blueprint_known(*retryDescriptor));
        EXPECT_FALSE(blueprints->is_new(*retryDescriptor));
        EXPECT_EQ(blueprints->to_json(), brokenKnownState);
        EXPECT_TRUE(player.pull_queued_messages().empty());

        ASSERT_TRUE(File::write_file(validMessages, patchPath));
        ASSERT_TRUE((*root)->hot_reload());
        auto retried = stack.fire_triggered();
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(stack.count(), 1u);
        EXPECT_TRUE(player.blueprint_known(*retryDescriptor));
        EXPECT_TRUE(blueprints->is_new(*retryDescriptor));
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Learned: Retry Fixture"}));

        auto retriedState = blueprints->to_json();
        auto duplicateFire = stack.fire_triggered();
        ASSERT_TRUE(duplicateFire) << duplicateFire.error().what();
        EXPECT_EQ(stack.count(), 1u);
        EXPECT_EQ(blueprints->to_json(), retriedState);
        EXPECT_EQ(player.pull_queued_messages(), List<String>({"Known: Retry Fixture"}));
    });

const GameTestRegistration ITEM_SCRIPT_LIFECYCLE(
    "ItemTest", "AugmentAndAgingSettleScriptLifecycleBeforeCommittingItems", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({
      "itemName":"lifecycletarget","inventoryIcon":"/assetmissing.png",
      "shortdescription":"Lifecycle target","description":"Script lifecycle target",
      "rarity":"common","maxStack":1000,"itemAgingScripts":["lifecycle.lua"]
    })"),
                                     File::relative_to(overlay, "target.item")));
        ASSERT_TRUE(File::write_file(String(R"(
local function record(stage)
  local key = "lifecycle" .. stage
  root.setConfiguration(key, root.getConfiguration(key) + 1)
end
function init()
  record("Init")
  local options = root.getConfiguration("lifecycleOptions")
  if item then
    assert(item.name() == "lifecycleaugment")
    assert(config.getParameter("lifecycleCallback") == "installed")
  end
  if options.failStage == "init" then error("item-init-marker") end
end
local function run(descriptor)
  record("Invoke")
  local options = root.getConfiguration("lifecycleOptions")
  if options.failStage == "invoke" then error("item-invoke-marker") end
  if options.malformed then return {name = false} end
  if not options.unchanged then descriptor.parameters.lifecycleChanged = true end
  return descriptor
end
function apply(descriptor)
  local changed = run(descriptor)
  if root.getConfiguration("lifecycleOptions").unchanged then return nil end
  return changed, 2
end
function ageItem(descriptor, aging)
  assert(aging == 7.25)
  return run(descriptor)
end
function uninit()
  record("Cleanup")
  if root.getConfiguration("lifecycleOptions").failCleanup then error("item-cleanup-marker") end
end
    )"),
                                     File::relative_to(overlay, "lifecycle.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration);
        struct Case {
            std::string_view stage;
            bool cleanup;
            bool malformed;
            bool unchanged;
        };
        Case const cases[]{{"", false, false, false},       {"init", false, false, false},
                           {"invoke", false, false, false}, {"", true, false, false},
                           {"init", true, false, false},    {"invoke", true, false, false},
                           {"", false, true, false},        {"", false, false, true}};
        for (bool aging : {false, true}) {
            SCOPED_TRACE(aging ? "aging" : "augment");
            for (auto const& test : cases) {
                SCOPED_TRACE(test.stage);
                SCOPED_TRACE(test.cleanup);
                SCOPED_TRACE(test.malformed);
                SCOPED_TRACE(test.unchanged);
                ASSERT_TRUE(
                    (*configuration)
                        ->set("lifecycleOptions", JsonObject{{"failStage", test.stage},
                                                             {"failCleanup", test.cleanup},
                                                             {"malformed", test.malformed},
                                                             {"unchanged", test.unchanged}}));
                for (std::string_view key :
                     {"lifecycleInit", "lifecycleInvoke", "lifecycleCleanup"})
                    ASSERT_TRUE((*configuration)->set(key, 0));
                auto target = inventory_test_item(**database, "lifecycletarget", 4,
                                                  JsonObject{{"original", true}});
                ASSERT_TRUE(target) << target.error().what();
                ASSERT_TRUE(*target);
                auto original = *target;
                auto originalDescriptor = original->descriptor();
                bool scriptFailed = !test.stage.empty() || test.cleanup;
                if (aging) {
                    auto result = (*database)->age_item(*target, 7.25);
                    EXPECT_EQ(result.has_value(), !scriptFailed && !test.malformed);
                    if (result)
                        EXPECT_EQ(*result, !test.unchanged);
                    else if (scriptFailed)
                        EXPECT_TRUE(std::string_view(result.error().what())
                                        .contains(test.stage == "init" ? "item-init-marker"
                                                  : test.stage == "invoke"
                                                      ? "item-invoke-marker"
                                                      : "item-cleanup-marker"));
                } else {
                    auto augment =
                        AugmentItem::create(**root,
                                            JsonObject{{"itemName", "lifecycleaugment"},
                                                       {"inventoryIcon", "/assetmissing.png"},
                                                       {"shortdescription", "Lifecycle augment"},
                                                       {"rarity", "common"},
                                                       {"maxStack", 100},
                                                       {"scripts", JsonArray{"lifecycle.lua"}},
                                                       {"lifecycleCallback", "installed"}},
                                            "/", JsonObject());
                    ASSERT_TRUE(augment) << augment.error().what();
                    ASSERT_EQ((*augment)->set_count(3), 0u);
                    auto result = (*database)->apply_augment(*target, **augment);
                    EXPECT_EQ(result.has_value(), !scriptFailed && !test.malformed);
                    if (result)
                        *target = *result;
                    else if (scriptFailed)
                        EXPECT_TRUE(std::string_view(result.error().what())
                                        .contains(test.stage == "init" ? "item-init-marker"
                                                  : test.stage == "invoke"
                                                      ? "item-invoke-marker"
                                                      : "item-cleanup-marker"));
                    // Even a malformed returned descriptor consumes the requested augment
                    // count, but no Lua lifecycle failure can reach that consumption.
                    EXPECT_EQ((*augment)->count(), !scriptFailed && !test.unchanged ? 1u : 3u);
                }
                bool changed = !scriptFailed && !test.malformed && !test.unchanged;
                ASSERT_TRUE(*target);
                EXPECT_EQ(*target == original, !changed);
                EXPECT_EQ(original->descriptor(), originalDescriptor);
                EXPECT_EQ((*target)->count(), 4u);
                EXPECT_EQ((*target)->parameters().get_bool("lifecycleChanged", false), changed);
                auto initCount = (*configuration)->get("lifecycleInit");
                auto invokeCount = (*configuration)->get("lifecycleInvoke");
                auto cleanupCount = (*configuration)->get("lifecycleCleanup");
                ASSERT_TRUE(initCount);
                ASSERT_TRUE(invokeCount);
                ASSERT_TRUE(cleanupCount);
                EXPECT_EQ(initCount->to_int(), 1);
                EXPECT_EQ(invokeCount->to_int(), test.stage == "init" ? 0 : 1);
                // DisableContext retires failed init/invoke sessions before explicit
                // uninit. A configured second hook failure must not resurrect the hook.
                EXPECT_EQ(cleanupCount->to_int(), test.stage.empty() ? 1 : 0);
            }
        }
    });

const GameTestRegistration OBJECT_CONFIG_DOMAINS(
    "ItemTest", "ObjectConfigPreservesDamageLightingPresenceAndErrorOrder", [](GameTest& fixture) {
        auto originalDatabase = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(originalDatabase);
        auto original = (*originalDatabase)->get_config("perfectlygenericitem");
        ASSERT_TRUE(original) << original.error().what();
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        auto relativeDirectory = AssetPath::directory((*original)->path).substr(1);
        ASSERT_TRUE(relativeDirectory);
        auto objectDirectory = File::relative_to(overlay, *relativeDirectory);
        ASSERT_TRUE(File::create_directories(objectDirectory));
        Json base = (*original)->config;
        for (std::string_view key :
             {"damageTeam", "lightColor", "lightColors", "lightType", "pointLight", "pointBeam",
              "beamAmbience", "flickerPeriod", "flickerMinIntensity", "flickerMaxIntensity",
              "flickerPeriodVariance", "flickerIntensityVariance"}) {
            auto erased = base.erase(key);
            ASSERT_TRUE(erased);
            base = std::move(*erased);
        }
        struct Case {
            std::string_view name;
            JsonObject fields;
            std::string_view firstError;
            std::string_view laterError;
        };
        Case const cases[]{
            {"domainmissing", {}, "", ""},
            {"domaindefaults",
             {{"damageTeam", JsonObject{}},
              {"lightType", Json()},
              {"pointLight", true},
              {"flickerMinIntensity", "ignored without flickerPeriod"}},
             "",
             ""},
            // Avoid the asset patch's non-point normalization while testing explicit type precedence.
            {"domainlighting",
             {{"damageTeam", JsonObject{{"type", "environment"}, {"team", 17}}},
              {"lightColor", JsonArray{10, 20, 30}},
              {"lightColors", false},
              {"lightType", "Spread"},
              {"pointLight", true},
              {"pointBeam", 0.75},
              {"beamAmbience", 0.25},
              {"flickerPeriod", 2.0},
              {"flickerMinIntensity", 0.3},
              {"flickerMaxIntensity", 0.9},
              {"flickerPeriodVariance", 0.1},
              {"flickerIntensityVariance", 0.2}},
             "",
             ""},
            {"domaincolors",
             {{"lightColors", JsonObject{{"warm", JsonArray{40, 50, 60}}}}},
             "",
             ""},
            {"domainteamfirst",
             {{"damageTeam", JsonObject{{"type", "unknown-team-marker"}, {"team", false}}},
              {"lightType", "later-light-marker"}},
             "unknown-team-marker",
             "later-light-marker"},
            {"domainlightfirst",
             {{"lightType", "unknown-light-marker"}, {"pointLight", false}, {"pointBeam", false}},
             "unknown-light-marker",
             ""},
            {"domainbeamfirst",
             {{"pointBeam", false}, {"beamAmbience", "later numeric failure"}},
             "bool",
             "string"},
            {"domainflickerfirst",
             {{"flickerPeriod", false}, {"flickerMinIntensity", "later numeric failure"}},
             "bool",
             "string"},
            {"domainnullteam", {{"damageTeam", Json()}}, "null", ""},
            {"domainnullcolor",
             {{"lightColor", Json()}, {"lightColors", JsonObject{{"warm", JsonArray{1, 2, 3}}}}},
             "null",
             ""}};
        for (auto const& test : cases) {
            auto config = base.set_all(test.fields).and_then([&](Json const& value) {
                return value.set("objectName", test.name);
            });
            ASSERT_TRUE(config);
            auto contents = config->repr();
            ASSERT_TRUE(contents);
            ASSERT_TRUE(
                File::write_file(*contents, File::relative_to(objectDirectory,
                                                              String(test.name) + ".object")));
        }
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ObjectDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        for (auto const& test : cases) {
            SCOPED_TRACE(test.name);
            auto config = (*database)->get_config(test.name);
            if (!test.firstError.empty()) {
                ASSERT_FALSE(config);
                EXPECT_TRUE(config.error().is<ObjectException>());
                EXPECT_TRUE(std::string_view(config.error().what()).contains(test.firstError));
                if (!test.laterError.empty())
                    EXPECT_FALSE(std::string_view(config.error().what()).contains(test.laterError));
                continue;
            }
            ASSERT_TRUE(config) << config.error().what();
            EXPECT_EQ((*config)->name, test.name);
            EXPECT_EQ((*config)->race, (*original)->race);
            EXPECT_EQ((*config)->category, (*original)->category);
            EXPECT_EQ((*config)->orientations.size(), (*original)->orientations.size());
            EXPECT_EQ((*config)->rooting, (*original)->rooting);
            EXPECT_EQ((*config)->biomePlaced, (*original)->biomePlaced);
            if (test.name == "domaindefaults") {
                EXPECT_EQ((*config)->damageTeam.type, TeamType::Environment);
                EXPECT_EQ((*config)->damageTeam.team, 0u);
                EXPECT_EQ((*config)->lightType, LightType::Point);
                EXPECT_FALSE((*config)->lightFlickering);
            } else if (test.name == "domainlighting") {
                EXPECT_EQ((*config)->damageTeam.type, TeamType::Environment);
                EXPECT_EQ((*config)->damageTeam.team, 17u);
                ASSERT_EQ((*config)->lightColors.size(), 1u);
                auto color = (*config)->lightColors.maybe("default");
                ASSERT_TRUE(color);
                EXPECT_EQ(*color, Color::rgb(10, 20, 30));
                EXPECT_EQ((*config)->lightType, LightType::Spread);
                EXPECT_FLOAT_EQ((*config)->pointBeam, 0.75f);
                EXPECT_FLOAT_EQ((*config)->beamAmbience, 0.25f);
                EXPECT_TRUE((*config)->lightFlickering);
            } else if (test.name == "domaincolors") {
                ASSERT_EQ((*config)->lightColors.size(), 1u);
                auto color = (*config)->lightColors.maybe("warm");
                ASSERT_TRUE(color);
                EXPECT_EQ(*color, Color::rgb(40, 50, 60));
            } else {
                EXPECT_TRUE((*config)->lightColors.empty());
                EXPECT_EQ((*config)->lightType, LightType::Spread);
                EXPECT_FLOAT_EQ((*config)->pointBeam, 0.0f);
                EXPECT_FLOAT_EQ((*config)->beamAmbience, 0.0f);
                EXPECT_FALSE((*config)->lightFlickering);
            }
        }
    });

const GameTestRegistration
    PARAMETERIZED_RECIPE_STOCK("ItemTest", "ParameterizedRecipeStock", [](GameTest& fixture) {
        constexpr unsigned VARIANTS = 1024;
        RecipeStock stock;
        std::vector<ItemDescriptor> inputs;
        inputs.reserve(VARIANTS);
        for (unsigned grade = 1; grade <= VARIANTS; ++grade) {
            auto input = ItemDescriptor::create("gradedore", grade, JsonObject{{"grade", grade}});
            if (!fixture.check(input.has_value(), "create graded ingredient"))
                return;
            inputs.push_back(std::move(*input));
            stock.add(inputs.back());
            stock.add(inputs.back());
        }
        for (auto const& input : inputs) {
            if (!fixture.check(ItemDatabase::get_count_of_item(stock, input, true) ==
                                   2 * input.count(),
                               "exact ingredient stock retains each grade's own count"))
                return;
        }
        fixture.check(ItemDatabase::get_count_of_item(stock, inputs.front(), false) ==
                          VARIANTS * (VARIANTS + 1),
                      "name-only ingredient stock sums all grades");
    });

const GameTestRegistration ITEM_DESCRIPTOR_TRUNCATED_WIRE(
    "ItemTest", "ItemDescriptorTruncatedWirePreservesDestination", [](GameTest& fixture) {
        auto original = ItemDescriptor::create("old-item", 7, JsonObject{{"old", true}});
        auto incoming =
            ItemDescriptor::create("new-item", 300,
                                   JsonObject{{"new", JsonArray{1234, JsonObject{{"nested",
                                                                                  "payload"}}}}});
        if (!fixture.check(original && incoming, "create distinct old and incoming descriptors"))
            return;
        DataStreamBuffer encoded;
        if (!fixture.check(bool(encoded.write(*incoming)), "serialize incoming descriptor"))
            return;

        auto destination = *original;
        auto originalHash = ValueHash<ItemDescriptor>{}(*original);
        for (std::size_t size = 0; size < encoded.span().size(); ++size) {
            auto read = DataStreamBuffer::deserialize(destination, encoded.span().first(size));
            if (!fixture.check(!read && read.error().is<EofException>(),
                               "each strict prefix reports EOF") ||
                !fixture.check(destination == *original &&
                                   ValueHash<ItemDescriptor>{}(destination) == originalHash,
                               "truncation preserves the occupied destination and hash"))
                return;
        }
        fixture.check(DataStreamBuffer::deserialize(destination, encoded.span()) &&
                          destination == *incoming,
                      "complete wire value replaces the destination");
    });

const GameTestRegistration ITEM_DESCRIPTOR_LEGACY_WIRE(
    "ItemTest", "ItemDescriptorLegacyWireAcceptsNonObjectParameters", [](GameTest& fixture) {
        String const name = "legacy-item";
        constexpr std::uint64_t COUNT = 19;
        auto original = ItemDescriptor::create("occupied", 4, JsonObject{{"discard", true}});
        if (!fixture.check(bool(original), "create occupied destination"))
            return;
        for (Json const& parameters : {Json(), Json(false), Json(42), Json(2.5), Json("old"),
                                       Json(JsonArray{7, "stored"})}) {
            // Construct the wire layout directly: the public constructor requires an object.
            DataStreamBuffer legacy;
            if (!fixture.check(legacy.write(name) && legacy.write_vlq_u(COUNT) &&
                                   legacy.write(parameters),
                               "write legacy descriptor fields directly"))
                return;
            auto destination = *original;
            if (!fixture.check(DataStreamBuffer::deserialize(destination, legacy.span()) &&
                                   destination.name() == name && destination.count() == COUNT,
                               "decode legacy non-object parameters into occupied destination"))
                return;
            if (parameters.is_null()) {
                // A null tag historically yields empty parameters in a fresh destination.
                fixture.check(destination.parameters() == Json(JsonObject{}),
                              "null tag resets parameters to an empty object");
            } else {
                DataStreamBuffer encoded;
                fixture.check(destination.parameters() == parameters &&
                                  encoded.write(destination) &&
                                  std::ranges::equal(encoded.span(), legacy.span()),
                              "legacy scalar and array parameters survive byte-for-byte");
            }
        }
    });

const GameTestRegistration ITEM_DESCRIPTOR_VALUE_HASH(
    "ItemTest", "ItemDescriptorValueHashUsesParameterValues", [](GameTest& fixture) {
        auto left =
            ItemDescriptor::create("item", 3,
                                   JsonObject{{"settings", JsonObject{{"x", 0}, {"y", "sample"}}},
                                              {"level", 42},
                                              {"enabled", true}});
        auto equal = ItemDescriptor::create("item", 3,
                                            JsonObject{{"enabled", true},
                                                       {"level", 42.0},
                                                       {"settings",
                                                        JsonObject{{"y", "sample"}, {"x", 0.0}}}});
        if (!fixture.check(left && equal,
                           "create equal parameters with reordered keys and mixed numeric types"))
            return;
        ValueHash<ItemDescriptor> hash;
        fixture.check(*left == *equal && hash(*left) == hash(*equal),
                      "equal descriptor values have equal hashes");

        HashSet<ItemDescriptor> keys{*left};
        HashSet<std::size_t> hashes{hash(*left)};
        for (int level : {43, 44, 45}) {
            auto variant = left->apply_parameters(JsonObject{{"level", level}});
            if (!fixture.check(variant && *variant != *left,
                               "different parameters produce a different value"))
                return;
            keys.insert(*variant);
            hashes.insert(hash(*variant));
        }
        fixture.check(keys.size() == 4 && keys.contains(*equal),
                      "hash lookup distinguishes values and finds the equal key");
        fixture.check(hashes.size() > 1,
                      "same-name same-count parameter variants do not all collide");

        auto unchanged = left->apply_parameters({});
        fixture.check(unchanged && *unchanged == *left,
                      "empty parameter override keeps the descriptor unchanged");
        auto overridden = left->apply_parameters(JsonObject{{"settings", JsonObject{{"x", 7}}}});
        auto expected = ItemDescriptor::create("item", 3,
                                               JsonObject{{"settings", JsonObject{{"x", 7}}},
                                                          {"level", 42},
                                                          {"enabled", true}});
        fixture.check(overridden && expected && *overridden == *expected && *left == *equal,
                      "parameter override replaces the whole nested object, preserving other "
                      "fields and the original descriptor");
    });

const GameTestRegistration ITEM_DESCRIPTOR_LEGACY_JSON(
    "ItemTest", "ItemDescriptorLegacyJsonFallbacksAndValidation", [](GameTest& fixture) {
        Json const data = JsonObject{{"legacy", true}};
        Json const parameters = JsonObject{{"modern", true}};
        auto preferred = ItemDescriptor::create(JsonObject{{"name", "preferred"},
                                                           {"item", false},
                                                           {"data", data},
                                                           {"parameters", parameters}});
        fixture.check(preferred && preferred->name() == "preferred" &&
                          preferred->parameters() == parameters,
                      "name takes precedence over item and parameters takes precedence over data");

        auto fallback = ItemDescriptor::create(JsonObject{{"item", "fallback"},
                                                          {"count", Json()},
                                                          {"data", data},
                                                          {"parameters", Json()}});
        fixture.check(fallback && fallback->name() == "fallback" && fallback->count() == 1 &&
                          fallback->parameters() == data,
                      "named null count and parameters use the defaults");

        auto extraArrayEntry =
            ItemDescriptor::create(JsonArray{"array-item", 3.75, parameters, "ignored"});
        fixture.check(extraArrayEntry && extraArrayEntry->count() == 3 &&
                          extraArrayEntry->parameters() == parameters,
                      "the array form truncates fractional counts and ignores extra entries");
        auto negativeFloat = ItemDescriptor::create(JsonArray{"array-item", -2.75});
        fixture
            .check(negativeFloat &&
                       negativeFloat->count() == std::numeric_limits<std::uint64_t>::max() - 1,
                   "a negative fractional count truncates as signed before conversion to unsigned");

        struct InvalidSpec {
            Json value;
            std::string_view reason;
        };
        for (auto const& [spec, reason] : std::initializer_list<
                 InvalidSpec>{{JsonArray{}, "missing array name"},
                              {JsonArray{"array-item", Json()}, "explicit array null count"},
                              {JsonArray{"array-item", 1, Json()},
                               "explicit array null parameters"},
                              {JsonObject{{"name", Json()}, {"item", "fallback"}},
                               "explicit null name takes precedence over a valid item"},
                              {JsonObject{{"name", "item"}, {"count", 0x1p63}},
                               "count float outside signed range"},
                              {JsonObject{{"name", "item"},
                                          {"data", JsonArray{}},
                                          {"parameters", parameters}},
                               "invalid shadowed legacy data"},
                              {JsonObject{{"name", "item"}, {"data", data}, {"parameters", true}},
                               "non-object parameters"}}) {
            auto result = ItemDescriptor::create(spec);
            fixture.check(!result && result.error().is<JsonException>(), reason);
        }
        auto malformedBoth = ItemDescriptor::create(
            JsonObject{{"name", "item"}, {"data", JsonArray{}}, {"parameters", true}});
        fixture.check(!malformedBoth &&
                          std::string_view(malformedBoth.error().what()).contains("from array"),
                      "invalid legacy data is reported before invalid modern parameters");
    });

const GameTestRegistration ITEM_DESCRIPTOR_LARGE_COUNT(
    "ItemTest", "ItemDescriptorLargeCountRoundTripsThroughJsonDiskAndWire", [](GameTest& fixture) {
        auto versions = fixture.root().content().get<VersioningDatabase>();
        if (!fixture.check(bool(versions), "load item versioning database"))
            return;
        for (auto count :
             {(std::uint64_t{1} << 63) + 42, std::numeric_limits<std::uint64_t>::max()}) {
            auto original = ItemDescriptor::create("large-stack", count);
            if (!fixture.check(bool(original),
                               "create descriptor with count greater than INT64_MAX"))
                return;
            auto json = original->to_json();
            // JSON uses a signed integer carrying the count bits, not a rounded double.
            fixture.check(json.get_int("count") == std::bit_cast<std::int64_t>(count),
                          "JSON retains the signed count bits");
            auto jsonRoundTrip = json.repr().and_then(Json::parse).and_then([](Json const& parsed) {
                return ItemDescriptor::create(parsed);
            });
            fixture.check(jsonRoundTrip && *jsonRoundTrip == *original,
                          "large count survives JSON text round trip");

            auto diskRoundTrip = original->disk_store(**versions).and_then([&](Json const& stored) {
                return ItemDescriptor::load_store(**versions, stored);
            });
            fixture.check(diskRoundTrip && *diskRoundTrip == *original,
                          "large count survives disk round trip");

            DataStreamBuffer legacy;
            DataStreamBuffer encoded;
            if (!fixture.check(legacy.write(original->name()) && legacy.write_vlq_u(count) &&
                                   legacy.write(original->parameters()) && encoded.write(*original),
                               "write legacy fields and descriptor at large count"))
                return;
            fixture.check(std::ranges::equal(encoded.span(), legacy.span()),
                          "wire retains the unsigned VLQ count layout");
            ItemDescriptor wireRoundTrip;
            fixture.check(DataStreamBuffer::deserialize(wireRoundTrip, legacy.span()) &&
                              wireRoundTrip == *original,
                          "large count survives wire round trip");
        }
    });

const GameTestRegistration ITEM_DESCRIPTOR_DISK_ENVELOPE(
    "ItemTest", "ItemDescriptorDiskEnvelopePreservesEmptyStates", [](GameTest& fixture) {
        auto versions = fixture.root().content().get<VersioningDatabase>();
        if (!fixture.check(bool(versions), "load item versioning database"))
            return;
        Json const parameters = JsonObject{{"keep", 17}};
        auto namedZero = ItemDescriptor::create("named-zero", 0, parameters);
        auto nameless = ItemDescriptor::create("", 5, parameters);
        if (!fixture.check(namedZero && nameless,
                           "create named zero-count and nameless nonzero-count descriptors"))
            return;
        ItemDescriptor null;
        fixture.check(null.is_null() && !null && null.to_json().is_null(),
                      "default descriptor is null");
        fixture.check(!namedZero->is_null() && bool(*namedZero) && !namedZero->to_json().is_null(),
                      "named descriptor with zero count is not null");
        fixture.check(nameless->is_null() && !*nameless && nameless->to_json().is_null(),
                      "nameless descriptor is null even with a nonzero count");
        fixture.check(!ItemDescriptor::load_store(**versions, Json()),
                      "raw JSON null is not a descriptor disk envelope");

        for (auto const& descriptor : {null, *namedZero, *nameless}) {
            fixture.check(descriptor.is_empty(), "all three descriptor states are empty");
            auto stored = descriptor.disk_store(**versions);
            if (!fixture.check(bool(stored), "store an empty descriptor in an Item envelope"))
                return;
            auto version = stored->get("version");
            auto subVersions = stored->get("subVersions");
            auto content = stored->get("content");
            if (!fixture.check(stored->get_string("id") == "Item" && version &&
                                   version->is_type(Json::Type::Int) && subVersions &&
                                   subVersions->is_type(Json::Type::Object) && content,
                               "disk envelope retains Item metadata and content"))
                return;
            Json expected = JsonObject{{"name", descriptor.name()},
                                       {"count", descriptor.count()},
                                       {"parameters", descriptor.parameters()}};
            fixture
                .check(*content == expected,
                       "disk content retains all descriptor fields even when plain JSON is null");
            auto loaded = ItemDescriptor::load_store(**versions, *stored);
            fixture.check(loaded && *loaded == descriptor,
                          "current disk envelope restores the exact empty state");

            Json legacy = JsonObject{{"__id", "Item"},
                                     {"__version", *version},
                                     {"__content", *content},
                                     {"subVersions", *subVersions}};
            auto legacyLoaded = ItemDescriptor::load_store(**versions, legacy);
            fixture.check(legacyLoaded && *legacyLoaded == descriptor,
                          "legacy disk envelope restores the exact empty state");
            auto wrongId = stored->set("id", "Player");
            fixture.check(wrongId && !ItemDescriptor::load_store(**versions, *wrongId),
                          "reject another disk envelope type");
        }
    });

namespace {

struct DropImages : NullRenderCallback {
    std::vector<std::pair<AssetPath, EntityRenderLayer>> images;

    std::expected<void, StarException> add_drawable(Drawable drawable,
                                                    EntityRenderLayer layer) override {
        if (drawable.is_image())
            images.emplace_back(std::move(drawable.image_part().image), layer);
        return {};
    }
};

const GameTestRegistration ITEM_DROP_AGING_REPLACEMENT(
    "ItemTest", "DropAgingKeepsStateUntilReplacementCommits", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create isolated asset directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove isolated assets"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create asset overlay"))
            return;
        auto writeAsset = [&](String const& path, String const& content) {
            return File::write_file(content, File::relative_to(overlay, path)).has_value();
        };
        if (!fixture.check(writeAsset("dropagingprobe.item", R"JSON({
    "itemName":"dropagingprobe", "inventoryIcon":"/assetmissing.png",
    "shortdescription":"Aging probe", "description":"Aging probe",
    "rarity":"common", "itemAgingScripts":["dropagingprobe_age.lua"],
    "itemDrop":{"scripts":["/dropagingprobe_live.lua"]}
  })JSON"),
                           "write the aging item asset") ||
            !fixture.check(writeAsset("dropagingprobe_live.lua", R"LUA(
    local readName
    function init() readName = item.name end
    function seesOld() return readName() == "dropagingprobe" and item.count() == 4 end
    function seesNew() return readName() == "dirtmaterial" and item.count() == 4 end
  )LUA"),
                           "write the live drop script") ||
            !fixture.check(writeAsset("dropagingprobe_age.lua", R"LUA(
    function ageItem(descriptor, aging)
      assert(aging == 1000)
      local stage = root.getConfiguration("itemDropAgingProbe")
      if stage == "error" then error("drop aging failed") end
      if stage == "null" then return "" end
      return {name = "dirtmaterial", count = descriptor.count}
    end
  )LUA"),
                           "write the aging script"))
            return;

        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto createdRoot = Root::create(std::move(settings));
        if (!fixture.check(bool(createdRoot), "load the isolated item assets"))
            return;
        auto& root = **createdRoot;
        auto database = root.content().get<ItemDatabase>();
        auto config = root.configuration();
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(database && config && storage,
                           "open item database, configuration and world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(bool(world), "create an isolated world"))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*world)->close()), "close isolated world"); });

        auto original = inventory_test_item(**database, "dropagingprobe", 4);
        if (!fixture.check(original && *original, "construct the scripted aging item"))
            return;
        auto storedItem = (*database)->disk_store(*original);
        if (!fixture.check(bool(storedItem), "serialize the scripted item"))
            return;
        EpochTimer aging;
        aging.set_elapsed_time(1000);
        auto drop = ItemDrop::create(root, Json(JsonObject{{"item", std::move(*storedItem)},
                                                           {"position", JsonArray{1024, 1024}},
                                                           {"mode", "Available"},
                                                           {"eternal", true},
                                                           {"dropAge", EpochTimer().to_json()},
                                                           {"ageItemsTimer", aging.to_json()}}));
        if (!fixture.check(drop && (*drop)->init(**world, 101, EntityMode::Master),
                           "initialize the scripted drop"))
            return;
        auto uninit = make_scope_exit(
            [&] { fixture.check(bool((*drop)->uninit()), "uninitialize the scripted drop"); });
        std::weak_ptr<Item> oldItem = (*drop)->item();
        auto luaCheck = [&](String const& code) {
            auto result = (*drop)->eval_script(code);
            return result && *result && std::holds_alternative<bool>(**result) &&
                   std::get<bool>(**result);
        };
        DropImages oldFrame;
        if (!fixture
                 .check((*drop)->render(oldFrame) && !oldFrame.images.empty() &&
                            oldFrame.images.front().second == RENDER_LAYER_ITEM_DROP &&
                            luaCheck("return seesOld()"),
                        "prime the ordinary drawable cache and read the original item through Lua"))
            return;
        constexpr float DT = 1.0f / 60;
        using AgingFailure = std::pair<String, std::string_view>;
        for (auto const& [stage, error] :
             {AgingFailure{"error", "drop aging failed"},
              AgingFailure{"null", "Item drop aging produced no item"}}) {
            if (!fixture.check(bool((*config)->set("itemDropAgingProbe", stage)),
                               "select the failing aging operation"))
                return;
            auto update = (*drop)->update(DT, 0);
            fixture.check(!update && std::string_view(update.error().what()).contains(error),
                          "report the real aging failure");
            DropImages retained;
            fixture.check((*drop)->item() == oldItem.lock() && (*drop)->render(retained) &&
                              retained.images == oldFrame.images && luaCheck("return seesOld()"),
                          "retain the original item, cached drawables and Lua identity after aging "
                          "failure");
        }
        if (!fixture.check((*config)->set("itemDropAgingProbe", "replace") &&
                               (*drop)->update(DT, 0),
                           "retry the still-due aging operation and commit the valid replacement"))
            return;
        DropImages newFrame;
        fixture.check(oldItem.expired() && luaCheck("return seesNew()"),
                      "saved Lua callbacks resolve the current item");
        fixture.check((*drop)->render(newFrame) && !newFrame.images.empty() &&
                          newFrame.images.front().first != oldFrame.images.front().first &&
                          newFrame.images.front().second == RENDER_LAYER_FOREGROUND_TILE,
                      "draw the aged material on the foreground layer instead of replaying the old "
                      "drawable");
    });

const GameTestRegistration ITEM_DROP_REPLICA_REPLACEMENT(
    "ItemTest", "DropReplicaRetriesReplacementsAndKeepsOverflow", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private replica storage"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "clean replica storage"); });
        auto settings = fixture.root_settings();
        settings.storageDirectory = *directory;
        settings.runtimeConfigFile.reset();
        settings.logDirectory.reset();
        settings.logFile.reset();
        settings.includeUGC = false;
        auto isolated = Root::create(std::move(settings));
        if (!fixture.check(bool(isolated), "create isolated catalog for deliberate load failures"))
            return;
        auto& root = **isolated;
        auto database = root.content().get<ItemDatabase>();
        auto storage = File::ephemeral_file(root.random());
        if (!fixture.check(database && storage,
                           "open native item database and ephemeral world storage"))
            return;
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!fixture.check(bool(world), "create replica test world"))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*world)->close()), "close replica test world"); });
        auto material = inventory_test_item(**database, "dirtmaterial", 4);
        if (!fixture.check(material && *material, "construct the real material item"))
            return;
        auto materialMaster = ItemDrop::create(root, *material);
        if (!fixture.check(bool(materialMaster), "create the first source drop"))
            return;
        auto materialSpawn = (*materialMaster)->net_store();
        auto materialState = (*materialMaster)->write_net_state();
        if (!fixture.check(materialSpawn && materialState, "write drop spawn and full state"))
            return;
        auto replica = ItemDrop::create(root, std::move(*materialSpawn));
        if (!fixture.check(replica && (*replica)->init(**world, 102, EntityMode::Slave),
                           "initialize the replica drop"))
            return;
        auto uninitReplica = make_scope_exit(
            [&] { fixture.check(bool((*replica)->uninit()), "uninitialize the replica drop"); });
        if (!fixture.check((*replica)->read_net_state(std::move(materialState->first)) &&
                               (*replica)->update(0, 0) && (*replica)->enable_interpolation(),
                           "synchronize material replica and enable interpolation"))
            return;

        // The legacy incremental record uses the fourth group field for the
        // descriptor. Use that wire shape for deliberately invalid states.
        auto sendDescriptor = [&](ItemDescriptor const& descriptor, float delay = 0) {
            DataStreamBuffer packet;
            return packet.write(false) && packet.write_vlq_u(4) && packet.write(descriptor) &&
                   packet.write_vlq_u(0) && (*replica)->read_net_state(packet.take_data(), delay);
        };
        DropImages materialFrame;
        if (!fixture.check((*replica)->render(materialFrame) && !materialFrame.images.empty() &&
                               materialFrame.images.front().second == RENDER_LAYER_FOREGROUND_TILE,
                           "prime the material drawable cache on the foreground layer"))
            return;
        auto oldItem = (*replica)->item();
        // Both the original decode and the normal generic fallback have to fail.
        auto broken = ItemDescriptor::create("perfectlygenericitem", 1,
                                             JsonObject{{"genericItemStorage", false},
                                                        {"maxStack", JsonArray{}}});
        if (!fixture.check(bool(broken), "construct a descriptor that fails item decoding"))
            return;
        for (ItemDescriptor const& descriptor : {ItemDescriptor(), *broken}) {
            if (!fixture.check(sendDescriptor(descriptor),
                               "receive an invalid replacement descriptor"))
                return;
            for (int attempt = 0; attempt != 2; ++attempt) {
                DropImages unchanged;
                fixture.check(!(*replica)->update(0, 0) && (*replica)->item() == oldItem &&
                                  (*replica)->render(unchanged) &&
                                  unchanged.images == materialFrame.images,
                              "reject and retry the same invalid descriptor while keeping the old "
                              "material drawable");
            }
        }

        auto ordinary =
            inventory_test_item(**database, "perfectlygenericitem", 5, JsonObject{{"maxStack", 5}});
        if (!fixture.check(ordinary && *ordinary && (*ordinary)->set_count(12, true) == 0,
                           "construct an overfilled item"))
            return;
        auto master = ItemDrop::create(root, *ordinary);
        if (!fixture.check(master && (*master)->init(**world, 103, EntityMode::Master),
                           "initialize the overfilled authority"))
            return;
        auto uninitMaster = make_scope_exit(
            [&] { fixture.check(bool((*master)->uninit()), "uninitialize the authority"); });
        auto full = (*master)->write_net_state();
        auto spawn = (*master)->net_store();
        if (!fixture.check(full && spawn, "write the authoritative overfilled spawn state"))
            return;
        auto spawned = ItemDrop::create(root, std::move(*spawn));
        fixture.check(spawned && (*spawned)->item()->count() == 12,
                      "spawn construction preserves the authoritative count");
        if (!fixture.check(sendDescriptor((*master)->item()->descriptor(), 0.25f) &&
                               !(*replica)->update(0.125f, 0) && (*replica)->item() == oldItem &&
                               (*replica)->update(0.125f, 0),
                           "a delayed valid delta supersedes the failing descriptor"))
            return;
        auto replaced = (*replica)->item();
        DropImages ordinaryFrame;
        fixture.check(replaced != oldItem && replaced->name() == "perfectlygenericitem" &&
                          replaced->count() == 12 && (*replica)->render(ordinaryFrame) &&
                          !ordinaryFrame.images.empty() &&
                          ordinaryFrame.images.front().first !=
                              materialFrame.images.front().first &&
                          ordinaryFrame.images.front().second == RENDER_LAYER_ITEM_DROP,
                      "valid replacement preserves overflow and drops the stale foreground image "
                      "and layer");

        auto pickedUp = (*master)->take();
        if (!fixture.check(pickedUp && *pickedUp && (*pickedUp)->count() == 5 &&
                               (*master)->item()->count() == 7,
                           "partially pick up the genuinely overfilled master stack"))
            return;
        auto partial = (*master)->write_net_state(full->second);
        DropImages remainderFrame;
        fixture.check(partial && (*replica)->read_net_state(std::move(partial->first)) &&
                          (*replica)->update(0, 0) && (*replica)->item() == replaced &&
                          replaced->count() == 7 && (*replica)->render(remainderFrame) &&
                          remainderFrame.images == ordinaryFrame.images,
                      "count-only delta keeps the live object and presentation while preserving "
                      "the overfilled remainder");
    });

const GameTestRegistration ITEM_DROP_REENTRANT_CALLBACKS(
    "ItemTest", "LiveItemCallbackPinsInstanceAcrossReentry", [](GameTest& fixture) {
        class ReentrantItem final : public Item {
        public:
            ReentrantItem(Root& root, LuaContext& lua, std::shared_ptr<Item>& slot,
                          std::shared_ptr<Item> replacement)
                : Item(root),
                  lua_(lua),
                  slot_(slot),
                  replacement_(std::move(replacement)) {}
            using Item::initialize;

            std::expected<std::shared_ptr<Item>, StarException> clone() const override {
                return std::shared_ptr<Item>(std::make_shared<ReentrantItem>(*this));
            }

            std::expected<String, StarException> pickup_sound() const override {
                auto& lua = lua_.get();
                auto& slot = slot_.get();
                std::weak_ptr<Item> active = slot;
                slot = replacement_;
                if (active.expired())
                    return std::unexpected(
                        ItemException("Item callback did not retain its active instance"));
                auto nestedName = lua.invoke_path<String>("item.name");
                if (!nestedName)
                    return std::unexpected(std::move(nestedName.error()));
                return name() + ":" + *nestedName;
            }
        private:
            std::reference_wrapper<LuaContext> lua_;
            std::reference_wrapper<std::shared_ptr<Item>> slot_;
            std::shared_ptr<Item> replacement_;
        };

        auto& root = fixture.root();
        auto replacement =
            GenericItem::create(root,
                                JsonObject{{"itemName", "replacement-item"}, {"rarity", "common"}},
                                "/", JsonObject{});
        auto engine = LuaEngine::create();
        if (!fixture.check(replacement && engine, "construct replacement and native Lua engine"))
            return;
        auto lua = (*engine)->create_context();
        if (!fixture.check(bool(lua), "make a native Lua context"))
            return;
        std::shared_ptr<Item> slot;
        auto initial = std::make_shared<ReentrantItem>(root, *lua, slot, std::move(*replacement));
        if (!fixture.check(bool(initial->initialize(JsonObject{{"itemName", "initial-item"},
                                                               {"rarity", "common"}},
                                                    "/")),
                           "initialize an item that replaces its slot inside a virtual callback"))
            return;
        slot = std::move(initial);
        std::weak_ptr<Item> original = slot;
        auto callbacks = lua_bindings::make_item_slot_callbacks(std::cref(slot));
        if (!fixture.check(callbacks && lua->set_callbacks("item", *callbacks),
                           "install the actual live item Lua callbacks"))
            return;
        auto returned = lua->invoke_path<String>("item.pickupSound");
        fixture.check(returned && *returned == "initial-item:replacement-item",
                      "nested Lua observes the replacement while the outer native call retains the "
                      "original item");
        fixture.check(original.expired() &&
                          lua->invoke_path<String>("item.name") == String("replacement-item"),
                      "release the old item when the active callback returns without stale "
                      "registrations");
    });

}  // namespace
