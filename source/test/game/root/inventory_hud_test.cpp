import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.hash;
import star.data_stream;
import star.directives;
import star.asset_path;
import star.assets;
import star.ref_ptr;
import star.logging;
import star.format;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.random;
import star.string;
import star.game_types;
import star.map;
import star.vector;
import star.world_server;
import star.networked_animator;
import star.networked_animator_lua_bindings;
import star.scripted_animator_lua_bindings;
import star.drawable;
import star.set;
import star.item;
import star.item_bag;
import star.item_database;
import star.inventory_types;
import star.interaction_types;
import star.player_inventory;
import star.player;
import star.player_types;
import star.player_factory;
import star.player_log;
import star.radio_message_database;
import star.npc;
import star.npc_database;
import star.net_compatibility;
import star.net_element;
import star.item_descriptor;
import star.status_controller;
import star.world_lua_bindings;
import star.lua_game_converters;
import star.entity;
import star.test_client_world;
import star.rpc_promise;
import star.message_types;
import star.uuid;
import star.world_client;
import star.warping;
import star.data_stream_devices;
import star.byte_array;
import star.data_stream_extra;
import star.net_element_top;
import star.versioning_database;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration ITEM_SHARED_BUILDER_SEEDS(
    "ItemDatabaseTest", "SharedBuilderSeedsUseRequestIdentity", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "item-seed-probe");
        if (!GameTest::check(settings.has_value(), "configuring the builder fixture"))
            return;
        auto written = write_test_assets(File::relative_to(*directory, "assets"),
                                         {{"item-seed-probe.item", R"({
      "itemName":"item-seed-probe","rarity":"common","maxStack":10,"builder":"/item-seed-probe.lua"
    })"},
                                          {"item-seed-probe.lua", R"LUA(
      function build(_, config, parameters, level, seed)
        local builds = root.getConfiguration("itemSeedProbeBuilds") + 1
        root.setConfiguration("itemSeedProbeBuilds", builds)
        parameters.buildLevel = level
        if parameters.seedMode == "retain" then
          parameters.seed = seed
        elseif parameters.seedMode == "generate" then
          parameters.wasSeeded = seed ~= nil
          -- Disjoint ranges let the test observe fresh random draws without collision risk.
          parameters.seed = seed or builds * 1000 + sb.makeRandomSource():randInt(0, 999)
        end
        return config, parameters
      end
    )LUA"}});
        if (!GameTest::check(written.has_value(), "writing the builder fixture assets"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!GameTest::check(root.has_value(), "creating the builder fixture root"))
            return;
        auto configuration = (*root)->configuration();
        if (!GameTest::check(configuration && (*configuration)->set("itemSeedProbeBuilds", 0),
                             "initializing the Lua build counter"))
            return;
        auto database = (*root)->content().get<ItemDatabase>();
        if (!GameTest::check(database.has_value(), "loading the builder fixture item database"))
            return;
        auto validItem = [](std::expected<std::shared_ptr<Item>, StarException> const& result) {
            return result && *result && (*result)->name() == "item-seed-probe";
        };

        auto ignore = ItemDescriptor::create("item-seed-probe", 1);
        auto retain =
            ItemDescriptor::create("item-seed-probe", 1, JsonObject{{"seedMode", "retain"}});
        auto generate =
            ItemDescriptor::create("item-seed-probe", 1, JsonObject{{"seedMode", "generate"}});
        if (!GameTest::check(ignore && retain && generate, "creating the seed probe descriptors"))
            return;
        auto& db = **database;
        auto ignored = db.item_shared(*ignore, {}, 0);
        if (!GameTest::check(validItem(ignored),
                             "running the builder that discards the explicit seed"))
            return;
        GameTest::check(db.item_shared(*ignore, {}, 0) == *ignored &&
                            (*configuration)->get("itemSeedProbeBuilds") == Json(1),
                        "the same explicit seed hits before invoking a builder that discards it");
        auto unseeded = db.item_shared(*ignore);
        GameTest::check(validItem(unseeded) && *unseeded != *ignored &&
                            db.item_shared(*ignore) == *unseeded,
                        "a seedless result remains cacheable but cannot alias explicit seed zero");
        auto otherSeed = db.item_shared(*ignore, {}, 1);
        GameTest::check(validItem(otherSeed) && *otherSeed != *ignored &&
                            db.item_shared(*ignore, {}, 1) == *otherSeed,
                        "distinct explicit seeds do not alias even when the builder ignores them");
        auto otherCount = db.item_shared(ignore->with_count(2), {}, 0);
        GameTest::check(validItem(otherCount) && *otherCount != *ignored &&
                            (*otherCount)->count() == 2 && (*ignored)->count() == 1,
                        "shared requests with different counts do not alias");
        auto otherLevel = db.item_shared(*ignore, 2.0f, 0);
        GameTest::check(validItem(otherLevel) && *otherLevel != *ignored &&
                            (*otherLevel)->parameters().get<double>("buildLevel") == 2.0,
                        "shared requests with different levels do not alias");

        auto retained = db.item_shared(*retain, {}, 17);
        GameTest::check(validItem(retained) &&
                            (*retained)->parameters().get<std::uint64_t>("seed") == 17u &&
                            db.item_shared(*retain, {}, 17) == *retained,
                        "an explicit seed still hits when the builder retains it");
        auto first = db.item_shared(*generate);
        auto second = db.item_shared(*generate);
        if (!GameTest::check(validItem(first) && validItem(second),
                             "running the unseeded random builder twice"))
            return;
        auto firstSeed = (*first)->parameters().get<std::uint64_t>("seed");
        auto secondSeed = (*second)->parameters().get<std::uint64_t>("seed");
        if (!GameTest::check(firstSeed && secondSeed && *firstSeed != *secondSeed &&
                                 *first != *second,
                             "unseeded generation runs again and preserves its fresh seed"))
            return;
        auto explicitGeneratedSeed = db.item_shared(*generate, {}, *firstSeed);
        if (!GameTest::check(validItem(explicitGeneratedSeed) && *explicitGeneratedSeed != *first &&
                                 (*explicitGeneratedSeed)->parameters().get<bool>("wasSeeded") ==
                                     true &&
                                 (*explicitGeneratedSeed)
                                         ->parameters()
                                         .get<std::uint64_t>("seed") == *firstSeed &&
                                 db.item_shared(*generate, {}, *firstSeed) ==
                                     *explicitGeneratedSeed,
                             "an unseeded result cannot populate the cache entry for the seed it "
                             "generated"))
            return;
        auto third = db.item_shared(*generate);
        if (!GameTest::check(validItem(third),
                             "running the unseeded random builder after an explicit cache hit"))
            return;
        auto thirdSeed = (*third)->parameters().get<std::uint64_t>("seed");
        GameTest::check(thirdSeed && *thirdSeed != *firstSeed && *thirdSeed != *secondSeed &&
                            *third != *explicitGeneratedSeed &&
                            (*third)->parameters().get<bool>("wasSeeded") == false,
                        "caching an explicit result does not stop later unseeded generation");
    });

const GameTestRegistration ANIMATOR_LUA_GROUPS(
    "AnimatorTest", "SharedLuaQueriesRespectTableOrderAndTransformDefaults", [](GameTest& fixture) {
        auto config = Json::parse(R"({
          "transformationGroups":{"group":{}},
          "sounds":{"ping":[]},
          "animatedParts":{
            "stateTypes":{"pose":{"default":"idle","states":{
              "idle":{"frames":2,"cycle":1,"mode":"loop"}
            }}},
            "parts":{"body":{"properties":{"transformationGroups":["group"]}}}
          }
        })");
        ASSERT_TRUE(config);
        auto animator = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(animator) << animator.error().what();
        auto& target = **animator;
        using Order = lua_bindings::detail::AnimatorStateCallbackOrder;
        for (auto order : {Order::Networked, Order::Scripted}) {
            bool networked = order == Order::Networked;
            SCOPED_TRACE(networked ? "networked" : "scripted");
            for (bool early : {true, false}) {
                LuaCallbacks partial;
                if (early) {
                    ASSERT_TRUE(
                        partial
                            .register_all(bind_method<&NetworkedAnimator::state>("animationState",
                                                                                 target),
                                          bind_method<&NetworkedAnimator::
                                                          state_property>("animationStateProperty",
                                                                          target)));
                } else {
                    ASSERT_TRUE(
                        partial
                            .register_all(bind_method<&NetworkedAnimator::has_state>("hasState",
                                                                                     target),
                                          bind_method<&NetworkedAnimator::state_cycle>("stateCycle",
                                                                                       target)));
                }
                auto result =
                    lua_bindings::detail::register_animator_state_callbacks(partial, target, order);
                ASSERT_FALSE(result);
                auto first = early ? (networked ? "'animationState'" : "'animationStateProperty'")
                                   : (networked ? "'hasState'" : "'stateCycle'");
                EXPECT_TRUE(std::string_view(result.error().what()).contains(first));
                EXPECT_TRUE(partial.remove_callback("setLocalAnimationState"));
                EXPECT_FALSE(partial.remove_callback(early ? String("animationStateNextProperty")
                                                           : String("stateFrames")));
            }
        }

        auto networked = lua_bindings::make_networked_animator_callbacks(target);
        auto scripted =
            lua_bindings::make_scripted_animator_callbacks(target,
                                                           [](String const& name,
                                                              Json const& fallback)
                                                               -> std::expected<Json,
                                                                                StarException> {
                                                               return name == "pose" ? Json("idle")
                                                                                     : fallback;
                                                           });
        ASSERT_TRUE(networked && scripted);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->set_callbacks("net", *networked));
        ASSERT_TRUE(context->set_callbacks("localAnim", *scripted));
        auto checked = context->load(R"LUA(
            assert(localAnim.animationParameter("pose") == "idle")
            assert(localAnim.animationParameter("missing", 42) == 42)
            assert(localAnim.setAnimationState == nil and net.animationParameter == nil)
            for _, a in ipairs({net, localAnim}) do
                assert(a.hasState("pose") and a.animationState("pose") == "idle")
                assert(a.stateFrames("pose") == 2 and a.stateCycle("pose", "idle") == 1)
                assert(a.hasTransformationGroup("group"))
                assert(not pcall(a.resetLocalTransformationGroup, "missing"))
                a.scaleLocalTransformationGroup("group", 2)
                a.scaleLocalTransformationGroup("group", {3, 4}, {1, 1})
                assert(not pcall(a.scaleLocalTransformationGroup, "group", "bad"))
                local p = a.transformPoint({1, 1}, "body")
                assert(p[1] == 4 and p[2] == 5)
                a.resetLocalTransformationGroup("group")
            end
            net.scaleTransformationGroup("group", {2, 3})
            net.scaleTransformationGroup("group", 2, nil)
            net.rotateDegreesTransformationGroup("group", 90)
            local p = localAnim.transformPoint({1, 1}, "body")
            assert(math.abs(p[1] + 6) < 0.0001 and math.abs(p[2] - 4) < 0.0001)
            net.setFlipped(true)
            assert(localAnim.flipped() and localAnim.flippedRelativeCenterLine() == 0)
            net.setSoundVolume("ping", 0.5)
            net.setSoundPitch("ping", 1, nil)
            net.playSound("ping")
            net.stopAllSounds("ping")
        )LUA");
        ASSERT_TRUE(checked) << checked.error().what();
    });

const GameTestRegistration
    ANIMATOR_PART_DRAWABLE_FIRST_ADD("AnimatorTest", "PartDrawableFirstAdd", [](GameTest& fixture) {
        auto config =
            Json::parse_json(R"JSON({"animatedParts":{"parts":{"body":{"properties":{}}}}})JSON");
        ASSERT_TRUE(config) << config.error().what();
        for (bool scripted : {false, true}) {
            for (bool emptyFirst : {false, true}) {
                SCOPED_TRACE(scripted ? "scripted" : "networked");
                SCOPED_TRACE(emptyFirst ? "empty first add" : "nonempty first add");
                auto created = NetworkedAnimator::create(fixture.root(), *config);
                ASSERT_TRUE(created) << created.error().what();
                auto animator = std::move(*created);
                auto callbacks =
                    scripted
                        ? lua_bindings::make_scripted_animator_callbacks(*animator,
                                                                         [](String const&,
                                                                            Json const& fallback)
                                                                             -> std::expected<
                                                                                 Json,
                                                                                 StarException> {
                                                                             return fallback;
                                                                         })
                        : lua_bindings::make_networked_animator_callbacks(*animator);
                ASSERT_TRUE(callbacks) << callbacks.error().what();
                auto engine = LuaEngine::create();
                ASSERT_TRUE(engine) << engine.error().what();
                (*engine)->set_execution_host(std::make_unique<LuaExecutionScope>(fixture.root()));
                auto contextResult = (*engine)->create_context();
                ASSERT_TRUE(contextResult) << contextResult.error().what();
                auto context = std::move(*contextResult);
                ASSERT_TRUE(context.set_callbacks("animator", *callbacks));

                auto widths = [&]() -> std::expected<std::vector<float>, StarException> {
                    auto drawables = animator->drawables();
                    if (!drawables)
                        return std::unexpected(std::move(drawables.error()));
                    std::vector<float> result;
                    for (auto const& drawable : *drawables) {
                        auto json = drawable.to_json();
                        if (!json)
                            return std::unexpected(std::move(json.error()));
                        auto width = json->get<float>("width");
                        if (!width)
                            return std::unexpected(std::move(width.error()));
                        result.push_back(*width);
                    }
                    return result;
                };
                if (emptyFirst) {
                    ASSERT_TRUE(context.load("animator.addPartJsonDrawables('body', {})"));
                    auto output = widths();
                    ASSERT_TRUE(output) << output.error().what();
                    EXPECT_TRUE(output->empty());
                }
                ASSERT_TRUE(context.load(
                    R"LUA(animator.addPartJsonDrawables('body', {{line = {{0,0}, {1,1}}, width = 11}}))LUA"));
                auto firstOutput = widths();
                ASSERT_TRUE(firstOutput) << firstOutput.error().what();
                EXPECT_EQ(*firstOutput, (std::vector<float>{11}));
                ASSERT_TRUE(context.load(
                    R"LUA(animator.addPartJsonDrawables('body', {{line = {{0,0}, {2,2}}, width = 22}}))LUA"));
                auto appendedOutput = widths();
                ASSERT_TRUE(appendedOutput) << appendedOutput.error().what();
                EXPECT_EQ(*appendedOutput, (std::vector<float>{11, 22}));

                for (std::string_view operation :
                     {"addPartJsonDrawables", "setPartJsonDrawables"}) {
                    String script =
                        String("animator.") + operation +
                        R"LUA(('body', {{line = {{0,0}, {3,3}}, width = 33}, {line = {{0,0}, {4,4}}, width = 'invalid'}}))LUA";
                    auto failed = context.load(script);
                    EXPECT_FALSE(failed);
                    EXPECT_EQ(context.eval<int>("6 * 7"), 42);
                    auto output = widths();
                    ASSERT_TRUE(output) << output.error().what();
                    EXPECT_EQ(*output, (std::vector<float>{11, 22}));
                }
            }
        }
    });

const GameTestRegistration ANIMATOR_SCRIPT_IMAGE_SOURCE(
    "AnimatorTest", "DeferredImageErrorsFollowTagWritersAcrossEqualPathsAndNetworkReads",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "animator-tags");
        ASSERT_TRUE(settings);
        settings->assetsSettings.missingImage = {};
        ASSERT_TRUE(write_test_assets(File::relative_to(*directory, "assets"),
                                      {{"animator-tags.lua",
                                        R"LUA(local bad = "?replace;010=373737;110=1c1d1c.2"
function init() animator.setGlobalTag("suffix", bad)
                animator.setPartTag("body", "tint", bad) end
function override() animator.setPartTag("body", "suffix", bad) end
function rewrite() animator.setPartTag("body", "suffix", bad) end
function pose() animator.setLocalTag("suffix", bad) end
function unpose() animator.setLocalTag("suffix", nil) end
function remove() animator.setPartTag("body", "suffix", nil) end
)LUA"}}));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        auto config = Json::parse(R"({
          "version":1,
          "animatedParts":{"parts":{
            "body":{"properties":{"centered":false,"zLevel":0,
              "image":"/humanoid/human/malehead.png<suffix>",
              "imageParts":{"trim":{"image":"/humanoid/human/malehead.png",
                                    "processingDirectives":"<tint>"}}}},
            "arm":{"properties":{"centered":false,"zLevel":1,
              "imageParts":{"cuff":{"image":"/humanoid/human/malehead.png<suffix>"}}}}
          }}
        })");
        ASSERT_TRUE(config);
        auto animator = NetworkedAnimator::create(**root, *config);
        ASSERT_TRUE(animator) << animator.error().what();
        auto callbacks = lua_bindings::make_networked_animator_callbacks(**animator);
        ASSERT_TRUE(callbacks);
        auto lua = LuaRoot::create(**root);
        ASSERT_TRUE(lua);
        (*lua)->add_callbacks("animator", *callbacks);
        auto context = (*lua)->create_context("/animator-tags.lua");
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->invoke_path<void>("init"));

        auto check = [&](int bodyLine, int armLine, int trimLine) {
            auto drawn = (*animator)->sample(1.f).drawables();
            ASSERT_TRUE(drawn) << drawn.error().what();
            ASSERT_EQ(drawn->size(), 3u);
            auto expect = [&](std::size_t index, int line) {
                auto const& path = (*drawn)[index].image_part().image;
                auto result = (*assets)->image(path);
                ASSERT_FALSE(result);
                EXPECT_TRUE(exception_summary(result.error()).contains("Invalid hex digit"));
                auto const& call = result.error().diagnostic_summary()->imageCall;
                if (!line) {
                    EXPECT_FALSE(call);
                    return;
                }
                ASSERT_TRUE(call);
                EXPECT_EQ(call->source, "/animator-tags.lua");
                EXPECT_FALSE(call->provider.empty());
                EXPECT_EQ(call->line, line);
                EXPECT_EQ(call->api, line == 2   ? "setGlobalTag"
                                     : line == 6 ? "setLocalTag"
                                                 : "setPartTag");
            };
            expect(0, bodyLine);
            expect(1, trimLine);
            expect(2, armLine);
        };
        check(2, 2, 3);
        ASSERT_TRUE(context->invoke_path<void>("override"));
        check(4, 2, 3);
        ASSERT_TRUE(context->invoke_path<void>("rewrite"));
        check(5, 2, 3);
        ASSERT_TRUE(context->invoke_path<void>("pose"));
        check(6, 6, 3);
        ASSERT_TRUE(context->invoke_path<void>("unpose"));
        check(5, 2, 3);
        ASSERT_TRUE(context->invoke_path<void>("remove"));
        check(2, 2, 3);

        // Receiving identical strings replaces local provenance, even on a warm cache.
        DataStreamBuffer packet;
        ASSERT_TRUE((*animator)->net_store(packet, {}));
        ASSERT_TRUE(packet.seek(0));
        ASSERT_TRUE((*animator)->net_load(packet, {}));
        check(0, 0, 0);
    });

// Use authored items with actual handedness instead of test-only overrides.
std::expected<std::shared_ptr<Item>, StarException>
hud_authored_item(ItemDatabase const& database, ItemType requiredType, bool twoHanded) {
    auto names = database.all_items();
    names.sort();
    for (auto const& name : names) {
        auto type = database.item_type(name);
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type != requiredType)
            continue;
        auto item = database.from_json(name);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (*item && (*item)->two_handed() == twoHanded)
            return *item;
    }
    return std::unexpected(ItemException("HUD inventory regression requires an authored item with "
                                         "the requested type and handedness"));
}

std::expected<BagSlot, StarException>
hud_item_bag_slot(Root& root, PlayerInventory const& inventory, std::shared_ptr<Item> const& item) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/player.config:inventory.itemBags");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto bags = config->as<JsonObject>();
    if (!bags)
        return std::unexpected(std::move(bags.error()));
    auto names = bags->keys();
    names.sort();
    for (auto const& name : names) {
        auto bag = inventory.bag_contents(name);
        if (!bag || bag->size() < 2)
            continue;
        auto allowed = inventory.item_allowed_in_bag(item, name);
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        if (*allowed)
            // An empty earlier slot must not steal the cursor's native return slot.
            return BagSlot{name, static_cast<std::uint8_t>(bag->size() - 1)};
    }
    return std::unexpected(
        ItemException("HUD inventory regression requires a configured accepting bag"));
}

const GameTestRegistration HUD_INVENTORY_LINKS(
    "HudDomainTest", "InventoryLinksPreserveCursorOwnership", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto created = PlayerInventory::create(root);
        ASSERT_TRUE(created) << created.error().what();
        auto& inventory = **created;
        ASSERT_GE(inventory.custom_bar_indexes(), 2u);
        auto expectSlot =
            [](std::expected<std::optional<InventorySlot>, StarException> const& actual,
               std::optional<InventorySlot> const& expected) {
                ASSERT_TRUE(actual) << actual.error().what();
                EXPECT_TRUE(*actual == expected);
            };
        auto expectItem = [](std::expected<std::shared_ptr<Item>, StarException> const& actual,
                             Json const& descriptor) {
            ASSERT_TRUE(actual) << actual.error().what();
            if (descriptor.is_null()) {
                EXPECT_FALSE(*actual);
                return;
            }
            ASSERT_TRUE(*actual);
            EXPECT_EQ((*actual)->descriptor().to_json(), descriptor);
        };
        auto oneHanded = hud_authored_item(**database, ItemType::Consumable, false);
        ASSERT_TRUE(oneHanded) << oneHanded.error().what();
        auto twoHanded = hud_authored_item(**database, ItemType::MiningTool, true);
        ASSERT_TRUE(twoHanded) << twoHanded.error().what();
        Json const oneDescriptor = (*oneHanded)->descriptor().to_json();
        Json const twoDescriptor = (*twoHanded)->descriptor().to_json();
        auto oneSlot = hud_item_bag_slot(root, inventory, *oneHanded);
        auto twoSlot = hud_item_bag_slot(root, inventory, *twoHanded);
        ASSERT_TRUE(oneSlot) << oneSlot.error().what();
        ASSERT_TRUE(twoSlot) << twoSlot.error().what();
        if (*oneSlot == *twoSlot)
            --twoSlot->index;
        ASSERT_EQ(inventory.set_item(*oneSlot, *oneHanded), true);
        ASSERT_EQ(inventory.set_item(*twoSlot, *twoHanded), true);
        ASSERT_TRUE(inventory.set_custom_bar_secondary_slot(1, InventorySlot(*oneSlot)));
        ASSERT_TRUE(inventory.shift_swap(*oneSlot));
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(SwapSlot())));
        ASSERT_TRUE(inventory.link_custom_bar_swap(0, false));
        EXPECT_FALSE(inventory.swap_slot_item());
        expectItem(inventory.items_at(*oneSlot), oneDescriptor);
        expectSlot(inventory.custom_bar_secondary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));

        ASSERT_TRUE(inventory.set_custom_bar_primary_slot(1, InventorySlot(*twoSlot)));
        ASSERT_TRUE(inventory.shift_swap(*twoSlot));
        auto beforeInvalid = inventory.store();
        ASSERT_TRUE(beforeInvalid) << beforeInvalid.error().what();
        for (bool primary : {false, true}) {
            EXPECT_FALSE(inventory.link_custom_bar_swap(inventory.custom_bar_indexes(), primary));
            EXPECT_FALSE(inventory.clear_custom_bar_link(inventory.custom_bar_indexes(), primary));
            auto afterInvalid = inventory.store();
            ASSERT_TRUE(afterInvalid) << afterInvalid.error().what();
            EXPECT_EQ(*afterInvalid, *beforeInvalid);
        }
        // Dropping onto the right half redirects a two-handed tool to primary,
        // returns it to its exact bag slot, and retargets all existing cursor links.
        ASSERT_TRUE(inventory.link_custom_bar_swap(0, false));
        EXPECT_FALSE(inventory.swap_slot_item());
        expectItem(inventory.items_at(*twoSlot), twoDescriptor);
        expectSlot(inventory.custom_bar_primary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        expectSlot(inventory.custom_bar_primary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        expectSlot(inventory.custom_bar_secondary_slot(0),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        ASSERT_TRUE(inventory.select_action_bar_location(CustomBarIndex(0)));
        expectItem(inventory.primary_held_item(), twoDescriptor);
        expectItem(inventory.secondary_held_item(), {});
        ASSERT_TRUE(inventory.clear_custom_bar_link(0, false));
        expectSlot(inventory.custom_bar_primary_slot(0), std::optional<InventorySlot>{});
        expectItem(inventory.secondary_held_item(), oneDescriptor);
        expectItem(inventory.items_at(*twoSlot), twoDescriptor);
        expectSlot(inventory.custom_bar_primary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*twoSlot)));
        ASSERT_TRUE(inventory.clear_custom_bar_link(0, false));
        expectSlot(inventory.custom_bar_secondary_slot(0), std::optional<InventorySlot>{});
        expectItem(inventory.items_at(*oneSlot), oneDescriptor);
        expectSlot(inventory.custom_bar_secondary_slot(1),
                   std::optional<InventorySlot>(InventorySlot(*oneSlot)));
        auto items = inventory.all_items();
        ASSERT_TRUE(items) << items.error().what();
        EXPECT_EQ(items->size(), 2u);
        // Empty-cursor clicks select a valid cell, but cannot install an invalid
        // selection that would make subsequent held-item queries fail.
        ASSERT_TRUE(inventory.link_custom_bar_swap(1, false));
        EXPECT_TRUE(inventory.selected_action_bar_location() ==
                    SelectedActionBarLocation(CustomBarIndex(1)));
        auto beforeEmptyInvalid = inventory.store();
        ASSERT_TRUE(beforeEmptyInvalid) << beforeEmptyInvalid.error().what();
        for (bool primary : {false, true}) {
            EXPECT_FALSE(inventory.link_custom_bar_swap(inventory.custom_bar_indexes(), primary));
            EXPECT_FALSE(inventory.clear_custom_bar_link(inventory.custom_bar_indexes(), primary));
            auto afterEmptyInvalid = inventory.store();
            ASSERT_TRUE(afterEmptyInvalid) << afterEmptyInvalid.error().what();
            EXPECT_EQ(*afterEmptyInvalid, *beforeEmptyInvalid);
        }
    });

auto inventory_transaction_probe(Root& root) {
    Json layout = JsonObject{{"customBarGroups", 2},
                             {"customBarIndexes", 2},
                             {"itemBags", JsonObject{{"active", JsonObject{{"size", 1}}},
                                                     {"omitted", JsonObject{{"size", 1}}}}}};
    return NetElementTop<PlayerInventory>::create(root, std::move(layout), JsonObject{});
}

const GameTestRegistration INVENTORY_DISK_RETRY(
    "PlayerInventoryTest", "LateDiskFailureKeepsLiveBagsAndOverflow", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto inventory = inventory_transaction_probe(root);
        auto versioning = root.content().get<VersioningDatabase>();
        auto item = ItemDescriptor::create("perfectlygenericitem", 1);
        if (!GameTest::check(inventory && versioning && item,
                             "create a live inventory and versioned item descriptor"))
            return;

        auto oldItem = item->with_count(2).disk_store(**versioning);
        auto newItem = item->with_count(3).disk_store(**versioning);
        auto pendingItem = item->with_count(4).disk_store(**versioning);
        auto nextOverflow = item->with_count(5).disk_store(**versioning);
        auto empty = (*inventory)->store();
        if (!GameTest::check(oldItem && newItem && pendingItem && nextOverflow && empty,
                             "encode real item saves and a blank inventory"))
            return;
        auto initial = empty->set("itemBags", JsonObject{{"active", JsonArray{*oldItem}},
                                                         {"omitted", JsonArray{*oldItem}},
                                                         {"retired", JsonArray{*pendingItem}}});
        if (!GameTest::check(initial && (*inventory)->load(*initial),
                             "seed the live inventory and overflow from a removed bag"))
            return;
        auto active = (*inventory)->bag_contents("active");
        auto omitted = (*inventory)->bag_contents("omitted");
        if (!GameTest::check(active && omitted, "borrow both live bag objects"))
            return;
        auto liveItem = active->at(0);
        auto retained = omitted->at(0);
        auto before = (*inventory)->store();
        if (!GameTest::check(liveItem && *liveItem && retained && *retained && before,
                             "record the current inventory and both item identities"))
            return;

        auto revised =
            before
                ->set("itemBags", JsonObject{{"active", JsonArray{*newItem}},
                                             {"retired", JsonArray{*nextOverflow}}})
                .and_then([&](Json const& save) { return save.set("swapSlot", *newItem); })
                .and_then([](Json const& save) {
                    return save.set("currencies", JsonObject{{"legacy-token", 17}});
                })
                .and_then([](Json const& save) { return save.set("customBarGroup", 1); })
                .and_then([](Json const& save) { return save.set("selectedActionBar", 1); })
                .and_then([&](Json const& save) { return save.set("inspectionTool", *newItem); })
                .and_then([](Json const& save) { return save.set("equipmentVisibilityMask", 0); });
        auto broken = revised.and_then([](Json const& save) {
            return save.set("inspectionTool", Json("not a versioned item record"));
        });
        if (!GameTest::
                check(revised && broken,
                      "construct good and corrupt replacements with different preceding fields"))
            return;
        if (!GameTest::check(!(*inventory)->load(*broken),
                             "reject corruption of the last essential-item record"))
            return;
        GameTest::check((*inventory)->store() == *before && active->at(0) == *liveItem &&
                            omitted->at(0) == *retained &&
                            (*inventory)->bag_contents("active") == active &&
                            (*inventory)->bag_contents("omitted") == omitted,
                        "failed replacement does not publish any field or replace bag or stack "
                        "identities");
        auto overflow = (*inventory)->pull_overflow();
        GameTest::check(overflow.size() == 1 && overflow.front() && overflow.front()->count() == 4,
                        "failed replacement does not lose the previous overflow");

        if (!GameTest::check((*inventory)->load(*revised).has_value(),
                             "retry the corrected replacement"))
            return;
        auto replacement = active->at(0);
        auto inspectionTool = (*inventory)->essential_item(EssentialItem::InspectionTool);
        auto swap = (*inventory)->swap_slot_item();
        GameTest::check(replacement && *replacement && *replacement != *liveItem &&
                            (*replacement)->count() == 3 &&
                            (*inventory)->bag_contents("active") == active &&
                            (*inventory)->bag_contents("omitted") == omitted &&
                            omitted->at(0) == *retained,
                        "retry updates the exposed active bag in place and preserves a missing "
                        "legacy bag");
        GameTest::check(swap && swap->count() == 3 && inspectionTool &&
                            inspectionTool->count() == 3 &&
                            (*inventory)->currency("legacy-token") == 17 &&
                            (*inventory)->custom_bar_group() == 1 &&
                            (*inventory)->selected_action_bar_location() ==
                                SelectedActionBarLocation(CustomBarIndex{1}) &&
                            !(*inventory)->equipment_visibility(EquipmentSlot::Head),
                        "retry publishes the new slots, balance, selection, and visibility");
        overflow = (*inventory)->pull_overflow();
        GameTest::check(overflow.size() == 1 && overflow.front() && overflow.front()->count() == 5,
                        "retry publishes only the replacement overflow");
    });

const GameTestRegistration INVENTORY_NETWORK_RETRY(
    "PlayerInventoryTest", "NetworkItemRetriesAfterBuilderFailure", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "inventory-net-retry");
        if (!GameTest::check(settings.has_value(), "configure the isolated fixture root"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetDirectories.clear();
        settings->assetSources = {
            overlay};  // No perfectlygenericitem fallback: construction errors reach the receiver.
        if (!GameTest::check(bool(File::create_directory(File::relative_to(overlay, "items"))),
                             "create item defaults directory"))
            return;
        auto written = write_test_assets(
            overlay,
            {{"preload.config", "[]"},
             {"metamaterials.config", "[]"},
             {"client.config", R"({"defaultFootstepSound":"/fixture.ogg"})"},
             {"codex.config", "{}"},
             {"items/defaultParameters.config",
              R"({"defaultMaxStack":10,"missingIcon":[],"defaultPrice":0,"defaultTimeToLive":10,"pickupSounds":[]})"},
             {"inventory-net-retry.item",
              R"({"itemName":"inventory-net-retry","rarity":"common","builder":"/inventory-net-retry.lua"})"},
             {"inventory-net-retry.lua", R"LUA(
      function build(_, config, parameters)
        if root.getConfiguration("inventoryNetRetryBlocked") then
          error("inventory item construction is blocked")
        end
        if parameters.reenter then
          sb.logInfo("inventory network item construction reentry")
        end
        return config, parameters
      end
    )LUA"}});
        if (!GameTest::check(written.has_value(),
                             "write actual item defaults, config, and Lua builder"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!GameTest::check(root.has_value(), "create the isolated root"))
            return;
        auto config = (*root)->configuration();
        ASSERT_TRUE(config) << config.error().what();
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto sender = inventory_transaction_probe(**root);
        ASSERT_TRUE(sender) << sender.error().what();
        auto receiver = inventory_transaction_probe(**root);
        ASSERT_TRUE(receiver) << receiver.error().what();
        ASSERT_TRUE((*config)->set("inventoryNetRetryBlocked", false));

        constexpr auto TOOL = EssentialItem::WireTool;
        auto original = (*database)->from_json("inventory-net-retry");
        if (!GameTest::check(original && *original, "create the original authored item"))
            return;
        auto baseline = (*sender)->write_net_state();
        if (!GameTest::check(baseline && (*receiver)->read_net_state(baseline->first) &&
                                 (*receiver)->enable_net_interpolation(),
                             "synchronize the initial state and enable interpolation"))
            return;
        (*sender)->set_essential_item(TOOL, *original);
        auto delta = (*sender)->write_net_state(baseline->second);
        if (!GameTest::check(delta && !delta->first.empty() &&
                                 (*config)->set("inventoryNetRetryBlocked", true),
                             "publish the authored item while making construction on receive fail"))
            return;
        if (!GameTest::
                check((*receiver)->read_net_state(delta->first, 1.0f) &&
                          !(*receiver)->essential_item(TOOL),
                      "a queued descriptor is not visible before the interpolation deadline"))
            return;
        if (!GameTest::check(!(*receiver)->tick_net_interpolation(1.0f) &&
                                 !(*receiver)->essential_item(TOOL),
                             "the due descriptor really fails before publishing an item"))
            return;
        GameTest::
            check(!(*receiver)->tick_net_interpolation(0.0f) && !(*receiver)->essential_item(TOOL),
                  "the failed descriptor remains pending and fails again without another packet");
        if (!GameTest::check((*config)->set("inventoryNetRetryBlocked", false) &&
                                 (*receiver)->tick_net_interpolation(0.0f),
                             "repair the builder's configuration and retry without resending"))
            return;
        auto replica = (*receiver)->essential_item(TOOL);
        if (!GameTest::check(replica && replica->descriptor() == (*original)->descriptor(),
                             "retry publishes the authored item"))
            return;
        GameTest::check((*receiver)->tick_net_interpolation(0.0f) &&
                            (*receiver)->essential_item(TOOL) == replica,
                        "acknowledged descriptor is not rebuilt");

        auto intermediate =
            (*database)->from_json(JsonObject{{"name", "inventory-net-retry"},
                                              {"parameters", JsonObject{{"reenter", true}}}});
        if (!GameTest::check(intermediate && *intermediate,
                             "create a replacement that logs during construction"))
            return;
        (*sender)->set_essential_item(TOOL, *intermediate);
        auto older = (*sender)->write_net_state(delta->second);
        if (!GameTest::check(older && !older->first.empty(), "write the replacement delta"))
            return;
        (*sender)->set_essential_item(TOOL, {});
        auto newer = (*sender)->write_net_state(older->second);
        if (!GameTest::check(newer && !newer->first.empty(),
                             "write a newer delta clearing the field"))
            return;

        class ConstructionSink : public LogSink {
        public:
            std::function<std::expected<void, StarException>()> onConstruction;
            [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                                 LogLevel) override {
                if (message.find("inventory network item construction reentry") !=
                    std::string_view::npos) {
                    if (auto callback = std::exchange(onConstruction, {}))
                        return callback();
                }
                return {};
            }
        };
        auto sink = std::make_shared<ConstructionSink>();
        sink->set_level(LogLevel::Info);
        sink->onConstruction = [&] { return (*receiver)->read_net_state(newer->first); };
        (*root)->logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { (*root)->logger().remove_sink(sink); });
        if (!GameTest::check((*receiver)->read_net_state(older->first) && !sink->onConstruction &&
                                 !(*receiver)->essential_item(TOOL),
                             "a newer reentrant update supersedes the completed construction of an "
                             "older item"))
            return;

        (*sender)->set_essential_item(TOOL, *original);
        auto queued = (*sender)->write_net_state(newer->second);
        if (!GameTest::check(queued && (*receiver)->read_net_state(queued->first, 1.0f) &&
                                 !(*receiver)->essential_item(TOOL),
                             "queue another delayed update without applying it"))
            return;
        auto flushed = (*receiver)->disable_net_interpolation();
        auto visible = (*receiver)->essential_item(TOOL);
        GameTest::check(flushed && visible && visible->descriptor() == (*original)->descriptor(),
                        "disabling interpolation applies its final queued descriptor");
    });

const GameTestRegistration PENDING_INTERACTION_COMPLETION(
    "InteractionQueueTest", "PendingAtObservationDeliversOnNextPoll", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;

        struct CompleteOnSecondPoll {
            RpcPromiseKeeper<InteractAction> keeper;
            unsigned& polls;
            std::expected<void, StarException> poll() {
                if (++polls == 2)
                    return keeper.fulfill({InteractActionType::ShowPopup, 17, "ready"});
                return {};
            }
            std::expected<void, StarException> cancel() {
                return {};
            }
        };
        unsigned polls = 0;
        auto [source, keeper] = RpcPromise<InteractAction>::make_pair();
        auto observation = source.with_cancellation({}, "cancelled",
                                                    CompleteOnSecondPoll{std::move(keeper), polls});
        ASSERT_TRUE(observation) << observation.error().what();
        player.queue_interact_action(std::move(*observation));

        auto pending = player.pull_interact_actions();
        ASSERT_TRUE(pending) << pending.error().what();
        EXPECT_TRUE(pending->empty());
        EXPECT_EQ(polls, 1u);
        auto completed = player.pull_interact_actions();
        ASSERT_TRUE(completed) << completed.error().what();
        ASSERT_EQ(completed->size(), 1u);
        EXPECT_EQ(completed->front().entityId, 17);
        EXPECT_EQ(completed->front().data, Json("ready"));
        auto drained = player.pull_interact_actions();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());
        EXPECT_EQ(polls, 2u);
    });

const GameTestRegistration RETRY_INTERACTION_BATCH(
    "InteractionQueueTest", "DiagnosticPreservesSiblingsAndStableOrder", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        using Promise = RpcPromise<InteractAction>;
        auto action = [](EntityId id) {
            return InteractAction{InteractActionType::Message, id, Json(id)};
        };

        auto [first, firstKeeper] = Promise::make_pair();
        auto [later, laterKeeper] = Promise::make_pair();
        auto shared = Promise::make_fulfilled(action(2));
        unsigned attempts = 0;
        auto retry = Promise::make_fulfilled(action(4)).wrap(
            [&](InteractAction value) -> std::expected<InteractAction, StarException> {
                if (++attempts == 1)
                    return std::unexpected(StarException("retry interaction"));
                return value;
            });
        ASSERT_TRUE(retry) << retry.error().what();
        auto [cancelled, cancelKeeper] = Promise::make_pair();
        auto didCancel = cancelKeeper.cancel("cancelled");
        ASSERT_TRUE(didCancel && *didCancel);
        player.queue_interact_action(std::move(first));
        player.queue_interact_action(shared);
        player.queue_interact_action(Promise::make_failed("failed"));
        player.queue_interact_action(std::move(*retry));
        player.queue_interact_action(std::move(later));
        player.queue_interact_action(std::move(cancelled));
        ASSERT_TRUE(player.interact(action(7)));

        auto diagnostic = player.pull_interact_actions();
        ASSERT_FALSE(diagnostic);
        EXPECT_NE(std::string_view(diagnostic.error().what()).find("retry interaction"),
                  std::string_view::npos);
        auto delivered = player.pull_interact_actions();
        ASSERT_TRUE(delivered) << delivered.error().what();
        ASSERT_EQ(delivered->size(), 3u);
        EXPECT_EQ((*delivered)[0].entityId, 2);
        EXPECT_EQ((*delivered)[1].entityId, 4);
        EXPECT_EQ((*delivered)[2].entityId, 7);
        EXPECT_EQ(attempts, 2u);
        auto sibling = shared.result();
        ASSERT_TRUE(sibling && *sibling);
        EXPECT_EQ((*sibling)->data, Json(2));

        ASSERT_TRUE(laterKeeper.fulfill(action(5)));
        ASSERT_TRUE(firstKeeper.fulfill(action(1)));
        auto remaining = player.pull_interact_actions();
        ASSERT_TRUE(remaining) << remaining.error().what();
        ASSERT_EQ(remaining->size(), 2u);
        EXPECT_EQ((*remaining)[0].entityId, 1);
        EXPECT_EQ((*remaining)[1].entityId, 5);
        auto drained = player.pull_interact_actions();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());
    });

const GameTestRegistration HUD_RADIO_DEQUEUE(
    "HudDomainTest", "RadioUniqueAccountingOccursAtDequeue", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        auto message = [](String const& id, bool unique, bool important = false) {
            return Json(JsonObject{{"messageId", id},
                                   {"type", "generic"},
                                   {"unique", unique},
                                   {"important", important},
                                   {"text", id},
                                   {"portraitImage", ""}});
        };
        auto unique = message("hud-domain-unique", true);
        ASSERT_TRUE(player.queue_radio_message(unique));
        ASSERT_TRUE(player.queue_radio_message(unique));
        EXPECT_FALSE(player.log().has_radio_message("hud-domain-unique"));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-normal", false)));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-important-a", true, true)));
        ASSERT_TRUE(player.queue_radio_message(message("hud-domain-important-b", true, true)));
        EXPECT_TRUE(player.interrupt_radio_message());
        EXPECT_FALSE(player.interrupt_radio_message());
        for (auto const& id : {String("hud-domain-important-b"), String("hud-domain-important-a"),
                               String("hud-domain-unique"), String("hud-domain-normal")}) {
            EXPECT_FALSE(player.log().has_radio_message(id));
            auto next = player.pull_pending_radio_message();
            ASSERT_TRUE(next) << next.error().what();
            ASSERT_TRUE(*next);
            EXPECT_EQ((**next).messageId, id);
            EXPECT_EQ(player.log().has_radio_message(id), id != "hud-domain-normal");
        }
        auto empty = player.pull_pending_radio_message();
        ASSERT_TRUE(empty);
        EXPECT_FALSE(*empty);  // The duplicate pending unique message was not replayed.
        ASSERT_TRUE(player.queue_radio_message(unique));
        empty = player.pull_pending_radio_message();
        ASSERT_TRUE(empty);
        EXPECT_FALSE(*empty);  // Dequeue, not UI completion, suppresses later resends.
        for (int replay = 0; replay != 2; ++replay) {
            ASSERT_TRUE(player.queue_radio_message(message("hud-domain-normal", false)));
            auto next = player.pull_pending_radio_message();
            ASSERT_TRUE(next && *next);
            EXPECT_EQ((**next).messageId, String("hud-domain-normal"));
            EXPECT_FALSE(player.log().has_radio_message("hud-domain-normal"));
        }
        // The consumed unique set is player-owned, not a shared queue/database cache.
        auto other = (*factory)->create();
        ASSERT_TRUE(other) << other.error().what();
        ASSERT_TRUE((*other)->queue_radio_message(unique));
        auto next = (*other)->pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, String("hud-domain-unique"));
    });

const GameTestRegistration HUD_RADIO_DELAYED(
    "HudDomainTest", "RadioDelayedDispatchPreservesEventOrder", [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        auto& player = scene.player();

        auto message = [](String const& id, bool important = false,
                          String const& type = "generic") {
            return Json(JsonObject{{"messageId", id},
                                   {"type", type},
                                   {"unique", false},
                                   {"important", important},
                                   {"text", id},
                                   {"portraitImage", ""}});
        };
        auto expectMessages = [&](std::initializer_list<String> ids) {
            for (auto const& id : ids) {
                auto next = player.pull_pending_radio_message();
                ASSERT_TRUE(next) << next.error().what();
                ASSERT_TRUE(*next) << id.utf8();
                EXPECT_EQ((**next).messageId, id);
                EXPECT_EQ((**next).text, id);  // Re-requests must not replace the original payload.
            }
            auto empty = player.pull_pending_radio_message();
            ASSERT_TRUE(empty) << empty.error().what();
            EXPECT_FALSE(*empty);
        };

        constexpr float DT = 1.0f / 64.0f;
        ASSERT_TRUE(player.queue_radio_message(message("radio-survivor-a"), 4 * DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-normal-a"), DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-important-a", true), DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-survivor-b"), 4 * DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-rushed"), 32 * DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-normal-b"), DT));
        ASSERT_TRUE(player.queue_radio_message(message("radio-important-b", true), DT));
        auto mission = message("radio-mission", false, "mission");
        ASSERT_TRUE(player.queue_radio_message(mission, 3 * DT));
        ASSERT_TRUE(player.queue_radio_message(
            mission));  // Mission repeats never accelerate an accepted request.
        ASSERT_TRUE(
            player.queue_radio_message(message("radio-survivor-a"),
                                       DT));  // A positive duplicate leaves the deadline alone.
        ASSERT_TRUE(player.receive_message(SERVER_CONNECTION_ID, "queueRadioMessage",
                                           {JsonObject{{"messageId", "radio-rushed"},
                                                       {"type", "generic"},
                                                       {"important", true},
                                                       {"text", "replacement"},
                                                       {"portraitImage", ""}}}));
        EXPECT_FALSE(player.interrupt_radio_message());
        expectMessages({});

        ASSERT_TRUE(player.queue_radio_message(message("radio-pending")));
        ASSERT_TRUE(world->update(DT));
        EXPECT_TRUE(player.interrupt_radio_message());
        EXPECT_FALSE(player.interrupt_radio_message());
        expectMessages({"radio-important-b", "radio-important-a", "radio-pending", "radio-normal-a",
                        "radio-rushed", "radio-normal-b"});

        ASSERT_TRUE(world->update(DT));
        expectMessages({});
        ASSERT_TRUE(world->update(DT));
        expectMessages({"radio-mission"});
        EXPECT_FALSE(player.log().has_radio_message("radio-mission"));
        ASSERT_TRUE(player.queue_radio_message(mission));
        expectMessages({});
        ASSERT_TRUE(world->update(DT));
        expectMessages({"radio-survivor-a", "radio-survivor-b"});
        ASSERT_TRUE(world->update(DT));
        expectMessages({});
    });

const GameTestRegistration HUD_RADIO_SPECIES(
    "HudDomainTest", "RadioSpeciesOverrideUsesShipThenPlayer", [](GameTest& fixture) {
        auto factory = fixture.root().content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto created = (*factory)->create();
        ASSERT_TRUE(created) << created.error().what();
        auto& player = **created;
        auto const playerSpecies = player.species();
        String const shipSpecies = playerSpecies == "avian" ? String("human") : String("avian");
        player.set_ship_species(shipSpecies);
        Json const nestedOverride = JsonObject{{"text", "nested"}, {"senderName", "nested sender"}};
        Json const shipOverride =
            JsonObject{{"text", "ship"},
                       {"speciesMessage", JsonObject{{playerSpecies, nestedOverride}}}};
        Json const config =
            JsonObject{{"messageId", "radio-override"},
                       {"type", "generic"},
                       {"unique", false},
                       {"text", "base"},
                       {"portraitImage", ""},
                       {"speciesMessage",
                        JsonObject{{playerSpecies, JsonObject{{"text", "player"}}}}},
                       {"speciesAiMessage", JsonObject{{shipSpecies, shipOverride}}}};

        ASSERT_TRUE(player.queue_radio_message(config));
        auto next = player.pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, "radio-override");
        EXPECT_EQ((**next).text, "nested");
        EXPECT_EQ((**next).senderName, "nested sender");

        player.set_ship_species(playerSpecies);
        ASSERT_TRUE(player.queue_radio_message(config));
        next = player.pull_pending_radio_message();
        ASSERT_TRUE(next && *next);
        EXPECT_EQ((**next).messageId, "radio-override");
        EXPECT_EQ((**next).text, "player");
    });

std::expected<std::unique_ptr<Root>, StarException> make_radio_test_root(GameTest& fixture,
                                                                         String const& directory) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "radio-domain");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetSources = {overlay};
    auto written = write_test_assets(overlay, {
                                                  {"preload.config", "[]"},
                                                  {"radiomessages.config", R"({
      "messageDefaults": {
        "type": "generic", "unique": true, "important": false, "text": "default text",
        "senderName": "default sender", "portraitImage": "", "portraitFrames": 1,
        "portraitSpeed": 1, "textSpeed": 2, "persistTime": 1, "chatterSound": "",
        "speciesAiMessage": {
          "avian": {"text": "default ship", "speciesMessage": {"floran": {"text": "nested player"}}}
        },
        "speciesMessage": {"floran": {"text": "default player"}}
      }
    })"},
                                                  {"radio-test.radiomessages", R"({
      "radio-target": {
        "messageId": "ignored-configured-id", "text": "named base", "senderName": "named sender",
        "speciesAiMessage": {"novakid": {"text": "named ship"}},
        "speciesMessage": {"apex": {"text": "named player"}}
      }
    })"},
                                              });
    if (!written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration HUD_RADIO_DEFAULT_VARIANTS(
    "HudDomainTest", "RadioDefaultSpeciesAndAliasResolution", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        auto checkSelection = [&](Json const& config, String const& ship, String const& player,
                                  String const& text) {
            auto resolved = (*catalog)->resolve_radio_message(config, ship, player);
            if (!fixture.check(bool(resolved), resolved ? "" : resolved.error().what()))
                return;
            fixture.check(resolved->messageId == "radio-target" &&
                              resolved->senderName == "named sender" && resolved->text == text,
                          Star::format("resolve ship={}, player={} to radio-target with text '{}'; "
                                       "got id='{}', sender='{}', text='{}'",
                                       ship, player, text, resolved->messageId,
                                       resolved->senderName, resolved->text));
        };
        Json const named("radio-target");
        fixture.check(bool((*catalog)->validate_radio_message(named)),
                      "validate a known catalog name without species");
        checkSelection(named, "avian", "floran", "nested player");
        checkSelection(named, "avian", "apex", "default ship");
        checkSelection(named, "human", "floran", "default player");
        checkSelection(named, "novakid", "floran", "named ship");
        checkSelection(named, "human", "apex", "named player");
        checkSelection(named, "human", "human", "named base");

        Json const alias =
            JsonObject{{"messageId", "radio-alias-parent"},
                       {"senderName", "alias parent sender"},
                       {"speciesAiMessage", JsonObject{{"avian", "radio-target"}}},
                       {"speciesMessage",
                        JsonObject{{"apex", JsonObject{{"text", "alias parent player"}}}}}};
        fixture.check(bool((*catalog)->validate_radio_message(alias)),
                      "validate a custom species branch that aliases a known name");
        checkSelection(alias, "avian", "floran", "nested player");
        checkSelection(alias, "avian", "apex", "default ship");
        auto fallback = (*catalog)->resolve_radio_message(alias, "human", "apex");
        fixture.check(fallback && fallback->messageId == "radio-alias-parent" &&
                          fallback->text == "alias parent player",
                      "leave the parent ID and its own player branch intact when the alias does "
                      "not match");
    });

const GameTestRegistration HUD_RADIO_VALIDATION(
    "HudDomainTest", "RadioValidationRejectsUnknownAndUnselectedBranches", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        Json const unknown("radio-regression-missing-name");
        auto unknownValidation = (*catalog)->validate_radio_message(unknown);
        auto unknownResolution = (*catalog)->resolve_radio_message(unknown, "avian", "floran");
        fixture.check(!unknownValidation && std::string_view(unknownValidation.error().what())
                                                .contains("radio-regression-missing-name"),
                      "validate rejects an unknown name and identifies it");
        fixture.check(!unknownResolution && std::string_view(unknownResolution.error().what())
                                                .contains("radio-regression-missing-name"),
                      "resolve rejects the same unknown name and identifies it");

        auto withUnselectedText = [](Json text) -> Json {
            Json const nested = JsonObject{{"text", std::move(text)}};
            Json const unselected = JsonObject{{"speciesMessage", JsonObject{{"floran", nested}}}};
            return JsonObject{{"messageId", "radio-validation-probe"},
                              {"speciesAiMessage", JsonObject{{"apex", unselected}}}};
        };
        auto valid = withUnselectedText("unselected nested text");
        fixture.check(bool((*catalog)->validate_radio_message(valid)),
                      "validate a well-formed unselected nested branch");
        auto selected = (*catalog)->resolve_radio_message(valid, "avian", "floran");
        fixture.check(selected && selected->text == "nested player",
                      "the control resolves the default avian/floran path");
        auto malformed = withUnselectedText(JsonArray{});
        fixture.check(!(*catalog)->validate_radio_message(malformed),
                      "validation checks the malformed text in an unselected nested branch");
        fixture.check(!(*catalog)->resolve_radio_message(malformed, "avian", "floran"),
                      "resolve cannot hide a malformed apex branch behind the valid avian/floran "
                      "path");
    });

const GameTestRegistration
    HUD_RADIO_NUMBERS("HudDomainTest", "RadioTimingAndFrameDomains", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = make_radio_test_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "" : root.error().what()))
            return;
        auto catalog = (*root)->content().get<RadioMessageDatabase>();
        if (!fixture.check(bool(catalog), catalog ? "" : catalog.error().what()))
            return;

        constexpr auto MAX_FRAMES = std::numeric_limits<int>::max();
        Json const immediate = JsonObject{{"messageId", "radio-immediate"},
                                          {"portraitFrames", MAX_FRAMES},
                                          {"portraitSpeed", 0},
                                          {"textSpeed", 0},
                                          {"persistTime", 0}};
        fixture.check(bool((*catalog)->validate_radio_message(immediate)),
                      "immediate text permits zero portrait speed and persistence");
        auto shown = (*catalog)->resolve_radio_message(immediate, "avian", "floran");
        fixture.check(shown && shown->portraitFrames == MAX_FRAMES && shown->portraitSpeed == 0 &&
                          shown->textSpeed == 0 && shown->persistTime == 0,
                      "immediate text preserves boundary values through species resolution");

        Json const scrolling = JsonObject{{"messageId", "radio-scrolling"},
                                          {"portraitFrames", 1},
                                          {"portraitSpeed", 0.5},
                                          {"textSpeed", 2},
                                          {"persistTime", 0}};
        fixture.check(bool((*catalog)->validate_radio_message(scrolling)),
                      "scrolling accepts a positive portrait speed");
        auto scrolled = (*catalog)->resolve_radio_message(scrolling, "avian", "floran");
        fixture.check(scrolled && scrolled->portraitFrames == 1 &&
                          scrolled->portraitSpeed == 0.5f && scrolled->textSpeed == 2 &&
                          scrolled->persistTime == 0,
                      "scrolling preserves animation and text rates");

        auto reject = [&](Json const& base, String const& field, Json value,
                          std::string_view reason) {
            auto invalid = base.set(field, std::move(value));
            if (!fixture.check(bool(invalid), invalid ? "" : invalid.error().what()))
                return;
            fixture.check(!(*catalog)->validate_radio_message(*invalid),
                          Star::format("validate rejects {} ({})", field, reason));
            fixture.check(!(*catalog)->resolve_radio_message(*invalid, "avian", "floran"),
                          Star::format("resolve rejects {} ({})", field, reason));
        };
        reject(scrolling, "portraitSpeed", 0, "zero divisor during scrolling");
        reject(immediate, "portraitSpeed", -1, "negative speed even when text is immediate");
        reject(scrolling, "portraitFrames", 0, "zero frame divisor");
        reject(scrolling, "portraitFrames", -1, "negative frame count");
        reject(scrolling, "portraitFrames", std::int64_t{MAX_FRAMES} + 1,
               "one above the int bound");
        reject(scrolling, "portraitFrames", (std::int64_t{1} << 32) + 1,
               "overwide count that would narrow to one");
        reject(scrolling, "portraitFrames", 1e100,
               "finite count outside the int64 conversion range");
        for (String const& field :
             {String("portraitSpeed"), String("textSpeed"), String("persistTime")}) {
            reject(scrolling, field, -1, "negative timing");
            reject(scrolling, field, std::numeric_limits<double>::max(),
                   "finite value overflowing float");
            reject(scrolling, field, std::numeric_limits<double>::min(),
                   "positive value narrowing to zero");
        }

        // Preserve the nonfinite binary64 inputs under the Release floating-point flags.
        for (std::uint64_t bits :
             {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL}) {
            volatile std::uint64_t runtimeBits = bits;
            Json const nonfinite(std::bit_cast<double>(std::uint64_t(runtimeBits)));
            auto stored = nonfinite.as<double>();
            if (!fixture.check(stored && std::bit_cast<std::uint64_t>(*stored) == bits,
                               "retain nonfinite radio fixture bits"))
                return;
            reject(immediate, "portraitFrames", nonfinite, "nonfinite frame count");
            for (String const& field :
                 {String("portraitSpeed"), String("textSpeed"), String("persistTime")})
                reject(immediate, field, nonfinite, "nonfinite timing");
        }
    });

const GameTestRegistration HUD_WORLD_VIEWS(
    "HudDomainTest", "WorldPortraitDeltasFollowNativeEntityIdentity", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage) << storage.error().what();
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = root.content().get<NpcDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto variant =
            (*database)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject());
        ASSERT_TRUE(variant) << variant.error().what();
        auto first = (*database)->create_npc(*variant);
        auto second = (*database)->create_npc(*variant);
        ASSERT_TRUE(first) << first.error().what();
        ASSERT_TRUE(second) << second.error().what();
        (*first)->set_position(Vec2F(2046, 1024));
        (*second)->set_position(Vec2F(100, 1024));
        ASSERT_TRUE((*world)->add_entity(*first));
        ASSERT_TRUE((*world)->add_entity(*second));
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto context = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_world_callbacks(root.spatial_logger(), **world);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("world", *callbacks));
        ASSERT_TRUE(context->set("firstId", (*first)->entity_id()));
        ASSERT_TRUE(context->set("secondId", (*second)->entity_id()));
        auto discovery = context->eval<bool>(R"LUA(
    local all = world.damageBarEntities()
    local ids = {}
    for _, entry in ipairs(all) do ids[entry.id] = true end
    assert(ids[firstId] and ids[secondId])
    local wrapped = world.damageBarEntities({-4, 1000, 4, 1048}, "Default")
    assert(#wrapped == 1 and wrapped[1].id == firstId)
    assert(#world.damageBarEntities(nil, "Special") == 0)
    assert(#world.damageBarEntities({500, 1000, 510, 1048}) == 0)
    return true
  )LUA");
        ASSERT_TRUE(discovery) << discovery.error().what();
        EXPECT_TRUE(*discovery);
        auto initial = context->eval<bool>(R"LUA(
    initial = world.entityPortraitView(firstId, "full")
    assert(initial and #initial.drawables > 0 and initial.bounds)
    local delta = world.entityPortraitView(firstId, "full", initial.revision)
    return delta.revision == initial.revision and delta.drawables == nil and delta.bounds == nil
  )LUA");
        ASSERT_TRUE(initial) << initial.error().what();
        EXPECT_TRUE(*initial);
        ASSERT_TRUE((*first)->status_controller().set_resource_percentage("health", 0.25f));
        auto health = context->eval<bool>(R"LUA(
    local bar = world.entityDamageBar(firstId)
    assert(bar.maxHealth > 0 and math.abs(bar.health / bar.maxHealth - 0.25) < 0.00001)
    local delta = world.entityPortraitView(firstId, "full", initial.revision)
    return delta.revision == initial.revision and delta.drawables == nil
  )LUA");
        ASSERT_TRUE(health) << health.error().what();
        EXPECT_TRUE(*health);
        ASSERT_TRUE((*first)->set_body_directives("?multiply=ff0000"));
        auto changed = context->eval<bool>(R"LUA(
    changed = world.entityPortraitView(firstId, "full", initial.revision)
    assert(changed.revision ~= initial.revision and changed.drawables and changed.bounds)
    local stable = world.entityPortraitView(firstId, "full", changed.revision)
    assert(stable.revision == changed.revision and stable.drawables == nil)
    local head = world.entityPortraitView(firstId, "head", changed.revision)
    assert(head.revision ~= changed.revision and head.drawables and head.bounds)
    local full = world.entityPortraitView(firstId, "full", head.revision)
    assert(full.revision ~= head.revision and full.drawables)
    other = world.entityPortraitView(secondId, "full", full.revision)
    return other.revision ~= full.revision and other.drawables ~= nil
  )LUA");
        ASSERT_TRUE(changed) << changed.error().what();
        EXPECT_TRUE(*changed);
        auto firstId = (*first)->entity_id();
        ASSERT_TRUE((*world)->remove_entity(firstId, false));
        auto missing = context->eval<bool>("return world.entityDamageBar(firstId) == nil and "
                                           "world.entityPortraitView(firstId, 'full') == nil");
        ASSERT_TRUE(missing) << missing.error().what();
        EXPECT_TRUE(*missing);
        auto replacement = (*database)->create_npc(std::move(*variant));
        ASSERT_TRUE(replacement) << replacement.error().what();
        (*replacement)->set_position(Vec2F(2046, 1024));
        ASSERT_TRUE((*world)->add_entity(*replacement, firstId));
        // The two allocations have identical authored portraits; switching providers
        // must still invalidate the token, including a reused entity ID.
        auto replaced = context->eval<bool>(R"LUA(
    local view = world.entityPortraitView(firstId, "full", other.revision)
    assert(view.revision ~= other.revision and view.drawables and view.bounds)
    local stable = world.entityPortraitView(firstId, "full", view.revision)
    return stable.revision == view.revision and stable.drawables == nil and stable.bounds == nil
  )LUA");
        ASSERT_TRUE(replaced) << replaced.error().what();
        EXPECT_TRUE(*replaced);
    });

}  // namespace
