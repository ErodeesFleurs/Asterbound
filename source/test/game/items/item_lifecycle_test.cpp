import star.json;
import star.string;
import star.list;
import star.data_stream;
import star.data_stream_extra;
import star.data_stream_devices;
import star.game_timers;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.ordered_map;
import star.io_device;
import star.logging;
import std;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.net_compatibility;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.entity;
import star.augment_item;
import star.casting;
import star.entity_rendering;
import star.game_types;
import star.uuid;
import star.vector;
import star.item_drop;
import star.inventory_types;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.rect;
import star.world_server;
import star.world;
import star.lua;
import star.lua_root;
import star.net_packets;
import star.warping;
import star.entity_rendering_types;
import star.item_lua_bindings;
import star.test_item;

using namespace Star;
using namespace Star::item_test;

const GameTestRegistration PLAYER_EQUIPMENT_DIAGNOSTIC(
    "EntityDiagnostic", "PlayerReportsEquipmentWithoutPrivateData", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto factory = root.content().get<PlayerFactory>();
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(factory && database);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->set_name("private-player-name"));
        (*player)->set_ship_species("not-the-player-species");
        auto held = inventory_test_item(**database, "dirtmaterial", 3,
                                        JsonObject{{"shortdescription", "private-item-name"}});
        auto armor = inventory_test_item(**database, "apextier1head");
        ASSERT_TRUE(held && *held && armor && *armor);
        auto inventory = (*player)->inventory();
        ASSERT_TRUE(inventory->set_swap_slot_item(*held));
        ASSERT_EQ(inventory->set_item(EquipmentSlot::HeadCosmetic, *armor), true);
        ASSERT_TRUE((*player)->refresh_equipment());

        auto error = with_entity_context(EntityException("failed", false), **player, "update");
        auto const& detail = error.diagnostic_summary()->entity;
        ASSERT_TRUE(detail);
        EXPECT_TRUE(detail->name.empty());
        EXPECT_TRUE(detail->uniqueId.empty());
        auto species = (*player)->species();
        EXPECT_EQ(detail->species, species.utf8());
        EXPECT_EQ(detail->configPath, "/player.config");
        EXPECT_FALSE(detail->configProvider.empty());
        auto text = exception_report(error);
        EXPECT_NE(text.find("dirtmaterial"), std::string::npos);
        EXPECT_NE(text.find("apextier1head"), std::string::npos);
        EXPECT_EQ(text.find("private-"), std::string::npos);
        auto id = (*player)->unique_id();
        ASSERT_TRUE(id);
        EXPECT_EQ(text.find(id->utf8()), std::string::npos);
    });

const GameTestRegistration DROP_CLONE_DIAGNOSTIC(
    "EntityDiagnostic", "DropClonesKeepCatalogAndGeneratedOrigins", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(write_test_assets(
            overlay,
            {{"_metadata", R"({"name":"diagnostic_drop_source"})"},
             {"weapon.activeitem",
              R"({"itemName":"diagnosticweapon","rarity":"common","animation":{},
                  "inventoryIcon":"/assetmissing.png"})"},
             {"upgrade.augment", R"({"itemName":"diagnosticupgrade","rarity":"common",
                  "inventoryIcon":[{"image":"/assetmissing.png"}]})"},
             {"makeweapon.recipe",
              R"({"input":[],"output":{"name":"diagnosticweapon","count":1},"groups":[]})"}}));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root);
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        for (auto const& [name, path] :
             {std::pair<std::string_view, std::string_view>{"diagnosticweapon",
                                                            "/weapon.activeitem"},
              {"diagnosticupgrade", "/upgrade.augment"},
              {"diagnosticweapon-recipe", "/makeweapon.recipe"}}) {
            SCOPED_TRACE(name);
            auto item = inventory_test_item(**database, String(name));
            ASSERT_TRUE(item && *item);
            auto copy = (*item)->clone();
            ASSERT_TRUE(copy && *copy);
            if (name != "diagnosticweapon-recipe") {
                auto icons = (*copy)->icon_drawables();
                ASSERT_TRUE(icons && !icons->empty());
                auto const& image = icons->front().image_part().image;
                ASSERT_TRUE(image.referrer);
                EXPECT_EQ(image.referrer->path.utf8(), path);
            }
            auto drop = ItemDrop::create(**root, std::move(*copy));
            ASSERT_TRUE(drop);
            auto error = with_entity_context(EntityException("failed", false), **drop, "render");
            auto const& detail = error.diagnostic_summary()->entity;
            ASSERT_TRUE(detail);
            EXPECT_EQ(detail->name, name);
            EXPECT_EQ(detail->configPath, path);
            EXPECT_NE(detail->configProvider.find("diagnostic_drop_source"), std::string::npos);
        }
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

            auto error = with_entity_context(EntityException("failed", false), **drop, "take");
            auto const& detail = error.diagnostic_summary()->entity;
            ASSERT_TRUE(detail);
            EXPECT_EQ(detail->name, "dropprobe");
            EXPECT_TRUE(detail->configPath.empty());
            EXPECT_TRUE(detail->configProvider.empty());
            EXPECT_TRUE(std::ranges::contains(detail->fields,
                                              std::pair{std::string("Count"), std::string("12")}));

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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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

        // A full unscripted receiver must still ask scripted candidates. The
        // veto runs once on its own turn and once across the seam, in either order.
        auto veto = makeDrop(Vec2F(4, 1100), 1);
        ASSERT_TRUE(veto);
        ASSERT_TRUE(script(*veto, R"(
            function canTake() seen = (seen or 0) + 1; return false end
            return true
        )"));
        auto plain = [&](float x, float y, unsigned count) {
            auto item = inventory_test_item(**database, "perfectlygenericitem", count,
                                            JsonObject{{"maxStack", 5}})
                            .value();
            auto drop = ItemDrop::create(**root, std::move(item)).value();
            drop->set_position({x, y});
            EXPECT_TRUE(world->add_entity(drop));
            return drop;
        };
        auto packed = plain(2046, 1100, 5);
        auto west = plain(2046, 1020, 2);
        auto east = plain(2, 1020, 3);
        auto tick = world->update(DT);
        ASSERT_TRUE(tick) << tick.error().what();
        EXPECT_TRUE(script(*veto, "return seen == 2"));
        EXPECT_EQ(packed->item()->count(), 5u);
        EXPECT_EQ(veto->item()->count(), 1u);
        EXPECT_EQ(west->item()->count() + east->item()->count(), 5u);
        EXPECT_NE(west->item()->empty(), east->item()->empty());
    });

const GameTestRegistration ITEM_SCRIPT_LIFECYCLE(
    "ItemTest", "AugmentAndAgingSettleScriptLifecycleBeforeCommittingItems", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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
                EXPECT_EQ((*target)->parameters().get<bool>("lifecycleChanged", false), changed);
                auto initCount = (*configuration)->get("lifecycleInit");
                auto invokeCount = (*configuration)->get("lifecycleInvoke");
                auto cleanupCount = (*configuration)->get("lifecycleCleanup");
                ASSERT_TRUE(initCount);
                ASSERT_TRUE(invokeCount);
                ASSERT_TRUE(cleanupCount);
                EXPECT_EQ(initCount->as<std::int64_t>(), 1);
                EXPECT_EQ(invokeCount->as<std::int64_t>(), test.stage == "init" ? 0 : 1);
                // DisableContext retires failed init/invoke sessions before explicit
                // uninit. A configured second hook failure must not resurrect the hook.
                EXPECT_EQ(cleanupCount->as<std::int64_t>(), test.stage.empty() ? 1 : 0);
            }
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

        auto createdRoot =
            create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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
            ASSERT_FALSE(update);
            auto failure = with_entity_context(update.error(), **drop, "update");
            auto const& detail = failure.diagnostic_summary()->entity;
            ASSERT_TRUE(detail);
            EXPECT_EQ(detail->name, "dropagingprobe");
            EXPECT_EQ(detail->configPath, "/dropagingprobe.item");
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
        auto failure = with_entity_context(EntityException("failed", false), **drop, "render");
        auto const& detail = failure.diagnostic_summary()->entity;
        ASSERT_TRUE(detail);
        EXPECT_EQ(detail->name, "dirtmaterial");
        auto path = (*database)->item_file("dirtmaterial");
        ASSERT_TRUE(path && *path);
        EXPECT_EQ(detail->configPath, (**path).utf8());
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
                                "/", JsonObject{{"fuelAmount", 37}});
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
        auto fuel = lua->get_path<LuaFunction>("item.fuelAmount");
        ASSERT_TRUE(fuel) << fuel.error().what();
        EXPECT_EQ(fuel->invoke<Json>(), Json(0));
        auto returned = lua->invoke_path<String>("item.pickupSound");
        fixture.check(returned && *returned == "initial-item:replacement-item",
                      "nested Lua observes the replacement while the outer native call retains the "
                      "original item");
        EXPECT_EQ(fuel->invoke<Json>(), Json(37));
        fixture.check(original.expired() &&
                          lua->invoke_path<String>("item.name") == String("replacement-item"),
                      "release the old item when the active callback returns without stale "
                      "registrations");
    });

}  // namespace
