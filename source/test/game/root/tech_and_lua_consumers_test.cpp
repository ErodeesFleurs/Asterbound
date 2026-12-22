import std;
import star.json;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.list;
import star.hash;
import star.directives;
import star.ref_ptr;
import star.format;
import star.root_base;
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
import star.tech_controller;
import star.tech_database;
import star.game_types;
import star.map;
import star.vector;
import star.world_server;
import star.player_types;
import star.humanoid;
import star.npc;
import star.npc_database;
import star.name_generator;
import star.species_database;
import star.actor_movement_controller;
import star.status_controller;
import star.status_types;
import star.light_source;
import star.lua_game_converters;
import star.curve25519;
import star.entity;
import star.message_types;
import star.dance_database;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration TECH_SYNC(
    "TechControllerRegression", "StableEquipmentAndForcedOverrideRestoration",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create tech test directory"))
            return;
        auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "tech-sync");
        if (!fixture.check(bool(settings), "prepare isolated tech assets"))
            return;
        auto bodyPath = File::relative_to(*directory, "assets/tech-sync-body.tech");
        auto bodyAsset =
            File::write_file(String(R"({"name":"tech-sync-body","type":"Body","scripts":[],
    "description":"Body fixture","shortDescription":"Body fixture","rarity":"common","icon":"/interface/missing.png"})"),
                             bodyPath);
        if (!fixture.check(bool(bodyAsset), "write body tech asset"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "create tech test root"))
            return;
        auto created = TechController::create(**root);
        if (!fixture.check(bool(created), "create tech controller"))
            return;
        auto& controller = **created;

        HashMap<TechType, String> equipped{{TechType::Head, "root-isolation"},
                                           {TechType::Body, "tech-sync-body"}};
        auto makeSave = [](StringList const& names, JsonObject const& storage) {
            JsonArray modules;
            for (auto const& name : names)
                modules.emplace_back(JsonObject{{"module", name}, {"scriptData", storage}});
            return Json(JsonObject{{"techModules", std::move(modules)}});
        };
        auto expectedOrder = equipped.values();
        auto saved = makeSave(expectedOrder, JsonObject{{"sentinel", 42}});
        if (!fixture.check(bool(controller.disk_load(saved)), "restore tech storage"))
            return;
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "synchronize unchanged equipment"))
            return;
        fixture.check(controller.disk_store() == saved,
                      "stable synchronization preserves order and script storage");

        auto restored = makeSave(expectedOrder, {});
        if (!fixture.check(bool(controller.reload_tech()), "force reload unchanged equipment"))
            return;
        fixture.check(controller.disk_store() == restored, "forced reload clears script storage");
        if (!fixture.check(bool(controller.set_override_tech({"root-isolation"})),
                           "activate tech override"))
            return;
        if (!fixture.check(bool(controller.set_override_tech({"tech-sync-body"})),
                           "replace tech override"))
            return;
        equipped.clear();
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "ignore equipment changes under override"))
            return;
        if (!fixture.check(bool(controller.clear_override_tech()), "clear tech override"))
            return;
        fixture.check(!controller.tech_overridden() && controller.disk_store() == restored,
                      "clear restores original ordered equipment");
        if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                           "apply equipment changes after restoration"))
            return;
        fixture.check(controller.disk_store() == makeSave({}, {}),
                      "synchronization resumes after clearing override");
    });

std::expected<void, StarException> write_tech_recovery_assets(String const& overlay) {
    for (auto const& [file, source] : std::initializer_list<
             std::pair<String, String>>{{"tech-recovery.animation", R"({"lights":{"lamp":{}}})"},
                                        {"tech-recovery-invalid.animation",
                                         R"({"lights":{"lamp":{"active":"invalid"}}})"},
                                        {"tech-recovery.lua", R"LUA(
        local function check_nested_switch()
          if techRecoveryNative then assert(techRecoveryNative.rejectsNestedSwitch()) end
        end
        local function set_effects(directives)
          tech.setToolUsageSuppressed(true)
          tech.setParentDirectives(directives)
        end
        function init()
          check_nested_switch()
          message.setHandler("techRecovery", function()
            storage.visits = (storage.visits or 0) + 1
            return storage.visits
          end)
          message.setHandler("enableRecoveryEffects", function()
            set_effects("?hueshift=30")
            return true
          end)
          local initDirectives = config.getParameter("initDirectives")
          if initDirectives then
            set_effects(initDirectives)
            tech.setParentState("Duck")
            tech.setParentHidden(true)
            tech.setParentOffset({1, 2})
            message.setHandler("disableInitRecoveryEffects", function()
              tech.setToolUsageSuppressed(false)
              tech.setParentDirectives(nil)
              return true
            end)
          end
          message.setHandler("corruptOnUninit", function()
            self.corrupt = true
            return true
          end)
        end
        function uninit()
          check_nested_switch()
          if self.corrupt then
            set_effects("?hueshift=60")
            storage = 17
          end
        end
      )LUA"},
                                        {"tech-input.lua", R"LUA(
        function init()
          script.setUpdateDelta(config.getParameter("delta"))
          self.mutate = config.getParameter("mutate", false)
          self.count = 0
          message.setHandler(config.getParameter("reply"), function()
            return {count = self.count, current = self.current, first = self.first,
                    dt = script.updateDt()}
          end)
        end
        function update(args)
          self.count = self.count + 1
          self.current = args
          self.first = self.first or args
          if self.mutate then
            args.mutated = true
            args.moves.mutated = true
            if self.count == 1 then techInputNative.changeInputs() end
          end
        end
      )LUA"},
                                        {"tech-recovery-bad-setup.lua", R"LUA(
        local reject, assign = error, rawset
        storage = {}
        setmetatable(_ENV, {__newindex = function(env, name, value)
          if name == "self" then reject("tech recovery fixture rejected native setup") end
          assign(env, name, value)
        end})
      )LUA"}}) {
        if (auto written = File::write_file(source, File::relative_to(overlay, file)); !written)
            return written;
    }

    JsonObject const live = {{"scripts", JsonArray{"tech-recovery.lua"}},
                             {"animator", "tech-recovery.animation"}};
    for (auto [name, config] : std::initializer_list<
             std::pair<String, JsonObject>>{{"tech-recovery-live", live},
                                            {"tech-recovery-override", live},
                                            {"tech-recovery-effects",
                                             {{"scripts", JsonArray{"tech-recovery.lua"}},
                                              {"initDirectives", "?brightness=15"}}},
                                            {"tech-input-two",
                                             {{"scripts", JsonArray{"tech-input.lua"}},
                                              {"delta", 2},
                                              {"mutate", true},
                                              {"reply", "techInputTwo"}}},
                                            {"tech-input-three",
                                             {{"scripts", JsonArray{"tech-input.lua"}},
                                              {"delta", 3},
                                              {"reply", "techInputThree"}}},
                                            {"tech-recovery-bad-visible", {{"visible", "invalid"}}},
                                            {"tech-recovery-bad-parts",
                                             {{"animationParts", JsonObject{{"part", false}}}}},
                                            {"tech-recovery-bad-animator",
                                             {{"animator", "tech-recovery-invalid.animation"}}},
                                            {"tech-recovery-bad-setup",
                                             {{"scripts",
                                               JsonArray{"tech-recovery-bad-setup.lua"}}}}}) {
        config["name"] = name;
        config["type"] = "Head";
        config["description"] = name;
        config["shortDescription"] = name;
        config["rarity"] = "common";
        config["icon"] = "/interface/missing.png";
        if (!config.contains("scripts"))
            config["scripts"] = JsonArray{};
        auto source = Json(std::move(config)).repr();
        if (!source)
            return std::unexpected(std::move(source.error()));
        if (auto written = File::write_file(*source, File::relative_to(overlay, name + ".tech"));
            !written)
            return written;
    }
    return {};
}

template <typename Body>
requires std::invocable<Body, TechController&, LuaRoot&, Npc&>
void run_tech_recovery_test(GameTest& fixture, Body&& body) {
    auto directory = File::temporary_directory(fixture.root().random());
    if (!fixture.check(bool(directory), "create tech recovery directory"))
        return;
    auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
    auto settings = isolation_settings(fixture.root_settings(), *directory, "tech-recovery");
    if (!fixture.check(bool(settings), "prepare tech recovery settings"))
        return;
    if (!fixture.check(bool(write_tech_recovery_assets(File::relative_to(*directory, "assets"))),
                       "write tech recovery assets"))
        return;
    auto root = Root::create(std::move(*settings));
    if (!fixture.check(bool(root), "create tech recovery root"))
        return;
    auto storage = File::ephemeral_file((*root)->random());
    if (!fixture.check(bool(storage), "allocate isolated tech recovery world storage"))
        return;
    auto world = WorldServer::create(**root, Vec2U(128, 128), std::move(*storage));
    if (!fixture.check(bool(world), "create tech recovery world"))
        return;
    auto close = make_scope_exit(
        [&] { fixture.check(bool((*world)->close()), "close tech recovery world"); });
    auto npcs = (*root)->content().get<NpcDatabase>();
    if (!fixture.check(bool(npcs), "load tech recovery parent catalog"))
        return;
    auto variant = (*npcs)->generate_npc_variant("human", "villager", 1.0f, 1234, JsonObject{});
    if (!fixture.check(bool(variant), "generate tech recovery parent"))
        return;
    auto parent = (*npcs)->create_npc(std::move(*variant));
    if (!fixture.check(bool(parent), "create tech recovery parent"))
        return;
    (*parent)->set_position(Vec2F(10, 10));
    if (!fixture.check(bool((*world)->add_entity(*parent)), "add tech recovery parent to world"))
        return;

    auto created = TechController::create(**root);
    if (!fixture.check(bool(created), "create tech recovery controller"))
        return;
    auto& controller = **created;
    auto stop = make_scope_exit(
        [&] { fixture.check(bool(controller.uninit()), "uninitialize tech recovery controller"); });
    if (!fixture.check(bool(controller.init(**parent, (*parent)->movement_controller(),
                                            (*parent)->status_controller())),
                       "initialize tech recovery controller"))
        return;
    auto luaRoot = (*world)->lua_root();
    if (!fixture.check(bool(luaRoot), "access tech recovery world's Lua root"))
        return;
    std::invoke(std::forward<Body>(body), controller, *luaRoot, **parent);
}

bool tech_recovery_replies(TechController& controller, String const& message,
                           Json const& expected) {
    auto reply = controller.receive_message(message, true);
    return reply && *reply && std::holds_alternative<Json>(**reply) &&
           std::get<Json>(**reply) == expected;
}

bool tech_recovery_effects(TechController const& controller, bool suppressed,
                           String const& directives) {
    return controller.tool_usage_suppressed() == suppressed &&
           controller.parent_directives().to_string() == directives;
}

const GameTestRegistration TECH_PREPARE_FAILURE(
    "TechControllerRegression", "PreparationFailureKeepsActiveEquipmentAndOverride",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot&, Npc&) {
            HashMap<TechType, String> const equipped{{TechType::Head, "tech-recovery-live"}};
            auto hasLight = [&] {
                List<LightSource> lights;
                return controller.append_light_sources(lights) && lights.size() == 1;
            };
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                   bool(controller.tick_master(0.0f)) && hasLight(),
                               "start equipped script and animator"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "techRecovery", 1) &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects",
                                                         true) &&
                                   tech_recovery_effects(controller, true, "?hueshift=30"),
                               "seed live equipment storage and aggregate effects"))
                return;
            int visits = 1;
            for (auto const& invalid :
                 StringList{"tech-recovery-bad-visible", "tech-recovery-bad-parts",
                            "tech-recovery-bad-animator"}) {
                if (!fixture.check(!controller.set_override_tech({"root-isolation", invalid}),
                                   "reject invalid first override after staging a valid candidate"))
                    return;
                if (!fixture.check(!controller.tech_overridden() && hasLight() &&
                                       tech_recovery_effects(controller, true, "?hueshift=30") &&
                                       tech_recovery_replies(controller, "techRecovery", ++visits),
                                   "failed first override preserves the equipped script, storage, "
                                   "animator, effects and gate"))
                    return;
            }
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                   tech_recovery_replies(controller, "techRecovery", ++visits),
                               "unchanged equipment sync does not restart the preserved script"))
                return;

            if (!fixture.check(bool(controller.set_override_tech({"tech-recovery-override"})) &&
                                   bool(controller.tick_master(0.0f)),
                               "activate a different valid override"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "techRecovery", 1) &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects", true),
                               "seed live override storage and aggregate effects"))
                return;
            if (!fixture.check(!controller.set_override_tech(
                                   {"root-isolation", "tech-recovery-bad-parts"}),
                               "reject a replacement override"))
                return;
            if (!fixture.check(controller.tech_overridden() && hasLight() &&
                                   tech_recovery_effects(controller, true, "?hueshift=30") &&
                                   bool(controller.sync_equipped_tech({})) &&
                                   tech_recovery_replies(controller, "techRecovery", 2),
                               "failed replacement keeps the running override and continues "
                               "ignoring equipment sync"))
                return;
            if (!fixture.check(bool(controller.clear_override_tech()),
                               "clear the preserved override"))
                return;
            fixture.check(!controller.tech_overridden() &&
                              tech_recovery_effects(controller, false, {}) &&
                              controller.disk_store() ==
                                  Json(JsonObject{
                                      {"techModules",
                                       JsonArray{JsonObject{{"module", "tech-recovery-live"},
                                                            {"scriptData", JsonObject{}}}}}}),
                          "clearing the preserved override restores equipment without its effects");
        });
    });

const GameTestRegistration TECH_LIFECYCLE_FAILURE(
    "TechControllerRegression", "LifecycleFailureCancelsOverrideAndRetriesSameEquipment",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot& luaRoot, Npc&) {
            LuaCallbacks native;
            auto registered = native.register_callback("rejectsNestedSwitch", [&controller] {
                return !controller.set_override_tech({"root-isolation"}) &&
                       !controller.clear_override_tech();
            });
            if (!fixture.check(bool(registered), "register native reentry probe"))
                return;
            luaRoot.add_callbacks("techRecoveryNative", native);

            HashMap<TechType, String> const equipped{{TechType::Head, "tech-recovery-live"}};
            if (!fixture.check(bool(controller.sync_equipped_tech(equipped)),
                               "start equipment for lifecycle failure probes"))
                return;
            enum class Operation { First, Replace, Clear, Reload };
            for (auto operation :
                 {Operation::First, Operation::Replace, Operation::Clear, Operation::Reload}) {
                if (operation != Operation::First &&
                    !fixture.check(bool(controller.set_override_tech({"tech-recovery-live"})),
                                   "override with the same module name"))
                    return;
                if (!fixture
                         .check(tech_recovery_replies(controller, "enableRecoveryEffects", true) &&
                                    tech_recovery_replies(controller, "corruptOnUninit", true),
                                "publish effects and arm native storage failure after Lua uninit"))
                    return;
                auto failed = [&] {
                    if (operation == Operation::Clear)
                        return controller.clear_override_tech();
                    if (operation == Operation::Reload)
                        return controller.reload_tech();
                    return controller.set_override_tech({"root-isolation"});
                }();
                if (!fixture.check(!failed && !controller.tech_overridden(),
                                   "destructive uninit failure reports the error and cancels the "
                                   "override"))
                    return;
                auto retired = controller.receive_message("techRecovery", true);
                if (!fixture
                         .check(retired && !*retired &&
                                    tech_recovery_effects(controller, false, {}),
                                "failed uninit retires the Lua session and its aggregate effects"))
                    return;
                if (!fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                                       tech_recovery_replies(controller, "techRecovery", 1),
                                   "normal sync retries even though module names still match "
                                   "equipment"))
                    return;
            }

            if (!fixture.check(bool(controller.set_override_tech({"tech-recovery-live"})),
                               "activate override before native setup failure"))
                return;
            auto failed =
                controller.set_override_tech({"tech-recovery-effects", "tech-recovery-bad-setup"});
            if (!fixture.check(!failed && !controller.tech_overridden(),
                               "native script initialization failure cancels the override"))
                return;
            auto retired = controller.receive_message("techRecovery", true);
            if (!fixture
                     .check(retired && !*retired && tech_recovery_effects(controller, false, {}),
                            "initialization failure retires the earlier candidate and its effects"))
                return;
            fixture.check(bool(controller.sync_equipped_tech(equipped)) &&
                              tech_recovery_replies(controller, "techRecovery", 1),
                          "equipment sync rebuilds live scripts after failed initialization");
        });
    });

const GameTestRegistration TECH_EFFECT_RETIREMENT(
    "TechControllerRegression", "RetiresOnlyModuleAggregatesAndReappliesInitEffects",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot&, Npc& parent) {
            if (!fixture.check(bool(controller.set_override_tech(
                                   {"tech-recovery-live", "tech-recovery-effects"})) &&
                                   tech_recovery_effects(controller, true, "?brightness=15") &&
                                   tech_recovery_replies(controller, "enableRecoveryEffects",
                                                         true) &&
                                   tech_recovery_effects(controller, true,
                                                         "?hueshift=30?brightness=15"),
                               "new init publishes effects and combines them in module order"))
                return;
            if (!fixture.check(bool(controller.uninit()) &&
                                   tech_recovery_effects(controller, false, {}),
                               "detach clears aggregate effects before another tick"))
                return;
            if (!fixture.check(bool(controller.init(parent, parent.movement_controller(),
                                                    parent.status_controller())) &&
                                   tech_recovery_effects(controller, true, "?brightness=15"),
                               "reattach publishes new effects without reviving old contributions"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "disableInitRecoveryEffects",
                                                     true) &&
                                   tech_recovery_effects(controller, false, {}),
                               "a silent reinitialized module no longer suppresses tools"))
                return;
            if (!fixture.check(tech_recovery_replies(controller, "enableRecoveryEffects", true) &&
                                   bool(controller.set_override_tech({"root-isolation"})) &&
                                   tech_recovery_effects(controller, false, {}),
                               "successful replacement clears retired aggregate effects"))
                return;
            fixture.check(controller.parent_state() == TechController::ParentState::Duck &&
                              controller.parent_hidden() &&
                              controller.parent_offset() == Vec2F(1, 2),
                          "retirement does not reset independent direct parent setters");
        });
    });

const GameTestRegistration TECH_INPUT_CADENCE(
    "TechControllerRegression", "PeriodicUpdatesKeepIndependentInputSnapshots",
    [](GameTest& fixture) {
        run_tech_recovery_test(fixture, [&](TechController& controller, LuaRoot& luaRoot, Npc&) {
            LuaCallbacks native;
            auto registered = native.register_callback("changeInputs", [&controller] {
                controller.move_right();
                controller.begin_alt_fire();
            });
            if (!fixture.check(bool(registered),
                               "register native input change from the first module"))
                return;
            luaRoot.add_callbacks("techInputNative", native);
            if (!fixture.check(bool(controller.set_override_tech(
                                   {"tech-input-two", "tech-input-three"})),
                               "start two real scripts with different update deltas"))
                return;

            auto stepDt = [](unsigned tick) { return static_cast<float>(tick) / 128.0f; };
            auto expectedArgs = [&](unsigned updateTick, unsigned delta, bool firstModule) {
                JsonObject moves{{"run", updateTick == 1},
                                 {"up", false},
                                 {"down", updateTick == 4},
                                 {"left", updateTick == 1},
                                 {"right", (updateTick == 1 && !firstModule) || updateTick == 7},
                                 {"jump", updateTick == 1},
                                 {"primaryFire", updateTick < 5},
                                 {"altFire", (updateTick != 1 || !firstModule) && updateTick < 7},
                                 {"special1", updateTick == 1},
                                 {"special2", false},
                                 {"special3", updateTick == 4}};
                if (firstModule)
                    moves["mutated"] = true;
                JsonObject args{{"moves", std::move(moves)}, {"dt", delta * stepDt(updateTick)}};
                if (firstModule)
                    args["mutated"] = true;
                return Json(std::move(args));
            };
            for (unsigned tick = 1; tick <= 7; ++tick) {
                if (tick == 1) {
                    controller.set_should_run(true);
                    controller.move_left();
                    controller.jump();
                    controller.special(1);
                    controller.begin_primary_fire();
                } else if (tick == 2) {
                    controller.move_up();
                    controller.move_right();
                    controller.special(2);
                } else if (tick == 4) {
                    controller.move_down();
                    controller.special(3);
                } else if (tick == 5) {
                    controller.end_primary_fire();
                } else if (tick == 7) {
                    controller.move_right();
                    controller.end_alt_fire();
                }
                // Delta 2 runs on 1/3/5/7, delta 3 on 1/4/7; both skip 2 and 6.
                if (!fixture.check(bool(controller.tick_master(stepDt(tick))),
                                   "tick the real tech controller"))
                    return;
                auto checkModule = [&](String const& reply, unsigned delta, bool firstModule) {
                    unsigned priorUpdates = (tick - 1) / delta;
                    unsigned lastUpdate = 1 + priorUpdates * delta;
                    JsonObject expected{{"count", priorUpdates + 1},
                                        {"current", expectedArgs(lastUpdate, delta, firstModule)},
                                        {"first", expectedArgs(1, delta, firstModule)},
                                        {"dt", delta * stepDt(tick)}};
                    return tech_recovery_replies(controller, reply, Json(std::move(expected)));
                };
                if (!fixture.check(checkModule("techInputTwo", 2, true) &&
                                       checkModule("techInputThree", 3, false),
                                   "keep Lua tables independent, sample live moves per module, "
                                   "reset transient moves and update dt even on skipped ticks"))
                    return;
            }
        });
    });

const GameTestRegistration DAMAGE_LUA_LOOKUP(
    "DamageLuaTest", "ResolvesDamageKindAgainstCurrentElementCatalog", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create damage Lua fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove damage Lua fixture");
        });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "damage-lua");
        if (!fixture.check(bool(settings), "prepare damage Lua overlay"))
            return;
        auto damagePath = File::relative_to(*directory, "assets/damage");
        if (!fixture.check(bool(File::create_directories(damagePath)),
                           "create isolated damage asset path"))
            return;
        auto patchPath = File::relative_to(damagePath, "elementaltypes.config.patch");
        auto writeElement = [&](String const& resistance) {
            Json const element =
                JsonObject{{"resistanceStat", resistance}, {"damageNumberParticles", JsonObject{}}};
            Json const patch = JsonArray{
                JsonObject{{"op", "add"}, {"path", "/FixtureElement"}, {"value", element}}};
            return patch.repr().and_then(
                [&](String const& text) { return File::write_file(text, patchPath); });
        };
        if (!fixture
                 .check(writeElement("firstResistance") &&
                            File::write_file(
                                String(
                                    R"({"kind":"FixtureKind","elementalType":"FixtureElement"})"),
                                File::relative_to(damagePath, "fixture.damage")),
                        "write independent element and kind"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "initialize damage Lua fixture root"))
            return;
        auto lua = isolation_lua(**root);
        if (!fixture.check(bool(lua), "register real root callbacks"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create damage callback context"))
            return;
        auto checked = context->eval<bool>(R"LUA(
    assert(root.elementalType("fIXTUREkIND") == "FixtureElement")
    assert(root.elementalResistance("fixturekind") == "firstResistance")
    assert(root.elementalType("") == root.elementalType("DEFAULT"))
    assert(not pcall(root.elementalResistance, "FixtureElement"))
    return not pcall(root.elementalType, "FixtureElement")
  )LUA");
        if (!fixture.check(checked && *checked, checked
                                                    ? "callbacks look up kinds, not element names"
                                                    : checked.error().what()))
            return;
        if (!fixture.check(writeElement("secondResistance") && (*root)->reload(),
                           "replace the element catalog"))
            return;
        auto resistance = context->eval<String>("root.elementalResistance('FixtureKind')");
        fixture.check(resistance && *resistance == "secondResistance",
                      "the retained Lua callback reads the current catalog");
    });

const GameTestRegistration
    LIQUID_CONFIG_BINDING("LiquidsDatabaseTest", "LuaLookupPreservesNameAndIdSemantics",
                          [](GameTest& fixture) {
                              auto lua = isolation_lua(fixture.root());
                              if (!fixture.check(bool(lua), "create Lua root"))
                                  return;
                              auto context = (*lua)->create_context(StringList{});
                              if (!fixture.check(bool(context), "create liquid lookup context"))
                                  return;
                              auto checked = context->eval<bool>(R"LUA(
    local id = root.liquidId("water")
    local named, numbered = root.liquidConfig("water"), root.liquidConfig(id)
    assert(named.path == numbered.path and root.assetJson(named.path).liquidId == id)
    assert(named.config.name == "water" and numbered.config.liquidId == id)
    assert(root.liquidConfig("empty") == nil and root.liquidConfig(0) == nil)
    assert(not pcall(root.liquidConfig, "missing_liquid_lookup_fixture"))
    return root.liquidName(id) == "water"
  )LUA");
                              fixture.check(checked && *checked, checked ? "liquid name round-trip"
                                                                         : checked.error().what());
                          });

const GameTestRegistration LUA_NAME_SEED(
    "NameGeneratorConsumerTest", "LuaSeedOnlyDrawsFromRootWhenOmitted", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "lua-name-seed");
        ASSERT_TRUE(settings) << settings.error().what();
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        auto species = root.content().get<SpeciesDatabase>();
        ASSERT_TRUE(species) << species.error().what();
        auto human = (*species)->species("human");
        ASSERT_TRUE(human) << human.error().what();
        auto generator = root.content().get<PatternedNameGenerator>();
        ASSERT_TRUE(generator) << generator.error().what();
        auto lua = isolation_lua(root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();

        auto const& rules = (*human)->name_gen(Gender::Male);
        constexpr std::uint64_t GLOBAL_SEED = 31097;
        RandomService reference(GLOBAL_SEED);
        root.random().seed(GLOBAL_SEED);
        auto seeded = context->eval<String>(R"LUA(
    return root.generateName(root.assetJson("/species/human.species").nameGen[1], 0)
  )LUA");
        auto expectedSeeded = (*generator)->generate_name(rules, std::uint64_t{0});
        ASSERT_TRUE(seeded) << seeded.error().what();
        ASSERT_TRUE(expectedSeeded) << expectedSeeded.error().what();
        EXPECT_EQ(*seeded, *expectedSeeded);
        EXPECT_EQ(root.random().next_u64(), reference.next_u64());

        auto unseeded = context->eval<String>(R"LUA(
    return root.generateName(root.assetJson("/species/human.species").nameGen[1])
  )LUA");
        auto expectedUnseeded = (*generator)->generate_name(rules, reference.next_u64());
        ASSERT_TRUE(unseeded) << unseeded.error().what();
        ASSERT_TRUE(expectedUnseeded) << expectedUnseeded.error().what();
        EXPECT_EQ(*unseeded, *expectedUnseeded);
        EXPECT_EQ(root.random().next_u64(), reference.next_u64());
    });

const GameTestRegistration MATERIAL_CONFIG_BINDING(
    "MaterialDatabaseTest", "LuaLookupDistinguishesRealAndMetaAssets", [](GameTest& fixture) {
        auto lua = isolation_lua(fixture.root());
        if (!fixture.check(bool(lua), "create Lua root"))
            return;
        auto context = (*lua)->create_context(StringList{});
        if (!fixture.check(bool(context), "create material lookup context"))
            return;
        auto checked = context->eval<bool>(R"LUA(
    local dirt = root.materialConfig("dirt")
    assert(root.materialConfig(dirt.config.materialId).path == dirt.path)
    assert(root.assetJson(dirt.path).materialName == "dirt")
    assert(root.materialConfig("metamaterial:empty") == nil and root.modConfig("metamod:none") == nil)
    assert(not pcall(root.materialConfig, "missing_material_lookup_fixture"))
    assert(not pcall(root.modConfig, "missing_mod_lookup_fixture"))
    return root.materialHealth("dirt") > 0
  )LUA");
        fixture.check(checked && *checked,
                      checked ? "material lookup contract" : checked.error().what());
    });

const GameTestRegistration
    TIMED_DANCE("DanceTest", "RefreshAndFailedReplacement", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "dance");
        ASSERT_TRUE(settings) << settings.error().what();
        auto overlay = File::relative_to(*directory, "assets");
        settings->assetSources = {
            overlay};  // No assetmissing fallback: exercise a real lookup failure.
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(overlay, "preload.config")));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"name":"pose","states":[],"steps":[],"duration":2,"cycle":1,"cyclic":false})"),
            File::relative_to(overlay, "pose.dance")));
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        TimedDance playback;
        ASSERT_TRUE(playback.set(**root, String("pose")));
        playback.tick(1.5f);
        ASSERT_TRUE(playback.set(**root, String("pose")));
        playback.tick(1.0f);
        ASSERT_EQ(playback.name, std::optional<String>("pose"));
        ASSERT_FALSE(playback.set(**root, String("missing")));
        playback.tick(0.75f);
        EXPECT_EQ(playback.name, std::optional<String>("pose"));
        playback.tick(0.25f);
        EXPECT_FALSE(playback.name);
    });

const GameTestRegistration
    SECURE_IDENTITY("RootTest", "SecureIdentityStability", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "identity");
        ASSERT_TRUE(settings) << settings.error().what();
        auto created = Root::create(std::move(*settings));
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;

        auto const publicKey = root.identity().public_key();
        std::string_view message("identity\0regression", sizeof("identity\0regression") - 1);
        auto signature = root.identity().sign(std::span<char const>(message));
        EXPECT_TRUE(curve25519::verify(signature, publicKey, std::span<char const>(message)));
        ASSERT_TRUE(root.reload());
        EXPECT_EQ(root.identity().public_key(), publicKey);
        EXPECT_EQ(root.identity().sign(std::span<char const>(message)), signature);
    });

}  // namespace
