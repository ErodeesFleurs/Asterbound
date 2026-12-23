import star.json;
import star.set;
import star.string;
import star.list;
import star.string_view;
import star.thread;
import star.strong_typedef;
import star.ordered_map;
import star.logging;
import star.listener;
import std;
import star.item;
import star.item_descriptor;
import star.item_recipe;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.item_bag;
import star.currency_item;
import star.map;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.collection_database;
import star.entity;
import star.object_database;
import star.casting;
import star.game_types;
import star.uuid;
import star.vector;
import star.world_server;
import star.world;
import star.lua;
import star.container_entity;
import star.container_object;
import star.interaction_types;
import star.lua_components;
import star.message_types;
import star.net_compatibility;
import star.net_packets;
import star.rpc_promise;
import star.warping;
import star.object;
import star.tile_entity;
import star.treasure;
import star.static_random;
import star.test_item;

using namespace Star;
using namespace Star::item_test;

const GameTestRegistration
    RANKED_RECIPES("ItemTest", "SparseContainerChoosesHighestScoringRecipe", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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

const GameTestRegistration CONTAINER_PERMISSIONS(
    "ItemTest", "ContainerRevocationProtectsHeldHandlesAndRefundsLegacyTransfers",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto created = WorldServer::create(root, {2048, 2048}, std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& world = **created;
        auto close = make_scope_exit([&] {
            for (auto client : world.client_ids())
                EXPECT_TRUE(world.remove_client(client));
            EXPECT_TRUE(world.close());
        });
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        constexpr EntityId CHEST = 43;
        ASSERT_EQ(world.add_client(CLIENT, SpawnTargetPosition(Vec2F(1024, 1024)), false, false,
                                   NetCompatibilityRules(18u)),
                  true);
        ASSERT_TRUE(
            world.handle_incoming_packets(CLIENT,
                                          {std::make_shared<WorldStartAcknowledgePacket>()}));
        auto objects = root.content().get<ObjectDatabase>();
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(objects && database);
        auto object =
            (*objects)->create_object("woodenchest", JsonObject{{"slotCount", 3},
                                                                {"scripts", JsonArray{}},
                                                                {"initialItems", Json()},
                                                                {"treasurePools", Json()}});
        ASSERT_TRUE(object);
        auto chest = as<ContainerObject>(*object);
        ASSERT_TRUE(chest);
        ASSERT_TRUE(chest->set_tile_position({1024, 1024}));
        ASSERT_TRUE(world.add_entity(chest, CHEST));
        ASSERT_TRUE(chest->eval_script(R"(
            message.setHandler("probe", function() return world.containerSize(43) or "handled" end)
        )"));
        auto stock =
            inventory_test_item(**database, "plantfibre", 4, JsonObject{{"fuelAmount", 3}});
        auto deposit = inventory_test_item(**database, "dirtmaterial", 2, JsonObject{{"grade", 7}});
        ASSERT_TRUE(stock && *stock && deposit && *deposit);
        ASSERT_TRUE(chest->put_items(0, *stock));
        ASSERT_TRUE(world.set_property("ship.maxFuel", 100));
        ASSERT_TRUE(world.set_property("ship.fuel", 0));
        auto offered = (*deposit)->descriptor().to_json();
        auto original = (*stock)->descriptor();

        LuaStoredEntityScript caller(root);
        auto stop = make_scope_exit([&] { EXPECT_TRUE(caller.uninit()); });
        ASSERT_TRUE(caller.init(world));
        auto admission = world.connection_origin(CLIENT);
        {
            OperationScope operation(world, admission);
            auto held = caller.eval<bool>(R"(
                chest = world.entity(43)
                return chest:containerSize() == 3 and world.containerItemAt(43, 0).count == 4
            )");
            ASSERT_TRUE(held) << held.error().what();
            ASSERT_TRUE(held->value_or(false));
        }
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, false);
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Containers, false);
        auto direct = chest->receive_message(CLIENT, "takeItems", {0, 1});
        ASSERT_TRUE(direct && *direct);
        ASSERT_TRUE(std::holds_alternative<Json>(**direct));
        EXPECT_TRUE(std::get<Json>(**direct).is_null());
        {
            OperationScope operation(world, admission);
            auto denied = caller.eval<bool>(R"(
                local item = {name="dirtmaterial",count=2,parameters={grade=7}}
                return not world.containerOpen(43) and not chest:containerClose()
                    and chest:containerSize() == nil and world.containerItems(43) == nil
                    and world.entitySnapshot(43) == nil and chest:containerItemAt(0) == nil
                    and world.containerAvailable(43, item) == nil
                    and chest:containerItemsFitWhere(item) == nil
                    and not world.containerConsumeAt(43, 0, 1)
                    and chest:containerTakeAll() == nil and world.containerTakeAt(43, 0) == nil
                    and world.containerSwapItems(43, item, 0).parameters.grade == 7
                    and chest:containerPutItemsAt(item, 1).count == 2
            )");
            ASSERT_TRUE(denied) << denied.error().what();
            EXPECT_TRUE(denied->value_or(false));
            auto action = chest->interact({});
            ASSERT_TRUE(action);
            EXPECT_EQ(action->type, InteractActionType::None);
            EXPECT_FALSE(chest->item_bag()->item_slots()[0]);
            auto expectItem = [&](auto promise, std::shared_ptr<Item> const& expected) {
                ASSERT_TRUE(promise);
                ASSERT_EQ(promise->finished(), true);
                auto result = promise->result();
                ASSERT_TRUE(result && *result);
                EXPECT_EQ(**result, expected);
            };
            expectItem(chest->add_items(*deposit), *deposit);
            expectItem(chest->put_items(1, *deposit), *deposit);
            expectItem(chest->swap_items(0, *deposit), *deposit);
            expectItem(chest->apply_augment(0, *deposit), *deposit);
            expectItem(chest->take_items(0), {});
            auto forwarded = world.send_entity_message(CHEST, "addItems", {offered});
            ASSERT_TRUE(forwarded);
            auto refund = forwarded->result();
            ASSERT_TRUE(refund && *refund);
            EXPECT_EQ(**refund, offered);
        }

        auto packet = [&](String const& name, JsonArray args, Json expected) {
            auto request = std::make_shared<EntityMessagePacket>(CHEST, name, std::move(args),
                                                                 Uuid(root.random()));
            auto sent = world.handle_incoming_packets(CLIENT, {request});
            ASSERT_TRUE(sent) << sent.error().what();
            auto packets = world.get_outgoing_packets(CLIENT);
            ASSERT_TRUE(packets);
            unsigned replies = 0;
            for (auto const& response : *packets) {
                if (auto reply = as<EntityMessageResponsePacket>(response);
                    reply && reply->uuid == request->uuid) {
                    ++replies;
                    ASSERT_TRUE(reply->response);
                    EXPECT_EQ(*reply->response, expected);
                }
            }
            EXPECT_EQ(replies, 1u);
        };
        packet("probe", {}, "handled");
        packet("AdDiTeMs", {offered}, offered);
        packet("putItems", {offered}, offered);
        packet("putItems", {1, offered}, offered);
        packet("swapItems", {0, offered, false}, offered);
        packet("applyAugment", {0, offered}, offered);
        packet("consumeItems", {original.to_json()}, false);
        packet("consumeItemsAt", {0, 1}, false);
        packet("takeItems", {0, 1}, Json());
        packet("clearContainer", {}, JsonArray{});
        packet("burnContainerContents", {}, Json());
        packet("takeItems", {}, Json());
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Containers, true);
        packet("burnContainerContents", {}, Json());
        packet("putItems", {1, offered}, Json());
        packet("takeItems", {1, 2}, offered);
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Interact, false);
        packet("swapItems", {0, offered}, offered);
        EXPECT_EQ(world.get_property("ship.fuel"), Json(0));
        EXPECT_EQ((*stock)->descriptor(), original);
        EXPECT_EQ((*deposit)->descriptor().to_json(), offered);
        EXPECT_EQ(chest->item_bag()->item_slots()[0], *stock);
        EXPECT_FALSE(chest->item_bag()->item_slots()[1]);
        world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, true);
        {
            // A different admission with the same numeric ID cannot borrow the grant.
            OperationScope stale(world, OperationOrigin::client(CLIENT));
            auto take = chest->receive_message(CLIENT, "takeItems", {0, 1});
            ASSERT_TRUE(take && *take);
            ASSERT_TRUE(std::holds_alternative<Json>(**take));
            EXPECT_TRUE(std::get<Json>(**take).is_null());
        }
        EXPECT_EQ((*stock)->descriptor(), original);
        packet("putItems", {1, offered}, Json());
        ASSERT_TRUE(chest->item_bag()->item_slots()[1]);
        EXPECT_EQ(chest->item_bag()->item_slots()[1]->descriptor().to_json(), offered);
    });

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
                            .and_then(&Json::as<float>);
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
            auto kind = config->get<String>("kind");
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
            auto type = config->get<String>("type");
            ASSERT_TRUE(type);
            if (*type == "villager") {
                npcConfig = std::move(*config);
                break;
            }
        }
        ASSERT_FALSE(npcConfig.is_null());
        auto creationScripts = humanConfig.get<JsonArray>("createScripts", {});
        ASSERT_TRUE(creationScripts);
        if (creationScripts->empty())
            creationScripts->push_back("/humanoid/asterbound/create.lua");
        creationScripts->push_back("/readycatalog/create.lua");
        auto buildScripts = humanConfig.get<JsonArray>("buildScripts", {});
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

        auto settings = private_root_settings(fixture.root_settings(), directory, overlay);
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
        EXPECT_EQ(built->parameters().get<String>("nestedCatalog"), "builder");
        auto rebuiltResult = inventory_test_item(*database, "readycatalogbroken", 3);
        ASSERT_TRUE(rebuiltResult);
        auto const& rebuilt = *rebuiltResult;
        ASSERT_TRUE(rebuilt);
        EXPECT_EQ(rebuilt->name(), "readycatalogleaf");
        EXPECT_EQ(rebuilt->count(), 3u);
        EXPECT_EQ(rebuilt->friendly_name(), "RebuiltReady_LeafOwner");
        EXPECT_EQ(rebuilt->parameters().get<String>("nestedCatalog"), "rebuilder");
        auto collections = root.content().get<CollectionDatabase>();
        ASSERT_TRUE(collections);
        auto leaf = (*collections)->collectable("readycatalogcollection", "leaf");
        ASSERT_TRUE(leaf);
        EXPECT_EQ(leaf->title, "LeafOwner");
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        auto marker = (*configuration)->get("readySpeciesBuild");
        ASSERT_TRUE(marker);
        EXPECT_EQ(marker->as<String>(), "LeafOwner");
    });

namespace {

void with_treasure_assets(GameTest& fixture, std::initializer_list<std::pair<String, String>> files,
                          auto const& run) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    for (auto const& [name, contents] : files)
        ASSERT_TRUE(File::write_file(contents, File::relative_to(overlay, name))) << name.utf8();

    auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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
                                                  .and_then(&Json::as<JsonArray>);
                                 ASSERT_TRUE(calls) << calls.error().what();
                                 ASSERT_EQ(calls->size(), std::size(expected));
                                 for (std::size_t i = 0; i < calls->size(); ++i) {
                                     SCOPED_TRACE(i);
                                     auto const& call = (*calls)[i];
                                     EXPECT_EQ(call.get<String>("tag"), expected[i].tag);
                                     EXPECT_EQ(call.get<std::uint64_t>("seed"),
                                               expected[i].seed % 65536);
                                     auto level = call.get<float>("level");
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
