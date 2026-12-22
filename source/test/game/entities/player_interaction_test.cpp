#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.casting;
import star.chat_action;
import star.collision_block;
import star.damage;
import star.directives;
import star.entity;
import star.entity_rendering_types;
import star.file;
import star.force_regions;
import star.format;
import star.game_test;
import star.game_types;
import star.inspectable_entity;
import star.inspection_tool;
import star.interaction_types;
import star.interactive_entity;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.light_source;
import star.list;
import star.logging;
import star.lua;
import star.lua_root;
import star.material_types;
import star.movement_controller;
import star.object;
import star.object_database;
import star.physics_entity;
import star.player;
import star.player_inventory;
import star.player_log;
import star.quest_descriptor;
import star.quest_manager;
import star.quests;
import star.random;
import star.rect;
import star.root;
import star.status_controller;
import star.status_controller_lua_bindings;
import star.status_types;
import star.string;
import star.string_view;
import star.test_player_world;
import star.tool_user;
import star.type_identity;
import star.vector;
import star.world_server;
import star.world_tiles;

using namespace Star;

namespace {
struct UseTarget final : InteractiveEntity, PhysicsEntity {
    UseTarget(Root& root, Player& player, Vec2F position)
        : Entity(root),
          player(player),
          targetPosition(position) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<UseTarget, InteractiveEntity, PhysicsEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<UseTarget>();
    }
    EntityType entity_type() const override {
        return EntityType::Object;
    }
    Vec2F position() const override {
        return targetPosition;
    }
    RectF meta_bound_box() const override {
        return {-2, -2, 2, 2};
    }

    void press() const {
        player.end_trigger();
        player.begin_trigger();
    }

    std::expected<List<PhysicsForceRegion>, StarException> force_regions() const override {
        if (std::exchange(pressDuringMovement, false))
            press();
        if (std::exchange(failMovement, false))
            return std::unexpected(StarException("before use dispatch"));
        return List<PhysicsForceRegion>{};
    }

    std::expected<InteractAction, StarException> interact(InteractRequest const& request) override {
        ++deliveries;
        if (std::exchange(pressDuringInteraction, false))
            press();
        if (std::exchange(failInteraction, false))
            return std::unexpected(StarException("after use dispatch"));
        return InteractAction{InteractActionType::Message, request.targetId, request.sourceId};
    }

    Player& player;
    Vec2F targetPosition;
    mutable bool pressDuringMovement = false;
    mutable bool failMovement = false;
    bool pressDuringInteraction = false;
    bool failInteraction = false;
    unsigned deliveries = 0;
};

const GameTestRegistration
    USE_EDGES("PlayerUse", "EdgeRetriesAndDispatchesOnce", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private use fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private use fixture");
        });
        if (!fixture.check(bool(File::create_directory(File::relative_to(*directory, "assets"))),
                           "create use asset overlay"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root);
        if (!initialized) {
            fixture.check(false, initialized.error().what());
            return;
        }
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters parameters;
        parameters.gravityEnabled = false;
        parameters.collisionEnabled = false;
        if (!fixture.check(bool(movement.update_base_parameters(parameters)), "configure movement"))
            return;
        movement.set_position({1024, 1024});
        player.aim(player.position());

        auto target = std::make_shared<UseTarget>(**root, player, player.position());
        if (!fixture.check(bool(setup.world->add_entity(target, 101)), "insert use target"))
            return;
        auto remove = make_scope_exit([&] {
            fixture.check(bool(setup.world->remove_entity(target->entity_id(), false)),
                          "remove use target");
        });

        std::uint64_t step = 0;
        auto tick = [&](unsigned deliveries, std::string_view failure = {},
                        std::source_location at = std::source_location::current()) {
            auto result = player.update(1.0f / 60, ++step);
            if (failure.empty()) {
                if (!result)
                    return fixture.check(false, result.error().what(), at);
            } else if (!fixture.check(!result &&
                                          std::string_view(result.error().what()).contains(failure),
                                      failure, at)) {
                return false;
            }
            return fixture.check(target->deliveries == deliveries, "interaction delivery count",
                                 at);
        };

        // A press from movement is too late for this tick, and holding it does not repeat.
        target->pressDuringMovement = true;
        if (!tick(0) || !tick(1))
            return;
        player.begin_trigger();
        if (!tick(1))
            return;

        // Neither the retry nor the later press from the failed tick may be lost.
        target->press();
        target->pressDuringMovement = true;
        target->failMovement = true;
        if (!tick(1, "before use dispatch") || !tick(2) || !tick(3) || !tick(3))
            return;

        // A failing handler has already received its press but can enqueue another one.
        target->press();
        target->pressDuringInteraction = true;
        target->failInteraction = true;
        if (!tick(4, "after use dispatch") || !tick(5) || !tick(5))
            return;

        auto actions = player.pull_interact_actions();
        if (!fixture.check(actions && actions->size() == 4,
                           "four successful interactions returned exactly four actions"))
            return;
        for (auto const& action : *actions)
            fixture.check(action.type == InteractActionType::Message &&
                              action.entityId == target->entity_id() &&
                              action.data == Json(player.entity_id()),
                          "action preserves source and target");
    });

const GameTestRegistration QUEST_FOCUS(
    "PlayerQuestFocus", "RetainsPublishesAndSnapshotsHighlights", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private quest fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private quest fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create quest asset overlay"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      message.setHandler("interestingObjects", function()
        local mode = player.getProperty("zzFocusMode")
        if mode == "clear" then return jarray() end
        local template = quest.templateId()
        if template == "zz-focus-peer" then return {"peer"} end
        if template == "zz-focus-replacement" then return {"replacement"} end
        if mode == "invalid" then return {"replacement", false} end
        if mode == "repaired" then return {"replacement"} end
        if mode == "replaceQuest" then
          assert(player.startQuest({quests = {{
            questId = quest.questId(), templateId = "zz-focus-replacement", parameters = jobject()
          }}}) == "zz-focus-driver")
        end
        return {"original"}
      end)
    end
  )LUA"),
                                                 File::relative_to(overlay, "zz-focus.lua"))),
                           "write quest message handler"))
            return;
        for (auto const& id : {String("zz-focus-original"), String("zz-focus-peer"),
                               String("zz-focus-replacement")}) {
            auto config = Json(JsonObject{{"id", id},
                                          {"script", "/zz-focus.lua"},
                                          {"showAcceptDialog", false}})
                              .print_json();
            if (!fixture.check(config && File::write_file(*config,
                                                          File::relative_to(overlay,
                                                                            id + ".questtemplate")),
                               "write quest template"))
                return;
        }
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root, Vec2F(1024, 1024));
        if (!initialized) {
            fixture.check(false, initialized.error().what());
            return;
        }
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters movementParameters;
        movementParameters.gravityEnabled = false;
        movementParameters.collisionEnabled = false;
        if (!fixture.check(bool(movement.update_base_parameters(movementParameters)),
                           "configure stationary player"))
            return;
        player.aim({1030, 1024});

        auto itemDatabase = (*root)->content().get<ItemDatabase>();
        auto scannerDescriptor =
            ItemDescriptor::create("scanmode", 1,
                                   JsonObject{{"requireLineOfSight", false},
                                              {"inspectionAngles", JsonArray{3.2, 3.3}}});
        if (!fixture.check(itemDatabase && scannerDescriptor, "resolve scan tool descriptor"))
            return;
        auto scanner = (*itemDatabase)->item(*scannerDescriptor);
        if (!fixture.check(scanner && *scanner, "create scan tool"))
            return;
        auto inventory = player.inventory();
        inventory->set_essential_item(EssentialItem::InspectionTool, std::move(*scanner));
        if (!fixture.check(bool(inventory->select_action_bar_location(
                               EssentialItem::InspectionTool)),
                           "select scan tool"))
            return;

        auto objectDatabase = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(objectDatabase), "load object assets"))
            return;
        constexpr std::array<std::string_view, 3> PROBE_NAMES{"original", "replacement", "peer"};
        std::array<std::shared_ptr<InspectableEntity>, PROBE_NAMES.size()> probes;
        std::array<EntityId, PROBE_NAMES.size()> probeIds{};
        auto& world = *setup.world;
        auto removeProbes = make_scope_exit([&] {
            for (auto id : probeIds)
                if (id != NULL_ENTITY_ID)
                    fixture.check(bool(world.remove_entity(id, false)),
                                  "remove inspectable object");
        });
        Vec2I const firstProbe(1027, 1024);
        if (!fixture.check(bool(world.generate_region(
                               RectI::with_size(firstProbe - Vec2I(4, 4), {17, 8}))),
                           "generate scan probe region"))
            return;
        for (int x = -2; x <= 9; ++x) {
            auto floor = world.modify_server_tile(firstProbe + Vec2I(x, -1));
            if (!fixture.check(floor && *floor, "load support tile under scan probe"))
                return;
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        for (std::size_t i = 0; i < probes.size(); ++i) {
            auto object =
                (*objectDatabase)
                    ->create_object("woodenchair",
                                    JsonObject{{"inspectionLogName", String(PROBE_NAMES[i])}});
            if (!fixture.check(object && *object &&
                                   (*object)->set_tile_position(
                                       firstProbe + Vec2I(3 * static_cast<int>(i), 0)) &&
                                   world.add_entity(*object),
                               "place inspectable object"))
                return;
            probeIds[i] = (*object)->entity_id();
            if (!fixture.check((*object)->inspectable(), "placed object is scannable") ||
                !fixture.check(!(*object)->spaces().empty(),
                               "placed object has an anchored orientation"))
                return;
            probes[i] = std::move(*object);
        }

        std::uint64_t step = 0;
        auto warm = player.update(1.0f / 60, ++step);
        if (!fixture.check(bool(warm), warm ? "equip the scanner" : warm.error().what()) ||
            !fixture.check(player.inspecting() && player.can_use_tool() && !player.lounging_in(),
                           "standing player can use the scanner"))
            return;
        for (std::size_t i = 0; i < probes.size(); ++i) {
            auto name = probes[i]->inspection_log_name();
            if (!fixture.check(name && *name && **name == String(PROBE_NAMES[i]),
                               "scan probe has its authored log name"))
                return;
            auto highlight = player.inspection_highlight(probes[i]);
            if (!fixture.check(bool(highlight), highlight ? "read baseline scan highlight"
                                                          : highlight.error().what()) ||
                !fixture.check(highlight->level > 0 &&
                                   highlight->type == EntityHighlightEffectType::Inspectable,
                               std::format("baseline scan for {} has level {} and type {}",
                                           PROBE_NAMES[i], highlight->level,
                                           std::to_underlying(highlight->type))))
                return;
        }

        auto manager = player.quest_manager();
        auto offer = [&](String id, String templateId) -> std::expected<void, StarException> {
            auto arc =
                QuestArcDescriptor::from_json(**root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", std::move(id)},
                                                                  {"templateId",
                                                                   std::move(templateId)},
                                                                  {"parameters", JsonObject{}}}}}});
            if (!arc)
                return std::unexpected(std::move(arc.error()));
            auto quest = Quest::create(**root, *arc, 0, player);
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            return manager->offer(*quest);
        };
        auto offered = offer("zz-focus-driver", "zz-focus-original").and_then([&] {
            return offer("zz-focus-peer", "zz-focus-peer");
        });
        if (!offered) {
            fixture.check(false, offered.error().what());
            return;
        }

        auto checkTick = [&](String const& mode, std::array<bool, PROBE_NAMES.size()> interesting,
                             bool bad = false,
                             std::source_location at = std::source_location::current()) {
            player.set_generic_property("zzFocusMode", mode);
            auto result = player.update(1.0f / 60, ++step);
            if (bad) {
                if (!fixture.check(!result && result.error().is<JsonException>(),
                                   result ? "expected malformed quest focus to fail"
                                          : result.error().what(),
                                   at))
                    return false;
            } else if (!fixture.check(bool(result),
                                      result ? "publish quest focus" : result.error().what(), at)) {
                return false;
            }
            for (std::size_t i = 0; i < probes.size(); ++i) {
                auto highlight = player.inspection_highlight(probes[i]);
                auto expected = interesting[i] ? EntityHighlightEffectType::Interesting
                                               : EntityHighlightEffectType::Inspectable;
                if (!fixture.check(bool(highlight),
                                   highlight ? "read scan highlight" : highlight.error().what(),
                                   at) ||
                    !fixture.check(highlight->level > 0 && highlight->type == expected,
                                   std::format("{}: {} highlight type {}, expected {} (level {})",
                                               mode.utf8(), PROBE_NAMES[i],
                                               std::to_underlying(highlight->type),
                                               std::to_underlying(expected), highlight->level),
                                   at))
                    return false;
            }
            return true;
        };
        if (!checkTick("initial", {true, false, true}) ||
            !checkTick("invalid", {true, false, true}, true) ||
            !checkTick("repaired", {false, true, true}) ||
            !checkTick("clear", {false, false, false}))
            return;

        // The callback replaces its own quest while the pass holds the old quest.
        // Its old result and the peer's result both land; the replacement waits a tick.
        if (!checkTick("replaceQuest", {true, false, true}))
            return;
        auto replacement = manager->get_quest("zz-focus-driver");
        if (!fixture.check(replacement && (*replacement)->template_id() == "zz-focus-replacement",
                           "Lua replaced the active quest"))
            return;
        checkTick("replaceQuest", {false, true, true});
    });

const GameTestRegistration
    SCAN_BATCH("PlayerScanDelivery", "QuestFailureRetainsBatchAfterUnequip", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private scan fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private scan fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create scan asset overlay"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      message.setHandler("objectScanned", function(messageName, isLocal, name, id)
        assert(messageName == "objectScanned" and isLocal)
        if id == player.getProperty("zzScanFail") then sb.logInfo("scan delivery midpoint") end
        local seen = player.getProperty("zzScanSeen", jarray())
        seen[#seen + 1] = {name, id}
        player.setProperty("zzScanSeen", seen)
      end)
    end
  )LUA"),
                                                 File::relative_to(overlay, "zz-scan.lua"))),
                           "write scan quest handler"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(R"({"id":"zz-scan","script":"/zz-scan.lua","showAcceptDialog":false})"),
                    File::relative_to(overlay, "zz-scan.questtemplate"))),
                "write scan quest template"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root, Vec2F(1024, 1024));
        if (!fixture.check(bool(initialized),
                           initialized ? "initialize scan world" : initialized.error().what()))
            return;
        auto& player = *setup.player;
        auto& world = *setup.world;
        ActorMovementParameters movement;
        movement.gravityEnabled = false;
        movement.collisionEnabled = false;
        if (!fixture.check(bool(player.movement_controller().update_base_parameters(movement)),
                           "configure stationary scanner owner"))
            return;

        auto itemDatabase = (*root)->content().get<ItemDatabase>();
        auto descriptor =
            ItemDescriptor::create("scanmode", 1,
                                   JsonObject{{"allowScanning", true},
                                              {"requireLineOfSight", false},
                                              {"inspectionAngles", JsonArray{3.2, 3.3}},
                                              {"inspectionRanges", JsonArray{24, 32}},
                                              {"minimumInspectionLevel", 0.5}});
        if (!fixture.check(itemDatabase && descriptor, "resolve scan tool descriptor"))
            return;
        auto item = (*itemDatabase)->item(*descriptor);
        if (!fixture.check(item && *item, "create scan tool"))
            return;
        auto scanner = as<InspectionTool>(*item);
        if (!fixture.check(bool(scanner), "item is an inspection tool"))
            return;
        auto inventory = player.inventory();
        inventory->set_essential_item(EssentialItem::InspectionTool, std::move(*item));
        if (!fixture.check(bool(inventory->select_action_bar_location(
                               EssentialItem::InspectionTool)),
                           "select scanner"))
            return;
        player.aim({1030, 1024});

        auto objectDatabase = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(objectDatabase), "load scan probe object assets"))
            return;
        StringList const names{"shared-scan-name", "middle-scan-name", "shared-scan-name"};
        StringList const messages{"first scan", "middle scan", "tail scan"};
        std::array<EntityId, 3> ids{};
        std::array<Vec2F, 3> aims{};
        auto removeProbes = make_scope_exit([&] {
            for (auto id : ids)
                if (id != NULL_ENTITY_ID)
                    fixture.check(bool(world.remove_entity(id, false)), "remove scan probe");
        });
        Vec2I const firstProbe(1027, 1024);
        if (!fixture.check(bool(world.generate_region(
                               RectI::with_size(firstProbe - Vec2I(4, 4), {17, 8}))),
                           "generate scan probe region"))
            return;
        for (int x = -2; x <= 9; ++x) {
            auto floor = world.modify_server_tile(firstProbe + Vec2I(x, -1));
            if (!fixture.check(floor && *floor, "load support tile under scan probe"))
                return;
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        for (std::size_t i = 0; i < ids.size(); ++i) {
            auto probe = (*objectDatabase)
                             ->create_object("woodenchair",
                                             JsonObject{{"inspectionLogName", names[i]},
                                                        {"inspectionDescription", messages[i]}});
            if (!fixture.check(probe && *probe, "create scan probe") ||
                !fixture.check(bool((*probe)->set_tile_position(firstProbe +
                                                                Vec2I(3 * static_cast<int>(i), 0))),
                               "position scan probe") ||
                !fixture.check(bool(world.add_entity(*probe)), "insert scan probe"))
                return;
            ids[i] = (*probe)->entity_id();
            if (!fixture.check(!(*probe)->spaces().empty(),
                               "scan probe has an occupied tile to aim at"))
                return;
            aims[i] = center_of_tile((*probe)->tile_position() + (*probe)->spaces()[0]);
        }

        auto arc =
            QuestArcDescriptor::from_json(**root,
                                          JsonObject{
                                              {"quests",
                                               JsonArray{
                                                   JsonObject{{"questId", "zz-scan"},
                                                              {"templateId", "zz-scan"},
                                                              {"parameters", JsonObject{}}}}}});
        if (!fixture.check(bool(arc), arc ? "decode scan quest arc" : arc.error().what()))
            return;
        auto offer = [&]() -> std::expected<void, StarException> {
            auto quest = Quest::create(**root, *arc, 0, player);
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            return player.quest_manager()->offer(*quest);
        };
        auto offered = offer();
        if (!fixture.check(bool(offered), offered ? "offer scan quest" : offered.error().what()))
            return;
        player.set_generic_property("zzScanFail", ids[1]);
        std::uint64_t step = 0;
        auto tick = [&] { return player.update(1.0f / 60, ++step); };
        auto warm = tick();
        if (!fixture.check(bool(warm), warm ? "tick to equip scanner" : warm.error().what()) ||
            !fixture.check(player.inspecting() && scanner->initialized(),
                           "scanner is attached to player"))
            return;
        for (auto const& aim : aims) {
            player.aim(aim);
            auto fire = scanner->update(1.0f / 60, FireMode::Primary, false, {});
            if (!fixture.check(bool(fire), fire ? "fire at scan probe" : fire.error().what()) ||
                !fixture.check(bool(scanner->update(1.0f / 60, FireMode::None, false, {})),
                               "release scanner fire edge"))
                return;
        }
        auto staged = tick();
        if (!fixture.check(bool(staged),
                           staged ? "stage three scans in player tick" : staged.error().what()) ||
            !fixture.check(player.pull_pending_chat_actions().empty(),
                           "staging does not immediately publish chat"))
            return;

        // The player, not the item, owns the suffix when a native error escapes Lua.
        if (!fixture.check(bool(inventory->select_action_bar_location({})),
                           "holster scanner before delivery"))
            return;
        class ScanLogSink final : public LogSink {
        public:
            ScanLogSink() {
                set_level(LogLevel::Info);
            }
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Info && message.contains("scan delivery midpoint"))
                    return std::unexpected(StarException("scan quest sink unavailable"));
                return {};
            }
        };
        auto failed = [&] {
            auto sink = std::make_shared<ScanLogSink>();
            auto& logger = (*root)->logger();
            logger.add_sink(sink);
            auto removeSink = make_scope_exit([&] { logger.remove_sink(sink); });
            testing::TestPartResultArray errors;
            testing::ScopedFakeTestPartResultReporter
                suppressExpectedErrors(testing::ScopedFakeTestPartResultReporter::
                                           INTERCEPT_ONLY_CURRENT_THREAD,
                                       &errors);
            return tick();
        }();
        if (!fixture.check(!failed, "tick must surface the middle quest delivery failure"))
            return;
        fixture
            .check(std::string_view(failed.error().what()).contains("scan quest sink unavailable"),
                   failed.error().what());
        fixture.check(!player.inspecting(), "player no longer holds an inspection tool");
        fixture.check(!scanner->initialized(), "scanner has been detached");
        fixture.check(player.log().has_scanned_object(names[0]), "first scan reached the log");
        fixture.check(!player.log().has_scanned_object(names[1]),
                      "unacknowledged middle scan is not yet logged");
        fixture.check(player.get_generic_property("zzScanSeen") ==
                          Json(JsonArray{JsonArray{names[0], ids[0]}}),
                      "only the first quest event completed");
        auto checkChat = [&](StringList const& expected) {
            auto actions = player.pull_pending_chat_actions();
            if (!fixture.check(actions.size() == expected.size(),
                               "chat published exactly the expected batch segment"))
                return;
            for (std::size_t i = 0; i < actions.size(); ++i) {
                if (!fixture.check(std::holds_alternative<SayChatAction>(actions[i]),
                                   "scan output is a say action"))
                    return;
                auto const& say = std::get<SayChatAction>(actions[i]);
                fixture.check(say.text == expected[i],
                              "chat preserves scan order and message text");
                fixture.check(say.entity == player.entity_id(), "scan speaker is the player");
                fixture.check(say.config ==
                                  JsonObject{
                                      {"message",
                                       JsonObject{{"context", JsonObject{{"mode", "RadioMessage"}}},
                                                  {"fromConnection", world.connection()},
                                                  {"text", expected[i]}}}},
                              "scan preserves legacy chat payload");
            }
        };
        checkChat({messages[0]});

        // A failed Lua session is retired. A replacement quest receives the retry.
        offered = offer();
        if (!fixture.check(bool(offered),
                           offered ? "replace retired scan quest" : offered.error().what()))
            return;
        auto retried = tick();
        if (!fixture.check(bool(retried), retried ? "retry scan delivery" : retried.error().what()))
            return;
        fixture.check(player.get_generic_property("zzScanSeen") ==
                          Json(JsonArray{JsonArray{names[0], ids[0]}, JsonArray{names[1], ids[1]},
                                         JsonArray{names[2], ids[2]}}),
                      "middle and duplicate-name tail events complete without replaying the first");
        fixture.check(player.log().has_scanned_object(names[1]),
                      "acknowledged middle scan reached the log");
        checkChat({messages[1], messages[2]});
        auto idle = tick();
        if (!fixture.check(bool(idle), idle ? "tick after draining scans" : idle.error().what()))
            return;
        checkChat({});
    });

const GameTestRegistration SCAN_CHAT_RETRY(
    "PlayerScanDelivery", "ChatFailureRetriesOnlyUnacknowledgedStages", [](GameTest& fixture) {
        using ScanEvent = InspectionTool::ScanEvent;
        InspectionDelivery delivery;
        delivery.append({{"first", ScanEvent{"shared", 1}},
                         {"middle", ScanEvent{"shared", 2}},
                         {"tail", std::nullopt}});
        List<EntityId> events;
        StringList recorded;
        StringList attemptedChat;
        StringList publishedChat;
        auto dispatch = [&](ScanEvent const& event) -> std::expected<void, StarException> {
            events.push_back(event.entityId);
            return {};
        };
        auto record = [&](String const& name) { recorded.push_back(name); };
        bool failChat = true;
        auto chat = [&](String const& message) -> std::expected<void, StarException> {
            attemptedChat.push_back(message);
            if (message == "middle" && std::exchange(failChat, false)) {
                auto nested =
                    delivery.deliver(dispatch, record,
                                     [](String const&) -> std::expected<void, StarException> {
                                         return std::unexpected(
                                             StarException("recursive delivery must not run"));
                                     });
                fixture.check(nested == true, "nested delivery leaves the in-flight result alone");
                return std::unexpected(StarException("chat publication failed"));
            }
            publishedChat.push_back(message);
            return {};
        };

        auto failed = delivery.deliver(dispatch, record, chat);
        if (!fixture.check(!failed, "delivery must surface the middle chat failure"))
            return;
        fixture.check(std::string_view(failed.error().what()).contains("chat publication failed"),
                      failed.error().what());
        fixture.check(events == List<EntityId>{1, 2},
                      "two distinct same-name scans reach the quest before chat fails");
        fixture.check(recorded == StringList{"shared", "shared"},
                      "both quest acknowledgements reached the log consumer");
        fixture.check(publishedChat == StringList{"first"}, "only the first chat completed");

        fixture.check(delivery.deliver(dispatch, record, chat) == true,
                      "retry finishes the retained suffix");
        fixture.check(events == List<EntityId>{1, 2},
                      "retry sends neither acknowledged quest events nor a chat-only event");
        fixture.check(recorded == StringList{"shared", "shared"},
                      "retry does not repeat acknowledged log commits");
        fixture.check(attemptedChat == StringList{"first", "middle", "middle", "tail"},
                      "retry starts at failed chat and preserves FIFO");
        fixture.check(publishedChat == StringList{"first", "middle", "tail"},
                      "each chat publishes exactly once");
        fixture.check(delivery.deliver(dispatch, record, chat) == true, "empty delivery succeeds");
        fixture.check(publishedChat.size() == 3, "drained batch does not publish again");

        delivery.append({{"old world", ScanEvent{"retired", 2}}, {"old suffix"}});
        auto retire = [&](ScanEvent const&) -> std::expected<void, StarException> {
            delivery.clear();
            delivery.append({{"new world", ScanEvent{"fresh", 2}}});
            return {};
        };
        fixture.check(delivery.deliver(retire, record, chat) == false,
                      "retiring the world terminates in-flight delivery");
        fixture.check(recorded.size() == 2, "retired event never reaches the log");
        fixture.check(publishedChat.size() == 3, "retired batch never publishes chat");
        fixture.check(delivery.deliver(dispatch, record, chat) == true,
                      "new world can deliver on the same queue");
        fixture.check(recorded == StringList{"shared", "shared", "fresh"},
                      "new world gets only its own log entry");
        fixture.check(publishedChat == StringList{"first", "middle", "tail", "new world"},
                      "new world gets only its own chat");
    });
}  // namespace

const GameTestRegistration HANDHELD_LIGHT_UNITS(
    "LightSourceTest", "EquippedToolsKeepTheirAuthoredOffsetUnits", [](GameTest& fixture) {
        PlayerWorldContext setup;
        auto& root = fixture.root();
        if (!fixture.check(bool(setup.init(root)), "initialize player world"))
            return;
        auto& player = *setup.player;
        if (!fixture.check(bool(player.move_to(Vec2F(100, 100))), "position player"))
            return;
        player.aim(player.position() + Vec2F(20, 0));
        auto tools = ToolUser::create(root);
        if (!fixture.check(tools && (*tools)->init(player), "initialize tool hands"))
            return;
        auto cleanup =
            make_scope_exit([&] { fixture.check(bool((*tools)->uninit()), "release tool hands"); });
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load item database"))
            return;

        using ToolScale = std::pair<std::string_view, float>;
        for (auto const& [name, unitsPerTile] :
             {ToolScale{"flashlight", TILE_PIXELS}, ToolScale{"scanmode", 1.f}}) {
            auto descriptor = ItemDescriptor::create(name, 1,
                                                     JsonObject{{"handPosition", JsonArray{1, 2}},
                                                                {"lightPosition", JsonArray{5, 3}},
                                                                {"beamLevel", .75},
                                                                {"beamAmbience", .125}});
            if (!fixture.check(bool(descriptor), "create tool descriptor"))
                return;
            auto item = (*database)->item(*descriptor);
            if (!fixture.check(item && (*tools)->set_items(*item, {}), "equip tool"))
                return;
            List<LightSource> lights;
            if (!fixture.check(bool((*tools)->append_light_sources(lights)) && lights.size() == 1,
                               name))
                return;
            auto expectedHand = player.hand_position(ToolHand::Primary, Vec2F(4, 1) / unitsPerTile);
            if (!fixture.check(bool(expectedHand), "resolve hand anchor"))
                return;
            auto const& light = lights.front();
            fixture.check(light.position == player.position() + *expectedHand, name);
            fixture.check(light.type == LightType::Point && light.pointBeam == .75f &&
                              light.beamAmbience == .125f && light.beamAngle == 0.f,
                          "keep authored beam and aim");
        }
    });

const GameTestRegistration SELF_DAMAGE_HISTORY(
    "StatusControllerTest", "SelfDamageRecordedOnceForObserversAndPendingDelivery",
    [](GameTest& fixture) {
        PlayerWorldContext setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& player = *setup.player;
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_status_controller_callbacks(player.status_controller());
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("status", *callbacks));
        ASSERT_TRUE(context->set_path("player_id", player.entity_id()));

        // Use the same request as the primary player script's fall-damage path.
        auto observed = context->eval<Json>(R"LUA(
      local _, before = status.damageTakenSince()
      local _, hits_before = status.inflictedHitsSince()
      local _, dealt_before = status.inflictedDamageSince()
      status.applySelfDamageRequest({
        damageType = "IgnoresDef", damage = 1, damageSourceKind = "falling", sourceEntityId = player_id
      })
      local events, after = status.damageTakenSince(before)
      assert(#events == 1 and after == before + 1)
      local unseen, cursor = status.damageTakenSince(after)
      assert(#unseen == 0 and cursor == after)
      local hits, hits_after = status.inflictedHitsSince(hits_before)
      local dealt, dealt_after = status.inflictedDamageSince(dealt_before)
      assert(#hits == 0 and hits_after == hits_before and #dealt == 0 and dealt_after == dealt_before)
      return events[1]
    )LUA");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(observed->get<std::int64_t>("targetEntityId"), player.entity_id());
        EXPECT_EQ(observed->get<String>("damageSourceKind"), "falling");
        auto pending = player.self_damage_notifications();
        ASSERT_TRUE(pending) << pending.error().what();
        ASSERT_EQ(pending->size(), 1u);
        EXPECT_EQ(pending->front().to_json(), *observed);
        auto drained = player.self_damage_notifications();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());

        auto request = DamageRequest::create(JsonObject{{"damage", 3}});
        ASSERT_TRUE(request) << request.error().what();
        ASSERT_TRUE(player.hit_other(41, *request));
        ASSERT_TRUE(player.hit_other(42, *request));
        ASSERT_TRUE(player.damaged_other(pending->front()));
        auto inflicted = context->eval<Json>(R"LUA(
      local hits, cursor = status.inflictedHitsSince()
      assert(#hits == 2 and hits[1].targetEntityId == 41 and hits[2].targetEntityId == 42)
      assert(hits[1].damage == 3 and hits[2].hitType == "Hit")
      local unseen, next_cursor = status.inflictedHitsSince(cursor)
      assert(#unseen == 0 and next_cursor == cursor)
      local events, after = status.inflictedDamageSince()
      assert(#events == 1 and #status.inflictedDamageSince(after) == 0)
      return events[1]
    )LUA");
        ASSERT_TRUE(inflicted) << inflicted.error().what();
        EXPECT_EQ(*inflicted, *observed);
    });

const GameTestRegistration STATUS_PARENT_DIRECTIVES(
    "StatusControllerTest", "ParentDirectivesPublishAtTickEndAcrossReentrantReplacement",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private effect directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove effect directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create effect overlay"))
            return;
        if (!fixture.check(bool(
                               File::write_file(String(R"({
      "name": "directive-probe", "defaultDuration": 10, "scripts": ["/directive-probe.lua"]
    })"),
                                                File::relative_to(overlay,
                                                                  "directive-probe.statuseffect"))),
                           "write directive effect"))
            return;
        if (!fixture.check(bool(
                               File::write_file(String(R"LUA(
      function init()
        local replacement = status.statusProperty("directiveReplacement", false)
        effect.setParentDirectives(replacement and "?saturation=30" or "?brightness=20")
        message.setHandler("directiveEdit", function(_, _, text)
          effect.setParentDirectives(text)
          return true
        end)
        message.setHandler("directiveReplace", function() replace_on_update = true end)
      end

      function update()
        if not replace_on_update then return end
        status.removeEphemeralEffect(effect.name())
        effect.setParentDirectives("?hueshift=99")
        status.setStatusProperty("detachedDirectiveCallbackReturned", true)
      end

      function onExpire()
        if not replace_on_update then return end
        status.setStatusProperty("directiveReplacement", true)
        status.addEphemeralEffect(effect.name())
      end
    )LUA"),
                                                File::relative_to(overlay, "directive-probe.lua"))),
                           "write directive effect callbacks"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "open effect assets" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        if (!fixture.check(bool(entered),
                           entered ? "initialize master player" : entered.error().what()))
            return;
        auto created =
            StatusController::create(**root,
                                     JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                {"appliesEnvironmentStatusEffects", false},
                                                {"appliesWeatherStatusEffects", false},
                                                {"environmentStatusEffectUpdateTimer", 100}});
        if (!fixture.check(bool(created),
                           created ? "create status controller" : created.error().what()))
            return;
        auto& status = **created;
        auto initialized = status.init(*setup.player, setup.player->movement_controller());
        if (!fixture.check(bool(initialized), initialized ? "initialize status controller"
                                                          : initialized.error().what()))
            return;
        auto stop = make_scope_exit(
            [&] { fixture.check(bool(status.uninit()), "uninitialize status controller"); });
        auto tick = [&] {
            auto updated = status.tick_master(.1f);
            return fixture.check(bool(updated),
                                 updated ? "tick master status" : updated.error().what());
        };
        auto published = [&](std::string_view expected, std::string_view message) {
            return fixture.check(status.parent_directives().to_string() == expected, message);
        };

        if (!tick() || !published("", "initial tick publishes no directives"))
            return;
        status.set_primary_directives("?hueshift=10");
        if (!published("", "primary mutation remains unpublished before tick") || !tick() ||
            !published("?hueshift=10", "tick publishes primary directives"))
            return;
        if (!fixture.check(bool(status.add_ephemeral_effect({"directive-probe", {}})),
                           "add effect") ||
            !published("?hueshift=10",
                       "initial effect directives remain unpublished before tick") ||
            !tick() ||
            !published("?hueshift=10?brightness=20", "primary directives precede the effect"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveEdit", true,
                                                       JsonArray{"?brightness=40"})),
                           "mutate effect directives") ||
            !published("?hueshift=10?brightness=20",
                       "effect mutation remains unpublished before tick") ||
            !tick() ||
            !published("?hueshift=10?brightness=40", "tick publishes changed effect directives"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveEdit", true)),
                           "clear effect directives with nil") ||
            !published("?hueshift=10?brightness=40", "clearing remains unpublished before tick") ||
            !tick() || !published("?hueshift=10", "tick publishes cleared effect directives"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveReplace", true)),
                           "arm reentrant replacement during update") ||
            !tick() ||
            !fixture.check(status.status_property("detachedDirectiveCallbackReturned") ==
                               Json(true),
                           "detached callback finished") ||
            !published("?hueshift=10?saturation=30",
                       "tick publishes the replacement, not the detached effect's last write"))
            return;
        auto removed = status.remove_ephemeral_effect("directive-probe");
        if (!fixture.check(removed && *removed, "remove replacement") ||
            !published("?hueshift=10?saturation=30", "removal remains unpublished before tick") ||
            !tick())
            return;
        published("?hueshift=10", "tick removes the detached effect's directives");
    });
