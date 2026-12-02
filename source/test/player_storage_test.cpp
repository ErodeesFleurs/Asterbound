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
import star.humanoid;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_recipe;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.lua_root;
import star.map;
import star.player;
import star.player_blueprints;
import star.player_codexes;
import star.player_factory;
import star.player_inventory;
import star.player_log;
import star.player_lua_bindings;
import star.player_storage;
import star.player_tech;
import star.player_types;
import star.root;
import star.string;
import star.tech_database;
import star.uuid;
import star.versioning_database;

using namespace Star;

namespace {

std::expected<std::shared_ptr<Player>, StarException> create_player(Root& root,
                                                                    String const& name) {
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

const GameTestRegistration mode_publication(
    "PlayerTypes", "FailedModeSwitchKeepsLiveRulesAndCanRetry", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private player mode fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove mode fixture"); });
        auto assets = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(assets)), "create mode overlay"))
            return;
        auto write_modes = [&](String const& config) {
            return File::write_file(config, File::relative_to(assets, "playermodes.config"));
        };
        if (!fixture.check(
                bool(write_modes(
                    R"({"casual":{"hunger":false},"survival":{"hunger":true,"permadeath":"broken"}})")),
                "supply a late malformed survival rule"))
            return;
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(assets);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.logDirectory = {};
        settings.logFile = {};
        settings.runtimeConfigFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "open isolated mode assets"))
            return;
        auto player = create_player(**root, "Mode reader");
        if (!fixture.check(bool(player), "create player in casual mode"))
            return;
        {
            auto lua = LuaRoot::create(**root);
            if (!fixture.check(bool(lua), "create Lua mode fixture"))
                return;
            auto context = (*lua)->create_context(StringList{});
            auto callbacks = lua_bindings::make_player_callbacks(**root, **player);
            if (!fixture.check(context && callbacks && context->set_callbacks("player", *callbacks),
                               "install real player bindings"))
                return;
            auto retained = context->eval<bool>(R"(
      local ok = pcall(player.setMode, "sUrViVaL")
      return not ok and player.mode() == "casual" and not player.hungerEnabled()
    )");
            if (!fixture.check(retained && *retained, "failed Lua mode switch must retain both the "
                                                      "old spelling and live rules"))
                return;
        }
        auto saved_mode = (*player)->disk_store().and_then(
            [](Json const& save) { return save.get_string("modeType"); });
        if (!fixture.check(saved_mode && *saved_mode == "casual",
                           "only the committed mode is saved"))
            return;
        auto reload = [&](String const& config) {
            return write_modes(config) && (*root)->hotReload();
        };
        if (!fixture.check(reload(R"({"casual":{"hunger":false},"survival":{"hunger":true}})") &&
                               (*player)->set_mode_type(PlayerMode::Survival) &&
                               (*player)->mode_type() == PlayerMode::Survival &&
                               (*player)->mode_config().hunger,
                           "the same player can retry the repaired mode"))
            return;
        fixture.check(reload(R"({"casual":{"hunger":false},"survival":{"hunger":false}})") &&
                          (*player)->set_mode_type(PlayerMode::Survival) &&
                          !(*player)->mode_config().hunger,
                      "reselecting the current mode picks up changed rules");
    });

template <typename T>
concept can_borrow_player_tech = requires(T&& player) { std::forward<T>(player).techs(); };

static_assert(std::same_as<decltype(std::declval<Player&>().techs()), PlayerTech&>);
static_assert(std::same_as<decltype(std::declval<Player const&>().techs()), PlayerTech const&>);
static_assert(!can_borrow_player_tech<Player> && !can_borrow_player_tech<Player const>);

std::expected<std::unique_ptr<Root>, StarException>
create_player_tech_root(GameTest& fixture, String const& directory, bool broken_catalog = false) {
    auto const overlay = File::relative_to(directory, broken_catalog ? String("broken-tech-assets")
                                                                     : String("tech-assets"));
    if (auto created = File::create_directory(overlay); !created)
        return std::unexpected(std::move(created.error()));
    auto const config = broken_catalog
                            ? String(R"({"name":"player-tech-fixture"})")
                            : String(R"({"name":"player-tech-fixture","type":"Head","scripts":[],
          "description":"Tech fixture","shortDescription":"Tech fixture","rarity":"common","icon":"/interface/missing.png"})");
    if (auto written =
            File::write_file(config, File::relative_to(overlay, "player-tech-fixture.tech"));
        !written)
        return std::unexpected(std::move(written.error()));
    auto settings = fixture.rootSettings();
    if (broken_catalog)
        settings.assetSources = {overlay};
    else
        settings.assetSources.push_back(overlay);
    settings.storageDirectory =
        File::relative_to(directory,
                          broken_catalog ? String("broken-tech-storage") : String("tech-storage"));
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

class UnknownTechWarningSink : public LogSink {
public:
    [[nodiscard]] std::expected<void, StarException> log(std::string_view message,
                                                         LogLevel level) override {
        if (level == LogLevel::Warn &&
            message == "Unequipping unknown tech 'player-tech-retired' from slot 'RetiredSlot'")
            m_matching_warnings.fetch_add(1, std::memory_order_relaxed);
        return {};
    }

    unsigned matching_warnings() const {
        return m_matching_warnings.load(std::memory_order_relaxed);
    }
private:
    std::atomic<unsigned> m_matching_warnings = 0;
};

const GameTestRegistration
    legacy_tech_slots("PlayerTech", "LegacySlotsAndTransactionalReload", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private tech storage fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove tech fixture"); });
        auto root = create_player_tech_root(fixture, *directory);
        if (!fixture.check(bool(root), "open player root with a known tech"))
            return;
        auto warnings = std::make_shared<UnknownTechWarningSink>();
        (*root)->logger().add_sink(warnings);
        auto player = create_player(**root, "Tech reader");
        if (!fixture.check(bool(player), "create tech reader"))
            return;
        auto& live = (*player)->techs();
        live.make_available("before-reload");
        auto base_save = (*player)->disk_store();
        if (!fixture.check(bool(base_save), "save reader with its original techs"))
            return;
        Json const stored_slots =
            JsonObject{{"Body", "player-tech-fixture"}, {"Legs", "player-tech-fixture"}};
        Json const legacy =
            JsonObject{{"availableTechs", JsonArray{"player-tech-retired-visible"}},
                       {"enabledTechs", JsonArray{"player-tech-retired-enabled"}},
                       {"equippedTechs", JsonObject{{"Body", "player-tech-fixture"},
                                                    {"Legs", "player-tech-fixture"},
                                                    {"RetiredSlot", "player-tech-retired"}}}};
        auto legacy_save = base_save->set("techs", legacy);
        if (!fixture.check(legacy_save && (*player)->disk_load(*legacy_save),
                           "reload the legacy player"))
            return;
        auto const& reloaded = std::as_const(**player).techs();
        auto body = reloaded.equipped_tech(TechType::Body);
        auto legs = reloaded.equipped_tech(TechType::Legs);
        if (!fixture.check(body && body->get() == "player-tech-fixture" && legs &&
                               legs->get() == "player-tech-fixture" &&
                               !reloaded.equipped_tech(TechType::Head) &&
                               warnings->matching_warnings() == 1,
                           "honor stored slots rather than declared Head type, and warn before "
                           "skipping even an invalid slot"))
            return;
        if (!fixture.check(live.available_techs() == StringSet{"player-tech-retired-visible"} &&
                               live.enabled_techs() == StringSet{"player-tech-retired-enabled"},
                           "publish through existing borrowers without pruning unknown available "
                           "or enabled names"))
            return;

        auto round_trip =
            (*player)->disk_store().and_then([](Json const& save) { return save.get("techs"); });
        auto expected_techs = legacy.set("equippedTechs", stored_slots);
        if (!fixture.check(round_trip && expected_techs && *round_trip == *expected_techs,
                           "keep exact legacy keys and slots on reserialization"))
            return;
        auto attempt_load = [&](Json const& techs) {
            return base_save->set("techs", techs).and_then([&](Json const& save) {
                return (*player)->disk_load(save);
            });
        };
        Json const changed =
            JsonObject{{"availableTechs", JsonArray{"different-visible"}},
                       {"enabledTechs", JsonArray{"different-enabled"}},
                       {"equippedTechs", JsonObject{{"Head", "player-tech-fixture"},
                                                    {"RetiredSlot", "player-tech-fixture"}}}};
        auto invalid_slot = attempt_load(changed);
        if (!fixture
                 .check(!invalid_slot && invalid_slot.error().is<MapException>() &&
                            std::string_view(invalid_slot.error().what()).contains("RetiredSlot") &&
                            live.to_json() == *round_trip,
                        "reject known tech in an invalid slot without publishing any staged tech "
                        "state"))
            return;
        auto invalid_value =
            changed
                .set("equippedTechs", JsonObject{{"Head", "player-tech-fixture"}, {"Legs", false}})
                .and_then(attempt_load);
        if (!fixture.check(!invalid_value && invalid_value.error().is<JsonException>() &&
                               live.to_json() == *round_trip,
                           "reject a nonstring equipped name without publishing any staged tech "
                           "state"))
            return;
        for (String const& required :
             StringList{"availableTechs", "enabledTechs", "equippedTechs"}) {
            auto missing = changed.erase(required).and_then(attempt_load);
            if (!fixture.check(!missing &&
                                   std::string_view(missing.error().what())
                                       .contains(required.utf8()) &&
                                   live.to_json() == *round_trip,
                               "preserve required field errors without changing the live techs"))
                return;
        }
        auto missing_section = base_save->erase("techs").and_then(
            [&](Json const& save) { return (*player)->disk_load(save); });
        if (!fixture.check(!missing_section &&
                               std::string_view(missing_section.error().what()).contains("techs") &&
                               live.to_json() == *round_trip,
                           "reject a missing techs section without replacing the existing state"))
            return;
        live.make_unavailable(body->get());
        if (!fixture.check(live.equipped_techs().empty(),
                           "remove all duplicate slots using a borrowed equipped name"))
            return;

        auto broken_root = create_player_tech_root(fixture, *directory, true);
        if (!fixture.check(bool(broken_root), "open a root with a broken tech catalogue"))
            return;
        Json const empty = JsonObject{{"availableTechs", JsonArray{}},
                                      {"enabledTechs", JsonArray{}},
                                      {"equippedTechs", JsonObject{}}};
        auto empty_load = PlayerTech::create(**broken_root, empty);
        auto missing_equipped = empty.erase("equippedTechs").and_then([&](Json const& techs) {
            return PlayerTech::create(**broken_root, techs);
        });
        auto broken_catalog = (*broken_root)->tech_database();
        fixture.check(empty_load && empty_load->equipped_techs().empty() && !missing_equipped &&
                          !broken_catalog &&
                          std::string_view(missing_equipped.error().what()) ==
                              broken_catalog.error().what(),
                      "skip the catalogue for empty equipment but preserve its failure precedence "
                      "over malformed equipment");
    });

const GameTestRegistration
    lua_tech_progression("PlayerTech", "LuaProgressionAndSnapshotIsolation", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private Lua tech fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove tech fixture"); });
        auto root = create_player_tech_root(fixture, *directory);
        if (!fixture.check(bool(root), "open player root with a known tech"))
            return;
        auto factory = (*root)->player_factory();
        if (!fixture.check(bool(factory), "load tech fixture player factory"))
            return;
        auto player = (*factory)->create();
        if (!fixture.check(bool(player), "create pending player"))
            return;
        auto& live = (*player)->techs();
        String const name = "player-tech-fixture";
        live.make_available(name);
        if (!fixture.check(live.enable(name) && live.equip(**root, name) &&
                               (*player)->finalize_creation() && live.available_techs().empty() &&
                               live.enabled_techs().empty() && live.equipped_techs().empty(),
                           "character finalization resets all progression without invalidating the "
                           "techs reference"))
            return;
        auto lua = LuaRoot::create(**root);
        if (!fixture.check(bool(lua), "create isolated Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        auto callbacks = lua_bindings::make_player_callbacks(**root, **player);
        if (!fixture.check(context && callbacks && context->set_callbacks("player", *callbacks),
                           "bind the legacy player API"))
            return;
        auto checked = context->eval<bool>(R"LUA(
    local known, unknown = "player-tech-fixture", "player-tech-unknown"
    local function has(list, name)
      for _, value in ipairs(list) do
        if value == name then return true end
      end
      return false
    end
    local oldAvailable, oldEnabled = player.availableTechs(), player.enabledTechs()
    assert(type(oldAvailable) == "table" and next(oldAvailable) == nil and getmetatable(oldAvailable) == nil)
    assert(type(oldEnabled) == "table" and next(oldEnabled) == nil and getmetatable(oldEnabled) == nil)
    assert(not pcall(player.enableTech, known))
    local ok, err = pcall(player.equipTech, unknown)
    assert(not ok and tostring(err):find("when not enabled", 1, true))
    player.makeTechAvailable(known)
    player.makeTechAvailable(unknown)
    local visible = player.availableTechs()
    assert(#visible == 2 and has(visible, known) and has(visible, unknown) and next(oldAvailable) == nil)
    visible[1], visible[2] = "script edit", nil
    local freshVisible = player.availableTechs()
    assert(#freshVisible == 2 and has(freshVisible, known) and has(freshVisible, unknown))
    player.enableTech(known)
    player.enableTech(unknown)
    local enabled = player.enabledTechs()
    assert(#enabled == 2 and has(enabled, known) and has(enabled, unknown) and next(oldEnabled) == nil)
    enabled[1], enabled[2] = "script edit", nil
    local freshEnabled = player.enabledTechs()
    assert(#freshEnabled == 2 and has(freshEnabled, known) and has(freshEnabled, unknown))
    ok, err = pcall(player.equipTech, unknown)
    assert(not ok and tostring(err):find("No such tech", 1, true))
    assert(player.equippedTech("Head") == nil and not pcall(player.equippedTech, "RetiredSlot"))
    player.equipTech(known)
    assert(player.equippedTech("hEaD") == known and player.equippedTech("Body") == nil)
    player.unequipTech(known)
    assert(player.equippedTech("Head") == nil and has(player.enabledTechs(), known))
    player.equipTech(known)
    player.makeTechUnavailable(known)
    assert(player.equippedTech("Head") == nil)
    assert(#freshEnabled == 2 and has(freshEnabled, known))
    return #player.availableTechs() == 1 and player.availableTechs()[1] == unknown
        and #player.enabledTechs() == 1 and player.enabledTechs()[1] == unknown
  )LUA");
        fixture.check(checked && *checked && live.equipped_techs().empty() &&
                          live.available_techs() == StringSet{"player-tech-unknown"} &&
                          live.enabled_techs() == StringSet{"player-tech-unknown"},
                      checked ? "Lua sees independent array snapshots and mutates the same live "
                                "progression"
                              : checked.error().what());
    });

const GameTestRegistration
    log_deaths("PlayerLog", "ExactLegacyDeathCountsRoundTripAndSaturate", [](GameTest& fixture) {
        Json base = PlayerLog{}.to_json();
        auto decode = [&](Json count) {
            return base.set("deathCount", std::move(count)).and_then(PlayerLog::create);
        };
        constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
        for (auto count : {std::int64_t{0}, std::int64_t{2147483648},
                           std::int64_t{9007199254740993}, maximum - 1, maximum}) {
            auto log = decode(count);
            if (!fixture.check(log && log->death_count() == count,
                               "preserve exact integer without passing through double"))
                return;
            log->record_death();
            auto saved = log->to_json().get_int("deathCount");
            if (!fixture.check(saved && *saved == (count == maximum ? maximum : count + 1),
                               "increment and saturate on disk"))
                return;
        }
        auto integral = decode(4294967296.0);
        fixture.check(integral && integral->death_count() == 4294967296LL,
                      "retain whole-valued legacy floats");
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
            if (!fixture.check(stored && std::bit_cast<std::uint64_t>(*stored) == bits,
                               "retain nonfinite test input bits"))
                return;
            fixture.check(!decode(std::move(nonfinite)), "reject nonfinite death count");
        }
    });

const GameTestRegistration log_publication(
    "PlayerLog", "ReloadKeepsLiveLogAndCinematicsRecordAtPull", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto player = create_player(root, "Log reader");
        if (!fixture.check(bool(player), "create log reader"))
            return;
        auto& live = (*player)->log();
        auto lua = LuaRoot::create(root);
        if (!fixture.check(bool(lua), "initialize Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        auto callbacks = lua_bindings::make_player_callbacks(root, **player);
        if (!fixture.check(context && callbacks && context->set_callbacks("player", *callbacks),
                           "bind player Lua API"))
            return;
        auto learned = context->eval<bool>(R"(player.setIntroComplete(true)
    return player.addScannedObject("old") and not player.addScannedObject("old") and player.introComplete())");
        if (!fixture.check(learned && *learned && live.has_scanned_object("old"),
                           "Lua mutates the same log"))
            return;
        auto saved = (*player)->disk_store();
        if (!fixture.check(bool(saved), "save player"))
            return;
        auto with_log = [&](Json collections) {
            return saved->set("log", JsonObject{{"deathCount", 12},
                                                {"playTime", 4.5},
                                                {"introComplete", false},
                                                {"scannedObjects", JsonArray{"new"}},
                                                {"radioMessages", JsonArray{"news"}},
                                                {"cinematics", JsonArray{"seen"}},
                                                {"collections", std::move(collections)}});
        };
        auto invalid = with_log(JsonObject{{"group", JsonArray{"ok", false}}});
        if (!fixture.check(invalid && !(*player)->disk_load(*invalid) &&
                               live.has_scanned_object("old") && !live.has_scanned_object("new") &&
                               live.intro_complete(),
                           "late log error leaves prior fields intact"))
            return;
        auto valid = with_log(JsonObject{{"group", JsonArray{"entry"}}});
        if (!fixture.check(valid && (*player)->disk_load(*valid) &&
                               live.has_scanned_object("new") && !live.has_scanned_object("old") &&
                               live.has_collectable("group", "entry") &&
                               live.has_radio_message("news"),
                           "successful reload replaces contents observed by existing borrowers"))
            return;
        auto after = context->eval<bool>(R"(player.removeScannedObject("new")
    return not player.introComplete() and player.playTime() == 4.5 and player.collectables("group")[1] == "entry")");
        if (!fixture.check(after && *after && !live.has_scanned_object("new"),
                           "existing Lua bindings see reloaded fields"))
            return;

        Json const scene("new-scene");
        Json const inline_scene = JsonObject{{"panels", JsonArray{}}};
        if (!fixture.check((*player)->set_pending_cinematic(scene, true) &&
                               !live.has_cinematic("new-scene") &&
                               (*player)->set_pending_cinematic("seen", true),
                           "queueing a seen name leaves pending scene alone"))
            return;
        auto first = (*player)->pull_pending_cinematic();
        if (!fixture.check(first && *first && **first == scene && live.has_cinematic("new-scene"),
                           "record the name on pull"))
            return;
        if (!fixture.check((*player)->set_pending_cinematic(inline_scene, true) &&
                               (*player)->set_pending_cinematic(scene, true),
                           "duplicate cannot overwrite a pending inline scene"))
            return;
        auto second = (*player)->pull_pending_cinematic();
        fixture.check(second && *second && **second == inline_scene,
                      "inline scenes do not require a log key");
    });

const GameTestRegistration descriptor_stack_aliases(
    "PlayerInventory", "DescriptorDebitsCountPhysicalStacksAndProtectEssentialAliases",
    [](GameTest& fixture) {
        auto made = PlayerInventory::create(fixture.root());
        auto database = fixture.root().itemDatabase();
        auto five = ItemDescriptor::create("plantfibre", 5, JsonObject{{"grade", "usable"}});
        auto protected_id =
            ItemDescriptor::create("plantfibre", 3, JsonObject{{"grade", "protected"}});
        if (!fixture.check(made && database && five && protected_id,
                           "create inventory and descriptors"))
            return;
        auto& inventory = **made;
        auto shared = (*database)->item(*five);
        auto loose = (*database)->item(five->with_count(2));
        auto protected_stack = (*database)->item(*protected_id);
        if (!fixture.check(shared && *shared && loose && *loose && protected_stack &&
                               *protected_stack,
                           "build three genuine stacks"))
            return;
        auto bagged = inventory.add_to_bags(*shared);
        auto protected_bagged = inventory.add_to_bags(*protected_stack);
        if (!fixture.check(bagged && !*bagged && protected_bagged && !*protected_bagged &&
                               inventory.set_item(SwapSlot{}, *shared) == true &&
                               inventory.set_item(TrashSlot{}, *loose) == true,
                           "alias one stack across the bag and cursor and leave a distinct trash "
                           "stack"))
            return;
        inventory.set_essential_item(EssentialItem::BeamAxe, *protected_stack);
        if (!fixture.check(!inventory.consume_items(*protected_id, true) &&
                               (*protected_stack)->count() == 3,
                           "descriptor debit cannot drain a stack held in an essential slot"))
            return;

        auto stock = inventory.available_items();
        auto summary = inventory.item_summary();
        if (!fixture.check(stock && summary && summary->value(five->name(), 0) == 7 &&
                               ItemDatabase::get_count_of_item(*stock, *five, true) == 7 &&
                               ItemDatabase::get_count_of_item(*stock, *protected_id, true) == 0 &&
                               inventory.has_count_of_item(*five) == 7 &&
                               inventory.has_count_of_item(*protected_id, true) == 0,
                           "all summaries count each spendable stack once and protect essential "
                           "aliases"))
            return;

        auto const eight = five->with_count(8);
        auto refused = inventory.take_items(eight, false, true);
        if (!fixture.check(refused && refused->is_null() && !inventory.has_item(eight, true) &&
                               !inventory.consume_items(eight, true) && (*shared)->count() == 5 &&
                               (*loose)->count() == 2,
                           "full requests cannot spend an alias twice or mutate a prefix"))
            return;

        auto six = inventory.take_items(five->with_count(6), true, true);
        if (!fixture.check(six && six->count() == 6 && (*shared)->empty() &&
                               (*loose)->count() == 1 && !inventory.swap_slot_item() &&
                               shared->use_count() == 1,
                           "bags debit first and exhaustion clears every manageable alias"))
            return;
        auto partial = inventory.take_items(eight, true, true);
        auto absent = inventory.take_items(eight, true, true);
        fixture.check(partial && partial->count() == 1 && absent && absent->is_null() &&
                          (*loose)->empty() && (*protected_stack)->count() == 3 &&
                          inventory.essential_item(EssentialItem::BeamAxe) == *protected_stack,
                      "partial requests report exactly the committed units and never consume the "
                      "protected stack");
    });

const GameTestRegistration recipe_stack_aliases(
    "PlayerInventory", "RecipeDebitsCommitCurrencyAndPhysicalStacksTogether",
    [](GameTest& fixture) {
        auto made = PlayerInventory::create(fixture.root());
        auto database = fixture.root().itemDatabase();
        auto first = ItemDescriptor::create("plantfibre", 5, JsonObject{{"grade", "first"}});
        auto second = ItemDescriptor::create("plantfibre", 3, JsonObject{{"grade", "second"}});
        if (!fixture.check(made && database && first && second,
                           "create recipe inventory and descriptors"))
            return;
        auto& inventory = **made;
        auto aliased = (*database)->item(*first);
        auto other = (*database)->item(*second);
        if (!fixture.check(aliased && *aliased && other && *other,
                           "build two exact ingredient stacks"))
            return;
        auto bagged = inventory.add_to_bags(*aliased);
        if (!fixture.check(bagged && !*bagged && inventory.set_item(SwapSlot{}, *aliased) == true &&
                               inventory.set_item(TrashSlot{}, *other) == true &&
                               inventory.add_currency("money", 5),
                           "fund the recipe and alias one ingredient across two slots"))
            return;
        auto const initial_currencies = inventory.available_currencies();
        auto unchanged = [&] {
            return (*aliased)->count() == 5 && (*other)->count() == 3 &&
                   inventory.available_currencies() == initial_currencies;
        };

        ItemRecipe recipe;
        recipe.output = first->singular();
        recipe.match_input_parameters = true;
        recipe.currency_inputs["money"] = 2;
        recipe.inputs = {first->with_count(2), second->with_count(4)};
        auto missing_exact = inventory.consume_recipe(recipe, 1);
        if (!fixture.check(missing_exact && !*missing_exact && unchanged(),
                           "short later ingredient leaves every debit untouched"))
            return;

        recipe.inputs = {first->with_count(3), second->with_count(1), first->with_count(3)};
        auto duplicate_input = inventory.consume_recipe(recipe, 1);
        if (!fixture.check(duplicate_input && !*duplicate_input && unchanged(),
                           "repeated input cannot spend the same physical units twice"))
            return;

        recipe.inputs.back() = first->with_count(1);
        recipe.currency_inputs["inventory_fixture_missing_currency"] = 1;
        auto missing_currency = inventory.consume_recipe(recipe, 1);
        if (!fixture.check(missing_currency && !*missing_currency && unchanged(),
                           "missing currency neither inserts a key nor spends items"))
            return;
        recipe.currency_inputs.erase("inventory_fixture_missing_currency");
        auto committed = inventory.consume_recipe(recipe, 1);
        fixture.check(committed && *committed && inventory.currency("money") == 3 &&
                          (*aliased)->count() == 1 && (*other)->count() == 2,
                      "successful batch spends currency and each exact ingredient together");
    });

const GameTestRegistration factory_defaults(
    "PlayerFactory", "PreservesOrderedDescriptorsAndLegacyNullRules", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        if (!fixture.check(bool(assets), "load player assets"))
            return;
        auto raw = (*assets)->json("/player.config");
        if (!fixture.check(bool(raw), "read complete player configuration"))
            return;
        auto parse =
            [&](String field,
                Json value) -> std::expected<std::shared_ptr<PlayerConfig const>, StarException> {
            auto patched = raw->set(std::move(field), std::move(value));
            if (!patched)
                return std::unexpected(std::move(patched.error()));
            return PlayerConfig::create(fixture.root(), *patched);
        };
        Json descriptors =
            JsonArray{JsonArray{"dirtmaterial", 2, JsonObject{{"grade", "a"}}}, "copperore",
                      JsonArray{"dirtmaterial", 3, JsonObject{{"grade", "b"}}}};
        auto items = parse("defaultItems", descriptors);
        auto blueprints = parse("defaultBlueprints", JsonObject{{"tier1", descriptors}});
        if (!fixture.check(items && blueprints, "decode modded starting items and blueprints"))
            return;
        auto const& ordered = (*items)->default_items;
        if (!fixture.check(ordered == (*blueprints)->default_blueprints && ordered.size() == 3 &&
                               ordered[0].name() == "dirtmaterial" &&
                               ordered[1].name() == "copperore" &&
                               ordered[2].name() == "dirtmaterial" && ordered[0].count() == 2 &&
                               ordered[2].count() == 3 &&
                               ordered[2].parameters().get_string("grade") == String("b"),
                           "duplicate names keep their source order, counts and parameters"))
            return;
        auto no_items = parse("defaultItems", Json());
        auto no_blueprints = parse("defaultBlueprints", JsonObject{{"tier1", Json()}});
        fixture.check(no_items && (*no_items)->default_items.empty() && no_blueprints &&
                          (*no_blueprints)->default_blueprints.empty() &&
                          !parse("defaultBlueprints", Json()) &&
                          !parse("defaultItems", JsonObject{}),
                      "null lists use their empty defaults; a null blueprint container or a "
                      "non-array item list is invalid");
    });

const GameTestRegistration factory_repair(
    "PlayerFactory", "RepairsOnlyChangedSavesAndReportsTheLastFailure", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create repair fixture directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove repair fixture"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create repair fixture assets"))
            return;
        auto write_asset = [&](String const& name, String const& text) {
            return File::write_file(text, File::relative_to(overlay, name));
        };
        if (!fixture.check(bool(write_asset("_metadata", R"({
    "name":"factory_repair_fixture","errorHandlers":{"player":["/first-repair.lua","/second-repair.lua"]}
  })")) && write_asset("first-repair.lua", R"(
    function error(store, message)
      assert(message:find("description", 1, true), "wrong initial failure")
      if store.probe == "stop" then return nil end
      if store.probe == "unchanged" then return store end
      if store.probe == "broken-handler" then assert(false, "fixture handler refused") end
      root.repair_marker = true
      sb.repair_marker = true
      store.description = "repaired"
      store.modeType = nil
      return store
    end
  )") && write_asset("second-repair.lua", R"(
    function error(store, message)
      assert(message:find("modeType", 1, true), "handler did not receive the retry failure")
      assert(root.repair_marker == nil and sb.repair_marker == nil, "handlers share a callback table")
      if store.probe == "exhausted" then return store end
      store.modeType = "casual"
      return store
    end
  )"),
                           "install two ordered player repair handlers"))
            return;
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "open isolated repair root"))
            return;
        auto player = create_player(**root, "Recovered explorer");
        if (!fixture.check(bool(player), "create player to serialize"))
            return;
        auto saved = (*player)->disk_store();
        auto factory = (*root)->player_factory();
        if (!fixture.check(saved && factory, "obtain canonical player save and factory"))
            return;
        auto damaged = saved->erase("description");
        if (!fixture.check(bool(damaged), "remove required field"))
            return;
        auto attempt = [&](String mode) -> std::expected<std::shared_ptr<Player>, StarException> {
            auto store = damaged->set("probe", std::move(mode));
            if (!store)
                return std::unexpected(std::move(store.error()));
            return (*factory)->disk_load_player(*store);
        };
        auto recovered = attempt("repair");
        if (!fixture.check(bool(recovered), recovered ? "repair save" : recovered.error().what()))
            return;
        auto uuid = (*player)->uuid();
        if (!fixture.check(uuid && (*recovered)->uuid() == *uuid &&
                               (*recovered)->name() == String("Recovered explorer"),
                           "repaired player retains the original identity"))
            return;
        for (auto const& [mode, diagnostic] :
             std::array<std::pair<std::string_view, std::string_view>, 4>{
                 {{"unchanged", "description"},
                  {"stop", "description"},
                  {"exhausted", "modeType"},
                  {"broken-handler", "fixture handler refused"}}}) {
            auto result = attempt(mode);
            fixture.check(!result && std::string_view(result.error().what()).contains(diagnostic),
                          result ? "invalid save unexpectedly accepted" : result.error().what());
        }
    });

const GameTestRegistration factory_snapshot(
    "PlayerFactory", "RetainsSettingsAcrossReloadWithoutSharingMutablePlayerState",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create config snapshot directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove configuration fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create configuration overlay"))
            return;
        auto patch = File::relative_to(overlay, "player.config.patch");
        auto set_radius = [&](unsigned radius) {
            return File::write_file(
                String(Star::format(R"([{{"op":"replace","path":"/interactRadius","value":{}}}])",
                                    radius)),
                patch);
        };
        if (!fixture.check(bool(set_radius(11)), "write original radius"))
            return;
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "open isolated snapshot root"))
            return;
        auto first = (*root)->player_factory();
        if (!fixture.check(bool(first), "load original config"))
            return;
        auto player = (*first)->create();
        if (!fixture.check(player && (*player)->interact_radius() == 11.f,
                           "instantiate original settings"))
            return;
        (*player)->set_interact_radius(13.f);
        if (!fixture.check(bool(set_radius(23)) && (*root)->reload(), "publish replacement assets"))
            return;
        auto second = (*root)->player_factory();
        if (!fixture.check(bool(second), "load replacement config"))
            return;
        auto from_old = (*first)->create();
        auto from_new = (*second)->create();
        fixture.check(from_old && from_new && (*from_old)->interact_radius() == 11.f &&
                          (*from_new)->interact_radius() == 23.f &&
                          (*player)->interact_radius() == 13.f,
                      "retained factory uses its own generation; runtime overrides stay with their "
                      "player");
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
    first_save_retry("PlayerStorageTest", "FailedFirstSaveDoesNotPublishAndIdenticalRetryPersists",
                     [](GameTest& fixture) {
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
                         EXPECT_FALSE(storage->save_player(**player));
                         EXPECT_EQ(storage->player_count(), 0u);
                         EXPECT_FALSE(storage->maybe_get_player_data(*uuid));
                         EXPECT_FALSE(storage->player_uuid_at(0));
                         auto absent = File::exists(path);
                         ASSERT_TRUE(absent);
                         EXPECT_FALSE(*absent);
                         auto collision = File::read_file_string(stage);
                         ASSERT_TRUE(collision);
                         EXPECT_EQ(*collision, String("owned collision"));
                         ASSERT_TRUE(File::remove(stage));
                         auto saved = storage->save_player(**player);
                         ASSERT_TRUE(saved) << saved.error().what();
                         EXPECT_EQ(storage->player_count(), 1u);
                         EXPECT_EQ(storage->get_player_data(*uuid), *saved);
                         auto bytes = VersionedJson::read_file(path);
                         ASSERT_TRUE(bytes) << bytes.error().what();
                         EXPECT_EQ(bytes->content, *saved);
                         ASSERT_TRUE(storage->move_to_front(*uuid));
                         storage.reset();
                         auto reloaded = PlayerStorage::create(fixture.root(), directory);
                         ASSERT_TRUE(reloaded) << reloaded.error().what();
                         EXPECT_EQ((*reloaded)->get_player_data(*uuid), *saved);
                         auto loaded = (*reloaded)->load_player(*uuid);
                         ASSERT_TRUE(loaded) << loaded.error().what();
                         ASSERT_TRUE(*loaded);
                         EXPECT_EQ((*loaded)->name(), String("First durable player"));
                     });

const GameTestRegistration
    changed_save_retry("PlayerStorageTest",
                       "FailedChangedSaveKeepsAcknowledgedPlayerAndRetriesIdenticalBytes",
                       [](GameTest& fixture) {
                           PlayerStorageContext setup;
                           auto initialized = setup.init(fixture.root());
                           ASSERT_TRUE(initialized) << initialized.error().what();
                           auto const& directory = setup.directory;
                           auto& storage = setup.storage;
                           auto player = create_player(fixture.root(), "Original durable name");
                           ASSERT_TRUE(player) << player.error().what();
                           auto uuid = (*player)->uuid();
                           ASSERT_TRUE(uuid);
                           auto original = storage->save_player(**player);
                           ASSERT_TRUE(original) << original.error().what();
                           auto path = File::relative_to(directory, uuid->hex() + ".player");
                           auto stage = path + ".new";
                           ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                           // An acknowledged, unchanged player does not attempt a replacement.
                           EXPECT_TRUE(storage->save_player(**player));
                           ASSERT_TRUE((*player)->set_name("Changed durable name"));
                           EXPECT_FALSE(storage->save_player(**player));
                           EXPECT_EQ(storage->get_player_data(*uuid), *original);
                           auto old_bytes = VersionedJson::read_file(path);
                           ASSERT_TRUE(old_bytes);
                           EXPECT_EQ(old_bytes->content, *original);
                           ASSERT_TRUE(File::remove(stage));
                           auto changed = storage->save_player(**player);
                           ASSERT_TRUE(changed) << changed.error().what();
                           EXPECT_NE(*changed, *original);
                           auto new_bytes = VersionedJson::read_file(path);
                           ASSERT_TRUE(new_bytes);
                           EXPECT_EQ(new_bytes->content, *changed);
                           storage.reset();
                           auto reloaded = PlayerStorage::create(fixture.root(), directory);
                           ASSERT_TRUE(reloaded) << reloaded.error().what();
                           EXPECT_EQ((*reloaded)->get_player_data(*uuid), *changed);
                           auto loaded = (*reloaded)->load_player(*uuid);
                           ASSERT_TRUE(loaded);
                           ASSERT_TRUE(*loaded);
                           EXPECT_EQ((*loaded)->name(), String("Changed durable name"));
                       });

const GameTestRegistration malformed_name(
    "PlayerStorageTest", "UnreadableNameDoesNotHideOtherCharactersOrRewriteTheSave",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto healthy = create_player(fixture.root(), "Healthy explorer");
        auto damaged = create_player(fixture.root(), "Other explorer");
        ASSERT_TRUE(healthy && damaged);
        auto healthy_id = (*healthy)->uuid();
        auto damaged_id = (*damaged)->uuid();
        ASSERT_TRUE(healthy_id && damaged_id);
        ASSERT_TRUE(setup.storage->save_player(**healthy));
        ASSERT_TRUE(setup.storage->save_player(**damaged));
        setup.storage.reset();

        auto path = File::relative_to(setup.directory, damaged_id->hex() + ".player");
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
        EXPECT_NONFATAL_FAILURE(opened = PlayerStorage::create(fixture.root(), setup.directory),
                                damaged_id->hex().utf8());
        ASSERT_TRUE(opened) << opened.error().what();
        EXPECT_EQ((*opened)->player_count(), 1u);
        auto all = (*opened)->player_uuid_list_by_name("");
        ASSERT_TRUE(all) << all.error().what();
        EXPECT_EQ(*all, (List<Uuid>{*healthy_id}));
        auto match = (*opened)->player_uuid_by_name("HEALTHY");
        ASSERT_TRUE(match) << match.error().what();
        EXPECT_EQ(*match, *healthy_id);
        auto selected = (*opened)->load_player(*healthy_id);
        ASSERT_TRUE(selected && *selected);
        EXPECT_EQ((*selected)->name(), String("Healthy explorer"));
        opened->reset();
        EXPECT_EQ(File::read_file(path), *original);
    });

const GameTestRegistration
    metadataRetry("PlayerStorageTest",
                  "MetadataAcknowledgesOnlySuccessfulWritesAndPreservesExplicitNull",
                  [](GameTest& fixture) {
                      PlayerStorageContext setup;
                      auto initialized = setup.init(fixture.root());
                      ASSERT_TRUE(initialized) << initialized.error().what();
                      auto const& directory = setup.directory;
                      auto& storage = setup.storage;
                      ASSERT_TRUE(storage->set_metadata("selection", "old"));
                      auto stage = File::relative_to(directory, "metadata.new");
                      ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                      EXPECT_TRUE(storage->set_metadata("selection", "old"));
                      EXPECT_FALSE(storage->set_metadata("selection", "new"));
                      auto old_bytes = read_metadata(directory);
                      ASSERT_TRUE(old_bytes);
                      EXPECT_EQ(old_bytes->get_string("selection"), String("old"));
                      EXPECT_EQ(storage->get_metadata("selection"), Json("new"));
                      ASSERT_TRUE(File::remove(stage));
                      ASSERT_TRUE(storage->set_metadata("selection", "new"));
                      auto new_bytes = read_metadata(directory);
                      ASSERT_TRUE(new_bytes);
                      EXPECT_EQ(new_bytes->get_string("selection"), String("new"));
                      ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                      EXPECT_TRUE(storage->set_metadata("selection", "new"));
                      EXPECT_FALSE(storage->set_metadata("explicitNull", Json()));
                      ASSERT_TRUE(File::remove(stage));
                      ASSERT_TRUE(storage->set_metadata("explicitNull", Json()));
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
                      EXPECT_EQ((*reloaded)->get_metadata("selection"), Json("new"));
                      // A successful disk load is also an acknowledged snapshot.
                      ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                      EXPECT_TRUE((*reloaded)->set_metadata("selection", "new"));
                      EXPECT_TRUE((*reloaded)->set_metadata("explicitNull", Json()));
                      auto collision = File::read_file_string(stage);
                      ASSERT_TRUE(collision);
                      EXPECT_EQ(*collision, String("owned collision"));
                      ASSERT_TRUE(File::remove(stage));
                  });

const GameTestRegistration renamed_player_files(
    "PlayerStorageTest", "RenamedPlayerUsesItsPhysicalBasenameForSaveBackupAndDelete",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "open isolated player storage"))
            return;
        auto player = create_player(fixture.root(), "Original player name");
        if (!fixture.check(bool(player), "create player to rename on disk"))
            return;
        auto uuid = (*player)->uuid();
        if (!fixture.check(uuid && setup.storage->save_player(**player),
                           "save player under its original basename"))
            return;
        setup.storage.reset();

        auto original = File::relative_to(setup.directory, uuid->hex());
        auto renamed = File::relative_to(setup.directory, "renamed-save");
        auto backup = File::relative_to(setup.directory, "backup/renamed-save");
        auto unrelated = original + ".shipworld";
        if (!fixture.check(File::rename(original + ".player", renamed + ".player") &&
                               File::write_file(String("renamed ship"), renamed + ".shipworld") &&
                               File::write_file(String("legacy per-player metadata"),
                                                renamed + ".metadata") &&
                               File::write_file(String("unrelated ship"), unrelated),
                           "move the actual save and give it companion files"))
            return;
        auto opened = PlayerStorage::create(fixture.root(), setup.directory);
        if (!fixture.check(opened && (*opened)->player_count() == 1 &&
                               (*player)->set_name("Updated player name"),
                           "load the renamed save and change the live name"))
            return;
        auto persisted = (*opened)->save_player(**player);
        auto disk = VersionedJson::read_file(renamed + ".player");
        if (!fixture.check(persisted && disk && disk->content == *persisted &&
                               File::exists(original + ".player") == false,
                           "update the renamed file without recreating a UUID-named copy"))
            return;
        if (!fixture.check((*opened)->backup_cycle(*uuid) &&
                               File::exists(backup + ".player.bak1") == true &&
                               File::exists(backup + ".shipworld.bak1") == true &&
                               File::exists(backup + ".metadata.bak1") == true,
                           "back up all three files under the physical basename"))
            return;
        if (!fixture.check((*opened)->delete_player(*uuid) &&
                               !(*opened)->maybe_get_player_data(*uuid),
                           "delete the saved player"))
            return;
        fixture.check(File::exists(renamed + ".player") == false &&
                          File::exists(renamed + ".shipworld") == false &&
                          File::exists(renamed + ".metadata") == false &&
                          File::exists(backup + ".player.bak1") == false &&
                          File::exists(backup + ".shipworld.bak1") == false &&
                          File::exists(backup + ".metadata.bak1") == false &&
                          File::read_file_string(unrelated) == String("unrelated ship"),
                      "delete all owned files and leave the unrelated UUID-named file intact");
        opened->reset();
        auto reloaded = PlayerStorage::create(fixture.root(), setup.directory);
        fixture.check(reloaded && (*reloaded)->player_count() == 0,
                      "deleted player does not reappear on reopen");
    });

const GameTestRegistration delete_retry(
    "PlayerStorageTest", "DeleteValidatesBackupCountAndKeepsPublishedPlayerForPartialIORetry",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "open isolated player storage"))
            return;
        auto player = create_player(fixture.root(), "Retry delete");
        if (!fixture.check(bool(player), "create player to delete"))
            return;
        auto uuid = (*player)->uuid();
        if (!fixture.check(bool(uuid), "read player UUID"))
            return;
        auto saved = setup.storage->save_player(**player);
        if (!fixture.check(bool(saved), "save player to delete"))
            return;
        setup.storage.reset();

        auto prefix = File::relative_to(setup.directory, "retry-save");
        auto player_file = prefix + ".player";
        auto blocked = prefix + ".shipworld";
        auto backup_dir = File::relative_to(setup.directory, "backup");
        constexpr auto maximum = std::numeric_limits<unsigned>::max();
        auto last_backup =
            File::relative_to(backup_dir, Star::format("retry-save.metadata.bak{}", maximum));
        auto previous_backup =
            File::relative_to(backup_dir, Star::format("retry-save.metadata.bak{}", maximum - 1));
        if (!fixture.check(File::rename(File::relative_to(setup.directory, uuid->hex() + ".player"),
                                        player_file) &&
                               File::create_directory(blocked) &&
                               File::create_directory(backup_dir) &&
                               File::write_file(String("maximum index backup"), last_backup) &&
                               File::write_file(String("backup to rotate"), previous_backup),
                           "prepare a renamed player, a blocked sidecar and the two largest backup "
                           "indices"))
            return;

        auto opened = PlayerStorage::create(fixture.root(), setup.directory);
        if (!fixture.check(bool(opened), "open the renamed player"))
            return;
        auto previous_count = setup.configuration->get("playerBackupFileCount");
        if (!fixture.check(bool(previous_count), "read configured backup count"))
            return;
        auto restore_count = make_scope_exit([&] {
            fixture.check(bool(setup.configuration->set("playerBackupFileCount", *previous_count)),
                          "restore backup count");
        });
        if (!fixture.check(bool(setup.configuration->set("playerBackupFileCount",
                                                         std::numeric_limits<std::int64_t>::max())),
                           "configure an unrepresentable backup index"))
            return;
        fixture.check(!(*opened)->delete_player(*uuid) && !(*opened)->backup_cycle(*uuid) &&
                          File::exists(player_file) == true &&
                          (*opened)->get_player_data(*uuid) == *saved,
                      "invalid configuration does not remove files or cache data");

        if (!fixture.check(bool(setup.configuration->set("playerBackupFileCount", maximum)),
                           "configure the largest valid backup index"))
            return;
        if (!fixture.check((*opened)->backup_cycle(*uuid) &&
                               File::read_file_string(last_backup) == String("backup to rotate") &&
                               File::read_file_string(previous_backup) ==
                                   String("backup to rotate"),
                           "rotate the largest valid backup index without scanning absent slots"))
            return;
        if (!fixture.check(!(*opened)->delete_player(*uuid) && File::exists(player_file) == true &&
                               File::is_directory(blocked) == true &&
                               File::exists(last_backup) == false &&
                               File::exists(previous_backup) == false &&
                               (*opened)->get_player_data(*uuid) == *saved &&
                               (*opened)->player_uuid_at(0) == *uuid,
                           "partial deletion removes backups but keeps the empty directory, "
                           "primary save and published player"))
            return;
        if (!fixture.check(File::remove_all(blocked) &&
                               File::write_file(String("regular sidecar"), blocked),
                           "replace the blocked sidecar with a removable file"))
            return;
        if (!fixture.check((*opened)->delete_player(*uuid) && File::exists(blocked) == false &&
                               File::exists(player_file) == false && (*opened)->player_count() == 0,
                           "retry removes the retained basename and its companion file"))
            return;
        opened->reset();
        auto reloaded = PlayerStorage::create(fixture.root(), setup.directory);
        fixture.check(reloaded && !(*reloaded)->maybe_get_player_data(*uuid),
                      "partially deleted player stays gone after retry");
    });

const GameTestRegistration invalid_metadata_order(
    "PlayerStorageTest", "InvalidMetadataOrderDoesNotPublishAValidPrefixOrOtherKeys",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "open isolated player storage"))
            return;
        auto first = create_player(fixture.root(), "First unordered player");
        auto second = create_player(fixture.root(), "Second unordered player");
        if (!fixture.check(first && second && setup.storage->save_player(**first) &&
                               setup.storage->save_player(**second),
                           "save two real players"))
            return;
        setup.storage.reset();

        auto path = File::relative_to(setup.directory, "metadata");
        if (!fixture.check(bool(File::write_file(String("{}"), path)),
                           "reset metadata to reveal filesystem order"))
            return;
        auto unordered = PlayerStorage::create(fixture.root(), setup.directory);
        if (!fixture.check(unordered && (*unordered)->player_count() == 2,
                           "load both players without metadata order"))
            return;
        auto front = (*unordered)->player_uuid_at(0);
        auto back = (*unordered)->player_uuid_at(1);
        if (!fixture.check(front && back && front != back, "capture distinct unordered player IDs"))
            return;
        unordered->reset();

        // Applying only the first entry (move-to-back) would reverse these two players.
        Json damaged = JsonObject{{"probe", "discard this field"},
                                  {"order", JsonArray{front->hex(),
                                                      String("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz")}}};
        auto text = damaged.print_json(0);
        if (!fixture.check(text && File::write_file(*text, path),
                           "write one valid order entry before malformed UUID text"))
            return;
        auto opened = PlayerStorage::create(fixture.root(), setup.directory);
        fixture.check(opened && (*opened)->player_uuid_at(0) == front &&
                          (*opened)->player_uuid_at(1) == back &&
                          (*opened)->get_metadata("probe").is_null() &&
                          (*opened)->get_metadata("order").is_null(),
                      "reject the whole metadata object without reordering even its valid prefix");
    });

const GameTestRegistration duplicate_delete(
    "PlayerStorageTest", "DeleteRefusesAValidatedDuplicateUntilTheConflictIsMoved",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "open isolated player storage"))
            return;
        auto player = create_player(fixture.root(), "Duplicated player");
        if (!fixture.check(bool(player), "create player to duplicate"))
            return;
        auto uuid = (*player)->uuid();
        if (!fixture.check(uuid && setup.storage->save_player(**player),
                           "save player to duplicate"))
            return;
        setup.storage.reset();

        auto original = File::relative_to(setup.directory, uuid->hex() + ".player");
        auto duplicate = File::relative_to(setup.directory, "duplicate.player");
        if (!fixture.check(bool(File::copy(original, duplicate)),
                           "copy a valid player to another basename"))
            return;
        auto opened = PlayerStorage::create(fixture.root(), setup.directory);
        if (!fixture.check(opened && (*opened)->player_count() == 1 &&
                               (*opened)->backup_cycle(*uuid),
                           "publish just one player and back up its active basename"))
            return;
        auto original_backup = File::exists(
            File::relative_to(setup.directory, "backup/" + uuid->hex() + ".player.bak1"));
        auto duplicate_backup =
            File::exists(File::relative_to(setup.directory, "backup/duplicate.player.bak1"));
        if (!fixture
                 .check(original_backup && duplicate_backup &&
                            *original_backup != *duplicate_backup,
                        "identify the active basename independent of directory enumeration order"))
            return;
        auto const& conflict = *original_backup ? duplicate : original;
        auto retained = File::relative_to(setup.temporary, "retained.player");
        if (!fixture.check(!(*opened)->delete_player(*uuid) && File::exists(original) == true &&
                               File::exists(duplicate) == true,
                           "refuse deletion before touching either valid save"))
            return;
        if (!fixture.check(File::rename(conflict, retained) && (*opened)->delete_player(*uuid) &&
                               File::exists(retained) == true,
                           "retry deletes the active player without touching the moved conflict"))
            return;
        opened->reset();
        auto reloaded = PlayerStorage::create(fixture.root(), setup.directory);
        fixture.check(reloaded && (*reloaded)->player_count() == 0,
                      "no duplicate resurrects the deleted player on reopen");
    });

const GameTestRegistration
    order_retry("PlayerStorageTest",
                "OrderDeduplicatesSuccessfulWritesAndRetriesFailedChangesIncludingDeletion",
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
                    ASSERT_TRUE(storage->save_player(**first));
                    ASSERT_TRUE(storage->save_player(**second));
                    ASSERT_TRUE(storage->move_to_front(*first_uuid));
                    auto stage = File::relative_to(directory, "metadata.new");
                    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                    EXPECT_TRUE(storage->move_to_front(*first_uuid));
                    EXPECT_FALSE(storage->move_to_front(*second_uuid));
                    auto old_bytes = read_metadata(directory);
                    ASSERT_TRUE(old_bytes);
                    EXPECT_EQ(old_bytes->get("order"),
                              Json(JsonArray{first_uuid->hex(), second_uuid->hex()}));
                    ASSERT_TRUE(File::remove(stage));
                    ASSERT_TRUE(storage->move_to_front(*second_uuid));
                    auto changed_bytes = read_metadata(directory);
                    ASSERT_TRUE(changed_bytes);
                    EXPECT_EQ(changed_bytes->get("order"),
                              Json(JsonArray{second_uuid->hex(), first_uuid->hex()}));
                    storage.reset();
                    auto reloaded = PlayerStorage::create(fixture.root(), directory);
                    ASSERT_TRUE(reloaded) << reloaded.error().what();
                    EXPECT_EQ((*reloaded)->player_uuid_at(0), *second_uuid);
                    EXPECT_EQ((*reloaded)->player_uuid_at(1), *first_uuid);
                    ASSERT_TRUE(File::write_file(String("owned collision"), stage));
                    EXPECT_TRUE((*reloaded)->move_to_front(*second_uuid));
                    ASSERT_TRUE((*reloaded)->delete_player(*first_uuid));
                    EXPECT_FALSE((*reloaded)->move_to_front(*second_uuid));
                    ASSERT_TRUE(File::remove(stage));
                    ASSERT_TRUE((*reloaded)->move_to_front(*second_uuid));
                    auto deleted_bytes = read_metadata(directory);
                    ASSERT_TRUE(deleted_bytes);
                    EXPECT_EQ(deleted_bytes->get("order"), Json(JsonArray{second_uuid->hex()}));
                    reloaded->reset();
                    auto final_storage = PlayerStorage::create(fixture.root(), directory);
                    ASSERT_TRUE(final_storage);
                    EXPECT_EQ((*final_storage)->player_count(), 1u);
                    EXPECT_EQ((*final_storage)->player_uuid_at(0), *second_uuid);
                    EXPECT_FALSE((*final_storage)->maybe_get_player_data(*first_uuid));
                });

const GameTestRegistration codex_reload(
    "PlayerCodexes", "FailedDefaultListKeepsLiveLibraryUntilRetry", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private codex directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private codex directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create codex asset overlay"))
            return;
        auto patch_path = File::relative_to(overlay, "player.config.patch");
        if (!fixture.check(
                File::write_file(String("[]"), patch_path) &&
                    File::write_file(
                        String(R"({"id":"reload-old","title":"Old","contentPages":["old page"]})"),
                        File::relative_to(overlay, "old.codex")) &&
                    File::write_file(
                        String(
                            R"({"id":"reload-default","title":"Default","contentPages":["default page"]})"),
                        File::relative_to(overlay, "default.codex")),
                "write codex fixtures"))
            return;
        auto settings = fixture.rootSettings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = "codex.config";
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(settings);
        if (!fixture.check(bool(root), "open isolated codex root"))
            return;
        auto player = create_player(**root, "Codex reader");
        if (!fixture.check(bool(player), "create reader"))
            return;
        auto original = (*player)->codexes();
        if (!fixture.check(original->learn("reload-old") == CodexLearnResult::Learned,
                           "learn original unread book"))
            return;
        auto saved = (*player)->disk_store();
        if (!fixture.check(bool(saved), "save reader"))
            return;
        auto replacement = saved->set("codexes", JsonObject{{"reload-old", true}});
        auto assets = (*root)->assets();
        if (!fixture.check(replacement && assets, "prepare replacement library"))
            return;
        auto set_defaults = [&](JsonArray list) {
            Json patch = JsonArray{JsonObject{{"op", "add"},
                                              {"path", "/defaultCodexes/" + (*player)->species()},
                                              {"value", std::move(list)}}};
            auto encoded = patch.repr();
            if (!fixture.check(encoded && File::write_file(*encoded, patch_path),
                               "change species default list"))
                return false;
            (*assets)->hot_reload();
            return true;
        };
        if (!set_defaults(JsonArray{"reload-default", false}))
            return;
        if (!fixture.check(!(*player)->disk_load(*replacement),
                           "reject non-string species default"))
            return;
        auto const& live = (*player)->codexes();
        auto old_book = live->find("reload-old");
        if (!fixture.check(live == original && old_book && old_book->page(0) == "old page" &&
                               !live->is_read("reload-old") && !live->contains("reload-default"),
                           "failed load retains original identity, pages and read flags"))
            return;
        if (!set_defaults(JsonArray{"reload-default"}))
            return;
        auto loaded = (*player)->disk_load(*replacement);
        if (!fixture.check(bool(loaded), loaded ? "retry load" : loaded.error().what()))
            return;
        fixture.check((*player)->codexes()->domain_id() != original->domain_id() &&
                          (*player)->codexes()->is_read("reload-old") &&
                          (*player)->codexes()->is_read("reload-default") &&
                          !original->is_read("reload-old"),
                      "successful retry publishes saved and default books together");
    });

const GameTestRegistration codex_state(
    "PlayerCodexes", "DefaultsSaveReadTransitionsAndPinnedCatalog", [](GameTest& fixture) {
        auto temp = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(temp) << temp.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*temp)); });
        auto overlay = File::relative_to(*temp, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto first_path = File::relative_to(overlay, "test-z.codex");
        ASSERT_TRUE(
            File::write_file(String(
                                 R"({"id":"test-z","title":"Zulu","contentPages":["original"]})"),
                             first_path));
        ASSERT_TRUE(File::write_file(String(R"({"id":"test-a","title":"Alpha","contentPages":[]})"),
                                     File::relative_to(overlay, "test-a.codex")));
        std::array<String, 6> const order_ids{"test-order-00", "test-order-01", "test-order-05",
                                              "test-order-10", "test-order-17", "test-order-22"};
        for (auto const& id : order_ids) {
            String config(Star::format(R"({{"id":"{}","title":"Tied","contentPages":[]}})", id));
            if (!fixture.check(bool(File::write_file(config,
                                                     File::relative_to(overlay, id + ".codex"))),
                               "write same-title codex"))
                return;
        }
        ASSERT_TRUE(File::write_file(String(R"([
    {"op":"add","path":"/defaultCodexes/testmixed","value":["test-a","test-absent","test-z","test-a"]},
    {"op":"add","path":"/defaultCodexes/testknown","value":["test-z","test-a"]},
    {"op":"add","path":"/defaultCodexes/testempty","value":[]},
    {"op":"add","path":"/defaultCodexes/testinvalid","value":["test-z",false]}
  ])"),
                                     File::relative_to(overlay, "player.config.patch")));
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
        EXPECT_TRUE(rows[1].read);  // The previous result is a snapshot.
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

        auto matches_order = [&](List<CodexEntry> const& snapshot, std::size_t count,
                                 std::optional<std::size_t> read_index = {}) {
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
            return !read_index ||
                   (snapshot.back().read && snapshot.back().codex->id() == order_ids[*read_index]);
        };
        PlayerCodexes ordered(**root);
        StringMap<CodexEntry> legacy_live;
        auto learn_for_order = [&](String const& id) {
            if (!fixture.check(ordered.learn(id) == CodexLearnResult::Learned,
                               "learn same-title codex"))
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
        if (!fixture.check(matches_order(first_snapshot, before_growth),
                           "same titles sort by ID before growth") ||
            !fixture.check(ordered.learn(order_ids.front(), true) == CodexLearnResult::AlreadyKnown,
                           "a duplicate does not replace the cached entry") ||
            !learn_for_order(order_ids.back()))
            return;
        auto complete_snapshot = ordered.entries();
        if (!fixture.check(matches_order(complete_snapshot, order_ids.size()),
                           "learning after listing refreshes same-title order") ||
            !fixture.check(matches_order(first_snapshot, before_growth),
                           "map growth does not affect an older snapshot"))
            return;
        std::size_t const read_index = 2;
        auto const& read_id = order_ids[read_index];
        if (!fixture.check(ordered.set_read(read_id, true), "mark a middle book read") ||
            !fixture.check(matches_order(ordered.entries(), order_ids.size(), read_index),
                           "read state repartitions the same title order") ||
            !fixture.check(matches_order(complete_snapshot, order_ids.size()),
                           "read changes do not mutate an older snapshot") ||
            !fixture.check(ordered.set_read(read_id, false), "restore all-unread state") ||
            !fixture.check(ordered.first_unread() == legacy_live.begin()->second.codex,
                           "first unread uses the unsorted map"))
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
        auto roundtrip = [&](Json codexes, String const& name)
            -> std::expected<std::shared_ptr<PlayerCodexes>, StarException> {
            auto path = File::relative_to(*temp, name);
            if (auto written =
                    VersionedJson::write_file({"PlayerEntity",
                                               1,
                                               JsonObject{{"codexes", std::move(codexes)}},
                                               {}},
                                              path);
                !written)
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
        if (!fixture.check(old_reload && reserved_reload && current_reload,
                           "reload libraries through native binary JSON"))
            return;
        auto const legacy_first = (*old_reload)->first_unread();
        auto const reserved_first = (*reserved_reload)->first_unread();
        if (!fixture.check(legacy_first && legacy_first->id() == order_ids[3],
                           "legacy roundtrip starts with test-order-10") ||
            !fixture.check(reserved_first && reserved_first->id() == order_ids[2],
                           "reserved roundtrip starts with test-order-05"))
            return;
        while (auto expected = (*old_reload)->first_unread()) {
            if (!fixture.check((*current_reload)->first_unread() == expected,
                               "binary roundtrip keeps the legacy unread order") ||
                !fixture.check((*old_reload)->set_read(expected->id(), true) &&
                                   (*current_reload)->set_read(expected->id(), true),
                               "advance both libraries to the next unread book"))
                return;
        }
        fixture.check(!(*current_reload)->first_unread(),
                      "roundtripped library has no additional unread books");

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
    auto const save =
        JsonObject{{"knownBlueprints", JsonArray{legacy_json, known_json, legacy_json}},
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
    for (auto const& [key, state] : std::initializer_list<
             std::pair<std::string_view, Json>>{{"knownBlueprints", Json()},
                                                {"knownBlueprints", JsonObject{}},
                                                {"knownBlueprints",
                                                 JsonObject{{"knownBlueprints", Json()}}},
                                                {"newBlueprints",
                                                 JsonObject{{"knownBlueprints", JsonArray{}}}},
                                                {"newBlueprints",
                                                 JsonObject{{"knownBlueprints", JsonArray{}},
                                                            {"newBlueprints", "wrong"}}}}) {
        auto expected_error = state.get_array(key);
        auto book = PlayerBlueprints::create(state);
        ASSERT_FALSE(expected_error);
        ASSERT_FALSE(book);
        EXPECT_EQ(book.error().what(), expected_error.error().what());
    }

    auto const malformed = Json(42);
    auto bad_descriptor = ItemDescriptor::create(malformed);
    auto book = PlayerBlueprints::create(JsonObject{{"knownBlueprints", JsonArray{"valid"}},
                                                    {"newBlueprints", JsonArray{malformed}}});
    ASSERT_FALSE(bad_descriptor);
    ASSERT_FALSE(book);
    EXPECT_EQ(book.error().what(), bad_descriptor.error().what());
}

std::expected<std::unique_ptr<Root>, StarException>
create_isolated_storage_root(GameTest& fixture, String const& directory) {
    auto settings = fixture.rootSettings();
    settings.storageDirectory = File::relative_to(directory, "root");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    auto root = Root::create(std::move(settings));
    if (!root)
        return std::unexpected(std::move(root.error()));
    auto configuration = (*root)->configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto disabled = (*configuration)->set("clearPlayerFiles", false); !disabled)
        return std::unexpected(std::move(disabled.error()));
    return std::move(*root);
}

const GameTestRegistration validate_before_publish(
    "PlayerStorageTest", "BadFirstDuplicateCannotClaimUuidOrLoseItsPhysicalBasename",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "create storage fixture"))
            return;
        auto player = create_player(fixture.root(), "Published duplicate");
        auto fresh = create_player(fixture.root(), "Fresh player with occupied basename");
        if (!fixture.check(player && fresh, "construct two genuine players"))
            return;
        auto uuid = (*player)->uuid();
        auto fresh_uuid = (*fresh)->uuid();
        if (!fixture.check(uuid && fresh_uuid && setup.storage->save_player(**player),
                           "persist player for binary fixture"))
            return;
        setup.storage.reset();

        auto path = [&](String const& filename) {
            return File::relative_to(setup.directory, filename);
        };
        auto canonical_path = path(uuid->hex() + ".player");
        auto canonical = VersionedJson::read_file(canonical_path);
        auto good_bytes = File::read_file(canonical_path);
        if (!fixture.check(canonical && good_bytes && File::remove(canonical_path),
                           "read and move the canonical save"))
            return;
        auto encode = [&](Json content) -> std::expected<ByteArray, StarException> {
            auto binary = *canonical;
            binary.content = std::move(content);
            auto scratch = path("fixture.dat");
            if (auto written = VersionedJson::write_file(binary, scratch); !written)
                return std::unexpected(std::move(written.error()));
            return File::read_file(scratch);
        };
        auto bad_name = canonical->content.set_path("identity.name", String("broken \xc3"));
        auto bad_uuid = canonical->content.set("uuid", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
        if (!fixture.check(bad_name && bad_uuid,
                           "construct malformed stores with otherwise valid binary fields"))
            return;
        auto bad_bytes = encode(std::move(*bad_name));
        auto bad_uuid_bytes = encode(std::move(*bad_uuid));
        auto occupied_path = path(fresh_uuid->hex() + ".player");
        String const alpha("alias-a.player"), beta("alias-b.player");
        if (!fixture.check(bad_bytes && bad_uuid_bytes &&
                               File::write_file(*bad_uuid_bytes, occupied_path) &&
                               File::write_file(*good_bytes, path(alpha)) &&
                               File::write_file(*good_bytes, path(beta)),
                           "seed both alias paths and the unrelated invalid UUID"))
            return;

        // Choose the first discovered alias on this filesystem. Truncating it in
        // place keeps discovery order independent of how the OS enumerates names.
        auto entries = File::directory_entries(setup.directory);
        if (!fixture.check(bool(entries), "read actual directory traversal order"))
            return;
        auto first = std::ranges::find_if(*entries, [&](auto const& entry) {
            return entry.first == alpha || entry.first == beta;
        });
        if (!fixture.check(first != entries->end(), "observe a first alias"))
            return;
        auto bad_path = path(first->first);
        auto good_path = path(first->first == alpha ? beta : alpha);
        if (!fixture.check(bool(File::write_file(*bad_bytes, bad_path)),
                           "corrupt only the first alias"))
            return;

        auto root = create_isolated_storage_root(fixture, setup.temporary);
        if (!fixture.check(bool(root),
                           "open an isolated logger for expected malformed-file errors"))
            return;
        auto storage = PlayerStorage::create(**root, setup.directory);
        if (!fixture.check(storage && (*storage)->player_count() == 1 &&
                               (*storage)->player_uuid_at(0) == *uuid,
                           "only the fully validated alias claims the UUID"))
            return;
        auto loaded = (*storage)->load_player(*uuid);
        if (!fixture.check(loaded && *loaded && (*loaded)->name() == String("Published duplicate"),
                           "the valid alias is loadable") ||
            !fixture.check((*loaded)->set_name("Updated alias") &&
                               (*storage)->save_player(**loaded) &&
                               (*storage)->save_player(**fresh),
                           "save through the selected alias and around the invalid UUID filename"))
            return;
        auto updated = VersionedJson::read_file(good_path);
        auto replacement = VersionedJson::read_file(path(fresh_uuid->hex() + "-1.player"));
        if (!fixture.check(updated &&
                               updated->content.query("identity.name") == Json("Updated alias") &&
                               replacement &&
                               replacement->content.get_string("uuid") == fresh_uuid->hex(),
                           "the active alias and the collision-free replacement reached disk"))
            return;
        if (!fixture.check(bool((*storage)->delete_player(*uuid)),
                           "delete the valid alias without deleting the bad one"))
            return;
        storage->reset();
        auto reopened = PlayerStorage::create(**root, setup.directory);
        fixture.check(reopened && (*reopened)->player_count() == 1 &&
                          (*reopened)->player_uuid_at(0) == *fresh_uuid &&
                          File::read_file(bad_path) == *bad_bytes &&
                          File::read_file(occupied_path) == *bad_uuid_bytes,
                      "both malformed files survive byte for byte and no deleted character "
                      "resurrects");
    });

class PlayerLoadFailureObserver final : public LogSink {
public:
    PlayerLoadFailureObserver() {
        set_level(LogLevel::Error);
    }

    std::expected<void, StarException> log(std::string_view message, LogLevel) override {
        if (!message.contains("Error loading player file, ignoring"))
            return {};
        ++failures;
        if (on_failure)
            return on_failure();
        return {};
    }

    std::size_t failures = 0;
    std::function<std::expected<void, StarException>()> on_failure;
};

const GameTestRegistration snapshot_quarantine(
    "PlayerStorageTest", "QuarantineDoesNotEvictAReplacementPublishedDuringErrorDelivery",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "create snapshot fixture"))
            return;
        setup.storage.reset();
        auto root = create_isolated_storage_root(fixture, setup.temporary);
        if (!fixture.check(bool(root), "open a logger that can deliver the expected error"))
            return;
        auto storage = PlayerStorage::create(**root, setup.directory);
        auto replacement = create_player(**root, "Replacement");
        if (!fixture.check(storage && replacement && (*storage)->save_player(**replacement),
                           "publish a good player"))
            return;
        auto uuid = (*replacement)->uuid();
        if (!fixture.check(bool(uuid), "read durable player UUID"))
            return;
        auto broken = (*storage)->load_player(*uuid);
        if (!fixture.check(broken && *broken, "construct an independent editable copy"))
            return;
        auto identity = (*broken)->identity();
        identity.species = "player_storage_regression_missing_species";
        if (!fixture.check(!(*broken)->set_identity(std::move(identity)) &&
                               (*storage)->save_player(**broken),
                           "persist an unavailable species through a genuine player store"))
            return;
        auto failed_version = (*storage)->player_snapshot(*uuid);
        if (!fixture.check(bool(failed_version),
                           "capture the version whose construction will fail"))
            return;

        auto observer = std::make_shared<PlayerLoadFailureObserver>();
        observer->on_failure = [&]() -> std::expected<void, StarException> {
            auto saved = (*storage)->save_player(**replacement);
            if (!saved)
                return std::unexpected(std::move(saved.error()));
            return {};
        };
        auto& logger = (*root)->logger();
        logger.add_sink(observer);
        auto remove_observer = make_scope_exit([&] { logger.remove_sink(observer); });

        // The error callback runs after failed construction and before quarantine.
        auto failed = (*storage)->load_player(*failed_version);
        auto current = (*storage)->player_snapshot(*uuid);
        if (!fixture
                 .check(failed && !*failed && observer->failures == 1 && current &&
                            *current != *failed_version,
                        "the stale failed load cannot remove a version published during logging"))
            return;
        auto loaded = (*storage)->load_player(*current);
        auto stale = (*storage)->load_player(*failed_version);
        if (!fixture.check(loaded && *loaded && (*loaded)->name() == String("Replacement") &&
                               stale && !*stale && observer->failures == 1,
                           "only the current snapshot constructs a player"))
            return;

        observer->on_failure = {};
        logger.reset_exception_repeats();
        if (!fixture.check(bool((*storage)->save_player(**broken)),
                           "publish another invalid current snapshot"))
            return;
        auto path = File::relative_to(setup.directory, uuid->hex() + ".player");
        auto invalid_bytes = File::read_file(path);
        auto quarantined = (*storage)->load_player(*uuid);
        if (!fixture.check(invalid_bytes && quarantined && !*quarantined &&
                               !(*storage)->player_snapshot(*uuid) &&
                               (*storage)->player_count() == 0,
                           "a still-current failed version is removed from the visible index"))
            return;
        fixture.check((*storage)->save_player(**replacement) &&
                          File::read_file(path) == *invalid_bytes,
                      "republishing the same UUID does not overwrite the quarantined file");
    });

const GameTestRegistration cached_name_matching(
    "PlayerStorageTest", "CachedNamesPreservePrefixLengthTieSubstringAndExclusion",
    [](GameTest& fixture) {
        PlayerStorageContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "create name index fixture"))
            return;
        auto& storage = *setup.storage;
        List<Uuid> ids;
        auto add =
            [&](String const& name) -> std::expected<std::shared_ptr<Player>, StarException> {
            auto player = create_player(fixture.root(), name);
            if (!player)
                return std::unexpected(std::move(player.error()));
            auto uuid = (*player)->uuid();
            if (!uuid)
                return std::unexpected(std::move(uuid.error()));
            if (auto saved = storage.save_player(**player); !saved)
                return std::unexpected(std::move(saved.error()));
            ids.push_back(*uuid);
            return std::move(*player);
        };
        auto wide = add("^green;A\xe7\x95\x8c");
        auto longer = add("Abc");
        auto tied = add("a\xc3\xa9");
        auto interior = add("Xab");
        auto repeated = add("QQq");
        auto invisible = add("^red;");
        if (!fixture.check(wide && longer && tied && interior && repeated && invisible,
                           "index colored, multibyte and ASCII names"))
            return;
        fixture.check(storage.player_uuid_by_name("^blue;A") == ids[0],
                      "shortest prefix uses UTF-8 characters, not bytes");
        fixture.check(storage.player_uuid_by_name("a", ids[0]) == ids[2],
                      "prefix honors exclusion");
        auto no_match = [](std::expected<std::optional<Uuid>, StarException> const& result) {
            return result && !*result;
        };
        fixture.check(no_match(storage.player_uuid_by_name("b")) &&
                          storage.player_uuid_list_by_name("B") == List<Uuid>{ids[1], ids[3]},
                      "single lookup is prefix-only; list lookup finds substrings");
        fixture.check(no_match(storage.player_uuid_by_name("q")) &&
                          storage.player_uuid_list_by_name("q") == List<Uuid>{ids[4]},
                      "single lookup requires the last occurrence at position zero");
        fixture.check(storage.player_uuid_by_name("") == ids[5] &&
                          no_match(storage.player_uuid_by_name("", ids[5])) &&
                          storage.player_uuid_list_by_name("^reset;", ids[1]) ==
                              List<Uuid>{ids[0], ids[2], ids[3], ids[4], ids[5]},
                      "empty single lookup only matches an empty visible name; the list retains "
                      "current order");
        fixture.check(!storage.player_uuid_by_name(String("\xc3")) &&
                          !storage.player_uuid_list_by_name(String("\xc3")),
                      "invalid normalized queries still return errors");
        if (!fixture.check(storage.move_to_front(ids[2]) &&
                               storage.player_uuid_by_name("a") == ids[2],
                           "the first of two equally short matches wins after reorder"))
            return;
        fixture.check((*tied)->set_name("Moved") && storage.save_player(**tied) &&
                          storage.player_uuid_by_name("a") == ids[0] &&
                          storage.player_uuid_by_name("MOVED") == ids[2],
                      "a durable rename replaces the searchable name without changing membership");
    });

}  // namespace
