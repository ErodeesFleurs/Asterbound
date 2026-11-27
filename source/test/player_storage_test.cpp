#include "gtest/gtest.h"
#include "gtest/gtest-spi.h"

import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.codex;
import star.configuration;
import star.file;
import star.format;
import star.game_test;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_recipe;
import star.json;
import star.list;
import star.lua;
import star.lua_root;
import star.player;
import star.player_blueprints;
import star.player_codexes;
import star.player_factory;
import star.player_inventory;
import star.player_log;
import star.player_lua_bindings;
import star.player_storage;
import star.root;
import star.string;
import star.uuid;
import star.versioning_database;

using namespace Star;

namespace {

std::expected<std::shared_ptr<Player>, StarException> create_player(Root& root, String const& name) {
  auto factory = root.player_factory();
  if (!factory)
    return std::unexpected(std::move(factory.error()));
  auto player = (*factory)->create();
  if (!player)
    return std::unexpected(std::move(player.error()));
  if (auto named = (*player)->set_name(name); !named)
    return std::unexpected(std::move(named.error()));
  if (auto finalized = (*player)->finalize_creation(); !finalized)
    return std::unexpected(std::move(finalized.error()));
  return std::move(*player);
}

const GameTestRegistration log_deaths("PlayerLog", "ExactLegacyDeathCountsRoundTripAndSaturate", [](GameTest& fixture) {
  Json base = PlayerLog{}.to_json();
  auto decode = [&](Json count) {
    return base.set("deathCount", std::move(count)).and_then(PlayerLog::create);
  };
  constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
  for (auto count : {std::int64_t{0}, std::int64_t{2147483648}, std::int64_t{9007199254740993}, maximum - 1, maximum}) {
    auto log = decode(count);
    if (!fixture.check(log && log->death_count() == count, "preserve exact integer without passing through double")) return;
    log->record_death();
    auto saved = log->to_json().get_int("deathCount");
    if (!fixture.check(saved && *saved == (count == maximum ? maximum : count + 1), "increment and saturate on disk")) return;
  }
  auto integral = decode(4294967296.0);
  fixture.check(integral && integral->death_count() == 4294967296LL, "retain whole-valued legacy floats");
  fixture.check(!decode(-1), "reject negative integer");
  fixture.check(!decode(-0.5), "reject negative fraction");
  fixture.check(!decode(1.5), "reject positive fraction");
  fixture.check(!decode(0x1p63), "reject the first double above INT64_MAX");
  fixture.check(!decode("1"), "reject string counts");
  // Construct nonfinite wire values from runtime bits under Release fast-math.
  for (std::uint64_t bits : {0x7ff0000000000000ULL, 0x7ff8000000000000ULL}) {
    volatile std::uint64_t runtime_bits = bits;
    Json nonfinite(std::bit_cast<double>(std::uint64_t(runtime_bits)));
    auto stored = nonfinite.to_double();
    if (!fixture.check(stored && std::bit_cast<std::uint64_t>(*stored) == bits, "retain nonfinite test input bits")) return;
    fixture.check(!decode(std::move(nonfinite)), "reject nonfinite death count");
  }
});

const GameTestRegistration log_publication("PlayerLog", "ReloadKeepsLiveLogAndCinematicsRecordAtPull", [](GameTest& fixture) {
  auto& root = fixture.root();
  auto player = create_player(root, "Log reader");
  if (!fixture.check(bool(player), "create log reader")) return;
  auto& live = (*player)->log();
  auto lua = LuaRoot::create(root);
  if (!fixture.check(bool(lua), "initialize Lua root")) return;
  auto context = (*lua)->create_context(StringList{});
  auto callbacks = LuaBindings::make_player_callbacks(root, **player);
  if (!fixture.check(context && callbacks && context->set_callbacks("player", *callbacks), "bind player Lua API")) return;
  auto learned = context->eval<bool>(R"(player.setIntroComplete(true)
    return player.addScannedObject("old") and not player.addScannedObject("old") and player.introComplete())");
  if (!fixture.check(learned && *learned && live.has_scanned_object("old"), "Lua mutates the same log")) return;
  auto saved = (*player)->disk_store();
  if (!fixture.check(bool(saved), "save player")) return;
  auto with_log = [&](Json collections) {
    return saved->set("log", JsonObject{{"deathCount", 12}, {"playTime", 4.5}, {"introComplete", false},
        {"scannedObjects", JsonArray{"new"}}, {"radioMessages", JsonArray{"news"}},
        {"cinematics", JsonArray{"seen"}}, {"collections", std::move(collections)}});
  };
  auto invalid = with_log(JsonObject{{"group", JsonArray{"ok", false}}});
  if (!fixture.check(invalid && !(*player)->disk_load(*invalid) && live.has_scanned_object("old")
      && !live.has_scanned_object("new") && live.intro_complete(), "late log error leaves prior fields intact")) return;
  auto valid = with_log(JsonObject{{"group", JsonArray{"entry"}}});
  if (!fixture.check(valid && (*player)->disk_load(*valid) && live.has_scanned_object("new")
      && !live.has_scanned_object("old") && live.has_collectable("group", "entry") && live.has_radio_message("news"),
      "successful reload replaces contents observed by existing borrowers")) return;
  auto after = context->eval<bool>(R"(player.removeScannedObject("new")
    return not player.introComplete() and player.playTime() == 4.5 and player.collectables("group")[1] == "entry")");
  if (!fixture.check(after && *after && !live.has_scanned_object("new"), "existing Lua bindings see reloaded fields")) return;

  Json const scene("new-scene");
  Json const inline_scene = JsonObject{{"panels", JsonArray{}}};
  if (!fixture.check((*player)->set_pending_cinematic(scene, true) && !live.has_cinematic("new-scene")
      && (*player)->set_pending_cinematic("seen", true), "queueing a seen name leaves pending scene alone")) return;
  auto first = (*player)->pull_pending_cinematic();
  if (!fixture.check(first && *first && **first == scene && live.has_cinematic("new-scene"), "record the name on pull")) return;
  if (!fixture.check((*player)->set_pending_cinematic(inline_scene, true) && (*player)->set_pending_cinematic(scene, true),
      "duplicate cannot overwrite a pending inline scene")) return;
  auto second = (*player)->pull_pending_cinematic();
  fixture.check(second && *second && **second == inline_scene, "inline scenes do not require a log key");
});

const GameTestRegistration descriptor_stack_aliases("PlayerInventory", "DescriptorDebitsCountPhysicalStacksAndProtectEssentialAliases", [](GameTest& fixture) {
  auto made = PlayerInventory::create(fixture.root());
  auto database = fixture.root().itemDatabase();
  auto five = ItemDescriptor::create("plantfibre", 5, JsonObject{{"grade", "usable"}});
  auto protected_id = ItemDescriptor::create("plantfibre", 3, JsonObject{{"grade", "protected"}});
  if (!fixture.check(made && database && five && protected_id, "create inventory and descriptors")) return;
  auto& inventory = **made;
  auto shared = (*database)->item(*five);
  auto loose = (*database)->item(five->with_count(2));
  auto protected_stack = (*database)->item(*protected_id);
  if (!fixture.check(shared && *shared && loose && *loose && protected_stack && *protected_stack, "build three genuine stacks")) return;
  auto bagged = inventory.add_to_bags(*shared);
  auto protected_bagged = inventory.add_to_bags(*protected_stack);
  if (!fixture.check(bagged && !*bagged && protected_bagged && !*protected_bagged
      && inventory.set_item(SwapSlot{}, *shared) == true && inventory.set_item(TrashSlot{}, *loose) == true,
      "alias one stack across the bag and cursor and leave a distinct trash stack")) return;
  inventory.set_essential_item(EssentialItem::BeamAxe, *protected_stack);
  if (!fixture.check(!inventory.consume_items(*protected_id, true) && (*protected_stack)->count() == 3,
      "descriptor debit cannot drain a stack held in an essential slot")) return;

  auto stock = inventory.available_items();
  auto summary = inventory.item_summary();
  if (!fixture.check(stock && summary && summary->value(five->name(), 0) == 7
      && ItemDatabase::get_count_of_item(*stock, *five, true) == 7
      && ItemDatabase::get_count_of_item(*stock, *protected_id, true) == 0
      && inventory.has_count_of_item(*five) == 7 && inventory.has_count_of_item(*protected_id, true) == 0,
      "all summaries count each spendable stack once and protect essential aliases")) return;

  auto const eight = five->with_count(8);
  auto refused = inventory.take_items(eight, false, true);
  if (!fixture.check(refused && refused->is_null() && !inventory.has_item(eight, true)
      && !inventory.consume_items(eight, true) && (*shared)->count() == 5 && (*loose)->count() == 2,
      "full requests cannot spend an alias twice or mutate a prefix")) return;

  auto six = inventory.take_items(five->with_count(6), true, true);
  if (!fixture.check(six && six->count() == 6 && (*shared)->empty() && (*loose)->count() == 1
      && !inventory.swap_slot_item() && shared->use_count() == 1,
      "bags debit first and exhaustion clears every manageable alias")) return;
  auto partial = inventory.take_items(eight, true, true);
  auto absent = inventory.take_items(eight, true, true);
  fixture.check(partial && partial->count() == 1 && absent && absent->is_null()
      && (*loose)->empty() && (*protected_stack)->count() == 3
      && inventory.essential_item(EssentialItem::BeamAxe) == *protected_stack,
      "partial requests report exactly the committed units and never consume the protected stack");
});

const GameTestRegistration recipe_stack_aliases("PlayerInventory", "RecipeDebitsCommitCurrencyAndPhysicalStacksTogether", [](GameTest& fixture) {
  auto made = PlayerInventory::create(fixture.root());
  auto database = fixture.root().itemDatabase();
  auto first = ItemDescriptor::create("plantfibre", 5, JsonObject{{"grade", "first"}});
  auto second = ItemDescriptor::create("plantfibre", 3, JsonObject{{"grade", "second"}});
  if (!fixture.check(made && database && first && second, "create recipe inventory and descriptors")) return;
  auto& inventory = **made;
  auto aliased = (*database)->item(*first);
  auto other = (*database)->item(*second);
  if (!fixture.check(aliased && *aliased && other && *other, "build two exact ingredient stacks")) return;
  auto bagged = inventory.add_to_bags(*aliased);
  if (!fixture.check(bagged && !*bagged && inventory.set_item(SwapSlot{}, *aliased) == true
      && inventory.set_item(TrashSlot{}, *other) == true && inventory.add_currency("money", 5),
      "fund the recipe and alias one ingredient across two slots")) return;
  auto const initial_currencies = inventory.available_currencies();
  auto unchanged = [&] {
    return (*aliased)->count() == 5 && (*other)->count() == 3 && inventory.available_currencies() == initial_currencies;
  };

  ItemRecipe recipe;
  recipe.output = first->singular();
  recipe.match_input_parameters = true;
  recipe.currency_inputs["money"] = 2;
  recipe.inputs = {first->with_count(2), second->with_count(4)};
  auto missing_exact = inventory.consume_recipe(recipe, 1);
  if (!fixture.check(missing_exact && !*missing_exact && unchanged(), "short later ingredient leaves every debit untouched")) return;

  recipe.inputs = {first->with_count(3), second->with_count(1), first->with_count(3)};
  auto duplicate_input = inventory.consume_recipe(recipe, 1);
  if (!fixture.check(duplicate_input && !*duplicate_input && unchanged(), "repeated input cannot spend the same physical units twice")) return;

  recipe.inputs.back() = first->with_count(1);
  recipe.currency_inputs["inventory_fixture_missing_currency"] = 1;
  auto missing_currency = inventory.consume_recipe(recipe, 1);
  if (!fixture.check(missing_currency && !*missing_currency && unchanged(), "missing currency neither inserts a key nor spends items")) return;
  recipe.currency_inputs.erase("inventory_fixture_missing_currency");
  auto committed = inventory.consume_recipe(recipe, 1);
  fixture.check(committed && *committed && inventory.currency("money") == 3
      && (*aliased)->count() == 1 && (*other)->count() == 2,
      "successful batch spends currency and each exact ingredient together");
});

const GameTestRegistration factory_defaults("PlayerFactory", "PreservesOrderedDescriptorsAndLegacyNullRules", [](GameTest& fixture) {
  auto assets = fixture.root().assets();
  if (!fixture.check(bool(assets), "load player assets")) return;
  auto raw = (*assets)->json("/player.config");
  if (!fixture.check(bool(raw), "read complete player configuration")) return;
  auto parse = [&](String field, Json value) -> std::expected<std::shared_ptr<PlayerConfig const>, StarException> {
    auto patched = raw->set(std::move(field), std::move(value));
    if (!patched)
      return std::unexpected(std::move(patched.error()));
    return PlayerConfig::create(fixture.root(), *patched);
  };
  Json descriptors = JsonArray{JsonArray{"dirtmaterial", 2, JsonObject{{"grade", "a"}}},
      "copperore", JsonArray{"dirtmaterial", 3, JsonObject{{"grade", "b"}}}};
  auto items = parse("defaultItems", descriptors);
  auto blueprints = parse("defaultBlueprints", JsonObject{{"tier1", descriptors}});
  if (!fixture.check(items && blueprints, "decode modded starting items and blueprints")) return;
  auto const& ordered = (*items)->default_items;
  if (!fixture.check(ordered == (*blueprints)->default_blueprints && ordered.size() == 3
      && ordered[0].name() == "dirtmaterial" && ordered[1].name() == "copperore" && ordered[2].name() == "dirtmaterial"
      && ordered[0].count() == 2 && ordered[2].count() == 3 && ordered[2].parameters().get_string("grade") == String("b"),
      "duplicate names keep their source order, counts and parameters")) return;
  auto no_items = parse("defaultItems", Json());
  auto no_blueprints = parse("defaultBlueprints", JsonObject{{"tier1", Json()}});
  fixture.check(no_items && (*no_items)->default_items.empty() && no_blueprints && (*no_blueprints)->default_blueprints.empty()
      && !parse("defaultBlueprints", Json()) && !parse("defaultItems", JsonObject{}),
      "null lists use their empty defaults; a null blueprint container or a non-array item list is invalid");
});

const GameTestRegistration factory_repair("PlayerFactory", "RepairsOnlyChangedSavesAndReportsTheLastFailure", [](GameTest& fixture) {
  auto directory = File::temporary_directory(fixture.root().random());
  if (!fixture.check(bool(directory), "create repair fixture directory")) return;
  auto cleanup = make_scope_exit([&] { fixture.check(bool(File::remove_all(*directory)), "remove repair fixture"); });
  auto overlay = File::relative_to(*directory, "assets");
  if (!fixture.check(bool(File::create_directory(overlay)), "create repair fixture assets")) return;
  auto write_asset = [&](String const& name, String const& text) {
    return File::write_file(text, File::relative_to(overlay, name));
  };
  if (!fixture.check(bool(write_asset("_metadata", R"({
    "name":"factory_repair_fixture","errorHandlers":{"player":["/first-repair.lua","/second-repair.lua"]}
  })")) && write_asset("first-repair.lua", R"(
    function error(store, message)
      assert(message:find("description", 1, true), "wrong initial failure")
      if store.probe == "unchanged" then return store end
      if store.probe == "broken-handler" then assert(false, "fixture handler refused") end
      store.description = "repaired"
      store.modeType = nil
      return store
    end
  )") && write_asset("second-repair.lua", R"(
    function error(store, message)
      assert(message:find("modeType", 1, true), "handler did not receive the retry failure")
      if store.probe == "exhausted" then return store end
      store.modeType = "casual"
      return store
    end
  )"), "install two ordered player repair handlers")) return;
  auto settings = fixture.rootSettings();
  settings.assetSources.push_back(overlay);
  settings.storageDirectory = File::relative_to(*directory, "storage");
  settings.runtimeConfigFile = {};
  settings.logDirectory = {};
  settings.logFile = {};
  settings.includeUGC = false;
  auto root = Root::create(std::move(settings));
  if (!fixture.check(bool(root), "open isolated repair root")) return;
  auto player = create_player(**root, "Recovered explorer");
  if (!fixture.check(bool(player), "create player to serialize")) return;
  auto saved = (*player)->disk_store();
  auto factory = (*root)->player_factory();
  if (!fixture.check(saved && factory, "obtain canonical player save and factory")) return;
  auto damaged = saved->erase("description");
  if (!fixture.check(bool(damaged), "remove required field")) return;
  auto attempt = [&](String mode) -> std::expected<std::shared_ptr<Player>, StarException> {
    auto store = damaged->set("probe", std::move(mode));
    if (!store)
      return std::unexpected(std::move(store.error()));
    return (*factory)->disk_load_player(*store);
  };
  auto recovered = attempt("repair");
  if (!fixture.check(bool(recovered), recovered ? "repair save" : recovered.error().what())) return;
  auto uuid = (*player)->uuid();
  if (!fixture.check(uuid && (*recovered)->uuid() == *uuid && (*recovered)->name() == String("Recovered explorer"),
      "repaired player retains the original identity")) return;
  for (auto const& [mode, diagnostic] : std::array<std::pair<std::string_view, std::string_view>, 3>{{
      {"unchanged", "description"}, {"exhausted", "modeType"}, {"broken-handler", "fixture handler refused"}}}) {
    auto result = attempt(mode);
    fixture.check(!result && std::string_view(result.error().what()).contains(diagnostic),
        result ? "invalid save unexpectedly accepted" : result.error().what());
  }
});

const GameTestRegistration factory_snapshot("PlayerFactory", "RetainsSettingsAcrossReloadWithoutSharingMutablePlayerState", [](GameTest& fixture) {
  auto directory = File::temporary_directory(fixture.root().random());
  if (!fixture.check(bool(directory), "create config snapshot directory")) return;
  auto cleanup = make_scope_exit([&] { fixture.check(bool(File::remove_all(*directory)), "remove configuration fixture"); });
  auto overlay = File::relative_to(*directory, "assets");
  if (!fixture.check(bool(File::create_directory(overlay)), "create configuration overlay")) return;
  auto patch = File::relative_to(overlay, "player.config.patch");
  auto set_radius = [&](unsigned radius) {
    return File::write_file(String(Star::format(R"([{{"op":"replace","path":"/interactRadius","value":{}}}])", radius)), patch);
  };
  if (!fixture.check(bool(set_radius(11)), "write original radius")) return;
  auto settings = fixture.rootSettings();
  settings.assetSources.push_back(overlay);
  settings.storageDirectory = File::relative_to(*directory, "storage");
  settings.runtimeConfigFile = {};
  settings.logDirectory = {};
  settings.logFile = {};
  settings.includeUGC = false;
  auto root = Root::create(std::move(settings));
  if (!fixture.check(bool(root), "open isolated snapshot root")) return;
  auto first = (*root)->player_factory();
  if (!fixture.check(bool(first), "load original config")) return;
  auto player = (*first)->create();
  if (!fixture.check(player && (*player)->interact_radius() == 11.f, "instantiate original settings")) return;
  (*player)->set_interact_radius(13.f);
  if (!fixture.check(bool(set_radius(23)) && (*root)->reload(), "publish replacement assets")) return;
  auto second = (*root)->player_factory();
  if (!fixture.check(bool(second), "load replacement config")) return;
  auto from_old = (*first)->create();
  auto from_new = (*second)->create();
  fixture.check(from_old && from_new && (*from_old)->interact_radius() == 11.f
      && (*from_new)->interact_radius() == 23.f && (*player)->interact_radius() == 13.f,
      "retained factory uses its own generation; runtime overrides stay with their player");
});

std::expected<Json, StarException> read_metadata(String const& directory) {
  auto contents = File::read_file_string(File::relative_to(directory, "metadata"));
  if (!contents)
    return std::unexpected(std::move(contents.error()));
  return Json::parse_json(*contents);
}

struct PlayerStorageContext {
  PlayerStorageContext() = default;
  PlayerStorageContext(PlayerStorageContext const&) = delete;
  PlayerStorageContext& operator=(PlayerStorageContext const&) = delete;

  ~PlayerStorageContext() {
    storage.reset();
    if (!temporary.empty())
      EXPECT_TRUE(File::remove_all(temporary));
    if (configuration)
      EXPECT_TRUE(configuration->set("clearPlayerFiles", clear_files));
  }

  std::expected<void, StarException> init(Root& root) {
    auto configured = root.configuration();
    if (!configured)
      return std::unexpected(std::move(configured.error()));
    auto previous = (*configured)->get("clearPlayerFiles");
    if (!previous)
      return std::unexpected(std::move(previous.error()));
    configuration = std::move(*configured);
    clear_files = std::move(*previous);
    if (auto disabled = configuration->set("clearPlayerFiles", false); !disabled)
      return std::unexpected(std::move(disabled.error()));
    auto created = File::temporary_directory(root.random());
    if (!created)
      return std::unexpected(std::move(created.error()));
    temporary = std::move(*created);
    directory = File::relative_to(temporary, "player");
    auto opened = PlayerStorage::create(root, directory);
    if (!opened)
      return std::unexpected(std::move(opened.error()));
    storage = std::move(*opened);
    return {};
  }

  std::shared_ptr<Configuration> configuration;
  Json clear_files;
  String temporary;
  String directory;
  std::shared_ptr<PlayerStorage> storage;
};

const GameTestRegistration
  firstSaveRetry("PlayerStorageTest", "FailedFirstSaveDoesNotPublishAndIdenticalRetryPersists", [](GameTest& fixture) {
    PlayerStorageContext setup;
    auto initialized = setup.init(fixture.root());
    ASSERT_TRUE(initialized) << initialized.error().what();
    auto const& directory = setup.directory;
    auto& storage = setup.storage;
    auto player = create_player(fixture.root(), "First durable player");
    ASSERT_TRUE(player) << player.error().what();
    auto uuid = (*player)->uuid();
    ASSERT_TRUE(uuid);
    auto path = File::relative_to(directory, uuid->hex() + ".player");
    auto stage = path + ".new";
    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
    EXPECT_FALSE(storage->savePlayer(*player));
    EXPECT_EQ(storage->playerCount(), 0u);
    EXPECT_FALSE(storage->maybeGetPlayerData(*uuid));
    EXPECT_FALSE(storage->playerUuidAt(0));
    auto absent = File::exists(path);
    ASSERT_TRUE(absent);
    EXPECT_FALSE(*absent);
    auto collision = File::read_file_string(stage);
    ASSERT_TRUE(collision);
    EXPECT_EQ(*collision, String("owned collision"));
    ASSERT_TRUE(File::remove(stage));
    auto saved = storage->savePlayer(*player);
    ASSERT_TRUE(saved) << saved.error().what();
    EXPECT_EQ(storage->playerCount(), 1u);
    EXPECT_EQ(storage->getPlayerData(*uuid), *saved);
    auto bytes = VersionedJson::read_file(path);
    ASSERT_TRUE(bytes) << bytes.error().what();
    EXPECT_EQ(bytes->content, *saved);
    ASSERT_TRUE(storage->moveToFront(*uuid));
    storage.reset();
    auto reloaded = PlayerStorage::create(fixture.root(), directory);
    ASSERT_TRUE(reloaded) << reloaded.error().what();
    EXPECT_EQ((*reloaded)->getPlayerData(*uuid), *saved);
    auto loaded = (*reloaded)->loadPlayer(*uuid);
    ASSERT_TRUE(loaded) << loaded.error().what();
    ASSERT_TRUE(*loaded);
    EXPECT_EQ((*loaded)->name(), String("First durable player"));
  });

const GameTestRegistration changedSaveRetry(
  "PlayerStorageTest", "FailedChangedSaveKeepsAcknowledgedPlayerAndRetriesIdenticalBytes", [](GameTest& fixture) {
    PlayerStorageContext setup;
    auto initialized = setup.init(fixture.root());
    ASSERT_TRUE(initialized) << initialized.error().what();
    auto const& directory = setup.directory;
    auto& storage = setup.storage;
    auto player = create_player(fixture.root(), "Original durable name");
    ASSERT_TRUE(player) << player.error().what();
    auto uuid = (*player)->uuid();
    ASSERT_TRUE(uuid);
    auto original = storage->savePlayer(*player);
    ASSERT_TRUE(original) << original.error().what();
    auto path = File::relative_to(directory, uuid->hex() + ".player");
    auto stage = path + ".new";
    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
    // An acknowledged, unchanged player does not attempt a replacement.
    EXPECT_TRUE(storage->savePlayer(*player));
    ASSERT_TRUE((*player)->set_name("Changed durable name"));
    EXPECT_FALSE(storage->savePlayer(*player));
    EXPECT_EQ(storage->getPlayerData(*uuid), *original);
    auto old_bytes = VersionedJson::read_file(path);
    ASSERT_TRUE(old_bytes);
    EXPECT_EQ(old_bytes->content, *original);
    ASSERT_TRUE(File::remove(stage));
    auto changed = storage->savePlayer(*player);
    ASSERT_TRUE(changed) << changed.error().what();
    EXPECT_NE(*changed, *original);
    auto new_bytes = VersionedJson::read_file(path);
    ASSERT_TRUE(new_bytes);
    EXPECT_EQ(new_bytes->content, *changed);
    storage.reset();
    auto reloaded = PlayerStorage::create(fixture.root(), directory);
    ASSERT_TRUE(reloaded) << reloaded.error().what();
    EXPECT_EQ((*reloaded)->getPlayerData(*uuid), *changed);
    auto loaded = (*reloaded)->loadPlayer(*uuid);
    ASSERT_TRUE(loaded);
    ASSERT_TRUE(*loaded);
    EXPECT_EQ((*loaded)->name(), String("Changed durable name"));
  });

const GameTestRegistration malformedName(
  "PlayerStorageTest", "UnreadableNameDoesNotHideOtherCharactersOrRewriteTheSave", [](GameTest& fixture) {
    PlayerStorageContext setup;
    ASSERT_TRUE(setup.init(fixture.root()));
    auto healthy = create_player(fixture.root(), "Healthy explorer");
    auto damaged = create_player(fixture.root(), "Other explorer");
    ASSERT_TRUE(healthy && damaged);
    auto healthyId = (*healthy)->uuid();
    auto damagedId = (*damaged)->uuid();
    ASSERT_TRUE(healthyId && damagedId);
    ASSERT_TRUE(setup.storage->savePlayer(*healthy));
    ASSERT_TRUE(setup.storage->savePlayer(*damaged));
    setup.storage.reset();

    auto path = File::relative_to(setup.directory, damagedId->hex() + ".player");
    auto saved = VersionedJson::read_file(path);
    ASSERT_TRUE(saved);
    // An otherwise intact binary player with a truncated UTF-8 name.
    auto changed = saved->content.set_path("identity.name", String("Other \xc3"));
    ASSERT_TRUE(changed);
    saved->content = std::move(*changed);
    ASSERT_TRUE(VersionedJson::write_file(*saved, path));
    auto original = File::read_file(path);
    ASSERT_TRUE(original);

    std::expected<std::shared_ptr<PlayerStorage>, StarException> opened;
    EXPECT_NONFATAL_FAILURE(opened = PlayerStorage::create(fixture.root(), setup.directory), damagedId->hex().utf8());
    ASSERT_TRUE(opened) << opened.error().what();
    EXPECT_EQ((*opened)->playerCount(), 1u);
    auto all = (*opened)->playerUuidListByName("");
    ASSERT_TRUE(all) << all.error().what();
    EXPECT_EQ(*all, (List<Uuid>{*healthyId}));
    auto match = (*opened)->playerUuidByName("HEALTHY");
    ASSERT_TRUE(match) << match.error().what();
    EXPECT_EQ(*match, *healthyId);
    auto selected = (*opened)->loadPlayer(*healthyId);
    ASSERT_TRUE(selected && *selected);
    EXPECT_EQ((*selected)->name(), String("Healthy explorer"));
    opened->reset();
    EXPECT_EQ(File::read_file(path), *original);
  });

const GameTestRegistration metadataRetry(
  "PlayerStorageTest", "MetadataAcknowledgesOnlySuccessfulWritesAndPreservesExplicitNull", [](GameTest& fixture) {
    PlayerStorageContext setup;
    auto initialized = setup.init(fixture.root());
    ASSERT_TRUE(initialized) << initialized.error().what();
    auto const& directory = setup.directory;
    auto& storage = setup.storage;
    ASSERT_TRUE(storage->setMetadata("selection", "old"));
    auto stage = File::relative_to(directory, "metadata.new");
    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
    EXPECT_TRUE(storage->setMetadata("selection", "old"));
    EXPECT_FALSE(storage->setMetadata("selection", "new"));
    auto old_bytes = read_metadata(directory);
    ASSERT_TRUE(old_bytes);
    EXPECT_EQ(old_bytes->get_string("selection"), String("old"));
    EXPECT_EQ(storage->getMetadata("selection"), Json("new"));
    ASSERT_TRUE(File::remove(stage));
    ASSERT_TRUE(storage->setMetadata("selection", "new"));
    auto new_bytes = read_metadata(directory);
    ASSERT_TRUE(new_bytes);
    EXPECT_EQ(new_bytes->get_string("selection"), String("new"));
    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
    EXPECT_TRUE(storage->setMetadata("selection", "new"));
    EXPECT_FALSE(storage->setMetadata("explicitNull", Json()));
    ASSERT_TRUE(File::remove(stage));
    ASSERT_TRUE(storage->setMetadata("explicitNull", Json()));
    auto null_bytes = read_metadata(directory);
    ASSERT_TRUE(null_bytes);
    auto object = null_bytes->to_object();
    ASSERT_TRUE(object);
    EXPECT_TRUE(object->contains("explicitNull"));
    EXPECT_FALSE(object->contains("missing"));
    EXPECT_EQ(null_bytes->get("explicitNull"), Json());
    storage.reset();
    auto reloaded = PlayerStorage::create(fixture.root(), directory);
    ASSERT_TRUE(reloaded);
    EXPECT_EQ((*reloaded)->getMetadata("selection"), Json("new"));
    // A successful disk load is also an acknowledged snapshot.
    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
    EXPECT_TRUE((*reloaded)->setMetadata("selection", "new"));
    EXPECT_TRUE((*reloaded)->setMetadata("explicitNull", Json()));
    auto collision = File::read_file_string(stage);
    ASSERT_TRUE(collision);
    EXPECT_EQ(*collision, String("owned collision"));
    ASSERT_TRUE(File::remove(stage));
  });

const GameTestRegistration
  orderRetry("PlayerStorageTest", "OrderDeduplicatesSuccessfulWritesAndRetriesFailedChangesIncludingDeletion",
             [](GameTest& fixture) {
               PlayerStorageContext setup;
               auto initialized = setup.init(fixture.root());
               ASSERT_TRUE(initialized) << initialized.error().what();
               auto const& directory = setup.directory;
               auto& storage = setup.storage;
               auto first = create_player(fixture.root(), "First ordered player");
               auto second = create_player(fixture.root(), "Second ordered player");
               ASSERT_TRUE(first);
               ASSERT_TRUE(second);
               auto first_uuid = (*first)->uuid();
               auto second_uuid = (*second)->uuid();
               ASSERT_TRUE(first_uuid);
               ASSERT_TRUE(second_uuid);
               ASSERT_NE(*first_uuid, *second_uuid);
               ASSERT_TRUE(storage->savePlayer(*first));
               ASSERT_TRUE(storage->savePlayer(*second));
               ASSERT_TRUE(storage->moveToFront(*first_uuid));
               auto stage = File::relative_to(directory, "metadata.new");
               ASSERT_TRUE(File::write_file(String("owned collision"), stage));
               EXPECT_TRUE(storage->moveToFront(*first_uuid));
               EXPECT_FALSE(storage->moveToFront(*second_uuid));
               auto old_bytes = read_metadata(directory);
               ASSERT_TRUE(old_bytes);
               EXPECT_EQ(old_bytes->get("order"), Json(JsonArray{first_uuid->hex(), second_uuid->hex()}));
               ASSERT_TRUE(File::remove(stage));
               ASSERT_TRUE(storage->moveToFront(*second_uuid));
               auto changed_bytes = read_metadata(directory);
               ASSERT_TRUE(changed_bytes);
               EXPECT_EQ(changed_bytes->get("order"), Json(JsonArray{second_uuid->hex(), first_uuid->hex()}));
               storage.reset();
               auto reloaded = PlayerStorage::create(fixture.root(), directory);
               ASSERT_TRUE(reloaded) << reloaded.error().what();
               EXPECT_EQ((*reloaded)->playerUuidAt(0), *second_uuid);
               EXPECT_EQ((*reloaded)->playerUuidAt(1), *first_uuid);
               ASSERT_TRUE(File::write_file(String("owned collision"), stage));
               EXPECT_TRUE((*reloaded)->moveToFront(*second_uuid));
               ASSERT_TRUE((*reloaded)->deletePlayer(*first_uuid));
               EXPECT_FALSE((*reloaded)->moveToFront(*second_uuid));
               ASSERT_TRUE(File::remove(stage));
               ASSERT_TRUE((*reloaded)->moveToFront(*second_uuid));
               auto deleted_bytes = read_metadata(directory);
               ASSERT_TRUE(deleted_bytes);
               EXPECT_EQ(deleted_bytes->get("order"), Json(JsonArray{second_uuid->hex()}));
               reloaded->reset();
               auto final_storage = PlayerStorage::create(fixture.root(), directory);
               ASSERT_TRUE(final_storage);
               EXPECT_EQ((*final_storage)->playerCount(), 1u);
               EXPECT_EQ((*final_storage)->playerUuidAt(0), *second_uuid);
               EXPECT_FALSE((*final_storage)->maybeGetPlayerData(*first_uuid));
             });

const GameTestRegistration codex_reload("PlayerCodexes", "FailedDefaultListKeepsLiveLibraryUntilRetry", [](GameTest& fixture) {
  auto directory = File::temporary_directory(fixture.root().random());
  if (!fixture.check(bool(directory), "create private codex directory")) return;
  auto cleanup = make_scope_exit([&] { fixture.check(bool(File::remove_all(*directory)), "remove private codex directory"); });
  auto overlay = File::relative_to(*directory, "assets");
  if (!fixture.check(bool(File::create_directory(overlay)), "create codex asset overlay")) return;
  auto patch_path = File::relative_to(overlay, "player.config.patch");
  if (!fixture.check(File::write_file(String("[]"), patch_path)
          && File::write_file(String(R"({"id":"reload-old","title":"Old","contentPages":["old page"]})"),
                 File::relative_to(overlay, "old.codex"))
          && File::write_file(String(R"({"id":"reload-default","title":"Default","contentPages":["default page"]})"),
                 File::relative_to(overlay, "default.codex")), "write codex fixtures")) return;
  auto settings = fixture.rootSettings();
  settings.assetSources.push_back(overlay);
  settings.storageDirectory = File::relative_to(*directory, "storage");
  settings.runtimeConfigFile = "codex.config";
  settings.logDirectory = {};
  settings.logFile = {};
  settings.includeUGC = false;
  auto root = Root::create(settings);
  if (!fixture.check(bool(root), "open isolated codex root")) return;
  auto player = create_player(**root, "Codex reader");
  if (!fixture.check(bool(player), "create reader")) return;
  auto original = (*player)->codexes();
  if (!fixture.check(original->learn("reload-old") == CodexLearnResult::Learned, "learn original unread book")) return;
  auto saved = (*player)->disk_store();
  if (!fixture.check(bool(saved), "save reader")) return;
  auto replacement = saved->set("codexes", JsonObject{{"reload-old", true}});
  auto assets = (*root)->assets();
  if (!fixture.check(replacement && assets, "prepare replacement library")) return;
  auto set_defaults = [&](JsonArray list) {
    Json patch = JsonArray{JsonObject{{"op", "add"}, {"path", "/defaultCodexes/" + (*player)->species()},
                                      {"value", std::move(list)}}};
    auto encoded = patch.repr();
    if (!fixture.check(encoded && File::write_file(*encoded, patch_path), "change species default list")) return false;
    (*assets)->hot_reload();
    return true;
  };
  if (!set_defaults(JsonArray{"reload-default", false})) return;
  if (!fixture.check(!(*player)->disk_load(*replacement), "reject non-string species default")) return;
  auto const& live = (*player)->codexes();
  auto old_book = live->find("reload-old");
  if (!fixture.check(live == original && old_book && old_book->page(0) == "old page"
          && !live->is_read("reload-old") && !live->contains("reload-default"),
          "failed load retains original identity, pages and read flags")) return;
  if (!set_defaults(JsonArray{"reload-default"})) return;
  auto loaded = (*player)->disk_load(*replacement);
  if (!fixture.check(bool(loaded), loaded ? "retry load" : loaded.error().what())) return;
  fixture.check((*player)->codexes()->domain_id() != original->domain_id()
          && (*player)->codexes()->is_read("reload-old") && (*player)->codexes()->is_read("reload-default")
          && !original->is_read("reload-old"), "successful retry publishes saved and default books together");
});

const GameTestRegistration codex_state("PlayerCodexes", "DefaultsSaveReadTransitionsAndPinnedCatalog", [](GameTest& fixture) {
  auto temp = File::temporary_directory(fixture.root().random());
  ASSERT_TRUE(temp) << temp.error().what();
  auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*temp)); });
  auto overlay = File::relative_to(*temp, "assets");
  ASSERT_TRUE(File::create_directory(overlay));
  auto first_path = File::relative_to(overlay, "test-z.codex");
  ASSERT_TRUE(File::write_file(String(R"({"id":"test-z","title":"Zulu","contentPages":["original"]})"), first_path));
  ASSERT_TRUE(File::write_file(String(R"({"id":"test-a","title":"Alpha","contentPages":[]})"),
                               File::relative_to(overlay, "test-a.codex")));
  std::array<String, 6> const order_ids{
    "test-order-00", "test-order-01", "test-order-05", "test-order-10", "test-order-17", "test-order-22"};
  for (auto const& id : order_ids) {
    String config(Star::format(R"({{"id":"{}","title":"Tied","contentPages":[]}})", id));
    if (!fixture.check(bool(File::write_file(config, File::relative_to(overlay, id + ".codex"))),
                      "write same-title codex"))
      return;
  }
  ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/defaultCodexes/testmixed","value":["test-a","test-absent","test-z","test-a"]},
    {"op":"add","path":"/defaultCodexes/testknown","value":["test-z","test-a"]},
    {"op":"add","path":"/defaultCodexes/testempty","value":[]},
    {"op":"add","path":"/defaultCodexes/testinvalid","value":["test-z",false]}
  ])"), File::relative_to(overlay, "player.config.patch")));
  auto settings = fixture.rootSettings();
  settings.assetSources.push_back(overlay);
  settings.storageDirectory = File::relative_to(*temp, "storage");
  settings.runtimeConfigFile = "domain.config";
  settings.logDirectory = {};
  settings.logFile = {};
  settings.includeUGC = false;
  auto root = Root::create(settings);
  ASSERT_TRUE(root) << root.error().what();
  PlayerCodexes domain(**root);
  auto initial = domain.revision();
  EXPECT_FALSE(domain.learn_initial("testinvalid"));
  EXPECT_FALSE(domain.contains("test-z"));
  EXPECT_EQ(domain.learn("test-absent"), CodexLearnResult::NotFound);
  EXPECT_FALSE(domain.set_read("test-absent", false));
  EXPECT_EQ(domain.revision(), initial);

  ASSERT_EQ(domain.learn("test-z"), CodexLearnResult::Learned);
  auto pinned = domain.find("test-z");
  ASSERT_TRUE(pinned);
  EXPECT_EQ(domain.learn("test-z", true), CodexLearnResult::AlreadyKnown);
  ASSERT_TRUE(domain.learn_initial("testmixed"));
  EXPECT_EQ(domain.revision(), initial + 2);
  EXPECT_EQ(domain.first_unread(), pinned);
  auto rows = domain.entries();
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].codex, pinned);
  EXPECT_FALSE(rows[0].read);
  EXPECT_TRUE(rows[1].read);
  ASSERT_TRUE(domain.set_read("test-a", false));
  EXPECT_EQ(domain.entries()[0].codex->id(), String("test-a"));
  EXPECT_TRUE(rows[1].read); // The previous result is a snapshot.
  EXPECT_TRUE(domain.set_read("test-z", true));
  EXPECT_EQ(domain.first_unread(), domain.find("test-a"));
  EXPECT_TRUE(domain.set_read("test-a", true));
  EXPECT_FALSE(domain.set_read("test-a", true));
  EXPECT_FALSE(domain.first_unread());
  EXPECT_TRUE(domain.set_read("test-z", false));
  EXPECT_EQ(domain.revision(), initial + 6);

  Json saved = JsonObject{{"test-z", false}, {"test-a", true}};
  EXPECT_EQ(domain.to_json(), saved);
  auto with_missing = saved.set("test-absent", false);
  ASSERT_TRUE(with_missing);
  auto restored = PlayerCodexes::create(**root, *with_missing);
  ASSERT_TRUE(restored) << restored.error().what();
  EXPECT_NE((*restored)->domain_id(), domain.domain_id());
  EXPECT_EQ((*restored)->to_json(), saved);
  EXPECT_EQ((*restored)->first_unread(), pinned);
  EXPECT_TRUE((*restored)->set_read("test-z", true));
  EXPECT_FALSE((*restored)->first_unread());
  EXPECT_FALSE(PlayerCodexes::create(**root, JsonObject{{"test-absent", 1}}));

  auto matches_order = [&](List<CodexEntry> const& snapshot, std::size_t count, std::optional<std::size_t> read_index = {}) {
    if (snapshot.size() != count)
      return false;
    std::size_t row = 0;
    for (std::size_t index = 0; index < count; ++index) {
      if (index == read_index)
        continue;
      if (snapshot[row].read || snapshot[row].codex->id() != order_ids[index])
        return false;
      ++row;
    }
    return !read_index || (snapshot.back().read && snapshot.back().codex->id() == order_ids[*read_index]);
  };
  PlayerCodexes ordered(**root);
  StringMap<CodexEntry> legacy_live;
  auto learn_for_order = [&](String const& id) {
    if (!fixture.check(ordered.learn(id) == CodexLearnResult::Learned, "learn same-title codex"))
      return false;
    legacy_live.try_emplace(id, ordered.find(id), false);
    return true;
  };
  auto const before_growth = order_ids.size() - 1;
  for (auto const& id : std::span(order_ids).first(before_growth)) {
    if (!learn_for_order(id))
      return;
  }
  auto first_snapshot = ordered.entries();
  if (!fixture.check(matches_order(first_snapshot, before_growth), "same titles sort by ID before growth")
      || !fixture.check(ordered.learn(order_ids.front(), true) == CodexLearnResult::AlreadyKnown,
                       "a duplicate does not replace the cached entry")
      || !learn_for_order(order_ids.back()))
    return;
  auto complete_snapshot = ordered.entries();
  if (!fixture.check(matches_order(complete_snapshot, order_ids.size()), "learning after listing refreshes same-title order")
      || !fixture.check(matches_order(first_snapshot, before_growth), "map growth does not affect an older snapshot"))
    return;
  std::size_t const read_index = 2;
  auto const& read_id = order_ids[read_index];
  if (!fixture.check(ordered.set_read(read_id, true), "mark a middle book read")
      || !fixture.check(matches_order(ordered.entries(), order_ids.size(), read_index), "read state repartitions the same title order")
      || !fixture.check(matches_order(complete_snapshot, order_ids.size()), "read changes do not mutate an older snapshot")
      || !fixture.check(ordered.set_read(read_id, false), "restore all-unread state")
      || !fixture.check(ordered.first_unread() == legacy_live.begin()->second.codex, "first unread uses the unsorted map"))
    return;

  // Six colliding IDs cross the first growth boundary. Pre-reserving this save
  // object reverses the first two unread IDs after native binary serialization.
  JsonObject legacy_save;
  JsonObject reserved_save;
  reserved_save.reserve(legacy_live.size());
  for (auto const& [id, entry] : legacy_live) {
    legacy_save.emplace(id, entry.read);
    reserved_save.emplace(id, entry.read);
  }
  auto roundtrip = [&](Json codexes, String const& name) -> std::expected<std::shared_ptr<PlayerCodexes>, StarException> {
    auto path = File::relative_to(*temp, name);
    if (auto written = VersionedJson::write_file({"PlayerEntity", 1, JsonObject{{"codexes", std::move(codexes)}}, {}}, path); !written)
      return std::unexpected(std::move(written.error()));
    auto read = VersionedJson::read_file(path);
    if (!read)
      return std::unexpected(std::move(read.error()));
    auto library = read->content.get("codexes");
    if (!library)
      return std::unexpected(std::move(library.error()));
    return PlayerCodexes::create(**root, *library);
  };
  auto old_reload = roundtrip(std::move(legacy_save), "legacy.player");
  auto reserved_reload = roundtrip(std::move(reserved_save), "reserved.player");
  auto current_reload = roundtrip(ordered.to_json(), "current.player");
  if (!fixture.check(old_reload && reserved_reload && current_reload, "reload libraries through native binary JSON"))
    return;
  auto const legacy_first = (*old_reload)->first_unread();
  auto const reserved_first = (*reserved_reload)->first_unread();
  if (!fixture.check(legacy_first && legacy_first->id() == order_ids[3], "legacy roundtrip starts with test-order-10")
      || !fixture.check(reserved_first && reserved_first->id() == order_ids[2], "reserved roundtrip starts with test-order-05"))
    return;
  while (auto expected = (*old_reload)->first_unread()) {
    if (!fixture.check((*current_reload)->first_unread() == expected, "binary roundtrip keeps the legacy unread order")
        || !fixture.check((*old_reload)->set_read(expected->id(), true) && (*current_reload)->set_read(expected->id(), true),
                         "advance both libraries to the next unread book"))
      return;
  }
  fixture.check(!(*current_reload)->first_unread(), "roundtripped library has no additional unread books");

  // Even a broken replacement catalog cannot invalidate pinned books or make
  // an empty/all-known default list depend on loading that catalog.
  ASSERT_TRUE(File::write_file(String("{}"), first_path));
  ASSERT_TRUE((*root)->reload());
  EXPECT_TRUE(PlayerCodexes::create(**root, JsonObject{}));
  EXPECT_TRUE(domain.learn_initial("testempty"));
  EXPECT_TRUE(domain.learn_initial("testknown"));
  EXPECT_EQ(domain.learn("test-z"), CodexLearnResult::AlreadyKnown);
  EXPECT_FALSE(domain.learn("test-absent"));
  EXPECT_EQ(domain.revision(), initial + 6);
  EXPECT_EQ(domain.find("test-z"), pinned);
  EXPECT_EQ(pinned->page(0), String("original"));
});

TEST(PlayerBlueprintsTest, LegacyEntriesRoundTripWithoutChangingLookupIdentity) {
  auto legacy = ItemDescriptor::create("part", 3, JsonObject{{"tier", 1}});
  auto known = ItemDescriptor::create("part", 1, JsonObject{{"tier", 2}});
  auto orphan = ItemDescriptor::create("part", 1, JsonObject{{"tier", 3}});
  ASSERT_TRUE(legacy && known && orphan);
  auto const legacy_json = legacy->to_json();
  auto const known_json = known->to_json();
  auto const orphan_json = orphan->to_json();
  auto const save = JsonObject{
    {"knownBlueprints", JsonArray{legacy_json, known_json, legacy_json}},
    {"newBlueprints", JsonArray{legacy_json, known_json, orphan_json}}};
  auto book = PlayerBlueprints::create(save);
  ASSERT_TRUE(book) << book.error().what();

  auto expect_save = [&](JsonArray const& expected_known, JsonArray const& expected_new) {
    auto const state = book->to_json();
    auto known_entries = state.get_array("knownBlueprints");
    auto new_entries = state.get_array("newBlueprints");
    ASSERT_TRUE(known_entries && new_entries);
    EXPECT_TRUE(std::ranges::is_permutation(*known_entries, expected_known));
    EXPECT_TRUE(std::ranges::is_permutation(*new_entries, expected_new));
  };
  expect_save({legacy_json, known_json}, {legacy_json, known_json, orphan_json});

  auto const known_stack = known->with_count(7);
  EXPECT_TRUE(book->is_known(known_stack));
  EXPECT_TRUE(book->is_new(known_stack));
  EXPECT_FALSE(book->is_known(*legacy));
  EXPECT_FALSE(book->is_new(*legacy));
  EXPECT_FALSE(book->is_known(*orphan));
  EXPECT_TRUE(book->is_new(*orphan));

  book->mark_as_read(*legacy);
  book->mark_as_read(known_stack);
  book->add(known_stack);
  EXPECT_FALSE(book->is_new(*known));
  expect_save({legacy_json, known_json}, {legacy_json, orphan_json});

  book->add(*legacy);
  EXPECT_TRUE(book->is_known(*legacy));
  EXPECT_TRUE(book->is_new(*legacy));
  EXPECT_FALSE(book->is_known(*orphan));
  EXPECT_TRUE(book->is_new(*orphan));
  auto const learned_json = legacy->singular().to_json();
  expect_save({legacy_json, known_json, learned_json}, {legacy_json, orphan_json, learned_json});
}

TEST(PlayerBlueprintsTest, BorrowedLoadPreservesRequiredArrayAndDescriptorErrors) {
  for (auto const& [key, state] : std::initializer_list<std::pair<std::string_view, Json>>{
      {"knownBlueprints", Json()},
      {"knownBlueprints", JsonObject{}},
      {"knownBlueprints", JsonObject{{"knownBlueprints", Json()}}},
      {"newBlueprints", JsonObject{{"knownBlueprints", JsonArray{}}}},
      {"newBlueprints", JsonObject{{"knownBlueprints", JsonArray{}}, {"newBlueprints", "wrong"}}}}) {
    auto expected_error = state.get_array(key);
    auto book = PlayerBlueprints::create(state);
    ASSERT_FALSE(expected_error);
    ASSERT_FALSE(book);
    EXPECT_EQ(book.error().what(), expected_error.error().what());
  }

  auto const malformed = Json(42);
  auto bad_descriptor = ItemDescriptor::create(malformed);
  auto book = PlayerBlueprints::create(JsonObject{
    {"knownBlueprints", JsonArray{"valid"}}, {"newBlueprints", JsonArray{malformed}}});
  ASSERT_FALSE(bad_descriptor);
  ASSERT_FALSE(book);
  EXPECT_EQ(book.error().what(), bad_descriptor.error().what());
}

}// namespace
